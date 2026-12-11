#ifndef ZENDSP_H
#define ZENDSP_H

#include <stdint.h>

int zdsp_init(void);
void zdsp_shutdown(void);
int zdsp_start(int ch, const uint8_t *s, uint32_t len, uint32_t rate, int lv, int rv);
void zdsp_pan(int ch, int lv, int rv);
void zdsp_stop(int ch);
int zdsp_playing(int ch);

#endif
