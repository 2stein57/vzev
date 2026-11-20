/*
 * Copyright (c) 2026 Thomas Meyer <thomas@familiemeyer.ch>
 * SPDX-License-Identifier: MIT
 */
#include <iostream>
#include <ctime>

// Test the fixed function directly
int get_billing_months(time_t start_epoch, time_t end_epoch) {
    struct tm tm_start, tm_end;
    gmtime_r(&start_epoch, &tm_start);
    gmtime_r(&end_epoch, &tm_end);

    int months = (tm_end.tm_year - tm_start.tm_year) * 12 + (tm_end.tm_mon - tm_start.tm_mon) + 1;
    return (months > 0) ? months : 1;
}

int main() {
    // Test various date ranges
    time_t jul1 = 1782864000;      // 2026-07-01
    time_t jul31 = 1785465599;     // 2026-07-31 23:59
    time_t aug2 = 1785715199;      // 2026-08-02 23:59
    time_t sep1 = 1788201599;      // 2026-09-01 23:59
    
    std::cout << "Jul 1 to Jul 31: " << get_billing_months(jul1, jul31) << " months" << std::endl;
    std::cout << "Jul 1 to Aug 2:  " << get_billing_months(jul1, aug2) << " months" << std::endl;
    std::cout << "Jul 1 to Sep 1:  " << get_billing_months(jul1, sep1) << " months" << std::endl;
    std::cout << "Jan 1 to Dec 31: " << get_billing_months(1767225600, 1794825599) << " months" << std::endl;
    
    return 0;
}
