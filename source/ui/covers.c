/* SPDX-License-Identifier: WTFPL */
#include <gccore.h>
#include <ogc/lwp_watchdog.h>
#include <malloc.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "covers.h"
#include "connect.h"
#include "package.h"
#include "settings.h"
#include "storage.h"
#include "ui_draw.h"
#include "ui_input.h"

#define PAGE 8
typedef struct {
	int id;
	uint64_t retry_at;
	uint8_t *data;
	char played[72];
} cover_t;
static cover_t slots[PAGE];
static unsigned first;
static unsigned stable_frames, previous_selection;
static char playing[256];
static uint64_t started;
static unsigned seconds;

static const char *basename_of(const char *path)
{
	const char *slash = strrchr(path, '/');
	return slash ? slash + 1 : path;
}

static bool file_for(char file[160], const char *name, bool stats)
{
	const char *dir = SettingsDir();
	if (!dir)
		return false;
	char key[73];
	ArtName(key, name);
	if (stats)
		strcpy(key + 69, "log");
	snprintf(file, 160, "%s%s", dir, key);
	return true;
}

static unsigned history(const char *name, char *text, size_t size)
{
	char file[160], date[18] = "";
	unsigned total = 0;
	if (!file_for(file, name, true))
		return 0;
	FILE *f = fopen(file, "r");
	if (f) {
		if (fscanf(f, "%u %16[0-9: -]", &total, date) == 2 && text)
			snprintf(text, size, "%uh %02um   Last %s", total / 3600, (total / 60) % 60, date);
		fclose(f);
	}
	return total;
}

void CoversPlay(const char *rom)
{
	snprintf(playing, sizeof playing, "%s", basename_of(rom));
	seconds = history(playing, NULL, 0);
	started = gettime();
}

void CoversStop(void)
{
	char file[160], text[80], date[20] = "";
	if (!playing[0] || !file_for(file, playing, true))
		return;
	seconds += ticks_to_secs(gettime() - started);
	time_t now = time(NULL);
	struct tm *tm = localtime(&now);
	if (tm)
		strftime(date, sizeof date, "%Y-%m-%d %H:%M", tm);
	int n = snprintf(text, sizeof text, "%u %s\n", seconds, date);
	StorageWriteFile(file, text, n);
	playing[0] = 0;
}

void CoversFree(void)
{
	stable_frames = 0;
	bool waited = false;
	for (unsigned i = 0; i < PAGE; i++) {
		if (slots[i].data && !waited) {
			GX_DrawDone();
			waited = true;
		}
		free(slots[i].data);
		slots[i] = (cover_t){ .id = -1 };
	}
}

void CoversDownloaded(const char *key, char **names, unsigned count)
{
	/* Slot numbers and the directory may have changed during the transfer. */
	for (unsigned i = 0; i < PAGE; i++) {
		cover_t *slot = &slots[i];
		if (slot->data || slot->id < 0 || (unsigned)slot->id >= count)
			continue;
		char candidate[73];
		ArtName(candidate, names[slot->id]);
		if (!strcmp(key, candidate))
			slot->id = -1;
	}
}

void CoversPrepare(menu_t *menu, char **names)
{
	menu->cover = NULL;
	bool grid = BrowserLayout() == 1;
	first = grid ? menu->sel / PAGE * PAGE : menu->sel;
	bool waited = false;
	for (unsigned i = 0; i < (grid ? PAGE : 1) && first + i < menu->count; i++) {
		menu_item_t *it = &menu->items[first + i];
		cover_t *slot = &slots[i];
		if (it->icon != ICON_CART || it->id < 0 || slot->id == it->id)
			continue;
		if (slot->data && !waited) {
			GX_DrawDone();
			waited = true;
		}
		free(slot->data);
		*slot = (cover_t){ .id = it->id };
		char file[160];
		if (!file_for(file, names[it->id], false))
			continue;
		if (!grid)
			history(names[it->id], slot->played, sizeof slot->played);
		StorageRecover(file);
		FILE *f = fopen(file, "rb");
		if (!f)
			continue;
		uint8_t *data = memalign(32, ART_SIZE);
		if (data && fread(data, 1, ART_SIZE, f) == ART_SIZE && !memcmp(data, "ART1", 4) && !data[127]) {
			for (int k = 4; k < 127 && data[k]; k++)
				if (data[k] < 32 || data[k] > 126)
					data[k] = '?';
			DCStoreRange(data + 128, ART_SIZE - 128);
			slot->data = data;
		} else
			free(data);
		fclose(f);
	}
	/* Let fast scrolling settle. Fetch one visible cover at a time, starting
	 * with the selection. Hold misses for two minutes instead of polling. */
	if (previous_selection != menu->sel) {
		previous_selection = menu->sel;
		stable_frames = 0;
	}
	if (stable_frames < 15)
		stable_frames++;
	else {
		unsigned visible = grid ? PAGE : 1;
		uint64_t now = gettime();
		for (unsigned n = 0; n < visible; n++) {
			unsigned i = (menu->sel - first + n) % visible;
			if (first + i >= menu->count || menu->items[first + i].icon != ICON_CART)
				continue;
			cover_t *slot = &slots[i];
			if (slot->data || slot->id < 0 || now < slot->retry_at)
				continue;
			if (ConnectCover(names[slot->id]))
				slot->retry_at = now + secs_to_ticks(120);
			break;
		}
	}
	menu_item_t *it = MenuSelected(menu);
	if (BrowserLayout() == 3 && it && it->icon == ICON_CART && slots[0].data) {
		menu->cover = slots[0].data + 128;
		snprintf(menu->preview_text, sizeof menu->preview_text, "%s", (char *)slots[0].data + 4);
	}
}

void CoversMove(menu_t *menu, unsigned pressed)
{
	if (!menu->count)
		return;
	int step = pressed & UI_LEFT ? -1 : pressed & UI_RIGHT ? 1 :
	           pressed & UI_UP ? -4 : pressed & UI_DOWN ? 4 :
	           pressed & UI_L ? -PAGE : pressed & UI_R ? PAGE : 0;
	int n = (int)menu->sel + step;
	menu->sel = n < 0 ? 0 : n >= (int)menu->count ? menu->count - 1 : (unsigned)n;
}

#define WHITE 0xF3F5FFFF
#define MUTED 0xA6B2D1FF
#define ACCENT 0x9BB9FFFF
static void picture(const menu_item_t *it, const cover_t *slot, int x, int y, int w, int h)
{
	if (it->icon == ICON_CART && slot->data)
		UIDrawCover(x, y, w, h, slot->data + 128);
	else {
		UIDrawPanel(x, y, w, h, 6, 0x262F48FF, 0);
		UIDrawIcon(x + (w - UICharWidth()) / 2, y + (h - UICharHeight()) / 2, it->icon, ACCENT);
	}
}

void CoversDraw(menu_t *m)
{
	int cw = UICharWidth(), ch = UICharHeight(), sw = UISmallCharWidth();
	int w = UIScreenWidth(), h = UIScreenHeight(), x = 2 * cw;
	int width = w - 2 * x;
	menu_item_t *it = MenuSelected(m);
	UIDrawRect(0, 0, w, h, 0x0D1323FF);
	UIDrawText(x, ch / 2, ACCENT, "SameBoy GC", 0);
	char position[32];
	snprintf(position, sizeof position, "%u / %u", m->sel + 1, m->count);
	UIDrawTextSmall(w - x - strlen(position) * sw, ch / 2, MUTED, position, 0);
	UIDrawRect(x, 7 * ch / 4, width, 2, 0x394765FF);
	if (!it)
		return;
	int top = 2 * ch, height = h - 5 * ch;
	if (BrowserLayout() == 1) {
		int cell = width / 4, row = height / 2;
		int ph = row - ch - ch / 2, pw = ph * cw * 2 / ch;
		if (pw > cell - cw)
			pw = cell - cw;
		for (unsigned i = 0; i < PAGE && first + i < m->count; i++) {
			menu_item_t *item = &m->items[first + i];
			int left = x + (i % 4) * cell, y = top + (i / 4) * row;
			bool current = first + i == m->sel;
			if (current)
				UIDrawPanel(left, y, cell - 2, row - 2, ch / 4, 0x344673FF, ACCENT);
			picture(item, &slots[i], left + (cell - pw) / 2, y + ch / 4, pw, ph);
			UIDrawTextSmall(left + sw, y + row - ch - ch / 8, current ? WHITE : MUTED,
			                item->label, cell / sw - 2);
		}
	} else {
		int pw = width * 2 / 5, ph = pw * ch / (2 * cw);
		if (ph > height)
			ph = height;
		picture(it, &slots[0], x, top + (height - ph) / 2, pw, ph);
		int left = x + pw + cw, cells = (width - pw - cw) / sw;
		UIDrawTextSmall(left, top + ch, ACCENT, it->value, cells);
		UIDrawTextSmall(left, top + 3 * ch, WHITE, it->label, cells);
		if (it->icon == ICON_CART) {
			const char *meta = slots[0].data ? (char *)slots[0].data + 4 : "No cover cached";
			UIDrawTextSmall(left, top + 5 * ch, MUTED, meta, cells);
			if ((int)strlen(meta) > cells)
				UIDrawTextSmall(left, top + 6 * ch, MUTED, meta + cells, cells);
			UIDrawTextSmall(left, top + 7 * ch, MUTED, slots[0].played, cells);
		}
	}
	UIDrawTextSmall(x, h - 5 * ch / 2, WHITE, it->label, width / sw);
	const char *hint = UIInputDevice() == UI_PAD ? "A Open   B Back   X Star   Z Artwork & updates" :
	                  "A Open   B Back   Start Settings   L/R Page";
	if (m->status_frames) {
		m->status_frames--;
		hint = m->status;
	}
	UIDrawTextSmall(x, h - 5 * ch / 4, ACCENT, hint, width / sw);
}
