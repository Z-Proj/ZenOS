#include "../../SDL_internal.h"

#ifdef SDL_AUDIO_DRIVER_DUMMY

#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <unistd.h>
#include "SDL_audio.h"
#include "SDL_timer.h"
#include "../SDL_sysaudio.h"
#include "../../../../userlib.h"

#define _THIS SDL_AudioDevice *_this

#ifndef HARP_DSP_PATH
#define HARP_DSP_PATH "/dev/dsp"
#endif
#define HARP_SET_RATE 0x4101
#define HARP_GET_RATE 0x4102

typedef struct {
    int fd;
    Uint8 *mix;
} harp_audio;

static int hva_open(_THIS, const char *devname)
{
    harp_audio *h = SDL_calloc(1, sizeof(*h));
    uint32_t want = _this->spec.freq, got = 0;
    if (!h) {
        return SDL_OutOfMemory();
    }
    _this->hidden = (void *)h;
    h->fd = open(HARP_DSP_PATH, O_WRONLY);
    if (h->fd < 0) {
        return SDL_SetError("Cannot open " HARP_DSP_PATH);
    }
    zen_ioctl(h->fd, HARP_SET_RATE, &want);
    if (zen_ioctl(h->fd, HARP_GET_RATE, &got) == 0 && got >= 4000) {
        _this->spec.freq = got;
    }
    _this->spec.format = AUDIO_S16SYS;
    _this->spec.channels = 2;
    SDL_CalculateAudioSpec(&_this->spec);
    h->mix = SDL_malloc(_this->spec.size);
    return h->mix ? 0 : SDL_OutOfMemory();
}

static Uint8 *hva_buffer(_THIS)
{
    return ((harp_audio *)_this->hidden)->mix;
}

static void hva_play(_THIS)
{
    harp_audio *h = (void *)_this->hidden;
    const Uint8 *p = h->mix;
    size_t left = _this->spec.size;
    while (left && SDL_AtomicGet(&_this->enabled)) {
        ssize_t n = write(h->fd, p, left);
        if (n > 0) {
            p += n;
            left -= (size_t)n;
        } else if (n < 0 && errno != EAGAIN && errno != EINTR) {
            SDL_OpenedAudioDeviceDisconnected(_this);
        } else {
            SDL_Delay(2);
        }
    }
}

static void hva_close(_THIS)
{
    harp_audio *h = (void *)_this->hidden;
    if (h) {
        if (h->fd >= 0) {
            close(h->fd);
        }
        SDL_free(h->mix);
        SDL_free(h);
    }
}

static SDL_bool hva_init(SDL_AudioDriverImpl *impl)
{
    impl->OpenDevice = hva_open;
    impl->GetDeviceBuf = hva_buffer;
    impl->PlayDevice = hva_play;
    impl->CloseDevice = hva_close;
    impl->OnlyHasDefaultOutputDevice = SDL_TRUE;
    return SDL_TRUE;
}

AudioBootStrap DUMMYAUDIO_bootstrap = {
    "harp", "ZenOS audio", hva_init, SDL_FALSE
};

#endif
