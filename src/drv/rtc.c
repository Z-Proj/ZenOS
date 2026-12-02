/**
 * 
 * @file : /src/drv/rtc.c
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

#include "../drv/rtc.h"
#include "../libk/ports.h"
#include "../libk/spinlock.h"
#include "../libk/debug/log.h"
#include "../cpu/isr.h"
#include "../kernel/sched.h"
#include <stdint.h>
#define CMOS_ADDRESS 0x70
#define CMOS_DATA 0x71
static volatile uint64_t tick = 0;
static rtc_time_t boot_time;
static spinlock_t cmos_lock;

uint64_t rtc_get_ticks(void) {
    return tick;
}

static uint8_t read_cmos_register(uint8_t reg)
{
    outportb(CMOS_ADDRESS, reg);
    return inportb(CMOS_DATA);
}

static uint8_t bcd_to_binary(uint8_t bcd)
{
    return ((bcd / 16) * 10) + (bcd & 0x0F);
}

static void rtc_enable_periodic_updates(void)
{
    uint8_t prev = read_cmos_register(0x0B);
    outportb(CMOS_ADDRESS, 0x0B);
    outportb(CMOS_DATA, prev | 0x40);
    outportb(CMOS_ADDRESS, 0x0A);
    uint8_t rate = (read_cmos_register(0x0A) & 0xF0) | 0x06;
    outportb(CMOS_DATA, rate);
}

void rtc_interrupt_handler(registers_t *regs)
{
    (void)regs;
    tick++;
    uint64_t flags = spinlock_acquire_irqsave(&cmos_lock);
    read_cmos_register(0x0C);
    spinlock_release_irqrestore(&cmos_lock, flags);
}

void rtc_initialize(void)
{
    boot_time = rtc_get_time();
    rtc_enable_periodic_updates();
    log("Real Time Clock Timesystem initialized.", 4, 0);
    register_interrupt_handler(0x28, rtc_interrupt_handler, "RTC System");
}

typedef struct
{
    uint8_t s, m, h, d, mo, y;
} cmos_raw_t;

static void cmos_read_raw(cmos_raw_t *r)
{
    for (int i = 0; i < 100000 && (read_cmos_register(0x0A) & 0x80); i++)
        ;
    r->s = read_cmos_register(0x00);
    r->m = read_cmos_register(0x02);
    r->h = read_cmos_register(0x04);
    r->d = read_cmos_register(0x07);
    r->mo = read_cmos_register(0x08);
    r->y = read_cmos_register(0x09);
}

rtc_time_t rtc_get_time(void)
{
    cmos_raw_t a, b;
    uint64_t flags = spinlock_acquire_irqsave(&cmos_lock);
    cmos_read_raw(&a);
    for (int i = 0; i < 4; i++)
    {
        cmos_read_raw(&b);
        if (a.s == b.s && a.m == b.m && a.h == b.h && a.d == b.d && a.mo == b.mo && a.y == b.y)
            break;
        a = b;
    }
    uint8_t regb = read_cmos_register(0x0B);
    spinlock_release_irqrestore(&cmos_lock, flags);

    uint8_t pm = a.h & 0x80;
    a.h &= 0x7F;
    if (!(regb & 0x04))
    {
        a.s = bcd_to_binary(a.s);
        a.m = bcd_to_binary(a.m);
        a.h = bcd_to_binary(a.h);
        a.d = bcd_to_binary(a.d);
        a.mo = bcd_to_binary(a.mo);
        a.y = bcd_to_binary(a.y);
    }
    if (!(regb & 0x02))
        a.h = (uint8_t)((a.h % 12) + (pm ? 12 : 0));

    rtc_time_t time;
    time.seconds = a.s;
    time.minutes = a.m;
    time.hours = a.h;
    time.day = a.d;
    time.month = a.mo;
    time.year = a.y;
    time.milliseconds = tick;
    return time;
}

uint64_t rtc_unix_time(void)
{
    static const uint16_t days_before_month[12] = {0, 31, 59, 90, 120, 151, 181, 212, 243, 273, 304, 334};
    rtc_time_t t = rtc_get_time();
    if (t.month < 1 || t.month > 12 || t.day < 1)
        return 0;
    uint32_t year = 2000 + t.year;
    uint32_t yday = days_before_month[t.month - 1] + t.day - 1;
    if (t.month > 2 && ((year % 4 == 0 && year % 100 != 0) || year % 400 == 0))
        yday++;
    uint32_t y1 = year - 1;
    uint32_t leaps = y1 / 4 - y1 / 100 + y1 / 400 - 477;
    uint64_t days = (uint64_t)(year - 1970) * 365 + leaps + yday;
    return days * 86400ULL + t.hours * 3600ULL + t.minutes * 60ULL + t.seconds;
}

uint32_t rtc_calculate_uptime(const rtc_time_t *start, const rtc_time_t *end)
{
    uint32_t start_ms = start->hours * 3600000 + start->minutes * 60000 + start->seconds * 1000 + start->milliseconds;
    uint32_t end_ms = end->hours * 3600000 + end->minutes * 60000 + end->seconds * 1000 + end->milliseconds;
    if (end_ms < start_ms)
    {
        end_ms += 24 * 3600000;
    }
    return end_ms - start_ms;
}

rtc_time_t rtc_boottime(void)
{
    return boot_time;
}