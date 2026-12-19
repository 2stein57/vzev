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
#include <ctime>
#include <algorithm>
#include <vector>
#include <set>
#include <sys/stat.h>

namespace vzev {

// Parse an ISO 8601 timestamp (YYYY-MM-DDTHH:MM:SS[.fff][Z|+hh:mm]) to epoch seconds.
static bool parse_iso_time(const std::string& s, time_t& out)
{
    int Y, M, D, h, m, sec;
    if (sscanf(s.c_str(), "%d-%d-%dT%d:%d:%d", &Y, &M, &D, &h, &m, &sec) != 6) return false;
    struct tm tmv{};
    tmv.tm_year = Y - 1900; tmv.tm_mon = M - 1; tmv.tm_mday = D;
    tmv.tm_hour = h; tmv.tm_min = m; tmv.tm_sec = sec;
    time_t t = timegm(&tmv);
    // Timezone offset (e.g. +01:00 / -05:00), if present after the time part
    size_t pos = s.find_first_of("+-Z", 19);
    if (pos != std::string::npos && s[pos] != 'Z') {
        int oh = 0, om = 0;
        if (sscanf(s.c_str() + pos + 1, "%d:%d", &oh, &om) >= 1) {
            int off = oh * 3600 + om * 60;
            t += (s[pos] == '+') ? -off : off;
        }
    }
    out = t;
    return true;
}

// Extract <rsm:CreationDateTime> from the XML header; falls back to file mtime.
static time_t file_creation_time(const std::string& path, const std::string& content)
{
    const char *tag = "<rsm:CreationDateTime>";
    size_t a = content.find(tag);
    if (a != std::string::npos) {
        a += strlen(tag);
        size_t b = content.find("</rsm:CreationDateTime>", a);
        if (b != std::string::npos) {
            time_t t;
            if (parse_iso_time(content.substr(a, b - a), t)) return t;
        }
    }
    struct stat st;
    if (stat(path.c_str(), &st) == 0) return st.st_mtime;
    return 0;
}

int vzevdata_collection::load_folder(const char *folder)
{
    DIR *dir = opendir(folder);
    if (!dir) return -1;

    // Collect matching files first: readdir() order is arbitrary, but a corrected
    // file must be applied after the (older) file it replaces.
    struct FileEntry { time_t created; std::string path; };
    std::vector<FileEntry> files;
    struct dirent *entry;
    while ((entry = readdir(dir)) != nullptr) {
        if (strstr(entry->d_name, ".xml") || strstr(entry->d_name, ".zstd") || strstr(entry->d_name, ".zst")) {
            std::string path = std::string(folder) + "/" + entry->d_name;
            std::string content = read_file(path.c_str());
            if (content.empty()) continue;
            files.push_back({file_creation_time(path, content), path});
        }
    }
    closedir(dir);

    // Oldest first, so later (corrected) files overwrite earlier estimates.
    std::sort(files.begin(), files.end(), [](const FileEntry& a, const FileEntry& b) {
        if (a.created != b.created) return a.created < b.created;
        return a.path < b.path;
    });

    int count = 0;
    for (const auto& f : files) {
        const std::string& path = f.path;
        std::string content = read_file(path.c_str());
        if (content.empty()) continue;

        std::set<std::string> ids = extract_all_ids(path.c_str());
        if (ids.empty()) continue;

        fprintf(stderr, "# processing %s (found %d meters)\n", path.c_str(), (int)ids.size());
        for (const auto& id : ids) {
            auto& obj = data_[id];
            obj.add_xml(content, id);
            count++;
        }
    }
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