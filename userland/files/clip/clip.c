#include "../../include/harp_api.h"

int main(int argc, char **argv)
{
    char text[1024] = {0};
    size_t n = 0;
    if (argc > 1)
        for (int i = 1; i < argc && n < sizeof(text) - 1; i++)
            n += (size_t)snprintf(text + n, sizeof(text) - n, i > 1 ? " %s" : "%s", argv[i]);
    else
        for (ssize_t got; n < sizeof(text) - 1 && (got = read(0, text + n, sizeof(text) - 1 - n)) > 0;)
            n += (size_t)got;
    if (harp_copy(text) < 0)
    {
        fputs("clip: Harp is not running\n", stderr);
        return 1;
    }
    return 0;
}
