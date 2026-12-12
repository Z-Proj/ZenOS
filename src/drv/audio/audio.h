/**
 * 
 * @file : /src/drv/audio/audio.c
 * @brief : Initialize, register and handle audio drivers and events.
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

#ifndef AUDIO_H
#define AUDIO_H

#include <stdint.h>

#define AUDIO_IOC_SET_RATE 0x4101
#define AUDIO_IOC_GET_RATE 0x4102
#define AUDIO_IOC_SET_VOLUME 0x4103
#define AUDIO_IOC_GET_VOLUME 0x4104

typedef struct {
    const char *name;
    int (*write)(const void *buf, uint32_t size);
    int (*set_rate)(uint32_t hz);
    uint32_t (*get_rate)(void);
    int (*set_volume)(uint32_t pct);
    uint32_t (*get_volume)(void);
} audio_ops_t;

int audio_register(const audio_ops_t *ops);
void audio_init(void);
void audio_mixd0(void);
void audio_mixd1(void);
void ac97_init(void);
void sb16_init(void);

#endif
