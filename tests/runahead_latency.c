/* SPDX-License-Identifier: WTFPL */
/*
 * Host-side input-lag measurement of run-ahead with tests/lag/lag.gb, a ROM
 * that turns the screen black while A is held, two frames after reading it
 * (like many games).
 *
 * usage: runahead_latency <lag.gb> <dmg boot rom>
 *
 * Runs the frames the way emu.c does (real frame, then run-ahead's copy) and
 * counts the frames from the one whose input first has A held to the first
 * shown picture that is black, and the same for letting go, for run-ahead
 * off and 1..3. Fails unless the lag is 2, 1, 0, 0 frames.
 *
 * Copyright (c) 2026 SameBoy GC contributors.
 */

#include <stdio.h>
#include <stdlib.h>
#include "runahead.h"

static uint32_t pixels[256 * 224];
static uint8_t *boot;
static long boot_size;

static uint8_t *read_file(const char *path, long *size)
{
	FILE *f = fopen(path, "rb");
	if (!f) {
		perror(path);
		exit(2);
	}
	fseek(f, 0, SEEK_END);
	*size = ftell(f);
	rewind(f);
	uint8_t *buf = malloc(*size);
	if (!buf || fread(buf, 1, *size, f) != (size_t)*size)
		exit(2);
	fclose(f);
	return buf;
}

static uint32_t encode(GB_gameboy_t *gb, uint8_t r, uint8_t g, uint8_t b)
{
	(void)gb;
	return (uint32_t)r << 16 | g << 8 | b;
}

static void sample(GB_gameboy_t *gb, GB_sample_t *s)
{
	(void)gb;
	(void)s;
}

static void load_boot(GB_gameboy_t *gb, GB_boot_rom_t type)
{
	(void)type;
	GB_load_boot_rom_from_buffer(gb, boot, boot_size);
}

static void step(GB_gameboy_t *gb)
{
	GB_run_frame(gb);
}

#define PRESS   300
#define RELEASE 360
#define FRAMES  420

/* Returns the lag of the press and of the release in frames, -1 if never seen. */
static void measure(const uint8_t *rom, long rom_size, unsigned n, int *press_lag, int *release_lag)
{
	static GB_gameboy_t gb;
	GB_init(&gb, GB_MODEL_DMG_B);
	GB_set_boot_rom_load_callback(&gb, load_boot);
	GB_load_boot_rom_from_buffer(&gb, boot, boot_size);
	GB_load_rom_from_buffer(&gb, rom, rom_size);
	GB_set_pixels_output(&gb, pixels);
	GB_set_rgb_encode_callback(&gb, encode);
	GB_set_sample_rate(&gb, 48000);
	GB_apu_set_sample_callback(&gb, sample);
	GB_reset(&gb);
	RunaheadRestart(true);

	*press_lag = *release_lag = -1;
	for (int f = 0; f < FRAMES; f++) {
		GB_set_key_mask(&gb, f >= PRESS && f < RELEASE ? GB_KEY_A_MASK : 0);
		GB_set_rendering_disabled(&gb, n != 0);
		RunaheadRealFrame(&gb, step, n);
		RunaheadSpeculate(&gb, step, NULL);
		RunaheadDrawn(f, 1, 16742.7);

		bool black = pixels[80 + 72 * 160] == 0;
		if (f >= PRESS && f < RELEASE && black && *press_lag < 0)
			*press_lag = f - PRESS;
		if (f >= RELEASE && !black && *release_lag < 0)
			*release_lag = f - RELEASE;
	}
	GB_free(&gb);
}

int main(int argc, char **argv)
{
	if (argc < 3) {
		fprintf(stderr, "usage: %s lag.gb dmg_boot.bin\n", argv[0]);
		return 2;
	}
	long rom_size;
	uint8_t *rom = read_file(argv[1], &rom_size);
	boot = read_file(argv[2], &boot_size);

	static const int want[RUNAHEAD_MAX + 1] = { 2, 1, 0, 0 };
	int failures = 0;
	for (unsigned n = 0; n <= RUNAHEAD_MAX; n++) {
		int press, release;
		measure(rom, rom_size, n, &press, &release);
		bool ok = press == want[n] && release == want[n];
		printf("%s lag.gb run-ahead %u: press shown after %d frame(s), release after %d (want %d)\n",
			ok ? "ok  " : "FAIL", n, press, release, want[n]);
		failures += !ok;
	}
	RunaheadFree();
	free(rom);
	free(boot);
	return failures ? 1 : 0;
}
