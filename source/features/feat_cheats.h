/* SPDX-License-Identifier: WTFPL */
/*
 * SameBoy GC: cheats and cheat search, for the menus (feat_menu.c).
 *
 * Copyright (c) 2026 SameBoy GC contributors.
 */

#ifndef SBGC_FEAT_CHEATS_H
#define SBGC_FEAT_CHEATS_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <Core/gb.h>


unsigned FeatCheatCount(void);
const GB_cheat_t *FeatCheat(unsigned index);
void FeatCheatToggle(unsigned index);
void FeatCheatRemove(unsigned index);
/* A Game Genie (ABC-DEF or ABC-DEF-GHI) or GameShark (01VVAAAA) code. */
bool FeatCheatAddCode(const char *code);
bool FeatCheatAdd(uint16_t address, uint16_t bank, uint8_t value, uint8_t old_value,
                  bool use_old_value, const char *description);
/* The master switch (desktop SameBoy's "Enable cheats"). */
bool FeatCheatsOn(void);
void FeatCheatsSetOn(bool on);
/* Writes <rom>.cht if the list changed. */
void FeatCheatsSave(void);

typedef enum {
	SEARCH_EQUAL, SEARCH_CHANGED, SEARCH_UNCHANGED, SEARCH_INCREASED, SEARCH_DECREASED,
} feat_search_op_t;

typedef struct {
	uint16_t address;
	uint16_t bank;
	uint8_t value;
} feat_search_result_t;

/* Snapshots RAM; every byte matches. */
bool FeatSearchStart(GB_gameboy_t *gb);
bool FeatSearchActive(void);
/* Keeps the bytes for which op holds (now against the last snapshot, or
 * now against value) and snapshots again. Returns the matches left. */
size_t FeatSearchFilter(GB_gameboy_t *gb, feat_search_op_t op, uint8_t value);
size_t FeatSearchMatches(void);
size_t FeatSearchResults(feat_search_result_t *out, size_t max);
/* Adds a GameShark cheat holding a result at value. */
bool FeatSearchAddCheat(const feat_search_result_t *result, uint8_t value);
void FeatSearchFree(void);

#endif /* SBGC_FEAT_CHEATS_H */
