/* SPDX-License-Identifier: WTFPL */
/*
 * SameBoy GC: SHA-1 (FIPS 180-4), byte-order independent.
 *
 * Copyright (c) 2026 SameBoy GC contributors.
 */

#include <string.h>
#include "sha1.h"

static uint32_t rol(uint32_t x, unsigned n)
{
	return x << n | x >> (32 - n);
}

static void block(uint32_t h[5], const uint8_t *p)
{
	uint32_t w[80];
	for (unsigned i = 0; i < 16; i++)
		w[i] = (uint32_t)p[i * 4] << 24 | (uint32_t)p[i * 4 + 1] << 16 | (uint32_t)p[i * 4 + 2] << 8 | p[i * 4 + 3];
	for (unsigned i = 16; i < 80; i++)
		w[i] = rol(w[i - 3] ^ w[i - 8] ^ w[i - 14] ^ w[i - 16], 1);

	uint32_t a = h[0], b = h[1], c = h[2], d = h[3], e = h[4];
	for (unsigned i = 0; i < 80; i++) {
		uint32_t f, k;
		if (i < 20)      { f = (b & c) | (~b & d);          k = 0x5A827999; }
		else if (i < 40) { f = b ^ c ^ d;                   k = 0x6ED9EBA1; }
		else if (i < 60) { f = (b & c) | (b & d) | (c & d); k = 0x8F1BBCDC; }
		else             { f = b ^ c ^ d;                   k = 0xCA62C1D6; }
		uint32_t t = rol(a, 5) + f + e + k + w[i];
		e = d; d = c; c = rol(b, 30); b = a; a = t;
	}
	h[0] += a; h[1] += b; h[2] += c; h[3] += d; h[4] += e;
}

void SHA1(const void *data, size_t size, uint8_t digest[20])
{
	uint32_t h[5] = { 0x67452301, 0xEFCDAB89, 0x98BADCFE, 0x10325476, 0xC3D2E1F0 };
	const uint8_t *p = data;
	size_t left = size;

	for (; left >= 64; p += 64, left -= 64)
		block(h, p);

	/* The rest, 0x80, zeros, and the length in bits (big-endian). */
	uint8_t tail[128] = {0};
	memcpy(tail, p, left);
	tail[left] = 0x80;
	unsigned n = left < 56 ? 64 : 128;
	uint64_t bits = (uint64_t)size * 8;
	for (unsigned i = 0; i < 8; i++)
		tail[n - 1 - i] = bits >> (i * 8);
	block(h, tail);
	if (n == 128)
		block(h, tail + 64);

	for (unsigned i = 0; i < 5; i++) {
		digest[i * 4]     = h[i] >> 24;
		digest[i * 4 + 1] = h[i] >> 16;
		digest[i * 4 + 2] = h[i] >> 8;
		digest[i * 4 + 3] = h[i];
	}
}

void SHA1Hex(const uint8_t digest[20], char *out)
{
	static const char hex[] = "0123456789abcdef";
	for (unsigned i = 0; i < 20; i++) {
		out[i * 2]     = hex[digest[i] >> 4];
		out[i * 2 + 1] = hex[digest[i] & 15];
	}
	out[40] = '\0';
}
