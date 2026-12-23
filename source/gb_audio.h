/* SPDX-License-Identifier: WTFPL */
/*
 * Copyright (c) 2026 SameBoy GC contributors.
 */

#ifndef SBGC_GB_AUDIO_H
#define SBGC_GB_AUDIO_H

#include <Core/gb.h>
#include "clock.h"

extern timing_t aiclock;

void GBAudioInit(void);
/* Points SameBoy's sample output at the audio ring buffer. */
void GBAudioAttach(GB_gameboy_t *gb);
void GBAudioSample(GB_gameboy_t *gb, GB_sample_t *sample);
/* The audio_buffer setting: low keeps at most about 48 ms queued, in 12 ms
 * buffers (GBI SR/HF), instead of 21 ms ones with no limit. */
void GBAudioSetLowLatency(bool on);
void GBAudioPush(const int16_t *lr, unsigned frames);
unsigned GBAudioUnderruns(void);
/* Match playback rate to the real emulated frames per second. */
void GBAudioSetRate(double gb_hz, double display_hz);
/* Plays a sample stream at hz instead (Game Boy Player mode). */
void GBAudioSetStreamRate(double hz);
/* The rate SameBoy is set to produce: about 48 kHz, matched to the AI on
 * 60 Hz displays (or 32000 in that build). */
unsigned GBAudioCoreRate(void);
/* Hands buffered samples to the DSP; call once per frame. */
void GBAudioFlush(void);
/* Silences output and drops buffered samples (menu open, game unloaded). */
void GBAudioStop(void);

#endif /* SBGC_GB_AUDIO_H */
