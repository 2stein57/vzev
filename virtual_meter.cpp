/*
 * Copyright (c) 2026 Thomas Meyer <thomas@familiemeyer.ch>
 * SPDX-License-Identifier: MIT
 */
#include "virtual_meter.h"
#include <fstream>
#include <sstream>
#include <iomanip>
#include <cstring>
#include <cstdlib>
#include <cstdio>
#include <cmath>
#include <unistd.h>
#include <algorithm>

namespace vzev {

// Simple JSON value extraction helpers
static std::string json_extract_string(const std::string& json, const std::string& key) {
    auto pos = json.find("\"" + key + "\"");
    if (pos == std::string::npos) return {};

    pos = json.find(':', pos);
    if (pos == std::string::npos) return {};

    // Skip whitespace
    ++pos;
    while (pos < json.size() && std::isspace((unsigned char)json[pos])) ++pos;

    // Find value (expecting quoted string)
    if (json[pos] != '"') return {};
    ++pos;
    auto end = json.find('"', pos);
    if (end == std::string::npos) return {};

    return json.substr(pos, end - pos);
}

// Extract a numeric value for JSON
static double json_extract_number(const std::string& json, const std::string& key) {
    auto pos = json.find("\"" + key + "\"");
    if (pos == std::string::npos) return 0.0;

    pos = json.find(':', pos);
    if (pos == std::string::npos) return 0.0;

    // Skip whitespace
    ++pos;
    while (pos < json.size() && std::isspace((unsigned char)json[pos])) ++pos;

    // Find end of number (comma, closing brace, or whitespace)
    size_t end = pos;
    while (end < json.size() &&
           (json[end] == '-' || json[end] == '+' ||
            (json[end] >= '0' && json[end] <= '9') ||
            json[end] == '.' || json[end] == 'e' || json[end] == 'E')) {
        ++end;
    }

    return std::stod(json.substr(pos, end - pos));
}

// Extract array content for JSON arrays
static std::string json_extract_array(const std::string& json, const std::string& key) {
    auto pos = json.find("\"" + key + "\"");
    if (pos == std::string::npos) return {};

    pos = json.find('[', pos);
    if (pos == std::string::npos) return {};

    // Find matching closing bracket
    int depth = 1;
    size_t end = pos + 1;
    while (end < json.size() && depth > 0) {
        if (json[end] == '[' || json[end] == '{') ++depth;
        else if (json[end] == ']' || json[end] == '}') --depth;
        ++end;
    }

    return json.substr(pos, end - pos);
}

// Parse a single meter JSON object from array - handles "key": "value" pairs separated by commas
static MeterMetadata parse_meter_object(const std::string& obj) {
    MeterMetadata m;
    size_t pos = 1; // Skip opening '{'

    // Find each key-value pair
    while (pos < obj.size()) {
        // Find key
        size_t key_start = obj.find('"', pos);
        if (key_start == std::string::npos) break;

        size_t key_end = obj.find('"', key_start + 1);
        if (key_end == std::string::npos) break;

        std::string key = obj.substr(key_start + 1, key_end - key_start - 1);

        // Find colon
        size_t colon_pos = obj.find(':', key_end);
        if (colon_pos == std::string::npos) break;

        // Skip whitespace
        size_t val_start = colon_pos + 1;
        while (val_start < obj.size() && std::isspace((unsigned char)obj[val_start])) ++val_start;

        // Find value (expect quoted string)
        if (val_start < obj.size() && obj[val_start] == '"') {
            size_t val_end = obj.find('"', val_start + 1);
            if (val_end != std::string::npos) {
                std::string value = obj.substr(val_start + 1, val_end - val_start - 1);
                if (key == "id") m.id = value;
                else if (key == "name") m.name = value;
                else if (key == "address") m.address = value;
                else if (key == "address_line2") m.address_line2 = value;
                else if (key == "address_line3") m.address_line3 = value;
                pos = val_end + 1;
                continue;
            }
        }

        pos = key_end + 1;
    }

    return m;
}

bool VirtualMeterConfig::load(const std::string& config_path) {
    std::ifstream f(config_path);
    if (!f.is_open()) {
        fprintf(stderr, "# Failed to open config: %s\n", config_path.c_str());
        return false;
    }

    std::stringstream buffer;
    buffer << f.rdbuf();
    std::string content = buffer.str();

    // Extract summed_meter_id (optional for LEG mode — LEG has no summed meter)
    summed_meter_id_ = json_extract_string(content, "summed_meter_id");

    // Extract pricing rates (optional, defaults to 0.0)
    grid_consumption_rate_ = json_extract_number(content, "grid_consumption_rate");
    internal_rate_ = json_extract_number(content, "internal_rate");
    grid_feedin_rate_ = json_extract_number(content, "grid_feedin_rate");

    // Extract monthly fees (optional, defaults to 0.0)
    monthly_fee_ = json_extract_number(content, "monthly_fee");
    vzev_share_fee_ = json_extract_number(content, "vzev_share_fee");
    billing_cost_ = json_extract_number(content, "billing_cost");

    // LEG pricing (optional, only used when billing_model_ == LEG)
    leg_draw_rate_ = json_extract_number(content, "leg_draw_rate");
    leg_feedin_rate_ = json_extract_number(content, "leg_feedin_rate");

    // Billing model (optional, defaults to VZEV)
    std::string model_str = json_extract_string(content, "billing_model");
    if (model_str == "leg" || model_str == "LEG") {
        billing_model_ = BillingModel::LEG;
    } else {
        billing_model_ = BillingModel::VZEV;
    }

    // Extract creditor info for Swiss QR Bill (optional)
    creditor_name_      = json_extract_string(content, "creditor_name");
 creditor_street_ = json_extract_string(content, "creditor_street");
 creditor_house_ = json_extract_string(content, "creditor_house");
 creditor_postcode_ = json_extract_string(content, "creditor_postcode");
 creditor_city_ = json_extract_string(content, "creditor_city");
    creditor_country_   = json_extract_string(content, "creditor_country");
    creditor_iban_      = json_extract_string(content, "creditor_iban");


    // Extract meters array
    std::string meters_array = json_extract_array(content, "meters");
    if (meters_array.empty()) {
        fprintf(stderr, "# Missing meters array in config\n");
        return false;
    }

    fprintf(stderr, "# Rates: grid=%.2f, internal=%.2f, feedin=%.2f CHF/kWh\n",
            grid_consumption_rate_, internal_rate_, grid_feedin_rate_);

    // Parse each meter object in the array
    individual_meters_.clear();
    meter_index_.clear();

    size_t pos = 1; // Skip opening '['
    while (pos < meters_array.size()) {
        // Find next object
        size_t obj_start = meters_array.find('{', pos);
        if (obj_start == std::string::npos) break;

        // Find matching closing brace
        int depth = 1;
        size_t obj_end = obj_start + 1;
        while (obj_end < meters_array.size() && depth > 0) {
            if (meters_array[obj_end] == '{') ++depth;
            else if (meters_array[obj_end] == '}') --depth;
            ++obj_end;
        }

        std::string obj = meters_array.substr(obj_start, obj_end - obj_start);
        MeterMetadata m = parse_meter_object(obj);

        if (!m.id.empty()) {
            meter_index_[m.id] = individual_meters_.size();
            individual_meters_.push_back(m);
        }

        pos = obj_end;
    }

    fprintf(stderr, "# Loaded virtual meter config: summed_id=%s, individual_meters=%zu\n",
            summed_meter_id_.c_str(), individual_meters_.size());

    return true;
}

const MeterMetadata* VirtualMeterConfig::get_meter_metadata(const std::string& id) const {
    auto it = meter_index_.find(id);
    if (it != meter_index_.end() && it->second < individual_meters_.size()) {
        return &individual_meters_[it->second];
    }
    return nullptr;
}

int VirtualMeterConfig::get_billing_months(time_t start_epoch, time_t end_epoch) const {
    int count = 0;

    // Start from the beginning of the start month (local time)
    struct tm tm_iter;
    localtime_r(&start_epoch, &tm_iter);
    tm_iter.tm_mday = 1;
    tm_iter.tm_hour = 0;
    tm_iter.tm_min = 0;
    tm_iter.tm_sec = 0;
    tm_iter.tm_isdst = -1;

    struct tm tm_end;
    localtime_r(&end_epoch, &tm_end);

    while (true) {
        time_t month_start = mktime(&tm_iter);

        // Calculate the start of the next month
        struct tm tm_next = tm_iter;
        tm_next.tm_mon++;
        if (tm_next.tm_mon > 11) {
            tm_next.tm_mon = 0;
            tm_next.tm_year++;
        }
        time_t month_end = mktime(&tm_next);

        // Compute overlap of [start_epoch, end_epoch] with [month_start, month_end)
        time_t overlap_start = std::max(start_epoch, month_start);
        time_t overlap_end = std::min(end_epoch, month_end);

        if (overlap_end > overlap_start) {
            double overlap_days = (double)(overlap_end - overlap_start) / 86400.0;
            if (overlap_days > 1.0) {
                count++;
            }
        }

        // Advance to next month
        tm_iter = tm_next;

        // Stop when past the end month
        if (tm_iter.tm_year > tm_end.tm_year ||
            (tm_iter.tm_year == tm_end.tm_year && tm_iter.tm_mon > tm_end.tm_mon)) {
            break;
        }
    }

    return (count > 0) ? count : 1;
}

bool VirtualMeterCalculator::load_config(const std::string& config_path) {
    return config_.load(config_path);
}

std::vector<IntervalResult>& VirtualMeterCalculator::calculate(
    const vzevdata_collection& collection,
    time_t start,
    time_t end
) {
    res_.clear();
    dc_ = &collection;

    if (!is_enabled()) return res_;

    // Reference meter for base epoch and valid ranges.
    // VZEV: the summed meter. LEG: no summed meter exists — use the first pool meter.
    const vzevdata* ref_data = nullptr;
    if (config_.has_summed_meter_id()) {
        ref_data = dc_->get_data(config_.get_summed_meter_id());
        if (!ref_data) {
            fprintf(stderr, "# Summed meter not found: %s\n", config_.get_summed_meter_id().c_str());
            return res_;
        }
    } else {
        const auto& meters = config_.get_all_meters();
        if (meters.empty()) {
            fprintf(stderr, "# No meters in config\n");
            return res_;
        }
        ref_data = dc_->get_data(meters[0].id);
        if (!ref_data) {
            fprintf(stderr, "# Reference meter not found: %s\n", meters[0].id.c_str());
            return res_;
        }
    }
    const vzevdata* summed_data = ref_data;

    // Store base epoch for consistent timestamp calculations
    time_t base_epoch = summed_data->BaseEpoch();

    // Get valid ranges and determine calculation bounds
    start_idx_ = (int)((start - base_epoch) / 900);
    end_idx_ = (int)((end - base_epoch + 899) / 900);  // round up to include partial last slot

    // Store the aligned start time for offset calculations
    // When calculating, res_[i] corresponds to slot (start_idx_ + i)
    start_ = base_epoch + (time_t)start_idx_ * 900;
    end_ = base_epoch + (time_t)end_idx_ * 900;

    // Get the data pointers for the requested range (using aligned times)
    summed_prod_ = summed_data->get_proddata(start_, end_);
    summed_cons_ = summed_data->get_usedata(start_, end_);

    if (!summed_prod_ || !summed_cons_) {
        fprintf(stderr, "# No data in requested range for summed meter\n");
        return res_;
    }

    int num_slots = end_idx_ - start_idx_;
    res_.reserve(num_slots);

    const auto &imeters = config_.get_all_meters();
    n_meters_ = imeters.size();
    pdata_.clear();
    cdata_.clear();
    vdata_.clear();

    for (const auto& m : imeters) {
        const vzevdata* d = collection.get_data(m.id);
        if (d) {
            const uint16_t *p = d->get_proddata(start_, end_);
            if(p == nullptr) {
                fprintf(stderr, "# No proddata in requested range for meter %s\n",m.id.c_str());
                return res_;
            }
            pdata_.push_back(p);
            p = d->get_usedata(start_, end_);
            if(p == nullptr) {
                fprintf(stderr, "# No usedata in requested range for meter %s\n",m.id.c_str());
                return res_;
            }
            cdata_.push_back(p);
            vdata_.push_back(d);
        }
    }

    // Use summed meter's base epoch for all timestamp calculations (consistent)
    for (int i = 0; i < num_slots; i++) {
        IntervalResult r{};
        r.timestamp = base_epoch + (time_t)(start_idx_ + i) * 900;

        // sum of all meters, prod, cons
        for(int j = 0; j < n_meters_; j++) {
            // 65535 marks a missing readout: must not be added to the sums
            if (pdata_[j][i] != 65535) r.prod_sum += pdata_[j][i];
            if (cdata_[j][i] != 65535) r.cons_sum += cdata_[j][i];
        }

        r.int_energy = std::min(r.prod_sum, r.cons_sum);
        if(r.prod_sum>=r.cons_sum) r.relative_int_cons = 1.0;
        else r.relative_int_cons = (float)r.prod_sum / (float)r.cons_sum;

        if(r.cons_sum>=r.prod_sum) r.relative_int_prod = 1.0;
        else r.relative_int_prod = (float)r.cons_sum / (float)r.prod_sum;

        res_.push_back(r);
    }

    // Precompute per-meter, per-slot internal allocation for the selected mode.
    int_prod_.assign(n_meters_, std::vector<float>(num_slots, 0.0f));
    int_cons_.assign(n_meters_, std::vector<float>(num_slots, 0.0f));

    // Scheme A (default): uniform pro-rata factors. Must reproduce the historical
    // behaviour exactly (relative_int_* already computed above from sums).
    if (alloc_mode_ == AllocMode::PRO_RATA) {
        for (int j = 0; j < n_meters_; j++) {
            for (int i = 0; i < num_slots; i++) {
                uint16_t p = pdata_[j][i], c = cdata_[j][i];
                if (p == 65535) int_prod_[j][i] = -1.0f;
                else int_prod_[j][i] = (float)p * res_[i].relative_int_prod;
                if (c == 65535) int_cons_[j][i] = -1.0f;
                else int_cons_[j][i] = (float)c * res_[i].relative_int_cons;
            }
        }
    }
    // Scheme B: own generation first, then pro-rata share of the leftover pool.
    else {
        for (int i = 0; i < num_slots; i++) {
            float surplus[64] = {0}, shortfall[64] = {0};
            float S = 0, D = 0;   // total leftover supply (surplus) and demand (shortfall)
            for (int j = 0; j < n_meters_; j++) {
                uint16_t p = pdata_[j][i], c = cdata_[j][i];
                if (p == 65535 || c == 65535) {
                    int_prod_[j][i] = -1.0f;
                    int_cons_[j][i] = -1.0f;
                    continue;
                }
                float self = std::min((float)p, (float)c);
                surplus[j] = (float)p - self;
                shortfall[j] = (float)c - self;
                S += surplus[j];
                D += shortfall[j];
            }
            float pool = std::min(S, D);          // leftover energy actually exchangeable
            float s_ratio = (S > 0) ? pool / S : 0.0f;  // pool != S in deficit, so some fed out
            float d_ratio = (D > 0) ? pool / D : 0.0f;  // pool != D in surplus, so some drawn from grid
            for (int j = 0; j < n_meters_; j++) {
                uint16_t p = pdata_[j][i], c = cdata_[j][i];
                if (p == 65535 || c == 65535) continue;
                float self = std::min((float)p, (float)c);
                int_prod_[j][i] = self + surplus[j] * s_ratio;   // own + pro-rata of pool
                int_cons_[j][i] = self + shortfall[j] * d_ratio;
            }
        }
    }

    return res_;
}

void VirtualMeterCalculator::checks()
{
    // LEG mode has no summed meter to compare against — skip the check.
    if (!config_.has_summed_meter_id()) return;

    int num_slots = end_idx_ - start_idx_;
    for (int i = 0; i < num_slots; i++) {
        int prod = get_prod_sum(res_[i].timestamp);
        int cons = get_cons_sum(res_[i].timestamp);

        int pe = 0;
        int ce = 0;
        if(prod>cons) pe=prod-cons;
        else ce = cons-prod;

        if(summed_prod_[i] != pe) {
            printf("mismatch prod at %s sum: %d me: %d\n",convert_toisotime(res_[i].timestamp).c_str(),summed_prod_[i],pe);
        }
        if(summed_cons_[i] != ce) {
            printf("mismatch cons at %s sum: %d me: %d\n",convert_toisotime(res_[i].timestamp).c_str(),summed_cons_[i],ce);
        }
    }
}

DeviationResult VirtualMeterCalculator::calculate_deviation() {
    DeviationResult dev{};

    // Guard: need calculated data to proceed
    if (!dc_ || res_.empty() || !summed_prod_ || !summed_cons_) {
        fprintf(stderr, "# Warning: calculate_deviation() called without valid data\n");
        return dev;
    }

    int num_slots = end_idx_ - start_idx_;
    for (int i = 0; i < num_slots; i++) {
        int prod = get_prod_sum(res_[i].timestamp);
        int cons = get_cons_sum(res_[i].timestamp);

        // Skip if no valid data for this interval
        // Skip intervals with missing data
        if (prod == MISSING_DATA || cons == MISSING_DATA) continue;

        int expected_prod = 0;   // What we expect to be fed to grid (excess production)
        int expected_cons = 0;   // What we expect to draw from grid (uncovered consumption)

        // Calculate expected grid interaction: if prod > cons -> export to grid, else import from grid
        if(prod>cons) expected_prod = prod - cons;
        else expected_cons = cons - prod;

        // Provider's summed meter values (in Wh*10, convert to kWh for billing)
        // 65535 = missing data, skip these
        double summed_p = (summed_prod_[i] == 65535) ? 0 : summed_prod_[i] / 1000.0;
        double summed_c = (summed_cons_[i] == 65535) ? 0 : summed_cons_[i] / 1000.0;
        double expected_p = expected_prod / 1000.0;
        double expected_c = expected_cons / 1000.0;

        // Production deviation: if provider shows MORE feed-in than we calculated, we'd be underpaid
        // (they're charging us for exporting what we didn't actually export)
        dev.prod_deviation_kwh += (summed_p - expected_p);

        // Consumption deviation: if provider shows MORE grid draw than we calculated, we'd be overcharged
        // (they're charging us for consuming what we didn't actually consume from grid)
        dev.cons_deviation_kwh += (summed_c - expected_c);
    }

    // Calculate monetary impact
    // Production deviation: when provider shows MORE feed-in than calculated,
    // we get MORE credit than we should (or we're being underpaid when it's negative)
    // Consumption deviation: when provider shows MORE grid consumption than calculated,
    // we OVERPAY for what we didn't consume

    double grid_rate = config_.get_grid_consumption_rate();
    double feedin_rate = config_.get_grid_feedin_rate();

    // For "overpayment" (what we pay too much):
    // - Positive cons_deviation = we pay for consumption we didn't have → overpayment
    // - Positive prod_deviation = we're credited MORE than we should → this offsets overpayment (underpayment corrected)
    // - Negative prod_deviation = we're credited LESS than we should → we lose revenue (not overpayment, but still a loss)
    // So the net financial deviation from our perspective (cost center) is:
    dev.overpayment_chf = (dev.cons_deviation_kwh * grid_rate) - (dev.prod_deviation_kwh * feedin_rate);

    return dev;
}

std::string VirtualMeterCalculator::format_deviation_report(DeviationResult dev) {
    double grid_rate = config_.get_grid_consumption_rate();
    double feedin_rate = config_.get_grid_feedin_rate();

    std::ostringstream out;

    out << "==========================================\n";
    out << "         ABWEICHUNGSANALYSE\n";
    out << "==========================================\n\n";

    out << "Summe der Abweichungen (provider vs berechnet):\n";

    if (dev.prod_deviation_kwh != 0) {
        out << "  Produktionsabweichung: " << std::fixed << std::setprecision(3) << dev.prod_deviation_kwh << " kWh\n";
        if (dev.prod_deviation_kwh > 0) {
            out << "    (Anbieter meldet mehr Einspeisung als berechnet)\n";
            out << "    → Wir erhalten " << std::fixed << std::setprecision(2) << (dev.prod_deviation_kwh * feedin_rate) << " CHF zusätzliche Gutschrift\n\n";
        } else {
            out << "    (Anbieter meldet weniger Einspeisung als berechnet)\n";
            out << "    → Wir verlieren " << std::fixed << std::setprecision(2) << ((-dev.prod_deviation_kwh) * feedin_rate) << " CHF Einspeisungseinnahmen\n\n";
        }
    } else {
        out << "  Produktionsabweichung: 0 kWh\n\n";
    }

    if (dev.cons_deviation_kwh != 0) {
        out << "  Verbrauchsabweichung: " << std::fixed << std::setprecision(3) << dev.cons_deviation_kwh << " kWh\n";
        if (dev.cons_deviation_kwh > 0) {
            out << "    (Anbieter meldet mehr Netzbezug als berechnet)\n";
            out << "    → Wir überzahlen " << std::fixed << std::setprecision(2) << (dev.cons_deviation_kwh * grid_rate) << " CHF für nicht genutzten Strom\n\n";
        } else {
            out << "    (Anbieter meldet weniger Netzbezug als berechnet)\n";
            out << "    → Wir unterzahlen " << std::fixed << std::setprecision(2) << ((-dev.cons_deviation_kwh) * grid_rate) << " CHF (weniger Kosten)\n\n";
        }
    } else {
        out << "  Verbrauchsabweichung: 0 kWh\n\n";
    }

    out << "------------------------------------------\n";
    out << "  Finanzielle Zusammenfassung:\n";
    out << "    - Zusätzliche Kosten durch falsche Summen: ";
    out << std::fixed << std::setprecision(2) << dev.overpayment_chf << " CHF\n";
    out << "==========================================\n";

    return out.str();
}

int32_t VirtualMeterCalculator::get_prod_sum(time_t epoch) {
    if (!dc_ || res_.empty()) {
        return MISSING_DATA;
    }
    // Since start_ is aligned to start_idx_, idx directly gives us the offset into res_
    int idx = (int)((epoch - start_) / 900);
    if (idx < 0 || idx >= (int)res_.size()) {
        return MISSING_DATA;
    }
    return res_[idx].prod_sum;
}


int32_t VirtualMeterCalculator::get_cons_sum(time_t epoch) {
    if (!dc_ || res_.empty()) {
        return MISSING_DATA;
    }
    // Since start_ is aligned to start_idx_, idx directly gives us the offset into res_
    int idx = (int)((epoch - start_) / 900);
    if (idx < 0 || idx >= (int)res_.size()) {
        return MISSING_DATA;
    }
    return res_[idx].cons_sum;
}


int32_t VirtualMeterCalculator::get_prod(int meter, time_t epoch) {
    // Validate state - calculate() must have been called first
    if (!dc_ || res_.empty()) {
        return MISSING_DATA;
    }

    // Since start_ is aligned to start_idx_, idx directly gives us the offset into res_
    int idx = (int)((epoch - start_) / 900);

    // Check bounds
    if (idx < 0 || idx >= (int)res_.size()) {
        return MISSING_DATA;
    }

    // Validate meter index
    if (meter < 0 || meter >= n_meters_) {
        return MISSING_DATA;
    }

    uint16_t val = pdata_[meter][idx];
    if (val == 65535) return MISSING_DATA;
    return (int32_t)val;
}

int32_t VirtualMeterCalculator::get_cons(int meter, time_t epoch) {
    // Validate state - calculate() must have been called first
    if (!dc_ || res_.empty()) {
        return MISSING_DATA;
    }

    // Since start_ is aligned to start_idx_, idx directly gives us the offset into res_
    int idx = (int)((epoch - start_) / 900);

    // Check bounds
    if (idx < 0 || idx >= (int)res_.size()) {
        return MISSING_DATA;
    }

    // Validate meter index
    if (meter < 0 || meter >= n_meters_) {
        return MISSING_DATA;
    }

    uint16_t val = cdata_[meter][idx];
    if (val == 65535) return MISSING_DATA;
    return (int32_t)val;
}

float VirtualMeterCalculator::get_prod_int(int meter, time_t epoch) {
    // Internally sold production = production that stays local (not fed to grid)
    // Allocates the internal pool per the selected mode (see calculate()).
    if (!dc_ || res_.empty()) {
        return -1.0f;
    }

    int idx = (int)((epoch - start_) / 900);

    if (idx < 0 || idx >= (int)res_.size()) {
        return -1.0f;
    }

    if (meter < 0 || meter >= n_meters_) {
        return -1.0f;
    }

    float v = int_prod_[meter][idx];
    if (v < 0) {
        return -1.0f;   // missing data
    }
    return v;
}

float VirtualMeterCalculator::get_prod_ext(int meter, time_t epoch) {
    // Externally sold production = production fed to the grid
    int32_t prod = get_prod(meter, epoch);
    if (prod == MISSING_DATA) {
        return -1.0f;
    }
    float internal = get_prod_int(meter, epoch);
    return (float)prod - internal;
}

int32_t VirtualMeterCalculator::get_net_prod(time_t epoch) {
    // External production export = excess production fed to grid
    int32_t prod = get_prod_sum(epoch);
    int32_t cons = get_cons_sum(epoch);
    if (prod == MISSING_DATA || cons == MISSING_DATA) {
        return MISSING_DATA;
    }
    if (prod > cons) {
        return prod - cons;
    }
    return 0;
}

int32_t VirtualMeterCalculator::get_net_cons(time_t epoch) {
    // External consumption = consumption from grid
    int32_t prod = get_prod_sum(epoch);
    int32_t cons = get_cons_sum(epoch);
    if (prod == MISSING_DATA || cons == MISSING_DATA) {
        return MISSING_DATA;
    }
    if (cons > prod) {
        return cons - prod;
    }
    return 0;
}

float VirtualMeterCalculator::get_cons_int(int meter, time_t epoch) {
    // Internally bought consumption = consumption covered by internal production
    // Allocates the internal pool per the selected mode (see calculate()).
    if (!dc_ || res_.empty()) {
        return -1.0f;
    }

    int idx = (int)((epoch - start_) / 900);

    if (idx < 0 || idx >= (int)res_.size()) {
        return -1.0f;
    }

    if (meter < 0 || meter >= n_meters_) {
        return -1.0f;
    }

    float v = int_cons_[meter][idx];
    if (v < 0) {
        return -1.0f;   // missing data
    }
    return v;
}

float VirtualMeterCalculator::get_cons_ext(int meter, time_t epoch) {
    // Externally bought consumption = consumption from the grid
    int32_t cons = get_cons(meter, epoch);
    if (cons == MISSING_DATA) {
        return -1.0f;
    }
    float internal = get_cons_int(meter, epoch);
    return (float)cons - internal;
}

void VirtualMeterCalculator::export_csv(const std::string& filename) {
    if (!dc_ || res_.empty()) {
        fprintf(stderr, "# No data to export\n");
        return;
    }

    std::ofstream out(filename);
    if (!out.is_open()) {
        fprintf(stderr, "# Failed to open output file: %s\n", filename.c_str());
        return;
    }

    const auto& meters = config_.get_all_meters();

    // Determine which columns to show (skip prod column if all prod values are 0, keep cons always)
    std::vector<bool> has_nonzero_prod(n_meters_, false);

    for (int j = 0; j < n_meters_; j++) {
        for (size_t i = 0; i < res_.size(); i++) {
            if (pdata_[j][i] != 65535 && pdata_[j][i] > 0) {
                has_nonzero_prod[j] = true;
                break;
            }
        }
    }

    // Header: timestamp, date, prod_sum, cons_sum, net_prod, net_cons, int_energy, summed_prod, summed_cons
    // then individual meters (prod/cons interleaved) - prod column skipped if all zeros
    out << "timestamp,date,prod_sum,cons_sum,net_prod,net_cons,int_energy,summed_prod,summed_cons";

    for (int j = 0; j < n_meters_; j++) {
        if (has_nonzero_prod[j]) {
            out << "," << meters[j].name << "_" << meters[j].id << "_prod";
        }
        // Always include cons column
        out << "," << meters[j].name << "_" << meters[j].id << "_cons";
    }
    out << "\n";

    // Data rows
    for (size_t i = 0; i < res_.size(); i++) {
        const auto& r = res_[i];

        // Compute net values directly from prod_sum/cons_sum
        int32_t net_prod = 0, net_cons = 0;
        if (r.prod_sum > r.cons_sum) {
            net_prod = r.prod_sum - r.cons_sum;
        } else if (r.cons_sum > r.prod_sum) {
            net_cons = r.cons_sum - r.prod_sum;
        }

        out << r.timestamp << "," << convert_toisotime(r.timestamp).c_str() << ","
            << r.prod_sum << "," << r.cons_sum << ","
            << net_prod << "," << net_cons << "," << r.int_energy << ",";

        // Handle missing data (65535) in summed meter data
        if (summed_prod_[i] == 65535) {
            out << "null";
        } else {
            out << summed_prod_[i];
        }
        out << ",";
        if (summed_cons_[i] == 65535) {
            out << "null";
        } else {
            out << summed_cons_[i];
        }

        // Individual meters (prod/cons interleaved) - prod column skipped if all zeros
        for (int j = 0; j < n_meters_; j++) {
            if (has_nonzero_prod[j]) {
                if (pdata_[j][i] == 65535) {
                    out << ",null";
                } else {
                    out << "," << pdata_[j][i];
                }
            }
            // Always include cons column
            if (cdata_[j][i] == 65535) {
                out << ",null";
            } else {
                out << "," << cdata_[j][i];
            }
        }
        out << "\n";
    }

    fprintf(stderr, "# Exported %zu intervals to %s\n", res_.size(), filename.c_str());
}

std::vector<MeterBill> VirtualMeterCalculator::generate_bills(time_t period_start, time_t period_end) {
    std::vector<MeterBill> bills;
    if (!dc_ || res_.empty()) {
        return bills;
    }

    const auto& meters = config_.get_all_meters();
    double grid_rate = config_.get_grid_consumption_rate();
    double internal_rate = config_.get_internal_rate();
    double feedin_rate = config_.get_grid_feedin_rate();
    double monthly_fee = config_.get_monthly_fee();

    // LEG mode: the internal energy exchange is charged at the LEG's own rates.
    // The grid operator still bills full consumption; the LEG re-charges internal
    // kWh at leg_draw_rate and credits producers at leg_feedin_rate. The spread
    // (leg_draw_rate - leg_feedin_rate) is the LEG's billing fee per kWh.
    bool is_leg = (config_.get_billing_model() == BillingModel::LEG);
    double draw_rate   = is_leg ? config_.get_leg_draw_rate()   : internal_rate;
    double feedin_int  = is_leg ? config_.get_leg_feedin_rate() : internal_rate;
    double vzev_share_fee = config_.get_vzev_share_fee();
    double billing_cost = config_.get_billing_cost();

    bills.reserve(n_meters_);

    // Initialize bill for each meter with zero totals
    for (int j = 0; j < n_meters_; j++) {
        MeterBill bill;
        bill.id = meters[j].id;
        bill.name = meters[j].name;
        bill.address = meters[j].address;
        bill.address_line2 = meters[j].address_line2;
        bill.address_line3 = meters[j].address_line3;
        bill.cons_int_total = 0.0f;
        bill.cons_ext_total = 0.0f;
        bill.prod_int_total = 0.0f;
        bill.prod_ext_total = 0.0f;
        bill.cons_grid_chf = 0.0;
        bill.cons_internal_chf = 0.0;
        bill.prod_local_chf = 0.0;
        bill.prod_feedin_chf = 0.0;
        bill.total_chf = 0.0;
        bill.monthly_fee_chf = 0.0;
        bill.vzev_share_fee_chf = 0.0;
        bill.billing_cost_chf = 0.0;
        bill.billing_months = 0;
        bill.internal_feedin_rate = feedin_int;
        bills.push_back(bill);
    }

    // Accumulate values over all intervals
    for (size_t i = 0; i < res_.size(); i++) {
        time_t epoch = res_[i].timestamp;
        for (int j = 0; j < n_meters_; j++) {
            // Production data
            int32_t prod = get_prod(j, epoch);
            if (prod != MISSING_DATA) {
                bills[j].prod_int_total += get_prod_int(j, epoch);
                bills[j].prod_ext_total += get_prod_ext(j, epoch);
            }

            // Consumption data
            int32_t cons = get_cons(j, epoch);
            if (cons != MISSING_DATA) {
                bills[j].cons_int_total += get_cons_int(j, epoch);
                bills[j].cons_ext_total += get_cons_ext(j, epoch);
            }
        }
    }

    // Convert from uint16_t * 0.001 units to kWh for production values
    for (auto& bill : bills) {
        bill.prod_int_total = bill.prod_int_total / 1000.0f;
        bill.prod_ext_total = bill.prod_ext_total / 1000.0f;
        bill.cons_int_total = bill.cons_int_total / 1000.0f;
        bill.cons_ext_total = bill.cons_ext_total / 1000.0f;

        // Calculate CHF amounts
        bill.cons_grid_chf = bill.cons_ext_total * grid_rate;
        bill.cons_internal_chf = bill.cons_int_total * draw_rate;
        bill.prod_local_chf = bill.prod_int_total * feedin_int;
        bill.prod_feedin_chf = bill.prod_ext_total * feedin_rate;

        // Calculate billing months using the ORIGINAL requested period (not aligned data range)
        bill.billing_months = config_.get_billing_months(period_start, period_end);
        bill.monthly_fee_chf = monthly_fee * bill.billing_months;
        bill.vzev_share_fee_chf = vzev_share_fee * bill.billing_months;
        bill.billing_cost_chf = billing_cost * bill.billing_months;

        // Total includes all fees
        bill.total_chf = bill.cons_grid_chf + bill.cons_internal_chf
                       - bill.prod_local_chf - bill.prod_feedin_chf
                       + bill.monthly_fee_chf + bill.vzev_share_fee_chf + bill.billing_cost_chf;

        // Store rates for invoice display
        bill.grid_rate = grid_rate;
        bill.internal_rate = internal_rate;
        bill.feedin_rate = feedin_rate;
    }

    return bills;
}

// Helper to format kWh values with appropriate precision using snprintf
static std::string format_kwh(float value) {
    char buf[32];
    snprintf(buf, sizeof(buf), "%.3f", value);
    return std::string(buf);
}

// Helper to format CHF values
static std::string format_chf(double value) {
    char buf[32];
    snprintf(buf, sizeof(buf), "%.2f", value);
    return std::string(buf);
}

// Helper to format date in Swiss/European format: 1.7.2026
static std::string format_swiss_date(time_t epoch) {
    struct tm* tm_info = localtime(&epoch);
    if (!tm_info) return "";
    char buf[32];
    snprintf(buf, sizeof(buf), "%d.%d.%04d", tm_info->tm_mday, tm_info->tm_mon + 1, tm_info->tm_year + 1900);
    return std::string(buf);
}

// Helper to format datetime in Swiss/European format: 1.7.2026, 00:00 Uhr
static std::string format_swiss_datetime(time_t epoch) {
    struct tm* tm_info = localtime(&epoch);
    if (!tm_info) return "";
    char buf[64];
    snprintf(buf, sizeof(buf), "%d.%d.%04d, %02d:%02d Uhr",
             tm_info->tm_mday, tm_info->tm_mon + 1, tm_info->tm_year + 1900,
             tm_info->tm_hour, tm_info->tm_min);
    return std::string(buf);
}

std::string VirtualMeterCalculator::format_bill(time_t period_start, time_t period_end) {
    std::vector<MeterBill> bills = generate_bills(period_start, period_end);
    if (bills.empty()) {
        return "# No data available for billing period\n";
    }

    // Use actual first/last data slot timestamps
    time_t display_start = res_.front().timestamp;
    time_t display_end = res_.back().timestamp;  // start of last 15-min slot

    std::ostringstream out;

    out << "==========================================\n";
    out << "         ENERGIE-RECHNUNG\n";
    out << "==========================================\n";
    out << "Zeitraum: " << format_swiss_datetime(display_start) << " bis " << format_swiss_datetime(display_end) << "\n";
    out << "Intervall: 15-Minuten-Slots (" << res_.size() << " Slots)\n";
    out << "==========================================\n\n";

    // Total aggregates across all meters
    float total_cons_int = 0.0f, total_cons_ext = 0.0f;
    float total_prod_int = 0.0f, total_prod_ext = 0.0f;
    double total_chf = 0.0, total_grid_chf = 0.0, total_internal_chf = 0.0;
    double total_prod_local_chf = 0.0, total_prod_feedin_chf = 0.0;

    for (const auto& bill : bills) {
        total_cons_int += bill.cons_int_total;
        total_cons_ext += bill.cons_ext_total;
        total_prod_int += bill.prod_int_total;
        total_prod_ext += bill.prod_ext_total;
        total_grid_chf += bill.cons_grid_chf;
        total_internal_chf += bill.cons_internal_chf;
        total_prod_local_chf += bill.prod_local_chf;
        total_prod_feedin_chf += bill.prod_feedin_chf;
        total_chf += bill.total_chf;
    }

    out << "ZUSAMMENFASSUNG\n";
    out << "  Verbrauch durch lokale Solaranlage: " << format_kwh(total_cons_int) << " kWh\n";
    out << "  Netzbezug: " << format_kwh(total_cons_ext) << " kWh\n";
    out << "  Lokale Solar-Einspeisung: " << format_kwh(total_prod_int) << " kWh\n";
    out << "  Einspeisung ins Netz: " << format_kwh(total_prod_ext) << " kWh\n\n";

    out << "KOSTEN/EREIGNIS (CHF)\n";
    out << "  Verbrauchskosten:\n";
    out << "    Netzbezug: " << format_chf(total_grid_chf) << " CHF\n";
    out << "    Interner Verbrauch: " << format_chf(total_internal_chf) << " CHF\n";
    out << "  Einspeiseverdienst (Gutschriften):\n";
    out << "    Lokale Verkäufe: " << format_chf(total_prod_local_chf) << " CHF (Gutschrift)\n";
    out << "    Netzeinspeisung: " << format_chf(total_prod_feedin_chf) << " CHF (Gutschrift)\n";
    out << "  Gesamtbetrag: " << format_chf(total_chf) << " CHF\n\n";

    out << "EINZELNE ZÄHLER\n";
    out << "------------------------------------------\n";

    for (const auto& bill : bills) {
        bool is_producer = bill.prod_int_total > 0 || bill.prod_ext_total > 0;
        bool is_consumer = bill.cons_int_total > 0 || bill.cons_ext_total > 0;

        if (!is_producer && !is_consumer) continue;

        out << "\n*** " << bill.name << " ***\n";
        if (!bill.address.empty()) {
            out << "Adresse: " << bill.address << "\n";
        }

        if (is_producer) {
            out << "  Produktion:\n";
            out << "    - Lokaler Verkauf: " << format_kwh(bill.prod_int_total) << " kWh (" << format_chf(bill.prod_local_chf) << " CHF)\n";
            out << "    - Netzeinspeisung: " << format_kwh(bill.prod_ext_total) << " kWh (" << format_chf(bill.prod_feedin_chf) << " CHF)\n";
        }

        if (is_consumer) {
            out << "  Verbrauch:\n";
            out << "    - Bezug Solarstrom: " << format_kwh(bill.cons_int_total) << " kWh (" << format_chf(bill.cons_internal_chf) << " CHF)\n";
            out << "    - Netzbezug: " << format_kwh(bill.cons_ext_total) << " kWh (" << format_chf(bill.cons_grid_chf) << " CHF)\n";
        }

        out << "  Monatliche Gebühren (" << bill.billing_months << " Monat";
        if (bill.billing_months != 1) out << "e";
        out << "):\n";
        out << "    - Messgebühr: " << format_chf(bill.monthly_fee_chf) << " CHF\n";
        out << "    - Anteil Grundgebühr vZEV: " << format_chf(bill.vzev_share_fee_chf) << " CHF\n";
        out << "    - Abrechnungskosten: " << format_chf(bill.billing_cost_chf) << " CHF\n";

        out << "  Gesamtbetrag: " << format_chf(bill.total_chf) << " CHF\n";
    }

    out << "\n------------------------------------------\n";
    out << "  ENDE DER RECHNUNG\n";
    out << "==========================================\n";

    return out.str();
}

std::string VirtualMeterCalculator::format_individual_bill_html(const MeterBill& bill, time_t period_start, time_t period_end) {
    // Use actual first/last data slot timestamps
    time_t display_start = res_.front().timestamp;
    time_t display_end = res_.back().timestamp;  // start of last 15-min slot

    // Determine if this meter has production/consumption activity
    bool is_producer = bill.prod_int_total > 0 || bill.prod_ext_total > 0;
    bool is_consumer = bill.cons_int_total > 0 || bill.cons_ext_total > 0;

    std::ostringstream out;

    out << R"HTML(<!DOCTYPE html>
<html lang="de">
<head>
    <meta charset="UTF-8">
    <meta name="viewport" content="width=device-width, initial-scale=1.0">
    <title>Energie-Rechnung</title>
    <style>
        body { font-family: Arial, sans-serif; margin: 40px; background: white; color: #1a202c; }
        .invoice { max-width: 800px; margin: 0 auto; background: white; padding: 40px; }
        .header { text-align: center; border-bottom: 2px solid #2d3748; padding-bottom: 20px; margin-bottom: 30px; }
        .header h1 { color: #1a202c; margin: 0; font-size: 28px; }
        .header .period { color: #4a5568; margin-top: 8px; font-size: 14px; }
        .address-block { margin-bottom: 25px; padding: 20px; background: #f7fafc; border-left: 4px solid #2d3748; font-size: 14px; }
        .address-block .name { font-weight: bold; font-size: 16px; margin-bottom: 5px; }
        .meter-id { font-size: 11px; color: #718096; margin-top: 5px; }
        table { width: 100%; border-collapse: collapse; margin: 10px 0; }
        th, td { padding: 10px; border-bottom: 1px solid #e2e8f0; }
        th { background: #f7fafc; font-weight: 600; text-align: left; }
        td { text-align: right; }
        th.position, td.position { text-align: left; width: 50%; }
        th.kwh-col, td.kwh-col { width: 17%; text-align: right; }
        th.rate-col, td.rate-col { width: 18%; text-align: right; }
        th.amount-col, td.amount-col { width: 15%; text-align: right; }
        th.count-col, td.count-col { width: 10%; text-align: right; }
        .total-row { font-weight: bold; font-size: 16px; border-top: 2px solid #2d3748; border-bottom: none; }
        .credit { color: #2d3748; }
        .debit { color: #2d3748; }
        /* Subtle visual distinction for credit/debit rows */
        tr.credit td { background: #f7fafc; border-left: 3px solid #718096; }
        tr.debit td { background: white; border-left: 3px solid #2d3748; }
        tr.credit td.position { padding-left: 12px; }
        tr.debit td.position { padding-left: 12px; }
        .section-title { color: #2d3748; margin: 15px 0 8px 0; font-weight: 600; }
        .footer { margin-top: 40px; padding-top: 20px; text-align: center; color: #718096; font-size: 12px; }
        @media print { body { margin: 0; background: white; } .invoice { box-shadow: none; border: none; } }
    </style>
</head>
<body>
    <div class="invoice">
        <div class="header">
            <h1>Energie-Rechnung</h1>
            <div class="period">Zeitraum: )HTML" << format_swiss_datetime(display_start)
        << " - " << format_swiss_datetime(display_end) << R"HTML(</div>
        </div>
        <div class="address-block">
            <div class="name">)HTML" << bill.name << R"HTML(</div>
            )HTML";
    if (!bill.address.empty()) out << bill.address << "<br>\n";
    if (!bill.address_line2.empty()) out << bill.address_line2 << "<br>\n";
    if (!bill.address_line3.empty()) out << bill.address_line3 << "<br>\n";
    out << "            <div class=\"meter-id\">Zähler-ID: " << bill.id << "</div>\n";
    out << "        </div>\n";

    // Energy values section - NOTE: 4-column layout (Position | kWh | Rate | Betrag) is intentional and must be preserved
    out << "        <h2 class=\"section-title\">Energie</h2>\n";
    out << "        <table>\n";
    out << "            <tr><th class=\"position\">Position</th><th class=\"kwh-col\">kWh</th><th class=\"rate-col\">Rate</th><th class=\"amount-col\">Betrag</th></tr>\n";

    if (is_consumer) {
        if (bill.cons_int_total > 0) {
            out << "            <tr class=\"debit\"><td class=\"position\">Bezug Solarstrom</td><td class=\"kwh-col\">" << format_kwh(bill.cons_int_total)
                << "</td><td class=\"rate-col\">" << bill.internal_rate << " CHF/kWh</td><td class=\"amount-col\">"
                << format_chf(bill.cons_internal_chf) << " CHF</td></tr>\n";
        }
        if (bill.cons_ext_total > 0) {
            out << "            <tr class=\"debit\"><td class=\"position\">Netzbezug</td><td class=\"kwh-col\">" << format_kwh(bill.cons_ext_total)
                << "</td><td class=\"rate-col\">" << bill.grid_rate << " CHF/kWh</td><td class=\"amount-col\">"
                << format_chf(bill.cons_grid_chf) << " CHF</td></tr>\n";
        }
    }

    if (is_producer) {
        if (bill.prod_int_total > 0) {
            out << "            <tr class=\"credit\"><td class=\"position\">Lokaler Verkauf</td><td class=\"kwh-col\">" << format_kwh(bill.prod_int_total)
                << "</td><td class=\"rate-col\">" << bill.internal_feedin_rate << " CHF/kWh</td><td class=\"amount-col\">"
                << format_chf(-bill.prod_local_chf) << " CHF</td></tr>\n";
        }
        if (bill.prod_ext_total > 0) {
            out << "            <tr class=\"credit\"><td class=\"position\">Netzeinspeisung</td><td class=\"kwh-col\">" << format_kwh(bill.prod_ext_total)
                << "</td><td class=\"rate-col\">" << bill.feedin_rate << " CHF/kWh</td><td class=\"amount-col\">"
                << format_chf(-bill.prod_feedin_chf) << " CHF</td></tr>\n";
        }
    }

    // Monthly fees in separate table
    if (bill.billing_months > 0) {
        out << "        </table>\n";
        out << "        <h2 class=\"section-title\">Monatliche Gebühren</h2>\n";
        out << "        <table>\n";
        out << "            <tr><th class=\"position\">Position</th><th class=\"count-col\">Anzahl</th><th class=\"rate-col\">Rate</th><th class=\"amount-col\">Betrag</th></tr>\n";

        out << "            <tr class=\"debit\"><td class=\"position\">Messgebühr</td><td class=\"count-col\">" << bill.billing_months << "</td><td class=\"rate-col\">" << format_chf(config_.get_monthly_fee()) << " CHF/Monat</td><td class=\"amount-col\">" << format_chf(bill.monthly_fee_chf) << " CHF</td></tr>\n";
        out << "            <tr class=\"debit\"><td class=\"position\">Anteil Grundgebühr vZEV</td><td class=\"count-col\">" << bill.billing_months << "</td><td class=\"rate-col\">" << format_chf(config_.get_vzev_share_fee()) << " CHF/Monat</td><td class=\"amount-col\">" << format_chf(bill.vzev_share_fee_chf) << " CHF</td></tr>\n";
        out << "            <tr class=\"debit\"><td class=\"position\">Abrechnungskosten</td><td class=\"count-col\">" << bill.billing_months << "</td><td class=\"rate-col\">" << format_chf(config_.get_billing_cost()) << " CHF/Monat</td><td class=\"amount-col\">" << format_chf(bill.billing_cost_chf) << " CHF</td></tr>\n";
        out << "        </table>\n";
    }

    out << "        <table>\n";
    out << "            <tr class=\"total-row\"><td class=\"position\">Gesamtbetrag</td><td></td><td></td><td class=\"amount-col ";
    if (bill.total_chf >= 0) out << "debit"; else out << "credit";
    out << "\">" << format_chf(bill.total_chf) << " CHF</td></tr>\n";
    out << "        </table>\n";

    // Swiss QR Bill (if creditor configured)
    if (config_.has_creditor_info()) {
        out << format_qr_bill_html(bill);
    }

    out << "        <div class=\"footer\">\n";
    out << "        </div>\n";
    out << "    </div>\n";
    out << "</body>\n";
    out << "</html>\n";

    return out.str();
}

std::string VirtualMeterCalculator::format_invoice_html(time_t period_start, time_t period_end) {
    std::vector<MeterBill> bills = generate_bills(period_start, period_end);
    if (bills.empty()) {
        return "<!DOCTYPE html><html><body><p>Keine Rechnungsdaten verfügbar</p></body></html>";
    }

    // Use actual first/last data slot timestamps
    time_t display_start = res_.front().timestamp;
    time_t display_end = res_.back().timestamp;  // start of last 15-min slot

    std::ostringstream out;

    out << R"HTML(<!DOCTYPE html>
<html lang="de">
<head>
    <meta charset="UTF-8">
    <meta name="viewport" content="width=device-width, initial-scale=1.0">
    <title>Energie-Rechnung</title>
    <style>
        body { font-family: Arial, sans-serif; margin: 40px; background: white; color: #1a202c; }
        .invoice { max-width: 800px; margin: 0 auto; background: white; padding: 40px; }
        .header { text-align: center; border-bottom: 2px solid #2d3748; padding-bottom: 20px; margin-bottom: 30px; }
        .header h1 { color: #1a202c; margin: 0; font-size: 28px; }
        .header .period { color: #4a5568; margin-top: 8px; font-size: 14px; }
        .address-block { margin-bottom: 25px; padding: 20px; background: #f7fafc; border-left: 4px solid #2d3748; font-size: 14px; }
        .address-block .name { font-weight: bold; font-size: 16px; margin-bottom: 5px; }
        .summary { background: #f7fafc; padding: 20px; border-radius: 8px; margin: 20px 0; border: 1px solid #e2e8f0; }
        .summary h2 { margin-top: 0; color: #2d3748; font-size: 18px; }
        .summary-table { width: 100%; border-collapse: collapse; margin-top: 10px; }
        .summary-table td { padding: 8px 0; border-bottom: 1px solid #e2e8f0; }
        .summary-table td:last-child { text-align: right; font-weight: bold; }
        .meter-section { margin: 30px 0; break-inside: avoid; }
        .meter-header { background: #f7fafc; padding: 15px; border-left: 4px solid #2d3748; font-weight: bold; margin-bottom: 0; font-size: 16px; }
        table { width: 100%; border-collapse: collapse; margin: 10px 0; }
        th, td { padding: 10px; border-bottom: 1px solid #e2e8f0; }
        th { background: #f7fafc; font-weight: 600; text-align: left; }
        td { text-align: right; }
        th.position, td.position { text-align: left; width: 50%; }
        th.kwh-col, td.kwh-col { width: 17%; text-align: right; }
        th.rate-col, td.rate-col { width: 18%; text-align: right; }
        th.amount-col, td.amount-col { width: 15%; text-align: right; }
        th.count-col, td.count-col { width: 10%; text-align: right; }
        .total-row { font-weight: bold; font-size: 16px; border-top: 2px solid #2d3748; border-bottom: none; }
        .credit { color: #2d3748; }
        .debit { color: #2d3748; }
        /* Subtle visual distinction for credit/debit rows */
        tr.credit td { background: #f7fafc; border-left: 3px solid #718096; }
        tr.debit td { background: white; border-left: 3px solid #2d3748; }
        tr.credit td.position { padding-left: 12px; }
        tr.debit td.position { padding-left: 12px; }
        .section-title { color: #2d3748; margin: 15px 0 8px 0; font-weight: 600; }
        .footer { margin-top: 40px; padding-top: 20px; text-align: center; color: #718096; font-size: 12px; }
        @media print { body { margin: 0; background: white; } .invoice { box-shadow: none; border: none; } }
    </style>
</head>
<body>
    <div class="invoice">)HTML";

    // Overall summary
    out << "        <div class=\"header\">\n";
    out << "            <h1>Energie-Rechnung</h1>\n";
    out << "            <div class=\"period\">Zeitraum: " << format_swiss_datetime(display_start)
        << " - " << format_swiss_datetime(display_end) << "</div>\n";
    out << "        </div>\n";

    // Overall summary
    float total_cons_int = 0, total_cons_ext = 0, total_prod_int = 0, total_prod_ext = 0;
    double total_grid_chf = 0, total_internal_chf = 0, total_prod_local_chf = 0, total_prod_feedin_chf = 0, total_chf = 0;

    for (const auto& bill : bills) {
        total_cons_int += bill.cons_int_total;
        total_cons_ext += bill.cons_ext_total;
        total_prod_int += bill.prod_int_total;
        total_prod_ext += bill.prod_ext_total;
        total_grid_chf += bill.cons_grid_chf;
        total_internal_chf += bill.cons_internal_chf;
        total_prod_local_chf += bill.prod_local_chf;
        total_prod_feedin_chf += bill.prod_feedin_chf;
        total_chf += bill.total_chf;
    }

    out << "        <div class=\"summary\">\n"
        << "            <h2>Zusammenfassung</h2>\n"
        << "            <table class=\"summary-table\">\n"
        << "                <tr><td>Verbrauch durch lokale Solaranlage:</td><td>" << format_kwh(total_cons_int) << " kWh</td></tr>\n"
        << "                <tr><td>Netzbezug:</td><td>" << format_kwh(total_cons_ext) << " kWh</td></tr>\n"
        << "                <tr><td>Lokale Solar-Einspeisung:</td><td>" << format_kwh(total_prod_int) << " kWh</td></tr>\n"
        << "                <tr><td>Einspeisung ins Netz:</td><td>" << format_kwh(total_prod_ext) << " kWh</td></tr>\n"
        << "                <tr><td>Gesamtbetrag:</td><td class=\"";
    if (total_chf >= 0) out << "debit"; else out << "credit";
    out << "\">" << format_chf(total_chf) << " CHF</td></tr>\n"
        << "            </table>\n"
        << "        </div>\n";

    // Individual meters - each gets their own styled section
    for (const auto& bill : bills) {
        bool is_producer = bill.prod_int_total > 0 || bill.prod_ext_total > 0;
        bool is_consumer = bill.cons_int_total > 0 || bill.cons_ext_total > 0;

        if (!is_producer && !is_consumer) continue;

        out << "        <div class=\"meter-section\">\n"
            << "            <div class=\"address-block\">\n"
            << "                <div class=\"name\">" << bill.name << "</div>\n";
        if (!bill.address.empty()) out << "                " << bill.address << "<br>\n";
        if (!bill.address_line2.empty()) out << "                " << bill.address_line2 << "<br>\n";
        if (!bill.address_line3.empty()) out << "                " << bill.address_line3 << "<br>\n";
        out << "                <div class=\"meter-id\">Zähler-ID: " << bill.id << "</div>\n"
            << "            </div>\n"

            // Energy values section - NOTE: 4-column layout (Position | kWh | Rate | Betrag) is intentional and must be preserved
            << "            <h2 class=\"section-title\">Energie</h2>\n"
            << "            <table>\n"
            << "                <tr><th class=\"position\">Position</th><th class=\"kwh-col\">kWh</th><th class=\"rate-col\">Rate</th><th class=\"amount-col\">Betrag</th></tr>\n";

        if (is_consumer) {
            if (bill.cons_int_total > 0) {
                out << "                <tr class=\"debit\"><td class=\"position\">Bezug Solarstrom</td><td class=\"kwh-col\">" << format_kwh(bill.cons_int_total)
                    << "</td><td class=\"rate-col\">" << bill.internal_rate << " CHF/kWh</td><td class=\"amount-col\">"
                    << format_chf(bill.cons_internal_chf) << " CHF</td></tr>\n";
            }
            if (bill.cons_ext_total > 0) {
                out << "                <tr class=\"debit\"><td class=\"position\">Netzbezug</td><td class=\"kwh-col\">" << format_kwh(bill.cons_ext_total)
                    << "</td><td class=\"rate-col\">" << bill.grid_rate << " CHF/kWh</td><td class=\"amount-col\">"
                    << format_chf(bill.cons_grid_chf) << " CHF</td></tr>\n";
            }
        }

        if (is_producer) {
            if (bill.prod_int_total > 0) {
                out << "                <tr class=\"credit\"><td class=\"position\">Lokaler Verkauf</td><td class=\"kwh-col\">" << format_kwh(bill.prod_int_total)
                    << "</td><td class=\"rate-col\">" << bill.internal_feedin_rate << " CHF/kWh</td><td class=\"amount-col\">"
                    << format_chf(-bill.prod_local_chf) << " CHF</td></tr>\n";
            }
            if (bill.prod_ext_total > 0) {
                out << "                <tr class=\"credit\"><td class=\"position\">Netzeinspeisung</td><td class=\"kwh-col\">" << format_kwh(bill.prod_ext_total)
                    << "</td><td class=\"rate-col\">" << bill.feedin_rate << " CHF/kWh</td><td class=\"amount-col\">"
                    << format_chf(-bill.prod_feedin_chf) << " CHF</td></tr>\n";
            }
        }

        // Monthly fees in separate table
        if (bill.billing_months > 0) {
            out << "            </table>\n"
                << "            <h2 class=\"section-title\">Monatliche Gebühren</h2>\n"
                << "            <table>\n"
                << "                <tr><th class=\"position\">Position</th><th class=\"count-col\">Anzahl</th><th class=\"rate-col\">Rate</th><th class=\"amount-col\">Betrag</th></tr>\n"
                << "                <tr class=\"debit\"><td class=\"position\">Messgebühr</td><td class=\"count-col\">" << bill.billing_months << "</td><td class=\"rate-col\">" << format_chf(config_.get_monthly_fee()) << " CHF/Monat</td><td class=\"amount-col\">" << format_chf(bill.monthly_fee_chf) << " CHF</td></tr>\n"
                << "                <tr class=\"debit\"><td class=\"position\">Anteil Grundgebühr vZEV</td><td class=\"count-col\">" << bill.billing_months << "</td><td class=\"rate-col\">" << format_chf(config_.get_vzev_share_fee()) << " CHF/Monat</td><td class=\"amount-col\">" << format_chf(bill.vzev_share_fee_chf) << " CHF</td></tr>\n"
                << "                <tr class=\"debit\"><td class=\"position\">Abrechnungskosten</td><td class=\"count-col\">" << bill.billing_months << "</td><td class=\"rate-col\">" << format_chf(config_.get_billing_cost()) << " CHF/Monat</td><td class=\"amount-col\">" << format_chf(bill.billing_cost_chf) << " CHF</td></tr>\n"
                << "            </table>\n";
        }

        out << "        <table>\n"
            << "            <tr class=\"total-row\"><td class=\"position\">Gesamtbetrag</td><td></td><td></td><td class=\"amount-col ";
        if (bill.total_chf >= 0) out << "debit"; else out << "credit";
        out << "\">" << format_chf(bill.total_chf) << " CHF</td></tr>\n"
            << "        </table>\n"
            << "        </div>\n";
    }

    out << "        <div class=\"footer\">\n"
        << "        </div>\n"
        << "    </div>\n"
        << "</body>\n"
        << "</html>\n";

    return out.str();
}

bool VirtualMeterCalculator::generate_invoice_pdf(const std::string& output_path, time_t period_start, time_t period_end) {
    std::string html = format_invoice_html(period_start, period_end);

    // Write HTML to temporary file (use PID to avoid conflicts)
    std::string temp_html = "/tmp/invoice_temp_" + std::to_string(getpid()) + ".html";
    std::ofstream html_file(temp_html);
    if (!html_file.is_open()) {
        fprintf(stderr, "# Failed to create temp HTML file: %s\n", temp_html.c_str());
        return false;
    }
    html_file << html;
    html_file.close();

    // Build wkhtmltopdf command
    std::string cmd = "wkhtmltopdf --quiet --print-media-type --page-size A4 --margin-top 10 --margin-bottom 10 ";
    cmd += "--margin-left 5 --margin-right 5 ";
    cmd += "\"" + temp_html + "\" \"" + output_path + "\" 2>/dev/null";

    int result = system(cmd.c_str());
    if (result != 0) {
        fprintf(stderr, "# wkhtmltopdf failed (result=%d)\n", result);
        std::remove(temp_html.c_str());
        return false;
    }

    // Clean up temp file
    std::remove(temp_html.c_str());

    fprintf(stderr, "# Invoice PDF written to %s\n", output_path.c_str());
    return true;
}

bool VirtualMeterCalculator::generate_individual_invoice_pdf(const std::string& output_path, const MeterBill& bill, time_t period_start, time_t period_end) {
    std::string html = format_individual_bill_html(bill, period_start, period_end);

    // Write HTML to temporary file
    std::string temp_html = "/tmp/invoice_individual_" + std::to_string(getpid()) + ".html";
    std::ofstream html_file(temp_html);
    if (!html_file.is_open()) {
        fprintf(stderr, "# Failed to create temp HTML file\n");
        return false;
    }
    html_file << html;
    html_file.close();

    // Build wkhtmltopdf command
    std::string cmd = "wkhtmltopdf --quiet --print-media-type --page-size A4 --margin-top 10 --margin-bottom 10 ";
    cmd += "--margin-left 5 --margin-right 5 ";
    cmd += "\"" + temp_html + "\" \"" + output_path + "\" 2>/dev/null";

    int result = system(cmd.c_str());
    if (result != 0) {
        fprintf(stderr, "# wkhtmltopdf failed (result=%d)\n", result);
        return false;
    }

    // Clean up temp file
    std::remove(temp_html.c_str());

    fprintf(stderr, "# Individual invoice PDF written to %s\n", output_path.c_str());
    return true;
}

CommunityStatistics VirtualMeterCalculator::generate_statistics() {
    CommunityStatistics stats;
    if (!dc_ || res_.empty() || n_meters_ == 0) {
        return stats;
    }

    const auto& meters = config_.get_all_meters();
    stats.meter_stats.resize(n_meters_);

    // Initialize meter stats
    for (int j = 0; j < n_meters_; j++) {
        stats.meter_stats[j].id = meters[j].id;
        stats.meter_stats[j].name = meters[j].name;
    }

    // Initialize flow matrix (n_meters_ x n_meters_)
    stats.flow_matrix.resize(n_meters_);
    for (auto& row : stats.flow_matrix) {
        row.resize(n_meters_, 0.0f);
    }

    // Accumulate hourly stats and calculate energy flows
    for (size_t i = 0; i < res_.size(); i++) {
        const auto& r = res_[i];
        time_t epoch = r.timestamp;
        int hour = 0;
        struct tm* tm_info = localtime(&epoch);
        if (tm_info) hour = tm_info->tm_hour;

        // For each meter, calculate what fraction of internal energy they provide
        // and what fraction they consume
        float prod_ratios[64] = {0};  // Per-meter production ratio to total
        float cons_ratios[64] = {0};  // Per-meter consumption ratio to total

        // Calculate each meter's production/consumption proportions
        for (int j = 0; j < n_meters_; j++) {
            int32_t prod = get_prod(j, epoch);
            int32_t cons = get_cons(j, epoch);

            if (prod != MISSING_DATA && prod > 0) {
                stats.meter_stats[j].hourly_prod[hour] += prod / 1000.0f;
                stats.meter_stats[j].total_prod_kwh += prod / 1000.0f;
            }
            if (cons != MISSING_DATA && cons > 0) {
                stats.meter_stats[j].hourly_cons[hour] += cons / 1000.0f;
                stats.meter_stats[j].total_cons_kwh += cons / 1000.0f;
            }
        }

        // Distribute internal energy flows proportionally
        // Internal energy goes from producers to consumers
        if (r.int_energy > 0) {
            // First, calculate total production and consumption for this interval
            float total_prod = 0, total_cons = 0;
            float prod_vals[64] = {0};
            float cons_vals[64] = {0};

            for (int j = 0; j < n_meters_; j++) {
                if (pdata_[j][i] != 65535 && pdata_[j][i] > 0) {
                    prod_vals[j] = pdata_[j][i];
                    total_prod += prod_vals[j];
                }
                if (cdata_[j][i] != 65535 && cdata_[j][i] > 0) {
                    cons_vals[j] = cdata_[j][i];
                    total_cons += cons_vals[j];
                }
            }

            // Calculate each meter's share of production/consumption
            float prod_share[64] = {0}, cons_share[64] = {0};
            for (int j = 0; j < n_meters_; j++) {
                if (total_prod > 0) prod_share[j] = prod_vals[j] / total_prod;
                if (total_cons > 0) cons_share[j] = cons_vals[j] / total_cons;
            }

            // Calculate internal energy that flows from producers to consumers
            float internal_energy = r.int_energy;  // Total internal energy in this interval

            // Populate the flow matrix: energy from producer j to consumer i
            for (int producer = 0; producer < n_meters_; producer++) {
                for (int consumer = 0; consumer < n_meters_; consumer++) {
                    // Internal energy from producer to consumer = proportional to both shares
                    float flow = internal_energy * prod_share[producer] * cons_share[consumer];
                    stats.flow_matrix[producer][consumer] += flow / 1000.0f;  // Convert to kWh
                }
            }

            // Each meter gets their share of internal energy proportionally
            for (int j = 0; j < n_meters_; j++) {
                int32_t prod = get_prod(j, epoch);
                int32_t cons = get_cons(j, epoch);

                if (prod != MISSING_DATA) {
                    float my_int_prod = get_prod_int(j, epoch);
                    stats.meter_stats[j].total_int_prod_kwh += my_int_prod / 1000.0f;
                }
                if (cons != MISSING_DATA) {
                    float my_int_cons = get_cons_int(j, epoch);
                    stats.meter_stats[j].total_int_cons_kwh += my_int_cons / 1000.0f;
                }
            }
        }
    }

    // Calculate derived ratios and net balances
    for (int j = 0; j < n_meters_; j++) {
        auto& m = stats.meter_stats[j];

        // Self-consumption: own production used for own consumption
        // This is a simplified estimate - assume proportional allocation
        float self_cons = 0;
        if (m.total_prod_kwh > 0 && m.total_cons_kwh > 0) {
            // Estimate self-consumption based on when they produce vs when they consume
            for (int h = 0; h < 24; h++) {
                float cons_ratio = m.hourly_cons[h] / m.total_cons_kwh;
                // Self-consumption occurs when both production and consumption happen together
                self_cons += m.hourly_prod[h] * std::min(1.0f, cons_ratio);
            }
            m.self_consumption_kwh = self_cons;
            m.self_consumption_ratio = self_cons / m.total_cons_kwh;
        }

        // Energy independence: internal consumption / total consumption
        if (m.total_cons_kwh > 0) {
            m.energy_independence_ratio = m.total_int_cons_kwh / m.total_cons_kwh;
        }

        // Net balance
        float net = m.total_prod_kwh - m.total_cons_kwh;
        stats.net_balances.emplace_back(m.id, net);
    }

    // Calculate community totals
    float total_cons = 0, total_prod = 0, total_int_cons = 0, total_int_prod = 0;
    for (const auto& m : stats.meter_stats) {
        total_cons += m.total_cons_kwh;
        total_prod += m.total_prod_kwh;
        total_int_cons += m.total_int_cons_kwh;
        total_int_prod += m.total_int_prod_kwh;
    }
    stats.total_internal_energy = (total_int_cons + total_int_prod) / 2.0f;  // Should be equal

    // Grid totals
    stats.total_grid_consumption = total_cons - total_int_cons;
    stats.total_grid_feedin = total_prod - total_int_prod;

    // Community self-sufficiency
    if (total_cons > 0) {
        stats.self_sufficiency_ratio = total_int_cons / total_cons;
    }

    // Top rankings (by absolute values)
    stats.top_producers = stats.net_balances;
    stats.top_consumers = stats.net_balances;
    stats.most_self_sufficient.resize(n_meters_);
    for (int j = 0; j < n_meters_; j++) {
        stats.most_self_sufficient[j] = {stats.meter_stats[j].id, stats.meter_stats[j].energy_independence_ratio};
    }

    // Sort producers (highest net positive = most producer)
    std::sort(stats.top_producers.begin(), stats.top_producers.end(),
              [](const auto& a, const auto& b) { return a.second > b.second; });

    // Sort consumers (highest consumption)
    std::sort(stats.top_consumers.begin(), stats.top_consumers.end(),
              [&stats, this](const auto& a, const auto& b) {
                  int idx_a = -1, idx_b = -1;
                  const auto& meters = config_.get_all_meters();
                  for (int i = 0; i < n_meters_; i++) {
                      if (meters[i].id == a.first) idx_a = i;
                      if (meters[i].id == b.first) idx_b = i;
                  }
                  if (idx_a >= 0 && idx_b >= 0) {
                      return stats.meter_stats[idx_a].total_cons_kwh > stats.meter_stats[idx_b].total_cons_kwh;
                  }
                  return false;
              });

    // Sort most self-sufficient (highest ratio)
    std::sort(stats.most_self_sufficient.begin(), stats.most_self_sufficient.end(),
              [](const auto& a, const auto& b) { return a.second > b.second; });

    return stats;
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

std::string VirtualMeterCalculator::format_statistics_json(const CommunityStatistics& stats) {
    std::ostringstream json;

    json << "{\n";

    // Meter names for reference
    json << "  \"meter_names\": [";
    for (size_t j = 0; j < stats.meter_stats.size(); j++) {
        if (j > 0) json << ", ";
        json << "\"" << json_escape(stats.meter_stats[j].name) << "\"";
    }
    json << "],\n";

    // Hourly patterns
    json << "  \"hourly_patterns\": {\n";
    int meter_count = stats.meter_stats.size();
    for (int h = 0; h < 24; h++) {
        json << "    \"" << h << "\": {\"prod\": [";
        for (int j = 0; j < meter_count; j++) {
            if (j > 0) json << ", ";
            json << stats.meter_stats[j].hourly_prod[h];
        }
        json << "], \"cons\": [";
        for (int j = 0; j < meter_count; j++) {
            if (j > 0) json << ", ";
            json << stats.meter_stats[j].hourly_cons[h];
        }
        json << "]}";
        if (h < 23) json << ",";
        json << "\n";
    }
    json << "  },\n";

    // Meter stats
    json << "  \"meter_stats\": [";
    for (size_t j = 0; j < stats.meter_stats.size(); j++) {
        const auto& m = stats.meter_stats[j];
        json << "{\n";
        json << "    \"id\": \"" << json_escape(m.id) << "\",\n";
        json << "    \"name\": \"" << json_escape(m.name) << "\",\n";
        json << "    \"total_prod_kwh\": " << m.total_prod_kwh << ",\n";
        json << "    \"total_cons_kwh\": " << m.total_cons_kwh << ",\n";
        json << "    \"total_int_prod_kwh\": " << m.total_int_prod_kwh << ",\n";
        json << "    \"total_int_cons_kwh\": " << m.total_int_cons_kwh << ",\n";
        json << "    \"net_kwh\": " << (m.total_prod_kwh - m.total_cons_kwh) << ",\n";
        json << "    \"energy_independence_ratio\": " << m.energy_independence_ratio << "\n";
        json << "  }";
        if (j < stats.meter_stats.size() - 1) json << ",";
        json << "\n";
    }
    json << "  ],\n";

    // Energy flow matrix (who got energy from whom)
    json << "  \"flow_matrix\": [\n";
    for (size_t producer = 0; producer < stats.flow_matrix.size(); producer++) {
        json << "    [";
        for (size_t consumer = 0; consumer < stats.flow_matrix[producer].size(); consumer++) {
            if (consumer > 0) json << ", ";
            json << stats.flow_matrix[producer][consumer];
        }
        json << "]";
        if (producer < stats.flow_matrix.size() - 1) json << ",";
        json << "\n";
    }
    json << "  ],\n";

    // Community totals
    json << "  \"community\": {\n";
    json << "    \"total_internal_energy\": " << stats.total_internal_energy << ",\n";
    json << "    \"total_grid_consumption\": " << stats.total_grid_consumption << ",\n";
    json << "    \"total_grid_feedin\": " << stats.total_grid_feedin << ",\n";
    json << "    \"self_sufficiency_ratio\": " << stats.self_sufficiency_ratio << "\n";
    json << "  },\n";

    // Billing rates for CHF conversion
    json << "  \"rates\": {\n";
    json << "    \"internal_rate\": " << config_.get_internal_rate() << ",\n";
    json << "    \"grid_consumption_rate\": " << config_.get_grid_consumption_rate() << ",\n";
    json << "    \"grid_feedin_rate\": " << config_.get_grid_feedin_rate() << "\n";
    json << "  }\n";

    json << "}\n";

    return json.str();
}

std::string VirtualMeterCalculator::format_intervals_json() {
    std::ostringstream json;

    if (res_.empty()) {
        json << "{\"meters\": [],\"x\": [],\"grid_draw_kwh\": [],\"grid_feedin_kwh\": [],\"total_cons_kwh\": [],\"prod_int_kwh\": [],\"cons_int_kwh\": []}\n";
        return json.str();
    }

    const auto& meters = config_.get_all_meters();
    int num_slots = end_idx_ - start_idx_;

    json << "{\n";
    json << "  \"start\": " << start_ << ",\n";
    json << "  \"end\": " << end_ << ",\n";

    // Meter metadata with is_producer flag
    json << "  \"meters\": [";
    for (int j = 0; j < n_meters_; j++) {
        if (j > 0) json << ", ";
        bool has_prod = false;
        for (int i = 0; i < num_slots; i++) {
            if (pdata_[j][i] != 65535 && pdata_[j][i] > 0) {
                has_prod = true;
                break;
            }
        }
        json << "{\"id\": \"" << json_escape(meters[j].id) << "\", "
             << "\"name\": \"" << json_escape(meters[j].name) << "\", "
             << "\"is_producer\": " << (has_prod ? "true" : "false") << "}";
    }
    json << "],\n";

    // Timestamps (epoch ms) — shared across all series
    json << "  \"x\": [";
    for (int i = 0; i < num_slots; i++) {
        if (i > 0) json << ", ";
        json << (res_[i].timestamp * 1000LL);
    }
    json << "],\n";

    // Grid draw: net consumption from grid per 15-min slot (kWh)
    json << "  \"grid_draw_kwh\": [";
    for (int i = 0; i < num_slots; i++) {
        if (i > 0) json << ", ";
        int32_t cons = res_[i].cons_sum;
        int32_t prod = res_[i].prod_sum;
        if (cons > prod) {
            json << (cons - prod) / 1000.0;
        } else {
            json << "0";
        }
    }
    json << "],\n";

    // Grid feed-in: net production to grid per 15-min slot (kWh)
    json << "  \"grid_feedin_kwh\": [";
    for (int i = 0; i < num_slots; i++) {
        if (i > 0) json << ", ";
        int32_t prod = res_[i].prod_sum;
        int32_t cons = res_[i].cons_sum;
        if (prod > cons) {
            json << (prod - cons) / 1000.0;
        } else {
            json << "0";
        }
    }
    json << "],\n";

    // Total consumption: all power used regardless of source (kWh per slot)
    json << "  \"total_cons_kwh\": [";
    for (int i = 0; i < num_slots; i++) {
        if (i > 0) json << ", ";
        json << res_[i].cons_sum / 1000.0;
    }
    json << "],\n";

    // Per-meter internal sales (prod_int) — kWh per 15-min slot
    // Each element of the outer array is one meter's time series
    json << "  \"prod_int_kwh\": [";
    for (int j = 0; j < n_meters_; j++) {
        if (j > 0) json << ", ";
        json << "[";
        for (int i = 0; i < num_slots; i++) {
            if (i > 0) json << ", ";
            float val = get_prod_int(j, res_[i].timestamp);
            if (val < 0) {
                json << "0";
            } else {
                json << val / 1000.0f;
            }
        }
        json << "]";
    }
    json << "],\n";

    // Per-meter internal consumption (cons_int) — kWh per 15-min slot
    json << "  \"cons_int_kwh\": [";
    for (int j = 0; j < n_meters_; j++) {
        if (j > 0) json << ", ";
        json << "[";
        for (int i = 0; i < num_slots; i++) {
            if (i > 0) json << ", ";
            float val = get_cons_int(j, res_[i].timestamp);
            if (val < 0) {
                json << "0";
            } else {
                json << val / 1000.0f;
            }
        }
        json << "]";
    }
    json << "]\n";

    json << "}\n";
    return json.str();
}

// ── Swiss QR Bill ──────────────────────────────────────────────

// ISO 13616 IBAN validation (mod-97). The Swiss QR bill only permits IBANs
// with a CH or LI country code, without spaces.
static bool qr_iban_valid(const std::string& iban) {
    if (iban.size() != 21) return false;
    if (!((iban[0] == 'C' && iban[1] == 'H') ||
          (iban[0] == 'L' && iban[1] == 'I'))) return false;
    if (!std::isdigit((unsigned char)iban[2]) ||
        !std::isdigit((unsigned char)iban[3])) return false;
    for (size_t i = 4; i < iban.size(); ++i) {
        unsigned char c = (unsigned char)iban[i];
        if (!std::isalnum(c)) return false;
        if (std::isalpha(c) && !std::isupper(c)) return false;
    }
    // Move the first four characters to the end, map A-Z to 10-35 and reduce
    // mod 97 incrementally so no big-integer arithmetic is needed.
    std::string r = iban.substr(4) + iban.substr(0, 4);
    int mod = 0;
    for (char c : r) {
        unsigned char u = (unsigned char)c;
        if (std::isdigit(u)) {
            mod = (mod * 10 + (u - '0')) % 97;
        } else {
            mod = (mod * 100 + (std::toupper(u) - 'A' + 10)) % 97;
        }
    }
    return mod == 1;
}

std::string VirtualMeterCalculator::generate_swiss_qr_data(const MeterBill& bill) const {
    if (!config_.has_creditor_info()) return "";

    // A payment part only makes sense for a payable amount. Credit balances
    // (negative total) used to fall through to an open-amount QR bill, which
    // lets the debtor pay an arbitrary amount to the creditor.
    if (!(bill.total_chf >= 0.01)) return "";

    std::ostringstream qr;
    qr << "SPC\n";
    qr << "0200\n";
    qr << "1\n";

    // IBAN – strip spaces
    std::string iban = config_.get_creditor_iban();
    std::string iban_clean;
    for (char c : iban) if (!std::isspace((unsigned char)c)) iban_clean += c;
    if (!qr_iban_valid(iban_clean)) {
        fprintf(stderr, "[ERROR] Invalid creditor IBAN '%s' (ISO 13616 check "
                        "failed) - refusing to generate Swiss QR data\n",
                iban_clean.c_str());
        return "";
    }
    qr << iban_clean << "\n";

    // Creditor (structured address: S)
    qr << "S\n";
    qr << config_.get_creditor_name() << "\n";
    qr << config_.get_creditor_street() << "\n";
    qr << config_.get_creditor_house() << "\n";
    // No c/o line if empty - postcode follows directly after house number
    qr << config_.get_creditor_postcode() << "\n";
    qr << config_.get_creditor_city() << "\n";
    qr << config_.get_creditor_country() << "\n";

    // Superordinate creditor (7 empty lines - not used)
    for (int _i = 0; _i < 7; ++_i) qr << "\n";

    // Amount (fixed; credit/zero bills never reach here)
    qr << std::fixed << std::setprecision(2) << bill.total_chf << "\n";
    // Currency
    qr << "CHF\n";

    // Debtor (structured address: S)
    qr << "S\n";
    qr << bill.name << "\n";

    // Parse debtor address from structured fields in meter metadata
    const MeterMetadata* meta = config_.get_meter_metadata(bill.id);
    std::string d_street, d_house, d_postcode, d_city;

    if (meta) {
        // Parse address field (street + house number)
        if (!meta->address.empty()) {
            auto s = meta->address;
            auto sp = s.find_last_of(" \t");
            if (sp != std::string::npos && sp > 0 && sp < s.size() - 1) {
                d_street = s.substr(0, sp);
                d_house = s.substr(sp + 1);
            } else {
                d_street = s;
            }
        }
        // Parse address_line2 field (postcode + city)
        if (!meta->address_line2.empty()) {
            auto s = meta->address_line2;
            auto sp = s.find_first_of(" \t");
            if (sp != std::string::npos && sp > 0 && sp < s.size() - 1) {
                d_postcode = s.substr(0, sp);
                d_city = s.substr(sp + 1);
            } else {
                d_postcode = s;
            }
        }
    }

    qr << d_street << "\n";
    qr << d_house << "\n";
    // No c/o line if empty - postcode follows directly after house number
    qr << d_postcode << "\n";
    qr << d_city << "\n";
    qr << "CH\n";

    // No structured reference - use free-text message
    qr << "NON\n";
    qr << "\n";
    qr << "Energie VZEV Zaehler " << bill.id << "\n";
    // No line break after the last element (IG QR-Rechnung v2.3, 4.1.4).
    qr << "EPD";

    std::string qr_str = qr.str();
    fprintf(stderr, "[DEBUG] Swiss QR Data:\n%s\n", qr_str.c_str());

    return qr_str;
}

std::string VirtualMeterCalculator::generate_swiss_qr_svg(const std::string& qr_data) const {
    if (qr_data.empty()) return "";

    std::string tmp_data = "/tmp/qr_data_" + std::to_string(getpid()) + ".txt";
    std::string tmp_svg  = "/tmp/qr_svg_"  + std::to_string(getpid()) + ".svg";

    std::ofstream df(tmp_data, std::ios::binary);
    if (!df.is_open()) return "";
    df << qr_data;
    df.close();

    // Error correction level M is mandatory for Swiss QR bills (IG 2.5).
    std::string cmd = "qrencode --type SVG --svg-path -l M -m 4 -o " + tmp_svg
                    + " -r " + tmp_data + " 2>&1";
    int rc = system(cmd.c_str());
    std::remove(tmp_data.c_str());
    if (rc != 0) {
        fprintf(stderr, "[ERROR] qrencode failed (exit %d). Is qrencode installed? "
                        "Install: sudo apt install qrencode\n", rc);
        return "";
    }

    std::ifstream sf(tmp_svg);
    if (!sf.is_open()) { std::remove(tmp_svg.c_str()); return ""; }
    std::string raw((std::istreambuf_iterator<char>(sf)),
                     std::istreambuf_iterator<char>());
    sf.close();
    std::remove(tmp_svg.c_str());

    // ── Locate <svg> node ──
    size_t svg_tag = raw.find("<svg");
    size_t svg_end = raw.find("</svg>");
    if (svg_tag == std::string::npos || svg_end == std::string::npos) return raw;

    // ── Extract viewBox dimensions (parsed naively) ──
    size_t vb = raw.find("viewBox=", svg_tag);
    float vb_w = 57.0f, vb_h = 57.0f;
    if (vb != std::string::npos && vb < svg_end) {
        size_t q1 = raw.find('"', vb + 8);
        size_t q2 = raw.find('"', q1 + 1);
        if (q1 != std::string::npos && q2 != std::string::npos && q2 < svg_end) {
            std::string box = raw.substr(q1 + 1, q2 - q1 - 1);
            float vals[4] = {0};
            int n = 0;
            std::istringstream iss(box);
            for (int i = 0; i < 4 && iss >> vals[i]; ++i) n = i + 1;
            if (n >= 4) { vb_w = vals[2]; vb_h = vals[3]; }
        }
    }

    float cx = vb_w / 2.0f;
    float cy = vb_h / 2.0f;
    float pad  = std::min(vb_w, vb_h) * 0.055f;  // white margin around cross
    float hw   = std::min(vb_w, vb_h) * 0.022f;  // half-width of red bars

    // ── Swiss cross elements (directly inside the SVG) ──
    std::ostringstream cross;
    cross << "\n<g id=\"swiss-cross\">"
          << "<rect x=\"" << (cx - pad) << "\" y=\"" << (cy - pad)
          << "\" width=\"" << (pad * 2) << "\" height=\"" << (pad * 2)
          << "\" fill=\"#ffffff\" stroke=\"none\"/>"
          << "<rect x=\"" << (cx - hw)  << "\" y=\"" << (cy - pad)
          << "\" width=\"" << (hw * 2)  << "\" height=\"" << (pad * 2)
          << "\" fill=\"red\" stroke=\"none\"/>"
          << "<rect x=\"" << (cx - pad) << "\" y=\"" << (cy - hw)
          << "\" width=\"" << (pad * 2) << "\" height=\"" << (hw * 2)
          << "\" fill=\"red\" stroke=\"none\"/>"
          << "</g>";
    // ── Pin the printed symbol to 46 x 46 mm (IG QR-Rechnung v2.3, 6.4) ──
    // qrencode adds a 4-module quiet zone on every side (-m 4); the 46 mm
    // requirement applies to the symbol without the quiet zone.
    std::string svg_tag_str = raw.substr(svg_tag, svg_end - svg_tag);
    {
        const float quiet_units = 8.0f;  // 4 modules on each side
        float symbol_units = std::max(1.0f, vb_w - quiet_units);
        // wkhtmltopdf lays the invoice out in a wider viewport and shrinks it
        // to the A4 printable width; pre-scale so 46 mm survive on paper.
        const float kPrintScale = 0.7998f;
        float total_mm = 46.0f * vb_w / symbol_units / kPrintScale;

        const char* attrs[2] = {"width", "height"};
        for (const char* attr : attrs) {
            size_t p = svg_tag_str.find(std::string(" ") + attr + "=\"");
            if (p != std::string::npos) {
                size_t e = svg_tag_str.find('"', p + std::string(attr).size() + 3);
                if (e != std::string::npos) svg_tag_str.erase(p, e - p + 1);
            }
        }
        char dims[80];
        snprintf(dims, sizeof(dims), " width=\"%.2fmm\" height=\"%.2fmm\"", total_mm, total_mm);
        size_t ins = svg_tag_str.find("<svg");
        if (ins != std::string::npos) svg_tag_str.insert(ins + 4, dims);
    }
    std::string svg_out = svg_tag_str + cross.str() + "</svg>";
    return svg_out;
}

std::string VirtualMeterCalculator::format_qr_bill_html(const MeterBill& bill) const {
    std::string svg = generate_swiss_qr_svg(generate_swiss_qr_data(bill));
    if (svg.empty()) return "";

    std::ostringstream out;
    out << R"(
        <div style="page-break-before:always; margin-top:30px; padding:18px;
                    border:1.5px solid #000; font-size:10px; font-family:Arial,sans-serif;">
            <div style="font-size:14px; font-weight:bold; padding-bottom:8px;
                        margin-bottom:12px;">
                Zahlteil QR-Rechnung
            </div>
            <table style="width:100%; border-collapse:collapse;"><tr>
                <!-- Left -->
                <td style="vertical-align:top; line-height:1.5; padding-right:20px; text-align: left; border: none;">
                    <div style="margin-bottom:8px;">
                        <strong>Konto / Zahlbar an:</strong><br>
                        )" << config_.get_creditor_iban() << R"(<br>
)" << config_.get_creditor_name() << R"(<br>
)" << config_.get_creditor_street() << R"(<br>
)" << config_.get_creditor_house() << R"(<br>
)" << config_.get_creditor_postcode() << R"( )" << config_.get_creditor_city() << R"(
                    </div>
                    <div style="margin-bottom:8px;">
                        <strong>Zahlbar durch:</strong><br>
                        )" << bill.name << R"(<br>
                        )" << bill.address << R"(<br>
                        )" << bill.address_line2 << R"(
                    </div>
                    <div style="margin-bottom:8px;">
                        <strong>Referenz:</strong> &ndash;
                        &nbsp; <strong>Info:</strong> Energie VZEV<br>
                        Z&auml;hler )" << "..." << bill.id.substr(bill.id.size() > 6 ? bill.id.size() - 6 : 0) << R"(
                    </div>
                    <div style="margin-top:10px; padding:6px 12px; border:1px solid #000;
                                display:inline-block; font-size:12px;">
                        <strong>W&auml;hrung</strong> &nbsp; <strong>Betrag</strong><br>
                        CHF &nbsp; &nbsp;)" << (bill.total_chf > 0 ? format_chf(bill.total_chf) : std::string("offen")) << R"(
                    </div>
                </td>
                <!-- Right: QR code -->
                <td style="vertical-align:top; width:150px; text-align: left; border: none;">
                    )" << svg << R"(
                </td>
            </tr></table>
        </div>
    )";
    return out.str();
}

} // namespace
