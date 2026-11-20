/*
 * Copyright (c) 2026 Thomas Meyer <thomas@familiemeyer.ch>
 * SPDX-License-Identifier: MIT
 */
#pragma once

#include <string>
#include <vector>
#include <map>
#include <cstdint>
#include <time.h>
#include "vzevdata_collection.h"

namespace vzev {

struct MeterMetadata {
    std::string id;
    std::string name;
    std::string address;
    std::string address_line2;
    std::string address_line3;
};

// Sentinel value for missing/invalid data
constexpr int32_t MISSING_DATA = -1;

// How the internally-produced energy pool is allocated between participants.
enum class AllocMode {
    PRO_RATA = 0,   // Scheme A: everyone's consumption/production scaled by the same
                    // community sufficiency factor (internal = min(sumP, sumC)).
                    // Default.
    SELF_FIRST = 1  // Scheme B: each meter first consumes its own production, only the
                    // leftover surplus is pooled and shared among uncovered consumers.
};

// Billing model: how the internal energy exchange is charged.
enum class BillingModel {
    VZEV = 0,   // VZEV: grid operator nets out internal exchange; VZEV keeps the
                // spread between grid_rate and internal_rate as revenue. Default.
    LEG  = 1,   // LEG: grid operator charges full consumption; LEG re-charges internal
                // kWh at leg_draw_rate and credits producers at leg_feedin_rate.
                // The spread (leg_draw_rate - leg_feedin_rate) is the LEG's billing fee.
};

struct IntervalResult {
    // Timestamps
    time_t timestamp;


    int32_t cons_sum;
    int32_t prod_sum;

    int32_t int_energy; //internal traded energy
    float relative_int_cons;  //relative internal coverage of consumption. E.g. 1.0 --> all consumption is internally covered
    float relative_int_prod;  //relative internal coverage of production. E.g. 1.0 --> all production is internally used, 0.5 --> half is used, half is fed in

};

struct DeviationResult {
    // Total kWh deviation across all intervals
    double prod_deviation_kwh;   // Difference between summed and calculated production (positive = provider shows more)
    double cons_deviation_kwh;   // Difference between summed and calculated consumption (positive = provider shows more)

    // Monetary impact (CHF)
    double overpayment_chf;       // How much we would have overpaid due to provider's wrong sum
};

// Per-meter hourly statistics
struct MeterHourlyStats {
    std::string id;
    std::string name;

    // Hour 0-23 -> totals in kWh
    float hourly_prod[24] = {0};
    float hourly_cons[24] = {0};

    // Summary stats
    float total_prod_kwh = 0;
    float total_cons_kwh = 0;
    float total_int_prod_kwh = 0;  // internally sold
    float total_int_cons_kwh = 0;  // internally bought
    float self_consumption_kwh = 0;  // own production used for own consumption
    float self_consumption_ratio = 0;  // 0-1 scale
    float energy_independence_ratio = 0;  // internal / total consumption
};

// Energy flow from one meter to another (aggregated)
struct EnergyFlow {
    std::string from_id;
    std::string from_name;
    std::string to_id;
    std::string to_name;
    float kwh = 0;  // Energy transferred
};

// Complete statistics for the community
struct CommunityStatistics {
    // Per-meter hourly patterns
    std::vector<MeterHourlyStats> meter_stats;

    // Energy flow matrix: flow_matrix[source_idx][dest_idx] = kwh
    std::vector<std::vector<float>> flow_matrix;

    // Net balances (production - consumption) per meter
    std::vector<std::pair<std::string, float>> net_balances;  // id, net_kwh (positive = net producer)

    // Community totals
    float total_internal_energy = 0;
    float total_grid_consumption = 0;
    float total_grid_feedin = 0;
    float self_sufficiency_ratio = 0;  // internal / total consumption

    // Top producers/consumers rankings
    std::vector<std::pair<std::string, float>> top_producers;   // id, production_kwh
    std::vector<std::pair<std::string, float>> top_consumers;   // id, consumption_kwh
    std::vector<std::pair<std::string, float>> most_self_sufficient;  // id, ratio 0-1
};

// Bill totals for a single meter over a time period
struct MeterBill {
    std::string id;
    std::string name;
    std::string address;
    std::string address_line2;
    std::string address_line3;

    // Consumption breakdown (kWh)
    float cons_int_total;  // Consumed from internal/local production
    float cons_ext_total;  // Consumed from grid (draw from grid)

    // Production breakdown (kWh)
    float prod_int_total;  // Produced and sold locally to community
    float prod_ext_total;  // Produced and fed to grid

    // Consumption charges (CHF) - amounts owed
    double cons_grid_chf;     // Grid consumption charge (positive = cost)
    double cons_internal_chf;  // Internal consumption charge (positive = cost)

    // Production revenue (CHF) - amounts earned
    double prod_local_chf;    // Revenue from local sales (positive = income)
    double prod_feedin_chf;   // Revenue from grid feed-in (positive = income)

    double total_chf;         // Total amount (consumption costs - production revenue)

    // Rates for display (CHF per kWh)
    double grid_rate;
    double internal_rate;
    double feedin_rate;
    double internal_feedin_rate;   // rate credited to producers for locally-used production

    // Monthly fees (prorated by months in billing period)
    double monthly_fee_chf;     // Messgebühr (metering fee)
    double vzev_share_fee_chf;  // Anteil Grundgebühr vZEV
    double billing_cost_chf;      // Abrechnungskosten (billing cost)
    int billing_months;           // Number of months for prorating
};

class VirtualMeterConfig {
    std::string summed_meter_id_;
    std::vector<MeterMetadata> individual_meters_;
    std::map<std::string, size_t> meter_index_; // id -> index in vector

    // Pricing (CHF per kWh)
    double grid_consumption_rate_ = 0.0;   // Cost for consuming from grid
    double internal_rate_ = 0.0;         // Rate for internal solar consumption
    double grid_feedin_rate_ = 0.0;       // Compensation for feeding to grid

    // LEG pricing (optional, only used when billing_model_ == LEG).
    // leg_draw_rate: what the LEG charges members for kWh consumed from the internal pool.
    // leg_feedin_rate: what the LEG credits producers for kWh fed into the internal pool.
    // The spread (leg_draw_rate - leg_feedin_rate) is the LEG's billing fee per kWh.
    double leg_draw_rate_ = 0.0;
    double leg_feedin_rate_ = 0.0;
    BillingModel billing_model_ = BillingModel::VZEV;

    // Monthly fixed fees (CHF)
    double monthly_fee_ = 0.0;           // Messgebühr
    double vzev_share_fee_ = 0.0;          // Anteil Grundgebühr vZEV
    double billing_cost_ = 0.0;            // Abrechnungskosten

 // Creditor info for Swiss QR Bill (optional)
 std::string creditor_name_;
 std::string creditor_street_;
 std::string creditor_house_;
 std::string creditor_postcode_;
 std::string creditor_city_;
 std::string creditor_country_;
 std::string creditor_iban_;

public:
    bool load(const std::string& config_path);  // Parses JSON config
    const std::string& get_summed_meter_id() const { return summed_meter_id_; }
    bool has_summed_meter_id() const { return !summed_meter_id_.empty(); }
    const MeterMetadata* get_meter_metadata(const std::string& id) const;
    const std::vector<MeterMetadata>& get_all_meters() const { return individual_meters_; }
    size_t get_meter_count() const { return individual_meters_.size(); }

    double get_grid_consumption_rate() const { return grid_consumption_rate_; }
    double get_internal_rate() const { return internal_rate_; }
    double get_grid_feedin_rate() const { return grid_feedin_rate_; }
    double get_monthly_fee() const { return monthly_fee_; }
 double get_vzev_share_fee() const { return vzev_share_fee_; }
double get_billing_cost() const { return billing_cost_; }
    double get_leg_draw_rate() const { return leg_draw_rate_; }
    double get_leg_feedin_rate() const { return leg_feedin_rate_; }
    BillingModel get_billing_model() const { return billing_model_; }
 // Creditor info for Swiss QR Bill
 const std::string& get_creditor_name() const { return creditor_name_; }
 const std::string& get_creditor_street() const { return creditor_street_; }
 const std::string& get_creditor_house() const { return creditor_house_; }
 const std::string& get_creditor_postcode() const { return creditor_postcode_; }
 const std::string& get_creditor_city() const { return creditor_city_; }
 const std::string& get_creditor_country() const { return creditor_country_; }
 const std::string& get_creditor_iban() const { return creditor_iban_; }
 bool has_creditor_info() const { return !creditor_iban_.empty(); }

    // Calculate billing months in the period
    int get_billing_months(time_t start_epoch, time_t end_epoch) const;
};

class VirtualMeterCalculator {
    VirtualMeterConfig config_;
    time_t start_=0, end_=0;
    const vzevdata_collection* dc_;
    std::vector<IntervalResult> res_;
    int start_idx_, end_idx_;
    const uint16_t* summed_prod_;
    const uint16_t* summed_cons_;
    int n_meters_;
    std::vector<const vzevdata*> vdata_;
    std::vector<const uint16_t*> pdata_;
    std::vector<const uint16_t*> cdata_;
    AllocMode alloc_mode_ = AllocMode::PRO_RATA;
    BillingModel billing_model_ = BillingModel::VZEV;

    // Precomputed per-meter, per-slot internal allocation (kWh in 10x-Wh units, like raw data).
    // int_prod_[meter][slot] = production counted as internal; int_cons_[meter][slot] likewise.
    // Negative value means missing data for that slot.
    std::vector<std::vector<float>> int_prod_;
    std::vector<std::vector<float>> int_cons_;
public:
    bool load_config(const std::string& config_path);
    void set_alloc_mode(AllocMode m) { alloc_mode_ = m; }
    AllocMode get_alloc_mode() const { return alloc_mode_; }
    void set_billing_model(BillingModel m) { billing_model_ = m; }
    BillingModel get_billing_model() const { return billing_model_; }
    std::vector<IntervalResult>& calculate(
        const vzevdata_collection& collection,
        time_t start, time_t end
    );
    bool is_enabled() const { return !config_.get_summed_meter_id().empty() || billing_model_ == BillingModel::LEG; }
    const VirtualMeterConfig& get_config() const { return config_; }

    int32_t get_prod_sum(time_t epoch);
    int32_t get_cons_sum(time_t epoch);

    int32_t get_net_prod(time_t epoch);  //external production export per 15 minute slow
    int32_t get_net_cons(time_t epoch);  //external consumption --> only one of prod or cons can be >0


    int32_t get_prod(int meter, time_t epoch);
    int32_t get_cons(int meter, time_t epoch);

    float get_prod_int(int meter, time_t epoch); //internally sold production
    float get_prod_ext(int meter, time_t epoch); //externally sold production
    float get_cons_int(int meter, time_t epoch); //internally bought consumption
    float get_cons_ext(int meter, time_t epoch); //externally bought consumption


    void checks();
    void export_csv(const std::string& filename);

    // Deviation calculation - how much we would have overpaid due to provider's wrong sum
    DeviationResult calculate_deviation();
    std::string format_deviation_report(DeviationResult dev);

    // Statistics generation
    CommunityStatistics generate_statistics();
    std::string format_statistics_json(const CommunityStatistics& stats);

    // Per-interval data for detailed time-series pages
    std::string format_intervals_json();

    // Bill generation
    std::vector<MeterBill> generate_bills(time_t period_start, time_t period_end);
    std::string format_bill(time_t period_start, time_t period_end);

    // Individual bill generation
    std::string format_invoice_html(time_t period_start, time_t period_end);
    std::string format_individual_bill_html(const MeterBill& bill, time_t period_start, time_t period_end);
    bool generate_invoice_pdf(const std::string& output_path, time_t period_start, time_t period_end);
    bool generate_individual_invoice_pdf(const std::string& output_path, const MeterBill& bill, time_t period_start, time_t period_end);

    // Swiss QR Bill generation
    std::string generate_swiss_qr_data(const MeterBill& bill) const;
    std::string generate_swiss_qr_svg(const std::string& qr_data) const;
    std::string format_qr_bill_html(const MeterBill& bill) const;
};

} // namespace