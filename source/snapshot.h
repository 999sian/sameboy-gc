/* SPDX-License-Identifier: WTFPL */
/*
 * SameBoy GC: fast in-memory snapshots of a Game Boy, shared by run-ahead
 * (runahead.c, which runs a copy) and rewind (rewind_ring.c, which keeps
 * a history and puts the real Game Boy back to it).
 *
 * A Game Boy's whole state is the GB_gameboy_t struct (all of it, the
 * "unsaved" section included: the APU's output filters, the pending cycle
 * counts and the fast-forward budget are state too, and a save state
 * would leave them behind) plus the memory the struct points to: RAM,
 * VRAM, cartridge RAM and the SGB's data. Copying those is much cheaper
 * than a save state, which serialises section by section and, on load,
 * re-derives cached state.
 *
 * Cartridge RAM is often the biggest part (128 KiB for uCity) and games
 * seldom write it, so users copy or compare it only after a write: the
 * core sets battery_dirty on every write, and SnapshotGeneration() changes
 * whenever the frontend changes the Game Boy from outside (a load, reset
 * or loaded state).
 *
 * Free of libogc, so it can be tested on the host (tests/).
 *
 * Copyright (c) 2026 SameBoy GC contributors.
 */

#ifndef SBGC_SNAPSHOT_H
#define SBGC_SNAPSHOT_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <Core/gb.h>

enum { SNAP_STRUCT, SNAP_RAM, SNAP_VRAM, SNAP_MBC_RAM, SNAP_SGB, SNAP_PARTS };

typedef struct {
	void *data;  /* NULL (and size 0) if the Game Boy has none */
	size_t size;
} snapshot_part_t;

/* The parts of gb's state, where they are in gb. */
void SnapshotParts(const GB_gameboy_t *gb, snapshot_part_t parts[SNAP_PARTS]);

/*
 * Byte ranges of gb's struct that hold emulation state worth comparing:
 * all of it except big fields restore never takes back (the borrowed SGB
 * border, the boot ROM, the cheat table) and, with no accessory connected,
 * the printer's and Workboy's 32 KiB. Word-aligned, widened to whole
 * words. Returns how many (at most SNAP_STRUCT_RANGES).
 */
#define SNAP_STRUCT_RANGES 5
unsigned SnapshotStructRanges(const GB_gameboy_t *gb, size_t start[SNAP_STRUCT_RANGES],
                              size_t end[SNAP_STRUCT_RANGES]);

/*
 * Puts a live Game Boy back to saved parts (as SnapshotParts lays them
 * out; struct, RAM, VRAM, cartridge RAM and SGB data, with the same sizes
 * as gb's own). Keeps what belongs to the frontend rather than to the
 * emulated machine: gb's buffers, ROM, callbacks, settings (palette,
 * colour correction, border mode, clock multiplier, sample rate, ...),
 * cheats, the borrowed SGB border and host timing (and the accessory's
 * data if the saved state has no accessory). Recomputes the colour
 * tables from the restored palettes with the current settings. Returns
 * true if the cartridge RAM changed (battery_dirty is then set).
 */
bool SnapshotRestore(GB_gameboy_t *gb, const void *const saved[SNAP_PARTS]);

/*
 * A runnable copy of a Game Boy (run-ahead's): the struct, with its own
 * RAM, VRAM, cartridge RAM and SGB data. ROM, cartridge_type and
 * dmg_palette (constant tables), screen (the frontend's pixel buffer) and
 * the cheat lists (only read while running) are shared with the original.
 * Callbacks are left as they are: the caller decides what the copy may do.
 * With no accessory connected, the printer's and Workboy's data isn't copied.
 */
typedef struct {
	GB_gameboy_t gb;
	uint8_t *ram, *vram, *mbc_ram;
	size_t ram_cap, vram_cap, mbc_ram_cap;
	GB_sgb_t *sgb;
	/* The copy's cartridge RAM still equals the original's: neither was
	 * written since the last copy. Users clear it when either was
	 * (battery_dirty); a new SnapshotGeneration clears it too. */
	bool mbc_ram_synced;
	unsigned generation;
} snapshot_copy_t;

/* Refreshes c from src. False if out of memory. */
bool SnapshotCopy(snapshot_copy_t *c, const GB_gameboy_t *src);
void SnapshotCopyFree(snapshot_copy_t *c);

/* memcpy for tens of kilobytes, twice as fast on the GameCube. Cached
 * memory only (it uses dcbz), which malloc's and static memory are. */
void SnapshotCopyBytes(void *restrict dst, const void *restrict src, size_t size);

/* Changes whenever the frontend changes the real Game Boy from outside
 * (see SnapshotChanged): copies of its cartridge RAM may be stale. */
unsigned SnapshotGeneration(void);
void SnapshotChanged(void);

#endif /* SBGC_SNAPSHOT_H */
