/* SPDX-License-Identifier: WTFPL */
/*
 * SameBoy GC: which controller port drives which Super Game Boy player.
 * Kept free of libogc and SameBoy so it can be unit-tested on the host
 * (tests/gb_players_test.c).
 *
 * Copyright (c) 2026 SameBoy GC contributors.
 */

#ifndef SBGC_GB_PLAYERS_H
#define SBGC_GB_PLAYERS_H

/* GameCube controller ports, and the most players an SGB game can ask for. */
#define GB_INPUT_PORTS 4

/*
 * Turns each port's Game Boy keys into each player's. player_count is
 * SameBoy's GB_get_player_count: 1 unless an SGB game sent MLT_REQ for 2 or
 * 4 players (always 1 on other models).
 *
 * - One player: every port together is player 1, as without an SGB, so any
 *   port works and two controllers can share a game.
 * - More: port n is player n. Ports past the player count are ignored, and
 *   players without a controller get no keys.
 */
void GBPlayersMap(unsigned player_count, const unsigned port_keys[GB_INPUT_PORTS],
	unsigned player_keys[GB_INPUT_PORTS]);

#endif /* SBGC_GB_PLAYERS_H */
