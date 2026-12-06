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

#include "audio.h"
#include "../disk/devfs.h"
#include "../../libk/debug/log.h"

#define AUDIO_MAX 2

static const audio_ops_t *cards[AUDIO_MAX];
static int card_count;

static int card_ioctl(int i, unsigned long req, void *argp)
{
    if (!argp)
        return -1;
    if (req == AUDIO_IOC_SET_RATE)
        return cards[i]->set_rate(*(uint32_t *)argp);
    if (req == AUDIO_IOC_GET_RATE) {
        *(uint32_t *)argp = cards[i]->get_rate();
        return 0;
    }
    if (req == AUDIO_IOC_SET_VOLUME) {
        if (!cards[i]->set_volume)
            return -1;
        return cards[i]->set_volume(*(uint32_t *)argp);
    }
    if (req == AUDIO_IOC_GET_VOLUME) {
        if (!cards[i]->get_volume)
            return -1;
        *(uint32_t *)argp = cards[i]->get_volume();
        return 0;
    }
    return -1;
}

static int dsp0_write(const void *buf, uint32_t size)
{
    return cards[0]->write(buf, size);
}

static int dsp0_ioctl(unsigned long req, void *argp)
{
    return card_ioctl(0, req, argp);
}

static int dsp1_write(const void *buf, uint32_t size)
{
    return cards[1]->write(buf, size);
}

static int dsp1_ioctl(unsigned long req, void *argp)
{
    return card_ioctl(1, req, argp);
}

int audio_register(const audio_ops_t *ops)
{
    if (!ops || card_count >= AUDIO_MAX)
        return -1;
    int i = card_count++;
    cards[i] = ops;
    if (i == 0)
        return devfs_register("dsp", 0, dsp0_write, dsp0_ioctl);
    return devfs_register("dsp1", 0, dsp1_write, dsp1_ioctl);
}

void audio_init(void)
{
    ac97_init();
    sb16_init();
}
