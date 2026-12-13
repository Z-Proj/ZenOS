#include <stdint.h>
#include <string.h>
#include <fcntl.h>
#include <unistd.h>
#include <pthread.h>
#include <time.h>
#include "../../../userlib.h"
#include "quakedef.h"

#define ZSND_IOC_SET_RATE 0x4101
#define ZSND_IOC_GET_RATE 0x4102
#define RING_SAMPLES 32768
#define CHUNK_SAMPLES 2048

static int16_t ring[RING_SAMPLES];
static volatile int rpos;
static volatile int quit;
static int dev = -1;
static int running;
static pthread_t thr;
static dma_t the_shm;

static void *feeder(void *arg)
{
    (void)arg;
    while (!quit) {
        const uint8_t *p = (const uint8_t *)(ring + rpos);
        size_t left = CHUNK_SAMPLES * sizeof(int16_t);
        while (left && !quit) {
            ssize_t w = write(dev, p, left);
            if (w <= 0) {
                struct timespec ts = {0, 2000000};
                nanosleep(&ts, NULL);
                continue;
            }
            p += w;
            left -= (size_t)w;
        }
        rpos = (rpos + CHUNK_SAMPLES) % RING_SAMPLES;
    }
    return NULL;
}

qboolean SNDDMA_Init(void)
{
    uint32_t want = 22050, got = 0;
    int speed;

    dev = open("/dev/dsp", O_WRONLY);
    if (dev < 0)
        return 0;

    zen_ioctl(dev, ZSND_IOC_SET_RATE, &want);
    if (zen_ioctl(dev, ZSND_IOC_GET_RATE, &got) != 0 || got < 4000)
        got = want;
    speed = got >= 33075 ? 44100 : (got >= 16538 ? 22050 : 11025);
    if ((uint32_t)speed != got) {
        want = (uint32_t)speed;
        zen_ioctl(dev, ZSND_IOC_SET_RATE, &want);
    }

    memset(ring, 0, sizeof(ring));
    rpos = 0;
    quit = 0;

    shm = &the_shm;
    shm->splitbuffer = 0;
    shm->samplebits = 16;
    shm->speed = speed;
    shm->channels = 2;
    shm->samples = RING_SAMPLES;
    shm->samplepos = 0;
    shm->soundalive = true;
    shm->gamealive = true;
    shm->submission_chunk = 1;
    shm->buffer = (unsigned char *)ring;

    if (pthread_create(&thr, NULL, feeder, NULL) != 0) {
        close(dev);
        dev = -1;
        shm = NULL;
        return 0;
    }
    running = 1;
    return 1;
}

int SNDDMA_GetDMAPos(void)
{
    if (!shm)
        return 0;
    shm->samplepos = rpos;
    return rpos;
}

void SNDDMA_Shutdown(void)
{
    if (!running)
        return;
    quit = 1;
    pthread_join(thr, NULL);
    close(dev);
    dev = -1;
    running = 0;
}

void SNDDMA_Submit(void)
{
}
