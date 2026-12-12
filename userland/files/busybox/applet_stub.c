#ifndef BUSYBOX_PATH
#define BUSYBOX_PATH "/bin/busybox"
#endif

static long sc4(long n, long a, long b, long c, long d)
{
    long ret;
    register long r10 __asm__("r10") = d;
    __asm__ volatile("syscall"
                     : "=a"(ret), "+D"(a), "+S"(b), "+d"(c), "+r"(r10)
                     : "a"(n)
                     : "rcx", "r11", "r8", "r9", "cc", "memory");
    return ret;
}

static void fail(const char *msg, long len)
{
    sc4(12, 2, (long)msg, len, 0);
    sc4(1, 127, 0, 0, 0);
    for (;;)
        __asm__ volatile("hlt");
}

void stub_main(long *sp)
{
    long argc = sp[0];
    char **argv = (char **)(sp + 1);
    char **envp = argv + argc + 1;
    sc4(0, (long)BUSYBOX_PATH, argc, (long)argv, (long)envp);
    fail("applet: cannot exec " BUSYBOX_PATH "\n", sizeof("applet: cannot exec " BUSYBOX_PATH "\n") - 1);
}

__asm__(".globl _start\n"
        "_start:\n"
        "xor %ebp, %ebp\n"
        "mov %rsp, %rdi\n"
        "and $-16, %rsp\n"
        "call stub_main\n");
