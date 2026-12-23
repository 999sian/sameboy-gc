/* SPDX-License-Identifier: WTFPL */
/*
 * SameBoy GC: SHA-1, for the ROM hash the game menu shows (speedrun
 * boards ask for the ROM's checksum; gbi-notes/10 §3.H).
 *
 * Copyright (c) 2026 SameBoy GC contributors.
 */

#ifndef SBGC_SHA1_H
#define SBGC_SHA1_H

#include <stddef.h>
#include <stdint.h>

void SHA1(const void *data, size_t size, uint8_t digest[20]);

/* The digest as 40 lowercase hex digits (out holds at least 41). */
void SHA1Hex(const uint8_t digest[20], char *out);

#endif /* SBGC_SHA1_H */
