/* SPDX-License-Identifier: WTFPL */
/*
 * Copyright (c) 2026 SameBoy GC contributors.
 */

#ifndef SBGC_EMU_H
#define SBGC_EMU_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <Core/gb.h>
#include "gb_input.h"

/* Slots 1-10; slot 10 is the file .s0, as in desktop SameBoy (keys 1-9, 0). */
#define EMU_STATE_SLOTS 10

/* Starts a game. Takes ownership of rom: a malloc'd buffer of
 * RomBufferSize(size) bytes (romfile.h) that SameBoy keeps as its ROM, freed
 * if loading fails. path names the ROM on storage (or a virtual path for an
 * embedded ROM); the battery save and save states live beside it, with its
 * extension replaced. */
bool EmuLoad(const char *path, uint8_t *rom, size_t size);
/* Why it failed, for the menu. */
const char *EmuLoadError(void);
/* Saves the battery if needed and frees the game. */
void EmuUnload(void);
bool EmuLoaded(void);
GB_gameboy_t *EmuGB(void);
const char *EmuPath(void);
const char *EmuTitle(void);
/* The loaded model's own frame rate (59.73 Hz; SGB1 61.17 Hz NTSC, 60.61 Hz
 * PAL), or the Game Boy's with no game loaded. */
double EmuFrameRate(void);

/* Saves the battery if needed, applies the model setting and resets. */
void EmuReset(void);
/* Holds the game in reset while the console's Reset button is held (and
 * the reset_hold setting's frames). */
void EmuSetResetHeld(bool held);
bool EmuResetHeld(void);
/* Whether the CPU writer (colour_output = cpu) may draw the picture: not
 * under a menu, which GX draws. */
void EmuAllowCPU(bool allowed);
/* The loaded ROM file's SHA-1, 40 hex digits ("" without a game). */
const char *EmuROMHash(void);

/* Runs one frame with each controller port's keys (see GBInputApply). */
void EmuRunFrame(const unsigned keys[GB_INPUT_PORTS]);
/* After the frames of one draw: runs ahead for the next draw's picture if
 * the run_ahead setting is on (see runahead.h). */
void EmuRunAhead(void);
/* Suspends run-ahead (for fast-forward, rewind and slow motion). */
void EmuSetRunAheadSuspended(bool suspended);
/* The run-ahead frames the speed guard has lowered the setting to, or -1 if
 * it is not lowered (for the menu). */
int EmuRunAheadLimit(void);
/* Writes the last frame into the GX texture and draws it (dimmed if faded). */
void EmuDrawFrame(bool faded);

/* Per frame while running: writes the battery save a few seconds after the
 * game last changed it, and only if its contents changed. */
void EmuBatteryTick(void);
/* Writes the battery save now if anything changed since the last write.
 * Returns 1 if written, 0 if there was nothing to write, -1 on error. */
int EmuSaveBattery(void);

bool EmuSaveState(unsigned slot);
bool EmuLoadState(unsigned slot);
void EmuThumbnail(uint16_t *out, unsigned width, unsigned height);
bool EmuStateExists(unsigned slot);

/* Frees the picture surfaces while no game is loaded, so another source
 * (Game Boy Player mode) can use the frontend; the next load reallocates. */
void EmuReleaseSource(void);

/* Applies settings changed in the menu (see settings.h's APPLY_*). */
void EmuApplySettings(void);
/* Rebuilds the GX surfaces (filter, scaler or source size changed). */
void EmuApplyVideoSettings(void);

/* Pauses audio and rumble while a menu is open. */
void EmuPause(void);

/* TAS movies (movie.c): resets the game and plays the movie's inputs in
 * place of the controllers'. */
bool EmuPlayMovie(const char *path, char *error, unsigned error_size);
void EmuStopMovie(void);
bool EmuMoviePlaying(void);
void EmuResume(void);

#endif /* SBGC_EMU_H */
