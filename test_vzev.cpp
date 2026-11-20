/*
 * Copyright (c) 2026 Thomas Meyer <thomas@familiemeyer.ch>
 * SPDX-License-Identifier: MIT
 */
#include "../vzevdata_collection.h"
#include <iostream>
#include <ctime>

int main() {
    vzev::vzevdata_collection coll;
    int count = coll.load_folder("data");
    std::cout << "Loaded " << count << " files" << std::endl;

    // Get data for the ID
    std::string test_id = "CH1028501234500000000000000001116";
    vzev::vzevdata *data = coll.get_data(test_id);
    
    if (data) {
        time_t base = 1769472000;
        struct tm t = {0};
        t.tm_year = 2026 - 1900; t.tm_mon = 5 - 1; t.tm_mday = 21;
        t.tm_hour = 22;
        time_t interval_start = timegm(&t);
        int slot_offset = (int)((interval_start - base) / 900);

        uint16_t *prod = data->get_proddata(0, 0);

        std::cout << "ID: " << data->get_id() << std::endl;
        std::cout << "First 5 prod values: ";
        for (int i = 0; i < 5; i++) std::cout << prod[slot_offset + i] << " ";
        std::cout << std::endl;

        std::cout << "\nProduction valid ranges:\n";
        data->print_valid_ranges(true);
        std::cout << "\nUsage valid ranges:\n";
        data->print_valid_ranges(false);
    } else {
        std::cout << "No data found for ID " << test_id << std::endl;
    }

    return 0;
}
