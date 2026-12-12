/**
 * 
 * @file : /src/drv/rtc.h
 * @brief : RTC driver - reads CMOS clock and tracks system uptime ticks.
 * 
 * This file is a part of the Zen (ZenOS)
 * Operating System, and is released under
 * the terms of the MIT Licensing : Read
 * LICENSE at the root of the repository.
 * 
 * @copyright (c) 2026
 * @author : Rishies2010
 * 
 */

#ifndef RTC_H
#define RTC_H
#include <stdint.h>

typedef struct
{
    uint16_t milliseconds;
    uint8_t seconds;
    uint8_t minutes;
    uint8_t hours;
    uint8_t day;
    uint8_t month;
    uint8_t year;
} rtc_time_t;

rtc_time_t rtc_get_time(void);
uint64_t rtc_unix_time(void);
uint64_t rtc_unix_from_civil(uint32_t year, uint32_t month, uint32_t day, uint32_t hour, uint32_t min, uint32_t sec);
void rtc_civil_from_unix(uint64_t t, uint32_t *year, uint32_t *month, uint32_t *day, uint32_t *hour, uint32_t *min, uint32_t *sec);
void rtc_wall_now(uint64_t *sec, uint32_t *nsec);
void rtc_initialize(void);
uint32_t rtc_calculate_uptime(const rtc_time_t *start, const rtc_time_t *end);
rtc_time_t rtc_boottime(void);
uint64_t rtc_get_ticks(void);

#endif