/* SPDX-License-Identifier: WTFPL */
/*
 * SameBoy GC: button remapping, turbo buttons and hotkeys.
 *
 * Every Game Boy button and hotkey is bound to one GameCube pad input (a
 * button or a C-stick direction) by the map_* settings. The D-pad and the
 * control stick always steer. L+R together still opens the in-game menu,
 * whatever is bound to L or R.
 *
 * Copyright (c) 2026 SameBoy GC contributors.
 */

#include <gccore.h>
#include "features.h"
#include "feat_internal.h"
#include "input.h"
#include "gb_players.h"
#include "settings.h"

#define CSTICK_THRESHOLD 50

/* Pseudo-buttons for the C-stick, above the 16 PAD_* bits. */
#define C_UP    (1u << 16)
#define C_DOWN  (1u << 17)
#define C_LEFT  (1u << 18)
#define C_RIGHT (1u << 19)

static const uint32_t bind_mask[BIND_COUNT] = {
	[BIND_NONE]    = 0,
	[BIND_A]       = PAD_BUTTON_A,
	[BIND_B]       = PAD_BUTTON_B,
	[BIND_X]       = PAD_BUTTON_X,
	[BIND_Y]       = PAD_BUTTON_Y,
	[BIND_Z]       = PAD_TRIGGER_Z,
	[BIND_START]   = PAD_BUTTON_START,
	[BIND_L]       = PAD_TRIGGER_L,
	[BIND_R]       = PAD_TRIGGER_R,
	[BIND_C_UP]    = C_UP,
	[BIND_C_DOWN]  = C_DOWN,
	[BIND_C_LEFT]  = C_LEFT,
	[BIND_C_RIGHT] = C_RIGHT,
};

static uint32_t mask_for(int action)
{
	int b = settings.bind[action];
	return b >= 0 && b < BIND_COUNT ? bind_mask[b] : 0;
}

unsigned FeaturesMapPadButtons(uint16_t held)
{
	unsigned keys = 0;
	if (held & mask_for(ACT_A))      keys |= GB_KEY_A_MASK;
	if (held & mask_for(ACT_B))      keys |= GB_KEY_B_MASK;
	if (held & mask_for(ACT_SELECT)) keys |= GB_KEY_SELECT_MASK;
	if (held & mask_for(ACT_START))  keys |= GB_KEY_START_MASK;
	return keys;
}

static unsigned last_held;
static unsigned port_held[GB_INPUT_PORTS]; /* ACT_* bits per SI port */
static unsigned turbo_count;

void FeatInputPoll(unsigned *held_out, unsigned *pressed_out)
{
	unsigned held = 0;
	for (int chan = 0; chan < SI_MAX_CHAN && chan < GB_INPUT_PORTS; chan++) {
		typeof(gc_controller.data[0]) *p = &gc_controller.data[chan];
		uint32_t pad = p->held;
		if (p->substick.y >= +CSTICK_THRESHOLD) pad |= C_UP;
		if (p->substick.y <= -CSTICK_THRESHOLD) pad |= C_DOWN;
		if (p->substick.x <= -CSTICK_THRESHOLD) pad |= C_LEFT;
		if (p->substick.x >= +CSTICK_THRESHOLD) pad |= C_RIGHT;

		/* L+R is the menu combo: neither counts as a hotkey then. */
		if ((pad & (PAD_TRIGGER_L | PAD_TRIGGER_R)) == (PAD_TRIGGER_L | PAD_TRIGGER_R))
			pad &= ~(PAD_TRIGGER_L | PAD_TRIGGER_R);

		unsigned acts = 0;
		for (int a = 0; a < ACT_COUNT; a++)
			if (pad & mask_for(a))
				acts |= 1u << a;
		port_held[chan] = acts;
		held |= acts;
	}

	*held_out = held;
	*pressed_out = held & ~last_held;
	last_held = held;
}

void FeatExtraKeys(unsigned keys[GB_INPUT_PORTS])
{
	/* gb_input.c maps the buttons; Game Boy buttons bound to the C-stick
	 * and the turbo buttons are added here, per SI port (SGB players).
	 * SameBoy's rapid fire holds for half the period and releases for the
	 * other half: 2, 4, 6 or 8 frames (30, 15, 10, 7.5 Hz). */
	static const unsigned gb_mask[] = {
		[ACT_A] = GB_KEY_A_MASK, [ACT_B] = GB_KEY_B_MASK,
		[ACT_SELECT] = GB_KEY_SELECT_MASK, [ACT_START] = GB_KEY_START_MASK,
	};
	const unsigned turbo = (1u << ACT_TURBO_A) | (1u << ACT_TURBO_B);
	unsigned period = 2 * (settings.turbo_rate + 1);
	bool any_turbo = false;
	bool on = turbo_count % period < period / 2;

	for (int port = 0; port < GB_INPUT_PORTS; port++) {
		unsigned held = port_held[port];
		for (int a = ACT_A; a <= ACT_START; a++)
			if ((held & (1u << a)) && mask_for(a) > 0xFFFF)
				keys[port] |= gb_mask[a];
		if (held & turbo) {
			any_turbo = true;
			if (on && (held & (1u << ACT_TURBO_A))) keys[port] |= GB_KEY_A_MASK;
			if (on && (held & (1u << ACT_TURBO_B))) keys[port] |= GB_KEY_B_MASK;
		}
	}
	turbo_count = any_turbo ? turbo_count + 1 : 0;
}
