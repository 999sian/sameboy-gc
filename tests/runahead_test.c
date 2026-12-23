/* SPDX-License-Identifier: WTFPL */
/*
 * Host-side exactness test of run-ahead (source/runahead.c), with the real
 * SameBoy core built as for the GameCube (see the Makefile).
 *
 * usage: runahead_test <rom> <boot rom> <model hex> <frames> [N]
 *
 * First a plain reference run: every frame drawn, scripted input, a hash of
 * each frame's picture and of its audio samples. Then, for N = 1..max N, two
 * run-ahead runs (or just N) the way emu.c does it (real frame with the picture off for
 * non-SGB models, then N speculative frames on the copy):
 *
 *   oracle:   the copy is given the inputs the future really has. Every
 *             shown frame must equal reference frame f + N, and every real
 *             frame's audio must equal the reference's: the snapshot misses
 *             nothing.
 *   constant: the copy keeps the current input, as on the console. The audio
 *             must still match on every frame (it only comes from the real
 *             Game Boy), and the shown frame must equal reference frame f + N
 *             whenever the input does not change over frames f..f+N.
 *
 * It also times the snapshot against SameBoy's save and load state.
 *
 * Copyright (c) 2026 SameBoy GC contributors.
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <Core/gb.h>
#include "runahead.h"

void GB_random_seed(uint64_t seed);

/* Deterministic wall clock: SameBoy reads time() for the RTC. */
time_t time(time_t *t)
{
	if (t)
		*t = 1700000000;
	return 1700000000;
}

#define HS_SEED 0x811C9DC5u
static uint32_t mix(uint32_t h, uint32_t w)
{
	h = (h ^ w) * 0x01000193u;
	return h ^ (h >> 15);
}

static uint32_t pixels[256 * 224];
static uint8_t *boot;
static long boot_size;
static uint32_t h_audio;
static unsigned samples;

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
	if (!buf || fread(buf, 1, *size, f) != (size_t)*size) {
		fprintf(stderr, "%s: read error\n", path);
		exit(2);
	}
	fclose(f);
	return buf;
}

static uint32_t encode(GB_gameboy_t *gb, uint8_t r, uint8_t g, uint8_t b)
{
	(void)gb;
	return (uint32_t)r << 24 | g << 16 | b << 8 | 0xFF;
}

static void sample(GB_gameboy_t *gb, GB_sample_t *s)
{
	(void)gb;
	h_audio = mix(h_audio, (uint32_t)(uint16_t)s->left << 16 | (uint16_t)s->right);
	samples++;
}

static void load_boot(GB_gameboy_t *gb, GB_boot_rom_t type)
{
	(void)type;
	GB_load_boot_rom_from_buffer(gb, boot, boot_size);
}

/* Frames 0..599 tap Start and A to leave title screens; then random keys
 * that change every 4 frames (as the accuracy harness's script). */
static unsigned script(int f)
{
	if (f < 600)
		return ((f % 60) < 5 ? GB_KEY_START_MASK : 0) | ((f % 37) < 3 ? GB_KEY_A_MASK : 0);
	uint32_t x = (uint32_t)(f / 4) * 2654435761u;
	x ^= x >> 13;
	x *= 0x5bd1e995u;
	x ^= x >> 15;
	unsigned mask = 0;
	for (int k = 0; k < 8; k++) {
		int down = ((x >> (k * 4)) & 3) == 0;
		if (k == GB_KEY_START || k == GB_KEY_SELECT)
			down = ((x >> (k * 4)) & 15) == 0;
		if (down)
			mask |= 1u << k;
	}
	return mask;
}

static void setup(GB_gameboy_t *gb, unsigned model, const uint8_t *rom, long rom_size)
{
	GB_random_seed(0x5EED1234ABCDULL);
	GB_init(gb, model);
	GB_set_boot_rom_load_callback(gb, load_boot);
	GB_load_boot_rom_from_buffer(gb, boot, boot_size);
	GB_load_rom_from_buffer(gb, rom, rom_size);
	GB_set_pixels_output(gb, pixels);
	GB_set_rgb_encode_callback(gb, encode);
	GB_set_sample_rate(gb, 48000);
	GB_apu_set_sample_callback(gb, sample);
	GB_reset(gb);
	GB_set_rtc_mode(gb, GB_RTC_MODE_ACCURATE);
}

static uint32_t hash_picture(GB_gameboy_t *gb)
{
	uint32_t h = HS_SEED;
	unsigned n = GB_get_screen_width(gb) * GB_get_screen_height(gb);
	for (unsigned i = 0; i < n; i++)
		h = mix(h, pixels[i]);
	return h;
}

static void step(GB_gameboy_t *gb)
{
	GB_run_frame(gb);
}

static int oracle_frame;
static void oracle_input(GB_gameboy_t *copy, unsigned i)
{
	GB_set_key_mask(copy, script(oracle_frame + 1 + i));
}

static double now(void)
{
	struct timespec ts;
	clock_gettime(CLOCK_MONOTONIC, &ts);
	return ts.tv_sec + ts.tv_nsec / 1e9;
}

static int failures;

static void run(const char *name, unsigned model, const uint8_t *rom, long rom_size, int frames,
	unsigned n, bool oracle, const uint32_t *ref_video, const uint32_t *ref_audio,
	const unsigned *ref_samples)
{
	static GB_gameboy_t gb;
	setup(&gb, model, rom, rom_size);
	RunaheadRestart(true);

	int audio_bad = 0, video_bad = 0, compared = 0, first_bad = -1, sram_writes = 0;
	unsigned shown = 0;
	for (int f = 0; f < frames; f++) {
		GB_set_key_mask(&gb, script(f));
		/* As emu.c: the real frame's picture is off, except on SGB models
		 * (whose frozen-screen mask needs the real frame's picture). */
		GB_set_rendering_disabled(&gb, !GB_is_sgb(&gb));
		h_audio = HS_SEED;
		samples = 0;
		RunaheadRealFrame(&gb, step, n);
		/* As EmuBatteryTick, so the snapshot can skip the cartridge RAM. */
		if (GB_get_battery_dirty(&gb)) {
			sram_writes++;
			GB_clear_battery_dirty(&gb);
		}
		if (h_audio != ref_audio[f] || samples != ref_samples[f]) {
			if (audio_bad++ == 0 && first_bad < 0)
				first_bad = f;
		}

		oracle_frame = f;
		unsigned before = samples;
		if (RunaheadSpeculate(&gb, step, oracle ? oracle_input : NULL))
			shown++;
		RunaheadDrawn(f, 1, 16742.7);
		if (samples != before) {
			printf("FAIL %s N=%u: the copy made sound at frame %d\n", name, n, f);
			failures++;
		}

		bool comparable = oracle;
		if (!oracle) {
			comparable = true;
			for (unsigned i = 1; i <= n; i++)
				comparable &= script(f + i) == script(f);
		}
		if (comparable) {
			compared++;
			if (hash_picture(&gb) != ref_video[f + n]) {
				if (video_bad++ == 0 && first_bad < 0)
					first_bad = f;
			}
		}
	}
	GB_free(&gb);

	bool ok = !audio_bad && !video_bad && shown == (unsigned)frames;
	printf("%s %-28s N=%u %-8s audio %d/%d frames differ, pictures %d/%d differ%s",
		ok ? "ok  " : "FAIL", name, n, oracle ? "oracle" : "constant", audio_bad, frames,
		video_bad, compared, shown == (unsigned)frames ? "" : ", missing pictures");
	if (first_bad >= 0)
		printf(", first at frame %d", first_bad);
	printf(" (%d frames wrote cartridge RAM)\n", sram_writes);
	if (!ok)
		failures++;
}

static void time_snapshots(unsigned model, const uint8_t *rom, long rom_size)
{
	static GB_gameboy_t gb;
	setup(&gb, model, rom, rom_size);
	for (int f = 0; f < 900; f++) {
		GB_set_key_mask(&gb, script(f));
		GB_run_frame(&gb);
	}

	enum { REPS = 2000 };
	size_t size = GB_get_save_state_size(&gb);
	uint8_t *buf = malloc(size);

	double tf = now();
	for (int i = 0; i < REPS; i++) {
		RunaheadRestart(false); /* copies the cartridge RAM too */
		RunaheadSnapshot(&gb);
	}
	double t0 = now();
	for (int i = 0; i < REPS; i++)
		RunaheadSnapshot(&gb);
	double t1 = now();
	for (int i = 0; i < REPS; i++)
		GB_save_state_to_buffer(&gb, buf);
	double t2 = now();
	for (int i = 0; i < REPS; i++)
		GB_load_state_from_buffer(&gb, buf, size);
	double t3 = now();

	printf("     timing (host): snapshot %.1f us (%.1f with cartridge RAM); save state %.1f us + load state %.1f us (%zu bytes)\n",
		(t1 - t0) / REPS * 1e6, (t0 - tf) / REPS * 1e6, (t2 - t1) / REPS * 1e6, (t3 - t2) / REPS * 1e6, size);
	free(buf);
	GB_free(&gb);
}

int main(int argc, char **argv)
{
	if (argc < 5) {
		fprintf(stderr, "usage: %s rom bootrom model-hex frames [n]\n", argv[0]);
		return 2;
	}
	long rom_size;
	uint8_t *rom = read_file(argv[1], &rom_size);
	boot = read_file(argv[2], &boot_size);
	unsigned model = strtoul(argv[3], NULL, 16);
	int frames = atoi(argv[4]);
	unsigned min_n = argc > 5 ? (unsigned)atoi(argv[5]) : 1;
	unsigned max_n = argc > 5 ? min_n : RUNAHEAD_MAX;
	const char *slash = strrchr(argv[1], '/');
	char name[64];
	snprintf(name, sizeof name, "%s (model %03x)", slash ? slash + 1 : argv[1], model);

	/* The reference, with enough frames for the furthest look-ahead. */
	int total = frames + RUNAHEAD_MAX;
	uint32_t *ref_video = malloc(total * sizeof *ref_video);
	uint32_t *ref_audio = malloc(total * sizeof *ref_audio);
	unsigned *ref_samples = malloc(total * sizeof *ref_samples);
	static GB_gameboy_t gb;
	setup(&gb, model, rom, rom_size);
	for (int f = 0; f < total; f++) {
		GB_set_key_mask(&gb, script(f));
		h_audio = HS_SEED;
		samples = 0;
		GB_run_frame(&gb);
		ref_audio[f] = h_audio;
		ref_samples[f] = samples;
		ref_video[f] = hash_picture(&gb);
	}
	GB_free(&gb);

	for (unsigned n = min_n; n <= max_n; n++) {
		run(name, model, rom, rom_size, frames, n, true, ref_video, ref_audio, ref_samples);
		run(name, model, rom, rom_size, frames, n, false, ref_video, ref_audio, ref_samples);
	}
	if (min_n == 1)
		time_snapshots(model, rom, rom_size);

	RunaheadFree();
	free(ref_video);
	free(ref_audio);
	free(ref_samples);
	free(rom);
	free(boot);
	return failures ? 1 : 0;
}
