/*
 * Copyright (c) 2026 Thomas Meyer <thomas@familiemeyer.ch>
 * SPDX-License-Identifier: MIT
 */
#include "vzevdata.h"
#include "file_util.h"
#include <cstring>
#include <cstdlib>

namespace vzev {

time_t convert_fromisotime(const char *timestr)
{
    int year, month, day, hour, min, sec;
    if (sscanf(timestr, "%d-%d-%dT%d:%d:%d", &year, &month, &day, &hour, &min, &sec) != 6) {
        return 0;
    }
    struct tm t = {0};
    t.tm_year = year - 1900;
    t.tm_mon = month - 1;
    t.tm_mday = day;
    t.tm_hour = hour;
    t.tm_min = min;
    t.tm_sec = sec;
    return timegm(&t);
}

time_t convert_fromtime(int year, int month, int day)
{
    struct tm t = {0};
    t.tm_year = year - 1900;
    t.tm_mon = month - 1;
    t.tm_mday = day;
    t.tm_isdst = 0;
    return timegm(&t);
}

std::string convert_toisotime(time_t epoch)
{
    struct tm *t = gmtime(&epoch);
    char buf[64];
    sprintf(buf, "%04d-%02d-%02dT%02d:%02d:%02dZ",
            t->tm_year + 1900, t->tm_mon + 1, t->tm_mday,
            t->tm_hour, t->tm_min, t->tm_sec);
    return std::string(buf);
}

static uint16_t parse_kwh(const char *vol_str)
{
    double val = atof(vol_str);
    int milli = (int)(val * 1000.0 + 0.5);
    if (milli > 65534) milli = 65534;
    if (milli < 0) milli = 0;
    return (uint16_t)milli;
}

std::string extract_id(const char *filename)
{
    std::set<std::string> ids = extract_all_ids(filename);
    if (!ids.empty()) {
        return *ids.begin();  // Return first ID (backward compatible)
    }
    return "";
}

std::set<std::string> extract_all_ids(const char *filename)
{
    std::set<std::string> ids;
    std::string content = read_file(filename);
    if (content.empty()) return ids;

    const char *p = content.c_str();
    while ((p = strstr(p, "<rsm:VSENationalID")) != nullptr) {
        p = strchr(p, '>');
        if (p) {
            p++;
            const char *id_close = strstr(p, "</rsm:VSENationalID>");
            if (id_close && id_close > p) {
                std::string extracted_id(p, id_close - p);
                if (!extracted_id.empty()) {
                    ids.insert(extracted_id);
                }
            }
        }
        if (p) p++;
    }
    return ids;
}

std::string extract_id_in_block(const char* block_start, const char* block_end)
{
    const char* id_open = strstr(block_start, "<rsm:VSENationalID");
    if (id_open && id_open < block_end) {
        id_open = strchr(id_open, '>');
        if (id_open && id_open < block_end) {
            id_open++;
            const char* id_close = strstr(id_open, "</rsm:VSENationalID>");
            if (id_close && id_close < block_end && id_close > id_open) {
                return std::string(id_open, id_close - id_open);
            }
        }
    }
    return "";
}

int vzevdata::add_xml(const char *filename)
{
    std::string content = read_file(filename);
    if (content.empty()) return -1;
    return add_xml(content, "");
}

int vzevdata::add_xml(std::string &file)
{
    return add_xml(file, "");
}

int vzevdata::add_xml(std::string &file, const std::string& target_id)
{
    const char *p = file.c_str();

    // If target_id is specified and we have no id yet, set it to target_id
    if (id_.empty() && !target_id.empty()) {
        id_ = target_id;
    }

    while ((p = strstr(p, "<rsm:MeteringData>")) != nullptr) {
        p += 17;

        std::vector<uint16_t> *current_vec = nullptr;

        const char *md_end = strstr(p, "</rsm:MeteringData>");
        if (!md_end) break;

        const char *md_start = p;

        // Extract meter ID within this block for filtering
        std::string block_id = extract_id_in_block(md_start, md_end);

        // Skip blocks that don't match target_id (if target_id is specified)
        if (!target_id.empty() && block_id != target_id) {
            p = md_end + 17;
            continue;
        }

        // Check for production/consumption within this MeteringData block
        const char *prod_p = strstr(md_start, "<rsm:ProductionMeteringPoint>");
        const char *cons_p = strstr(md_start, "<rsm:ConsumptionMeteringPoint>");

        if (prod_p && prod_p < md_end) {
            current_vec = &prod_;
        } else if (cons_p && cons_p < md_end) {
            current_vec = &use_;
        }

        if (!current_vec) {
            p = md_end + 17;
            continue;
        }

        // Extract interval start from this specific MeteringData block
        time_t interval_start = 0;
        const char *interval = strstr(md_start, "<rsm:Interval>");
        if (interval && interval < md_end) {
            const char *start_dt = strstr(interval, "<rsm:StartDateTime>");
            if (start_dt && start_dt < md_end) {
                start_dt = strchr(start_dt, '>');
                if (start_dt && start_dt < md_end) {
                    start_dt++;
                    const char *end_dt = strstr(start_dt, "</rsm:StartDateTime>");
                    if (end_dt && end_dt < md_end) {
                        interval_start = convert_fromisotime(std::string(start_dt, end_dt - start_dt).c_str());
                    }
                }
            }
        }

        // Calculate slot offset from this block's interval
        int slot_offset = 0;
        if (interval_start >= base_) {
            slot_offset = (int)((interval_start - base_) / 900);
        }

        // Process observations in this block
        constexpr size_t MAX_SLOTS = 200000;
        const char *obs_p = p;
        while ((obs_p = strstr(obs_p, "<rsm:Observation>")) != nullptr && obs_p < md_end) {
            obs_p += 17;
            int seq = 0;

            const char *seq_start = strstr(obs_p, "<rsm:Sequence>");
            if (seq_start && seq_start < md_end) {
                seq_start += 14;
                const char *seq_end = strstr(seq_start, "</rsm:Sequence>");
                if (seq_end && seq_end < md_end) {
                    std::string val(seq_start, seq_end - seq_start);
                    if (!val.empty()) {
                        seq = atoi(val.c_str());
                    }
                }
            }

            const char *vol_start = nullptr, *vol_end = nullptr;
            const char *vol_p = strstr(obs_p, "<rsm:Volume>");
            if (vol_p && vol_p < md_end) {
                vol_start = vol_p + 12;
                vol_end = strstr(vol_start, "</rsm:Volume>");
            }

            if (vol_start && vol_end && seq > 0 && (size_t)seq < MAX_SLOTS) {
                size_t idx = (size_t)slot_offset + (size_t)seq - 1;
                if (idx < MAX_SLOTS) {
                    if (current_vec->size() <= idx) {
                        current_vec->resize(idx + 1, 65535);
                    }
                    std::string vol_str(vol_start, vol_end - vol_start);
                    uint16_t val = parse_kwh(vol_str.c_str());
                    (*current_vec)[idx] = val;
                }
            }
        }
        p = md_end + 17;
    }

    return 0;
}

uint16_t *vzevdata::get_proddata(time_t start, time_t end)
{
    if (start < base_ || end < base_) return nullptr;
    int start_idx = (int)((start - base_) / 900);
    int end_idx = (int)((end - base_) / 900);
    if (end_idx <= start_idx) return nullptr;
    return get_proddata(start_idx, end_idx - start_idx);
}

uint16_t *vzevdata::get_proddata(int index, int minvalues)
{
    if (index < 0 || (int)prod_.size() - index < minvalues) {
        return nullptr;
    }
    return prod_.data() + index;
}

uint16_t *vzevdata::get_usedata(time_t start, time_t end)
{
    if (start < base_ || end < base_) return nullptr;
    int start_idx = (int)((start - base_) / 900);
    int end_idx = (int)((end - base_) / 900);
    if (end_idx <= start_idx) return nullptr;
    return get_usedata(start_idx, end_idx - start_idx);
}

uint16_t *vzevdata::get_usedata(int index, int minvalues)
{
    if (index < 0 || (int)use_.size() - index < minvalues) {
        return nullptr;
    }
    return use_.data() + index;
}

time_t vzevdata::index2epoch(int index) const
{
    return base_ + (time_t)index * 900;
}

std::vector<std::tuple<int, int>> vzevdata::get_valid_ranges(bool production) const
{
    std::vector<std::tuple<int, int>> ranges;
    const std::vector<uint16_t>& data = production ? prod_ : use_;

    if (data.empty()) return ranges;

    int range_start = -1;
    for (size_t i = 0; i < data.size(); i++) {
        if (data[i] != 65535) {
            if (range_start < 0) {
                range_start = (int)i;
            }
        } else {
            if (range_start >= 0) {
                ranges.emplace_back(range_start, (int)i - 1);
                range_start = -1;
            }
        }
    }
    // Handle range ending at last element
    if (range_start >= 0) {
        ranges.emplace_back(range_start, (int)data.size() - 1);
    }

    return ranges;
}

void vzevdata::print_valid_ranges(bool production)
{
    auto ranges = get_valid_ranges(production);
    for (const auto& r : ranges) {
        int start = std::get<0>(r);
        int end = std::get<1>(r);
        printf("Valid range: %s -> %s (indices %d-%d)\n",
               convert_toisotime(index2epoch(start)).c_str(),
               convert_toisotime(index2epoch(end)).c_str(),
               start, end);
    }
}

void vzevdata::print_info()
{
    printf("base: %lu (%s)\n",(uint64_t)base_,convert_toisotime(base_).c_str());
    printf("name: %s\n",id_.c_str());
    printf("prod_ size=%d (%s)\n",(int)prod_.size(),convert_toisotime(index2epoch((int)prod_.size())).c_str());
    print_valid_ranges(true);
    printf("use_ size=%d (%s)\n",(int)use_.size(),convert_toisotime(index2epoch((int)use_.size())).c_str());
    print_valid_ranges(false);
}

const uint16_t * vzevdata::get_proddata(time_t start, time_t end) const
{
    if (start < base_ || end < base_) return nullptr;
    int start_idx = (int)((start - base_) / 900);
    int end_idx = (int)((end - base_) / 900);
    if (end_idx <= start_idx) return nullptr;
    return get_proddata(start_idx, end_idx - start_idx);
}

const uint16_t * vzevdata::get_proddata(int index, int minvalues) const
{
    if (index < 0 || (int)prod_.size() - index < minvalues) {
        return nullptr;
    }
    return prod_.data() + index;
}

const uint16_t * vzevdata::get_usedata(time_t start, time_t end) const
{
    if (start < base_ || end < base_) return nullptr;
    int start_idx = (int)((start - base_) / 900);
    int end_idx = (int)((end - base_) / 900);
    if (end_idx <= start_idx) return nullptr;
    return get_usedata(start_idx, end_idx - start_idx);
}

const uint16_t * vzevdata::get_usedata(int index, int minvalues) const
{
    if (index < 0 || (int)use_.size() - index < minvalues) {
        return nullptr;
    }
    return use_.data() + index;
}


} //namespace