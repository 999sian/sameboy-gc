/* SPDX-License-Identifier: WTFPL */
/*
 * SameBoy GC: fast in-memory snapshots (see snapshot.h).
 *
 * Copyright (c) 2026 SameBoy GC contributors.
 */

#include <stdlib.h>
#include <string.h>

#include "snapshot.h"

void SnapshotParts(const GB_gameboy_t *gb, snapshot_part_t parts[SNAP_PARTS])
{
	parts[SNAP_STRUCT] = (snapshot_part_t){ (void *)gb, sizeof *gb };
	parts[SNAP_RAM] = (snapshot_part_t){ gb->ram, gb->ram_size };
	parts[SNAP_VRAM] = (snapshot_part_t){ gb->vram, gb->vram_size };
	parts[SNAP_MBC_RAM] = (snapshot_part_t){ gb->mbc_ram, gb->mbc_ram ? gb->mbc_ram_size : 0 };
	parts[SNAP_SGB] = (snapshot_part_t){ gb->sgb, gb->sgb ? sizeof *gb->sgb : 0 };
}

/* The printer's and Workboy's data aren't used (timing.c runs the printer
 * for its callbacks too). */
static bool no_accessory(const GB_gameboy_t *gb)
{
	return gb->accessory == GB_ACCESSORY_NONE && !gb->printer_callback && !gb->printer_done_callback;
}

#define FIELD_START(f) offsetof(GB_gameboy_t, f)
#define FIELD_END(f)   (offsetof(GB_gameboy_t, f) + sizeof(((GB_gameboy_t *)0)->f))
/* The union of the printer and the Workboy. */
#define ACCESSORY_START FIELD_START(printer)
#define ACCESSORY_END   (FIELD_END(printer) > FIELD_END(workboy) ? FIELD_END(printer) : FIELD_END(workboy))
_Static_assert(FIELD_START(printer) == FIELD_START(workboy), "printer and workboy share a union");

unsigned SnapshotStructRanges(const GB_gameboy_t *gb, size_t start[SNAP_STRUCT_RANGES],
                              size_t end[SNAP_STRUCT_RANGES])
{
	/* In struct order. */
	size_t skip[4][2];
	unsigned skips = 0;
	if (no_accessory(gb)) {
		skip[skips][0] = ACCESSORY_START;
		skip[skips++][1] = ACCESSORY_END;
	}
	skip[skips][0] = FIELD_START(borrowed_border);
	skip[skips++][1] = FIELD_END(borrowed_border);
#ifndef GB_DISABLE_CHEATS
	skip[skips][0] = FIELD_START(cheat_hash);
	skip[skips++][1] = FIELD_END(cheat_hash);
#endif
	skip[skips][0] = FIELD_START(boot_rom);
	skip[skips++][1] = FIELD_END(boot_rom);

	unsigned n = 0;
	size_t from = 0;
	for (unsigned i = 0; i <= skips; i++) {
		/* Whole words, widened outwards: the partial words at the ends of
		 * skipped fields are compared too. */
		size_t to = i < skips ? (skip[i][0] + 3) & ~(size_t)3 : sizeof(GB_gameboy_t);
		if (to > from) {
			start[n] = from;
			end[n] = to;
			n++;
		}
		if (i < skips)
			from = skip[i][1] & ~(size_t)3;
	}
	return n;
}

/*
 * The fields SnapshotRestore keeps from the live Game Boy: what belongs to
 * the frontend, not the emulated machine. Every field SnapshotStructRanges
 * skips must be here.
 */
#define KEEP_COMMON(X) \
	/* ROM and buffers */ \
	X(rom) X(rom_size) X(cartridge_type) X(mbc1_wiring) X(is_mbc30) \
	X(ram) X(vram) X(mbc_ram) X(screen) X(sgb) \
	/* Settings */ \
	X(dmg_palette) X(color_correction_mode) X(light_temperature) X(use_faux_analog) \
	X(border_mode) X(objects_disabled) X(background_disabled) \
	X(illegal_inputs_allowed) X(no_bouncing_emulation) \
	X(rtc_mode) X(rtc_second_length) X(clock_rate) X(unmultiplied_clock_rate) X(clock_multiplier) \
	X(turbo) X(turbo_dont_skip) X(turbo_cap_multiplier) X(enable_skipped_frame_vblank_callbacks) \
	X(disable_rendering) X(rumble_mode) X(boot_rom) X(gbs_header) \
	/* The border Always mode borrowed from a hidden SGB (emu.c fixes its \
	 * byte order once) */ \
	X(borrowed_border) X(tried_loading_sgb_border) X(has_sgb_border) \
	/* Host timing */ \
	X(last_sync) X(last_render) X(running_thread_id) \
	/* Sound output: the sample rate and what is derived from it and the \
	 * clock rate, the output and its settings */ \
	X(apu_output.sample_rate) X(apu_output.max_cycles_per_sample) \
	X(apu_output.quick_fraction_multiply_cache) X(apu_output.dac_decay_step) \
	X(apu_output.dac_attack_step) X(apu_output.dac_step_rate) X(apu_output.channel_muted) \
	X(apu_output.highpass_mode) X(apu_output.highpass_rate) X(apu_output.sample_callback) \
	X(apu_output.interference_volume) X(apu_output.output_file) X(apu_output.output_format) \
	X(apu_output.output_error) X(apu_output.vgm_pending_samples) X(apu_output.vgm_total_samples) \
	X(apu_output.vgm_sample_fraction) X(apu_output.vgm_clock_rate) \
	/* Callbacks */ \
	X(user_data) X(log_callback) X(input_callback) X(async_input_callback) \
	X(rgb_encode_callback) X(vblank_callback) X(infrared_callback) \
	X(camera_get_pixel_callback) X(camera_update_request_callback) X(rumble_callback) \
	X(serial_transfer_bit_start_callback) X(serial_transfer_bit_end_callback) \
	X(update_input_hint_callback) X(joyp_write_callback) X(icd_pixel_callback) \
	X(icd_hreset_callback) X(icd_vreset_callback) X(read_memory_callback) \
	X(write_memory_callback) X(boot_rom_load_callback) X(printer_callback) \
	X(printer_done_callback) X(workboy_set_time_callback) X(workboy_get_time_callback) \
	X(execution_callback) X(lcd_line_callback) X(lcd_status_callback)

#ifndef GB_DISABLE_CHEATS
#define KEEP_CHEATS(X) X(cheat_enabled) X(cheat_count) X(cheats) X(cheat_hash)
#else
#define KEEP_CHEATS(X)
#endif
#ifndef GB_DISABLE_REWIND
#define KEEP_REWIND(X) X(rewind_buffer_length) X(rewind_state_size) X(rewind_sequences) \
	X(rewind_pos) X(rewind_disable_invalidation)
#else
#define KEEP_REWIND(X)
#endif

bool SnapshotRestore(GB_gameboy_t *gb, const void *const saved[SNAP_PARTS])
{
	/* Big enough that it shouldn't live on the stack. */
	static GB_gameboy_t live;
	memcpy(&live, gb, sizeof live);
	memcpy(gb, saved[SNAP_STRUCT], sizeof *gb);
#define X(f) memcpy(&gb->f, &live.f, sizeof gb->f);
	KEEP_COMMON(X)
	KEEP_CHEATS(X)
	KEEP_REWIND(X)
	/* Not state without an accessory (and not compared, see above). */
	if (no_accessory(gb)) {
		X(printer)
		X(workboy)
	}
#undef X

	memcpy(gb->ram, saved[SNAP_RAM], gb->ram_size);
	memcpy(gb->vram, saved[SNAP_VRAM], gb->vram_size);
	bool mbc_changed = false;
	if (gb->mbc_ram && memcmp(gb->mbc_ram, saved[SNAP_MBC_RAM], gb->mbc_ram_size)) {
		memcpy(gb->mbc_ram, saved[SNAP_MBC_RAM], gb->mbc_ram_size);
		mbc_changed = true;
	}
	gb->battery_dirty = live.battery_dirty || mbc_changed;
	SnapshotChanged(); /* copies of the cartridge RAM may be stale */
	if (gb->sgb)
		memcpy(gb->sgb, saved[SNAP_SGB], sizeof *gb->sgb);

	/* The colour tables, from the restored palettes and today's settings
	 * (as SameBoy does after loading a state). */
	if (GB_is_cgb(gb)) {
		for (unsigned i = 0; i < 32; i++) {
			GB_palette_changed(gb, false, i * 2);
			GB_palette_changed(gb, true, i * 2);
		}
	} else {
		GB_update_dmg_palette(gb);
	}

	const GB_gameboy_t *then = saved[SNAP_STRUCT];
	if (gb->model != live.model) {
		/* From before a loaded state that changed the model (SGB and SGB2
		 * have the same memory, but not the same clock). */
		GB_update_clock_rate(gb);
	} else if (then->clock_rate != gb->clock_rate || then->apu_output.sample_rate != gb->apu_output.sample_rate) {
		/* Saved at another clock rate (slow motion): the fast-forward
		 * budget and the sound's cycle counts were worked out for that. */
		GB_set_sample_rate(gb, gb->apu_output.sample_rate);
	}
	return mbc_changed;
}

void SnapshotCopyBytes(void *restrict dst, const void *restrict src, size_t size)
{
#ifdef __PPC__
	/* newlib's memcpy moves a word at a time. The FPU moves two, and dcbz
	 * makes each 32-byte cache line of dst without reading its old contents
	 * from memory first. That needs whole lines of cached memory, so the
	 * ends go through memcpy. */
	typedef struct { double d[4]; } __attribute__((may_alias)) line_t;
	if (size >= 128 && !(((uintptr_t)dst ^ (uintptr_t)src) & 7)) {
		size_t head = -(uintptr_t)dst & 31;
		memcpy(dst, src, head);
		line_t *to = (line_t *)((uint8_t *)dst + head);
		const line_t *from = (const line_t *)((const uint8_t *)src + head);
		size -= head;
		for (size_t n = size / sizeof *to; n; n--, to++, from++) {
			double d0 = from->d[0], d1 = from->d[1], d2 = from->d[2], d3 = from->d[3];
			__asm__ volatile ("dcbz 0,%1" : "=m" (*to) : "r" (to));
			to->d[0] = d0;
			to->d[1] = d1;
			to->d[2] = d2;
			to->d[3] = d3;
		}
		dst = to;
		src = from;
		size %= sizeof *to;
	}
#endif
	memcpy(dst, src, size);
}

static unsigned generation;

static bool reserve(uint8_t **buf, size_t *cap, size_t need)
{
	if (need <= *cap)
		return true;
	free(*buf);
	*buf = malloc(need);
	*cap = *buf ? need : 0;
	return *buf != NULL;
}

bool SnapshotCopy(snapshot_copy_t *c, const GB_gameboy_t *src)
{
	if (!reserve(&c->ram, &c->ram_cap, src->ram_size) ||
	    !reserve(&c->vram, &c->vram_cap, src->vram_size) ||
	    !reserve(&c->mbc_ram, &c->mbc_ram_cap, src->mbc_ram_size))
		return false;
	if (src->sgb && !c->sgb && !(c->sgb = malloc(sizeof *c->sgb)))
		return false;
	if (c->generation != generation) {
		c->mbc_ram_synced = false;
		c->generation = generation;
	}

	if (no_accessory(src)) {
		/* All but the unused 32 KiB. */
		SnapshotCopyBytes(&c->gb, src, ACCESSORY_START);
		SnapshotCopyBytes((uint8_t *)&c->gb + ACCESSORY_END, (const uint8_t *)src + ACCESSORY_END,
		                  sizeof c->gb - ACCESSORY_END);
	} else {
		SnapshotCopyBytes(&c->gb, src, sizeof c->gb);
	}
	/* The separately allocated memory, at the copy's own addresses. */
	c->gb.ram = c->ram;
	SnapshotCopyBytes(c->ram, src->ram, src->ram_size);
	c->gb.vram = c->vram;
	SnapshotCopyBytes(c->vram, src->vram, src->vram_size);
	c->gb.mbc_ram = src->mbc_ram ? c->mbc_ram : NULL;
	if (src->mbc_ram && !c->mbc_ram_synced)
		SnapshotCopyBytes(c->mbc_ram, src->mbc_ram, src->mbc_ram_size);
#ifdef SNAPSHOT_VERIFY
	if (src->mbc_ram && memcmp(c->mbc_ram, src->mbc_ram, src->mbc_ram_size))
		abort();
#endif
	c->mbc_ram_synced = true;
	c->gb.sgb = src->sgb ? c->sgb : NULL;
	if (src->sgb)
		SnapshotCopyBytes(c->sgb, src->sgb, sizeof *c->sgb);
	return true;
}

void SnapshotCopyFree(snapshot_copy_t *c)
{
	free(c->ram);
	free(c->vram);
	free(c->mbc_ram);
	free(c->sgb);
	c->ram = c->vram = c->mbc_ram = NULL;
	c->sgb = NULL;
	c->ram_cap = c->vram_cap = c->mbc_ram_cap = 0;
	c->mbc_ram_synced = false;
}

unsigned SnapshotGeneration(void)
{
	return generation;
}

void SnapshotChanged(void)
{
	generation++;
}
