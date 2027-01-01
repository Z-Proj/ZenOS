/**
 * 
 * @file : /src/drv/usb/usb_hid.c
 * @brief : USB Human Interface Devices implementation, keyboard decoding, key repeat, mouse report parsing.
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

#include "usb_hid.h"
#include "../input.h"
#include "../keyboard.h"
#include "../mouse.h"
#include "../vga.h"
#include "../hpet.h"
#include "../../libk/string.h"

static uint8_t caps_lock;

#define USB_REPEAT_DELAY_NS 500000000ULL
#define USB_REPEAT_RATE_NS 33000000ULL
#define HID_MAX_USAGES 16

#define USB_KEY_ARROW_UP 1
#define USB_KEY_ARROW_DOWN 2
#define USB_KEY_ARROW_LEFT 3
#define USB_KEY_ARROW_RIGHT 4

static const uint16_t hid_keymap[128] = {
    [0x04] = INPUT_KEY_A, [0x05] = INPUT_KEY_B, [0x06] = INPUT_KEY_C, [0x07] = INPUT_KEY_D,
    [0x08] = INPUT_KEY_E, [0x09] = INPUT_KEY_F, [0x0a] = INPUT_KEY_G, [0x0b] = INPUT_KEY_H,
    [0x0c] = INPUT_KEY_I, [0x0d] = INPUT_KEY_J, [0x0e] = INPUT_KEY_K, [0x0f] = INPUT_KEY_L,
    [0x10] = INPUT_KEY_M, [0x11] = INPUT_KEY_N, [0x12] = INPUT_KEY_O, [0x13] = INPUT_KEY_P,
    [0x14] = INPUT_KEY_Q, [0x15] = INPUT_KEY_R, [0x16] = INPUT_KEY_S, [0x17] = INPUT_KEY_T,
    [0x18] = INPUT_KEY_U, [0x19] = INPUT_KEY_V, [0x1a] = INPUT_KEY_W, [0x1b] = INPUT_KEY_X,
    [0x1c] = INPUT_KEY_Y, [0x1d] = INPUT_KEY_Z, [0x1e] = INPUT_KEY_1, [0x1f] = INPUT_KEY_2,
    [0x20] = INPUT_KEY_3, [0x21] = INPUT_KEY_4, [0x22] = INPUT_KEY_5, [0x23] = INPUT_KEY_6,
    [0x24] = INPUT_KEY_7, [0x25] = INPUT_KEY_8, [0x26] = INPUT_KEY_9, [0x27] = INPUT_KEY_0,
    [0x28] = INPUT_KEY_ENTER, [0x29] = INPUT_KEY_ESC, [0x2a] = INPUT_KEY_BACKSPACE,
    [0x2b] = INPUT_KEY_TAB, [0x2c] = INPUT_KEY_SPACE, [0x2d] = INPUT_KEY_MINUS,
    [0x2e] = INPUT_KEY_EQUAL, [0x2f] = INPUT_KEY_LEFTBRACE, [0x30] = INPUT_KEY_RIGHTBRACE,
    [0x31] = INPUT_KEY_BACKSLASH, [0x33] = INPUT_KEY_SEMICOLON, [0x34] = INPUT_KEY_APOSTROPHE,
    [0x35] = INPUT_KEY_GRAVE, [0x36] = INPUT_KEY_COMMA, [0x37] = INPUT_KEY_DOT,
    [0x38] = INPUT_KEY_SLASH, [0x39] = INPUT_KEY_CAPSLOCK, [0x3a] = INPUT_KEY_F1,
    [0x3b] = INPUT_KEY_F2, [0x4f] = INPUT_KEY_RIGHT, [0x50] = INPUT_KEY_LEFT,
    [0x51] = INPUT_KEY_DOWN, [0x52] = INPUT_KEY_UP,
    [0x3c] = 61, [0x3d] = 62, [0x3e] = 63, [0x3f] = 64, [0x40] = 65, [0x41] = 66,
    [0x42] = 67, [0x43] = 68, [0x44] = 87, [0x45] = 88, [0x49] = 110, [0x4a] = 102,
    [0x4b] = 104, [0x4c] = 111, [0x4d] = 107, [0x4e] = 109, [0x53] = 69, [0x54] = 98,
    [0x55] = 55, [0x56] = 74, [0x57] = 78, [0x58] = 96, [0x59] = 79, [0x5a] = 80,
    [0x5b] = 81, [0x5c] = 75, [0x5d] = 76, [0x5e] = 77, [0x5f] = 71, [0x60] = 72,
    [0x61] = 73, [0x62] = 82, [0x63] = 83,
    [0x46] = 99, [0x47] = 70, [0x48] = 119, [0x64] = 86, [0x65] = 127,
};

static const uint16_t hid_modmap[8] = {
    INPUT_KEY_LEFTCTRL, INPUT_KEY_LEFTSHIFT, INPUT_KEY_LEFTALT, 125,
    INPUT_KEY_RIGHTCTRL, INPUT_KEY_RIGHTSHIFT, INPUT_KEY_RIGHTALT, 126
};

static const char hid_ascii[128][2] = {
    [0x04] = {'a', 'A'}, [0x05] = {'b', 'B'}, [0x06] = {'c', 'C'}, [0x07] = {'d', 'D'},
    [0x08] = {'e', 'E'}, [0x09] = {'f', 'F'}, [0x0a] = {'g', 'G'}, [0x0b] = {'h', 'H'},
    [0x0c] = {'i', 'I'}, [0x0d] = {'j', 'J'}, [0x0e] = {'k', 'K'}, [0x0f] = {'l', 'L'},
    [0x10] = {'m', 'M'}, [0x11] = {'n', 'N'}, [0x12] = {'o', 'O'}, [0x13] = {'p', 'P'},
    [0x14] = {'q', 'Q'}, [0x15] = {'r', 'R'}, [0x16] = {'s', 'S'}, [0x17] = {'t', 'T'},
    [0x18] = {'u', 'U'}, [0x19] = {'v', 'V'}, [0x1a] = {'w', 'W'}, [0x1b] = {'x', 'X'},
    [0x1c] = {'y', 'Y'}, [0x1d] = {'z', 'Z'}, [0x1e] = {'1', '!'}, [0x1f] = {'2', '@'},
    [0x20] = {'3', '#'}, [0x21] = {'4', '$'}, [0x22] = {'5', '%'}, [0x23] = {'6', '^'},
    [0x24] = {'7', '&'}, [0x25] = {'8', '*'}, [0x26] = {'9', '('}, [0x27] = {'0', ')'},
    [0x28] = {'\n', '\n'}, [0x29] = {27, 27}, [0x2a] = {8, 8}, [0x2b] = {'\t', '\t'},
    [0x2c] = {' ', ' '}, [0x2d] = {'-', '_'}, [0x2e] = {'=', '+'}, [0x2f] = {'[', '{'},
    [0x30] = {']', '}'}, [0x31] = {'\\', '|'}, [0x33] = {';', ':'}, [0x34] = {'\'', '"'},
    [0x35] = {'`', '~'}, [0x36] = {',', '<'}, [0x37] = {'.', '>'}, [0x38] = {'/', '?'},
    [0x54] = {'/', '/'}, [0x55] = {'*', '*'}, [0x56] = {'-', '-'}, [0x57] = {'+', '+'},
    [0x58] = {'\n', '\n'},
    [0x4f] = {USB_KEY_ARROW_RIGHT, USB_KEY_ARROW_RIGHT},
    [0x50] = {USB_KEY_ARROW_LEFT, USB_KEY_ARROW_LEFT},
    [0x51] = {USB_KEY_ARROW_DOWN, USB_KEY_ARROW_DOWN},
    [0x52] = {USB_KEY_ARROW_UP, USB_KEY_ARROW_UP},
};

static int key_in_report(uint8_t key, const uint8_t *keys)
{
    for (int i = 0; i < 6; i++)
        if (keys[i] == key)
            return 1;
    return 0;
}

static void emit_ascii(uint8_t key, uint8_t mods)
{
    if (key == 0x39) {
        caps_lock ^= 1;
        return;
    }
    if (key >= 128)
        return;
    char normal = hid_ascii[key][0];
    char shifted = hid_ascii[key][1];
    if (!normal)
        return;
    int shift = (mods & 0x22) != 0;
    int alpha = normal >= 'a' && normal <= 'z';
    char out = alpha ? (shift ^ caps_lock ? shifted : normal) : (shift ? shifted : normal);
    if (out >= 1 && out <= 4) {
        static const char *const arrows[] = {0, "\x1b[A", "\x1b[B", "\x1b[D", "\x1b[C"};
        keyboard_enqueue_str(arrows[(int)out]);
        return;
    }
    if ((mods & 0x11) && (out | 0x20) >= 'a' && (out | 0x20) <= 'z')
        out &= 0x1F;
    keyboard_enqueue_char(out);
}

void usb_hid_keyboard_report(usb_kbd_state_t *st, const uint8_t *report, uint32_t len)
{
    if (!st || !report || len < 8)
        return;

    uint8_t mods = report[0];
    const uint8_t *keys = report + 2;

    for (int i = 0; i < 6; i++)
        if (keys[i] >= 1 && keys[i] <= 3)
            return;

    for (int i = 0; i < 8; i++) {
        uint8_t bit = (uint8_t)(1u << i);
        if ((mods & bit) != (st->prev_mods & bit))
            input_enqueue_key(hid_modmap[i], (mods & bit) ? 1 : 0);
    }

    for (int i = 0; i < 6; i++) {
        uint8_t key = st->prev_keys[i];
        if (key && !key_in_report(key, keys)) {
            if (key < 128 && hid_keymap[key])
                input_enqueue_key(hid_keymap[key], 0);
            if (key == st->repeat_key)
                st->repeat_key = 0;
        }
    }

    for (int i = 0; i < 6; i++) {
        uint8_t key = keys[i];
        if (key && !key_in_report(key, st->prev_keys) && key < 128) {
            if (hid_keymap[key])
                input_enqueue_key(hid_keymap[key], 1);
            emit_ascii(key, mods);
            if (key != 0x39 && key != 0x53) {
                st->repeat_key = key;
                st->repeat_at = hpet_monotonic_ns() + USB_REPEAT_DELAY_NS;
            }
        }
    }

    st->prev_mods = mods;
    memcpy(st->prev_keys, keys, sizeof(st->prev_keys));
}

void usb_hid_keyboard_repeat(usb_kbd_state_t *st)
{
    if (!st || !st->repeat_key)
        return;
    uint64_t now = hpet_monotonic_ns();
    if (now < st->repeat_at)
        return;
    st->repeat_at = now + USB_REPEAT_RATE_NS;
    if (hid_keymap[st->repeat_key])
        input_enqueue_key(hid_keymap[st->repeat_key], 2);
    emit_ascii(st->repeat_key, st->prev_mods);
}

void usb_hid_keyboard_release(usb_kbd_state_t *st)
{
    static const uint8_t empty[8];
    usb_hid_keyboard_report(st, empty, sizeof(empty));
}

void usb_hid_boot_mouse_layout(usb_mouse_layout_t *l)
{
    memset(l, 0, sizeof(*l));
    l->buttons_off = 0;
    l->buttons_count = 3;
    l->x_off = 8;
    l->x_size = 8;
    l->y_off = 16;
    l->y_size = 8;
    l->wheel_off = 24;
    l->wheel_size = 8;
}

int usb_hid_parse_mouse(const uint8_t *desc, uint32_t len, usb_mouse_layout_t *l)
{
    uint32_t page = 0, size = 0, count = 0, usage_min = 0;
    uint32_t usages[HID_MAX_USAGES];
    uint32_t nusage = 0;
    uint8_t id = 0, button_id = 0, wheel_id = 0, y_id = 0;
    uint32_t offsets[256];
    int32_t lmin = 0, lmax = 0, xmin = 0, xmax = 0, ymin = 0, ymax = 0;

    memset(offsets, 0, sizeof(offsets));
    memset(l, 0, sizeof(*l));

    for (uint32_t pos = 0; pos < len;) {
        uint8_t prefix = desc[pos++];
        if (prefix == 0xfe) {
            if (pos >= len)
                break;
            pos += 2u + desc[pos];
            continue;
        }
        uint32_t n = prefix & 3;
        if (n == 3)
            n = 4;
        if (pos + n > len)
            break;
        uint32_t value = 0;
        for (uint32_t i = 0; i < n; i++)
            value |= (uint32_t)desc[pos + i] << (8 * i);
        pos += n;
        int32_t svalue = (int32_t)value;
        if (n && n < 4 && (value & (1u << (8 * n - 1))))
            svalue = (int32_t)(value | (~0u << (8 * n)));

        switch (prefix & 0xfc) {
        case 0x04: page = value; break;
        case 0x74: size = value; break;
        case 0x94: count = value; break;
        case 0x84: id = (uint8_t)value; break;
        case 0x08:
            if (nusage < HID_MAX_USAGES)
                usages[nusage++] = value;
            break;
        case 0x18: usage_min = value; break;
        case 0x14: lmin = svalue; break;
        case 0x24: lmax = lmin >= 0 ? (int32_t)value : svalue; break;
        case 0x80:
            if (size > 32 || count > 256)
                return -1;
            for (uint32_t i = 0; i < count; i++) {
                uint32_t off = offsets[id];
                offsets[id] += size;
                if (value & 1)
                    continue;
                uint32_t usage = nusage ? usages[i < nusage ? i : nusage - 1] : usage_min + i;
                if (page == 9 && size == 1 && usage >= 1 && usage <= 3) {
                    if (usage == 1) {
                        l->buttons_off = off;
                        button_id = id;
                    }
                    if (usage > l->buttons_count)
                        l->buttons_count = usage;
                } else if (page == 1) {
                    if (usage == 0x30 && !l->x_size) {
                        l->x_off = off;
                        l->x_size = size;
                        l->x_abs = !(value & 4);
                        xmin = lmin;
                        xmax = lmax;
                        l->report_id = id;
                    } else if (usage == 0x31 && !l->y_size) {
                        l->y_off = off;
                        l->y_size = size;
                        l->y_abs = !(value & 4);
                        ymin = lmin;
                        ymax = lmax;
                        y_id = id;
                    } else if (usage == 0x38 && !l->wheel_size && (value & 4)) {
                        l->wheel_off = off;
                        l->wheel_size = size;
                        wheel_id = id;
                    }
                }
            }
            nusage = 0;
            usage_min = 0;
            break;
        case 0x90:
        case 0xb0:
        case 0xa0:
        case 0xc0:
            nusage = 0;
            usage_min = 0;
            break;
        default:
            break;
        }
    }

    if (!l->x_size || !l->y_size || y_id != l->report_id)
        return -1;
    if (l->x_abs != l->y_abs)
        return -1;
    if (l->x_abs && (xmax <= xmin || ymax <= ymin))
        return -1;
    l->x_min = xmin;
    l->x_max = xmax;
    l->y_min = ymin;
    l->y_max = ymax;
    if (button_id != l->report_id)
        l->buttons_count = 0;
    if (wheel_id != l->report_id)
        l->wheel_size = 0;
    return 0;
}

static int32_t hid_field(const uint8_t *data, uint32_t len, uint32_t off, uint32_t size)
{
    if (!size || size > 32 || off + size > len * 8)
        return 0;
    uint32_t value = 0;
    for (uint32_t i = 0; i < size; i++)
        value |= (uint32_t)((data[(off + i) / 8] >> ((off + i) % 8)) & 1) << i;
    if (size < 32 && (value & (1u << (size - 1))))
        value |= ~0u << size;
    return (int32_t)value;
}

static int32_t hid_abs_delta(int32_t raw, uint32_t size, int32_t min, int32_t max, uint64_t extent, uint32_t cur)
{
    if (!extent)
        return 0;
    int64_t v = raw;
    if (min >= 0 && size < 32)
        v &= (1ll << size) - 1;
    if (v < min)
        v = min;
    if (v > max)
        v = max;
    int64_t target = (v - min) * (int64_t)(extent - 1) / ((int64_t)max - min);
    return (int32_t)(target - (int64_t)cur);
}

void usb_hid_mouse_report(const usb_mouse_layout_t *l, const uint8_t *report, uint32_t len)
{
    if (!l || !report || !len)
        return;
    if (l->report_id) {
        if (report[0] != l->report_id)
            return;
        report++;
        len--;
    }
    if (l->x_off + l->x_size > len * 8 || l->y_off + l->y_size > len * 8)
        return;

    uint8_t buttons = 0;
    for (uint32_t i = 0; i < l->buttons_count; i++)
        if (hid_field(report, len, l->buttons_off + i, 1))
            buttons |= (uint8_t)(1u << i);

    int32_t dx = hid_field(report, len, l->x_off, l->x_size);
    int32_t dy = hid_field(report, len, l->y_off, l->y_size);
    if (l->x_abs) {
        dx = hid_abs_delta(dx, l->x_size, l->x_min, l->x_max, framebuffer_width, mouse_x());
        dy = hid_abs_delta(dy, l->y_size, l->y_min, l->y_max, framebuffer_height, mouse_y());
    }
    int32_t wheel = hid_field(report, len, l->wheel_off, l->wheel_size);
    if (wheel > 15) wheel = 15;
    if (wheel < -15) wheel = -15;
    mouse_apply_delta_wheel(dx, dy, wheel, buttons);
}
