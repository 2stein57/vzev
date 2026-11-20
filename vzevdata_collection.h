/*
 * Copyright (c) 2026 Thomas Meyer <thomas@familiemeyer.ch>
 * SPDX-License-Identifier: MIT
 */
#pragma once

#include "vzevdata.h"
#include <map>
#include <string>

namespace vzev {

class vzevdata_collection {
    std::map<std::string, vzevdata> data_;

public:
    int load_folder(const char *folder);
    vzevdata* get_data(const std::string& id);
    const vzevdata* get_data(const std::string& id) const;
    size_t size() const { return data_.size(); }
    void print_endpoints() const;
};

} //namespace