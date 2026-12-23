/* SPDX-License-Identifier: WTFPL */
#ifndef SBGC_CONNECT_H
#define SBGC_CONNECT_H
#include "menu.h"
void ConnectOpen(menu_t *menu, char **names, unsigned count, const char *selected);
bool ConnectUpdate(menu_t *menu, unsigned buttons);
int BrowserLayout(void);
void LayoutInit(void);
bool ConnectCover(const char *name);
const char *ConnectCoverPoll(void);
#endif
