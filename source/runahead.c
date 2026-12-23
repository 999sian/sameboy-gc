/* SPDX-License-Identifier: WTFPL */
/*
 * SameBoy GC: run-ahead (see runahead.h).
 *
 * The speculative frames run on a second GB_gameboy_t, refreshed from the
 * real one each displayed frame with plain memcpy. That is much cheaper than
 * SameBoy's save states (which serialise section by section and, on load,
 * re-derive cached state), and since the real instance is never restored,
 * nothing it does can drift from a run without run-ahead.
 *
 * Copyright (c) 2026 SameBoy GC contributors.
 */

#include <stdlib.h>
#include <string.h>
#include "runahead.h"
#include "snapshot.h"

#ifdef GEKKO
#include <gccore.h>
#include "features/feat_internal.h"
#include <ogc/lwp_watchdog.h>
static uint64_t now_us(void) { return ticks_to_microsecs(gettime()); }
#else
#include <time.h>
static uint64_t now_us(void)
{
	struct timespec ts;
	clock_gettime(CLOCK_MONOTONIC, &ts);
	return (uint64_t)ts.tv_sec * 1000000 + ts.tv_nsec / 1000;
}
#endif

/* ---- Snapshot --------------------------------------------------------- */

static snapshot_copy_t copy; /* snapshot.c's runnable copy */
static uint32_t snapshot_us;

static void quiet_sample(GB_gameboy_t *gb, GB_sample_t *sample)
{
	(void)gb;
	(void)sample;
}

static void quiet_log(GB_gameboy_t *gb, const char *string, GB_log_attributes_t attributes)
{
	(void)gb;
	(void)string;
	(void)attributes;
}

GB_gameboy_t *RunaheadSnapshot(const GB_gameboy_t *real)
{
	uint64_t start = now_us();

#ifdef GEKKO
	/* Only check when the copy needs to grow. Preserve room for saves,
	 * the pause menu and a replacement video surface. */
	size_t need = (real->ram_size > copy.ram_cap ? real->ram_size : 0) +
	              (real->vram_size > copy.vram_cap ? real->vram_size : 0) +
	              (real->mbc_ram_size > copy.mbc_ram_cap ? real->mbc_ram_size : 0) +
	              (real->sgb && !copy.sgb ? sizeof *real->sgb : 0);
	if (need && FeatFreeMemory() < need + (1u << 20))
		return NULL;
#endif
	/* Everything, including the "unsaved" section (see snapshot.h). */
	if (!SnapshotCopy(&copy, real))
		return NULL;
	GB_gameboy_t *c = &copy.gb;
	c->battery_dirty = false; /* to see whether the copy writes it */

	/* No side effects: sound, rumble, logs, the printer, the link cable,
	 * the camera and every other callback that reaches the outside world.
	 * The sample rate goes to 0, so the APU does no band-limited synthesis
	 * at all (its emulated registers still run, so games see no change). */
	GB_set_sample_rate(c, 0);
	c->apu_output.sample_callback = quiet_sample;
	c->apu_output.output_file = NULL;
	c->log_callback = quiet_log;
	c->input_callback = NULL;
	c->async_input_callback = NULL;
	c->vblank_callback = NULL;
	c->infrared_callback = NULL;
	c->camera_get_pixel_callback = NULL;
	c->camera_update_request_callback = NULL;
	c->rumble_callback = NULL;
	c->serial_transfer_bit_start_callback = NULL;
	c->serial_transfer_bit_end_callback = NULL;
	c->update_input_hint_callback = NULL;
	c->joyp_write_callback = NULL;
	c->icd_pixel_callback = NULL;
	c->icd_hreset_callback = NULL;
	c->icd_vreset_callback = NULL;
	c->read_memory_callback = NULL;
	c->write_memory_callback = NULL;
	c->printer_callback = NULL;
	c->printer_done_callback = NULL;
	c->workboy_set_time_callback = NULL;
	c->workboy_get_time_callback = NULL;
	c->execution_callback = NULL;
	c->lcd_line_callback = NULL;
	c->lcd_status_callback = NULL;
#ifndef GB_DISABLE_REWIND
	c->rewind_sequences = NULL;
	c->rewind_buffer_length = 0;
#endif
#ifndef GB_DISABLE_DEBUGGER
	c->debug_disable = true;
#endif

	snapshot_us = now_us() - start;
	return c;
}

void RunaheadFree(void)
{
	SnapshotCopyFree(&copy);
}

uint32_t RunaheadLastSnapshotUs(void)
{
	return snapshot_us;
}

/* ---- Speed guard ------------------------------------------------------ */

/*
 * Every WINDOW draws the guard looks at how many draws missed their VI
 * retrace and at what the frames cost. It lowers the limit at once when
 * draws are missed or the cost no longer fits, and raises it again only
 * after RAISE_WINDOWS windows in a row in which one more frame would fit
 * with room to spare.
 */
#define WINDOW        60
#define RAISE_WINDOWS 3
#define FIT           0.85 /* share of the draw period the emulation may use */
#define FIT_RAISE     0.75 /* ... and before raising the limit */

static unsigned requested_frames, limit = RUNAHEAD_MAX;
static bool suspended;

static struct {
	unsigned draws, missed, snapshots, spec_frames, real_frames;
	uint64_t real_us, snapshot_us, spec_us;
} win;
static unsigned good_windows;
static double spec_frame_est, snapshot_est; /* µs, from the last windows that had them */
static bool have_retrace;
static uint32_t last_retrace;

/* Since the last draw: real frames run, and what they and the copy cost. */
static unsigned pending_frames, frames_since_draw, spec_frames_since_draw;
static uint64_t pending_real_us, pending_spec_us, pending_snapshot_us;
static bool speculated;

void RunaheadRestart(bool new_game)
{
	memset(&win, 0, sizeof win);
	good_windows = 0;
	have_retrace = false;
	pending_frames = frames_since_draw = spec_frames_since_draw = 0;
	pending_real_us = pending_spec_us = pending_snapshot_us = 0;
	speculated = false;
	/* A load, reset or state may have changed the real Game Boy. */
	SnapshotChanged();
	if (new_game) {
		/* Each game is tried at the setting first. */
		limit = requested_frames ? requested_frames : RUNAHEAD_MAX;
		spec_frame_est = snapshot_est = 0;
	}
}

unsigned RunaheadFrames(unsigned requested)
{
	if (requested > RUNAHEAD_MAX)
		requested = RUNAHEAD_MAX;
	if (requested != requested_frames) {
		/* A new setting is tried as asked; the guard lowers it if needed. */
		if (!requested)
			RunaheadFree();
		requested_frames = requested;
		RunaheadRestart(true);
	}
	if (suspended)
		return 0;
	return requested < limit ? requested : limit;
}

unsigned RunaheadLimit(void)
{
	return requested_frames < limit ? requested_frames : limit;
}

void RunaheadSuspend(bool s)
{
	if (s != suspended) {
		suspended = s;
		RunaheadRestart(false);
	}
}

static double predicted_us(unsigned frames, double real_per_draw)
{
	return real_per_draw + (frames ? snapshot_est + frames * spec_frame_est : 0);
}

static void guard_window(double period_us)
{
	unsigned current = RunaheadLimit();
	double real_per_draw = (double)win.real_us / win.draws;

	if (win.spec_frames)
		spec_frame_est = (double)win.spec_us / win.spec_frames;
	else if (!spec_frame_est && win.real_frames)
		/* Not measured yet: a drawn frame costs a little more than a
		 * real one, whose picture is off. */
		spec_frame_est = 1.25 * win.real_us / win.real_frames;
	if (win.snapshots)
		snapshot_est = (double)win.snapshot_us / win.snapshots;

	if (win.missed >= 2 || predicted_us(current, real_per_draw) > period_us) {
		/* Too slow: the largest count that fits, and at least one less. */
		unsigned fit = current ? current - 1 : 0;
		while (fit && predicted_us(fit, real_per_draw) > FIT * period_us)
			fit--;
		limit = fit;
		good_windows = 0;
	} else if (current < requested_frames && !win.missed &&
	           predicted_us(current + 1, real_per_draw) <= FIT_RAISE * period_us) {
		if (++good_windows >= RAISE_WINDOWS) {
			limit = current + 1;
			good_windows = 0;
		}
	} else {
		good_windows = 0;
	}

	memset(&win, 0, sizeof win);
}

/* ---- Frames ----------------------------------------------------------- */

void RunaheadRealFrame(GB_gameboy_t *real, runahead_step_t step, unsigned frames)
{
	uint64_t start = now_us();
	step(real);
	if (real->battery_dirty)
		copy.mbc_ram_synced = false;
	pending_real_us += now_us() - start;
	pending_frames = frames;
	frames_since_draw++;
	speculated = false;
}

GB_gameboy_t *RunaheadSpeculate(GB_gameboy_t *real, runahead_step_t step, runahead_input_t input)
{
	unsigned frames = pending_frames;
	if (speculated || !frames_since_draw || !frames)
		return NULL;
	speculated = true;

	GB_gameboy_t *ahead = RunaheadSnapshot(real);
	if (!ahead) {
		RunaheadFree();
		limit = 0; /* out of memory: run-ahead stays off for this game */
		return NULL;
	}
	pending_snapshot_us += snapshot_us;

	uint64_t start = now_us();
	for (unsigned i = 0; i < frames; i++) {
		if (input)
			input(ahead, i);
		/* Only the frame that is shown is drawn. Except on the SGB:
		 * its screen mask can freeze the picture of the last frame
		 * drawn before it, so every frame is. */
		GB_set_rendering_disabled(ahead, i + 1 < frames && !ahead->sgb);
		step(ahead);
	}
	pending_spec_us += now_us() - start;
	spec_frames_since_draw += frames;
	if (ahead->battery_dirty)
		copy.mbc_ram_synced = false;

	/* The Always border mode borrows an SGB game's border the first
	 * time a frame is drawn, by running a hidden SGB. The real Game Boy
	 * draws nothing, so hand the result back, or the copy would redo it
	 * every frame. Only the picture uses these fields. */
	if (ahead->tried_loading_sgb_border && !real->tried_loading_sgb_border) {
		real->tried_loading_sgb_border = true;
		real->has_sgb_border = ahead->has_sgb_border;
		memcpy(&real->borrowed_border, &ahead->borrowed_border, sizeof real->borrowed_border);
	}
	return ahead;
}

void RunaheadDrawn(uint32_t retraces, unsigned per_draw, double period_us)
{
	/* Draws without a real frame (a menu over the paused game, slow
	 * motion) only keep the retrace count. */
	if (frames_since_draw && requested_frames && !suspended) {
		if (have_retrace && retraces - last_retrace > per_draw)
			win.missed++;
		win.draws++;
		win.real_frames += frames_since_draw;
		win.real_us += pending_real_us;
		win.snapshots += spec_frames_since_draw != 0;
		win.snapshot_us += pending_snapshot_us;
		win.spec_frames += spec_frames_since_draw;
		win.spec_us += pending_spec_us;
		if (win.draws >= WINDOW)
			guard_window(period_us);
	}
	have_retrace = true;
	last_retrace = retraces;

	frames_since_draw = spec_frames_since_draw = 0;
	pending_real_us = pending_spec_us = pending_snapshot_us = 0;
	pending_frames = 0;
}
