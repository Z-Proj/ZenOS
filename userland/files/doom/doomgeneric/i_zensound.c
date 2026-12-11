#include <stdio.h>
#include <string.h>
#include <stdint.h>

#include "doomtype.h"
#include "i_sound.h"
#include "w_wad.h"
#include "z_zone.h"
#include "zendsp.h"

typedef struct {
    const uint8_t *samples;
    uint32_t len;
    uint32_t rate;
} zsfx_t;

static boolean use_prefix;

static snddevice_t zen_devices[] = { SNDDEVICE_SB };

static boolean ZenInit(boolean use_sfx_prefix)
{
    use_prefix = use_sfx_prefix;
    return zdsp_init() ? true : false;
}

static void ZenShutdown(void)
{
    zdsp_shutdown();
}

static int ZenGetSfxLumpNum(sfxinfo_t *sfx)
{
    char name[16];
    if (use_prefix)
        snprintf(name, sizeof(name), "ds%s", sfx->name);
    else
        snprintf(name, sizeof(name), "%s", sfx->name);
    return W_GetNumForName(name);
}

static void ZenUpdate(void)
{
}

static void Pan(int vol, int sep, int *lv, int *rv)
{
    if (vol < 0) vol = 0;
    if (vol > 127) vol = 127;
    if (sep < 0) sep = 0;
    if (sep > 254) sep = 254;
    *lv = vol * (254 - sep) / 254;
    *rv = vol * sep / 254;
}

static zsfx_t *Load(sfxinfo_t *sfx)
{
    if (sfx->driver_data)
        return sfx->driver_data;
    int lump = sfx->lumpnum;
    if (lump < 0)
        return NULL;
    int size = W_LumpLength(lump);
    if (size < 8)
        return NULL;
    const uint8_t *d = W_CacheLumpNum(lump, PU_STATIC);
    if (!d || d[0] != 3 || d[1] != 0)
        return NULL;
    uint32_t rate = d[2] | (d[3] << 8);
    uint32_t len = d[4] | (d[5] << 8) | (d[6] << 16) | ((uint32_t)d[7] << 24);
    if (len > (uint32_t)(size - 8))
        len = (uint32_t)(size - 8);
    if (len <= 48 || rate == 0)
        return NULL;
    static zsfx_t pool[256];
    static int used;
    if (used >= 256)
        return NULL;
    zsfx_t *z = &pool[used++];
    z->samples = d + 8 + 16;
    z->len = len - 32;
    z->rate = rate;
    sfx->driver_data = z;
    return z;
}

static void ZenUpdateParams(int ch, int vol, int sep)
{
    int lv, rv;
    Pan(vol, sep, &lv, &rv);
    zdsp_pan(ch, lv, rv);
}

static int ZenStart(sfxinfo_t *sfx, int ch, int vol, int sep)
{
    zsfx_t *z = Load(sfx);
    if (!z)
        return -1;
    int lv, rv;
    Pan(vol, sep, &lv, &rv);
    return zdsp_start(ch, z->samples, z->len, z->rate, lv, rv);
}

static void ZenStop(int ch)
{
    zdsp_stop(ch);
}

static boolean ZenPlaying(int ch)
{
    return zdsp_playing(ch) ? true : false;
}

sound_module_t zen_sound_module =
{
    zen_devices,
    1,
    ZenInit,
    ZenShutdown,
    ZenGetSfxLumpNum,
    ZenUpdate,
    ZenUpdateParams,
    ZenStart,
    ZenStop,
    ZenPlaying,
    NULL,
};
