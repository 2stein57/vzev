/*
 * Copyright (c) 2026 Thomas Meyer <thomas@familiemeyer.ch>
 * SPDX-License-Identifier: MIT
 */
#pragma once

#include <string>
#include <unordered_map>
#include <mutex>

class EndpointConfig {
private:
    mutable std::mutex mtx_;
    std::unordered_map<std::string, std::string> email_to_endpoint_;

public:
    EndpointConfig() = default;
    ~EndpointConfig() = default;

    EndpointConfig(const EndpointConfig&) = delete;
    EndpointConfig& operator=(const EndpointConfig&) = delete;
    EndpointConfig(EndpointConfig&&) = delete;
    EndpointConfig& operator=(EndpointConfig&&) = delete;

    bool load(const std::string& config_path);
    std::string get_endpoint_for_email(const std::string& email) const;
    void add_mapping(const std::string& email, const std::string& endpoint_id);
    size_t size() const;
};