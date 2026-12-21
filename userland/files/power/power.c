#include <string.h>
#include "../../userlib.h"

int main(int argc, char *argv[])
{
    const char *name = argc > 0 ? argv[0] : "poweroff";
    const char *slash = strrchr(name, '/');
    int restart = strcmp(slash ? slash + 1 : name, "reboot") == 0;
    int force = 0;

    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "-f") == 0) {
            force = 1;
        } else {
            static const char usage[] = "usage: poweroff|reboot [-f]\n";
            _syscall3(12, 2, (uint64_t)usage, sizeof(usage) - 1);
            return 1;
        }
    }

    if (!force)
        return zen_power(restart) == 0 ? 0 : 1;
    if (restart)
        zen_reboot();
    else
        zen_shutdown();
    return 1;
}
