/* SPDX-License-Identifier: WTFPL */
/* Host test: a ROM is read once into a buffer big enough for SameBoy and
 * handed over, so an 8 MB ROM needs 8 MB, not 16 (Zelda Oracles Combined
 * failed to load on the GameCube's 24 MB). Built with ASan: reading past
 * a buffer, freeing it twice or leaking it fails the test. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <Core/gb.h>
#include "romfile.h"
#include "storage.h"

/* romfile.c reads ZIPs through storage.c, which needs libogc. */
uint8_t *StorageReadFile(const char *path, size_t *size, size_t max_size)
{
	FILE *f = fopen(path, "rb");
	if (!f)
		return NULL;
	fseek(f, 0, SEEK_END);
	long n = ftell(f);
	rewind(f);
	uint8_t *data = n > 0 && (size_t)n <= max_size ? malloc(n) : NULL;
	if (data && fread(data, 1, n, f) != (size_t)n) {
		free(data);
		data = NULL;
	}
	if (data)
		*size = n;
	fclose(f);
	return data;
}

static int failures;
#define CHECK(c) do { if (!(c)) { printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); failures++; } } while (0)

static void write_file(const char *path, size_t size)
{
	FILE *f = fopen(path, "wb");
	for (size_t i = 0; i < size; i++) /* header 0x147-0x149 zero: plain ROM */
		fputc(i >= 0x147 && i <= 0x149 ? 0 : (int)(i * 7 & 0x7F), f);
	fclose(f);
}

int main(void)
{
	/* SameBoy's rounding: whole 16 KB banks, then a power of two, 32 KB at least. */
	CHECK(RomBufferSize(0x150) == 0x8000);
	CHECK(RomBufferSize(0x8000) == 0x8000);
	CHECK(RomBufferSize(0x8001) == 0x10000);
	CHECK(RomBufferSize(0xC000) == 0x10000);
	CHECK(RomBufferSize(3u << 20) == 4u << 20);
	CHECK(RomBufferSize(8u << 20) == 8u << 20);

	/* The buffer RomFileLoad returns has room for the padding. */
	char path[] = "/tmp/romload_testXXXXXX";
	int fd = mkstemp(path);
	close(fd);
	write_file(path, 0x9000);
	size_t size = 0;
	uint8_t *rom = RomFileLoad(path, &size);
	CHECK(rom && size == 0x9000);
	if (rom) {
		rom[RomBufferSize(size) - 1] = 0x42; /* ASan: out of bounds if too small */
		CHECK(rom[0x8FFF] == (0x8FFF * 7 & 0x7F));
	}

	/* SameBoy keeps the buffer itself and pads it with 0xFF. */
	static GB_gameboy_t gb;
	GB_init(&gb, GB_MODEL_CGB_E);
	if (rom) {
		GB_load_rom_from_owned_buffer(&gb, rom, size, RomBufferSize(size));
		CHECK(gb.rom == rom);
		CHECK(gb.rom_size == 0x10000);
		CHECK(gb.rom[0x8FFF] == (0x8FFF * 7 & 0x7F));
		CHECK(gb.rom[0x9000] == 0xFF && gb.rom[0xFFFF] == 0xFF);
	}

	/* Too small a buffer: SameBoy copies it and frees ours. */
	uint8_t *small = malloc(0x9000);
	memset(small, 0x11, 0x9000);
	GB_load_rom_from_owned_buffer(&gb, small, 0x9000, 0x9000);
	CHECK(gb.rom != small && gb.rom_size == 0x10000);
	CHECK(gb.rom[0] == 0x11 && gb.rom[0x9000] == 0xFF);
	GB_free(&gb); /* frees the ROM: LeakSanitizer reports anything left */

	unlink(path);
	if (failures)
		return 1;
	printf("romload: all checks passed\n");
	return 0;
}
