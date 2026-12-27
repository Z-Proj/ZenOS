#pragma once
#include <stddef.h>
#include <stdint.h>

int lock_run(uint32_t *fb, uint32_t pitch, uint32_t *back, int greeter, char *user, size_t n);
