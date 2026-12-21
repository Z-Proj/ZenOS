/**
 * 
 * @file : /src/cpu/uACPI/acpi.h
 * @brief : ACPI init, IRQ overrides, power info, shutdown/reboot.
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

#ifndef ACPI_H
#define ACPI_H

#include "stdint.h"
#include "stdbool.h"

void AcpiInit();
int AcpiRemapIrq(int irq);
bool AcpiGetIrqOverride(int irq, int *gsi, uint16_t *flags);
void AcpiShutdown();
void AcpiReboot();
void AcpiEnablePowerButton(void);
bool AcpiIsEnabled();

#define ACPI_POWER_BATTERY  0x1u
#define ACPI_POWER_AC       0x2u
#define ACPI_POWER_CHARGING 0x4u
#define ACPI_POWER_NET      0x8u

typedef struct
{
    uint32_t flags;
    int32_t percent;
    uint32_t reserved[2];
} acpi_power_info_t;

void AcpiGetPowerInfo(acpi_power_info_t *out);

#endif
