/* SPDX-License-Identifier: WTFPL */
#ifndef SBGC_LIBRARY_H
#define SBGC_LIBRARY_H
#include <stdbool.h>
#define RECENT_COUNT 8
#define FAVOURITE_COUNT 16
#define LIBRARY_COUNT (RECENT_COUNT + FAVOURITE_COUNT)
const char *LibraryPath(unsigned index);
bool LibraryFavourite(const char *path);
bool LibraryToggle(const char *path);
bool LibraryPlayed(const char *path);
void LibraryInit(void);
#endif
