/* SPDX-License-Identifier: WTFPL */
/*
 * Copyright (c) 2026 SameBoy GC contributors.
 */

#ifndef SBGC_UI_H
#define SBGC_UI_H

#include <stdbool.h>

/* The menus: the ROM browser, the in-game menu and settings. While one is
 * open the game is paused; main.c calls UIUpdate and UIDraw each frame. */

void UIInit(void);

/* Opens the browser at the last directory used (or the device list). */
void UIOpenBrowser(void);
/* Opens the in-game menu over the paused game. */
void UIOpenGameMenu(void);
/* Opens settings at a page (test builds: SBGC_TEST_SETTINGS_PAGE). */
void UIOpenSettingsPage(unsigned page);

/* True while a menu is open. */
bool UIActive(void);

/* Handles input and actions for one frame. May load, reset or unload the game. */
void UIUpdate(void);
/* Draws the open menu (between FrontendDrawStart and FrontendDrawEnd).
 * Draws the paused game frame behind it when there is one. */
void UIDraw(void);

#endif /* SBGC_UI_H */
