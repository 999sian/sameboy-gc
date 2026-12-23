/* SPDX-License-Identifier: WTFPL */
/*
 * Host-side unit test of the controller-port to SGB-player mapping
 * (source/gb_players.c). Run with `make -C tests`.
 *
 * Copyright (c) 2026 SameBoy GC contributors.
 */

#include <stdio.h>
#include "gb_players.h"

/* SameBoy's GB_KEY_*_MASK values. */
enum { RIGHT = 1, LEFT = 2, UP = 4, DOWN = 8, A = 16, B = 32, SELECT = 64, START = 128 };

static int failures;

static void check(const char *what, unsigned count, const unsigned ports[GB_INPUT_PORTS],
	unsigned p1, unsigned p2, unsigned p3, unsigned p4)
{
	unsigned want[GB_INPUT_PORTS] = { p1, p2, p3, p4 }, got[GB_INPUT_PORTS];

	GBPlayersMap(count, ports, got);
	for (unsigned i = 0; i < GB_INPUT_PORTS; i++) {
		if (got[i] != want[i]) {
			printf("FAIL %s: player %u got %#x, want %#x\n", what, i + 1, got[i], want[i]);
			failures++;
		}
	}
}

int main(void)
{
	const unsigned none[GB_INPUT_PORTS] = { 0 };
	const unsigned all[GB_INPUT_PORTS] = { A, B | UP, START, SELECT | LEFT };
	const unsigned port2[GB_INPUT_PORTS] = { 0, A | RIGHT, 0, 0 };
	const unsigned port4[GB_INPUT_PORTS] = { 0, 0, 0, DOWN };

	/* One player (no SGB, or an SGB game without MLT_REQ): every port is player 1. */
	check("1 player, nothing held", 1, none, 0, 0, 0, 0);
	check("1 player, all ports", 1, all, A | B | UP | START | SELECT | LEFT, 0, 0, 0);
	check("1 player, port 2 only", 1, port2, A | RIGHT, 0, 0, 0);
	check("1 player, port 4 only", 1, port4, DOWN, 0, 0, 0);
	check("0 players treated as 1", 0, port2, A | RIGHT, 0, 0, 0);

	/* Two players: ports 1 and 2; ports 3 and 4 are ignored. */
	check("2 players, all ports", 2, all, A, B | UP, 0, 0);
	check("2 players, port 2 only", 2, port2, 0, A | RIGHT, 0, 0);
	check("2 players, port 4 ignored", 2, port4, 0, 0, 0, 0);

	/* Four players: port n is player n. */
	check("4 players, all ports", 4, all, A, B | UP, START, SELECT | LEFT);
	check("4 players, port 4 only", 4, port4, 0, 0, 0, DOWN);

	/* SameBoy never reports 3, but map it as ports 1-3 if it did. */
	check("3 players", 3, all, A, B | UP, START, 0);
	check("more players than ports", 9, all, A, B | UP, START, SELECT | LEFT);

	if (failures) {
		printf("%d failure(s)\n", failures);
		return 1;
	}
	printf("gb_players: all tests passed\n");
	return 0;
}
