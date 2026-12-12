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
#include "../drv/hpet.h"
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

static int64_t days_from_civil(int64_t y, uint32_t m, uint32_t d)
{
    y -= m <= 2;
    int64_t era = (y >= 0 ? y : y - 399) / 400;
    uint32_t yoe = (uint32_t)(y - era * 400);
    uint32_t doy = (153 * (m > 2 ? m - 3 : m + 9) + 2) / 5 + d - 1;
    uint32_t doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    return era * 146097 + (int64_t)doe - 719468;
}

uint64_t rtc_unix_from_civil(uint32_t year, uint32_t month, uint32_t day, uint32_t hour, uint32_t min, uint32_t sec)
{
    int64_t days = days_from_civil(year, month, day);
    if (days < 0)
        return 0;
    return (uint64_t)days * 86400ULL + hour * 3600ULL + min * 60ULL + sec;
}

void rtc_civil_from_unix(uint64_t t, uint32_t *year, uint32_t *month, uint32_t *day, uint32_t *hour, uint32_t *min, uint32_t *sec)
{
    int64_t z = (int64_t)(t / 86400ULL);
    uint32_t rem = (uint32_t)(t % 86400ULL);
    z += 719468;
    int64_t era = (z >= 0 ? z : z - 146096) / 146097;
    uint32_t doe = (uint32_t)(z - era * 146097);
    uint32_t yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
    int64_t y = (int64_t)yoe + era * 400;
    uint32_t doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
    uint32_t mp = (5 * doy + 2) / 153;
    uint32_t d = doy - (153 * mp + 2) / 5 + 1;
    uint32_t m = mp < 10 ? mp + 3 : mp - 9;
    *year = (uint32_t)(y + (m <= 2));
    *month = m;
    *day = d;
    *hour = rem / 3600;
    *min = (rem % 3600) / 60;
    *sec = rem % 60;
}

uint64_t rtc_unix_time(void)
{
    rtc_time_t t = rtc_get_time();
    if (t.month < 1 || t.month > 12 || t.day < 1)
        return 0;
    return rtc_unix_from_civil(2000u + t.year, t.month, t.day, t.hours, t.minutes, t.seconds);
}

void rtc_wall_now(uint64_t *sec, uint32_t *nsec)
{
    static volatile int state = 0;
    static uint64_t base_real_ns;
    static uint64_t base_mono_ns;
    if (!hpet_monotonic_ns())
    {
        *sec = rtc_unix_time();
        *nsec = 0;
        return;
    }
    if (__atomic_load_n(&state, __ATOMIC_ACQUIRE) != 2)
    {
        int expected = 0;
        if (__atomic_compare_exchange_n(&state, &expected, 1, 0, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE))
        {
            base_real_ns = rtc_unix_time() * 1000000000ULL;
            base_mono_ns = hpet_monotonic_ns();
            __atomic_store_n(&state, 2, __ATOMIC_RELEASE);
        }
        else
        {
            while (__atomic_load_n(&state, __ATOMIC_ACQUIRE) != 2)
                asm volatile("pause");
        }
    }
    uint64_t mono = hpet_monotonic_ns();
    uint64_t delta = mono >= base_mono_ns ? mono - base_mono_ns : 0;
    uint64_t ns = base_real_ns + delta;
    *sec = ns / 1000000000ULL;
    *nsec = (uint32_t)(ns % 1000000000ULL);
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