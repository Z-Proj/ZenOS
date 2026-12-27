/**
 * 
 * @file : /src/drv/keyboard.c
 * @brief : PS/2 keyboard driver.
 * 
 * This file is a part of the Zen (ZenOS)
 * Operating System, and is released under
 * the terms of the MIT Licensing : Read
 * LICENSE at the root of the repository.
 * 
 * @copyright (c) 2026
 * @author : Rishies2010
 * 
 */

#include "keyboard.h"
#include "vga.h"
#include "mouse.h"
#include "input.h"
#include "hpet.h"
#include "../cpu/isr.h"
#include "../libk/ports.h"
#include "../libk/spinlock.h"
#include "../libk/debug/log.h"
#include "../libk/string.h"
#include "../libk/core/mem.h"
#include "../kernel/sched.h"
#include "../cpu/uACPI/acpi.h"
#include <stdbool.h>

#define PS2_DATA_PORT        0x60
#define PS2_STATUS_PORT      0x64
#define PS2_COMMAND_PORT     0x64

#define PS2_STATUS_OUTPUT_FULL 0x01
#define PS2_STATUS_INPUT_FULL  0x02
#define PS2_CMD_READ_CONFIG    0x20
#define PS2_CMD_WRITE_CONFIG   0x60
#define PS2_CMD_DISABLE_PORT2  0xA7
#define PS2_CMD_ENABLE_PORT2   0xA8
#define PS2_CMD_DISABLE_PORT1  0xAD
#define PS2_CMD_ENABLE_PORT1   0xAE
#define PS2_CMD_TEST_PORT1     0xAB

#define PS2_CONFIG_PORT1_INT   0x01
#define PS2_CONFIG_PORT2_INT   0x02
#define PS2_CONFIG_PORT1_TRANS 0x40

#define KBD_CMD_RESET        0xFF
#define KBD_CMD_ENABLE_SCAN  0xF4
#define KBD_RESPONSE_ACK     0xFA
#define KBD_RESPONSE_RESEND  0xFE

#define SCANCODE_RELEASE_PREFIX  0xF0
#define SCANCODE_EXTENDED_PREFIX 0xE0

typedef struct {
    char normal;
    char shifted;
    uint8_t flags;
} key_mapping_t;

#define KEY_FLAG_ALPHA    0x01
#define KEY_FLAG_MODIFIER 0x02
#define KEY_FLAG_SPECIAL  0x04

static key_mapping_t scancode_map[128] = {
    [0x0D] = {9,   9,   KEY_FLAG_SPECIAL},
    [0x0E] = {'`', '~', 0},
    [0x11] = {0,   0,   KEY_FLAG_MODIFIER},
    [0x12] = {0,   0,   KEY_FLAG_MODIFIER},
    [0x14] = {0,   0,   KEY_FLAG_MODIFIER},
    [0x15] = {'q', 'Q', KEY_FLAG_ALPHA},
    [0x16] = {'1', '!', 0},
    [0x1A] = {'z', 'Z', KEY_FLAG_ALPHA},
    [0x1B] = {'s', 'S', KEY_FLAG_ALPHA},
    [0x1C] = {'a', 'A', KEY_FLAG_ALPHA},
    [0x1D] = {'w', 'W', KEY_FLAG_ALPHA},
    [0x1E] = {'2', '@', 0},
    [0x21] = {'c', 'C', KEY_FLAG_ALPHA},
    [0x22] = {'x', 'X', KEY_FLAG_ALPHA},
    [0x23] = {'d', 'D', KEY_FLAG_ALPHA},
    [0x24] = {'e', 'E', KEY_FLAG_ALPHA},
    [0x25] = {'4', '$', 0},
    [0x26] = {'3', '#', 0},
    [0x29] = {' ', ' ', 0},
    [0x2A] = {'v', 'V', KEY_FLAG_ALPHA},
    [0x2B] = {'f', 'F', KEY_FLAG_ALPHA},
    [0x2C] = {'t', 'T', KEY_FLAG_ALPHA},
    [0x2D] = {'r', 'R', KEY_FLAG_ALPHA},
    [0x2E] = {'5', '%', 0},
    [0x31] = {'n', 'N', KEY_FLAG_ALPHA},
    [0x32] = {'b', 'B', KEY_FLAG_ALPHA},
    [0x33] = {'h', 'H', KEY_FLAG_ALPHA},
    [0x34] = {'g', 'G', KEY_FLAG_ALPHA},
    [0x35] = {'y', 'Y', KEY_FLAG_ALPHA},
    [0x36] = {'6', '^', 0},
    [0x3A] = {'m', 'M', KEY_FLAG_ALPHA},
    [0x3B] = {'j', 'J', KEY_FLAG_ALPHA},
    [0x3C] = {'u', 'U', KEY_FLAG_ALPHA},
    [0x3D] = {'7', '&', 0},
    [0x3E] = {'8', '*', 0},
    [0x41] = {',', '<', 0},
    [0x42] = {'k', 'K', KEY_FLAG_ALPHA},
    [0x43] = {'i', 'I', KEY_FLAG_ALPHA},
    [0x44] = {'o', 'O', KEY_FLAG_ALPHA},
    [0x45] = {'0', ')', 0},
    [0x46] = {'9', '(', 0},
    [0x49] = {'.', '>', 0},
    [0x4A] = {'/', '?', 0},
    [0x4B] = {'l', 'L', KEY_FLAG_ALPHA},
    [0x4C] = {';', ':', 0},
    [0x4D] = {'p', 'P', KEY_FLAG_ALPHA},
    [0x4E] = {'-', '_', 0},
    [0x52] = {'\'', '"', 0},
    [0x54] = {'[', '{', 0},
    [0x55] = {'=', '+', 0},
    [0x58] = {0,   0,   KEY_FLAG_MODIFIER},
    [0x59] = {0,   0,   KEY_FLAG_MODIFIER},
    [0x5A] = {10,  10,  KEY_FLAG_SPECIAL},
    [0x5B] = {']', '}', 0},
    [0x5D] = {'\\','|', 0},
    [0x66] = {127, 127, KEY_FLAG_SPECIAL},
    [0x76] = {27,  27,  KEY_FLAG_SPECIAL},
    [0x70] = {'0', '0', 0},
    [0x69] = {'1', '1', 0},
    [0x72] = {'2', '2', 0},
    [0x7A] = {'3', '3', 0},
    [0x6B] = {'4', '4', 0},
    [0x73] = {'5', '5', 0},
    [0x74] = {'6', '6', 0},
    [0x6C] = {'7', '7', 0},
    [0x75] = {'8', '8', 0},
    [0x7D] = {'9', '9', 0},
    [0x71] = {'.', '.', 0},
    [0x79] = {'+', '+', 0},
    [0x7B] = {'-', '-', 0},
    [0x7C] = {'*', '*', 0},
};

#define EXT_SCANCODE_UP    0x75
#define EXT_SCANCODE_DOWN  0x72
#define EXT_SCANCODE_LEFT  0x6B
#define EXT_SCANCODE_RIGHT 0x74

#define KEY_ARROW_UP    0x01
#define KEY_ARROW_DOWN  0x02
#define KEY_ARROW_LEFT  0x03
#define KEY_ARROW_RIGHT 0x04

typedef struct {
    bool left_shift;
    bool right_shift;
    bool left_ctrl;
    bool right_ctrl;
    bool left_alt;
    bool right_alt;
    bool caps_lock;
} modifier_state_t;

typedef struct {
    char buffer[256];
    uint8_t head;
    uint8_t tail;
    uint8_t count;
} input_buffer_t;

static modifier_state_t modifiers = {0};
static input_buffer_t key_buffer = {0};
static bool key_states[256] = {0};
static bool ext_key_states[256] = {0};
static bool waiting_for_release_code = false;
static bool waiting_for_extended_code = false;
static spinlock_t kbdlock;

#define KBD_REPEAT_DELAY_NS 500000000ULL
#define KBD_REPEAT_RATE_NS  33000000ULL
#define KBD_REPEAT_IDLE_MS  1000

static spinlock_t repeat_lock;
static bool repeat_active = false;
static bool repeat_ext = false;
static uint8_t repeat_scancode = 0;
static uint64_t repeat_at = 0;

static void ps2_wait_input(void)
{
    uint32_t timeout = 100000;
    while ((inportb(PS2_STATUS_PORT) & PS2_STATUS_INPUT_FULL) && --timeout);
}

static void ps2_wait_output(void)
{
    uint32_t timeout = 100000;
    while (!(inportb(PS2_STATUS_PORT) & PS2_STATUS_OUTPUT_FULL) && --timeout);
}

static uint8_t ps2_read_data(void)
{
    ps2_wait_output();
    return inportb(PS2_DATA_PORT);
}

static void ps2_write_data(uint8_t data)
{
    ps2_wait_input();
    outportb(PS2_DATA_PORT, data);
}

static void ps2_write_command(uint8_t cmd)
{
    ps2_wait_input();
    outportb(PS2_COMMAND_PORT, cmd);
}

static uint8_t ps2_read_config(void)
{
    ps2_write_command(PS2_CMD_READ_CONFIG);
    return ps2_read_data();
}

static void ps2_write_config(uint8_t config)
{
    ps2_write_command(PS2_CMD_WRITE_CONFIG);
    ps2_write_data(config);
}

static bool kbd_send_command(uint8_t cmd)
{
    for (int retry = 0; retry < 3; retry++) {
        ps2_write_data(cmd);
        uint8_t response = ps2_read_data();
        if (response == KBD_RESPONSE_ACK) return true;
        if (response != KBD_RESPONSE_RESEND) break;
    }
    return false;
}

extern int ft_claimed(void);

static void buffer_put_char(char c)
{
    if (ft_claimed())
        return;
    uint64_t rflags = spinlock_acquire_irqsave(&kbdlock);
    if (key_buffer.count < 255) {
        key_buffer.buffer[key_buffer.head] = c;
        key_buffer.head = (key_buffer.head + 1) % 256;
        key_buffer.count++;
    }
    spinlock_release_irqrestore(&kbdlock, rflags);
    sched_wake_io();
}

static char buffer_get_char(void)
{
    uint64_t rflags = spinlock_acquire_irqsave(&kbdlock);
    if (key_buffer.count == 0) {
        spinlock_release_irqrestore(&kbdlock, rflags);
        return 0;
    }
    char c = key_buffer.buffer[key_buffer.tail];
    key_buffer.tail = (key_buffer.tail + 1) % 256;
    key_buffer.count--;
    spinlock_release_irqrestore(&kbdlock, rflags);
    return c;
}

static bool buffer_has_data(void)
{
    uint64_t rflags = spinlock_acquire_irqsave(&kbdlock);
    bool has_data = key_buffer.count > 0;
    spinlock_release_irqrestore(&kbdlock, rflags);
    return has_data;
}

static void update_modifier_state(uint8_t scancode, bool pressed, bool extended)
{
    if (extended) {
        switch (scancode) {
            case 0x14: modifiers.right_ctrl = pressed; break;
            case 0x11: modifiers.right_alt = pressed; break;
        }
        return;
    }
    switch (scancode) {
        case 0x12: modifiers.left_shift  = pressed; break;
        case 0x59: modifiers.right_shift = pressed; break;
        case 0x14: modifiers.left_ctrl   = pressed; break;
        case 0x11: modifiers.left_alt    = pressed; break;
        case 0x58: if (pressed) modifiers.caps_lock = !modifiers.caps_lock; break;
    }
}

static char process_key(uint8_t scancode)
{
    if (scancode >= 128) return 0;
    key_mapping_t mapping = scancode_map[scancode];
    if (mapping.flags & KEY_FLAG_MODIFIER) return 0;

    bool shift_active = modifiers.left_shift || modifiers.right_shift;
    bool caps_active  = modifiers.caps_lock;
    char result;

    if (mapping.flags & KEY_FLAG_ALPHA)
        result = (shift_active != caps_active) ? mapping.shifted : mapping.normal;
    else
        result = shift_active ? mapping.shifted : mapping.normal;

    if (result && (modifiers.left_ctrl || modifiers.right_ctrl)) {
        char base = mapping.normal;
        if (base >= 'a' && base <= 'z')
            return (char)(base - 'a' + 1);
        switch (base) {
        case '[':  return 27;
        case '\\': return 28;
        case ']':  return 29;
        case '6':  return 30;
        case '-':  return 31;
        case '/':  return 31;
        case '8':  return 127;
        case ' ':  return 0;
        default:   break;
        }
    }

    return result;
}


extern int tty_console_intercept(char c);

static void kbd_emit(char c)
{
    if (ft_claimed())
        return;
    if (tty_console_intercept(c))
        return;
    buffer_put_char(c);
}

static void kbd_emit_str(const char *s)
{
    while (*s)
        buffer_put_char(*s++);
}

static int kbd_mod_param(void)
{
    int m = 1;
    if (modifiers.left_shift || modifiers.right_shift) m += 1;
    if (modifiers.left_alt || modifiers.right_alt)     m += 2;
    if (modifiers.left_ctrl || modifiers.right_ctrl)   m += 4;
    return m;
}

static void kbd_emit_csi(int number, char final)
{
    int mod = kbd_mod_param();
    char seq[12];
    int n = 0;
    seq[n++] = 27;
    seq[n++] = '[';
    if (number) {
        seq[n++] = (char)('0' + number);
        if (mod > 1) {
            seq[n++] = ';';
            seq[n++] = (char)('0' + mod);
        }
    } else if (mod > 1) {
        seq[n++] = '1';
        seq[n++] = ';';
        seq[n++] = (char)('0' + mod);
    }
    seq[n++] = final;
    seq[n] = 0;
    kbd_emit_str(seq);
}

static void kbd_emit_extended(uint8_t sc)
{
    switch (sc) {
    case 0x75: kbd_emit_csi(0, 'A'); break;
    case 0x72: kbd_emit_csi(0, 'B'); break;
    case 0x74: kbd_emit_csi(0, 'C'); break;
    case 0x6B: kbd_emit_csi(0, 'D'); break;
    case 0x6C: kbd_emit_csi(0, 'H'); break;
    case 0x69: kbd_emit_csi(0, 'F'); break;
    case 0x70: kbd_emit_csi(2, '~'); break;
    case 0x71: kbd_emit_csi(3, '~'); break;
    case 0x7D: kbd_emit_csi(5, '~'); break;
    case 0x7A: kbd_emit_csi(6, '~'); break;
    case 0x5A: kbd_emit('\n'); break;
    case 0x4A: kbd_emit('/'); break;
    default:   break;
    }
}

static const char *kbd_function_sequence(uint8_t sc)
{
    switch (sc) {
    case 0x05: return "\x1bOP";
    case 0x04: return "\x1bOR";
    case 0x0C: return "\x1bOS";
    case 0x03: return "\x1b[15~";
    case 0x0B: return "\x1b[17~";
    case 0x83: return "\x1b[18~";
    case 0x0A: return "\x1b[19~";
    case 0x01: return "\x1b[20~";
    case 0x09: return "\x1b[21~";
    case 0x78: return "\x1b[23~";
    case 0x07: return "\x1b[24~";
    default:   return 0;
    }
}

int font_id = 3;

static bool kbd_ext_repeatable(uint8_t sc)
{
    switch (sc) {
    case 0x75: case 0x72: case 0x74: case 0x6B:
    case 0x6C: case 0x69: case 0x71: case 0x7D: case 0x7A:
        return true;
    default:
        return false;
    }
}

static void kbd_repeat_arm(uint8_t sc, bool ext)
{
    uint64_t at = hpet_monotonic_ns() + KBD_REPEAT_DELAY_NS;
    uint64_t rflags = spinlock_acquire_irqsave(&repeat_lock);
    repeat_scancode = sc;
    repeat_ext = ext;
    repeat_at = at;
    repeat_active = true;
    spinlock_release_irqrestore(&repeat_lock, rflags);
    sched_wake_io();
}

static void kbd_repeat_clear(uint8_t sc, bool ext)
{
    uint64_t rflags = spinlock_acquire_irqsave(&repeat_lock);
    if (repeat_active && repeat_scancode == sc && repeat_ext == ext)
        repeat_active = false;
    spinlock_release_irqrestore(&repeat_lock, rflags);
}

static uint32_t kbd_repeat_poll(void)
{
    uint64_t rflags = spinlock_acquire_irqsave(&repeat_lock);
    bool active = repeat_active;
    uint8_t sc = repeat_scancode;
    bool ext = repeat_ext;
    uint64_t at = repeat_at;
    spinlock_release_irqrestore(&repeat_lock, rflags);
    if (!active)
        return KBD_REPEAT_IDLE_MS;

    uint64_t now = hpet_monotonic_ns();
    if (now < at)
        return (uint32_t)((at - now) / 1000000ULL) + 1;

    rflags = spinlock_acquire_irqsave(&repeat_lock);
    bool still = repeat_active && repeat_scancode == sc && repeat_ext == ext;
    if (still)
        repeat_at = now + KBD_REPEAT_RATE_NS;
    spinlock_release_irqrestore(&repeat_lock, rflags);
    if (!still)
        return 1;

    input_enqueue_key(input_keycode_from_scancode(sc, ext), 2);
    if (ext) {
        kbd_emit_extended(sc);
    } else {
        char c = process_key(sc);
        if (c != 0) {
            if (modifiers.left_alt || modifiers.right_alt)
                buffer_put_char(27);
            kbd_emit(c);
        }
    }
    return (uint32_t)(KBD_REPEAT_RATE_NS / 1000000ULL);
}

static void kbd_repeat_task(void)
{
    while (1) {
        uint32_t seq = sched_io_seq();
        uint32_t wait = kbd_repeat_poll();
        sched_wait_io(seq, wait);
    }
}

static void kbd_handle_scancode(uint8_t scancode)
{
    if (scancode == SCANCODE_EXTENDED_PREFIX) {
        waiting_for_extended_code = true;
        return;
    }

    if (scancode == SCANCODE_RELEASE_PREFIX) {
        waiting_for_release_code = true;
        return;
    }

    bool extended = waiting_for_extended_code;
    bool released = waiting_for_release_code;
    waiting_for_extended_code = false;
    waiting_for_release_code  = false;

    if (released) {
        if (extended)
            ext_key_states[scancode] = false;
        else
            key_states[scancode] = false;
        kbd_repeat_clear(scancode, extended);
        update_modifier_state(scancode, false, extended);
        input_enqueue_key(input_keycode_from_scancode(scancode, extended), 0);
        return;
    }

    if (extended) {
        update_modifier_state(scancode, true, true);
        if (ext_key_states[scancode])
            return;
        ext_key_states[scancode] = true;
        input_enqueue_key(input_keycode_from_scancode(scancode, 1), 1);
        kbd_emit_extended(scancode);
        if (kbd_ext_repeatable(scancode))
            kbd_repeat_arm(scancode, true);
        return;
    }

    if (!key_states[scancode]) {
        key_states[scancode] = true;
        update_modifier_state(scancode, true, false);
        input_enqueue_key(input_keycode_from_scancode(scancode, 0), 1);

        if (key_states[KBD_SCANCODE2_F1] && key_states[KBD_SCANCODE2_F12])
            AcpiReboot();

        if (scancode == KBD_SCANCODE2_F2) {
            font(font_id++);
            if(font_id > 3) font_id = 0;
            return;
        }


        const char *fseq = kbd_function_sequence(scancode);
        if (fseq) {
            kbd_emit_str(fseq);
            return;
        }

        if (scancode == SCANCODE_TAB && (modifiers.left_shift || modifiers.right_shift)) {
            kbd_emit_str("\x1b[Z");
            return;
        }

        char c = process_key(scancode);
        if (c != 0) {
            if (modifiers.left_alt || modifiers.right_alt)
                buffer_put_char(27);
            kbd_emit(c);
            kbd_repeat_arm(scancode, false);
        }
    }
}

static void kbd_interrupt_handler(registers_t *regs)
{
    (void)regs;
    uint8_t status = inportb(PS2_STATUS_PORT);
    if (!(status & PS2_STATUS_OUTPUT_FULL)) return;
    if (status & 0x20) return;
    uint8_t scancode = inportb(PS2_DATA_PORT);
    kbd_handle_scancode(scancode);
}


void init_keyboard(void)
{
    spinlock_init(&kbdlock);
    spinlock_init(&repeat_lock);
    ps2_write_command(PS2_CMD_DISABLE_PORT1);
    ps2_write_command(PS2_CMD_DISABLE_PORT2);

    while (inportb(PS2_STATUS_PORT) & PS2_STATUS_OUTPUT_FULL)
        inportb(PS2_DATA_PORT);

    uint8_t config = ps2_read_config();
    config &= ~(PS2_CONFIG_PORT1_INT | PS2_CONFIG_PORT2_INT | PS2_CONFIG_PORT1_TRANS);
    ps2_write_config(config);

    ps2_write_command(PS2_CMD_TEST_PORT1);
    if (ps2_read_data() != 0x00) return;

    ps2_write_command(PS2_CMD_ENABLE_PORT1);
    config = ps2_read_config();
    config |= PS2_CONFIG_PORT1_INT;
    ps2_write_config(config);

    kbd_send_command(KBD_CMD_RESET);
    ps2_read_data();
    kbd_send_command(KBD_CMD_ENABLE_SCAN);

    register_interrupt_handler(IRQ1, kbd_interrupt_handler, "Keyboard Handler");
    task_create(kbd_repeat_task, "kbdrpt");
    log("Keyboard Initialized.", 1, 0);
}

void keyboard_enqueue_char(char c)
{
    if (c)
        kbd_emit(c);
}

void keyboard_enqueue_str(const char *s)
{
    if (s)
        kbd_emit_str(s);
}

char get_key(void)
{
    return buffer_get_char();
}

char wait_for_key(void)
{
    while (!buffer_has_data());
    return get_key();
}

size_t kbd_pending_chars(void)
{
    uint64_t rflags = spinlock_acquire_irqsave(&kbdlock);
    size_t count = key_buffer.count;
    spinlock_release_irqrestore(&kbdlock, rflags);
    return count;
}

void read_line(char *buffer, size_t max_size, bool print)
{
    size_t pos = 0;
    char c;
    while (pos < max_size - 1) {
        c = wait_for_key();
        asm volatile("cli");
        if (c == 10) {
            buffer[pos] = '\0';
            return;
        } else if (c == 8) {
            if (pos > 0) pos--;
            if (print) printc('\b');
        } else if (c >= 32 && c <= 126) {
            if (print) printc(c);
            buffer[pos++] = c;
        }
        asm volatile("sti");
    }
    buffer[max_size - 1] = '\0';
}

bool is_key_pressed(uint8_t scancode)  { return key_states[scancode]; }
bool is_shift_pressed(void)            { return modifiers.left_shift || modifiers.right_shift; }
bool is_ctrl_pressed(void)             { return modifiers.left_ctrl  || modifiers.right_ctrl; }
bool is_alt_pressed(void)              { return modifiers.left_alt   || modifiers.right_alt; }
bool is_caps_lock_on(void)             { return modifiers.caps_lock; }
