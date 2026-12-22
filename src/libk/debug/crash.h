#ifndef CRASH_H
#define CRASH_H

#include <stddef.h>
#include "../../cpu/isr.h"

void crash_report(registers_t *regs, uint64_t cr2, char *buf, size_t cap);
void crash_trace(registers_t *regs, char *buf, size_t cap);

#endif
