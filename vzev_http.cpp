/*
 * Copyright (c) 2026 Thomas Meyer <thomas@familiemeyer.ch>
 * SPDX-License-Identifier: MIT
 */
#include "endpoint_config.h"
#include "vzevdata_collection.h"
#include "virtual_meter.h"
#include "httplib.h"
#include <iostream>
#include <sstream>
#include <fstream>
#include <cmath>

EndpointConfig g_config;
vzev::vzevdata_collection g_collection;
vzev::VirtualMeterCalculator g_vcalc;
std::string g_summed_config_path;

// Check if billing.json exists and return its path
static std::string find_billing_config() {
    std::ifstream test("billing.json");
    if (test.good()) {
        test.close();
        return "billing.json";
    }
    return "";
}

void log_request(const httplib::Request& req, const httplib::Response& res) {
    std::cout << "[REQ] " << req.method << " " << req.path;
    if (!req.params.empty()) {
        std::cout << "?";
        for (auto it = req.params.begin(); it != req.params.end(); ++it) {
            if (it != req.params.begin()) std::cout << "&";
            std::cout << it->first << "=" << it->second;
        }
    }
    std::cout << " -> " << res.status << std::endl;
}

void log_error(const httplib::Error& err, const httplib::Request* req) {
    std::cerr << "[ERR] " << httplib::to_string(err) << std::endl;
    if (req) {
        std::cerr << "  Path: " << req->path << std::endl;
    }
}

// Helper: escape string for JSON
static std::string json_escape(const std::string& s) {
    std::string result;
    for (char c : s) {
        if (c == '"' || c == '\\') {
            result += '\\';
        }
        result += c;
    }
    return result;
}

// Helper: find correct mime type for static files
static std::string get_mime_type(const std::string& path) {
    if (path.size() >= 5 && path.substr(path.size() - 5) == ".html") return "text/html";
    if (path.size() >= 4 && path.substr(path.size() - 4) == ".css") return "text/css";
    if (path.size() >= 3 && path.substr(path.size() - 3) == ".js") return "application/javascript";
    if (path.size() >= 4 && path.substr(path.size() - 4) == ".png") return "image/png";
    if (path.size() >= 4 && (path.substr(path.size() - 4) == ".jpg" || path.substr(path.size() - 5) == ".jpeg")) return "image/jpeg";
    if (path.size() >= 4 && path.substr(path.size() - 4) == ".svg") return "image/svg+xml";
    if (path.size() >= 4 && path.substr(path.size() - 4) == ".ico") return "image/x-icon";
    return "application/octet-stream";
}

// Helper: serve static file, checking for .gz version first
static bool serve_static_file(const httplib::Request& req, httplib::Response& res,
                             const std::string& base_path, const std::string& request_path) {
    std::string file_path = base_path + request_path;
    std::string gz_path = file_path + ".gz";

    // Try .gz version first for JS/CSS files
    bool use_gzip = request_path.find(".js") != std::string::npos ||
                    request_path.find(".css") != std::string::npos;

    if (use_gzip) {
        std::ifstream f_gz(file_path + ".gz", std::ios::binary);
        if (f_gz.good()) {
            std::stringstream buffer;
            buffer << f_gz.rdbuf();
            res.set_content(buffer.str(), get_mime_type(request_path));
            res.set_header("Content-Encoding", "gzip");
            res.status = httplib::StatusCode::OK_200;
            return true;
        }
    }

    // Fall back to regular file
    std::ifstream f(file_path, std::ios::binary);
    if (!f.good()) {
        return false;
    }

    std::stringstream buffer;
    buffer << f.rdbuf();
    res.set_content(buffer.str(), get_mime_type(request_path));
    res.status = httplib::StatusCode::OK_200;
    return true;
}

void handle_index(const httplib::Request& req, httplib::Response& res) {
    std::cout << "[GET] / -> ";
    if (serve_static_file(req, res, "./static_html", "/index.html")) {
        std::cout << "OK" << std::endl;
    } else {
        std::cout << "ERROR (file not found)" << std::endl;
        res.status = 404;
        res.set_content("Not Found", "text/plain");
    }
}

void handle_data_api(const httplib::Request& req, httplib::Response& res) {
    std::cout << "[GET] /api/data - ";

    // Extract email from X-User-Email header
    std::string email = req.get_header_value("X-User-Email");
    std::cout << "email: " << (email.empty() ? "(missing)" : email);

    if (email.empty()) {
        std::cout << " -> 401 Unauthorized" << std::endl;
        res.status = httplib::StatusCode::Unauthorized_401;
        res.set_content(R"({"error": "Missing X-User-Email header"})", "application/json");
        return;
    }

    // Resolve email to endpoint ID
    std::string endpoint_id = g_config.get_endpoint_for_email(email);
    std::cout << ", endpoint_id: " << (endpoint_id.empty() ? "(not found)" : endpoint_id);

    if (endpoint_id.empty()) {
        std::cout << " -> 403 Forbidden" << std::endl;
        res.status = httplib::StatusCode::Forbidden_403;
        res.set_content(R"({"error": "No endpoint configured for this email"})", "application/json");
        return;
    }

    // Get the vzevdata for this endpoint
    const vzev::vzevdata* data = g_collection.get_data(endpoint_id);
    if (!data) {
        std::cout << " -> 404 Not Found" << std::endl;
        res.status = httplib::StatusCode::NotFound_404;
        res.set_content(R"({"error": "Endpoint not found in data"})", "application/json");
        return;
    }

    // Parse query parameters for time range
    time_t epoch = 0;
    time_t to_epoch = 0;

    auto epoch_it = req.params.find("epoch");
    if (epoch_it != req.params.end()) {
        epoch = std::stoll(epoch_it->second);
    }

    auto to_it = req.params.find("to");
    if (to_it != req.params.end()) {
        to_epoch = std::stoll(to_it->second);
    }

    // If no time range specified, get all valid data
    std::vector<std::tuple<int, int>> prod_ranges = data->get_valid_ranges(true);
    std::vector<std::tuple<int, int>> use_ranges = data->get_valid_ranges(false);

    if (prod_ranges.empty() && use_ranges.empty()) {
        std::cout << " -> OK (no data)" << std::endl;
        res.set_content(R"({"prod": {"x": [], "y": []}, "use": {"x": [], "y": []}})", "application/json");
        return;
    }

    // Determine time range - default to last 7 days if neither param given
    if (epoch == 0 && to_epoch == 0) {
        time_t latest = 0;
        if (!prod_ranges.empty()) {
            time_t t = data->index2epoch(std::get<1>(prod_ranges.back()));
            if (t > latest) latest = t;
        }
        if (!use_ranges.empty()) {
            time_t t = data->index2epoch(std::get<1>(use_ranges.back()));
            if (t > latest) latest = t;
        }
        if (latest > 0) {
            to_epoch = latest;
            epoch = to_epoch - 7 * 86400; // 7 days back
            time_t earliest = (time_t)-1;
            if (!prod_ranges.empty()) {
                time_t t = data->index2epoch(std::get<0>(prod_ranges[0]));
                if (t < earliest) earliest = t;
            }
            if (!use_ranges.empty()) {
                time_t t = data->index2epoch(std::get<0>(use_ranges[0]));
                if (t < earliest) earliest = t;
            }
            if (epoch < earliest) epoch = earliest;
        }
    } else {
        // Partial range: fill in missing end with available data bounds
        if (epoch == 0) {
            if (!prod_ranges.empty()) {
                epoch = data->index2epoch(std::get<0>(prod_ranges[0]));
            } else if (!use_ranges.empty()) {
                epoch = data->index2epoch(std::get<0>(use_ranges[0]));
            }
        }
        if (to_epoch == 0) {
            if (!prod_ranges.empty()) {
                auto& last = prod_ranges.back();
                to_epoch = data->index2epoch(std::get<1>(last));
            } else if (!use_ranges.empty()) {
                auto& last = use_ranges.back();
                to_epoch = data->index2epoch(std::get<1>(last));
            }
        }
    }

    // Get data - if requested range is not available, fall back to all available data
    const uint16_t* prod_data = data->get_proddata(epoch, to_epoch);
    const uint16_t* use_data = data->get_usedata(epoch, to_epoch);

    // If no data in requested range, return all valid available data
    if ((!prod_data || prod_ranges.empty()) && (!use_data || use_ranges.empty())) {
        std::cout << " (requested range empty, returning all available data)" << std::endl;
        // Get the full range from valid data
        if (!prod_ranges.empty() && !use_ranges.empty()) {
            epoch = data->index2epoch(std::get<0>(prod_ranges[0]));
            if (data->index2epoch(std::get<0>(use_ranges[0])) < epoch) {
                epoch = data->index2epoch(std::get<0>(use_ranges[0]));
            }
            to_epoch = data->index2epoch(std::get<1>(prod_ranges.back()));
            time_t use_end = data->index2epoch(std::get<1>(use_ranges.back()));
            if (use_end > to_epoch) to_epoch = use_end;
        } else if (!prod_ranges.empty()) {
            epoch = data->index2epoch(std::get<0>(prod_ranges[0]));
            to_epoch = data->index2epoch(std::get<1>(prod_ranges.back()));
        } else if (!use_ranges.empty()) {
            epoch = data->index2epoch(std::get<0>(use_ranges[0]));
            to_epoch = data->index2epoch(std::get<1>(use_ranges.back()));
        }
        prod_data = data->get_proddata(epoch, to_epoch);
        use_data = data->get_usedata(epoch, to_epoch);
    }

    int start_idx = (int)((epoch - data->BaseEpoch()) / 900);
    int end_idx = (int)((to_epoch - data->BaseEpoch()) / 900);
    int num_slots = end_idx - start_idx;

    // Build JSON response
    std::ostringstream json;
    json << "{"
         << "\"prod\":{\"x\":[";

    // Production timestamps (each slot is 15 min = 900 seconds)
    for (int i = 0; i < num_slots; i++) {
        if (i > 0) json << ",";
        json << (data->index2epoch(start_idx + i) * 1000); // JS expects ms
    }
    json << "],\"y\":[";

    for (int i = 0; i < num_slots; i++) {
        if (i > 0) json << ",";
        if (prod_data && prod_data[i] != 65535) {
            json << (prod_data[i] / 1000.0); // Convert to kWh
        } else {
            json << "null";
        }
    }
    json << "]},\"use\":{\"x\":[";

    // Consumption timestamps (reuse same timestamps)
    for (int i = 0; i < num_slots; i++) {
        if (i > 0) json << ",";
        json << (data->index2epoch(start_idx + i) * 1000);
    }
    json << "],\"y\":[";

    for (int i = 0; i < num_slots; i++) {
        if (i > 0) json << ",";
        if (use_data && use_data[i] != 65535) {
            json << (use_data[i] / 1000.0);
        } else {
            json << "null";
        }
    }
    json << "]}}";

    std::cout << " -> OK (" << num_slots << " slots)" << std::endl;
    res.set_content(json.str(), "application/json");
}

void handle_invoice_api(const httplib::Request& req, httplib::Response& res) {
    std::cout << "[GET] /api/invoice - ";

    // Check if virtual meter config is loaded
    if (g_summed_config_path.empty()) {
        std::cout << "404 Not Found (no virtual meter config)" << std::endl;
        res.status = httplib::StatusCode::NotFound_404;
        res.set_content(R"({"error": "No virtual meter config loaded"})", "application/json");
        return;
    }

    // Load virtual meter config if not already loaded
    if (!g_vcalc.is_enabled()) {
        if (!g_vcalc.load_config(g_summed_config_path)) {
            std::cout << "500 Internal Error (config load failed)" << std::endl;
            res.status = httplib::StatusCode::InternalServerError_500;
            res.set_content(R"({"error": "Failed to load virtual meter config"})", "application/json");
            return;
        }
    }

    // Parse query parameters for time range
    time_t epoch = 0;
    time_t to_epoch = 0;

    auto epoch_it = req.params.find("epoch");
    if (epoch_it != req.params.end()) {
        epoch = std::stoll(epoch_it->second);
    }

    auto to_it = req.params.find("to");
    if (to_it != req.params.end()) {
        to_epoch = std::stoll(to_it->second);
    }

    // Get summed meter to determine available range if not specified
    const vzev::vzevdata* summed_data = g_collection.get_data(g_vcalc.get_config().get_summed_meter_id());
    if (summed_data && epoch == 0) {
        auto ranges = summed_data->get_valid_ranges(true);
        if (!ranges.empty()) {
            epoch = summed_data->index2epoch(std::get<0>(ranges[0]));
        }
    }
    if (summed_data && to_epoch == 0) {
        auto ranges = summed_data->get_valid_ranges(true);
        if (!ranges.empty()) {
            auto& last = ranges.back();
            to_epoch = summed_data->index2epoch(std::get<1>(last));
        }
    }

    // Extract email from header for bill
    std::string email = req.get_header_value("X-User-Email");
    std::string endpoint_id = g_config.get_endpoint_for_email(email);

    // Calculate virtual meter data
    g_vcalc.calculate(g_collection, epoch, to_epoch);

    // Get bills and find individual bill for this user
    std::vector<vzev::MeterBill> bills = g_vcalc.generate_bills(epoch, to_epoch);
    vzev::MeterBill* individual_bill = nullptr;
    if (!endpoint_id.empty()) {
        for (auto& bill : bills) {
            if (bill.id == endpoint_id) {
                individual_bill = &bill;
                break;
            }
        }
    }

    // Check for PDF request
    bool pdf_requested = req.params.find("format") != req.params.end() &&
                        req.params.find("format")->second == "pdf";

    // Generate individual bill if user is authenticated, otherwise combined
    std::string html;
    if (individual_bill) {
        html = g_vcalc.format_individual_bill_html(*individual_bill, epoch, to_epoch);
    } else {
        html = g_vcalc.format_invoice_html(epoch, to_epoch);
    }

    if (pdf_requested) {
        // Generate PDF invoice
        std::string temp_html = "/tmp/invoice_api_" + std::to_string(getpid()) + ".html";
        std::string temp_pdf = "/tmp/invoice_api_" + std::to_string(getpid()) + ".pdf";

        std::ofstream html_file(temp_html);
        if (!html_file.is_open()) {
            std::cout << "500 Failed to create temp file" << std::endl;
            res.status = httplib::StatusCode::InternalServerError_500;
            res.set_content(R"({"error": "Failed to generate invoice"})", "application/json");
            return;
        }
        html_file << html;
        html_file.close();

        std::string cmd = "wkhtmltopdf --quiet --page-size A4 --margin-top 10 --margin-bottom 10 ";
        cmd += "--margin-left 5 --margin-right 5 ";
        cmd += "\"" + temp_html + "\" \"" + temp_pdf + "\" 2>/dev/null";

        int result = system(cmd.c_str());
        std::remove(temp_html.c_str());

        if (result != 0) {
            std::remove(temp_pdf.c_str());
            std::cout << "500 wkhtmltopdf failed" << std::endl;
            res.status = httplib::StatusCode::InternalServerError_500;
            res.set_content(R"({"error": "PDF generation failed"})", "application/json");
            return;
        }

        // Read and return PDF
        std::ifstream pdf_file(temp_pdf, std::ios::binary);
        if (!pdf_file.is_open()) {
            std::cout << "500 Failed to read PDF" << std::endl;
            std::remove(temp_pdf.c_str());
            res.status = httplib::StatusCode::InternalServerError_500;
            res.set_content(R"({"error": "Failed to read generated PDF"})", "application/json");
            return;
        }

        std::stringstream pdf_buffer;
        pdf_buffer << pdf_file.rdbuf();
        pdf_file.close();
        std::remove(temp_pdf.c_str());

        // Set status and Content-Type before adding Content-Disposition
        res.status = httplib::StatusCode::OK_200;
        res.set_content(pdf_buffer.str(), "application/pdf");
        if (individual_bill) {
            res.set_header("Content-Disposition", "inline; filename=\"rechnung_" + individual_bill->id + ".pdf\"");
        } else {
            res.set_header("Content-Disposition", "inline; filename=\"rechnung.pdf\"");
        }
        std::cout << " OK (PDF)" << std::endl;
    } else {
        // Return HTML invoice - no Content-Disposition needed, browser renders HTML automatically
        res.status = httplib::StatusCode::OK_200;
        res.set_content(html, "text/html");
        std::cout << " OK (HTML)" << std::endl;
    }
}

void handle_meters_api(const httplib::Request& req, httplib::Response& res) {
    std::cout << "[GET] /api/meters - ";

    // Extract email from X-User-Email header
    std::string email = req.get_header_value("X-User-Email");
    std::cout << "email: " << (email.empty() ? "(missing)" : email);

    if (email.empty()) {
        std::cout << " -> 401 Unauthorized" << std::endl;
        res.status = httplib::StatusCode::Unauthorized_401;
        res.set_content(R"({"error": "Missing X-User-Email header"})", "application/json");
        return;
    }

    // Resolve email to endpoint ID
    std::string endpoint_id = g_config.get_endpoint_for_email(email);
    std::cout << ", endpoint_id: " << (endpoint_id.empty() ? "(not found)" : endpoint_id);

    if (endpoint_id.empty()) {
        std::cout << " -> 403 Forbidden" << std::endl;
        res.status = httplib::StatusCode::Forbidden_403;
        res.set_content(R"({"error": "No endpoint configured for this email"})", "application/json");
        return;
    }

    // Check if virtual meter config is loaded
    if (!g_vcalc.is_enabled()) {
        std::cout << " -> 404 Not Found (no virtual meter config)" << std::endl;
        res.status = httplib::StatusCode::NotFound_404;
        res.set_content(R"({"error": "No virtual meter config loaded"})", "application/json");
        return;
    }

    // Get meter metadata
    const vzev::MeterMetadata* metadata = g_vcalc.get_config().get_meter_metadata(endpoint_id);
    if (!metadata) {
        std::cout << " -> 404 Not Found (meter not in config)" << std::endl;
        res.status = httplib::StatusCode::NotFound_404;
        res.set_content(R"({"error": "Meter not found in virtual meter config"})", "application/json");
        return;
    }

    // Look up data range for this meter
    const vzev::vzevdata* meter_data = g_collection.get_data(endpoint_id);
    time_t data_first = 0, data_last = 0;
    if (meter_data) {
        auto prod_ranges = meter_data->get_valid_ranges(true);
        auto use_ranges = meter_data->get_valid_ranges(false);
        for (const auto& r : prod_ranges) {
            time_t t = meter_data->index2epoch(std::get<0>(r));
            if (data_first == 0 || t < data_first) data_first = t;
            t = meter_data->index2epoch(std::get<1>(r));
            if (t > data_last) data_last = t;
        }
        for (const auto& r : use_ranges) {
            time_t t = meter_data->index2epoch(std::get<0>(r));
            if (data_first == 0 || t < data_first) data_first = t;
            t = meter_data->index2epoch(std::get<1>(r));
            if (t > data_last) data_last = t;
        }
    }

    // Build JSON response with proper formatting
    std::ostringstream json;
    json << "{"
         << "\"id\":\"" << json_escape(metadata->id) << "\","
         << "\"name\":\"" << json_escape(metadata->name) << "\","
         << "\"address\":\"" << json_escape(metadata->address) << "\","
         << "\"address_line2\":\"" << json_escape(metadata->address_line2) << "\"";
    if (!metadata->address_line3.empty()) {
        json << ",\"address_line3\":\"" << json_escape(metadata->address_line3) << "\"";
    }
    if (data_first > 0) {
        json << ",\"data_range\":{\"first_epoch\":" << data_first
             << ",\"last_epoch\":" << data_last << "}";
    }
    json << "}";

    std::cout << " -> OK" << std::endl;
    res.set_content(json.str(), "application/json");
}

void handle_qr_bill_api(const httplib::Request& req, httplib::Response& res) {
    std::cout << "[GET] /api/qr-bill - ";

    if (g_summed_config_path.empty()) {
        std::cout << "404 Not Found (no virtual meter config)" << std::endl;
        res.status = httplib::StatusCode::NotFound_404;
        res.set_content(R"({"error": "No virtual meter config loaded"})", "application/json");
        return;
    }

    if (!g_vcalc.is_enabled()) {
        if (!g_vcalc.load_config(g_summed_config_path)) {
            std::cout << "500 Internal Error (config load failed)" << std::endl;
            res.status = httplib::StatusCode::InternalServerError_500;
            res.set_content(R"({"error": "Failed to load virtual meter config"})", "application/json");
            return;
        }
    }

    // Extract email
    std::string email = req.get_header_value("X-User-Email");
    if (email.empty()) {
        std::cout << " -> 401" << std::endl;
        res.status = httplib::StatusCode::Unauthorized_401;
        res.set_content(R"({"error": "Missing X-User-Email header"})", "application/json");
        return;
    }

    std::string endpoint_id = g_config.get_endpoint_for_email(email);
    if (endpoint_id.empty()) {
        std::cout << " -> 403" << std::endl;
        res.status = httplib::StatusCode::Forbidden_403;
        res.set_content(R"({"error": "No endpoint configured for this email"})", "application/json");
        return;
    }

    // Parse time range
    time_t epoch = 0, to_epoch = 0;
    auto epoch_it = req.params.find("epoch");
    if (epoch_it != req.params.end()) epoch = std::stoll(epoch_it->second);
    auto to_it = req.params.find("to");
    if (to_it != req.params.end()) to_epoch = std::stoll(to_it->second);

    const vzev::vzevdata* summed_data = g_collection.get_data(g_vcalc.get_config().get_summed_meter_id());
    if (summed_data && epoch == 0) {
        auto ranges = summed_data->get_valid_ranges(true);
        if (!ranges.empty()) epoch = summed_data->index2epoch(std::get<0>(ranges[0]));
    }
    if (summed_data && to_epoch == 0) {
        auto ranges = summed_data->get_valid_ranges(true);
        if (!ranges.empty()) to_epoch = summed_data->index2epoch(std::get<1>(ranges.back()));
    }

    g_vcalc.calculate(g_collection, epoch, to_epoch);
    std::vector<vzev::MeterBill> bills = g_vcalc.generate_bills(epoch, to_epoch);
    const vzev::MeterBill* bill = nullptr;
    for (auto& b : bills) {
        if (b.id == endpoint_id) { bill = &b; break; }
    }
    if (!bill) {
        std::cout << " -> 404 (no bill found)" << std::endl;
        res.status = httplib::StatusCode::NotFound_404;
        res.set_content(R"({"error": "No payable bill found"})", "application/json");
        return;
    }

    // Credit balances are not payable; there is no QR bill to generate.
    if (!(bill->total_chf >= 0.01)) {
        std::cout << " -> 404 (no payable amount, credit balance)" << std::endl;
        res.status = httplib::StatusCode::NotFound_404;
        res.set_content(R"json({"error": "No payable amount (credit balance)"})json", "application/json");
        return;
    }

    std::string html = g_vcalc.format_qr_bill_html(*bill);
    if (html.empty()) {
        std::cout << " -> 500 (QR generation failed)" << std::endl;
        res.status = httplib::StatusCode::InternalServerError_500;
        res.set_content(R"({"error": "QR bill generation failed"})", "application/json");
        return;
    }

    std::cout << " -> OK" << std::endl;
    res.set_content(html, "text/html");
}

void handle_stats_api(const httplib::Request& req, httplib::Response& res) {
    std::cout << "[GET] /api/stats - ";

    if (g_summed_config_path.empty()) {
        std::cout << "404 Not Found (no virtual meter config)" << std::endl;
        res.status = httplib::StatusCode::NotFound_404;
        res.set_content(R"({"error": "No virtual meter config loaded"})", "application/json");
        return;
    }

    if (!g_vcalc.is_enabled()) {
        if (!g_vcalc.load_config(g_summed_config_path)) {
            std::cout << "500 Internal Error (config load failed)" << std::endl;
            res.status = httplib::StatusCode::InternalServerError_500;
            res.set_content(R"({"error": "Failed to load virtual meter config"})", "application/json");
            return;
        }
    }

    // Parse query parameters for time range
    time_t epoch = 0;
    time_t to_epoch = 0;

    auto epoch_it = req.params.find("epoch");
    if (epoch_it != req.params.end()) {
        epoch = std::stoll(epoch_it->second);
    }

    auto to_it = req.params.find("to");
    if (to_it != req.params.end()) {
        to_epoch = std::stoll(to_it->second);
    }

    // Get summed meter to determine available range if not specified
    const vzev::vzevdata* summed_data = g_collection.get_data(g_vcalc.get_config().get_summed_meter_id());
    if (summed_data && epoch == 0) {
        auto ranges = summed_data->get_valid_ranges(true);
        if (!ranges.empty()) {
            epoch = summed_data->index2epoch(std::get<0>(ranges[0]));
        }
    }
    if (summed_data && to_epoch == 0) {
        auto ranges = summed_data->get_valid_ranges(true);
        if (!ranges.empty()) {
            auto& last = ranges.back();
            to_epoch = summed_data->index2epoch(std::get<1>(last));
        }
    }

    // Calculate statistics
    g_vcalc.calculate(g_collection, epoch, to_epoch);
    vzev::CommunityStatistics stats = g_vcalc.generate_statistics();

    std::string json = g_vcalc.format_statistics_json(stats);

    std::cout << "OK (" << stats.meter_stats.size() << " meters)" << std::endl;
    res.set_content(json, "application/json");
}

void handle_intervals_api(const httplib::Request& req, httplib::Response& res) {
    std::cout << "[GET] /api/intervals - ";

    if (g_summed_config_path.empty()) {
        std::cout << "404 Not Found (no virtual meter config)" << std::endl;
        res.status = httplib::StatusCode::NotFound_404;
        res.set_content(R"({"error": "No virtual meter config loaded"})", "application/json");
        return;
    }

    if (!g_vcalc.is_enabled()) {
        if (!g_vcalc.load_config(g_summed_config_path)) {
            std::cout << "500 Internal Error (config load failed)" << std::endl;
            res.status = httplib::StatusCode::InternalServerError_500;
            res.set_content(R"({"error": "Failed to load virtual meter config"})", "application/json");
            return;
        }
    }

    // Parse query parameters for time range
    time_t epoch = 0;
    time_t to_epoch = 0;

    auto epoch_it = req.params.find("epoch");
    if (epoch_it != req.params.end()) {
        epoch = std::stoll(epoch_it->second);
    }

    auto to_it = req.params.find("to");
    if (to_it != req.params.end()) {
        to_epoch = std::stoll(to_it->second);
    }

    // Get summed meter to determine available range if not specified
    const vzev::vzevdata* summed_data = g_collection.get_data(g_vcalc.get_config().get_summed_meter_id());
    if (summed_data && epoch == 0) {
        auto ranges = summed_data->get_valid_ranges(true);
        if (!ranges.empty()) {
            epoch = summed_data->index2epoch(std::get<0>(ranges[0]));
        }
    }
    if (summed_data && to_epoch == 0) {
        auto ranges = summed_data->get_valid_ranges(true);
        if (!ranges.empty()) {
            auto& last = ranges.back();
            to_epoch = summed_data->index2epoch(std::get<1>(last));
        }
    }

    // Calculate virtual meter data
    g_vcalc.calculate(g_collection, epoch, to_epoch);

    std::string json = g_vcalc.format_intervals_json();

    std::cout << "OK (" << json.length() << " bytes)" << std::endl;
    res.set_content(json, "application/json");
}

int main(int argc, char** argv) {
    const char* data_folder = "./data";
    const char* config_file = "./vzev_config.txt";
    int port = 9081;

    // Parse command line arguments
    for (int i = 1; i < argc; i++) {
        std::string arg = argv[i];
        if (arg == "--data-folder" && i + 1 < argc) {
            data_folder = argv[++i];
        } else if (arg == "--config" && i + 1 < argc) {
            config_file = argv[++i];
        } else if (arg == "--summed-config" && i + 1 < argc) {
            g_summed_config_path = argv[++i];
        } else if (arg == "--port" && i + 1 < argc) {
            port = std::stoi(argv[++i]);
        }
    }

    // Load configuration
    if (!g_config.load(config_file)) {
        std::cout << "Loaded config from " << config_file << " (0 mappings)" << std::endl;
    } else {
        std::cout << "Loaded config from " << config_file << " (" << g_config.size() << " mappings)" << std::endl;
    }

    // Load data
    if (!g_collection.load_folder(data_folder)) {
        std::cerr << "Error loading data from " << data_folder << std::endl;
        return 1;
    }

    std::cout << "Loaded data from " << data_folder << std::endl;
    g_collection.print_endpoints();

    // Auto-load billing.json if --summed-config not specified
    if (g_summed_config_path.empty()) {
        g_summed_config_path = find_billing_config();
    }

    httplib::Server svr;

    // Set up logging
    svr.set_logger(log_request);
    svr.set_error_logger(log_error);

    // Static file handler for all /static/* paths with gzip support
    svr.Get(R"(^(/static/.*)$)", [](const httplib::Request& req, httplib::Response& res) {
        std::cout << "[GET] " << req.path << " -> ";

        // Check if client accepts compression encoding
        std::string accept_encoding = req.get_header_value("Accept-Encoding");

        // Map /static/* to ./static_html/*
        std::string file_path = "./static_html" + req.path.substr(7);  // Skip "/static/"

        // For JS/CSS files, try pre-compressed versions first
        bool accept_gzip = accept_encoding.find("gzip") != std::string::npos;
        bool accept_br = accept_encoding.find("br") != std::string::npos;
        bool is_compressible = req.path.find(".js") != std::string::npos ||
                               req.path.find(".css") != std::string::npos;

        // Priority: brotli > gzip, check brotli first if client accepts it
        if (is_compressible && accept_br) {
            std::ifstream f_br(file_path + ".br", std::ios::binary);
            if (f_br.good()) {
                std::stringstream buffer;
                buffer << f_br.rdbuf();
                res.set_content(buffer.str(), get_mime_type(req.path));
                res.set_header("Cache-Control", "max-age=3600, must-revalidate");
                res.set_header("Content-Encoding", "br");
                res.status = httplib::StatusCode::OK_200;
                std::cout << "OK (brotli)" << std::endl;
                return;
            }
        }

        if (is_compressible && accept_gzip) {
            std::ifstream f_gz(file_path + ".gz", std::ios::binary);
            if (f_gz.good()) {
                std::stringstream buffer;
                buffer << f_gz.rdbuf();
                res.set_content(buffer.str(), get_mime_type(req.path));
                res.set_header("Cache-Control", "max-age=3600, must-revalidate");
                res.set_header("Content-Encoding", "gzip");
                res.status = httplib::StatusCode::OK_200;
                std::cout << "OK (gzipped)" << std::endl;
                return;
            }
        }

        // Fall back to regular file
        std::ifstream f(file_path, std::ios::binary);
        if (!f.good()) {
            std::cout << "404 Not Found" << std::endl;
            res.status = 404;
            res.set_content("Not Found", "text/plain");
            return;
        }

        std::stringstream buffer;
        buffer << f.rdbuf();
        res.set_content(buffer.str(), get_mime_type(req.path));
        res.set_header("Cache-Control", "max-age=3600, must-revalidate");
        res.status = httplib::StatusCode::OK_200;
        std::cout << "OK" << std::endl;
    });

    // Load virtual meter config if specified
    if (!g_summed_config_path.empty()) {
        if (g_vcalc.load_config(g_summed_config_path)) {
            std::cout << "Loaded virtual meter config: " << g_summed_config_path
                      << " (" << g_vcalc.get_config().get_meter_count() << " meters)" << std::endl;
        }
    }

    // Routes
    svr.Get("/", handle_index);
    svr.Get("/api/data", handle_data_api);
    svr.Get("/api/invoice", handle_invoice_api);
    svr.Get("/api/meters", handle_meters_api);
    svr.Get("/api/stats", handle_stats_api);
    svr.Get("/api/intervals", handle_intervals_api);
    svr.Get("/api/qr-bill", handle_qr_bill_api);

    std::cout << "Starting server on port " << port << std::endl;
    svr.listen("0.0.0.0", port);

    return 0;
}
