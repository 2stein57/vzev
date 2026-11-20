/*
 * Copyright (c) 2026 Thomas Meyer <thomas@familiemeyer.ch>
 * SPDX-License-Identifier: MIT
 */
#include "endpoint_config.h"
#include "vzevdata_collection.h"
#include "virtual_meter.h"
#include <cstdio>
#include <ctime>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <fstream>
#include <iomanip>


int main(int argc, char** argv) {
    const char* data_folder = "./data";
    const char* config_file = "leg_config.json";  // Auto-load leg_config.json if exists
    const char* csv_output_file = "";
    const char* bill_output_file = "";
    const char* invoice_html_file = "";
    const char* invoice_pdf_file = "";
    const char* invoice_pdfs_dir = "";
    const char* meter_id = "";
    bool show_bill = false;
    bool show_deviation = false;
    time_t epoch = 0;
    time_t to_epoch = 0;
    std::string alloc_mode = "A";

    // Parse command line arguments
    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--data-folder") == 0 && i + 1 < argc) {
            data_folder = argv[++i];
        } else if (strcmp(argv[i], "--config") == 0 && i + 1 < argc) {
            config_file = argv[++i];
        } else if (strcmp(argv[i], "--output") == 0 && i + 1 < argc) {
            csv_output_file = argv[++i];
        } else if (strcmp(argv[i], "--bill") == 0 && i + 1 < argc) {
            bill_output_file = argv[++i];
        } else if (strcmp(argv[i], "--invoice-html") == 0 && i + 1 < argc) {
            invoice_html_file = argv[++i];
        } else if (strcmp(argv[i], "--invoice-pdf") == 0 && i + 1 < argc) {
            invoice_pdf_file = argv[++i];
        } else if (strcmp(argv[i], "--invoice-pdfs-dir") == 0 && i + 1 < argc) {
            invoice_pdfs_dir = argv[++i];
        } else if (strcmp(argv[i], "--meter-id") == 0 && i + 1 < argc) {
            meter_id = argv[++i];
        } else if (strcmp(argv[i], "--show-bill") == 0) {
            show_bill = true;
        } else if (strcmp(argv[i], "--show-deviation") == 0) {
            show_deviation = true;
        } else if (strcmp(argv[i], "--epoch") == 0 && i + 1 < argc) {
            epoch = std::stoll(argv[++i]);
        } else if (strcmp(argv[i], "--to") == 0 && i + 1 < argc) {
            to_epoch = std::stoll(argv[++i]);
        } else if (strcmp(argv[i], "--alloc") == 0 && i + 1 < argc) {
            alloc_mode = argv[++i];
            if (alloc_mode != "A" && alloc_mode != "a" && alloc_mode != "pro_rata"
                && alloc_mode != "B" && alloc_mode != "b" && alloc_mode != "self_first") {
                fprintf(stderr, "# Unknown allocation mode \"%s\" (expected A or B)\n", alloc_mode.c_str());
                return 1;
            }
        } else if (strcmp(argv[i], "--help") == 0) {
            fprintf(stderr, "Usage: %s [options]\n", argv[0]);
            fprintf(stderr, "Options:\n");
            fprintf(stderr, "  --data-folder PATH    Path to XML data folder (default: ./data)\n");
            fprintf(stderr, "  --config PATH        Path to virtual meter JSON config\n");
            fprintf(stderr, "  --output PATH         Output CSV file for interval data\n");
            fprintf(stderr, "  --bill PATH           Output bill text file for the period\n");
            fprintf(stderr, "  --invoice-html PATH   Output styled HTML invoice for the period\n");
            fprintf(stderr, "  --invoice-pdf PATH    Output styled PDF invoice for the period\n");
            fprintf(stderr, "  --invoice-pdfs-dir DIR Output individual PDF invoices for all meters to directory\n");
            fprintf(stderr, "  --meter-id ID         Generate individual bill for specific meter ID\n");
            fprintf(stderr, "  --show-bill           Print bill to stdout\n");
            fprintf(stderr, "  --show-deviation      Print deviation/overpayment analysis to stdout\n");
            fprintf(stderr, "  --epoch SECONDS       Start timestamp (Unix epoch)\n");
            fprintf(stderr, "  --to SECONDS          End timestamp (Unix epoch)\n");
            fprintf(stderr, "  --alloc A|B           Internal energy allocation: A pro-rata (default), B self-consumption first\n");
            fprintf(stderr, "  --help                Show this help\n");
            return 0;
        }
    }

    vzev::VirtualMeterCalculator vcalc;

    // Determine which config file to use (explicit override or default billing.json)
    std::string config_to_load = config_file ? config_file : "";
    if (config_to_load.empty()) {
        std::ifstream test("leg_config.json");
        if (test.good()) {
            config_to_load = "leg_config.json";
            test.close();
        }
    }

    // Load virtual meter config if found
    if (!config_to_load.empty()) {
        if (vcalc.load_config(config_to_load)) {
            fprintf(stderr, "# Loaded virtual meter config: %s (%zu meters)\n",
                    config_to_load.c_str(), vcalc.get_config().get_meter_count());
        } else {
            fprintf(stderr, "# Failed to load virtual meter config from %s\n", config_to_load.c_str());
            return 1;
        }

        vcalc.set_billing_model(vzev::BillingModel::LEG);
        fprintf(stderr, "# Billing model: LEG (lokale energie gemeinschaft)\n");
        if (alloc_mode == "B" || alloc_mode == "b" || alloc_mode == "self_first") {
            vcalc.set_alloc_mode(vzev::AllocMode::SELF_FIRST);
            fprintf(stderr, "# Allocation mode: B (self-consumption first, surplus pooled)\n");
        } else {
            vcalc.set_alloc_mode(vzev::AllocMode::PRO_RATA);
            fprintf(stderr, "# Allocation mode: A (pro-rata)\n");
        }
    } else {
        fprintf(stderr, "# No virtual meter config specified, using --config required\n");
        return 1;
    }

    // Load data
    vzev::vzevdata_collection coll;
    if (!coll.load_folder(data_folder)) {
        fprintf(stderr, "# Error loading data from %s\n", data_folder);
        return 1;
    }

    fprintf(stderr, "# Loaded data from %s\n", data_folder);

    // Get reference meter to determine available range if not specified.
    // VZEV uses the summed meter; LEG has no summed meter, so use the first pool meter.
    const vzev::vzevdata* ref_data = nullptr;
    if (vcalc.get_config().has_summed_meter_id()) {
        ref_data = coll.get_data(vcalc.get_config().get_summed_meter_id());
        if (!ref_data) {
            fprintf(stderr, "# Summed meter not found in data\n");
            return 1;
        }
    } else {
        const auto& meters = vcalc.get_config().get_all_meters();
        if (meters.empty()) {
            fprintf(stderr, "# No meters in config\n");
            return 1;
        }
        ref_data = coll.get_data(meters[0].id);
        if (!ref_data) {
            fprintf(stderr, "# Reference meter %s not found in data\n", meters[0].id.c_str());
            return 1;
        }
    }
    const vzev::vzevdata* summed_data = ref_data;

    // If no time range specified, get all valid data
    if (epoch == 0) {
        auto ranges = summed_data->get_valid_ranges(true);
        if (!ranges.empty()) {
            epoch = summed_data->index2epoch(std::get<0>(ranges[0]));
        }
    }
    if (to_epoch == 0) {
        auto ranges = summed_data->get_valid_ranges(true);
        if (!ranges.empty()) {
            auto& last = ranges.back();
            to_epoch = summed_data->index2epoch(std::get<1>(last));
        }
    }

    // Calculate virtual meter data

    fprintf(stderr, "# calling calculate()...\n");
    vcalc.calculate(coll, epoch, to_epoch);
    fprintf(stderr, "# calculate() done, calling checks()...\n");

    vcalc.checks();
    fprintf(stderr, "# checks() done\n");

    // Export to CSV if requested
    if (csv_output_file && csv_output_file[0] != '\0') {
        vcalc.export_csv(csv_output_file);
    }

    // Generate and output bill if requested
    if (bill_output_file && bill_output_file[0] != '\0') {
        std::string bill_text = vcalc.format_bill(epoch, to_epoch);
        std::ofstream bill_file(bill_output_file);
        if (bill_file.is_open()) {
            bill_file << bill_text;
            fprintf(stderr, "# Bill written to %s\n", bill_output_file);
        } else {
            fprintf(stderr, "# Failed to write bill to %s\n", bill_output_file);
        }
    }

    // Show bill on stdout if requested
    if (show_bill) {
        std::cout << vcalc.format_bill(epoch, to_epoch);
    }

    // Show deviation analysis on stdout if requested
    if (show_deviation) {
        vzev::DeviationResult dev = vcalc.calculate_deviation();
        std::cout << vcalc.format_deviation_report(dev);
    }

    // Generate styled HTML invoice if requested
    if (invoice_html_file && invoice_html_file[0] != '\0') {
        // Check if individual meter specified via --meter-id
        if (meter_id && meter_id[0] != '\0') {
            std::vector<vzev::MeterBill> bills = vcalc.generate_bills(epoch, to_epoch);
            bool found = false;
            for (const auto& bill : bills) {
                if (bill.id == meter_id) {
                    std::string invoice_html = vcalc.format_individual_bill_html(bill, epoch, to_epoch);
                    std::ofstream html_file(invoice_html_file);
                    if (html_file.is_open()) {
                        html_file << invoice_html;
                        fprintf(stderr, "# Individual invoice HTML written to %s\n", invoice_html_file);
                    } else {
                        fprintf(stderr, "# Failed to write individual invoice HTML to %s\n", invoice_html_file);
                    }
                    found = true;
                    break;
                }
            }
            if (!found) {
                fprintf(stderr, "# Meter ID %s not found in billing config\n", meter_id);
            }
        } else {
            std::string invoice_html = vcalc.format_invoice_html(epoch, to_epoch);
            std::ofstream html_file(invoice_html_file);
            if (html_file.is_open()) {
                html_file << invoice_html;
                fprintf(stderr, "# Invoice HTML written to %s\n", invoice_html_file);
            } else {
                fprintf(stderr, "# Failed to write invoice HTML to %s\n", invoice_html_file);
            }
        }
    }

    // Generate individual PDF invoices for all meters in a directory
    if (invoice_pdfs_dir && invoice_pdfs_dir[0] != '\0') {
        std::vector<vzev::MeterBill> bills = vcalc.generate_bills(epoch, to_epoch);
        if (bills.empty()) {
            fprintf(stderr, "# No bills generated\n");
        } else {
            // Create directory if it doesn't exist
            std::string mkdir_cmd = "mkdir -p \"" + std::string(invoice_pdfs_dir) + "\"";
            system(mkdir_cmd.c_str());

            // Determine period string for filename (e.g., JulOct26)
            struct tm tm_start;
            localtime_r(&epoch, &tm_start);
            struct tm tm_end;
            localtime_r(&to_epoch, &tm_end);

            const char* months[] = {"Jan", "Feb", "Mar", "Apr", "May", "Jun",
                                    "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"};
            char period_str[32];
            snprintf(period_str, sizeof(period_str), "%s%s%02d",
                     months[tm_start.tm_mon], months[tm_end.tm_mon],
                     (tm_end.tm_year + 1900) % 100);

            for (const auto& bill : bills) {
                // Get last 6 digits of meter ID
                std::string id_suffix = bill.id;
                if (id_suffix.length() > 6) {
                    id_suffix = id_suffix.substr(id_suffix.length() - 6);
                }

                std::string output_path = std::string(invoice_pdfs_dir) + "/" + period_str + "_" + id_suffix + ".pdf";

                if (!vcalc.generate_individual_invoice_pdf(output_path, bill, epoch, to_epoch)) {
                    fprintf(stderr, "# Failed to generate invoice PDF for %s (%s)\n", bill.name.c_str(), bill.id.c_str());
                } else {
                    fprintf(stderr, "# Generated %s\n", output_path.c_str());
                }
            }
        }
    }

    // Generate styled PDF invoice if requested
    if (invoice_pdf_file && invoice_pdf_file[0] != '\0') {
        // Check if individual meter specified via --meter-id
        if (meter_id && meter_id[0] != '\0') {
            std::vector<vzev::MeterBill> bills = vcalc.generate_bills(epoch, to_epoch);
            bool found = false;
            for (const auto& bill : bills) {
                if (bill.id == meter_id) {
                    if (!vcalc.generate_individual_invoice_pdf(invoice_pdf_file, bill, epoch, to_epoch)) {
                        fprintf(stderr, "# Failed to generate individual invoice PDF\n");
                    }
                    found = true;
                    break;
                }
            }
            if (!found) {
                fprintf(stderr, "# Meter ID %s not found in billing config\n", meter_id);
            }
        } else {
            if (!vcalc.generate_invoice_pdf(invoice_pdf_file, epoch, to_epoch)) {
                fprintf(stderr, "# Failed to generate invoice PDF\n");
            }
        }
    }

    return 0;
}