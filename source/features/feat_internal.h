/* SPDX-License-Identifier: WTFPL */
/*
 * SameBoy GC: interfaces between the files in source/features/.
 *
 * Copyright (c) 2026 SameBoy GC contributors.
 */

#ifndef SBGC_FEAT_INTERNAL_H
#define SBGC_FEAT_INTERNAL_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <Core/gb.h>
#include "gb_players.h"

/* ---- feat_input.c: hotkeys and turbo buttons ---- */

/* Reads the hotkey and turbo bindings from every GameCube pad (after
 * InputRead). held: ACT_* bits held now; pressed: newly pressed. */
void FeatInputPoll(unsigned *held, unsigned *pressed);
/* Adds Game Boy buttons bound to C-stick directions and the turbo
 * buttons, per SI port. Call once per emulated frame. */
void FeatExtraKeys(unsigned keys[GB_INPUT_PORTS]);

/* ---- feat_rewind.c ---- */

/* A new GB_gameboy_t: starts a history as long as the settings ask. */
void FeatRewindGameLoaded(GB_gameboy_t *gb);
/* The settings may have changed (a new length drops the history). */
void FeatRewindApply(GB_gameboy_t *gb);
/* Drops the history (game reset). */
void FeatRewindReset(GB_gameboy_t *gb);
/* The game is going: frees the history (and stops using ARAM). */
void FeatRewindUnloaded(void);
bool FeatRewindEnabled(void);
/* After each frame of the real Game Boy: records it. */
void FeatRewindRecord(GB_gameboy_t *gb);
/* After running frames: the low-memory guard. */
void FeatRewindFramesRun(GB_gameboy_t *gb, unsigned frames);
/* Steps the history back one frame. False if none left. Call
 * FeatRewindRestore after the last step. */
bool FeatRewindStep(GB_gameboy_t *gb);
/* Puts the Game Boy back to where the steps went. */
void FeatRewindRestore(GB_gameboy_t *gb);
/* Seconds of history held. */
double FeatRewindSeconds(void);
/* Bytes malloc can still hand out (arena 1 and free heap blocks). */
size_t FeatFreeMemory(void);

/* ---- feat_cheats.c ---- */

void FeatCheatsLoad(GB_gameboy_t *gb, const char *base_path);
/* Writes <base>.cht if the list changed, and drops it. */
void FeatCheatsUnload(GB_gameboy_t *gb);

/* ---- feat_media.c ---- */

void FeatMediaInit(void);
/* SameBoy's sample callback: feeds the speaker (unless muted) and the
 * WAV recording. */
void FeatAudioSample(GB_gameboy_t *gb, GB_sample_t *sample);
/* Fast-forward and rewind drop the samples of frames that aren't shown. */
extern bool feat_audio_muted;
/* While fast-forwarding with sound: keep this share of the samples
 * (16.16 fixed point; 0x10000 keeps all), so the sound plays sped up. */
extern unsigned feat_audio_keep;
/* Per drawn frame while recording: hands full buffers to the writer. */
void FeatMediaTick(void);
void FeatRecordingStop(void);
/* Seconds recorded so far. */
double FeatRecordingSeconds(void);

/* ---- feat_video.c ---- */

void FeatVideoReset(void);
/* Before each rendered frame: keeps the last one for frame blending. */
void FeatVideoBeforeFrame(GB_gameboy_t *gb);

/* ---- features.c ---- */

/* The game's name for output files ("" for none). */
const char *FeatGameName(void);

#endif /* SBGC_FEAT_INTERNAL_H */
