/* SPDX-License-Identifier: WTFPL */
/*
 * Copyright (c) 2026 SameBoy GC contributors.
 */

#ifndef SBGC_ROMFILE_H
#define SBGC_ROMFILE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* True for names the browser offers: .gb, .gbc, .sgb and .zip. */
bool RomFileIsRom(const char *name);

/* The buffer SameBoy needs for a ROM of size bytes: whole 16 KB banks,
 * rounded up to a power of two, 32 KB at least. */
size_t RomBufferSize(size_t size);

/* Reads a ROM (from inside a .zip, the first Game Boy ROM in it) into a
 * malloc'd buffer of RomBufferSize(*size) bytes, which EmuLoad hands to
 * SameBoy without copying. Returns NULL if it can't be read or isn't a ROM. */
uint8_t *RomFileLoad(const char *path, size_t *size);

#endif /* SBGC_ROMFILE_H */
