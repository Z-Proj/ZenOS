#ifndef ZEN_GETOPT_H
#define ZEN_GETOPT_H
#include <unistd.h>
#include <string.h>
#define no_argument 0
#define required_argument 1
#define optional_argument 2
struct option {
    const char *name;
    int has_arg;
    int *flag;
    int val;
};
static int getopt_long(int argc, char *const argv[], const char *shortopts,
                       const struct option *longopts, int *longindex)
{
    if (optind < argc && argv[optind][0] == '-' && argv[optind][1] == '-' && argv[optind][2]) {
        const char *a = argv[optind] + 2;
        size_t n = strcspn(a, "=");
        for (int i = 0; longopts && longopts[i].name; i++) {
            if (strlen(longopts[i].name) == n && !strncmp(longopts[i].name, a, n)) {
                optind++;
                if (longindex)
                    *longindex = i;
                optarg = 0;
                if (longopts[i].has_arg) {
                    if (a[n] == '=')
                        optarg = (char *)a + n + 1;
                    else if (longopts[i].has_arg == required_argument && optind < argc)
                        optarg = argv[optind++];
                    else if (longopts[i].has_arg == required_argument)
                        return '?';
                }
                if (longopts[i].flag) {
                    *longopts[i].flag = longopts[i].val;
                    return 0;
                }
                return longopts[i].val;
            }
        }
        optind++;
        return '?';
    }
    return getopt(argc, argv, shortopts);
}
#endif
