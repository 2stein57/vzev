/*
 * Copyright (c) 2026 Thomas Meyer <thomas@familiemeyer.ch>
 * SPDX-License-Identifier: MIT
 */
#include "vzevdata_collection.h"
#include "vzevdata.h"
#include "file_util.h"
#include <dirent.h>
#include <cstring>
#include <cstdio>

namespace vzev {

int vzevdata_collection::load_folder(const char *folder)
{
    DIR *dir = opendir(folder);
    if (!dir) return -1;

    int count = 0;
    struct dirent *entry;
    while ((entry = readdir(dir)) != nullptr) {
        if (strstr(entry->d_name, ".xml") || strstr(entry->d_name, ".zstd") || strstr(entry->d_name, ".zst")) {
            std::string path = std::string(folder) + "/" + entry->d_name;

            // Read file content once (transparent decompression for .zstd files)
            std::string content = read_file(path.c_str());
            if (content.empty()) continue;

            // Get all meter IDs from this file
            std::set<std::string> ids = extract_all_ids(path.c_str());

            if (!ids.empty()) {
                fprintf(stderr, "# processing %s (found %d meters)\n", path.c_str(), (int)ids.size());

                // Process each meter in the file
                for (const auto& id : ids) {
                    auto& obj = data_[id];
                    obj.add_xml(content, id);
                    count++;
                }
            }
        }
    }
    closedir(dir);
    return count;
}

vzevdata* vzevdata_collection::get_data(const std::string& id)
{
    auto it = data_.find(id);
    if (it != data_.end()) {
        return &it->second;
    }
    return nullptr;
}

const vzevdata* vzevdata_collection::get_data(const std::string& id) const
{
    auto it = data_.find(id);
    if (it != data_.end()) {
        return &it->second;
    }
    return nullptr;
}

void vzevdata_collection::print_endpoints() const
{
    fprintf(stderr, "# Loaded endpoints (%zu):\n", data_.size());
    for (const auto& pair : data_) {
        fprintf(stderr, "#   - %s\n", pair.first.c_str());
    }
}

} //namespace