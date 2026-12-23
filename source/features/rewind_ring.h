/* SPDX-License-Identifier: WTFPL */
/*
 * SameBoy GC: rewind history (used by feat_rewind.c).
 *
 * The ring keeps one full copy of the Game Boy's state as of the last
 * recorded frame (the "image": its parts as snapshot.h lays them out, in
 * one buffer), and for each frame before it a backward delta: the 32-bit
 * words that frame changed, with their old values. Recording compares the
 * live Game Boy with the image word by word (cartridge RAM only after a
 * write), stores the words that differ and updates the image. Stepping
 * back writes the old values into the image; restoring copies the image
 * into the Game Boy. No key frames are needed: the newest state is always
 * whole, and dropping the oldest frames just shortens the history.
 *
 * Deltas are packed into chunks (at least 256 KiB, more than the largest
 * possible delta). Without a backing store the chunks are malloc'd in main
 * RAM. With one (ARAM on the GameCube), only the newest chunk is in main
 * RAM, in one of two work buffers: a full chunk goes to the store in the
 * background while the other buffer fills, and stepping back into an
 * older chunk fetches it.
 *
 * Free of libogc, so it can be tested on the host (tests/rewind_test.c).
 *
 * Copyright (c) 2026 SameBoy GC contributors.
 */

#ifndef SBGC_REWIND_RING_H
#define SBGC_REWIND_RING_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <Core/gb.h>

typedef struct {
	unsigned max_frames; /* history length */

	/* Main RAM chunks: may another one of `bytes` be allocated? NULL: yes,
	 * while malloc succeeds. */
	bool (*may_grow)(size_t bytes);

	/* A backing store of store_bytes (0: none, chunks in main RAM). put
	 * copies work buffer `buf` (0 or 1) to an offset in it and may finish
	 * later; wait waits for buf's put; get copies from the store into a
	 * work buffer and has finished on return. Offsets and lengths are
	 * multiples of 32, buffers 32-byte aligned. */
	uint32_t store_bytes;
	void (*put)(uint32_t offset, const void *data, uint32_t len, unsigned buf);
	void (*wait)(unsigned buf);
	void (*get)(uint32_t offset, void *data, uint32_t len);
} rewind_ring_config_t;

/* Starts a history for gb (the image is taken now). False if out of memory. */
bool RewindRingStart(const GB_gameboy_t *gb, const rewind_ring_config_t *config);
/* Drops the history and frees everything (waits for the store). */
void RewindRingStop(void);
bool RewindRingActive(void);

/* After each frame of the real Game Boy: records the frame. A frame that
 * changed nothing (none ran) isn't recorded. A different memory layout
 * (a loaded state with another model) starts the history afresh. */
void RewindRingRecord(const GB_gameboy_t *gb);

/* Steps the image back one frame. False if no frames are left. */
bool RewindRingPop(void);
/* Puts gb back to the image (after RewindRingPop). */
void RewindRingRestore(GB_gameboy_t *gb);

/* Frames of history held. */
unsigned RewindRingFrames(void);
/* Main RAM used: image, buffers and chunks. */
size_t RewindRingRamBytes(void);
/* Bytes of deltas held, and their count (for statistics). */
uint64_t RewindRingDeltaBytes(void);
/* Size of the newest frame's delta. */
size_t RewindRingLastDeltaBytes(void);
/* Size of the image (one full state). */
size_t RewindRingImageBytes(void);
/* Bytes per chunk (a multiple of 32 KiB). */
size_t RewindRingChunkBytes(void);
/* Low memory: frees the oldest main RAM chunk. False if none could go. */
bool RewindRingShrink(void);

#endif /* SBGC_REWIND_RING_H */
