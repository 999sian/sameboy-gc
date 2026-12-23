/* SPDX-License-Identifier: WTFPL */
/*
 * SameBoy GC: DMG palettes, SameBoy's frame blending modes and PNG
 * screenshots.
 *
 * Copyright (c) 2026 SameBoy GC contributors.
 */

#include <malloc.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <zlib.h>
#include <gccore.h>

#include "features.h"
#include "feat_internal.h"
#include "emu.h"
#include "settings.h"
#include "snapshot.h"
#include "storage.h"

/* ---- DMG palettes ---------------------------------------------------- */

static const struct {
	const char *name;
	GB_palette_t palette;
} themes[] = {
#include "feat_palettes.inc"
};

_Static_assert(sizeof themes / sizeof themes[0] == PALETTE_CUSTOM - PALETTE_THEMES,
               "settings.h's PALETTE_* doesn't match the theme list");

static GB_palette_t custom;

static int hex_digit(char c)
{
	if (c >= '0' && c <= '9') return c - '0';
	if (c >= 'a' && c <= 'f') return c - 'a' + 10;
	if (c >= 'A' && c <= 'F') return c - 'A' + 10;
	return -1;
}

/* "RRGGBB RRGGBB RRGGBB RRGGBB [RRGGBB]", darkest first (an optional '#'
 * before each). Returns the number of colours read. */
static int parse_colours(const char *s, GB_palette_t *p)
{
	int n = 0;
	while (*s && n < 5) {
		while (*s == ' ' || *s == ',' || *s == '#' || *s == '\t')
			s++;
		if (!*s)
			break;
		uint8_t rgb[3];
		for (int i = 0; i < 3; i++) {
			int hi = hex_digit(s[0]), lo = hi < 0 ? -1 : hex_digit(s[1]);
			if (lo < 0)
				return 0;
			rgb[i] = hi << 4 | lo;
			s += 2;
		}
		p->colors[n].r = rgb[0];
		p->colors[n].g = rgb[1];
		p->colors[n].b = rgb[2];
		n++;
	}
	return n;
}

/* A desktop SameBoy palette file (.sbp): 'LPBS' (little-endian 'SBPL'),
 * flags, then five RGB colours. */
static bool load_sbp(const char *name, GB_palette_t *p)
{
	const char *root = StorageBootRoot();
	if (!root)
		return false;

	char path[192];
	snprintf(path, sizeof path, "%s" SBGC_DATA_DIR "palettes/%s%s", root, name,
		strlen(name) > 4 && !strcasecmp(name + strlen(name) - 4, ".sbp") ? "" : ".sbp");

	size_t size = 0;
	uint8_t *data = StorageReadFile(path, &size, 4096);
	if (!data)
		return false;
	bool ok = size >= 5 + 15 && !memcmp(data, "LPBS", 4);
	if (ok)
		memcpy(p->colors, data + 5, 15);
	free(data);
	return ok;
}

const GB_palette_t *FeaturesPalette(int index)
{
	switch (index) {
		case PALETTE_DMG: return &GB_PALETTE_DMG;
		case PALETTE_MGB: return &GB_PALETTE_MGB;
		case PALETTE_GBL: return &GB_PALETTE_GBL;
		case PALETTE_GREY: return &GB_PALETTE_GREY;
	}
	if (index >= PALETTE_THEMES && index < PALETTE_CUSTOM)
		return &themes[index - PALETTE_THEMES].palette;

	/* Custom: colours in settings.ini, or a .sbp in apps/sameboy-gc/palettes/. */
	GB_palette_t p;
	int n = parse_colours(settings.custom_palette, &p);
	if (n >= 4) {
		if (n == 4)
			p.colors[4] = p.colors[3];
		custom = p;
		return &custom;
	}
	if (settings.custom_palette[0] && load_sbp(settings.custom_palette, &p)) {
		custom = p;
		return &custom;
	}
	return &GB_PALETTE_GREY;
}

/* ---- Frame blending -------------------------------------------------- */

/* SameBoy's MasterShader mixes in linear light (gamma 2.2):
 * mix(current, previous, ratio). Simple uses 1/2; Accurate alternates
 * 1/3 and 2/3 by line, swapping every frame, like the LCD's slow
 * response. Per 5-bit channel pairs, tabulated. */
enum { R_HALF, R_THIRD, R_TWO_THIRDS, R_COUNT };
static uint8_t mix_lut[R_COUNT][32][32];
static bool lut_ready;
static uint32_t *prev_frame;
static bool prev_valid;

static void build_lut(void)
{
	static const double ratio[R_COUNT] = { 0.5, 1.0 / 3.0, 2.0 / 3.0 };
	for (int r = 0; r < R_COUNT; r++)
		for (int a = 0; a < 32; a++)
			for (int b = 0; b < 32; b++) {
				double x = pow(a / 31.0, 2.2), y = pow(b / 31.0, 2.2);
				double m = pow(x * (1 - ratio[r]) + y * ratio[r], 1 / 2.2);
				mix_lut[r][a][b] = lrint(m * 31);
			}
	lut_ready = true;
}

void FeatVideoReset(void)
{
	prev_valid = false;
}

void FeatVideoBeforeFrame(GB_gameboy_t *gb)
{
	if (settings.frame_blending == BLEND_OFF) {
		prev_valid = false;
		return;
	}
	if (!prev_frame) {
		prev_frame = memalign(32, 256 * 224 * sizeof *prev_frame);
		if (!prev_frame)
			return;
	}
	unsigned w = GB_get_screen_width(gb), h = GB_get_screen_height(gb);
	SnapshotCopyBytes(prev_frame, GB_get_pixels_output(gb), w * h * sizeof *prev_frame);
	prev_valid = true;
}

static inline uint16_t blend(const uint8_t *lut, uint32_t cur, uint32_t prev)
{
	/* Most of a picture stays the same, and a colour mixed with itself is
	 * that colour. */
	if (cur == prev)
		return 0x8000 | cur;
	/* mix_lut[r][cur's channel][prev's channel], as one index. */
#ifdef __PPC__
	/* GCC doesn't find the rlwimis: 17 instructions for these 12. */
	uint32_t i, high, mid, out;
	__asm__ (
		"rlwinm %[i],%[cur],27,22,26\n\t"
		"rlwimi %[i],%[prev],22,27,31\n\t"
		"lbzx %[high],%[lut],%[i]\n\t"
		"rlwinm %[i],%[cur],0,22,26\n\t"
		"rlwimi %[i],%[prev],27,27,31\n\t"
		"lbzx %[mid],%[lut],%[i]\n\t"
		"rlwinm %[i],%[cur],5,22,26\n\t"
		"rlwimi %[i],%[prev],0,27,31\n\t"
		"lbzx %[out],%[lut],%[i]\n\t"
		"rlwimi %[out],%[mid],5,22,26\n\t"
		"rlwimi %[out],%[high],10,17,21\n\t"
		"ori %[out],%[out],0x8000"
		: [i] "=&r" (i), [high] "=&r" (high), [mid] "=&r" (mid), [out] "=&r" (out)
		: [cur] "r" (cur), [prev] "r" (prev), [lut] "b" (lut), "m" (*(const uint8_t (*)[32 * 32])lut));
	return out;
#else
	return 0x8000 |
		lut[(cur >> 5 & 0x3E0) | (prev >> 10 & 31)] << 10 |
		lut[(cur & 0x3E0) | (prev >> 5 & 31)] << 5 |
		lut[(cur << 5 & 0x3E0) | (prev & 31)];
#endif
}

bool FeaturesConvertFrame(GB_gameboy_t *gb, void *texture, const uint32_t *pixels,
                          unsigned width, unsigned height)
{
	if (settings.frame_blending == BLEND_OFF || !prev_valid)
		return false;
	if (!lut_ready)
		build_lut();

	/* Accurate on an SGB has no LCD to model: SameBoy uses Simple there. */
	bool accurate = settings.frame_blending == BLEND_ACCURATE && !GB_is_sgb(gb);
	bool odd = GB_is_odd_frame(gb);
	uint16_t *out = texture;

	/* As GBVideoConvertRGB5A3: 4x4 tiles of RGB5A3 texels. */
	for (unsigned ty = 0; ty < height; ty += 4) {
		for (unsigned tx = 0; tx < width; tx += 4) {
			for (unsigned y = 0; y < 4; y++) {
				unsigned row = ty + y;
				int r = !accurate ? R_HALF : ((row & 1) ^ odd) ? R_TWO_THIRDS : R_THIRD;
				const uint8_t *lut = mix_lut[r][0];
				const uint32_t *c = pixels + row * width + tx;
				const uint32_t *p = prev_frame + row * width + tx;
				*out++ = blend(lut, c[0], p[0]);
				*out++ = blend(lut, c[1], p[1]);
				*out++ = blend(lut, c[2], p[2]);
				*out++ = blend(lut, c[3], p[3]);
			}
		}
	}

	DCStoreRange(texture, width * height * sizeof(uint16_t));
	return true;
}

/* ---- PNG screenshots ------------------------------------------------- */

static void put32(uint8_t *p, uint32_t v)
{
	p[0] = v >> 24; p[1] = v >> 16; p[2] = v >> 8; p[3] = v;
}

/* Appends a PNG chunk; returns the new length. */
static size_t chunk(uint8_t *out, size_t pos, const char *type, const uint8_t *data, uint32_t len)
{
	put32(out + pos, len);
	memcpy(out + pos + 4, type, 4);
	if (len)
		memcpy(out + pos + 8, data, len);
	uint32_t crc = crc32(0, out + pos + 4, len + 4);
	put32(out + pos + 8 + len, crc);
	return pos + 12 + len;
}

/* The Game Boy frame as an RGB PNG, at its own size (160x144, or 256x224
 * with an SGB border), like desktop SameBoy's screenshots. */
static bool write_png(const char *path, const uint32_t *pixels, unsigned w, unsigned h)
{
	size_t raw_size = (w * 3 + 1) * h;
	uint8_t *raw = malloc(raw_size);
	uLongf z_size = compressBound(raw_size);
	uint8_t *out = malloc(z_size + 128);
	bool ok = false;

	if (raw && out) {
		uint8_t *r = raw;
		for (unsigned y = 0; y < h; y++) {
			*r++ = 0; /* filter: none */
			for (unsigned x = 0; x < w; x++) {
				uint32_t px = pixels[y * w + x]; /* BGR555, red in the low bits */
				unsigned cr = px & 31, cg = (px >> 5) & 31, cb = (px >> 10) & 31;
				*r++ = cr << 3 | cr >> 2;
				*r++ = cg << 3 | cg >> 2;
				*r++ = cb << 3 | cb >> 2;
			}
		}

		static const uint8_t signature[8] = { 0x89, 'P', 'N', 'G', '\r', '\n', 0x1A, '\n' };
		uint8_t ihdr[13];
		put32(ihdr, w);
		put32(ihdr + 4, h);
		ihdr[8] = 8;  /* bit depth */
		ihdr[9] = 2;  /* RGB */
		ihdr[10] = ihdr[11] = ihdr[12] = 0;

		memcpy(out, signature, 8);
		size_t pos = chunk(out, 8, "IHDR", ihdr, sizeof ihdr);
		/* IDAT data is compressed straight into place. */
		if (compress2(out + pos + 8, &z_size, raw, raw_size, 6) == Z_OK) {
			put32(out + pos, z_size);
			memcpy(out + pos + 4, "IDAT", 4);
			put32(out + pos + 8 + z_size, crc32(0, out + pos + 4, z_size + 4));
			pos += 12 + z_size;
			pos = chunk(out, pos, "IEND", NULL, 0);
			ok = StorageWriteFile(path, out, pos);
		}
	}

	free(raw);
	free(out);
	return ok;
}

const char *FeaturesScreenshot(void)
{
	static char path[256];
	if (!EmuLoaded() || !FeaturesOutputPath(path, sizeof path, "screenshots", ".png"))
		return NULL;

	GB_gameboy_t *gb = EmuGB();
	if (!write_png(path, GB_get_pixels_output(gb), GB_get_screen_width(gb), GB_get_screen_height(gb)))
		return NULL;

	const char *slash = strrchr(path, '/');
	return slash ? slash + 1 : path;
}
