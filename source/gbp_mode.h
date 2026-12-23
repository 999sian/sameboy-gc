/* SPDX-License-Identifier: WTFPL */
/*
 * SameBoy GC: Game Boy Player mode, through Open GameBoy Player's libgbp.
 *
 * With a Game Boy Player attached, the cartridge in it runs on the real
 * hardware; this shows its picture through SameBoy GC's video pipeline,
 * plays its sound and sends it the controllers' keys.
 *
 * Copyright (c) 2026 SameBoy GC contributors.
 */

#ifndef SBGC_GBP_MODE_H
#define SBGC_GBP_MODE_H

#include <stdbool.h>

/* Looks for a Game Boy Player (fast; safe without one). */
bool GBPModeProbe(void);
bool GBPModeAvailable(void);

/* Starts showing the Game Boy Player (a game must not be loaded). */
bool GBPModeStart(void);
/* Powers it off and frees the picture. */
void GBPModeStop(void);
bool GBPModeActive(void);

/* Per frame while it runs: gb_keys is the GB_KEY_*_MASK set from
 * GBInputPoll; L and R are read here. */
void GBPModeRunFrame(unsigned gb_keys);
/* Per frame while a menu is open over it: releases the keys (the game
 * keeps running on the hardware) and keeps the sound going. */
void GBPModeIdle(void);
/* Draws the newest frame (between FrontendDrawStart and FrontendDrawEnd). */
void GBPModeDraw(bool faded);
/* Whether the CPU writer (colour_output = cpu) may draw the picture: not
 * under a menu, which GX draws. */
void GBPModeAllowCPU(bool allowed);

void GBPModeReset(void);
void GBPModeSetPower(bool on);
bool GBPModePowered(void);
const char *GBPModePowerStatus(void);
/* The reset_hold setting: the GBA is kept off while held is true, and
 * cold-boots when it goes false (unless powered off from the menu). */
void GBPModeHoldReset(bool held);
/* Picture settings changed in the menu. */
void GBPModeApplySettings(void);

/* Game Boy crop: auto, off, on or black lines only. */
enum { GBP_CROP_AUTO, GBP_CROP_OFF, GBP_CROP_ON, GBP_CROP_LINES, GBP_CROP_COUNT };
extern int gbp_mode_crop;
extern const char *const gbp_mode_crop_names[GBP_CROP_COUNT];

/* "Game Boy Advance Game Pak, 59.73 fps" etc. */
bool GBPModeGB(void);
bool GBPModeSignalLost(void);
void GBPModeDiagnostics(char *out, unsigned size);
void GBPModeDescribe(char *out, unsigned size);

#endif /* SBGC_GBP_MODE_H */
