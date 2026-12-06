#ifndef AUDIO_H
#define AUDIO_H

#include <stdint.h>

#define AUDIO_IOC_SET_RATE 0x4101
#define AUDIO_IOC_GET_RATE 0x4102

typedef struct {
    const char *name;
    int (*write)(const void *buf, uint32_t size);
    int (*set_rate)(uint32_t hz);
    uint32_t (*get_rate)(void);
} audio_ops_t;

int audio_register(const audio_ops_t *ops);
void audio_init(void);
void ac97_init(void);
void sb16_init(void);

#endif
