/* SPDX-License-Identifier: WTFPL */
/*
 * SameBoy GC: FlippyDrive microSD storage, mounted as "flippy:/".
 *
 * Copyright (c) 2026 SameBoy GC contributors.
 */

#ifndef SBGC_FLIPPY_H
#define SBGC_FLIPPY_H

#include <stdbool.h>
#include <stdint.h>

#include "flippy_proto.h"

#define FLIPPY_DEVICE "flippy"

/* Asks the DVD interface what is attached (one DVD Inquiry, given up after a
 * few seconds if nothing answers). Never sends a FlippyDrive command.
 * *version gets the FlippyDrive firmware version when one is found. */
fp_drive_t FlippyProbe(uint32_t *version);

/* Mounts the FlippyDrive's microSD card as "flippy:/". Call only after
 * FlippyProbe() returned FP_DRIVE_FLIPPY. False if the card can't be read
 * or the firmware is older than FP_MIN_VERSION. */
bool FlippyMount(uint32_t version);
void FlippyUnmount(void);

#endif /* SBGC_FLIPPY_H */
