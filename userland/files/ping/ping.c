#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#include <arpa/inet.h>

static long zen_sys2(long num, long a1, long a2)
{
    long ret;
    register long rdi __asm__("rdi") = a1;
    register long rsi __asm__("rsi") = a2;
    __asm__ volatile("syscall" : "=a"(ret), "+D"(rdi), "+S"(rsi) : "a"(num)
                     : "rcx", "r11", "rdx", "r10", "r8", "r9", "cc", "memory");
    return ret;
}

int main(int argc, char **argv)
{
    if (argc < 2) {
        fprintf(stderr, "usage: ping <host> [count]\n");
        return 1;
    }
    int count = argc > 2 ? atoi(argv[2]) : 4;
    if (count < 1)
        count = 4;

    unsigned char ip[4];
    if (inet_pton(AF_INET, argv[1], ip) != 1 && zen_sys2(66, (long)argv[1], (long)ip) < 0) {
        fprintf(stderr, "ping: cannot resolve %s\n", argv[1]);
        return 1;
    }
    printf("PING %s (%u.%u.%u.%u)\n", argv[1], ip[0], ip[1], ip[2], ip[3]);

    int ok = 0;
    for (int i = 1; i <= count; i++) {
        long us = zen_sys2(115, (long)ip, 2000);
        if (us >= 0) {
            ok++;
            printf("reply seq=%d time=%ld.%03ld ms\n", i, us / 1000, us % 1000);
        } else {
            printf("seq=%d %s\n", i, us == -110 ? "timeout" : "network unreachable");
        }
        fflush(stdout);
        if (i < count)
            sleep(1);
    }
    printf("%d sent, %d received\n", count, ok);
    return ok ? 0 : 1;
}
