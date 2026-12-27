#include "power.h"
#include "../debug/log.h"
#include "../../drv/disk/fat.h"
#include "../../kernel/sched.h"
#include "../../kernel/signal.h"

static uint64_t init_pid;
static volatile int button_pressed;

void power_set_init(uint64_t pid)
{
    init_pid = pid;
}

int power_request(int action)
{
    if (action != POWER_OFF && action != POWER_REBOOT)
        return -22;
    if (init_pid && sched_signal(init_pid, action == POWER_REBOOT ? SIGTERM : SIGUSR2) == 0)
        return 0;
    if (action == POWER_REBOOT)
        reboot();
    shutdown();
}

void power_button_press(void)
{
    button_pressed = 1;
}

void power_task(void)
{
    unsigned ticks = 0;
    for (;;)
    {
        if (++ticks % 20 == 0)
            fat_sync_all();
        if (button_pressed)
        {
            button_pressed = 0;
            power_request(POWER_OFF);
        }
        sched_sleep_ms(100);
    }
}
