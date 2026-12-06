/**
 * 
 * @file : /src/drv/usb/usb.c
 * @brief : USB: PCI controller scan, xHCI init, poll dispatch.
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

#ifndef USB_H
#define USB_H

#include <stdint.h>
#include <stddef.h>

void usb_init(void);
void usb_poll(void);
int usb_controller_count(void);
int usb_storage_count(void);

#endif
