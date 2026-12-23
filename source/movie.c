/* SPDX-License-Identifier: WTFPL AND MIT */
/*
 * SameBoy GC: TAS movie playback.
 *
 * Two formats:
 *
 *  - Game Boy Interface input logs (GBI notes 04): text, optionally gzipped,
 *    one "%08x %04x" event per line: a time, then the full GBA KEYINPUT mask
 *    (bit 0 A, 1 B, 2 Select, 3 Start, 4 Right, 5 Left, 6 Up, 7 Down,
 *    active-high), held until the next event. Times count Game Boy Player
 *    audio blocks: 4096 GBA cycles, 2^12 / 2^24 s = 244 us, i.e. 1024 Game
 *    Boy cycles, from power-on. Events are applied mid-frame at that
 *    resolution, as GBI does (each service cycle latches the events whose
 *    time is at most now + 1).
 *
 *  - BizHawk .bk2 movies: a zip whose "Input Log.txt" has a LogKey line naming
 *    the buttons and one "|...|" line per frame, '.' for released. Inputs
 *    change at frame starts; Power resets the game.
 *
 * Copyright (c) 2026 SameBoy GC contributors.
 * The frame loop follows SameBoy's GB_run_frame (gb.c), Expat licence,
 * Copyright (c) 2015-2026 Lior Halphon.
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <zlib.h>

#include "movie.h"
#include "osd.h"
#include "storage.h"

#define MAX_FILE_SIZE  (16 * 1024 * 1024)
#define MAX_TEXT_SIZE  (64 * 1024 * 1024)
#define KEY_POWER      0x100 /* bk2 only: reset on this frame */

/* 8 MHz units (SameBoy's cycle counter, constant in double speed) per tick. */
#define UNITS_PER_TICK 2048

typedef struct {
	uint32_t time;
	uint16_t keys;
} event_t;

static enum { KIND_NONE, KIND_GBI, KIND_BK2 } kind;
static event_t *events;      /* GBI: events; bk2: one per frame, time unused */
static unsigned count, cursor;
static bool playing;
static uint64_t units;

static bool ends_with(const char *name, const char *ext)
{
	size_t len = strlen(name), n = strlen(ext);
	return len > n && !strncasecmp(name + len - n, ext, n);
}

bool MovieIsMovie(const char *name)
{
	return ends_with(name, ".txt") || ends_with(name, ".gz") || ends_with(name, ".bk2");
}

static uint32_t le16(const uint8_t *p) { return p[0] | p[1] << 8; }
static uint32_t le32(const uint8_t *p) { return p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24; }

/* Inflates raw deflate (window_bits -15) or gzip (31) into a NUL-terminated
 * malloc'd buffer. */
static char *inflate_all(const uint8_t *in, size_t in_size, int window_bits, size_t *out_size)
{
	size_t cap = in_size * 4 + 4096, len = 0;
	char *out = malloc(cap);
	z_stream zs = {0};
	int ret = Z_DATA_ERROR;

	if (!out || inflateInit2(&zs, window_bits) != Z_OK) {
		free(out);
		return NULL;
	}

	zs.next_in = (Bytef *)in;
	zs.avail_in = in_size;
	do {
		if (cap - len < 4096) {
			if (cap >= MAX_TEXT_SIZE)
				break;
			char *bigger = realloc(out, cap * 2);
			if (!bigger)
				break;
			out = bigger;
			cap *= 2;
		}
		zs.next_out = (Bytef *)out + len;
		zs.avail_out = cap - len - 1;
		ret = inflate(&zs, Z_NO_FLUSH);
		len = cap - 1 - zs.avail_out;
	} while (ret == Z_OK);
	inflateEnd(&zs);

	if (ret != Z_STREAM_END) {
		free(out);
		return NULL;
	}
	out[len] = '\0';
	*out_size = len;
	return out;
}

/* The named member of a zip, through the central directory. */
static char *unzip_member(const uint8_t *zip, size_t zip_size, const char *member, size_t *out_size)
{
	if (zip_size < 22)
		return NULL;

	size_t eocd = zip_size - 22;
	size_t stop = zip_size > 22 + 0xFFFF ? zip_size - 22 - 0xFFFF : 0;
	while (le32(zip + eocd) != 0x06054B50) {
		if (eocd == stop)
			return NULL;
		eocd--;
	}

	unsigned entries = le16(zip + eocd + 10);
	size_t cd = le32(zip + eocd + 16);
	size_t member_len = strlen(member);

	for (unsigned e = 0; e < entries; e++) {
		if (cd + 46 > zip_size || le32(zip + cd) != 0x02014B50)
			return NULL;

		unsigned method  = le16(zip + cd + 10);
		size_t csize     = le32(zip + cd + 20);
		unsigned namelen = le16(zip + cd + 28);
		size_t next      = cd + 46 + namelen + le16(zip + cd + 30) + le16(zip + cd + 32);
		size_t local     = le32(zip + cd + 42);
		const char *name = (const char *)zip + cd + 46;

		if (cd + 46 + namelen > zip_size)
			return NULL;
		cd = next;
		if (namelen != member_len || strncasecmp(name, member, namelen))
			continue;

		if (local + 30 > zip_size || le32(zip + local) != 0x04034B50)
			return NULL;
		size_t data = local + 30 + le16(zip + local + 26) + le16(zip + local + 28);
		if (data + csize > zip_size)
			return NULL;

		if (method == 8)
			return inflate_all(zip + data, csize, -MAX_WBITS, out_size);
		if (method != 0)
			return NULL;
		char *out = malloc(csize + 1);
		if (!out)
			return NULL;
		memcpy(out, zip + data, csize);
		out[csize] = '\0';
		*out_size = csize;
		return out;
	}
	return NULL;
}

static bool add_event(uint32_t time, uint16_t keys, unsigned *cap)
{
	if (count == *cap) {
		unsigned bigger = *cap ? *cap * 2 : 1024;
		event_t *e = realloc(events, bigger * sizeof *e);
		if (!e)
			return false;
		events = e;
		*cap = bigger;
	}
	events[count++] = (event_t){ time, keys };
	return true;
}

/* GBA KEYINPUT bits to SameBoy's key mask (L and R are dropped). */
static uint16_t gba_keys(unsigned gba)
{
	uint16_t keys = 0;
	if (gba & 0x01) keys |= GB_KEY_A_MASK;
	if (gba & 0x02) keys |= GB_KEY_B_MASK;
	if (gba & 0x04) keys |= GB_KEY_SELECT_MASK;
	if (gba & 0x08) keys |= GB_KEY_START_MASK;
	if (gba & 0x10) keys |= GB_KEY_RIGHT_MASK;
	if (gba & 0x20) keys |= GB_KEY_LEFT_MASK;
	if (gba & 0x40) keys |= GB_KEY_UP_MASK;
	if (gba & 0x80) keys |= GB_KEY_DOWN_MASK;
	return keys;
}

static bool parse_gbi(char *text)
{
	unsigned cap = 0;
	uint32_t last = 0;

	for (char *line = strtok(text, "\r\n"); line; line = strtok(NULL, "\r\n")) {
		unsigned time, keys;
		if (sscanf(line, "%8x %4x", &time, &keys) != 2)
			continue;
		if (time < last) /* GBI requires ascending times */
			continue;
		last = time;
		if (!add_event(time, gba_keys(keys), &cap))
			return false;
	}
	return count > 0;
}

/* A bk2 button name ("Up", "P1 Up") to its key bit, or 0. */
static uint16_t bk2_button(const char *name, size_t len)
{
	static const struct { const char *name; uint16_t key; } buttons[] = {
		{ "Up", GB_KEY_UP_MASK }, { "Down", GB_KEY_DOWN_MASK }, { "Left", GB_KEY_LEFT_MASK },
		{ "Right", GB_KEY_RIGHT_MASK }, { "Start", GB_KEY_START_MASK },
		{ "Select", GB_KEY_SELECT_MASK }, { "B", GB_KEY_B_MASK }, { "A", GB_KEY_A_MASK },
		{ "Power", KEY_POWER },
	};

	if (len > 3 && !strncasecmp(name, "P1 ", 3)) {
		name += 3;
		len -= 3;
	}
	for (unsigned i = 0; i < sizeof buttons / sizeof buttons[0]; i++)
		if (strlen(buttons[i].name) == len && !strncasecmp(name, buttons[i].name, len))
			return buttons[i].key;
	return 0;
}

static bool parse_bk2(char *text)
{
	uint16_t column[64];
	unsigned columns = 0, cap = 0;

	for (char *line = strtok(text, "\r\n"); line; line = strtok(NULL, "\r\n")) {
		if (!strncmp(line, "LogKey:", 7)) {
			/* "#Up|Down|...|Power|": buttons separated by '|', groups by '#'. */
			columns = 0;
			const char *p = line + 7;
			while (*p && columns < 64) {
				while (*p == '#' || *p == '|')
					p++;
				const char *start = p;
				while (*p && *p != '#' && *p != '|')
					p++;
				if (p > start)
					column[columns++] = bk2_button(start, p - start);
			}
			continue;
		}
		if (line[0] != '|' || !columns)
			continue;

		/* "|UDLRSsBAP|": one character per button, '.' when released. */
		uint16_t keys = 0;
		unsigned c = 0;
		for (const char *p = line; *p && c < columns; p++) {
			if (*p == '|')
				continue;
			if (*p != '.' && *p != ' ')
				keys |= column[c];
			c++;
		}
		if (!add_event(0, keys, &cap))
			return false;
	}
	return count > 0;
}

bool MovieLoad(const char *path, char *error, unsigned error_size)
{
	MovieStop();
	free(events);
	events = NULL;
	count = 0;
	kind = KIND_NONE;

	size_t size;
	uint8_t *file = StorageReadFile(path, &size, MAX_FILE_SIZE);
	if (!file) {
		snprintf(error, error_size, "Couldn't read that file.");
		return false;
	}

	bool bk2 = ends_with(path, ".bk2");
	char *text = NULL;
	size_t text_size;

	if (bk2) {
		text = unzip_member(file, size, "Input Log.txt", &text_size);
	} else if (size >= 2 && file[0] == 0x1F && file[1] == 0x8B) {
		text = inflate_all(file, size, 16 + MAX_WBITS, &text_size);
	} else {
		text = realloc(file, size + 1);
		if (text) {
			text[size] = '\0';
			file = NULL;
		}
	}
	free(file);

	if (!text) {
		snprintf(error, error_size, bk2 ? "No input log in that .bk2." : "Couldn't unpack that file.");
		return false;
	}

	bool ok = bk2 ? parse_bk2(text) : parse_gbi(text);
	free(text);
	if (!ok) {
		snprintf(error, error_size, "No inputs found in that movie.");
		free(events);
		events = NULL;
		count = 0;
		return false;
	}

	kind = bk2 ? KIND_BK2 : KIND_GBI;
	return true;
}

void MovieStart(void)
{
	if (kind == KIND_NONE)
		return;
	cursor = 0;
	units = 0;
	playing = true;
	OSDMessage("Movie playing");
}

void MovieStop(void)
{
	if (playing)
		OSDMessage("Movie stopped");
	playing = false;
}

bool MoviePlaying(void)
{
	return playing;
}

unsigned MovieProgress(void)
{
	if (!count)
		return 0;
	if (kind == KIND_GBI && events[count - 1].time)
		return (unsigned)(units / UNITS_PER_TICK * 100 / events[count - 1].time);
	return cursor * 100 / count;
}

void MovieRunFrame(GB_gameboy_t *gb)
{
	if (kind == KIND_BK2) {
		uint16_t keys = events[cursor++].keys;
		if (keys & KEY_POWER)
			GB_reset(gb);
		GB_set_key_mask(gb, keys & 0xFF);
		GB_run_frame(gb);
	} else {
		/* As GB_run_frame, stepping so inputs land at their own times. */
		bool old_turbo = gb->turbo;
		bool old_dont_skip = gb->turbo_dont_skip;
		double old_turbo_cap = gb->turbo_cap_multiplier;
		gb->turbo = true;
		gb->turbo_dont_skip = true;
		gb->turbo_cap_multiplier = 0;
		gb->cycles_since_last_sync = 0;

		do {
			uint64_t now = units / UNITS_PER_TICK + 1;
			while (cursor < count && events[cursor].time <= now)
				GB_set_key_mask(gb, events[cursor++].keys);
			units += GB_run(gb);
		} while (!gb->vblank_just_occured);

		gb->turbo = old_turbo;
		gb->turbo_dont_skip = old_dont_skip;
		gb->turbo_cap_multiplier = old_turbo_cap;
	}

	if (cursor >= count)
		MovieStop();
}
