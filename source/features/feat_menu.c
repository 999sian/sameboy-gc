/* SPDX-License-Identifier: WTFPL */
/*
 * SameBoy GC: the cheat screens — the cheat list, entering a code, and
 * cheat search.
 *
 * Copyright (c) 2026 SameBoy GC contributors.
 */

#include <stdio.h>
#include <string.h>

#include "feat_menu.h"
#include "feat_cheats.h"
#include "emu.h"
#include "ui_input.h"

enum page { PAGE_LIST, PAGE_CODE, PAGE_SEARCH };
static enum page page;

/* ---- The cheat list -------------------------------------------------- */

enum { ID_MASTER = -10, ID_ADD = -11, ID_SEARCH = -12 };

static void select_id(menu_t *m, int id)
{
	for (unsigned i = 0; i < m->count; i++)
		if (m->items[i].id == id && !m->items[i].header) {
			m->sel = i;
			return;
		}
	MenuSelect(m, 0);
}

static void build_list(menu_t *m, int select)
{
	MenuClear(m);
	snprintf(m->title, sizeof m->title, "Cheats");
	snprintf(m->subtitle, sizeof m->subtitle, "%s", EmuTitle());
	snprintf(m->hint, sizeof m->hint, "A:on/off X:delete B:back");

	menu_item_t *it = MenuAdd(m, "Cheats", ID_MASTER);
	if (it)
		it->icon = ICON_CHEATS;
	if (it)
		snprintf(it->value, sizeof it->value, "\x11 %s \x10", FeatCheatsOn() ? "On" : "Off");
	MenuAdd(m, "Add a code ...", ID_ADD);
	MenuAdd(m, "Search for a cheat ...", ID_SEARCH);
	MenuAddHeader(m, "");

	unsigned n = FeatCheatCount();
	MenuAddHeader(m, n ? "Codes" : "No codes yet. (Game Genie or GameShark)");
	for (unsigned i = 0; i < n; i++) {
		const GB_cheat_t *c = FeatCheat(i);
		it = MenuAdd(m, c->description[0] ? c->description : "(no name)", i);
		if (it) {
			snprintf(it->value, sizeof it->value, "%s", c->enabled ? "On" : "Off");
			it->dim = !c->enabled || !FeatCheatsOn();
		}
	}
	select_id(m, select);
}

/* ---- Entering a code ------------------------------------------------- */

#define CODE_LEN 9
static const char digits[] = "_0123456789ABCDEF";
static char code[CODE_LEN + 1];
static unsigned cursor;

static void build_code(menu_t *m)
{
	MenuClear(m);
	snprintf(m->title, sizeof m->title, "Add a code");
	snprintf(m->subtitle, sizeof m->subtitle, "Game Genie or GameShark");
	snprintf(m->hint, sizeof m->hint, "\x11\x10:move \x1E\x1F:digit X:clear A:add B:cancel");

	char line[64];
	int n = 0;
	for (unsigned i = 0; i < CODE_LEN; i++) {
		if (i == cursor)
			n += snprintf(line + n, sizeof line - n, "[%c]", code[i]);
		else
			n += snprintf(line + n, sizeof line - n, " %c ", code[i]);
	}
	MenuAdd(m, line, 0);
	MenuAddHeader(m, "");
	MenuAddHeader(m, "Game Genie: ABC-DEF or ABC-DEF-GHI (6 or 9 digits)");
	MenuAddHeader(m, "GameShark: 01VVAAAA (8 digits)");
	MenuAddHeader(m, "Leave unused digits as _");
	m->sel = 0;
}

static void open_code(menu_t *m)
{
	page = PAGE_CODE;
	memset(code, '_', CODE_LEN);
	code[CODE_LEN] = '\0';
	cursor = 0;
	build_code(m);
}

static bool add_code(menu_t *m)
{
	char compact[CODE_LEN + 1], pretty[16];
	unsigned n = 0;
	for (unsigned i = 0; i < CODE_LEN; i++)
		if (code[i] != '_')
			compact[n++] = code[i];
	compact[n] = '\0';

	/* Shown as the codes are printed: ABC-DEF(-GHI) or 01VVAAAA. */
	if (n == 6 || n == 9)
		snprintf(pretty, sizeof pretty, "%.3s-%.3s%s%.3s", compact, compact + 3, n == 9 ? "-" : "", n == 9 ? compact + 6 : "");
	else
		snprintf(pretty, sizeof pretty, "%s", compact);

	if (!FeatCheatAddCode(pretty)) {
		MenuStatus(m, n == 6 || n == 8 || n == 9 ? "That isn't a valid code." : "Codes have 6, 8 or 9 digits.");
		return false;
	}
	return true;
}

static void code_update(menu_t *m, unsigned pressed)
{
	if (pressed & UI_B) {
		page = PAGE_LIST;
		build_list(m, ID_ADD);
		return;
	}
	if (pressed & UI_A) {
		if (add_code(m)) {
			page = PAGE_LIST;
			build_list(m, FeatCheatCount() - 1);
			FeatCheatsSave();
			MenuStatus(m, "Added %s.", FeatCheat(FeatCheatCount() - 1)->description);
		}
		return;
	}

	char *c = &code[cursor];
	const char *d = strchr(digits, *c);
	unsigned i = d ? d - digits : 0, n = sizeof digits - 1;
	if (pressed & UI_UP)    *c = digits[(i + 1) % n];
	if (pressed & UI_DOWN)  *c = digits[(i + n - 1) % n];
	if (pressed & UI_LEFT)  cursor = (cursor + CODE_LEN - 1) % CODE_LEN;
	if (pressed & UI_RIGHT) cursor = (cursor + 1) % CODE_LEN;
	if (pressed & UI_X) {
		memset(code, '_', CODE_LEN);
		cursor = 0;
	}
	if (pressed)
		build_code(m);
}

/* ---- Cheat search ---------------------------------------------------- */

#define MAX_SHOWN 100
enum {
	ID_START = -20, ID_VALUE = -21,
	ID_EQUAL = -30, ID_CHANGED = -31, ID_UNCHANGED = -32, ID_INCREASED = -33, ID_DECREASED = -34,
	ID_RESULT = 0,
};
static uint8_t search_value;
static feat_search_result_t results[MAX_SHOWN];
static size_t shown;

static void build_search(menu_t *m, int select)
{
	MenuClear(m);
	snprintf(m->title, sizeof m->title, "Cheat search");
	snprintf(m->subtitle, sizeof m->subtitle, "8-bit values in RAM");
	snprintf(m->hint, sizeof m->hint, "A:choose \x11\x10:value B:back");

	MenuAdd(m, FeatSearchActive() ? "Start again" : "Start a search", ID_START);
	menu_item_t *it = MenuAdd(m, "Value", ID_VALUE);
	if (it)
		snprintf(it->value, sizeof it->value, "\x11 %u ($%02X) \x10", search_value, search_value);

	if (FeatSearchActive()) {
		MenuAddHeader(m, "");
		MenuAddHeader(m, "Keep the bytes that, since the last step, are:");
		MenuAdd(m, "Equal to Value", ID_EQUAL);
		MenuAdd(m, "Changed", ID_CHANGED);
		MenuAdd(m, "Unchanged", ID_UNCHANGED);
		MenuAdd(m, "Increased", ID_INCREASED);
		MenuAdd(m, "Decreased", ID_DECREASED);
		MenuAddHeader(m, "");

		char line[64];
		size_t matches = FeatSearchMatches();
		shown = matches <= MAX_SHOWN ? FeatSearchResults(results, MAX_SHOWN) : 0;
		if (shown)
			snprintf(line, sizeof line, "%zu match%s (A: add a cheat holding Value)", matches, matches == 1 ? "" : "es");
		else
			snprintf(line, sizeof line, "%zu matches: play, then narrow them down", matches);
		MenuAddHeader(m, line);
		for (size_t i = 0; i < shown; i++) {
			const feat_search_result_t *r = &results[i];
			if (r->bank == 0xFFFF)
				snprintf(line, sizeof line, "%04X", r->address);
			else
				snprintf(line, sizeof line, "%04X bank %u", r->address, r->bank);
			it = MenuAdd(m, line, ID_RESULT + i);
			if (it)
				snprintf(it->value, sizeof it->value, "%u ($%02X)", r->value, r->value);
		}
	} else {
		MenuAddHeader(m, "");
		MenuAddHeader(m, "Start, play a little, come back and keep");
		MenuAddHeader(m, "the bytes that changed the way your lives,");
		MenuAddHeader(m, "money or time did. Repeat until a few are left.");
	}
	select_id(m, select);
}

static void search_update(menu_t *m, unsigned pressed)
{
	MenuNavigate(m, pressed);

	if (pressed & UI_B) {
		page = PAGE_LIST;
		build_list(m, ID_SEARCH);
		return;
	}

	menu_item_t *it = MenuSelected(m);
	if (!it)
		return;

	if (it->id == ID_VALUE && (pressed & (UI_LEFT | UI_RIGHT))) {
		search_value += (pressed & UI_LEFT) ? -1 : 1;
		build_search(m, ID_VALUE);
		return;
	}
	if (it->id >= ID_RESULT && (pressed & (UI_LEFT | UI_RIGHT))) {
		search_value += (pressed & UI_LEFT) ? -1 : 1;
		build_search(m, it->id);
		MenuStatus(m, "Value: %u ($%02X)", search_value, search_value);
		return;
	}
	if (!(pressed & UI_A))
		return;

	GB_gameboy_t *gb = EmuGB();
	static const feat_search_op_t ops[] = {
		SEARCH_EQUAL, SEARCH_CHANGED, SEARCH_UNCHANGED, SEARCH_INCREASED, SEARCH_DECREASED
	};

	if (it->id == ID_START) {
		bool ok = FeatSearchStart(gb);
		build_search(m, ID_START);
		MenuStatus(m, ok ? "Started. Now play, then come back." : "Not enough memory.");
	} else if (it->id <= ID_EQUAL && it->id >= ID_DECREASED) {
		int id = it->id;
		size_t left = FeatSearchFilter(gb, ops[ID_EQUAL - id], search_value);
		build_search(m, left && left <= MAX_SHOWN ? ID_RESULT : id);
		MenuStatus(m, "%zu match%s left.", left, left == 1 ? "" : "es");
	} else if (it->id >= ID_RESULT && (size_t)it->id < shown) {
		if (FeatSearchAddCheat(&results[it->id], search_value)) {
			FeatCheatsSave();
			MenuStatus(m, "Added a cheat holding %04X at %u.", results[it->id].address, search_value);
		} else
			MenuStatus(m, "Too many cheats.");
	}
}

/* ---- Dispatch -------------------------------------------------------- */

void FeatMenuOpenCheats(menu_t *m)
{
	page = PAGE_LIST;
	build_list(m, ID_MASTER);
}

bool FeatMenuUpdate(menu_t *m, unsigned pressed)
{
	switch (page) {
		case PAGE_CODE:
			code_update(m, pressed);
			return true;
		case PAGE_SEARCH:
			search_update(m, pressed);
			return true;
		case PAGE_LIST:
			break;
	}

	MenuNavigate(m, pressed);
	if (pressed & UI_B) {
		FeatCheatsSave();
		return false;
	}

	menu_item_t *it = MenuSelected(m);
	if (!it)
		return true;

	if (it->id == ID_MASTER && (pressed & (UI_LEFT | UI_RIGHT | UI_A))) {
		FeatCheatsSetOn(!FeatCheatsOn());
		build_list(m, ID_MASTER);
	} else if (it->id == ID_ADD && (pressed & UI_A)) {
		open_code(m);
	} else if (it->id == ID_SEARCH && (pressed & UI_A)) {
		page = PAGE_SEARCH;
		build_search(m, FeatSearchActive() ? ID_CHANGED : ID_START);
	} else if (it->id >= 0 && (pressed & (UI_A | UI_LEFT | UI_RIGHT))) {
		FeatCheatToggle(it->id);
		build_list(m, it->id);
	} else if (it->id >= 0 && (pressed & UI_X)) {
		int id = it->id;
		FeatCheatRemove(id);
		build_list(m, id < (int)FeatCheatCount() ? id : id - 1);
		MenuStatus(m, "Deleted.");
	}
	return true;
}
