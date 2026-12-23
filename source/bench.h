/* SPDX-License-Identifier: WTFPL */
/*
 * SameBoy GC: a benchmark build (EXTRA_CFLAGS=-DSBGC_BENCH with ROM=...),
 * for ~/Downloads/sameboy-gc-refs/tools/gc-bench.sh: runs the embedded game
 * through the whole frontend without waiting for vsync, tapping Start and A
 * like the core benchmark, and prints the emulated frame rate over the USB
 * Gecko, then "SPEEDTEST-END".
 *
 * Copyright (c) 2026 SameBoy GC contributors.
 */

#ifndef SBGC_BENCH_H
#define SBGC_BENCH_H

#include "gb_players.h"

/* Call once before the main loop. */
void BenchInit(void);
/* Per main-loop iteration while the game runs: replaces the keys. */
void BenchKeys(unsigned keys[GB_INPUT_PORTS]);
/* Per main-loop iteration, after drawing. */
void BenchTick(void);

#endif /* SBGC_BENCH_H */
