/* SPDX-License-Identifier: WTFPL */
/*
 * SameBoy GC: reads a ROM from storage, unpacking it from a .zip if needed.
 *
 * Only what ROM zips need: the first .gb/.gbc/.sgb entry, stored or
 * deflated, found through the central directory.
 *
 * Copyright (c) 2026 SameBoy GC contributors.
 */

#include <stdio.h>
#include <stdlib.h>
#include <sys/stat.h>
#include <string.h>
#include <strings.h>
#include <zlib.h>

#include "romfile.h"
#include "storage.h"

#define MAX_ROM_SIZE (8 * 1024 * 1024)
#define MAX_ZIP_SIZE (12 * 1024 * 1024)

static uint32_t le16(const uint8_t *p) { return p[0] | p[1] << 8; }
static uint32_t le32(const uint8_t *p) { return p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24; }

static bool ends_with(const char *name, size_t len, const char *ext)
{
	size_t n = strlen(ext);
	return len > n && !strncasecmp(name + len - n, ext, n);
}

size_t RomBufferSize(size_t size)
{
	size = (size + 0x3FFF) & ~(size_t)0x3FFF;
	size_t rounded = 0x8000;
	while (rounded < size)
		rounded <<= 1;
	return rounded;
}

/* As StorageReadFile, with room for SameBoy's padding. */
static uint8_t *read_padded(const char *path, size_t *size)
{
	FILE *f = fopen(path, "rb");
	if (!f)
		return NULL;
	uint8_t *data = NULL;
	struct stat st;
	if (fstat(fileno(f), &st) == 0 && st.st_size >= 0x150 && (size_t)st.st_size <= MAX_ROM_SIZE) {
		data = malloc(RomBufferSize(st.st_size));
		if (data && fread(data, 1, st.st_size, f) != (size_t)st.st_size) {
			free(data);
			data = NULL;
		}
		if (data)
			*size = st.st_size;
	}
	fclose(f);
	return data;
}

bool RomFileIsRom(const char *name)
{
	size_t len = strlen(name);
	return ends_with(name, len, ".gb") || ends_with(name, len, ".gbc") ||
		ends_with(name, len, ".sgb") || ends_with(name, len, ".zip");
}

static bool is_rom_entry(const char *name, size_t len)
{
	return ends_with(name, len, ".gb") || ends_with(name, len, ".gbc") || ends_with(name, len, ".sgb");
}

static uint8_t *unzip(const uint8_t *zip, size_t zip_size, size_t *out_size)
{
	/* End of central directory: the last "PK\5\6" within 64 KiB of the end. */
	if (zip_size < 22)
		return NULL;

	size_t eocd = zip_size - 22;
	size_t stop = zip_size > 22 + 0xFFFF ? zip_size - 22 - 0xFFFF : 0;
	while (le32(zip + eocd) != 0x06054B50) {
		if (eocd == stop)
			return NULL;
		eocd--;
	}

	unsigned entries = le16(zip + eocd + 10);
	size_t cd = le32(zip + eocd + 16);

	for (unsigned e = 0; e < entries; e++) {
		if (cd + 46 > zip_size || le32(zip + cd) != 0x02014B50)
			return NULL;

		unsigned method  = le16(zip + cd + 10);
		size_t csize     = le32(zip + cd + 20);
		size_t usize     = le32(zip + cd + 24);
		unsigned namelen = le16(zip + cd + 28);
		unsigned extra   = le16(zip + cd + 30);
		unsigned comment = le16(zip + cd + 32);
		size_t local     = le32(zip + cd + 42);
		const char *name = (const char *)zip + cd + 46;

		if (cd + 46 + namelen > zip_size)
			return NULL;
		cd += 46 + namelen + extra + comment;

		if (!is_rom_entry(name, namelen) || usize == 0 || usize > MAX_ROM_SIZE)
			continue;
		if (local + 30 > zip_size || le32(zip + local) != 0x04034B50)
			return NULL;

		size_t data = local + 30 + le16(zip + local + 26) + le16(zip + local + 28);
		if (data + csize > zip_size)
			return NULL;

		uint8_t *out = malloc(RomBufferSize(usize));
		if (!out)
			return NULL;

		if (method == 0 && csize == usize) {
			memcpy(out, zip + data, usize);
		} else if (method == 8) {
			z_stream zs = {0};
			zs.next_in = (Bytef *)(zip + data);
			zs.avail_in = csize;
			zs.next_out = out;
			zs.avail_out = usize;
			bool ok = inflateInit2(&zs, -MAX_WBITS) == Z_OK;
			ok = ok && inflate(&zs, Z_FINISH) == Z_STREAM_END && zs.total_out == usize;
			inflateEnd(&zs);
			if (!ok) {
				free(out);
				return NULL;
			}
		} else {
			free(out);
			return NULL;
		}

		*out_size = usize;
		return out;
	}

	return NULL;
}

uint8_t *RomFileLoad(const char *path, size_t *size)
{
	size_t len = strlen(path);

	if (ends_with(path, len, ".zip")) {
		size_t zip_size;
		uint8_t *zip = StorageReadFile(path, &zip_size, MAX_ZIP_SIZE);
		if (!zip)
			return NULL;
		uint8_t *rom = unzip(zip, zip_size, size);
		free(zip);
		return rom;
	}

	return read_padded(path, size);
}
