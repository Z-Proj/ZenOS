#include "../../include/harp_api.h"

int main(int argc, char **argv)
{
    if (argc < 2)
    {
        fputs("usage: notify <title> [body]\n", stderr);
        return 2;
    }
    if (harp_notify(argv[1], argc > 2 ? argv[2] : "") < 0)
    {
        fputs("notify: Harp is not running\n", stderr);
        return 1;
    }
    return 0;
}
