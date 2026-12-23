/* SPDX-License-Identifier: WTFPL */
/*
 * SameBoy GC: cheats (Game Genie and GameShark codes) and cheat search.
 *
 * The cheats themselves are SameBoy's (GB_add_cheat, GB_import_cheat and
 * friends): ROM and RAM reads see a cheat's value as on desktop SameBoy.
 * The list is kept in <rom>.cht in desktop SameBoy's cheat file format.
 * SameBoy's GB_load_cheats/GB_save_cheats aren't used: they write the
 * file in the host's byte order and check the record size without
 * swapping it, so a PC could not read the GameCube's files or the other
 * way round. These read either byte order and write little-endian, as a
 * PC does.
 *
 * Cheat search replaces SameBoy's, which needs the debugger compiled in
 * (gb.h turns GB_DISABLE_CHEAT_SEARCH on with GB_DISABLE_DEBUGGER): it
 * compares snapshots of work RAM, cartridge RAM and HRAM.
 *
 * Copyright (c) 2026 SameBoy GC contributors.
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "feat_cheats.h"
#include "feat_internal.h"
#include "storage.h"

#define MAX_CHEATS 256
/* 'SBCh' as a 32-bit word in the writer's byte order. */
static const uint8_t magic_le[4] = { 'h', 'C', 'B', 'S' };
static const uint8_t magic_be[4] = { 'S', 'B', 'C', 'h' };

/* GB_cheat_t as stored in .cht files: address and bank (16-bit, writer's
 * byte order), value, old value, use_old_value, enabled, then a 128-byte
 * description. */
#define CHT_RECORD 136
_Static_assert(sizeof(GB_cheat_t) == CHT_RECORD, "GB_cheat_t layout changed");

static bool dirty;
static char cht_path[1100];
static GB_gameboy_t *current;

/* ---- The list -------------------------------------------------------- */

unsigned FeatCheatCount(void)
{
	size_t n = 0;
	if (current)
		GB_get_cheats(current, &n);
	return n;
}

const GB_cheat_t *FeatCheat(unsigned index)
{
	size_t n = 0;
	const GB_cheat_t *const *list = current ? GB_get_cheats(current, &n) : NULL;
	return index < n ? list[index] : NULL;
}

bool FeatCheatsOn(void)
{
	return current && GB_cheats_enabled(current);
}

void FeatCheatsSetOn(bool on)
{
	if (current)
		GB_set_cheats_enabled(current, on);
}

void FeatCheatToggle(unsigned index)
{
	const GB_cheat_t *c = FeatCheat(index);
	if (!c)
		return;
	GB_update_cheat(current, c, c->description, c->address, c->bank, c->value, c->old_value,
		c->use_old_value, !c->enabled);
	dirty = true;
}

void FeatCheatRemove(unsigned index)
{
	const GB_cheat_t *c = FeatCheat(index);
	if (!c)
		return;
	GB_remove_cheat(current, c);
	dirty = true;
}

bool FeatCheatAdd(uint16_t address, uint16_t bank, uint8_t value, uint8_t old_value,
                  bool use_old_value, const char *description)
{
	if (!current || FeatCheatCount() >= MAX_CHEATS)
		return false;
	GB_add_cheat(current, description, address, bank, value, old_value, use_old_value, true);
	dirty = true;
	return true;
}

/* GB_import_cheat: 8 hex digits are GameShark (BBVVLLHH), 6 or 9 (dashes
 * ignored) are Game Genie. */
bool FeatCheatAddCode(const char *code)
{
	if (!current || FeatCheatCount() >= MAX_CHEATS)
		return false;
	if (!GB_import_cheat(current, code, code, true))
		return false;
	dirty = true;
	return true;
}

/* ---- The .cht file --------------------------------------------------- */

static uint16_t get16(const uint8_t *p, bool le) { return le ? p[0] | p[1] << 8 : p[0] << 8 | p[1]; }
static uint32_t get32(const uint8_t *p, bool le) { return le ? get16(p, 1) | (uint32_t)get16(p + 2, 1) << 16 : (uint32_t)get16(p, 0) << 16 | get16(p + 2, 0); }

void FeatCheatsLoad(GB_gameboy_t *gb, const char *base_path)
{
	current = gb;
	dirty = false;
	GB_remove_all_cheats(gb);
	GB_set_cheats_enabled(gb, true);
	snprintf(cht_path, sizeof cht_path, "%s.cht", base_path);

	size_t size = 0;
	uint8_t *data = base_path[0] ? StorageReadFile(cht_path, &size, 8 + MAX_CHEATS * CHT_RECORD) : NULL;
	if (!data)
		return;

	bool le = size >= 8 && !memcmp(data, magic_le, 4);
	bool be = size >= 8 && !memcmp(data, magic_be, 4);
	if ((le || be) && get32(data + 4, le) == CHT_RECORD) {
		for (size_t pos = 8; pos + CHT_RECORD <= size; pos += CHT_RECORD) {
			const uint8_t *r = data + pos;
			char description[128];
			memcpy(description, r + 8, sizeof description);
			description[sizeof description - 1] = '\0';
			GB_add_cheat(gb, description, get16(r, le), get16(r + 2, le), r[4], r[5], r[6], r[7]);
		}
	}
	free(data);
}

static void put16le(uint8_t *p, uint16_t v) { p[0] = v; p[1] = v >> 8; }

static void save(void)
{
	if (!dirty || !cht_path[0] || !current)
		return;

	size_t count = 0;
	const GB_cheat_t *const *list = GB_get_cheats(current, &count);
	size_t size = 8 + count * CHT_RECORD;
	uint8_t *data = calloc(1, size);
	if (!data)
		return;

	/* Little-endian, as desktop SameBoy on a PC writes it: it reads both
	 * byte orders' magic, but checks the record size unswapped. */
	memcpy(data, magic_le, 4);
	put16le(data + 4, CHT_RECORD);
	for (size_t i = 0; i < count; i++) {
		const GB_cheat_t *c = list[i];
		uint8_t *r = data + 8 + i * CHT_RECORD;
		put16le(r, c->address);
		put16le(r + 2, c->bank);
		r[4] = c->value;
		r[5] = c->old_value;
		r[6] = c->use_old_value;
		r[7] = c->enabled;
		memcpy(r + 8, c->description, sizeof c->description);
	}

	/* SameBoy writes no file for an empty list; an old one is emptied. */
	if (count || StorageExists(cht_path))
		if (StorageWriteFile(cht_path, data, size))
			dirty = false;
	free(data);
}

void FeatCheatsSave(void)
{
	save();
}

void FeatCheatsUnload(GB_gameboy_t *gb)
{
	save();
	GB_remove_all_cheats(gb);
	current = NULL;
	FeatSearchFree();
}

/* ---- Cheat search ---------------------------------------------------- */

/* Searched memory, laid out end to end: WRAM, cartridge RAM, HRAM. */
typedef struct {
	GB_direct_access_t access;
	uint16_t base;        /* address of the first byte */
	uint16_t bank_size;   /* 0: not banked */
	size_t size;
} region_t;

static region_t regions[3];
static unsigned region_count;
static size_t search_size;
static uint8_t *snapshot;  /* values at the last filter */
static uint8_t *candidate; /* 1 = still a match */
static size_t matches;

static void map_regions(GB_gameboy_t *gb)
{
	size_t size;
	region_count = 0;
	search_size = 0;

	GB_get_direct_access(gb, GB_DIRECT_ACCESS_RAM, &size, NULL);
	regions[region_count++] = (region_t){ GB_DIRECT_ACCESS_RAM, 0xC000, 0x1000, size };
	search_size += size;

	if (GB_get_direct_access(gb, GB_DIRECT_ACCESS_CART_RAM, &size, NULL) && size) {
		regions[region_count++] = (region_t){ GB_DIRECT_ACCESS_CART_RAM, 0xA000, 0x2000, size };
		search_size += size;
	}

	regions[region_count++] = (region_t){ GB_DIRECT_ACCESS_HRAM, 0xFF80, 0, 0x7F };
	search_size += 0x7F;
}

/* Copies every searched byte into dst. */
static void read_all(GB_gameboy_t *gb, uint8_t *dst)
{
	for (unsigned i = 0; i < region_count; i++) {
		size_t size;
		uint8_t *mem = GB_get_direct_access(gb, regions[i].access, &size, NULL);
		size_t n = regions[i].size < size ? regions[i].size : size;
		memcpy(dst, mem, n);
		memset(dst + n, 0, regions[i].size - n);
		dst += regions[i].size;
	}
}

void FeatSearchFree(void)
{
	free(snapshot);
	free(candidate);
	snapshot = candidate = NULL;
	matches = 0;
	search_size = 0;
}

bool FeatSearchActive(void)
{
	return snapshot != NULL;
}

bool FeatSearchStart(GB_gameboy_t *gb)
{
	FeatSearchFree();
	map_regions(gb);
	snapshot = malloc(search_size);
	candidate = malloc(search_size);
	if (!snapshot || !candidate) {
		FeatSearchFree();
		return false;
	}
	read_all(gb, snapshot);
	memset(candidate, 1, search_size);
	matches = search_size;
	return true;
}

size_t FeatSearchFilter(GB_gameboy_t *gb, feat_search_op_t op, uint8_t value)
{
	if (!snapshot)
		return 0;

	size_t old_size = search_size;
	map_regions(gb);
	if (search_size != old_size) {
		/* The model changed under us: start again. */
		FeatSearchStart(gb);
		return matches;
	}

	uint8_t *now = malloc(search_size);
	if (!now)
		return matches;
	read_all(gb, now);

	matches = 0;
	for (size_t i = 0; i < search_size; i++) {
		if (!candidate[i])
			continue;
		uint8_t n = now[i], o = snapshot[i];
		bool keep;
		switch (op) {
			case SEARCH_EQUAL:     keep = n == value; break;
			case SEARCH_CHANGED:   keep = n != o; break;
			case SEARCH_UNCHANGED: keep = n == o; break;
			case SEARCH_INCREASED: keep = n > o; break;
			case SEARCH_DECREASED: keep = n < o; break;
			default:               keep = true;
		}
		candidate[i] = keep;
		matches += keep;
	}

	free(snapshot);
	snapshot = now;
	return matches;
}

size_t FeatSearchMatches(void)
{
	return matches;
}

/* Fills up to max results, from the first. Returns how many. */
size_t FeatSearchResults(feat_search_result_t *out, size_t max)
{
	size_t n = 0, pos = 0;
	for (unsigned r = 0; r < region_count && n < max; r++) {
		const region_t *reg = &regions[r];
		for (size_t i = 0; i < reg->size && n < max; i++, pos++) {
			if (!candidate || !candidate[pos])
				continue;
			feat_search_result_t *res = &out[n++];
			res->value = snapshot[pos];
			if (!reg->bank_size) {
				res->address = reg->base + i;
				res->bank = GB_CHEAT_ANY_BANK;
			} else if (reg->access == GB_DIRECT_ACCESS_RAM) {
				/* C000-CFFF is bank 0; D000-DFFF is banks 1-7. */
				unsigned bank = i / 0x1000;
				res->address = bank ? 0xD000 + i % 0x1000 : 0xC000 + i;
				res->bank = bank;
			} else {
				res->address = reg->base + i % reg->bank_size;
				res->bank = i / reg->bank_size;
			}
		}
		if (n >= max)
			break;
	}
	return n;
}

bool FeatSearchAddCheat(const feat_search_result_t *r, uint8_t value)
{
	/* A GameShark code with the result's bank (01 = any bank). */
	char code[16];
	unsigned bank = r->bank == GB_CHEAT_ANY_BANK ? 1 : r->bank;
	snprintf(code, sizeof code, "%02X%02X%02X%02X", bank & 0xFF, value, r->address & 0xFF, r->address >> 8);
	return FeatCheatAdd(r->address, r->bank == GB_CHEAT_ANY_BANK || (r->address < 0xD000 && r->address >= 0xC000) ? GB_CHEAT_ANY_BANK : r->bank,
		value, 0, false, code);
}
