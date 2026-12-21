#pragma once
#include <stdint.h>

#define POWER_OFF    0
#define POWER_REBOOT 1

void power_set_init(uint64_t pid);
int  power_request(int action);
void power_button_press(void);
void power_task(void);
