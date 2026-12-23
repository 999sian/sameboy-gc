/* SPDX-License-Identifier: WTFPL */
/*
 * SameBoy GC: desktop SameBoy parity features (feature-parity.md batch 1):
 * model revisions, real-time clock, rewind, cheats and cheat search,
 * fast-forward and slow motion, DMG palettes, light temperature, frame
 * blending, audio filter options, button remapping and turbo buttons,
 * PNG screenshots and WAV recording.
 *
 * emu.c, main.c and the menus call in through this header; everything
 * else stays in source/features/.
 *
 * Copyright (c) 2026 SameBoy GC contributors.
 */

#ifndef SBGC_FEATURES_H
#define SBGC_FEATURES_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <Core/gb.h>
#include "gb_players.h"

/* Once at start-up (the recording writer thread). */
void FeaturesInit(void);

/* ---- emu.c hooks ---- */

/* A game was loaded or reset; base_path is the ROM path without its
 * extension (cheats live in <base>.cht). */
void FeaturesGameLoaded(GB_gameboy_t *gb, const char *base_path);
void FeaturesGameUnloaded(GB_gameboy_t *gb);
void FeaturesGameReset(GB_gameboy_t *gb);
/* Applies the feature settings that take effect at once. */
void FeaturesApplySettings(GB_gameboy_t *gb);

/* The model with the CGB and AGB revision settings applied (CGB-E and
 * AGB-A stand for "a CGB" and "an AGB"). */
GB_model_t FeaturesModelRevision(GB_model_t model);
/* settings.palette as a SameBoy palette. */
const GB_palette_t *FeaturesPalette(int index);

/* Retiles the frame into the GX texture with frame blending applied.
 * Returns false (and does nothing) when blending is off. */
bool FeaturesConvertFrame(GB_gameboy_t *gb, void *texture, const uint32_t *pixels,
                          unsigned width, unsigned height);

/* ---- main loop hooks ---- */

/* Runs the emulated frames for one drawn frame: frames_per_draw at normal
 * speed, more when fast-forwarding, fewer in slow motion, or steps back
 * when rewinding. Handles turbo buttons and the hotkeys. */
void FeaturesRunFrames(const unsigned keys[GB_INPUT_PORTS], unsigned frames_per_draw);
/* Before drawing a frame: hands the status lines (fast-forward, rewind,
 * slow motion, recording) to the OSD (osd.c), which draws them. */
void FeaturesUpdateOSD(void);

/* ---- gb_input.c hook ---- */

/* The Game Boy A/B/Select/Start mask for a GameCube pad's buttons, using
 * the button mapping settings. */
unsigned FeaturesMapPadButtons(uint16_t held);

/* ---- menu actions ---- */

/* Writes apps/sameboy-gc/screenshots/<game> <date>.png. Returns the file name
 * (without directory) or NULL. */
const char *FeaturesScreenshot(void);
bool FeaturesRecording(void);
/* Starts or stops apps/sameboy-gc/recordings/<game> <date>.wav. Returns false
 * if a recording couldn't be started. */
bool FeaturesToggleRecording(void);
/* For the benchmark build: what rewind recording cost since the last call. */
void FeaturesRewindStats(char *out, size_t size);
/* Shows a message over the game for a few seconds. */
void FeaturesMessage(const char *fmt, ...) __attribute__((format(printf, 1, 2)));

/* ---- shared between the feature files ---- */

/* "carda:/apps/sameboy-gc/<sub>/<game> YYYY-MM-DD HH.MM.SS<ext>" from the
 * console clock. Returns false without storage. */
bool FeaturesOutputPath(char *out, size_t size, const char *sub, const char *ext);

#endif /* SBGC_FEATURES_H */
