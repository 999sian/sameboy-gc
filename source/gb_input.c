/* SPDX-License-Identifier: WTFPL */
/*
 * SameBoy GC: maps GameCube-side controllers (read by the emgba-derived
 * code in libgcfrontend's input/) to Game Boy buttons, and drives rumble.
 *
 * Copyright (c) 2026 SameBoy GC contributors.
 */

#include <stdlib.h>
#include <gccore.h>
#include "gb_input.h"
#include "features/features.h"
#include "gb_players.h"
#include "gba.h"
#include "input.h"
#include "link.h"
#include "osd.h"
#include "settings.h"
#include "socd.h"

#define STICK_THRESHOLD   50   /* GameCube stick, as emgba */
#define N64_THRESHOLD     40   /* N64 stick, as emgba */
#define WHEEL_THRESHOLD   25
#define PEDAL_THRESHOLD   50

_Static_assert(GB_INPUT_PORTS == SI_MAX_CHAN, "one SGB player per SI port");

#define DPAD_MASK (GB_KEY_RIGHT_MASK | GB_KEY_LEFT_MASK | GB_KEY_UP_MASK | GB_KEY_DOWN_MASK)

static const socd_keys_t dirs = { GB_KEY_LEFT_MASK, GB_KEY_RIGHT_MASK, GB_KEY_UP_MASK, GB_KEY_DOWN_MASK };
/* Per port: the opposite pairs one D-pad itself holds both halves of,
 * which SOCD cancelling passes through (socd.h). */
static unsigned relaxed[GB_INPUT_PORTS];

static unsigned axis_keys(int x, int y, int threshold)
{
	unsigned keys = 0;
	if (x >= +threshold) keys |= GB_KEY_RIGHT_MASK;
	if (x <= -threshold) keys |= GB_KEY_LEFT_MASK;
	if (y >= +threshold) keys |= GB_KEY_UP_MASK;
	if (y <= -threshold) keys |= GB_KEY_DOWN_MASK;
	return keys;
}

/* Button layout follows emgba's defaults: A/B as labelled, Z = Select. */
static unsigned gc_pad_keys(uint16_t held)
{
	unsigned keys = FeaturesMapPadButtons(held); /* A, B, Select, Start: remappable */
	if (held & PAD_BUTTON_RIGHT) keys |= GB_KEY_RIGHT_MASK;
	if (held & PAD_BUTTON_LEFT)  keys |= GB_KEY_LEFT_MASK;
	if (held & PAD_BUTTON_UP)    keys |= GB_KEY_UP_MASK;
	if (held & PAD_BUTTON_DOWN)  keys |= GB_KEY_DOWN_MASK;
	return keys;
}

static unsigned n64_keys(uint16_t held)
{
	unsigned keys = 0;
	if (held & N64_BUTTON_A)     keys |= GB_KEY_A_MASK;
	if (held & N64_BUTTON_B)     keys |= GB_KEY_B_MASK;
	if (held & N64_BUTTON_Z)     keys |= GB_KEY_SELECT_MASK;
	if (held & N64_BUTTON_START) keys |= GB_KEY_START_MASK;
	if (held & N64_BUTTON_RIGHT) keys |= GB_KEY_RIGHT_MASK;
	if (held & N64_BUTTON_LEFT)  keys |= GB_KEY_LEFT_MASK;
	if (held & N64_BUTTON_UP)    keys |= GB_KEY_UP_MASK;
	if (held & N64_BUTTON_DOWN)  keys |= GB_KEY_DOWN_MASK;
	return keys;
}

/* The GBA's own buttons map straight across; L and R are left for the menu. */
static unsigned gba_link_keys(uint16_t held)
{
	unsigned keys = 0;
	if (held & SBGC_LINK_KEY_A)      keys |= GB_KEY_A_MASK;
	if (held & SBGC_LINK_KEY_B)      keys |= GB_KEY_B_MASK;
	if (held & SBGC_LINK_KEY_SELECT) keys |= GB_KEY_SELECT_MASK;
	if (held & SBGC_LINK_KEY_START)  keys |= GB_KEY_START_MASK;
	if (held & SBGC_LINK_KEY_RIGHT)  keys |= GB_KEY_RIGHT_MASK;
	if (held & SBGC_LINK_KEY_LEFT)   keys |= GB_KEY_LEFT_MASK;
	if (held & SBGC_LINK_KEY_UP)     keys |= GB_KEY_UP_MASK;
	if (held & SBGC_LINK_KEY_DOWN)   keys |= GB_KEY_DOWN_MASK;
	return keys;
}

void GBInputInit(void)
{
	InputInit();
	GBAInit(); /* SI hot-plug thread; also multiboots and polls the GBA controller program */
}

/* Every controller in one SI port, as Game Boy keys. Whatever is plugged in
 * (pad, WaveBird, bongos, wheel, N64 pad, GBA) is that port's SGB player. */
static unsigned port_keys(int chan)
{
	unsigned keys = 0, both = 0;

	typeof(gc_controller.data[0]) *pad = &gc_controller.data[chan];
	if (pad->barrel && pad->trigger.l == 0x00) {
		/* DK Bongos report as a barrel controller with L at zero:
		 * pads as buttons, clap (mic level on R) as Right. */
		keys |= gc_pad_keys(pad->held);
		if (pad->trigger.r >= 30) keys |= GB_KEY_RIGHT_MASK;
	} else {
		keys |= gc_pad_keys(pad->held);
		keys |= axis_keys(pad->stick.x, pad->stick.y, STICK_THRESHOLD);
	}
	both |= SOCDBothPairs(gc_pad_keys(pad->held) & DPAD_MASK, &dirs);

	typeof(gc_steering.data[0]) *wheel = &gc_steering.data[chan];
	keys |= gc_pad_keys(wheel->held);
	keys |= axis_keys(wheel->wheel, 0, WHEEL_THRESHOLD);
	if (wheel->pedal.l >= PEDAL_THRESHOLD) keys |= GB_KEY_A_MASK;
	if (wheel->pedal.r >= PEDAL_THRESHOLD) keys |= GB_KEY_B_MASK;

	typeof(n64_controller.data[0]) *n64 = &n64_controller.data[chan];
	keys |= n64_keys(n64->held);
	keys |= axis_keys(n64->stick.x, n64->stick.y, N64_THRESHOLD);
	both |= SOCDBothPairs(n64_keys(n64->held) & DPAD_MASK, &dirs);

	unsigned link = gba_link_keys(GBAKeys(chan));
	keys |= link;
	both |= SOCDBothPairs(link & DPAD_MASK, &dirs);

	relaxed[chan] = both;
	if (settings.socd == SOCD_NEUTRAL)
		keys = SOCDCancel(keys, both, &dirs);
	return keys;
}

unsigned GBInputMerge(const unsigned keys[GB_INPUT_PORTS])
{
	unsigned all = 0, both = 0;
	for (unsigned port = 0; port < GB_INPUT_PORTS; port++) {
		all |= keys[port];
		both |= relaxed[port];
	}
	return settings.socd == SOCD_NEUTRAL ? SOCDCancel(all, both, &dirs) : all;
}

unsigned GBInputGBAKeys(unsigned gb_keys)
{
	/* Game Boy masks: Right, Left, Up, Down, A, B, Select, Start from bit
	 * 0; the GBA's KEYPAD has the same two nibbles the other way round. */
	return (gb_keys & 0x0F) << 4 | (gb_keys & 0xF0) >> 4;
}

void GBInputPoll(unsigned keys[GB_INPUT_PORTS])
{
	InputRead();

	for (int chan = 0; chan < GB_INPUT_PORTS; chan++)
		keys[chan] = port_keys(chan);
}

void GBInputApply(GB_gameboy_t *gb, const unsigned keys[GB_INPUT_PORTS])
{
	unsigned players[GB_INPUT_PORTS];

	GBPlayersMap(GB_get_player_count(gb), keys, players);
	for (unsigned player = 0; player < GB_INPUT_PORTS; player++)
		GB_set_key_mask_for_player(gb, players[player], player);
	/* The input viewer shows what player 1's game saw. */
	OSDSetInput(GBInputGBAKeys(players[0]), false);
}

static bool rumble_on;

void GBInputRumble(GB_gameboy_t *gb, double amplitude)
{
	bool want = amplitude >= 0.5;

	if (want != rumble_on) {
		rumble_on = want;
		for (int chan = 0; chan < SI_MAX_CHAN; chan++)
			PAD_ControlMotor(chan, rumble_on ? PAD_MOTOR_RUMBLE : PAD_MOTOR_STOP);
	}
}

void GBInputRumbleStop(void)
{
	GBInputRumble(NULL, 0);
}
