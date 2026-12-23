/* SPDX-License-Identifier: WTFPL */
/*
 * SameBoy GC: TAS movie playback.
 *
 * Copyright (c) 2026 SameBoy GC contributors.
 */

#ifndef SBGC_MOVIE_H
#define SBGC_MOVIE_H

#include <stdbool.h>
#include <Core/gb.h>

/* True for names the movie browser offers: GBI input logs (.txt, .txt.gz,
 * .gz) and BizHawk movies (.bk2). */
bool MovieIsMovie(const char *name);

/* Reads a movie. Playback starts at the next MovieStart (from power-on: the
 * caller resets the game first). Returns false, with a reason, on failure. */
bool MovieLoad(const char *path, char *error, unsigned error_size);
void MovieStart(void);
void MovieStop(void);

/* True from MovieStart until the last input has been played. */
bool MoviePlaying(void);

/* How far playback has got, in percent (for the OSD). */
unsigned MovieProgress(void);

/* Runs one Game Boy frame with the movie's inputs instead of the
 * controllers'. Only while MoviePlaying(). */
void MovieRunFrame(GB_gameboy_t *gb);

#endif /* SBGC_MOVIE_H */
