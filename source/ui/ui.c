/* SPDX-License-Identifier: WTFPL */
/*
 * SameBoy GC: the menu screens — ROM browser, in-game menu and settings.
 *
 * Copyright (c) 2026 SameBoy GC contributors.
 */

#include <dirent.h>
#include <ctype.h>
#include <time.h>
#include "library.h"
#include "covers.h"
#include "connect.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>

#include "build_options.h"
#include "ui.h"
#include "menu.h"
#include "ui_draw.h"
#include "ui_input.h"
#include "emu.h"
#include "features/features.h"
#include "features/feat_menu.h"
#include "gbp_mode.h"
#include "romfile.h"
#include "settings.h"
#include "storage.h"
#include "file_picker.h"
#include "movie.h"
#include "cli.h"
#include "help.h"

#define MAX_ENTRIES 4096

enum screen { SCREEN_NONE, SCREEN_BROWSER, SCREEN_GAME_MENU, SCREEN_SETTINGS, SCREEN_CHEATS, SCREEN_MOVIE,
              SCREEN_IMPORT, SCREEN_IMPORTED, SCREEN_CONNECT };

static enum screen screen, settings_return;
static menu_t menu;

/* ---- Browser ---------------------------------------------------------- */

enum { ID_PARENT = -2, ID_SETTINGS = -3, ID_RESCAN = -4, ID_GBP = -5, ID_LIBRARY = -6, ID_CONNECT = -7, ID_HISTORY = -100, ID_DEVICE = 5000 };

static bool library;
static int return_id;
static uint16_t thumbnail[THUMB_W * THUMB_H];
static unsigned preview_slot;

/* State files remain compatible with SameBoy. Previews are optional sidecars. */
static bool state_name(char *out, size_t cap, const char *rom, unsigned slot)
{
	const char *dot = strrchr(rom, '.');
	if (!dot || dot - rom > 1023)
		return false;
	return snprintf(out, cap, "%.*s.s%u", (int)(dot - rom), rom, slot % 10) < (int)cap;
}

static void save_preview(unsigned slot)
{
	char path[1100];
	if (!state_name(path, sizeof path, EmuPath(), slot))
		return;
	strcat(path, ".thumb");
	EmuThumbnail(thumbnail, THUMB_W, THUMB_H);
	if (!StorageWriteFile(path, thumbnail, sizeof thumbnail))
		remove(path);
}

static void preview(const char *rom, unsigned slot)
{
	char path[1100];
	struct stat st;
	menu.thumbnail = NULL;
	preview_slot = 0;
	if (!state_name(path, sizeof path, rom, slot) || stat(path, &st))
		return;
	char date[32] = "Time unknown";
	struct tm *tm = localtime(&st.st_mtime);
	if (tm)
		strftime(date, sizeof date, "%Y-%m-%d %H:%M", tm);
	snprintf(menu.preview_text, sizeof menu.preview_text, "Slot %u  %s", slot % 10, date);
	preview_slot = slot;
	strcat(path, ".thumb");
	FILE *f = fopen(path, "rb");
	if (f) {
		if (fread(thumbnail, sizeof thumbnail, 1, f) == 1)
			menu.thumbnail = thumbnail;
		fclose(f);
	}
}

static void latest_preview(void)
{
	time_t newest = 0;
	unsigned latest = 0;
	preview_slot = 0;
	for (unsigned i = 1; i <= EMU_STATE_SLOTS; i++) {
		char path[1100];
		struct stat st;
		if (state_name(path, sizeof path, LibraryPath(0), i) && !stat(path, &st) &&
		    (!latest || st.st_mtime > newest)) {
			latest = i;
			newest = st.st_mtime;
		}
	}
	if (latest)
		preview(LibraryPath(0), latest);
}

static unsigned pending_slot;
static char cwd[1024];          /* "" is the device list */
static char **names;            /* directory entries; item id indexes this */
static unsigned name_count;
static char pending_load[1100]; /* loaded on the frame after "Loading" shows */

static void free_names(void)
{
	CoversFree();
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

static void list_library(void)
{
	free_names();
	library = true;
	MenuClear(&menu);
	snprintf(menu.title, sizeof menu.title, "Library");
	snprintf(menu.subtitle, sizeof menu.subtitle, "Recent and favourites");
	snprintf(menu.hint, sizeof menu.hint, "A:play B:back X:favourite");
	for (unsigned i = 0; i < LIBRARY_COUNT; i++) {
		if (i == RECENT_COUNT)
			MenuAddHeader(&menu, "Favourites");
		const char *path = LibraryPath(i);
		if (!*path)
			continue;
		const char *name = strrchr(path, '/');
		menu_item_t *it = MenuAdd(&menu, name ? name + 1 : path, ID_HISTORY - (int)i);
		if (it) {
			it->icon = ICON_CART;
			it->help = path;
			if (!i)
				snprintf(it->value, sizeof it->value, "Continue");
		}
	}
	MenuAdd(&menu, "Back", ID_PARENT);
	latest_preview();
	MenuSelect(&menu, 0);
}

static void list_devices(void)
{
	library = false;
	free_names();
	cwd[0] = '\0';
	MenuClear(&menu);
	snprintf(menu.title, sizeof menu.title, "SameBoy GC");
	snprintf(menu.subtitle, sizeof menu.subtitle, "Choose a device");
	snprintf(menu.hint, sizeof menu.hint, "A:open Start:settings");

	if (*LibraryPath(0)) {
		latest_preview();
		menu_item_t *last = MenuAdd(&menu, "Continue playing", ID_HISTORY);
		if (last) {
			last->icon = ICON_RESUME;
			last->help = LibraryPath(0);
		}
	}
	if (StorageMountedCount() || *LibraryPath(0)) {
		menu_item_t *collection = MenuAdd(&menu, "Recent and favourites", ID_LIBRARY);
		if (collection)
			collection->icon = ICON_FOLDER;
	}
	for (unsigned i = 0; i < StorageDeviceCount(); i++) {
		const storage_device_t *d = StorageDevice(i);
		if (!d->mounted)
			continue;
		menu_item_t *it = MenuAdd(&menu, d->label, ID_DEVICE + i);
		if (it) {
			it->icon = ICON_DEVICE;
			snprintf(it->value, sizeof it->value, "%s:", d->name);
		}
	}

	if (GBPModeAvailable()) {
		menu_item_t *it = MenuAdd(&menu, "Game Boy Player", ID_GBP);
		if (it) {
			it->icon = ICON_CART;
			it->help = "Plays the cartridge in the Game Boy Player.";
			snprintf(it->value, sizeof it->value, "cartridge");
		}
	}

	if (!StorageMountedCount() && !GBPModeAvailable())
		snprintf(menu.note, sizeof menu.note, "No SD card, GC Loader or FlippyDrive found.");
	MenuAddHeader(&menu, "");
	menu_item_t *it = MenuAdd(&menu, "Settings", ID_SETTINGS);
	if (it)
		it->icon = ICON_SETTINGS;
	it = MenuAdd(&menu, "Artwork and updates", ID_CONNECT);
	if (it)
		it->icon = ICON_IMPORT;
	it = MenuAdd(&menu, "Rescan devices", ID_RESCAN);
	if (it) {
		it->icon = ICON_RESET;
		it->help = StorageMountedCount() ? "Looks again for SD cards and drives you plugged in." : "No drive detected. Insert a card and press A to retry.";
	}
	if (!StorageMountedCount() && !GBPModeAvailable() && menu.count)
		MenuSelect(&menu, menu.count - 1);
	else
		MenuSelect(&menu, 0);
}

/* Lists cwd; selects `select` if it is there. Returns false if unreadable. */
static bool list_dir(const char *select)
{
	DIR *dir = opendir(cwd);
	if (!dir)
		return false;

	library = false;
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
#ifndef SBGC_TESTDISK
		if (!is_dir && !RomFileIsRom(de->d_name))
			continue;
#endif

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
	snprintf(menu.title, sizeof menu.title, "SameBoy GC");
	snprintf(menu.subtitle, sizeof menu.subtitle, "%s", cwd);
	snprintf(menu.hint, sizeof menu.hint, "A:open B:back X:star Y:library Start:settings");
	snprintf(menu.empty, sizeof menu.empty, "No Game Boy ROMs here.");

	menu_item_t *up = MenuAdd(&menu, "..", ID_PARENT);
	if (up)
		up->icon = ICON_FOLDER;
	unsigned want = 1;
	for (unsigned i = 0; i < name_count; i++) {
		menu_item_t *it = MenuAdd(&menu, names[i], i);
		if (it)
			it->icon = names[i][strlen(names[i]) - 1] == '/' ? ICON_FOLDER
			         : RomFileIsRom(names[i]) ? ICON_CART : ICON_NONE;
		if (it && it->icon == ICON_CART) {
			const char *ext = strrchr(names[i], '.');
			char full[1400];
			snprintf(full, sizeof full, "%s%s", cwd, names[i]);
			const char *badge = !ext ? "" : !strcasecmp(ext, ".gbc") ? "GBC" :
				!strcasecmp(ext, ".sgb") ? "SGB" : !strcasecmp(ext, ".zip") ? "ZIP" : "GB";
			snprintf(it->value, sizeof it->value, "%s%s", LibraryFavourite(full) ? "* " : "", badge);
			it->help = "Left/Right jump by letter. Starred games appear in the library.";
		}
#ifdef SBGC_TESTDISK
		/* Test builds also show other files (saves, settings) with their size. */
		if (it && names[i][strlen(names[i]) - 1] != '/' && !RomFileIsRom(names[i])) {
			char path[1400];
			struct stat st;
			snprintf(path, sizeof path, "%s%s", cwd, names[i]);
			it->dim = true;
			if (stat(path, &st) == 0)
				snprintf(it->value, sizeof it->value, "%ld", (long)st.st_size);
		}
#endif
		if (select && !strcmp(names[i], select))
			want = i + 1;
	}
	MenuSelect(&menu, name_count ? want : 0);

	snprintf(settings.last_dir, sizeof settings.last_dir, "%s", cwd);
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
	/* "carda:/a/b/" -> "carda:/a/", selecting "b/". */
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

void UIOpenBrowser(void)
{
	screen = SCREEN_BROWSER;
	library = false;
	UIInputFlush();

	if (settings.last_dir[0]) {
		char path[sizeof cwd];
		snprintf(path, sizeof path, "%s", settings.last_dir);
		snprintf(cwd, sizeof cwd, "%s", path);
		if (list_dir(settings.last_file))
			return;
	}

	/* With a single device, skip the device list (unless it also offers
	 * the Game Boy Player). */
	if (StorageMountedCount() == 1 && !GBPModeAvailable()) {
		for (unsigned i = 0; i < StorageDeviceCount(); i++) {
			const storage_device_t *d = StorageDevice(i);
			if (d->mounted) {
				snprintf(cwd, sizeof cwd, "%s:/", d->name);
				if (list_dir(NULL))
					return;
			}
		}
	}

	list_devices();
}

static void open_settings(enum screen from);

static void load_rom(const char *path)
{
	if (strlen(path) >= 1024) {
		MenuStatus(&menu, "Path too long. Move the ROM closer to the root.");
		return;
	}
	size_t size;
	uint8_t *rom = RomFileLoad(path, &size);
	if (!rom) {
		MenuStatus(&menu, "Read failed. A retries. Check the card or rescan devices.");
		return;
	}

	CoversFree();
	if (!EmuLoad(path, rom, size)) {
		MenuStatus(&menu, "Couldn't start that ROM.");
		return;
	}

	CoversPlay(path);
	const char *slash = strrchr(path, '/');
	if (slash)
		snprintf(settings.last_dir, sizeof settings.last_dir, "%.*s", (int)(slash + 1 - path), path);
	snprintf(settings.last_file, sizeof settings.last_file, "%s", slash ? slash + 1 : path);
	bool saved = SettingsSave();
	if (!LibraryPlayed(path) || !saved)
		OSDNotify("Could not save library or settings");
	if (pending_slot && !EmuLoadState(pending_slot))
		OSDNotify("State unavailable - loaded cartridge save");
	free_names();
	MenuFree(&menu);
	screen = SCREEN_NONE;
	UIInputFlush();
}

static void browser_update(unsigned pressed)
{
	if (pending_load[0]) {
		char path[sizeof pending_load];
		snprintf(path, sizeof path, "%s", pending_load);
		pending_load[0] = '\0';
		load_rom(path);
		pending_slot = 0;
		return;
	}

	bool folder = !library && cwd[0];
	bool grid = folder && BrowserLayout() == 1;
	if (grid)
		CoversMove(&menu, pressed);
	if (folder && !grid && name_count && (pressed & (UI_LEFT | UI_RIGHT))) {
		int step = pressed & UI_LEFT ? -1 : 1;
		int index = (int)menu.sel - 1;
		int letter = index >= 0 ? toupper((unsigned char)names[index][0]) : -1;
		for (unsigned n = 0; n < name_count; n++) {
			index = (index + step + (int)name_count) % (int)name_count;
			if (toupper((unsigned char)names[index][0]) != letter)
				break;
		}
		while (index > 0 && toupper((unsigned char)names[index - 1][0]) == toupper((unsigned char)names[index][0]))
			index--;
		MenuSelect(&menu, index + 1);
		return;
	}
	if (!grid)
		MenuNavigate(&menu, pressed);
	menu_item_t *selected = MenuSelected(&menu);
	if ((selected && selected->id == ID_CONNECT && (pressed & UI_A)) ||
	    (folder && (pressed & UI_Z) && UIInputDevice() == UI_PAD)) {
		return_id = selected ? selected->id : ID_PARENT;
		const char *rom = selected && selected->icon == ICON_CART && selected->id >= 0
		                ? names[selected->id] : NULL;
		screen = SCREEN_CONNECT;
		CoversFree();
		ConnectOpen(&menu, names, name_count, rom);
		return;
	}
	if (pressed & UI_Y) {
		list_library();
		return;
	}
	if (UIInputDevice() != UI_PAD && (pressed & UI_Z) && selected &&
	    !(selected->id == ID_HISTORY && preview_slot))
		pressed |= UI_X;
	if ((pressed & UI_X) && selected && (selected->id <= ID_HISTORY ||
	    (selected->id >= 0 && (unsigned)selected->id < name_count && selected->icon == ICON_CART))) {
		char full[1400];
		if (selected->id <= ID_HISTORY)
			snprintf(full, sizeof full, "%s", LibraryPath(ID_HISTORY - selected->id));
		else
			snprintf(full, sizeof full, "%s%s", cwd, names[selected->id]);
		if (!LibraryToggle(full))
			MenuStatus(&menu, "Could not save favourites. Check space and the 16 game limit.");
		else if (library)
			list_library();
		else if (cwd[0])
			list_dir(strrchr(full, '/') + 1);
		else
			list_devices();
		return;
	}
	if (library && ((pressed & UI_B) || ((pressed & UI_A) && selected && selected->id == ID_PARENT))) {
		if (!cwd[0] || !list_dir(settings.last_file))
			list_devices();
		return;
	}

	if (pressed & UI_START) {
		open_settings(SCREEN_BROWSER);
		return;
	}

	if (pressed & UI_B) {
		if (cwd[0])
			go_up();
		return;
	}

	menu_item_t *it = MenuSelected(&menu);
	if (it && it->id == ID_HISTORY && preview_slot && (pressed & UI_Z))
		pending_slot = preview_slot;
	else if (!(pressed & UI_A) || !it)
		return;

	if (it->id <= ID_HISTORY) {
		snprintf(pending_load, sizeof pending_load, "%s", LibraryPath(ID_HISTORY - it->id));
		MenuStatus(&menu, "Loading game...");
	} else if (it->id == ID_LIBRARY) {
		list_library();
	} else if (it->id == ID_PARENT) {
		go_up();
	} else if (it->id == ID_SETTINGS) {
		open_settings(SCREEN_BROWSER);
	} else if (it->id == ID_GBP) {
		if (GBPModeStart()) {
			free_names();
			MenuFree(&menu);
			screen = SCREEN_NONE;
			UIInputFlush();
		} else
			MenuStatus(&menu, "The Game Boy Player didn't start.");
	} else if (it->id == ID_RESCAN) {
		StorageRescan();
		LibraryInit();
		GBPModeProbe();
		list_devices();
		MenuStatus(&menu, "%u device(s) found.", StorageMountedCount());
	} else if (it->id >= ID_DEVICE) {
		char path[sizeof cwd];
		snprintf(path, sizeof path, "%s:/", StorageDevice(it->id - ID_DEVICE)->name);
		enter_dir(path, NULL);
	} else if (it->id >= 0 && (unsigned)it->id < name_count) {
		const char *name = names[it->id];
		char path[sizeof pending_load];
		if (snprintf(path, sizeof path, "%s%s", cwd, name) >= (int)sizeof cwd) {
			MenuStatus(&menu, "Path too long.");
			return;
		}
		if (name[strlen(name) - 1] == '/') {
			enter_dir(path, NULL);
		} else if (RomFileIsRom(name)) {
			snprintf(pending_load, sizeof pending_load, "%s", path);
			MenuStatus(&menu, "Loading %s ...", name);
		}
	}
}

/* ---- In-game menu ----------------------------------------------------- */

enum { ID_RESUME, ID_RESET, ID_SAVE, ID_LOAD, ID_GAME_SETTINGS, ID_QUIT, ID_GBP_POWER, ID_GBP_CROP,
       ID_SCREENSHOT, ID_RECORD, ID_CHEATS, ID_MOVIE, ID_DIAGNOSTICS, ID_AUTO_LCD };

static unsigned slot = 1;
static int confirm = -1;

static bool confirmed(int action, const char *prompt)
{
	if (confirm == action && menu.status_frames) {
		confirm = -1;
		return true;
	}
	confirm = action;
	MenuStatus(&menu, "%s  A:confirm  B:cancel", prompt);
	return false;
}

static void select_id(unsigned id)
{
	for (unsigned i = 0; i < menu.count; i++)
		if (menu.items[i].id == (int)id && !menu.items[i].header)
			menu.sel = i;
}

static menu_item_t *add(const char *label, int id, int icon, const char *help)
{
	menu_item_t *it = MenuAdd(&menu, label, id);
	if (it) {
		it->icon = icon;
		it->help = help;
	}
	return it;
}

static menu_item_t *add_joined(const char *label, int id, int icon, const char *help)
{
	menu_item_t *it = MenuAddJoined(&menu, label, id);
	if (it) {
		it->icon = icon;
		it->help = help;
	}
	return it;
}

/* The in-game menu in Game Boy Player mode: no save states (the game runs
 * on the hardware), power and crop instead. */
static void build_gbp_menu(unsigned select_id_)
{
	MenuClear(&menu);
	snprintf(menu.title, sizeof menu.title, "Game Boy Player");
	snprintf(menu.subtitle, sizeof menu.subtitle, "%s", GBPModePowered() ? "Game still running" : GBPModePowerStatus());
	snprintf(menu.hint, sizeof menu.hint, "A:select B:resume");
	GBPModeDescribe(menu.note, sizeof menu.note);
	menu.clock = true;

	/* Resume has no help line, so the status (menu.note) shows on opening. */
	add("Resume", ID_RESUME, ICON_RESUME, NULL);
	add("Reset", ID_RESET, ICON_RESET, "Restarts the cartridge.");
	add(GBPModePowered() ? "Power off" : "Power on", ID_GBP_POWER, ICON_POWER,
	    "Switches the Game Boy Player off or on, e.g. to swap cartridges.");
	MenuAddHeader(&menu, "");
	menu_item_t *it = add("Game Boy crop", ID_GBP_CROP, ICON_CROP,
	                      "In GB mode, show only the 160x144 Game Boy picture.");
	if (it)
		snprintf(it->value, sizeof it->value, "\x11 %s \x10", gbp_mode_crop_names[gbp_mode_crop]);
	it = add("Match cartridge LCD", ID_AUTO_LCD, ICON_CART, "Use GBC colour for GB mode and GBA colour for GBA mode.");
	if (it)
		snprintf(it->value, sizeof it->value, "%s", settings.gbp_lcd ? "Auto" : "Off");
	add("Live diagnostics", ID_DIAGNOSTICS, ICON_DEVICE, NULL);
	add("Settings", ID_GAME_SETTINGS, ICON_SETTINGS, "Picture, sound, controls and more.");
	add("Quit to ROM browser", ID_QUIT, ICON_QUIT, "Stops the Game Boy Player and goes back to the list.");

	select_id(select_id_);
}

static void build_game_menu(unsigned select_id_)
{
	if (GBPModeActive()) {
		build_gbp_menu(select_id_);
		return;
	}

	/* The ROM's file name, without its extension, as the title. */
	const char *path = EmuPath();
	const char *slash = strrchr(path, '/');
	MenuClear(&menu);
	snprintf(menu.title, sizeof menu.title, "%s", slash ? slash + 1 : (path[0] ? path : EmuTitle()));
	char *dot = strrchr(menu.title, '.');
	if (dot && dot != menu.title)
		*dot = '\0';
	/* No-Intro tags such as " (USA, Europe) (Rev 1)" don't fit the band. */
	char *tags = strstr(menu.title, " (");
	if (tags && tags != menu.title)
		*tags = '\0';
	snprintf(menu.subtitle, sizeof menu.subtitle, "Paused");
	snprintf(menu.hint, sizeof menu.hint, "A:select B:resume \x11\x10:slot");
	/* For speedrun verification: the ROM file's SHA-1. */
	snprintf(menu.note, sizeof menu.note, "SHA-1 %s", EmuROMHash());
	menu.clock = true;

	/* Resume has no help line, so the SHA-1 (menu.note) shows on opening. */
	add("Resume", ID_RESUME, ICON_RESUME, NULL);
	add("Reset", ID_RESET, ICON_RESET, "Restarts the game, as switching the Game Boy off and on.");
	MenuAddHeader(&menu, "");

	bool used = EmuStateExists(slot);
	preview(EmuPath(), slot);
	menu_item_t *it = add("Save state", ID_SAVE, ICON_SAVE, "Saves to the slot shown. Left/Right change the slot.");
	if (it)
		snprintf(it->value, sizeof it->value, "\x11 Slot %u%s \x10", slot % 10, used ? " used" : "");
	it = add("Load state", ID_LOAD, ICON_LOAD,
	         used ? "Loads the slot shown. Left/Right change the slot." : "This slot is empty. Left/Right change the slot.");
	if (it) {
		it->dim = !used;
		snprintf(it->value, sizeof it->value, "\x11 Slot %u \x10", slot % 10);
	}
	MenuAddHeader(&menu, "");

	add("Cheats", ID_CHEATS, ICON_CHEATS, "Game Genie and GameShark codes, and a cheat search.");
	add("Screenshot", ID_SCREENSHOT, ICON_CAMERA, "Saves a PNG in apps/sameboy-gc/screenshots.");
	if (FeaturesRecording())
		add_joined("Stop rec", ID_RECORD, ICON_RECORD, "Stops recording and saves the WAV.");
	else
		add_joined("Record", ID_RECORD, ICON_RECORD, "Records the sound to a WAV in apps/sameboy-gc/recordings.");
	if (EmuMoviePlaying())
		add_joined("Stop movie", ID_MOVIE, ICON_MOVIE, "Stops the movie; you play from here.");
	else
		add_joined("Movie", ID_MOVIE, ICON_MOVIE, "Plays a TAS movie (.bk2, .txt) from beside the game.");
	add("Settings", ID_GAME_SETTINGS, ICON_SETTINGS, "Picture, sound, controls and more.");
	add("Quit to ROM browser", ID_QUIT, ICON_QUIT, "Back to the list of games. The game's save is written.");

	select_id(select_id_);
}

void UIOpenGameMenu(void)
{
	confirm = -1;
	screen = SCREEN_GAME_MENU;
	UIInputFlush();
	if (!GBPModeActive())
		EmuPause();
	/* Opening the menu is a good moment to write the battery. */
	int saved = EmuSaveBattery();
	build_game_menu(ID_RESUME);
	if (saved > 0)
		MenuStatus(&menu, "Battery save written.");
	else if (saved < 0)
		MenuStatus(&menu, "Couldn't write the battery save!");
}

static void resume(void)
{
	screen = SCREEN_NONE;
	UIInputFlush();
	EmuResume();
}

/* ---- Movie picker (movie.c) ------------------------------------------- */

static const file_picker_t movie_picker = {
	.title = "Play movie",
	.empty = "No movies here (.txt, .txt.gz, .bk2).",
	.match = MovieIsMovie,
};

static void open_movie_picker(void)
{
	if (EmuMoviePlaying()) {
		EmuStopMovie();
		build_game_menu(ID_MOVIE);
		MenuStatus(&menu, "Movie stopped.");
		return;
	}

	/* Start beside the game. */
	char dir[1024];
	snprintf(dir, sizeof dir, "%s", EmuPath());
	char *slash = strrchr(dir, '/');
	if (slash)
		slash[1] = '\0';
	else
		dir[0] = '\0';

	screen = SCREEN_MOVIE;
	FilePickerOpen(&movie_picker, dir);
}

static void movie_update(unsigned pressed)
{
	char path[1400], error[64];
	int result = FilePickerUpdate(pressed, path, sizeof path);

	if (result < 0) {
		FilePickerClose();
		screen = SCREEN_GAME_MENU;
		build_game_menu(ID_MOVIE);
	} else if (result > 0) {
		if (EmuPlayMovie(path, error, sizeof error)) {
			FilePickerClose();
			resume();
		} else
			MenuStatus(FilePickerMenu(), "%s", error);
	}
}

static void game_menu_update(unsigned pressed)
{
	if (confirm >= 0 && (pressed & ~UI_A)) {
		confirm = -1;
		menu.status_frames = 0;
		if (pressed & UI_B)
			return;
	}
	MenuNavigate(&menu, pressed);

	if (pressed & (UI_B | UI_START)) {
		resume();
		return;
	}

	menu_item_t *it = MenuSelected(&menu);
	if (!it)
		return;

	if (GBPModeActive()) {
		if (it->id == ID_GBP_CROP && (pressed & (UI_LEFT | UI_RIGHT | UI_A))) {
			int dir = (pressed & UI_LEFT) ? -1 : 1;
			gbp_mode_crop = (gbp_mode_crop + dir + GBP_CROP_COUNT) % GBP_CROP_COUNT;
			build_game_menu(ID_GBP_CROP);
			return;
		}
		if (!(pressed & UI_A))
			return;
		switch (it->id) {
			case ID_RESET:
				if (GBPModeSignalLost()) {
					if (!confirmed(ID_RESET, "Reconnect and restart cartridge?"))
						return;
					GBPModeStop();
					if (!GBPModeStart()) {
						list_devices();
						screen = SCREEN_BROWSER;
						MenuStatus(&menu, "Player unavailable. Check the connection and rescan.");
						return;
					}
				} else
					GBPModeReset();
				resume();
				return;
			case ID_AUTO_LCD:
				settings.gbp_lcd = !settings.gbp_lcd;
				EmuApplySettings();
				GBPModeApplySettings();
				build_game_menu(ID_AUTO_LCD);
				if (!SettingsSave())
					MenuStatus(&menu, "Could not save settings");
				return;
			case ID_GBP_POWER:
				if (GBPModePowered() && !confirmed(ID_GBP_POWER, "Power off cartridge?"))
					return;
				GBPModeSetPower(!GBPModePowered());
				build_game_menu(ID_GBP_POWER);
				return;
			case ID_QUIT:
				if (GBPModePowered() && !confirmed(ID_QUIT, "Stop cartridge and exit?"))
					return;
				GBPModeStop();
				UIOpenBrowser();
				return;
			default: break; /* Resume and Settings as for a game */
		}
	}

	if ((it->id == ID_SAVE || it->id == ID_LOAD) && (pressed & (UI_LEFT | UI_RIGHT))) {
		slot = (pressed & UI_LEFT) ? (slot + EMU_STATE_SLOTS - 2) % EMU_STATE_SLOTS + 1
		                           : slot % EMU_STATE_SLOTS + 1;
		build_game_menu(it->id);
		return;
	}

	if (!(pressed & UI_A))
		return;

	switch (it->id) {
		case ID_RESUME:
			resume();
			break;
		case ID_RESET:
			EmuReset();
			resume();
			break;
		case ID_SAVE: {
			if (EmuStateExists(slot) && !confirmed(ID_SAVE, "Overwrite this state?"))
				return;
			bool ok = EmuSaveState(slot);
			if (ok)
				save_preview(slot);
			build_game_menu(ID_SAVE);
			if (ok) MenuStatus(&menu, "Saved state to slot %u.", slot % 10);
			else    MenuStatus(&menu, "Couldn't save the state.");
			break;
		}
		case ID_LOAD:
			if (EmuLoadState(slot)) {
				resume();
			} else
				MenuStatus(&menu, EmuStateExists(slot) ? "Couldn't load that state." : "Slot %u is empty.", slot % 10);
			break;
		case ID_GAME_SETTINGS:
			open_settings(SCREEN_GAME_MENU);
			break;
		case ID_CHEATS:
			screen = SCREEN_CHEATS;
			FeatMenuOpenCheats(&menu);
			break;
		case ID_SCREENSHOT: {
			const char *name = FeaturesScreenshot();
			if (name) MenuStatus(&menu, "Saved %s", name);
			else      MenuStatus(&menu, "Couldn't save the screenshot.");
			break;
		}
		case ID_RECORD: {
			bool was = FeaturesRecording();
			bool ok = FeaturesToggleRecording();
			build_game_menu(ID_RECORD);
			if (!ok)       MenuStatus(&menu, "Couldn't start recording.");
			else if (was)  MenuStatus(&menu, "Recording saved in " SBGC_DATA_DIR "recordings.");
			else           MenuStatus(&menu, "Recording. Resume to record the game.");
			break;
		}
		case ID_MOVIE:
			open_movie_picker();
			break;
		case ID_QUIT:
			if (EmuSaveBattery() < 0 && !confirmed(ID_QUIT, "Save failed. Discard progress?"))
				return;
			CoversStop();
			EmuUnload();
			UIOpenBrowser();
			break;
	}
}

/* ---- Settings --------------------------------------------------------- */

/* The settings menu's own entries (option entries are table indices). */
#define ID_IMPORT 1000

#define ID_QUICK 1100
#define SETTINGS_PAGE_MORE "More"

static const char *settings_pages[MENU_MAX_PAGES];
static unsigned settings_page_count, settings_page;

static void build_settings(int select)
{
	settings_page_count = OptionsSections(settings_options, settings_option_count,
	                                      settings_pages + 1, MENU_MAX_PAGES - 2);
	settings_pages[0] = "Quick";
	settings_page_count++;
	if (GBPModeActive()) {
		unsigned count = 0;
		for (unsigned i = 0; i < settings_page_count; i++)
			if (strcmp(settings_pages[i], "Game Boy"))
				settings_pages[count++] = settings_pages[i];
		settings_page_count = count;
	}
	settings_pages[settings_page_count++] = SETTINGS_PAGE_MORE;
	if (settings_page >= settings_page_count)
		settings_page = 0;

	MenuClear(&menu);
	snprintf(menu.title, sizeof menu.title, "Settings");
	snprintf(menu.subtitle, sizeof menu.subtitle, "now %s", settings_active_video);
	for (unsigned i = 0; i < settings_page_count; i++)
		menu.pages[i] = settings_pages[i];
	menu.page_count = settings_page_count;
	menu.page = settings_page;

	const char *page = settings_pages[settings_page];
	if (!strcmp(page, "Quick")) {
		for (unsigned i = 0; i < QUICK_COUNT; i++)
			add(quick_names[i], ID_QUICK + i, ICON_SETTINGS, quick_help[i]);
		snprintf(menu.hint, sizeof menu.hint, "A:apply L/R:advanced B:back");
	} else if (!strcmp(page, SETTINGS_PAGE_MORE)) {
		add("Import GBI .cli file...", ID_IMPORT, ICON_IMPORT,
		    "Copies the settings from a Game Boy Interface .cli file.");
	} else {
		for (unsigned i = 0; i < settings_option_count; i++) {
			const option_t *o = &settings_options[i];
			if ((o->available && !o->available()) || strcmp(o->section, page))
				continue;
			if (GBPModeActive() && (o->value == &settings.run_ahead || o->value == &settings.rumble ||
			    o->value == &settings.highpass || o->value == &settings.interference ||
			    !strncmp(o->key, "map_fast", 8) || !strcmp(o->key, "map_rewind") ||
			    !strcmp(o->key, "map_slow_motion") || !strcmp(o->key, "map_screenshot") ||
			    !strcmp(o->key, "map_record")))
				continue;
			menu_item_t *it = MenuAdd(&menu, o->label, i);
			int limit = o->value == &settings.run_ahead ? EmuRunAheadLimit() : -1;
			if (it && limit >= 0)
				snprintf(it->value, sizeof it->value, "\x11 %s (max %s) \x10",
					o->names[*o->value], o->names[limit]);
			else if (it)
				snprintf(it->value, sizeof it->value, "\x11 %s \x10", OptionsValueName(o));
		}
	}

	MenuSelect(&menu, 0);
	if (select >= 0)
		select_id(select);
}

/* The help line: what the selected setting does, and when it applies. */
static void settings_hint(void)
{
	menu_item_t *it = MenuSelected(&menu);
	if (it && it->id >= ID_QUICK)
		return;
	snprintf(menu.hint, sizeof menu.hint, "\x11\x10:change B:back");
	menu.note[0] = '\0';
	if (it && it->id >= 0 && it->id < (int)settings_option_count) {
		const option_t *o = &settings_options[it->id];
		const char *help = OptionsHelp(o->key), *when = "";
		switch (o->apply) {
			case APPLY_RESTART: when = " Next launch."; break;
			case APPLY_RESET:   when = " On reset.";    break;
		}
		snprintf(menu.note, sizeof menu.note, "%s%s", help ? help : "", when);
	}
}

static void open_settings(enum screen from)
{
	settings_return = from;
	screen = SCREEN_SETTINGS;
	build_settings(-1);
	settings_hint();
}

void UIOpenSettingsPage(unsigned page)
{
	settings_page = page;
	open_settings(screen == SCREEN_NONE ? SCREEN_BROWSER : screen);
}

/* Whether a setting that takes effect at the next launch changed. */
static bool restart_changed(const settings_t *before)
{
	for (unsigned i = 0; i < settings_option_count; i++) {
		const option_t *o = &settings_options[i];
		if (o->apply != APPLY_RESTART)
			continue;
		const int *was = (const int *)((const char *)before + ((const char *)o->value - (const char *)&settings));
		if (*was != *o->value)
			return true;
	}
	return false;
}

/* ---- GBI .cli import (libgcfrontend cli.h) ---------------------------- */

static bool is_cli(const char *name)
{
	size_t n = strlen(name);
	return n > 4 && !strcasecmp(name + n - 4, ".cli");
}

static const file_picker_t cli_picker = {
	.title = "Import GBI .cli file",
	.empty = "No .cli files here.",
	.match = is_cli,
};

static void open_import(void)
{
	/* Start in apps/sameboy-gc/ on the boot device. */
	const char *dir = SettingsDir();
	screen = SCREEN_IMPORT;
	FilePickerOpen(&cli_picker, dir ? dir : "");
}

static void import_note(void *user, bool applied, const char *arg, const char *detail)
{
	/* The argument, then what became of it on a line of its own (the
	 * menu doesn't wrap). */
	char line[96];
	snprintf(line, sizeof line, "%c %s", applied ? '+' : '-', arg);
	menu_item_t *it = MenuAddHeader(&menu, line);
	if (it)
		it->dim = !applied;
	snprintf(line, sizeof line, "    %s", detail);
	it = MenuAddHeader(&menu, line);
	if (it)
		it->dim = !applied;
}

static void do_import(const char *path)
{
	static char text[4096];
	size_t len = 0;
	FILE *f = fopen(path, "rb");
	if (f) {
		len = fread(text, 1, sizeof text, f);
		fclose(f);
	}

	const char *name = strrchr(path, '/') ? strrchr(path, '/') + 1 : path;
	settings_t before = settings;
	MenuClear(&menu);
	snprintf(menu.title, sizeof menu.title, "Imported");
	snprintf(menu.hint, sizeof menu.hint, "A/B:back to settings");
	MenuAddHeader(&menu, name);
	if (!f) {
		MenuAddHeader(&menu, "Couldn't read the file.");
		return;
	}
	cli_result_t r = CLIImport(settings_options, settings_option_count, name, text, len, import_note, NULL);
	snprintf(menu.subtitle, sizeof menu.subtitle, "%u applied, %u ignored", r.applied, r.ignored);
	if (restart_changed(&before))
		snprintf(menu.hint, sizeof menu.hint, "A/B:back (video mode: next launch)");
	EmuApplySettings();
	if (GBPModeActive())
		GBPModeApplySettings();
	MenuSelect(&menu, 0);
}

static void import_update(unsigned pressed)
{
	char path[1400];
	int result = FilePickerUpdate(pressed, path, sizeof path);

	if (result < 0) {
		FilePickerClose();
		screen = SCREEN_SETTINGS;
		build_settings(ID_IMPORT);
		settings_hint();
	} else if (result > 0) {
		FilePickerClose();
		do_import(path);
		screen = SCREEN_IMPORTED;
	}
}

static void imported_update(unsigned pressed)
{
	MenuNavigate(&menu, pressed);
	if (pressed & (UI_A | UI_B)) {
		screen = SCREEN_SETTINGS;
		build_settings(ID_IMPORT);
		settings_hint();
	}
}

static void settings_update(unsigned pressed)
{
	if (MenuNavigate(&menu, pressed) == MENU_PAGE_CHANGED) {
		settings_page = menu.page;
		build_settings(-1);
		settings_hint();
		return;
	}

	if (pressed & UI_B) {
		bool ok = SettingsSave();
		EmuApplySettings();
		if (GBPModeActive())
			GBPModeApplySettings();
		if (settings_return == SCREEN_GAME_MENU) {
			screen = SCREEN_GAME_MENU;
			build_game_menu(ID_GAME_SETTINGS);
		} else {
			screen = SCREEN_BROWSER;
			if (cwd[0]) {
				char path[sizeof cwd];
				snprintf(path, sizeof path, "%s", cwd);
				enter_dir(path, settings.last_file);
			} else
				list_devices();
		}
		if (!ok)
			MenuStatus(&menu, "Couldn't write settings.ini.");
		return;
	}

	menu_item_t *it = MenuSelected(&menu);
	if (it && it->id >= ID_QUICK && it->id < ID_QUICK + QUICK_COUNT && (pressed & UI_A)) {
		unsigned i = it->id - ID_QUICK;
		PresetsQuick(i);
		if (GBPModeActive())
			settings.gbp_lcd = false;
		EmuApplySettings();
		if (GBPModeActive())
			GBPModeApplySettings();
		MenuStatus(&menu, "%s applied", quick_names[i]);
		return;
	}
	if (it && it->id == ID_IMPORT && (pressed & UI_A)) {
		open_import();
		return;
	}
	if (it && it->id >= 0 && it->id < (int)settings_option_count && (pressed & (UI_LEFT | UI_RIGHT | UI_A))) {
		const option_t *o = &settings_options[it->id];
		int dir = (pressed & UI_LEFT) ? -1 : 1;
		settings_t before = settings;
		*o->value = (*o->value + dir + o->count) % o->count;
		/* A profile or display preset sets a bundle of settings. */
		bool bundle = PresetsOptionChanged(o);
		if (bundle || o->apply == APPLY_LIVE || o->apply == APPLY_SOURCE) {
			EmuApplySettings();
			if (GBPModeActive())
				GBPModeApplySettings();
		}
		build_settings(it->id);
		if (bundle && restart_changed(&before))
			MenuStatus(&menu, "Some of these take effect at the next launch.");
	}

	settings_hint();
}

/* ---- Dispatch --------------------------------------------------------- */

void UIInit(void)
{
	LibraryInit();
	LayoutInit();
	screen = SCREEN_NONE;
}

bool UIActive(void)
{
	return screen != SCREEN_NONE;
}

void UIUpdate(void)
{
	unsigned pressed = UIInputPoll();
	if (screen == SCREEN_BROWSER || screen == SCREEN_CONNECT) {
		const char *key = ConnectCoverPoll();
		if (key && screen == SCREEN_BROWSER && !library && cwd[0])
			CoversDownloaded(key, names, name_count);
	}

	switch (screen) {
		case SCREEN_BROWSER:   browser_update(pressed);   break;
		case SCREEN_CONNECT:
			if (!ConnectUpdate(&menu, pressed)) {
				screen = SCREEN_BROWSER;
				if (!cwd[0] || !list_dir(NULL))
					list_devices();
				for (unsigned i = 0; i < menu.count; i++)
					if (menu.items[i].id == return_id)
						MenuSelect(&menu, i);
				UIInputFlush();
			}
			break;
		case SCREEN_GAME_MENU:
			if (GBPModeActive()) {
				snprintf(menu.subtitle, sizeof menu.subtitle, "%s", !GBPModePowered() ? GBPModePowerStatus() :
				         GBPModeSignalLost() ? "No signal" : "Game still running");
				menu_item_t *item = MenuSelected(&menu);
				if (item && item->id == ID_RESET)
					item->help = GBPModeSignalLost() ? "Reconnects the Player and restarts the cartridge." : "Restarts the cartridge.";
				if (item && item->id == ID_DIAGNOSTICS)
					GBPModeDiagnostics(menu.note, sizeof menu.note);
				else
					GBPModeDescribe(menu.note, sizeof menu.note);
			}
			game_menu_update(pressed);
			break;
		case SCREEN_SETTINGS:  settings_update(pressed);  break;
		case SCREEN_CHEATS:
			if (!FeatMenuUpdate(&menu, pressed)) {
				screen = SCREEN_GAME_MENU;
				build_game_menu(ID_CHEATS);
			}
			break;
		case SCREEN_MOVIE:     movie_update(pressed);     break;
		case SCREEN_IMPORT:    import_update(pressed);    break;
		case SCREEN_IMPORTED:  imported_update(pressed);  break;
		default: break;
	}
}

void UIDraw(void)
{
	bool over_game = (EmuLoaded() || GBPModeActive()) && screen != SCREEN_BROWSER;

	/* The menu's translucent backdrop dims the game. (The frontend's own
	 * faded mode gives wrong colours at present.) */
	if (over_game && GBPModeActive())
		GBPModeDraw(false);
	else if (over_game)
		EmuDrawFrame(false);

	if (screen == SCREEN_NONE)
		return;

	if (screen == SCREEN_BROWSER && !library && cwd[0] && BrowserLayout()) {
		CoversPrepare(&menu, names);
		if (BrowserLayout() != 3) {
			UIDrawBegin();
			CoversDraw(&menu);
			UIDrawEnd();
			return;
		}
	}
	UIDrawBegin();
	menu_item_t *selected = MenuSelected(&menu);
	const uint16_t *thumb = menu.thumbnail;
	if (screen == SCREEN_BROWSER) {
		int device = UIInputDevice();
		const char *star = device == UI_GBA ? "Select" : device == UI_N64 ? "Z" : "X";
		if (selected && selected->id == ID_HISTORY && preview_slot) {
			snprintf(menu.hint, sizeof menu.hint, "A:boot %s:load state %s", device == UI_GBA ? "Select" : "Z",
			         device == UI_PAD ? "X:star" : "B:back");
		} else {
			menu.thumbnail = NULL;
			if (library)
				snprintf(menu.hint, sizeof menu.hint, "A:play B:back %s:star", star);
			else if (cwd[0])
				snprintf(menu.hint, sizeof menu.hint, "A:open B:back %s:star %s", star,
				         device == UI_PAD ? "Y:library Z:art" : "Start:settings");
			else
				snprintf(menu.hint, sizeof menu.hint, "A:open Start:settings");
		}
	} else if (screen != SCREEN_GAME_MENU || !selected || (selected->id != ID_SAVE && selected->id != ID_LOAD))
		menu.thumbnail = NULL;
	MenuDraw(screen == SCREEN_MOVIE || screen == SCREEN_IMPORT ? FilePickerMenu() : &menu, over_game);
	menu.thumbnail = thumb;
	UIDrawEnd();
}
