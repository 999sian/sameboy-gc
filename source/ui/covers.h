/* SPDX-License-Identifier: WTFPL */
#ifndef SBGC_COVERS_H
#define SBGC_COVERS_H
#include "menu.h"
void CoversFree(void);
void CoversDownloaded(const char *key, char **names, unsigned count);
void CoversPrepare(menu_t *menu, char **names);
void CoversDraw(menu_t *menu);
void CoversMove(menu_t *menu, unsigned pressed);
void CoversPlay(const char *rom);
void CoversStop(void);
#endif
