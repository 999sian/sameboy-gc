/* SPDX-License-Identifier: WTFPL */
/*
 * SameBoy GC: converts SameBoy's framebuffer into the GX texture that the
 * emgba-derived video pipeline (libgcfrontend's video/) consumes.
 *
 * Copyright (c) 2026 SameBoy GC contributors.
 */

#include <gccore.h>
#include "gb_video.h"

uint32_t GBVideoEncodeRGB5A3(uint8_t r, uint8_t g, uint8_t b)
{
	/* Opaque RGB5A3 texels, but laid out as the GBA's BGR555 (red in the
	 * low bits): emgba's planar pass swaps red and blue back. */
	return 0x8000 | ((b >> 3) << 10) | ((g >> 3) << 5) | (r >> 3);
}

/*
 * GX textures are tiled: RGB5A3 uses 4x4 tiles of 16-bit texels, stored row
 * by row within each tile, tile by tile across the image. Width and height
 * must be multiples of 4 (160x144 and 256x224 both are).
 *
 * Measured in Dolphin, 160x144: 134 us per frame (0.8% of a 59.7 Hz frame).
 * Dolphin has no cache model, so this plain loop is the fastest there. On a
 * real Gekko every texture store misses into a line that must first be
 * fetched; SBGC_VIDEO_DCBZ=1 instead zeroes each 32-byte tile (= one cache
 * line) with dcbz, packs texel pairs into 32-bit stores and prefetches the
 * next source strip. REAL HARDWARE ONLY: it's 33% slower in Dolphin
 * (dcbz/dcbt are charged 5/2 cycles and save nothing there), so measure it
 * on a console before turning it on. dst must be 32-byte aligned
 * (GXAllocSurface's buffers are).
 */
#ifndef SBGC_VIDEO_DCBZ
#define SBGC_VIDEO_DCBZ 0
#endif

#if SBGC_VIDEO_DCBZ
/* (a << 16) | b for two 16-bit texels (rgb_encode leaves the top half zero), one rlwimi. */
static inline uint32_t pack_texels(uint32_t a, uint32_t b)
{
	__asm__("rlwimi %0,%1,16,0,15" : "+r"(b) : "r"(a));
	return b;
}
#endif

void GBVideoConvertRGB5A3(void *dst, const uint32_t *src, unsigned width, unsigned height)
{
#if SBGC_VIDEO_DCBZ
	uint32_t *out = dst;

	for (unsigned ty = 0; ty < height; ty += 4) {
		const uint32_t *r0 = src + ty * width;
		const uint32_t *r1 = r0 + width, *r2 = r1 + width, *r3 = r2 + width;
		const bool prefetch = ty + 4 < height;

		for (unsigned tx = 0; tx < width; tx += 4) {
			if (prefetch && !(tx & 7)) {
				/* One source cache line holds 8 pixels: the next strip's 4 rows. */
				__asm__ volatile("dcbt 0,%0" :: "r"(r0 + 4 * width));
				__asm__ volatile("dcbt 0,%0" :: "r"(r1 + 4 * width));
				__asm__ volatile("dcbt 0,%0" :: "r"(r2 + 4 * width));
				__asm__ volatile("dcbt 0,%0" :: "r"(r3 + 4 * width));
			}
			__asm__ volatile("dcbz 0,%0" :: "r"(out) : "memory");
			out[0] = pack_texels(r0[0], r0[1]);
			out[1] = pack_texels(r0[2], r0[3]);
			out[2] = pack_texels(r1[0], r1[1]);
			out[3] = pack_texels(r1[2], r1[3]);
			out[4] = pack_texels(r2[0], r2[1]);
			out[5] = pack_texels(r2[2], r2[3]);
			out[6] = pack_texels(r3[0], r3[1]);
			out[7] = pack_texels(r3[2], r3[3]);
			out += 8;
			r0 += 4; r1 += 4; r2 += 4; r3 += 4;
		}
	}
#else
	uint16_t *out = dst;

	for (unsigned ty = 0; ty < height; ty += 4) {
		for (unsigned tx = 0; tx < width; tx += 4) {
			for (unsigned y = 0; y < 4; y++) {
				const uint32_t *row = src + (ty + y) * width + tx;
				*out++ = row[0];
				*out++ = row[1];
				*out++ = row[2];
				*out++ = row[3];
			}
		}
	}
#endif

	DCStoreRange(dst, width * height * sizeof(uint16_t));
}
