/* SPDX-License-Identifier: WTFPL */
/*
 * Host-side exactness test of rewind (source/features/rewind_ring.c and
 * source/snapshot.c), with the real SameBoy core built as for the GameCube
 * (see Makefile).
 *
 * usage: rewind_test <rom> <boot rom> <model hex> <frames> [ram|store] [sync]
 *
 * First a plain run, hashing each frame's picture and sound, with scripted
 * input. Then the same frames with rewind recording every frame and, now
 * and then, rewinding: either straight back some frames, or the way
 * features.c rewinds while the button is held (back two, run one, over and
 * over). Every frame run, before or after a rewind, must hash the same as
 * the plain run's frame at that point of the timeline. Run-ahead (N = 1,
 * with the right input) runs alongside, suspended while rewinding, and its
 * picture must match too. With "store" the history goes through a backing
 * store that, like ARAM, finishes copies later. With "sync" the real-time
 * clock follows the host clock, which is a function of the timeline here
 * (otherwise it counts emulated time).
 *
 * SameBoy's random generator is off: it is global, not part of a Game
 * Boy's state, so what it feeds (the noise in the SGB's intro sound and
 * the Game Boy Camera's sensor noise) can't be taken back. With it on, the
 * SGB's intro sound differs after a rewind into it, and nothing else does.
 * Environment: RANDOM=1 turns it on, NOAHEAD=1 leaves run-ahead out, and
 * DEBUG=1 lists the rewinds and the first frames that differ.
 *
 * Copyright (c) 2026 SameBoy GC contributors.
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <Core/gb.h>
#include "runahead.h"
#include "snapshot.h"
#include "features/rewind_ring.h"

void GB_random_seed(uint64_t seed);
void GB_random_set_enabled(bool enable);

/* The host clock, from the frame of the timeline being run. */
static int clock_frame;
time_t time(time_t *t)
{
	time_t now = 1700000000 + clock_frame / 60;
	if (t)
		*t = now;
	return now;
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

/* As runahead_test.c: Start and A to leave title screens, then random keys
 * that change every 4 frames. */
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

static bool sync_rtc;

static void setup(GB_gameboy_t *gb, unsigned model, const uint8_t *rom, long rom_size)
{
	GB_random_seed(0x5EED1234ABCDULL);
	GB_random_set_enabled(getenv("RANDOM") != NULL);
	clock_frame = 0;
	GB_init(gb, model);
	GB_set_boot_rom_load_callback(gb, load_boot);
	GB_load_boot_rom_from_buffer(gb, boot, boot_size);
	GB_load_rom_from_buffer(gb, rom, rom_size);
	GB_set_pixels_output(gb, pixels);
	GB_set_rgb_encode_callback(gb, encode);
	GB_set_sample_rate(gb, 48000);
	GB_apu_set_sample_callback(gb, sample);
	GB_reset(gb);
	GB_set_rtc_mode(gb, sync_rtc ? GB_RTC_MODE_SYNC_TO_HOST : GB_RTC_MODE_ACCURATE);
}

static uint32_t hash_picture(GB_gameboy_t *gb)
{
	uint32_t h = HS_SEED;
	unsigned n = GB_get_screen_width(gb) * GB_get_screen_height(gb);
	for (unsigned i = 0; i < n; i++)
		h = mix(h, pixels[i]);
	return h;
}

/* ---- A backing store that, like ARAM DMA, finishes puts later --------- */

#define STORE_BYTES (6u << 20)
static uint8_t *store_mem;
static struct {
	bool pending;
	uint32_t offset, len;
	const void *data;
	uint8_t *copy; /* what the buffer held when put was called */
} put_req[2];
static unsigned n_puts, n_gets;

static void finish_put(unsigned buf)
{
	if (!put_req[buf].pending)
		return;
	/* The buffer mustn't have changed since the put. */
	if (memcmp(put_req[buf].copy, put_req[buf].data, put_req[buf].len)) {
		printf("FAIL: a work buffer changed while its put was running\n");
		exit(1);
	}
	memcpy(store_mem + put_req[buf].offset, put_req[buf].data, put_req[buf].len);
	put_req[buf].pending = false;
}

static void store_put(uint32_t offset, const void *data, uint32_t len, unsigned buf)
{
	if (put_req[buf].pending || (offset | len | (uintptr_t)data) & 31 || offset + len > STORE_BYTES) {
		printf("FAIL: bad put (%u, %u, %u)\n", offset, len, put_req[buf].pending);
		exit(1);
	}
	put_req[buf] = (typeof(put_req[0])){ true, offset, len, data, realloc(put_req[buf].copy, len) };
	memcpy(put_req[buf].copy, data, len);
	n_puts++;
}

static void store_wait(unsigned buf)
{
	finish_put(buf);
}

static void store_get(uint32_t offset, void *data, uint32_t len)
{
	if ((offset | len | (uintptr_t)data) & 31 || offset + len > STORE_BYTES) {
		printf("FAIL: bad get\n");
		exit(1);
	}
	/* ARQ serves requests in order: earlier puts land first. */
	finish_put(0);
	finish_put(1);
	memcpy(data, store_mem + offset, len);
	n_gets++;
}

/* ---- The test ---------------------------------------------------------- */

static int failures;
static uint32_t *ref_video, *ref_audio;
static unsigned *ref_samples;

static GB_gameboy_t gb;
static int pos; /* frames run on the timeline: gb is in the state after frame pos - 1 */
static int bad_frames, first_bad = -1, frames_run, ahead_checked, ahead_bad;
static int sram_frames;
static double record_s;
static size_t max_delta, deltas;
static uint64_t delta_sum;

static double now(void)
{
	struct timespec ts;
	clock_gettime(CLOCK_MONOTONIC, &ts);
	return ts.tv_sec + ts.tv_nsec / 1e9;
}

static void step(GB_gameboy_t *g)
{
	GB_run_frame(g);
}

static void oracle_input(GB_gameboy_t *copy, unsigned i)
{
	GB_set_key_mask(copy, script(pos + i));
}

/* Runs timeline frame pos, checks it and records it. */
static void run_frame(bool ahead)
{
	clock_frame = pos;
	GB_set_key_mask(&gb, script(pos));
	h_audio = HS_SEED;
	samples = 0;
	RunaheadRealFrame(&gb, step, ahead ? 1 : 0);
	if (hash_picture(&gb) != ref_video[pos] || h_audio != ref_audio[pos] || samples != ref_samples[pos]) {
		if (bad_frames++ == 0)
			first_bad = pos;
		if (getenv("DEBUG") && bad_frames < 20)
			printf("  frame %d differs:%s%s%s\n", pos, hash_picture(&gb) != ref_video[pos] ? " picture" : "",
			       h_audio != ref_audio[pos] ? " sound" : "", samples != ref_samples[pos] ? " sample count" : "");
	}
	frames_run++;

	unsigned held = RewindRingFrames();
	double t = now();
	RewindRingRecord(&gb);
	record_s += now() - t;
	if (RewindRingFrames() > held || held == 1800) {
		size_t d = RewindRingLastDeltaBytes();
		deltas++;
		delta_sum += d;
		if (d > max_delta)
			max_delta = d;
	}
	pos++;

	if (GB_get_battery_dirty(&gb)) {
		sram_frames++;
		GB_clear_battery_dirty(&gb);
	}

	if (ahead) {
		clock_frame = pos;
		if (RunaheadSpeculate(&gb, step, oracle_input)) {
			ahead_checked++;
			if (hash_picture(&gb) != ref_video[pos])
				ahead_bad++;
		}
		RunaheadDrawn(pos, 1, 16742.7);
	}
}

static void rewind_frames(int n)
{
	for (int i = 0; i < n; i++) {
		if (!RewindRingPop())
			break;
		pos--;
	}
	RewindRingRestore(&gb);
}

/* Steps a pseudo-random generator for the schedule. */
static uint32_t rng = 12345;
static uint32_t next_rand(void)
{
	rng = rng * 1103515245u + 12345u;
	return rng >> 8;
}

int main(int argc, char **argv)
{
	if (argc < 5) {
		fprintf(stderr, "usage: %s rom bootrom model-hex frames [ram|store] [sync]\n", argv[0]);
		return 2;
	}
	long rom_size;
	uint8_t *rom = read_file(argv[1], &rom_size);
	boot = read_file(argv[2], &boot_size);
	unsigned model = strtoul(argv[3], NULL, 16);
	int frames = atoi(argv[4]);
	bool use_store = argc > 5 && !strcmp(argv[5], "store");
	sync_rtc = argc > 6 && !strcmp(argv[6], "sync");
	const char *slash = strrchr(argv[1], '/');
	char name[96];
	snprintf(name, sizeof name, "%s (model %03x%s%s)", slash ? slash + 1 : argv[1], model,
	         use_store ? ", store" : "", sync_rtc ? ", host clock" : "");

	/* One more frame, for run-ahead's look at the last. */
	ref_video = malloc((frames + 1) * sizeof *ref_video);
	ref_audio = malloc((frames + 1) * sizeof *ref_audio);
	ref_samples = malloc((frames + 1) * sizeof *ref_samples);
	setup(&gb, model, rom, rom_size);
	for (int f = 0; f <= frames; f++) {
		clock_frame = f;
		GB_set_key_mask(&gb, script(f));
		h_audio = HS_SEED;
		samples = 0;
		GB_run_frame(&gb);
		ref_audio[f] = h_audio;
		ref_samples[f] = samples;
		ref_video[f] = hash_picture(&gb);
	}
	GB_free(&gb);

	setup(&gb, model, rom, rom_size);
	RunaheadRestart(true);
	SnapshotChanged();
	rewind_ring_config_t cfg = { .max_frames = 1800 };
	if (use_store) {
		store_mem = calloc(1, STORE_BYTES);
		cfg.store_bytes = STORE_BYTES;
		cfg.put = store_put;
		cfg.wait = store_wait;
		cfg.get = store_get;
	}
	if (!RewindRingStart(&gb, &cfg)) {
		printf("FAIL %s: couldn't start the history\n", name);
		return 1;
	}

	int rewinds = 0, held_rewinds = 0, rewound = 0, max_back = 0;
	while (pos < frames) {
		uint32_t r = next_rand();
		if (pos > 120 && r % 797 == 0) {
			/* Straight back: mostly a little, now and then the whole 30 s
			 * history (more than it holds, at times). */
			int n = 1 + (int)(next_rand() % (r % 7 == 0 ? 1900 : 120));
			int before = pos;
			if (getenv("DEBUG"))
				printf("  rewind %d at %d\n", n, pos);
			RunaheadSuspend(true);
			rewind_frames(n);
			RunaheadSuspend(false);
			rewinds++;
			rewound += before - pos;
			if (before - pos > max_back)
				max_back = before - pos;
		} else if (pos > 120 && r % 887 == 0) {
			/* Held: back two, run one, for up to 300 draws. */
			int draws = 1 + (int)(next_rand() % 300);
			if (getenv("DEBUG"))
				printf("  held rewind %d draws at %d\n", draws, pos);
			RunaheadSuspend(true);
			for (int d = 0; d < draws && RewindRingFrames(); d++) {
				int was = pos;
				for (int i = 0; i < 2; i++)
					if (RewindRingPop())
						pos--;
				if (pos != was) {
					RewindRingRestore(&gb);
					run_frame(false);
				}
			}
			RunaheadSuspend(false);
			held_rewinds++;
		} else {
			run_frame(!getenv("NOAHEAD"));
		}
	}
	GB_free(&gb);

	bool ok = !bad_frames && !ahead_bad;
	printf("%s %-44s %d frames run (%d+%d rewinds, %d frames back, at most %d): %d differ%s",
	       ok ? "ok  " : "FAIL", name, frames_run, rewinds, held_rewinds, rewound, max_back, bad_frames,
	       ahead_bad ? ", run-ahead pictures differ" : "");
	if (first_bad >= 0)
		printf(", first at frame %d", first_bad);
	printf(" (%d frames wrote cartridge RAM)\n", sram_frames);
	printf("     image %zu bytes, chunk %zu; delta per frame %.0f bytes on average, %zu at most; "
	       "%.1f MB for 30 s; record %.1f us (host)%s\n",
	       RewindRingImageBytes(), RewindRingChunkBytes(), deltas ? (double)delta_sum / deltas : 0.0,
	       max_delta, deltas ? (double)delta_sum / deltas * 1800 / 1048576 : 0.0,
	       record_s / frames_run * 1e6, use_store ? "" : "");
	if (use_store)
		printf("     store: %u puts, %u gets\n", n_puts, n_gets);
	if (!ok)
		failures++;

	RewindRingStop();
	RunaheadFree();
	free(store_mem);
	free(put_req[0].copy);
	free(put_req[1].copy);
	free(ref_video);
	free(ref_audio);
	free(ref_samples);
	free(rom);
	free(boot);
	return failures ? 1 : 0;
}
