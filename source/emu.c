/* SPDX-License-Identifier: WTFPL */
/*
 * SameBoy GC: the running game — loading, battery saves, save states, and
 * applying settings to SameBoy and the video pipeline.
 *
 * Copyright (c) 2026 SameBoy GC contributors.
 */

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <malloc.h>
#include <string.h>
#include <gccore.h>

#include "emu.h"
#include "features/features.h"
#include "gb_audio.h"
#include "gb_input.h"
#include "gb_video.h"
#include "runahead.h"
#include "settings.h"
#include "storage.h"
#include "interp.h"
#include "sha1.h"
#include "colour.h"
#include "movie.h"
#include "osd.h"
#include "video_options.h"
#include "frontend.h"
#include "state.h"
#include "video.h"
#include "romfile.h"
#include "features/feat_internal.h" /* FeatFreeMemory */

#include "dmg_boot_bin.h"
#include "mgb_boot_bin.h"
#include "cgb0_boot_bin.h"
#include "cgb_boot_bin.h"
#include "agb_boot_bin.h"
#include "sgb_boot_bin.h"
#include "sgb2_boot_bin.h"

/* Write the battery this many frames after the game last touched it. */
#define BATTERY_QUIET_FRAMES 180

static GB_gameboy_t gb;
static bool loaded;
/* SameBoy's output. Frame interpolation (interp.c) gives each frame of a
 * display interval its own buffer, allocated while it is on (as many as the
 * frontend's ring has slots); otherwise only the first exists. */
#define PIXELS_SIZE (256 * 224 * sizeof(uint32_t))
static uint32_t pixels0[256 * 224] __attribute__((aligned(32)));
static uint32_t *pixels[FRONTEND_RING_MAX] = { pixels0 };
static unsigned pixels_slot; /* the buffer SameBoy writes into */

static bool reset_held;
/* The ROM file's size and SHA-1 (hex, computed when first asked for). */
static size_t rom_file_size;
static char rom_hash[41];
/* The frame counter: frames run since the game was loaded or reset. */
static unsigned frames_since_reset;
static bool cpu_allowed = true;
unsigned bench_frames_run;   /* Game Boy frames emulated (bench.c) */
static void *texture;
static unsigned src_width, src_height;

static char rom_path[1024];
static char base_path[1024]; /* rom_path without its extension */
static char title[17];

static uint8_t *battery_written; /* contents of the last battery write */
static int battery_written_size;
static bool battery_pending, battery_failed;
static unsigned battery_quiet;

/* The borrowed SGB border (Always border mode) has had its tiles put in
 * little-endian order; see sgb_transfer_fix. Only loading a ROM clears it. */
static bool borrowed_border_fixed;

/*
 * Works around SameBoy's load_default_border (Core/gb.c) on big-endian
 * machines. Its GB_BIG_ENDIAN block byte-swaps the border map and palette
 * *before* LOAD_BORDER() copies the native-endian arrays in, so they end up
 * native while every reader goes through LE16(). Since the core is built
 * with GB_BIG_ENDIAN defined (see the Makefile), LE16() really swaps, and the
 * default DMG/MGB/CGB/AGB borders of the Always border mode came out as
 * garbage. Call this right after each core call that reloads the default
 * border (GB_init, GB_load_rom_from_buffer, GB_switch_model_and_reset). It
 * does nothing when a borrowed SGB border is in place, as the core then
 * leaves the border alone. Remove once the core swaps after copying.
 */
static void default_border_fix(void)
{
#ifdef GB_BIG_ENDIAN
	if (gb.has_sgb_border)
		return;
	for (size_t i = 0; i < sizeof gb.borrowed_border.map / 2; i++)
		gb.borrowed_border.map[i] = __builtin_bswap16(gb.borrowed_border.map[i]);
	for (size_t i = 0; i < sizeof gb.borrowed_border.palette / 2; i++)
		gb.borrowed_border.palette[i] = __builtin_bswap16(gb.borrowed_border.palette[i]);
#endif
}

static uint32_t rgb_encode(GB_gameboy_t *g, uint8_t r, uint8_t gg, uint8_t b)
{
	return GBVideoEncodeRGB5A3(r, gg, b);
}

static void boot_rom_load(GB_gameboy_t *g, GB_boot_rom_t type)
{
	switch (type) {
		case GB_BOOT_ROM_DMG_0:
		case GB_BOOT_ROM_DMG:
			GB_load_boot_rom_from_buffer(g, dmg_boot_bin, dmg_boot_bin_size);
			break;
		case GB_BOOT_ROM_MGB:
			GB_load_boot_rom_from_buffer(g, mgb_boot_bin, mgb_boot_bin_size);
			break;
		case GB_BOOT_ROM_SGB:
			GB_load_boot_rom_from_buffer(g, sgb_boot_bin, sgb_boot_bin_size);
			break;
		case GB_BOOT_ROM_SGB2:
			GB_load_boot_rom_from_buffer(g, sgb2_boot_bin, sgb2_boot_bin_size);
			break;
		case GB_BOOT_ROM_CGB_0:
			GB_load_boot_rom_from_buffer(g, cgb0_boot_bin, cgb0_boot_bin_size);
			break;
		case GB_BOOT_ROM_AGB_0:
		case GB_BOOT_ROM_AGB:
			GB_load_boot_rom_from_buffer(g, agb_boot_bin, agb_boot_bin_size);
			break;
		default:
			GB_load_boot_rom_from_buffer(g, cgb_boot_bin, cgb_boot_bin_size);
	}
}

/* Cartridge header bytes the boot ROMs check. */
#define HEADER_CGB_FLAG  0x143 /* 0x80 CGB-capable, 0xC0 CGB-only */
#define HEADER_SGB_FLAG  0x146 /* 0x03 SGB-enhanced */
#define HEADER_LICENSEE  0x14B /* the SGB BIOS also wants 0x33 here */

/* The model Auto picks. A Super Game Boy only enables SGB features (MLT_REQ,
 * palettes, borders) when both 0x146 is 0x03 and the old licensee code is
 * 0x33, so Auto checks both. SGB2 runs at the Game Boy's own 4.194304 MHz
 * (SGB1 is 2.4% fast, see main.c), so Auto prefers it. */
static GB_model_t auto_model(const uint8_t *rom, size_t size)
{
	if (size <= HEADER_LICENSEE)
		return GB_MODEL_DMG_B;

	bool cgb = rom[HEADER_CGB_FLAG] & 0x80;
	bool cgb_only = cgb && (rom[HEADER_CGB_FLAG] & 0x40);
	bool sgb = rom[HEADER_SGB_FLAG] == 0x03 && rom[HEADER_LICENSEE] == 0x33;

	if (sgb && !cgb_only && (!cgb || settings.sgb_cgb == SGB_CGB_PREFER_SGB))
		return GB_MODEL_SGB2;
	return cgb ? GB_MODEL_CGB_E : GB_MODEL_DMG_B;
}

/* The model setting, then the CGB/AGB revision from source/features/. */
static GB_model_t base_model(const uint8_t *rom, size_t size)
{
	switch (settings.model) {
		case MODEL_DMG:     return GB_MODEL_DMG_B;
		case MODEL_MGB:     return GB_MODEL_MGB;
		case MODEL_CGB:     return GB_MODEL_CGB_E;
		case MODEL_AGB:     return GB_MODEL_AGB_A;
		case MODEL_SGB:     return GB_MODEL_SGB_NTSC;
		case MODEL_SGB2:    return GB_MODEL_SGB2;
		case MODEL_SGB_PAL: return GB_MODEL_SGB_PAL;
		default:            return auto_model(rom, size);
	}
}

static GB_model_t model_for(const uint8_t *rom, size_t size)
{
	return FeaturesModelRevision(base_model(rom, size));
}

static GB_border_mode_t border_for(int border)
{
	switch (border) {
		case BORDER_NEVER:  return GB_BORDER_NEVER;
		case BORDER_ALWAYS: return GB_BORDER_ALWAYS;
		default:            return GB_BORDER_SGB;
	}
}

static const GB_palette_t *palette_for(int palette)
{
	return FeaturesPalette(palette);
}

/* Re-lays the last frame for a new screen size (the Border setting changed in
 * the menu), so the paused game behind the menu still looks right: the game
 * area sits at (48, 40) in the 256x224 bordered picture. */
static void relayout_pixels(unsigned old_w, unsigned old_h, unsigned w, unsigned h)
{
	uint32_t *px = pixels[pixels_slot];
	const unsigned x0 = (256 - 160) / 2, y0 = (224 - 144) / 2;

	if (old_w == 160 && old_h == 144 && w == 256 && h == 224) {
		for (unsigned y = 144; y--;)
			memmove(&px[(y0 + y) * 256 + x0], &px[y * 160], 160 * sizeof *px);
		uint32_t black = rgb_encode(&gb, 0, 0, 0);
		for (unsigned y = 0; y < 224; y++)
			for (unsigned x = 0; x < 256; x++)
				if (y < y0 || y >= y0 + 144 || x < x0 || x >= x0 + 160)
					px[y * 256 + x] = black;
	} else if (old_w == 256 && old_h == 224 && w == 160 && h == 144) {
		for (unsigned y = 0; y < 144; y++)
			memmove(&px[y * 160], &px[(y0 + y) * 256 + x0], 160 * sizeof *px);
	}
}

/* (Re)builds the GX surfaces when the screen size or a surface setting changed. */
static void update_source(bool force)
{
	unsigned w = GB_get_screen_width(&gb);
	unsigned h = GB_get_screen_height(&gb);

	if (texture && !force && w == src_width && h == src_height && !FrontendSourceStale())
		return;

	if (texture) {
		FrontendFreeSource();
		relayout_pixels(src_width, src_height, w, h);
	}

	src_width = w;
	src_height = h;
	/* The Default screen size: a bare Game Boy picture fills 3/4 of the
	 * screen; a 256x224 border is a whole SNES picture, so it fills the
	 * screen as on a TV, 2x in 480-line modes (1:1 in 240p, like an SNES). */
	state.zoom_ratio = w > 160 ? 448. / 480. : default_state.zoom_ratio;
	texture = FrontendAllocSource(w, h);
	FrontendSetScreenMode(settings.screen_mode);

	/* The ring may have changed size: carry the frame on show over, and
	 * keep a buffer for each slot. The frontend left room for them. */
	unsigned ring = FrontendFrameRing();
	for (unsigned i = 1; i < ring; i++)
		if (!pixels[i] && !(pixels[i] = memalign(32, PIXELS_SIZE))) {
			FrontendTrimRing(i);
			ring = i;
			break;
		}
	if (pixels_slot >= ring) {
		memcpy(pixels[0], pixels[pixels_slot], PIXELS_SIZE);
		pixels_slot = 0;
		GB_set_pixels_output(&gb, pixels[0]);
	}
	for (unsigned i = ring > 1 ? ring : 1; i < FRONTEND_RING_MAX; i++) {
		if (pixels[i] != pixels0)
			free(pixels[i]);
		pixels[i] = NULL;
	}
	InterpReset(pixels_slot);
}

/* CGB "repeat" frames (the first after the LCD turns on) leave the output
 * alone, so a fresh interpolation buffer needs the previous frame. */
static void vblank(GB_gameboy_t *g, GB_vblank_type_t type)
{
	if (type == GB_VBLANK_TYPE_REPEAT && InterpActive() && FrontendFrameRing() > 1) {
		unsigned ring = FrontendFrameRing();
		memcpy(pixels[pixels_slot], pixels[(pixels_slot + ring - 1) % ring], src_width * src_height * 4);
	}
}

static void apply_video_state(void)
{
	state.filter = settings.filter;
	state.scale  = DisplayFilterScale(settings.filter);
	state.scaler = settings.scaler;
	state.dither = settings.dither;
}

void EmuReleaseSource(void)
{
	if (loaded || !texture)
		return;
	FrontendFreeSource();
	texture = NULL;
}

void EmuApplyVideoSettings(void)
{
	apply_video_state();
	if (loaded)
		update_source(true);
}

void EmuApplySettings(void)
{
	state.dither = settings.dither;
	GBAudioSetLowLatency(settings.audio_buffer == AUDIOBUF_LOW);

	/* Interpolation, colour profile, strobe, geometry and OSD. */
	bool rebuild = VideoOptionsApply();

	if (!loaded) {
		if (rebuild) {
			FrontendInvalidateSource(); /* rebuilt when a game loads */
			VideoOptionsCommit();
		}
		return;
	}

	GB_set_color_correction_mode(&gb, VideoOptionsColorCorrection(settings.color_correction));
	GB_set_palette(&gb, palette_for(settings.palette));
	GB_set_rumble_mode(&gb, settings.rumble ? GB_RUMBLE_CARTRIDGE_ONLY : GB_RUMBLE_DISABLED);
	if (!settings.rumble)
		GBInputRumbleStop();
	/* Changes the screen size: update_source below follows it. */
	GB_set_border_mode(&gb, border_for(settings.border));
	FeaturesApplySettings(&gb);

	bool need_source = !texture || rebuild || state.filter != settings.filter || state.scaler != settings.scaler ||
		GB_get_screen_width(&gb) != src_width || GB_get_screen_height(&gb) != src_height;
	apply_video_state();
	if (need_source)
		update_source(true);
	else
		FrontendSetScreenMode(settings.screen_mode);
	if (rebuild)
		VideoOptionsCommit();
}

static void battery_path(char *out, size_t size)
{
	snprintf(out, size, "%s.sav", base_path);
}

static void state_path(char *out, size_t size, unsigned slot)
{
	snprintf(out, size, "%s.s%u", base_path, slot % 10);
}

/* Remembers what is on the card so identical writes can be skipped. */
static void battery_remember(void)
{
	free(battery_written);
	battery_written = NULL;
	battery_written_size = GB_save_battery_size(&gb);
	if (battery_written_size > 0) {
		battery_written = malloc(battery_written_size);
		if (battery_written)
			GB_save_battery_to_buffer(&gb, battery_written, battery_written_size);
	}
}

static int battery_write(bool ram_only)
{
	int size = GB_save_battery_size(&gb);
	if (size <= 0 || !base_path[0])
		return 0;

	/* SameBoy serialises cartridge RAM first, followed by optional RTC data. */
	size_t ram_size = 0;
	const void *ram = GB_get_direct_access(&gb, GB_DIRECT_ACCESS_CART_RAM, &ram_size, NULL);
	if (battery_written && battery_written_size == size && ram_size <= (size_t)size &&
	    (ram_only || ram_size == (size_t)size) &&
	    (!ram_size || (ram && !memcmp(ram, battery_written, ram_size))))
		return 0;

	uint8_t *buf = malloc(size);
	if (!buf)
		return -1;
	if (GB_save_battery_to_buffer(&gb, buf, size)) {
		free(buf);
		return -1;
	}

	/* The cartridge RAM decides whether to write; the RTC part changes
	 * every second, so on its own it only counts for explicit saves. */
	size_t compare = ram_only && ram_size <= (size_t)size ? ram_size : (size_t)size;

	int result = 0;
	if (!battery_written || battery_written_size != size || memcmp(buf, battery_written, compare)) {
		char path[1100];
		battery_path(path, sizeof path);
		result = StorageReplace(path, buf, size) ? 1 : -1;
		if (result > 0) {
			free(battery_written);
			battery_written = buf;
			battery_written_size = size;
			buf = NULL;
		}
	}

	free(buf);
	return result;
}

int EmuSaveBattery(void)
{
	if (!loaded)
		return 0;
	int result = battery_write(false);
	battery_pending = battery_failed = result < 0;
	battery_quiet = 0;
	GB_clear_battery_dirty(&gb);
	return result;
}

void EmuBatteryTick(void)
{
	if (GB_get_battery_dirty(&gb)) {
		GB_clear_battery_dirty(&gb);
		battery_pending = true;
		battery_quiet = 0;
	} else if (battery_pending && ++battery_quiet >= BATTERY_QUIET_FRAMES) {
		int result = battery_write(!battery_failed);
		if (result < 0 && !battery_failed)
			OSDNotify("Save failed - retrying");
		if (result >= 0 && battery_failed)
			OSDNotify("Battery save recovered");
		battery_pending = battery_failed = result < 0;
		battery_quiet = 0;
	}
}

/* Room kept free beyond what an allocation needs: the menu, saves and
 * the picture surfaces still have to fit afterwards. */
#define MEMORY_SLACK (512 * 1024)

/* SameBoy doesn't check its allocations; a failed one is a write through
 * NULL, which crashes the console. So the big ones are checked first. */
static bool memory_for(size_t bytes)
{
	return FeatFreeMemory() >= bytes + MEMORY_SLACK;
}

static const char *load_error;

const char *EmuLoadError(void)
{
	return load_error;
}

/* The game's save, or NULL if it has none. If neither is certain, the game had
 * better not start: it would soon write a new save over the old one. */
static bool battery_read(uint8_t **data, size_t *size)
{
	char path[1100];
	battery_path(path, sizeof path);
	*data = NULL;
	if (!base_path[0])
		return true;
	if (!StorageRecover(path))
		return errno == ENOENT;
	*data = StorageReadFile(path, size, 4 * 1024 * 1024);
	return *data != NULL;
}

bool EmuLoad(const char *path, uint8_t *rom, size_t size)
{
	EmuUnload();
	load_error = "Couldn't start that ROM.";

	/* SameBoy keeps our buffer (RomBufferSize bytes, see romfile.h) as its
	 * ROM, so only its RAM and VRAM are still to come. Copying it instead
	 * held an 8 MB ROM twice: 16 of the ~16.4 MB free, so it loaded or
	 * not depending on what else (covers, the network) held memory. */
	if (!memory_for(0x10000 + 0x4000)) {
		free(rom);
		return false;
	}

	snprintf(rom_path, sizeof rom_path, "%s", path);
	snprintf(base_path, sizeof base_path, "%s", path);
	char *slash = strrchr(base_path, '/');
	char *dot = strrchr(base_path, '.');
	if (dot && (!slash || dot > slash))
		*dot = '\0';

	uint8_t *save;
	size_t save_size = 0;
	if (!battery_read(&save, &save_size)) {
		free(rom);
		load_error = "Can't read this game's save. A retries. Check the card.";
		return false;
	}

	GB_init(&gb, model_for(rom, size));
	borrowed_border_fixed = false;
	GB_set_boot_rom_load_callback(&gb, boot_rom_load);
	/* reloads the default border */
	GB_load_rom_from_owned_buffer(&gb, rom, size, RomBufferSize(size));
	rom_file_size = size;
	rom_hash[0] = '\0';
	default_border_fix();
	GB_set_rgb_encode_callback(&gb, rgb_encode);
	pixels_slot = 0;
	GB_set_pixels_output(&gb, pixels[0]);
	GB_set_vblank_callback(&gb, vblank);
	GB_set_rumble_callback(&gb, GBInputRumble);
	GBAudioAttach(&gb);

	GB_get_rom_title(&gb, title);
	frames_since_reset = 0;
	loaded = true;

	battery_failed = false;
	if (save)
		GB_load_battery_from_buffer(&gb, save, save_size);
	free(save);
	GB_reset(&gb);
	battery_remember();
	GB_clear_battery_dirty(&gb);
	battery_pending = false;
	FeaturesGameLoaded(&gb, base_path);

	apply_video_state();
	EmuApplySettings();
	update_source(false);
	FrontendSetScreenMode(settings.screen_mode);
	RunaheadRestart(true);
#ifdef SBGC_TEST_MOVIE
	/* Test builds: play a movie from the start (EXTRA_CFLAGS='-DSBGC_TEST_MOVIE="path"'). */
	char error[64];
	EmuPlayMovie(SBGC_TEST_MOVIE, error, sizeof error);
#endif
	return true;
}

void EmuUnload(void)
{
	if (!loaded)
		return;
	MovieStop();

	EmuSaveBattery();
	FeaturesGameUnloaded(&gb);
	GBInputRumbleStop();
	GBAudioStop();
	GB_free(&gb);
	RunaheadFree();
	loaded = false;

	free(battery_written);
	battery_written = NULL;
	battery_written_size = 0;
}

bool EmuLoaded(void)        { return loaded; }

const char *EmuROMHash(void)
{
	/* SameBoy's copy is the file followed by padding to a power of two:
	 * hash the file's bytes, the first time it's asked for. */
	if (loaded && !rom_hash[0] && gb.rom && rom_file_size <= gb.rom_size) {
		uint8_t digest[20];
		SHA1(gb.rom, rom_file_size, digest);
		SHA1Hex(digest, rom_hash);
	}
	return rom_hash;
}

double EmuFrameRate(void)
{
	/* SGB1 runs at 4.295454 MHz (NTSC) or 4.256274 MHz (PAL), the others
	 * at 4.194304 MHz; 70224 cycles a frame. */
	return (loaded ? GB_get_unmultiplied_clock_rate(&gb) : CPU_FREQUENCY) / 70224.;
}

GB_gameboy_t *EmuGB(void)   { return &gb; }
const char *EmuPath(void)   { return rom_path; }
const char *EmuTitle(void)  { return title; }

void EmuReset(void)
{
	if (!loaded)
		return;
	MovieStop();

	EmuSaveBattery();

	GB_model_t model = model_for(gb.rom, gb.rom_size);
	/* A Super Game Boy needs its state (about 75 KB) and a 256x224
	 * picture; refuse the switch rather than crash when memory is short. */
	bool to_sgb = (model & ~GB_MODEL_PAL_BIT & ~GB_MODEL_NO_SFC_BIT) == GB_MODEL_SGB ||
	              (model & ~GB_MODEL_NO_SFC_BIT) == GB_MODEL_SGB2; /* as GB_is_sgb */
	if (model != GB_get_model(&gb) && to_sgb && !gb.sgb &&
	    !memory_for(sizeof *gb.sgb + 256 * 224 * 8)) {
		OSDNotify("Not enough memory for Super Game Boy");
		model = GB_get_model(&gb);
	}
	if (model != GB_get_model(&gb)) {
		GB_switch_model_and_reset(&gb, model); /* reloads the default border */
		default_border_fix();
	} else
		GB_reset(&gb);
	FeaturesGameReset(&gb);

	EmuApplySettings();
	update_source(false);
	RunaheadRestart(false);
	frames_since_reset = 0;
}

void EmuSetResetHeld(bool held)
{
	reset_held = held;
	state.reset = held; /* the frontend fades the picture */
}

bool EmuResetHeld(void)
{
	return reset_held;
}

void EmuAllowCPU(bool allowed)
{
	cpu_allowed = allowed;
}

/* Opt-in speed option (-DSBGC_FRAMESKIP=n): SameBoy draws only 1 of every n + 1
 * frames. Only the picture is skipped (GB_set_rendering_disabled), so emulation and
 * sound are unchanged. 0 = off. */
#ifndef SBGC_FRAMESKIP
#define SBGC_FRAMESKIP 0
#endif
static bool frame_drawn = true;
/* The Game Boy whose frame is in the pixel buffer: run-ahead's copy, if it
 * ran (frame blending asks it which field it drew). */
static GB_gameboy_t *shown = &gb;

/*
 * Works around a big-endian bug in SameBoy's SGB VRAM transfers (Core/sgb.c,
 * GB_sgb_render): each 8-pixel row is assembled as a native uint16_t, low
 * bitplane in the low byte, but only palette (PAL_TRN) and border-map
 * (PCT_TRN) transfers go through LE16(), which (with GB_BIG_ENDIAN defined)
 * stores them little-endian to match their LE16() readers. Border tiles
 * (CHR_TRN) and attribute files (ATTR_TRN) are read back as bytes, so on the
 * GameCube their bitplanes come out swapped:
 * wrong border colours and attributes. When one of those transfers has just
 * finished (it does so at the end of a frame), put its rows in the
 * little-endian order the readers expect. The same goes for the border
 * that the Always border mode borrows from a hidden SGB for DMG and CGB
 * games. Remove once the core applies LE16() to every transfer.
 */
#ifdef GB_BIG_ENDIAN
enum { SGB_TRANSFER_LOW_TILES, SGB_TRANSFER_HIGH_TILES, SGB_TRANSFER_ATTRIBUTES = 4 }; /* sgb.c */

static void sgb_transfer_fix(GB_gameboy_t *g, uint8_t countdown_before)
{
	GB_sgb_t *sgb = g->sgb;
	if (!sgb || countdown_before != 1 || sgb->vram_transfer_countdown != 0)
		return;

	uint16_t *data;
	size_t words;
	switch (sgb->transfer_dest) {
		case SGB_TRANSFER_LOW_TILES:
			data = (uint16_t *)sgb->pending_border.tiles;
			words = 0x100 * 8;
			break;
		case SGB_TRANSFER_HIGH_TILES:
			data = (uint16_t *)sgb->pending_border.tiles + 0x800;
			words = 0x100 * 8;
			break;
		case SGB_TRANSFER_ATTRIBUTES:
			data = (uint16_t *)sgb->attribute_files;
			words = 0xFE * 8;
			break;
		default:
			return; /* palettes and the border map are already converted */
	}
	for (size_t i = 0; i < words; i++)
		data[i] = __builtin_bswap16(data[i]);
}

/* Also run on run-ahead's copy, which has the real Game Boy's border (and
 * so the same fixed state) and may be the one that borrows it. */
static void borrowed_border_fix(GB_gameboy_t *g)
{
	if (!g->has_sgb_border) {
		borrowed_border_fixed = false; /* none yet, or reset */
	} else if (!borrowed_border_fixed) {
		uint16_t *tiles = (uint16_t *)g->borrowed_border.tiles;
		for (size_t i = 0; i < sizeof g->borrowed_border.tiles / 2; i++)
			tiles[i] = __builtin_bswap16(tiles[i]);
		borrowed_border_fixed = true;
	}
}
#endif

/* One frame of the real Game Boy or of run-ahead's copy. */
static void run_frame(GB_gameboy_t *g)
{
#ifdef GB_BIG_ENDIAN
	uint8_t countdown = g->sgb ? g->sgb->vram_transfer_countdown : 0;
	GB_run_frame(g);
	sgb_transfer_fix(g, countdown);
	borrowed_border_fix(g);
#else
	GB_run_frame(g);
#endif
}

/* Run-ahead frames for this frame (see runahead.h). Off for the Game Boy
 * Camera, whose sensor noise comes from SameBoy's global random generator:
 * the copy would change what the real Game Boy sees. */
static unsigned runahead_frames(void)
{
	if (gb.cartridge_type && gb.cartridge_type->mbc_type == GB_CAMERA)
		return RunaheadFrames(0);
	return RunaheadFrames(settings.run_ahead);
}

/* A frame of the real Game Boy driven by the movie being played. */
static void movie_frame(GB_gameboy_t *g)
{
#ifdef GB_BIG_ENDIAN
	uint8_t countdown = g->sgb ? g->sgb->vram_transfer_countdown : 0;
	MovieRunFrame(g);
	sgb_transfer_fix(g, countdown);
	borrowed_border_fix(g);
#else
	MovieRunFrame(g);
#endif
}

void EmuRunFrame(const unsigned keys[GB_INPUT_PORTS])
{
	static const unsigned none[GB_INPUT_PORTS];
	bool movie = MoviePlaying();
	if (reset_held || !movie)
		GBInputApply(&gb, reset_held ? none : keys);
	if (reset_held)
		return;
	frames_since_reset++;

	shown = &gb;
	bool interp = InterpActive();
	/* A movie plays its own inputs, so there is no lag to hide. */
	unsigned ahead = movie ? RunaheadFrames(0) : runahead_frames();
	if (ahead) {
		/* The copy draws the picture; on the SGB the real frame must be
		 * drawn too (see RunaheadSpeculate). */
		GB_set_rendering_disabled(&gb, !gb.sgb);
	} else {
#if SBGC_FRAMESKIP
		/* Interpolation blends every frame, so it needs them all drawn. */
		static unsigned skip_phase;
		frame_drawn = interp || skip_phase == 0;
		skip_phase = skip_phase == SBGC_FRAMESKIP ? 0 : skip_phase + 1;
		if (!frame_drawn)
			GB_set_rendering_disabled(&gb, true);
#else
		/* The caller (source/features/) chose whether this frame is drawn. */
		frame_drawn = true;
#endif
	}

	/* Frames that aren't drawn (fast-forward's in-between ones, the real
	 * frames under run-ahead) don't take an interpolation slot. */
	bool rendered = !gb.disable_rendering;
	if (interp && rendered) {
		pixels_slot = InterpNextSlot();
		GB_set_pixels_output(&gb, pixels[pixels_slot]);
	}

	RunaheadRealFrame(&gb, movie ? movie_frame : run_frame, ahead);

	if (interp && rendered)
		InterpFrameDone();
	else if (interp)
		InterpFrameSkipped();
	OSDFrameRun();
	bench_frames_run++;
}

void EmuRunAhead(void)
{
	/* With interpolation, run-ahead's frame goes in a slot of its own and
	 * starts the window afresh (weight 0): it is what's shown, and the
	 * real frames under it aren't drawn. */
	bool interp = InterpActive();
	unsigned slot = interp ? InterpPeekSlot() : 0;
	if (interp)
		GB_set_pixels_output(&gb, pixels[slot]); /* the copy draws there */

	GB_gameboy_t *ahead = RunaheadSpeculate(&gb, run_frame, NULL);
	if (ahead) {
		shown = ahead;
		frame_drawn = true;
		if (interp) {
			pixels_slot = slot;
			InterpFrameDoneAt(0);
		}
	} else if (interp) {
		GB_set_pixels_output(&gb, pixels[pixels_slot]);
	}
}

void EmuSetRunAheadSuspended(bool suspended)
{
	RunaheadSuspend(suspended);
}

int EmuRunAheadLimit(void)
{
	if (!loaded || !settings.run_ahead)
		return -1;
	unsigned limit = gb.cartridge_type && gb.cartridge_type->mbc_type == GB_CAMERA ? 0 : RunaheadLimit();
	return limit < (unsigned)settings.run_ahead ? (int)limit : -1;
}

static void convert_slot(unsigned slot)
{
	GBVideoConvertRGB5A3(FrontendSourceBuffer(slot), pixels[slot], src_width, src_height);
}

void EmuDrawFrame(bool faded)
{
	if (!texture) {
		OSDNotify("Video memory full - change filter");
		OSDDraw();
		return;
	}
	RunaheadDrawn(state.retrace, VideoRetracesPerDraw(),
		1e6 * VideoRetracesPerDraw() / VideoRefreshRate());
	OSDSetFrameCount(frames_since_reset);
	if (ColourCPU() && cpu_allowed && !faded && !reset_held) {
		/* High-Fidelity's CPU writer (colour.h): the newest picture straight
		 * into the XFB, without the GX path's filters or blending. A menu
		 * over the game goes back to GX, which converts the frame then. */
		ColourWrite(pixels[pixels_slot], 4, src_width, src_height, src_width);
	} else if (InterpActive()) {
		InterpDraw(faded || reset_held, convert_slot);
	} else {
		if (frame_drawn && !FeaturesConvertFrame(shown, texture, pixels[0], src_width, src_height))
			GBVideoConvertRGB5A3(texture, pixels[0], src_width, src_height);
		FrontendDrawFrame(faded || reset_held);
	}
	OSDDraw();
}

bool EmuPlayMovie(const char *path, char *error, unsigned error_size)
{
	if (!loaded) {
		snprintf(error, error_size, "No game is running.");
		return false;
	}
	if (!MovieLoad(path, error, error_size))
		return false;
	/* Movies play from power-on. */
	EmuReset();
	MovieStart();
	return true;
}

void EmuStopMovie(void)
{
	MovieStop();
}

bool EmuMoviePlaying(void)
{
	return MoviePlaying();
}

void EmuThumbnail(uint16_t *out, unsigned width, unsigned height)
{
	for (unsigned y = 0; y < height; y++)
		for (unsigned x = 0; x < width; x++)
			*out++ = pixels[pixels_slot][(y * src_height / height) * src_width + x * src_width / width];
}

bool EmuStateExists(unsigned slot)
{
	char path[1100];
	state_path(path, sizeof path, slot);
	return StorageRecover(path);
}

bool EmuSaveState(unsigned slot)
{
	if (!loaded || !base_path[0])
		return false;

	size_t size = GB_get_save_state_size(&gb);
	uint8_t *buf = malloc(size);
	if (!buf)
		return false;
	GB_save_state_to_buffer(&gb, buf);

	char path[1100];
	state_path(path, sizeof path, slot);
	bool ok = StorageReplace(path, buf, size);
	free(buf);
	if (ok)
		OSDMessage("State %u saved", slot % 10);
	return ok;
}

bool EmuLoadState(unsigned slot)
{
	if (!loaded)
		return false;

	char path[1100];
	state_path(path, sizeof path, slot);

	size_t size;
	uint8_t *buf = StorageRecover(path) ? StorageReadFile(path, &size, 4 * 1024 * 1024) : NULL;
	if (!buf)
		return false;

	int err = GB_load_state_from_buffer(&gb, buf, size);
	free(buf);
	if (err)
		return false;

	MovieStop();
	/* A state can switch models (and so screen sizes). */
	EmuApplySettings();
	update_source(false);
	RunaheadRestart(false);
	OSDMessage("State %u loaded", slot % 10);
	return true;
}

void EmuPause(void)
{
	GBInputRumbleStop();
	GBAudioStop();
	RunaheadRestart(false);
}

void EmuResume(void)
{
}
