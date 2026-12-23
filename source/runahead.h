/* SPDX-License-Identifier: WTFPL */
/*
 * SameBoy GC: run-ahead, which hides the game's own input lag.
 *
 * Each displayed frame, the real Game Boy runs one frame with the current
 * input, with sound on and the picture off. A copy of it then runs N more
 * frames with the same input, silently and without side effects, and only
 * its last frame is drawn. The copy is thrown away: the real Game Boy is
 * never rewound, so its timeline (and sound) is exactly what it would be
 * without run-ahead.
 *
 * Kept free of libogc and the frontend so it can be tested on the host
 * (tests/runahead_test.c).
 *
 * Copyright (c) 2026 SameBoy GC contributors.
 */

#ifndef SBGC_RUNAHEAD_H
#define SBGC_RUNAHEAD_H

#include <stdbool.h>
#include <stdint.h>
#include <Core/gb.h>

#define RUNAHEAD_MAX 3

/* Runs one frame of an instance: GB_run_frame plus the frontend's own fix-ups. */
typedef void (*runahead_step_t)(GB_gameboy_t *gb);
/* Test hook: sets the copy's input before its speculative frame i (0..n-1). */
typedef void (*runahead_input_t)(GB_gameboy_t *copy, unsigned i);

/*
 * Copies the real instance into the speculative copy: the struct, then the
 * separately allocated RAM, VRAM, cartridge RAM and SGB data, with pointers
 * fixed up to the copy's own buffers. The ROM is shared (read-only). Every
 * callback with a side effect (sound, rumble, printer, serial, camera, ...)
 * is removed from the copy. Returns the copy, or NULL if out of memory.
 */
GB_gameboy_t *RunaheadSnapshot(const GB_gameboy_t *real);
/* Frees the copy's buffers (when a game is unloaded). */
void RunaheadFree(void);

/*
 * The run-ahead frame count to use this frame: the requested setting, lowered
 * by the speed guard if the console can't keep up, 0 while suspended.
 */
unsigned RunaheadFrames(unsigned requested);
/* Highest frame count the speed guard currently allows (for the menu). */
unsigned RunaheadLimit(void);
/* Suspends run-ahead (fast-forward, rewind, slow motion). */
void RunaheadSuspend(bool suspended);
/* Restarts the speed guard's measurements (after a pause, load or reset);
 * new_game also lets the guard try the full setting again. */
void RunaheadRestart(bool new_game);

/* Runs a real frame (with step), which RunaheadFrames said to run `frames`
 * ahead of. */
void RunaheadRealFrame(GB_gameboy_t *real, runahead_step_t step, unsigned frames);

/*
 * After the last real frame before a draw: refreshes the copy from the real
 * Game Boy and runs it `frames` ahead, leaving its last frame in the pixel
 * buffer. Returns the copy if it did, for what describes the shown frame
 * (GB_is_odd_frame), or NULL: run-ahead is off, or no real frame ran.
 * input is NULL except in tests.
 */
GB_gameboy_t *RunaheadSpeculate(GB_gameboy_t *real, runahead_step_t step, runahead_input_t input);

/*
 * At each draw of the game: feeds the speed guard. retraces is the VI
 * retrace count, per_draw the retraces each draw should take, period_us
 * their length.
 */
void RunaheadDrawn(uint32_t retraces, unsigned per_draw, double period_us);

/* Microseconds the last snapshot took (for benchmarks). */
uint32_t RunaheadLastSnapshotUs(void);

#endif /* SBGC_RUNAHEAD_H */
