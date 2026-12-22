#include "crash.h"
#include "../string.h"
#include "../core/mem.h"
#include "../../kernel/sched.h"

#define ADD(...) do { size_t n_ = strlen(buf); if (n_ + 1 < cap) snprintf(buf + n_, cap - n_, __VA_ARGS__); } while (0)

#define MAX_FRAMES 12
#define SCAN_WORDS 512

static page_table_t *active_pml4(void)
{
    uint64_t cr3;
    asm volatile("mov %%cr3, %0" : "=r"(cr3));
    return (page_table_t *)((cr3 & 0x000FFFFFFFFFF000ULL) + KERNEL_VIRT_OFFSET);
}

static int canonical(uint64_t a)
{
    return a < 0x0000800000000000ULL || a >= 0xFFFF800000000000ULL;
}

static int peek(uint64_t addr, void *out, size_t len)
{
    uint8_t *dst = out;
    page_table_t *pml4 = active_pml4();
    for (size_t i = 0; i < len; i++)
    {
        uint64_t a = addr + i;
        if (!canonical(a))
            return 0;
        uint64_t phys = virt_to_phys(pml4, a);
        if (!phys)
            return 0;
        dst[i] = *(volatile uint8_t *)(phys + KERNEL_VIRT_OFFSET);
    }
    return 1;
}

static uint64_t module_base(uint64_t addr)
{
    uint64_t page = addr & ~0xFFFULL;
    for (int i = 0; i < 16384 && page; i++, page -= 0x1000)
    {
        uint8_t m[4];
        if (!peek(page, m, 4))
            continue;
        if (m[0] == 0x7F && m[1] == 'E' && m[2] == 'L' && m[3] == 'F')
            return page;
    }
    return 0;
}

static void add_addr(char *buf, size_t cap, const char *tag, uint64_t addr, int user)
{
    uint64_t base = user ? module_base(addr) : 0;
    if (!base)
    {
        ADD("  %s 0x%016lx\n", tag, addr);
        return;
    }
    task_t *t = sched_current_task();
    const char *mod = "lib";
    if (base == 0x400000ULL && t)
        mod = t->name;
    else if (base == 0x0000100000000000ULL)
        mod = "ld.so";
    ADD("  %s 0x%016lx  %s@0x%lx +0x%lx\n", tag, addr, mod, base, addr - base);
}

static int after_call(uint64_t ret)
{
    uint8_t b[7];
    if (ret < 0x1000 || !peek(ret - 7, b, 7))
        return 0;
    if (b[2] == 0xE8)
        return 1;
    static const int back[] = {2, 3, 6, 7};
    for (int i = 0; i < 4; i++)
    {
        int o = 7 - back[i];
        if (b[o] == 0xFF && (b[o + 1] & 0x38) == 0x10)
            return 1;
    }
    return 0;
}

static const char *cause(registers_t *regs, uint64_t cr2)
{
    if (regs->int_no == GENERAL_PROTECTION_FAULT)
        return "non-canonical pointer, bad segment or privileged instruction";
    if (regs->int_no == INVALID_OPCODE_EXCEPTION)
        return "bad instruction, abort trap or corrupted code pointer";
    if (regs->int_no == DIVISION_BY_ZERO)
        return "divide by zero or quotient overflow";
    if (regs->int_no != PAGE_FAULT)
        return "CPU exception";
    if (cr2 < 0x1000)
        return "NULL pointer dereference";
    if (regs->err_code & 16)
        return "jump or call to unmapped or non-executable memory";
    if (cr2 < regs->userrsp + 0x1000 && cr2 + 0x10000 > regs->userrsp)
        return "stack overflow";
    if ((regs->err_code & 3) == 3)
        return "write to read-only memory";
    if (regs->err_code & 1)
        return "access denied by page protection";
    if (regs->err_code & 2)
        return "write to unmapped memory (wild pointer, overflow or use-after-free)";
    return "read from unmapped memory (wild pointer, overrun or use-after-free)";
}

void crash_trace(registers_t *regs, char *buf, size_t cap)
{
    int user = regs->cs & 3;
    ADD("Backtrace:\n");
    add_addr(buf, cap, "#0", regs->rip, user);

    uint64_t fp = regs->rbp;
    int frames = 0;
    while (frames < MAX_FRAMES && fp && !(fp & 7))
    {
        uint64_t f[2];
        if (!peek(fp, f, sizeof(f)) || !after_call(f[1]))
            break;
        add_addr(buf, cap, "fp", f[1], user);
        frames++;
        if (f[0] <= fp)
            break;
        fp = f[0];
    }

    ADD("Stack scan:\n");
    int hits = 0;
    for (int i = 0; i < SCAN_WORDS && hits < MAX_FRAMES; i++)
    {
        uint64_t v;
        if (!peek(regs->userrsp + (uint64_t)i * 8, &v, 8))
            break;
        if (!after_call(v))
            continue;
        add_addr(buf, cap, "sp", v, user);
        hits++;
    }
}

void crash_report(registers_t *regs, uint64_t cr2, char *buf, size_t cap)
{
    buf[0] = 0;
    ADD("Cause: %s\n", cause(regs, cr2));
    if (regs->int_no == PAGE_FAULT)
        ADD("Fault: %s %s at 0x%016lx (error 0x%lx)\n",
            (regs->cs & 3) ? "user" : "kernel",
            (regs->err_code & 16) ? "exec" : (regs->err_code & 2) ? "write" : "read",
            cr2, regs->err_code);
    else
        ADD("Error code: 0x%lx\n", regs->err_code);
    ADD("RIP=%016lx RSP=%016lx RBP=%016lx FLG=%lx\n", regs->rip, regs->userrsp, regs->rbp, regs->rflags);
    ADD("RAX=%016lx RBX=%016lx RCX=%016lx\n", regs->rax, regs->rbx, regs->rcx);
    ADD("RDX=%016lx RSI=%016lx RDI=%016lx\n", regs->rdx, regs->rsi, regs->rdi);
    ADD("R8 =%016lx R9 =%016lx R10=%016lx\n", regs->r8, regs->r9, regs->r10);
    ADD("R11=%016lx R12=%016lx R13=%016lx\n", regs->r11, regs->r12, regs->r13);
    ADD("R14=%016lx R15=%016lx\n", regs->r14, regs->r15);

    uint8_t code[12];
    if (peek(regs->rip, code, sizeof(code)))
    {
        ADD("Code:");
        for (int i = 0; i < 12; i++)
            ADD(" %02x", code[i]);
        ADD("\n");
    }
    else
        ADD("Code: RIP not mapped\n");

    crash_trace(regs, buf, cap);
}
