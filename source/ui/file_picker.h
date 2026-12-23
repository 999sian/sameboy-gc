/* SPDX-License-Identifier: WTFPL */
/*
 * SameBoy GC: a file browser for picking a file other than a ROM (a movie).
 *
 * Copyright (c) 2026 SameBoy GC contributors.
 */

#ifndef SBGC_FILE_PICKER_H
#define SBGC_FILE_PICKER_H

#include <stdbool.h>
#include "menu.h"

typedef struct {
	const char *title;
	const char *empty;                 /* shown in a folder without matches */
	bool (*match)(const char *name);   /* files to list */
} file_picker_t;

/* Starts at dir (a "carda:/..." folder ending in '/'), or the device list. */
void FilePickerOpen(const file_picker_t *picker, const char *dir);
void FilePickerClose(void);

/* Handles one frame's buttons (UI_*). Returns 1 with the chosen file's path
 * in path, -1 if the picker was cancelled (B at the device list), 0 otherwise. */
int FilePickerUpdate(unsigned pressed, char *path, unsigned path_size);

/* The picker's menu, for drawing and status messages. */
menu_t *FilePickerMenu(void);

#endif /* SBGC_FILE_PICKER_H */
