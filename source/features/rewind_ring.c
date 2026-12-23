/* SPDX-License-Identifier: WTFPL */
/*
 * SameBoy GC: rewind history (see rewind_ring.h).
 *
 * A frame's delta is a list of records, each a header word (words skipped
 * since the end of the previous record << 16 | PACKED | number of words)
 * followed by the old values of those words. A packed record holds words
 * whose bytes are all 0-3 (the SGB's screen buffers, which change all over
 * in scrolling games), 2 bits a byte, 4 words to a word. Word positions
 * count through the image, which holds the parts one after another, each
 * padded to whole words, and then, with an SGB, one word that is 1 while
 * the SGB's effective_screen_buffer (the picture shown) equals its
 * screen_buffer (the picture the Game Boy just drew). That is always so
 * unless the SGB's mask freezes the picture, so the effective one is
 * compared and kept only while it differs.
 *
 * Copyright (c) 2026 SameBoy GC contributors.
 */

#include <stdlib.h>
#include <string.h>

#include "rewind_ring.h"
#include "snapshot.h"

typedef uint32_t __attribute__((may_alias)) word_t;

#define CHUNK_MIN   (256u << 10)
#define MAX_SKIP    0xFFFFu
#define MAX_RUN     0x7FFFu
#define PACKED      0x8000u
#define NO_SLOT     (-1)
#define SGB_SAME    SNAP_PARTS /* the extra word (see above) */

static rewind_ring_config_t cfg;
static bool active;

/* The image and its layout. */
static word_t *image;
static uint32_t image_words;
static uint32_t base[SNAP_PARTS + 1]; /* first word of each part, and of the SGB_SAME word */
static size_t part_size[SNAP_PARTS];
static size_t range_start[SNAP_STRUCT_RANGES], range_end[SNAP_STRUCT_RANGES];
static unsigned ranges;
static bool mbc_synced;            /* the image's cartridge RAM equals the Game Boy's */
static unsigned generation;

/* Where a frame's delta is built: big enough for any. */
static word_t *scratch;
static uint32_t chunk_words;

/* Chunks, oldest first (a circular queue). */
typedef struct {
	int slot;
	uint32_t used;   /* words */
	unsigned frames;
} chunk_t;
static chunk_t *chunks;
static unsigned chunk_cap, chunk_first, chunk_count;

/* Frame lengths in words, oldest first (a circular queue). */
static uint32_t *lens;
static unsigned frame_cap, frame_first, frame_count;
static uint64_t delta_words;

/* Main RAM chunks, by slot, or the store's free slots. */
#define RAM_SLOTS 1024
static word_t **ram_chunk;
static unsigned ram_chunks;
static unsigned char *slot_used;
static unsigned slots, slot_cap;

/* With a store: the work buffers, the slot each holds, and whether a put
 * from it may still be running. */
static word_t *work[2];
static int work_slot[2];
static bool work_putting[2];
static unsigned cur;

static bool store(void)
{
	return cfg.store_bytes != 0;
}

static uint32_t slot_offset(int slot)
{
	return (uint32_t)slot * chunk_words * 4;
}

static chunk_t *chunk_at(unsigned i)
{
	return &chunks[(chunk_first + i) % chunk_cap];
}

static chunk_t *newest(void)
{
	return chunk_at(chunk_count - 1);
}

static word_t *newest_data(void)
{
	return store() ? work[cur] : ram_chunk[newest()->slot];
}

/* ---- Slots ------------------------------------------------------------ */

static int slot_alloc(void)
{
	for (unsigned i = 0; i < slots; i++) {
		if (slot_used[i])
			continue;
		if (!store()) {
			size_t bytes = (size_t)chunk_words * 4;
			if (cfg.may_grow && !cfg.may_grow(bytes))
				return NO_SLOT;
			if (!(ram_chunk[i] = malloc(bytes)))
				return NO_SLOT;
			ram_chunks++;
		}
		slot_used[i] = 1;
		return (int)i;
	}
	return NO_SLOT;
}

static void slot_free(int slot)
{
	if (!store()) {
		free(ram_chunk[slot]);
		ram_chunk[slot] = NULL;
		ram_chunks--;
	}
	slot_used[slot] = 0;
}

static void wait_buf(unsigned b)
{
	if (work_putting[b]) {
		cfg.wait(b);
		work_putting[b] = false;
	}
}

/* ---- Chunks and frames ------------------------------------------------ */

static void drop_oldest_chunk(void)
{
	chunk_t *c = chunk_at(0);
	frame_first = (frame_first + c->frames) % frame_cap;
	frame_count -= c->frames;
	for (unsigned i = 0; i < c->frames; i++)
		delta_words -= lens[(frame_first + frame_cap - 1 - i) % frame_cap];
	if (store()) {
		/* A work buffer holding it no longer stands for it. */
		for (unsigned b = 0; b < 2; b++)
			if (work_slot[b] == c->slot)
				work_slot[b] = NO_SLOT;
	}
	slot_free(c->slot);
	chunk_first = (chunk_first + 1) % chunk_cap;
	chunk_count--;
}

static void drop_oldest_frame(void)
{
	chunk_t *c = chunk_at(0);
	delta_words -= lens[frame_first];
	frame_first = (frame_first + 1) % frame_cap;
	frame_count--;
	if (--c->frames == 0) {
		if (chunk_count > 1)
			drop_oldest_chunk();
		else
			c->used = 0;
	}
}

static void drop_all(void)
{
	while (chunk_count)
		drop_oldest_chunk();
	frame_first = frame_count = 0;
	delta_words = 0;
}

/* A new newest chunk. False if there is no room even after dropping the
 * history. */
static bool new_chunk(void)
{
	int slot = NO_SLOT;
	if (chunk_count < chunk_cap)
		slot = slot_alloc();
	while (slot == NO_SLOT && chunk_count) {
		drop_oldest_chunk();
		slot = slot_alloc();
	}
	if (slot == NO_SLOT)
		return false;

	if (store()) {
		if (chunk_count) {
			/* The full one goes to the store from its buffer while the
			 * other buffer fills. */
			chunk_t *full = newest();
			cfg.put(slot_offset(full->slot), work[cur], (full->used * 4 + 31) & ~31u, cur);
			work_putting[cur] = true;
			cur ^= 1;
		}
		wait_buf(cur);
		work_slot[cur] = slot;
	}
	chunks[(chunk_first + chunk_count) % chunk_cap] = (chunk_t){ slot, 0, 0 };
	chunk_count++;
	return true;
}

/* The newest chunk has no frames left: the one before becomes newest. */
static void drop_newest_chunk(void)
{
	chunk_t *c = newest();
	if (store() && work_slot[cur] == c->slot)
		work_slot[cur] = NO_SLOT;
	slot_free(c->slot);
	chunk_count--;
	if (!chunk_count || !store())
		return;

	chunk_t *prev = newest();
	if (work_slot[cur ^ 1] == prev->slot) {
		/* Still in the other buffer (it was just finished). */
		cur ^= 1;
		wait_buf(cur);
	} else {
		wait_buf(cur);
		cfg.get(slot_offset(prev->slot), work[cur], (prev->used * 4 + 31) & ~31u);
		work_slot[cur] = prev->slot;
	}
}

/* ---- Deltas ----------------------------------------------------------- */

static word_t *out;
static uint32_t last; /* image word just after the previous record */

static inline bool small(uint32_t w)
{
	return !(w & 0xFCFCFCFCu);
}

/* Four small words into one. */
static inline uint32_t pack4(const word_t *w)
{
	uint32_t p = 0;
	for (unsigned k = 0; k < 4; k++) {
		uint32_t x = w[k];
		p |= ((x & 3) | (x >> 6 & 0x0C) | (x >> 12 & 0x30) | (x >> 18 & 0xC0)) << (8 * k);
	}
	return p;
}

static inline void unpack4(uint32_t p, word_t *w)
{
	for (unsigned k = 0; k < 4; k++) {
		uint32_t b = p >> (8 * k) & 0xFF;
		w[k] = (b & 3) | (b >> 2 & 3) << 8 | (b >> 4 & 3) << 16 | (b >> 6) << 24;
	}
}

/* Records n words at image word `at` (old values from img) and takes over
 * the live ones. */
static void put_record(uint32_t at, word_t *img, const word_t *live, uint32_t n, bool packed)
{
	uint32_t skip = at - last;
	while (skip > MAX_SKIP) {
		*out++ = MAX_SKIP << 16;
		skip -= MAX_SKIP;
	}
	*out++ = skip << 16 | (packed ? PACKED : 0) | n;
	if (packed) {
		for (uint32_t i = 0; i < n; i += 4)
			*out++ = pack4(img + i);
	} else {
		memcpy(out, img, (size_t)n * 4);
		out += n;
	}
	memcpy(img, live, (size_t)n * 4);
	last = at + n;
}

/* A run of n changed words: packed where at least 4 small ones follow
 * each other, as they are otherwise. */
static void emit(word_t *img, const word_t *live, uint32_t at, uint32_t n)
{
	uint32_t i = 0, raw = 0;
	while (i < n) {
		if (!small(img[i])) {
			i++;
			continue;
		}
		uint32_t j = i + 1;
		while (j < n && small(img[j]))
			j++;
		if (j - i >= 4) {
			if (i > raw)
				put_record(at + raw, img + raw, live + raw, i - raw, false);
			uint32_t m = (j - i) & ~3u;
			put_record(at + i, img + i, live + i, m, true);
			i += m;
			raw = i;
		} else {
			i = j;
		}
	}
	if (n > raw)
		put_record(at + raw, img + raw, live + raw, n - raw, false);
}

/* Compares words [0, words) of a part (at image word `at`) with the live
 * Game Boy's, recording and taking over the ones that differ. */
static void diff_words(word_t *restrict img, const word_t *restrict live, uint32_t words, uint32_t at)
{
	uint32_t i = 0;
	for (;;) {
		/* Most of the state stays the same: skip it 8 words at a time.
		 * (Pointers and a block count: indices cost a quarter more.) */
		const word_t *a = img + i, *b = live + i;
		for (uint32_t blocks = (words - i) / 8; blocks; blocks--, a += 8, b += 8, i += 8)
			if ((a[0] ^ b[0]) | (a[1] ^ b[1]) | (a[2] ^ b[2]) | (a[3] ^ b[3]) |
			    (a[4] ^ b[4]) | (a[5] ^ b[5]) | (a[6] ^ b[6]) | (a[7] ^ b[7]))
				break;
		while (i < words && img[i] == live[i])
			i++;
		if (i >= words)
			return;
		uint32_t start = i;
		while (i < words && img[i] != live[i] && i - start < MAX_RUN)
			i++;
		emit(img + start, live + start, at + start, i - start);
	}
}

/* Bytes [from, to) of part p (from a multiple of 4). */
static void diff_bytes(unsigned p, const void *live, size_t from, size_t to)
{
	word_t *img = image + base[p] + from / 4;
	const uint8_t *l = (const uint8_t *)live + from;
	size_t size = to - from;
	diff_words(img, (const word_t *)l, size / 4, base[p] + from / 4);
	if (size & 3) {
		/* The last partial word; the image's padding stays 0. */
		word_t tail = 0;
		memcpy(&tail, l + (size & ~(size_t)3), size & 3);
		diff_words(img + size / 4, &tail, 1, base[p] + (to & ~(size_t)3) / 4);
	}
}

static void diff_part(unsigned p, const void *live, size_t size)
{
	diff_bytes(p, live, 0, size);
}

/* Whether the SGB's two screens are equal. Neither starts on a whole word,
 * so newlib's memcmp would go a byte at a time; the Gekko (and x86) can
 * read words from anywhere. */
static bool same_screens(const GB_sgb_t *sgb)
{
	typedef uint32_t __attribute__((may_alias, aligned(1))) loose_t;
	const loose_t *a = (const loose_t *)sgb->effective_screen_buffer;
	const loose_t *b = (const loose_t *)sgb->screen_buffer;
	_Static_assert(sizeof sgb->screen_buffer % 32 == 0, "whole blocks");
	_Static_assert(sizeof sgb->screen_buffer == sizeof sgb->effective_screen_buffer, "same size");
	for (unsigned n = sizeof sgb->screen_buffer / 32; n; n--, a += 8, b += 8)
		if ((a[0] ^ b[0]) | (a[1] ^ b[1]) | (a[2] ^ b[2]) | (a[3] ^ b[3]) |
		    (a[4] ^ b[4]) | (a[5] ^ b[5]) | (a[6] ^ b[6]) | (a[7] ^ b[7]))
			return false;
	return true;
}

/* The SGB's data, but its effective_screen_buffer only while it isn't the
 * same as screen_buffer. */
static void diff_sgb(const GB_sgb_t *sgb)
{
	size_t eff = offsetof(GB_sgb_t, effective_screen_buffer);
	size_t eff_end = eff + sizeof sgb->effective_screen_buffer;
	size_t from = (eff + 3) & ~(size_t)3, to = eff_end & ~(size_t)3; /* whole words inside it */
	word_t same = same_screens(sgb);
	diff_bytes(SNAP_SGB, sgb, 0, from);
	if (!same)
		diff_bytes(SNAP_SGB, sgb, from, to);
	diff_bytes(SNAP_SGB, sgb, to, sizeof *sgb);
	diff_words(image + base[SGB_SAME], &same, 1, base[SGB_SAME]);
}

static void undo(const word_t *rec, uint32_t words)
{
	const word_t *end = rec + words;
	uint32_t at = 0;
	while (rec < end) {
		uint32_t h = *rec++;
		uint32_t n = h & MAX_RUN;
		at += h >> 16;
		if (h & PACKED) {
			for (uint32_t i = 0; i < n; i += 4)
				unpack4(*rec++, image + at + i);
		} else {
			memcpy(image + at, rec, (size_t)n * 4);
			rec += n;
		}
		at += n;
	}
}

/* ---- The image -------------------------------------------------------- */

static void layout(const GB_gameboy_t *gb, snapshot_part_t parts[SNAP_PARTS])
{
	SnapshotParts(gb, parts);
	uint32_t at = 0;
	for (unsigned p = 0; p < SNAP_PARTS; p++) {
		base[p] = at;
		part_size[p] = parts[p].size;
		at += (parts[p].size + 3) / 4;
	}
	base[SGB_SAME] = at;
	image_words = at + (gb->sgb != NULL);
}

static bool same_layout(const snapshot_part_t parts[SNAP_PARTS])
{
	for (unsigned p = 0; p < SNAP_PARTS; p++)
		if (parts[p].size != part_size[p])
			return false;
	return true;
}

static void take_image(const snapshot_part_t parts[SNAP_PARTS])
{
	memset(image, 0, (size_t)image_words * 4);
	for (unsigned p = 0; p < SNAP_PARTS; p++)
		if (parts[p].size)
			memcpy(image + base[p], parts[p].data, parts[p].size);
	if (parts[SNAP_SGB].size) {
		image[base[SGB_SAME]] = same_screens(parts[SNAP_SGB].data);
	}
	mbc_synced = true;
	generation = SnapshotGeneration();
}

/* The largest delta: every word, a header per MAX_RUN words and per
 * MAX_SKIP skipped, and the headers of the parts' and ranges' ends.
 * (Packing a run never makes it longer.) */
static uint32_t worst_words(void)
{
	return image_words + image_words / MAX_RUN + image_words / MAX_SKIP + 64;
}

static void free_buffers(void)
{
	if (store()) {
		wait_buf(0);
		wait_buf(1);
	}
	free(image);
	free(scratch);
	free(work[0]);
	free(work[1]);
	image = scratch = work[0] = work[1] = NULL;
}

/* Image and scratch for gb's layout; chunks big enough for its deltas. */
static bool alloc_image(const GB_gameboy_t *gb)
{
	snapshot_part_t parts[SNAP_PARTS];
	layout(gb, parts);
	free_buffers();
	/* Worst case: every word, a header per record, the skip fillers. */
	uint32_t worst = worst_words();
	chunk_words = CHUNK_MIN / 4;
	while (chunk_words < worst)
		chunk_words += (32u << 10) / 4;
	slots = store() ? cfg.store_bytes / (chunk_words * 4) : RAM_SLOTS;
	if (slots > slot_cap)
		slots = slot_cap;
	image = malloc((size_t)image_words * 4);
	scratch = malloc((size_t)worst * 4);
	if (store()) {
		work[0] = aligned_alloc(32, (size_t)chunk_words * 4);
		work[1] = aligned_alloc(32, (size_t)chunk_words * 4);
	}
	if (!image || !scratch || slots < 2 || (store() && (!work[0] || !work[1]))) {
		free_buffers();
		return false;
	}
	work_slot[0] = work_slot[1] = NO_SLOT;
	work_putting[0] = work_putting[1] = false;
	cur = 0;
	take_image(parts);
	return true;
}

/* ---- Interface -------------------------------------------------------- */

void RewindRingStop(void)
{
	if (!active)
		return;
	drop_all();
	free_buffers();
	free(chunks);
	free(lens);
	free(ram_chunk);
	free(slot_used);
	chunks = NULL;
	lens = NULL;
	ram_chunk = NULL;
	slot_used = NULL;
	active = false;
}

bool RewindRingStart(const GB_gameboy_t *gb, const rewind_ring_config_t *config)
{
	RewindRingStop();
	cfg = *config;
	if (!cfg.max_frames)
		return false;

	frame_cap = cfg.max_frames;
	/* Main RAM: as many chunks as it takes. A store: as many as fit. */
	slot_cap = store() ? cfg.store_bytes / CHUNK_MIN : RAM_SLOTS;
	chunk_cap = slot_cap;
	chunks = calloc(chunk_cap, sizeof *chunks);
	lens = calloc(frame_cap, sizeof *lens);
	ram_chunk = calloc(slot_cap, sizeof *ram_chunk);
	slot_used = calloc(slot_cap, 1);
	chunk_first = chunk_count = frame_first = frame_count = 0;
	ram_chunks = 0;
	delta_words = 0;
	active = true;
	if (!chunks || !lens || !ram_chunk || !slot_used || !alloc_image(gb)) {
		RewindRingStop();
		return false;
	}
	return true;
}

bool RewindRingActive(void)
{
	return active;
}

void RewindRingRecord(const GB_gameboy_t *gb)
{
	if (!active)
		return;
	snapshot_part_t parts[SNAP_PARTS];
	SnapshotParts(gb, parts);
	if (!same_layout(parts)) {
		/* Another model (a loaded state): a new history. */
		drop_all();
		if (!alloc_image(gb))
			RewindRingStop();
		return;
	}

	out = scratch;
	last = 0;
	ranges = SnapshotStructRanges(gb, range_start, range_end);
	const uint8_t *g = (const uint8_t *)gb;
	for (unsigned r = 0; r < ranges; r++)
		diff_words(image + range_start[r] / 4, (const word_t *)(g + range_start[r]),
		           (range_end[r] - range_start[r]) / 4, base[SNAP_STRUCT] + range_start[r] / 4);
	diff_part(SNAP_RAM, parts[SNAP_RAM].data, parts[SNAP_RAM].size);
	diff_part(SNAP_VRAM, parts[SNAP_VRAM].data, parts[SNAP_VRAM].size);
	/* Cartridge RAM only after a write (battery_dirty stays set until the
	 * frontend's battery tick, which comes after the frames of a draw). */
	if (parts[SNAP_MBC_RAM].size &&
	    (!mbc_synced || gb->battery_dirty || generation != SnapshotGeneration()))
		diff_part(SNAP_MBC_RAM, parts[SNAP_MBC_RAM].data, parts[SNAP_MBC_RAM].size);
	mbc_synced = true;
	generation = SnapshotGeneration();
	if (parts[SNAP_SGB].size)
		diff_sgb(parts[SNAP_SGB].data);

	uint32_t n = out - scratch;
	if (!n)
		return; /* no frame ran */

	if (frame_count == frame_cap)
		drop_oldest_frame();
	if ((!chunk_count || newest()->used + n > chunk_words) && !new_chunk()) {
		/* No memory for even one chunk: nothing to step back to. */
		drop_all();
		return;
	}
	chunk_t *c = newest();
	memcpy(newest_data() + c->used, scratch, (size_t)n * 4);
	c->used += n;
	c->frames++;
	lens[(frame_first + frame_count) % frame_cap] = n;
	frame_count++;
	delta_words += n;
}

bool RewindRingPop(void)
{
	if (!active || !frame_count)
		return false;
	unsigned at = (frame_first + frame_count - 1) % frame_cap;
	uint32_t n = lens[at];
	chunk_t *c = newest();
	undo(newest_data() + c->used - n, n);
	c->used -= n;
	frame_count--;
	delta_words -= n;
	if (--c->frames == 0)
		drop_newest_chunk();
	return true;
}

void RewindRingRestore(GB_gameboy_t *gb)
{
	if (!active)
		return;
	const void *saved[SNAP_PARTS];
	for (unsigned p = 0; p < SNAP_PARTS; p++)
		saved[p] = image + base[p];
	SnapshotRestore(gb, saved);
	if (gb->sgb && image[base[SGB_SAME]])
		memcpy(gb->sgb->effective_screen_buffer, gb->sgb->screen_buffer, sizeof gb->sgb->screen_buffer);
	/* The image and the Game Boy are the same again, cartridge RAM too. */
	mbc_synced = true;
	generation = SnapshotGeneration();
}

unsigned RewindRingFrames(void)
{
	return frame_count;
}

size_t RewindRingImageBytes(void)
{
	return active ? (size_t)image_words * 4 : 0;
}

size_t RewindRingRamBytes(void)
{
	if (!active)
		return 0;
	size_t chunk = (size_t)chunk_words * 4;
	size_t worst = worst_words();
	return (size_t)image_words * 4 + worst * 4 + (store() ? 2 * chunk : ram_chunks * chunk) +
	       frame_cap * sizeof *lens;
}

size_t RewindRingLastDeltaBytes(void)
{
	return frame_count ? (size_t)lens[(frame_first + frame_count - 1) % frame_cap] * 4 : 0;
}

size_t RewindRingChunkBytes(void)
{
	return (size_t)chunk_words * 4;
}

uint64_t RewindRingDeltaBytes(void)
{
	return delta_words * 4;
}

bool RewindRingShrink(void)
{
	if (!active || store() || chunk_count < 2)
		return false;
	drop_oldest_chunk();
	return true;
}
