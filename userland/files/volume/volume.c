#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <unistd.h>
#include <fcntl.h>
#include "../../userlib.h"

#define IOC_SET_VOLUME 0x4103
#define IOC_GET_VOLUME 0x4104

static void usage(void)
{
    fputs("Usage: volume [-d dev] [N | +N | -N | up | down | mute]\n"
          "  no argument shows the current volume (0-100)\n",
          stdout);
}

int main(int argc, char *argv[])
{
    const char *devpath = "/dev/dsp";
    const char *arg = NULL;

    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "-d") && i + 1 < argc) {
            devpath = argv[++i];
        } else if (!strcmp(argv[i], "-h")) {
            usage();
            return 0;
        } else {
            arg = argv[i];
        }
    }

    int dev = open(devpath, O_WRONLY);
    if (dev < 0) {
        fputs("volume: cannot open device\n", stdout);
        return 1;
    }

    uint32_t cur = 0;
    if (zen_ioctl(dev, IOC_GET_VOLUME, &cur) < 0) {
        fputs("volume: device has no volume control\n", stdout);
        close(dev);
        return 1;
    }

    if (!arg) {
        printf("volume: %u%%\n", (unsigned)cur);
        close(dev);
        return 0;
    }

    int next = (int)cur;
    if (!strcmp(arg, "mute"))
        next = 0;
    else if (!strcmp(arg, "up"))
        next += 10;
    else if (!strcmp(arg, "down"))
        next -= 10;
    else if (arg[0] == '+' || arg[0] == '-')
        next += atoi(arg);
    else if (arg[0] >= '0' && arg[0] <= '9')
        next = atoi(arg);
    else {
        usage();
        close(dev);
        return 1;
    }
    if (next < 0)
        next = 0;
    if (next > 100)
        next = 100;

    uint32_t v = (uint32_t)next;
    if (zen_ioctl(dev, IOC_SET_VOLUME, &v) < 0) {
        fputs("volume: device rejected the setting\n", stdout);
        close(dev);
        return 1;
    }
    printf("volume: %u%%\n", (unsigned)v);
    close(dev);
    return 0;
}
