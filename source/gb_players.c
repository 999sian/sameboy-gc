/* SPDX-License-Identifier: WTFPL */
/*
 * SameBoy GC: controller ports to Super Game Boy players (see gb_players.h).
 *
 * Copyright (c) 2026 SameBoy GC contributors.
 */

#include "gb_players.h"

void GBPlayersMap(unsigned player_count, const unsigned port_keys[GB_INPUT_PORTS],
	unsigned player_keys[GB_INPUT_PORTS])
{
	if (player_count > GB_INPUT_PORTS)
		player_count = GB_INPUT_PORTS;

	if (player_count <= 1) {
		player_keys[0] = 0;
		for (unsigned port = 0; port < GB_INPUT_PORTS; port++)
			player_keys[0] |= port_keys[port];
		for (unsigned player = 1; player < GB_INPUT_PORTS; player++)
			player_keys[player] = 0;
		return;
	}

	for (unsigned player = 0; player < GB_INPUT_PORTS; player++)
		player_keys[player] = player < player_count ? port_keys[player] : 0;
}
