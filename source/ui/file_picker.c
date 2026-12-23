/* SPDX-License-Identifier: WTFPL */
/*
 * SameBoy GC: a file browser for picking a file other than a ROM.
 *
 * Copyright (c) 2026 SameBoy GC contributors.
 */

#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>

#include "file_picker.h"
#include "storage.h"
#include "ui_input.h"

#define MAX_ENTRIES 2048

enum { ID_PARENT = -2, ID_DEVICE = 100000 };

static const file_picker_t *picker;
static menu_t menu;
static char cwd[1024];
static char **names;
static unsigned name_count;

static void free_names(void)
{
	for (unsigned i = 0; i < name_count; i++)
		free(names[i]);
	free(names);
	names = NULL;
	name_count = 0;
}

static int compare_entries(const void *a, const void *b)
{
	const char *x = *(const char *const *)a, *y = *(const char *const *)b;
	bool dx = x[strlen(x) - 1] == '/', dy = y[strlen(y) - 1] == '/';
	if (dx != dy)
		return dx ? -1 : 1;
	return strcasecmp(x, y);
}

static void list_devices(void)
{
	free_names();
	cwd[0] = '\0';
	MenuClear(&menu);
	snprintf(menu.title, sizeof menu.title, "%s", picker->title);
	snprintf(menu.subtitle, sizeof menu.subtitle, "Choose a device");
	snprintf(menu.hint, sizeof menu.hint, "A:open B:cancel");

	for (unsigned i = 0; i < StorageDeviceCount(); i++) {
		const storage_device_t *d = StorageDevice(i);
		if (!d->mounted)
			continue;
		menu_item_t *it = MenuAdd(&menu, d->label, ID_DEVICE + i);
		if (it)
			it->icon = ICON_DEVICE;
		if (it)
			snprintf(it->value, sizeof it->value, "%s:", d->name);
	}
	if (!StorageMountedCount())
		MenuAddHeader(&menu, "No SD card or GC Loader found.");
	MenuSelect(&menu, 0);
}

static bool list_dir(const char *select)
{
	DIR *dir = opendir(cwd);
	if (!dir)
		return false;

	free_names();
	names = malloc(MAX_ENTRIES * sizeof *names);

	struct dirent *de;
	while (names && name_count < MAX_ENTRIES && (de = readdir(dir))) {
		if (de->d_name[0] == '.')
			continue;

		bool is_dir = de->d_type == DT_DIR;
		if (de->d_type == DT_UNKNOWN) {
			char path[1400];
			struct stat st;
			snprintf(path, sizeof path, "%s%s", cwd, de->d_name);
			is_dir = stat(path, &st) == 0 && S_ISDIR(st.st_mode);
		}
		if (!is_dir && !picker->match(de->d_name))
			continue;

		size_t len = strlen(de->d_name);
		char *name = malloc(len + 2);
		if (!name)
			break;
		memcpy(name, de->d_name, len);
		name[len] = is_dir ? '/' : '\0';
		name[len + 1] = '\0';
		names[name_count++] = name;
	}
	closedir(dir);

	if (name_count)
		qsort(names, name_count, sizeof *names, compare_entries);

	MenuClear(&menu);
	snprintf(menu.title, sizeof menu.title, "%s", picker->title);
	snprintf(menu.subtitle, sizeof menu.subtitle, "%s", cwd);
	snprintf(menu.hint, sizeof menu.hint, "A:open B:back");
	snprintf(menu.empty, sizeof menu.empty, "%s", picker->empty);

	menu_item_t *up = MenuAdd(&menu, "..", ID_PARENT);
	if (up)
		up->icon = ICON_FOLDER;
	unsigned want = 1;
	for (unsigned i = 0; i < name_count; i++) {
		menu_item_t *it = MenuAdd(&menu, names[i], i);
		if (it)
			it->icon = names[i][strlen(names[i]) - 1] == '/' ? ICON_FOLDER : ICON_NONE;
		if (select && !strcmp(names[i], select))
			want = i + 1;
	}
	MenuSelect(&menu, name_count ? want : 0);
	return true;
}

static void enter_dir(const char *path, const char *select)
{
	char old[sizeof cwd];
	snprintf(old, sizeof old, "%s", cwd);
	snprintf(cwd, sizeof cwd, "%s", path);
	if (!list_dir(select)) {
		snprintf(cwd, sizeof cwd, "%s", old);
		MenuStatus(&menu, "Can't open %s", path);
	}
}

static void go_up(void)
{
	size_t len = strlen(cwd);
	char *root = strstr(cwd, ":/");
	if (!root || (size_t)(root + 2 - cwd) >= len) {
		list_devices();
		return;
	}

	char child[256];
	cwd[len - 1] = '\0';
	char *slash = strrchr(cwd, '/');
	snprintf(child, sizeof child, "%s/", slash + 1);
	slash[1] = '\0';

	char path[sizeof cwd];
	snprintf(path, sizeof path, "%s", cwd);
	enter_dir(path, child);
}

void FilePickerOpen(const file_picker_t *p, const char *dir)
{
	picker = p;
	UIInputFlush();
	if (dir && dir[0]) {
		snprintf(cwd, sizeof cwd, "%s", dir);
		if (list_dir(NULL))
			return;
	}
	list_devices();
}

void FilePickerClose(void)
{
	free_names();
	MenuFree(&menu);
}

menu_t *FilePickerMenu(void)
{
	return &menu;
}

int FilePickerUpdate(unsigned pressed, char *path, unsigned path_size)
{
	MenuNavigate(&menu, pressed);

	if (pressed & UI_B) {
		if (!cwd[0])
			return -1;
		go_up();
		return 0;
	}

	menu_item_t *it = MenuSelected(&menu);
	if (!(pressed & UI_A) || !it)
		return 0;

	if (it->id == ID_PARENT) {
		go_up();
	} else if (it->id >= ID_DEVICE) {
		char dir[sizeof cwd];
		snprintf(dir, sizeof dir, "%s:/", StorageDevice(it->id - ID_DEVICE)->name);
		enter_dir(dir, NULL);
	} else if (it->id >= 0 && (unsigned)it->id < name_count) {
		const char *name = names[it->id];
		char full[sizeof cwd + 256];
		snprintf(full, sizeof full, "%s%s", cwd, name);
		if (name[strlen(name) - 1] == '/') {
			enter_dir(full, NULL);
		} else {
			snprintf(path, path_size, "%s", full);
			return 1;
		}
	}
	return 0;
}
