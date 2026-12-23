/* SPDX-License-Identifier: WTFPL */
/*
 * SameBoy GC: the cheat screens, opened from the in-game menu.
 *
 * Copyright (c) 2026 SameBoy GC contributors.
 */

#ifndef SBGC_FEAT_MENU_H
#define SBGC_FEAT_MENU_H

#include <stdbool.h>
#include "menu.h"

/* Shows the cheat list in m. */
void FeatMenuOpenCheats(menu_t *m);
/* Handles one frame of input. Returns false when the user backs out (the
 * caller then rebuilds its own menu in m). */
bool FeatMenuUpdate(menu_t *m, unsigned pressed);

#endif /* SBGC_FEAT_MENU_H */
