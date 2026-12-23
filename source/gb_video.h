/* SPDX-License-Identifier: WTFPL */
/*
 * Copyright (c) 2026 SameBoy GC contributors.
 */

#ifndef SBGC_GB_VIDEO_H
#define SBGC_GB_VIDEO_H

#include <stdint.h>

/* Body of SameBoy's rgb_encode callback: an opaque BGR555 texel in the low
 * 16 bits, the GBA layout emgba's pipeline expects. */
uint32_t GBVideoEncodeRGB5A3(uint8_t r, uint8_t g, uint8_t b);

/* Retiles SameBoy's linear framebuffer (RGB5A3 in each 32-bit pixel) into a
 * GX RGB5A3 texture and flushes it from the data cache. */
void GBVideoConvertRGB5A3(void *dst, const uint32_t *src, unsigned width, unsigned height);

#endif /* SBGC_GB_VIDEO_H */
