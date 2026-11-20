/*
 * Copyright (c) 2026 Thomas Meyer <thomas@familiemeyer.ch>
 * SPDX-License-Identifier: MIT
 */
#pragma once

#include <vector>
#include <string>
#include <cstdint>
#include <time.h>
#include <tuple>
#include <set>

namespace vzev {

// Extract all unique VSENationalIDs from an XML file
std::set<std::string> extract_all_ids(const char *filename);

// Helper to extract meter ID within a specific block (for multi-meter files)
std::string extract_id_in_block(const char* block_start, const char* block_end);


//helper function from ISO 8601 to epoch, all UTC (e.g. "2026-05-21T22:00:00Z" --> 1779400800)
time_t convert_fromisotime(const char *timestr);
time_t convert_fromtime(int year, int month, int day);  //e.g. 2026, 5, 21 --> 1779321600
std::string convert_toisotime(time_t epoch);
std::string extract_id(const char *filename);

class vzevdata {

    const time_t base_ = 1767225600;  //1.1.2026 0:00:0 UTC

    //production in 15 minute slots, uint16_t / 1000.0 --> kWh
    //65535 --> no data for that 15 minute slot
    //the base_ is the time of the first slot of the vector, the second slot then is 15*60 = 900 seconds later
    std::vector<uint16_t> prod_;
    //same as above but usage
    std::vector<uint16_t> use_;
    std::string id_; //e.g. "CH1028501234500000000000000000034"

public:
    int add_xml(const char *filename);
    int add_xml(std::string &file);
    int add_xml(std::string &file, const std::string& target_id);

    void print_info();

    time_t index2epoch(int index) const;

    std::string get_id() const
    {
        return id_;
    }

    time_t BaseEpoch() const { return base_; }

    //these return NULL if the requested period is not or not fully available
    uint16_t * get_proddata(time_t start, time_t end);
    uint16_t * get_proddata(int index, int minvalues);
    const uint16_t * get_proddata(time_t start, time_t end) const;
    const uint16_t * get_proddata(int index, int minvalues) const;

    uint16_t * get_usedata(time_t start, time_t end);
    uint16_t * get_usedata(int index, int minvalues);
    const uint16_t * get_usedata(time_t start, time_t end) const;
    const uint16_t * get_usedata(int index, int minvalues) const;

    std::vector<std::tuple<int, int>> get_valid_ranges(bool production = true) const;
    void print_valid_ranges(bool production = true);
};



} //namespace
