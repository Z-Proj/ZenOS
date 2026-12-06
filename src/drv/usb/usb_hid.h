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

#ifndef USB_HID_H
#define USB_HID_H

#include <stdint.h>

typedef struct {
    uint8_t prev_keys[6];
    uint8_t prev_mods;
    uint8_t repeat_key;
    uint64_t repeat_at;
} usb_kbd_state_t;

typedef struct {
    uint8_t report_id;
    uint32_t buttons_off;
    uint32_t buttons_count;
    uint32_t x_off;
    uint32_t x_size;
    uint32_t y_off;
    uint32_t y_size;
    uint32_t wheel_off;
    uint32_t wheel_size;
    uint8_t x_abs;
    uint8_t y_abs;
    int32_t x_min;
    int32_t x_max;
    int32_t y_min;
    int32_t y_max;
} usb_mouse_layout_t;

void usb_hid_keyboard_report(usb_kbd_state_t *st, const uint8_t *report, uint32_t len);
void usb_hid_keyboard_repeat(usb_kbd_state_t *st);
void usb_hid_keyboard_release(usb_kbd_state_t *st);
void usb_hid_boot_mouse_layout(usb_mouse_layout_t *l);
int usb_hid_parse_mouse(const uint8_t *desc, uint32_t len, usb_mouse_layout_t *l);
void usb_hid_mouse_report(const usb_mouse_layout_t *l, const uint8_t *report, uint32_t len);

#endif
