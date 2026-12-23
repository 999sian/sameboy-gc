/* SPDX-License-Identifier: WTFPL */
/*
 * Copyright (c) 2026 SameBoy GC contributors.
 */

#ifndef SBGC_GB_INPUT_H
#define SBGC_GB_INPUT_H

#include <Core/gb.h>
#include "gb_players.h"

/* Starts controller polling: GameCube pads, WaveBird, steering wheels,
 * DK Bongos, N64 pads, and GBAs on the link cable (multibooted with the
 * controller program in gba/). */
void GBInputInit(void);

/* Reads every controller: keys[n] is the Game Boy key mask (GB_KEY_*_MASK)
 * of the controllers in port n. With the socd setting, opposite directions
 * from different sources in a port cancel (libgcfrontend socd.h). */
void GBInputPoll(unsigned keys[GB_INPUT_PORTS]);
/* Every port's keys as one controller (Game Boy Player mode), opposite
 * directions from different ports cancelled likewise. */
unsigned GBInputMerge(const unsigned keys[GB_INPUT_PORTS]);
/* A Game Boy key mask as GBA KEYPAD bits (the input viewer's). */
unsigned GBInputGBAKeys(unsigned gb_keys);
/* Sends one frame's keys to the game. Normally every port is player 1; when
 * an SGB game asks for 2 or 4 players (MLT_REQ), port n is player n (see
 * gb_players.h). */
void GBInputApply(GB_gameboy_t *gb, const unsigned keys[GB_INPUT_PORTS]);

/* SameBoy rumble callback: drives the motor in every GameCube pad. */
void GBInputRumble(GB_gameboy_t *gb, double amplitude);
/* Stops the motors (menu opened, game unloaded). */
void GBInputRumbleStop(void);

#endif /* SBGC_GB_INPUT_H */
