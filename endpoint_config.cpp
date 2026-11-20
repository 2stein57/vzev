/*
 * Copyright (c) 2026 Thomas Meyer <thomas@familiemeyer.ch>
 * SPDX-License-Identifier: MIT
 */
#include "endpoint_config.h"
#include <fstream>
#include <sstream>
#include <algorithm>

bool EndpointConfig::load(const std::string& config_path) {
    std::ifstream f(config_path);
    if (!f.is_open()) return false;

    std::lock_guard<std::mutex> lock(mtx_);
    email_to_endpoint_.clear();

    std::string line;
    while (std::getline(f, line)) {
        // Skip empty lines and comments
        if (line.empty() || line[0] == '#') continue;

        // Trim whitespace
        size_t start = line.find_first_not_of(" \t\r\n");
        if (start == std::string::npos) continue;
        size_t end = line.find_last_not_of(" \t\r\n");
        if (end == std::string::npos || start >= end) continue;

        std::string trimmed = line.substr(start, end - start + 1);

        // Find '=' separator
        size_t eq_pos = trimmed.find('=');
        if (eq_pos == std::string::npos) continue;

        std::string email = trimmed.substr(0, eq_pos);
        std::string endpoint_id = trimmed.substr(eq_pos + 1);

        // Trim both sides
        email.erase(0, email.find_first_not_of(" \t"));
        email.erase(email.find_last_not_of(" \t") + 1);
        endpoint_id.erase(0, endpoint_id.find_first_not_of(" \t"));
        endpoint_id.erase(endpoint_id.find_last_not_of(" \t") + 1);

        if (!email.empty() && !endpoint_id.empty()) {
            email_to_endpoint_[email] = endpoint_id;
        }
    }

    return true;
}

std::string EndpointConfig::get_endpoint_for_email(const std::string& email) const {
    std::lock_guard<std::mutex> lock(mtx_);
    auto it = email_to_endpoint_.find(email);
    if (it != email_to_endpoint_.end()) {
        return it->second;
    }
    return "";
}

void EndpointConfig::add_mapping(const std::string& email, const std::string& endpoint_id) {
    std::lock_guard<std::mutex> lock(mtx_);
    email_to_endpoint_[email] = endpoint_id;
}

size_t EndpointConfig::size() const {
    std::lock_guard<std::mutex> lock(mtx_);
    return email_to_endpoint_.size();
}