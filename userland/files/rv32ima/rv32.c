/*
 * mini-rv32ima for ZenOS
 *
 * Based on Charles Lohr's mini-rv32ima example.
 * Original portions are available under BSD, MIT, or CC0 licenses.
 *
 * ZenOS host adaptation:
 *   - stdin/stdout are the emulator's UART input/output
 *   - ZenOS terminal ioctls provide nonblocking input and raw mode
 *   - no Windows, host terminal library, or host signal dependencies
 */

#include <stdio.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/time.h>
#include <time.h>
#include "userlib.h"
#include "default64mbdtc.h"

#define DEFAULT_RAM_SIZE (64u * 1024u * 1024u)

uint32_t ram_amt = DEFAULT_RAM_SIZE;

static uint8_t *ram_image;
static struct MiniRV32IMAState *core;
static const char *kernel_command_line;

static zen_termios_t saved_termios;
static int terminal_changed;

static uint32_t HandleException(uint32_t ir, uint32_t code);
static uint32_t HandleControlStore(uint32_t address, uint32_t value);
static uint32_t HandleControlLoad(uint32_t address);
static void HandleOtherCSRWrite(uint8_t *image, uint16_t csr, uint32_t value);
static int32_t HandleOtherCSRRead(uint8_t *image, uint16_t csr);
static uint64_t GetTimeMicroseconds(void);
static int IsKBHit(void);
static int ReadKBByte(void);
static void RestoreTerminal(void);
static void DumpState(void);

#define MINIRV32WARN(...) printf(__VA_ARGS__)
#define MINIRV32_DECORATE static
#define MINI_RV32_RAM_SIZE ram_amt
#define MINIRV32_IMPLEMENTATION

#define MINIRV32_POSTEXEC(pc, ir, retval) \
    do { if ((retval) > 0) (retval) = HandleException((ir), (retval)); } while (0)

#define MINIRV32_HANDLE_MEM_STORE_CONTROL(address, value) \
    if (HandleControlStore((address), (value))) return (value)

#define MINIRV32_HANDLE_MEM_LOAD_CONTROL(address, value) \
    (value) = HandleControlLoad((address))

#define MINIRV32_OTHERCSR_WRITE(csr, value) \
    HandleOtherCSRWrite(image, (csr), (value))

#define MINIRV32_OTHERCSR_READ(csr, value) \
    (value) = HandleOtherCSRRead(image, (csr))

#include "mini-rv32ima.h"

static void RestoreTerminal(void)
{
    if (terminal_changed) {
        zen_tcsetattr(0, ZEN_TCSANOW, &saved_termios);
        terminal_changed = 0;
    }
}

static void SetupTerminal(void)
{
    zen_termios_t raw;

    if (zen_tcgetattr(0, &saved_termios) != 0)
        return;

    raw = saved_termios;

    /*
     * The guest's UART handles line editing and echo. Host canonical mode
     * would otherwise wait for Enter and echo every character twice.
     * Keep input signal characters as bytes so Ctrl-C reaches the guest.
     */
    raw.c_lflag &= ~(ZEN_ICANON | ZEN_ECHO | ZEN_ISIG);

    if (zen_tcsetattr(0, ZEN_TCSANOW, &raw) == 0) {
        terminal_changed = 1;
        atexit(RestoreTerminal);
    }
}

static uint64_t GetTimeMicroseconds(void)
{
    struct timespec ts;

    if (clock_gettime(CLOCK_MONOTONIC, &ts) != 0)
        return 0;

    return (uint64_t)ts.tv_sec * 1000000ULL
         + (uint64_t)ts.tv_nsec / 1000ULL;
}

static int IsKBHit(void)
{
    int available = 0;

    if (zen_ioctl(0, ZEN_FIONREAD, &available) != 0)
        return 0;

    return available > 0;
}

static int ReadKBByte(void)
{
    unsigned char byte;
    ssize_t count = read(0, &byte, 1);

    return count == 1 ? (int)byte : -1;
}

static void MiniSleep(void)
{
    zen_sleep_ms(1);
}

static uint32_t HandleException(uint32_t instruction, uint32_t code)
{
    (void)instruction;
    return code;
}

static uint32_t HandleControlStore(uint32_t address, uint32_t value)
{
    if (address == 0x10000000) {
        /* 16550 UART transmit register. */
        unsigned char byte = (unsigned char)value;
        write(1, &byte, 1);
    } else if (address == 0x11004004) {
        core->timermatchh = value;
    } else if (address == 0x11004000) {
        core->timermatchl = value;
    } else if (address == 0x11100000) {
        /* SYSCON: advance past the store and return its command. */
        core->pc += 4;
        return value;
    }

    return 0;
}

static uint32_t HandleControlLoad(uint32_t address)
{
    if (address == 0x10000005)
        return 0x60 | (uint32_t)IsKBHit();

    if (address == 0x10000000 && IsKBHit()) {
        int byte = ReadKBByte();
        return byte < 0 ? 0 : (uint32_t)byte;
    }

    if (address == 0x1100bffc)
        return core->timerh;

    if (address == 0x1100bff8)
        return core->timerl;

    return 0;
}

static void HandleOtherCSRWrite(uint8_t *image, uint16_t csr, uint32_t value)
{
    if (csr == 0x136) {
        printf("%u", value);
    } else if (csr == 0x137) {
        printf("%08x", value);
    } else if (csr == 0x138) {
        uint32_t start = value - MINIRV32_RAM_IMAGE_OFFSET;
        uint32_t end = start;

        if (start >= ram_amt) {
            printf("[guest debug string: invalid address %08x]\n", value);
            return;
        }

        while (end < ram_amt && image[end] != 0)
            end++;

        if (end > start)
            write(1, image + start, end - start);
    } else if (csr == 0x139) {
        unsigned char byte = (unsigned char)value;
        write(1, &byte, 1);
    }

    fflush(stdout);
}

static int32_t HandleOtherCSRRead(uint8_t *image, uint16_t csr)
{
    (void)image;

    if (csr == 0x140) {
        if (!IsKBHit())
            return -1;

        return ReadKBByte();
    }

    return 0;
}

static int LoadFile(const char *path, uint8_t *destination,
                    uint32_t capacity, uint32_t *loaded)
{
    FILE *file = fopen(path, "rb");
    long length;

    if (!file) {
        fprintf(stderr, "mini-rv32ima: cannot open %s\n", path);
        return -1;
    }

    if (fseek(file, 0, SEEK_END) != 0 ||
        (length = ftell(file)) < 0 ||
        fseek(file, 0, SEEK_SET) != 0) {
        fprintf(stderr, "mini-rv32ima: cannot determine size of %s\n", path);
        fclose(file);
        return -1;
    }

    if (destination && (uint64_t)length > capacity) {
        fprintf(stderr, "mini-rv32ima: %s is too large for guest RAM\n", path);
        fclose(file);
        return -1;
    }

    if (destination && length && fread(destination, 1, (size_t)length, file) != (size_t)length) {
        fprintf(stderr, "mini-rv32ima: failed reading %s\n", path);
        fclose(file);
        return -1;
    }

    fclose(file);
    *loaded = (uint32_t)length;
    return 0;
}

static void DumpState(void)
{
    uint32_t offset = core->pc - MINIRV32_RAM_IMAGE_OFFSET;
    uint32_t instruction = 0;

    if (offset < ram_amt - 3)
        memcpy(&instruction, ram_image + offset, sizeof(instruction));

    printf("PC=%08x IR=%08x\n", core->pc, instruction);
}

int main(int argc, char **argv)
{
    const char *image_path = NULL;
    const char *dtb_path = NULL;
    uint32_t dtb_ptr = 0;
    uint32_t image_size = 0;
    uint32_t dtb_size = 0;
    uint64_t last_time;
    uint64_t *cycle_count;
    int i;

    for (i = 1; i < argc; ++i) {
        if (!strcmp(argv[i], "-f") && i + 1 < argc) {
            image_path = argv[++i];
        } else if (!strcmp(argv[i], "-m") && i + 1 < argc) {
            ram_amt = (uint32_t)strtoul(argv[++i], NULL, 0);
        } else if (!strcmp(argv[i], "-k") && i + 1 < argc) {
            kernel_command_line = argv[++i];
        } else if (!strcmp(argv[i], "-b") && i + 1 < argc) {
            dtb_path = argv[++i];
        } else {
            fprintf(stderr, "Usage: %s -f kernel-image [-m ram-bytes] "
                            "[-k command-line] [-b dtb-file|disable]\n",
                    argv[0]);
            return 1;
        }
    }

    if (!image_path || ram_amt < 1024u * 1024u) {
        fprintf(stderr, "Usage: %s -f kernel-image [-m ram-bytes] "
                        "[-k command-line] [-b dtb-file|disable]\n",
                argv[0]);
        return 1;
    }

    ram_image = malloc(ram_amt);
    if (!ram_image) {
        fprintf(stderr, "mini-rv32ima: cannot allocate %u bytes of guest RAM\n",
                ram_amt);
        return 1;
    }

    memset(ram_image, 0, ram_amt);

    if (LoadFile(image_path, ram_image, ram_amt, &image_size) != 0)
        return 1;

    if (dtb_path && strcmp(dtb_path, "disable") != 0) {
        if (LoadFile(dtb_path, NULL, 0, &dtb_size) == 0) {
            if ((uint64_t)dtb_size + sizeof(struct MiniRV32IMAState) >= ram_amt) {
                fprintf(stderr, "mini-rv32ima: DTB does not fit in guest RAM\\n");
                return 1;
            }

            /* Re-open and load the DTB at the top of guest RAM. */
            FILE *file = fopen(dtb_path, "rb");
            if (!file)
                return 1;

            dtb_ptr = ram_amt - dtb_size - sizeof(struct MiniRV32IMAState);
            if (fread(ram_image + dtb_ptr, 1, dtb_size, file) != dtb_size) {
                fclose(file);
                fprintf(stderr, "mini-rv32ima: failed reading DTB\n");
                return 1;
            }
            fclose(file);
        } else {
            return 1;
        }
    } else if (!dtb_path) {
        dtb_size = sizeof(default64mbdtb);
        dtb_ptr = ram_amt - dtb_size - sizeof(struct MiniRV32IMAState);
        memcpy(ram_image + dtb_ptr, default64mbdtb, dtb_size);

        if (kernel_command_line)
            strncpy((char *)ram_image + dtb_ptr + 0xc0,
                    kernel_command_line, 54);
    }

    core = (struct MiniRV32IMAState *)
        (ram_image + ram_amt - sizeof(struct MiniRV32IMAState));

    core->pc = MINIRV32_RAM_IMAGE_OFFSET;
    core->regs[10] = 0; /* hart ID */
    core->regs[11] = dtb_ptr ? dtb_ptr + MINIRV32_RAM_IMAGE_OFFSET : 0;
    core->extraflags |= 3; /* machine mode */

    if (!dtb_path) {
        uint32_t *dtb = (uint32_t *)(ram_image + dtb_ptr);

        /* Update the memory size in the bundled 64 MB DTB. */
        if (dtb[0x13c / 4] == 0x00c0ff03) {
            uint32_t valid_ram = dtb_ptr;
            dtb[0x13c / 4] =
                ((valid_ram & 0x000000ff) << 24) |
                ((valid_ram & 0x0000ff00) << 8) |
                ((valid_ram & 0x00ff0000) >> 8) |
                ((valid_ram & 0xff000000) >> 24);
        }
    }

    (void)image_size;
    SetupTerminal();

    puts("mini-rv32ima: starting RISC-V guest");
    fflush(stdout);

    last_time = GetTimeMicroseconds();
    cycle_count = (uint64_t *)&core->cyclel;

    for (;;) {
        uint64_t now = GetTimeMicroseconds();
        uint32_t elapsed_us = (uint32_t)(now - last_time);
        int result;

        last_time = now;

        result = MiniRV32IMAStep(core, ram_image, 0, elapsed_us, 1024);

        switch (result) {
        case 0:
            break;

        case 1:
            MiniSleep();
            *cycle_count += 1024;
            break;

        case 3:
            fprintf(stderr, "mini-rv32ima: guest execution fault\n");
            DumpState();
            free(ram_image);
            return 1;

        case 0x7777:
            puts("\nmini-rv32ima: guest requested reboot");
            free(ram_image);
            return 0;

        case 0x5555:
            puts("\nmini-rv32ima: guest powered off");
            free(ram_image);
            return 0;

        default:
            fprintf(stderr, "mini-rv32ima: unknown emulator result 0x%x\n",
                    result);
            DumpState();
            free(ram_image);
            return 1;
        }
    }
}
