/**
 * 
 * @file : /src/drv/usb/xhci.c
 * @brief : xHCI USB host controller driver init, port enumeration, HID keyboard/mouse.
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

#ifndef XHCI_H
#define XHCI_H

#include <stdint.h>
#include "../net/pci.h"

int xhci_init_controller(pci_device_t *pci);
void xhci_poll(void);
int xhci_controller_count(void);

#endif
