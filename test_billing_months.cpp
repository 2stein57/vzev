/*
 * Copyright (c) 2026 Thomas Meyer <thomas@familiemeyer.ch>
 * SPDX-License-Identifier: MIT
 */
#include <iostream>
#include <ctime>
#include "virtual_meter.h"

using namespace vzev;

int main() {
    VirtualMeterConfig config;
    config.load("billing.json");
    
    // Test 1: July 1 to July 27 (both in July = 1 month)
    time_t t1 = 1782864000;  // 2026-07-01
    time_t t2 = 1785196799;  // 2026-07-27 23:59
    std::cout << "Test 1: Jul 1 to Jul 27 = " << config.get_billing_months(t1, t2) << " month(s) (expected: 1)" << std::endl;
    
    // Test 2: July 1 to August 2 (July + August = 2 months)
    time_t t3 = 1785715199;  // 2026-08-02 23:59
    std::cout << "Test 2: Jul 1 to Aug 2  = " << config.get_billing_months(t1, t3) << " month(s) (expected: 2)" << std::endl;
    
    // Test 3: June 30 22:00 to July 27 21:45 (the actual clamped data range - spans June/July = 2 months)
    time_t t4 = 1782856800;  // 2026-06-30 22:00 UTC
    time_t t5 = 1785188700;  // 2026-07-27 21:45 UTC
    std::cout << "Test 3: Jun 30 to Jul 27 = " << config.get_billing_months(t4, t5) << " month(s) (expected: 2)" << std::endl;
    
    // Test 4: July 1 to Aug 31 (July + August = 2 months)
    time_t t6 = 1788124799;  // 2026-08-31 23:59
    std::cout << "Test 4: Jul 1 to Aug 31 = " << config.get_billing_months(t1, t6) << " month(s) (expected: 2)" << std::endl;
    
    // Test 5: Full year 2026
    std::cout << "Test 5: Full year 2026   = " << config.get_billing_months(1767225600, 1794911999) << " month(s) (expected: 12)" << std::endl;
    
    return 0;
}
