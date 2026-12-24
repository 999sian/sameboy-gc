/* SPDX-License-Identifier: WTFPL */
/*
 * SameBoy GC: Game Boy Player mode, through Open GameBoy Player's libgbp
 * (third_party/open-gameboy-player/libgbp).
 *
 * libgbp's service thread hands over each completed 240x160 frame; the main
 * loop shows the newest one each display frame (the GBI Speedrunning and
 * High-Fidelity editions' behaviour; with the default Game Boy 59.73 Hz
 * refresh, that is one frame per refresh). With the interpolation setting, it
 * blends the frames of each refresh interval instead, weighted by their
 * arrival times as GBI's Standard Edition does (libgbp's gbp_interp,
 * interp.c and the frontend's frame ring). In GB mode the Game Boy
 * picture can be cropped out of the GBA frame. Sound goes through
 * gb_audio.c's ring, with the pitch following the measured rate.
 *
 * Copyright (c) 2026 SameBoy GC contributors.
 */

#include <stdio.h>
#include <gccore.h>
#include <ogc/lwp_watchdog.h>
#include <gbp/gbp.h>
#include <Core/gb.h>

#include "emu.h"
#include "gb_audio.h"
#include "gba.h"
#include "gbp_mode.h"
#include "input.h"
#include "interp.h"
#include "link.h"
#include "osd.h"
#include "settings.h"
#include "frontend.h"
#include "state.h"
#include "colour.h"
#include "video_options.h"

#define CROP_STABLE 30 /* frames the border must agree before Auto switches */

int gbp_mode_crop = GBP_CROP_AUTO;
const char *const gbp_mode_crop_names[GBP_CROP_COUNT] = { "Auto", "Off", "On", "Black lines only" };

static bool available, active, powered;
static uint16_t *texture;
static unsigned tex_w, tex_h;
static bool cropped, resize;
static unsigned crop_mode; /* GBP_CROP_ON or _LINES, while cropped */
static unsigned crop_votes;

static const gbp_frame_t *volatile newest;
static const gbp_frame_t *shown;

/* Interpolation: libgbp's frames by number (each stays valid until
 * GBP_FRAME_RING - 1 more complete), the last one taken and the window. */
static const gbp_frame_t *volatile recent[GBP_FRAME_RING];
static uint32_t taken, skipped;
static bool cpu_only, held_reset, gb_mode;
static uint64_t started_at;

static void mark_shown(const gbp_frame_t *f)
{
	if (shown && f->number != taken)
		skipped += f->number - taken - 1;
	taken = f->number;
	shown = f;
}

/* The frame for a draw that shows only one: the newest, but if it has only
 * just come, the one before it first (GBP_FRAME_SETTLE_US in gbp.h). */
static const gbp_frame_t *next_frame(void)
{
	const gbp_frame_t *f = newest;
	if (f && shown && f->number - taken > 1 && gettime() - f->timestamp < microsecs_to_ticks(GBP_FRAME_SETTLE_US)) {
		const gbp_frame_t *before = recent[(f->number - 1) % GBP_FRAME_RING];
		if (before && before->number == f->number - 1)
			return before;
	}
	return f;
}

static bool have_base;
static uint64_t window_t0;

/* The frame counter: libgbp's frame number at the last reset or power-on. */
static uint32_t counter_base;
static bool cpu_allowed = true;

static void on_frame(const gbp_frame_t *f, void *user)
{
	recent[f->number % GBP_FRAME_RING] = f;
	newest = f;
}

static void on_audio(const int16_t *lr, unsigned frames, void *user)
{
	GBAudioPush(lr, frames);
}

bool GBPModeProbe(void)
{
	if (!active)
		available = gbp_probe();
	return available;
}

bool GBPModeAvailable(void)
{
	return available;
}

static void set_source(unsigned w, unsigned h, bool force)
{
	if (texture && !force && w == tex_w && h == tex_h)
		return;
	if (texture)
		FrontendFreeSource();
	tex_w = w;
	tex_h = h;
	texture = FrontendAllocSource(w, h);
	FrontendSetScreenMode(settings.screen_mode);
	InterpReset(0);
	have_base = false;
}

bool GBPModeStart(void)
{
	if (active || EmuLoaded() || !GBPModeProbe())
		return false;

	newest = shown = NULL;
	started_at = gettime();
	gb_mode = held_reset = cpu_only = false;
	taken = skipped = 0;
	for (unsigned i = 0; i < GBP_FRAME_RING; i++)
		recent[i] = NULL;
	have_base = false;
	window_t0 = 0;
	gbp_config_t cfg = { .on_frame = on_frame, .on_audio = on_audio };
	if (!gbp_start(&cfg))
		return false;

	/* The picture surfaces are ours until GBPModeStop. */
	EmuReleaseSource();
	active = powered = true;
	counter_base = 0;
	EmuApplySettings();
	GBPModeApplySettings();
	cropped = false;
	resize = true;
	crop_votes = 0;
	return true;
}

void GBPModeStop(void)
{
	if (!active)
		return;
	gbp_stop();
	newest = shown = NULL;
	GBAudioStop();
	if (texture)
		FrontendFreeSource();
	texture = NULL;
	active = false;
	EmuApplySettings();
}

bool GBPModeActive(void)
{
	return active;
}

/* GB_KEY_*_MASK to the Game Boy Player's KEYPAD bits. */
static uint16_t gba_keys(unsigned gb)
{
	uint16_t k = 0;
	if (gb & GB_KEY_A_MASK)      k |= GBP_KEY_A;
	if (gb & GB_KEY_B_MASK)      k |= GBP_KEY_B;
	if (gb & GB_KEY_SELECT_MASK) k |= GBP_KEY_SELECT;
	if (gb & GB_KEY_START_MASK)  k |= GBP_KEY_START;
	if (gb & GB_KEY_RIGHT_MASK)  k |= GBP_KEY_RIGHT;
	if (gb & GB_KEY_LEFT_MASK)   k |= GBP_KEY_LEFT;
	if (gb & GB_KEY_UP_MASK)     k |= GBP_KEY_UP;
	if (gb & GB_KEY_DOWN_MASK)   k |= GBP_KEY_DOWN;
	return k;
}

static void audio_flush(void)
{
	gbp_control_t c = gbp_get_control();
	if (c.valid && c.gb_mode != gb_mode) {
		gb_mode = c.gb_mode;
		if (settings.gbp_lcd) {
			EmuApplySettings();
			GBPModeApplySettings();
		}
	}
	gbp_stats_t st;
	gbp_get_stats(&st);
	double hz = st.audio_hz > 30000. && st.audio_hz < 100000. ? st.audio_hz : GBP_AUDIO_RATE;
	GBAudioSetStreamRate(hz);
	GBAudioFlush();
}

void GBPModeIdle(void)
{
	if (!active)
		return;
	gbp_set_keys(0);
	audio_flush();
}

void GBPModeRunFrame(unsigned gb_keys)
{
	uint16_t k = gba_keys(gb_keys);

	/* L and R, which aren't Game Boy buttons. Both together open the menu,
	 * so only one at a time reaches the GBA. */
	uint16_t lr = 0;
	for (int chan = 0; chan < SI_MAX_CHAN; chan++) {
		if (gc_controller.data[chan].held & PAD_TRIGGER_L)  lr |= GBP_KEY_L;
		if (gc_controller.data[chan].held & PAD_TRIGGER_R)  lr |= GBP_KEY_R;
		if (n64_controller.data[chan].held & N64_BUTTON_L)  lr |= GBP_KEY_L;
		if (n64_controller.data[chan].held & N64_BUTTON_R)  lr |= GBP_KEY_R;
		if (GBAKeys(chan) & SBGC_LINK_KEY_L)                lr |= GBP_KEY_L;
		if (GBAKeys(chan) & SBGC_LINK_KEY_R)                lr |= GBP_KEY_R;
	}
	if (lr != (GBP_KEY_L | GBP_KEY_R))
		k |= lr;

	gbp_set_keys(k);
	OSDSetInput(k, true);
	audio_flush();
}

/* GBI HF's crop-auto (gbi-notes/10 §4.4): only the black lines above and
 * below the Game Boy picture go, while they are all black. */
static bool lines_black(const gbp_frame_t *f)
{
	for (unsigned y = 0; y < GBP_HEIGHT; y++) {
		if (y == GBP_GB_Y)
			y = GBP_GB_Y + GBP_GB_HEIGHT;
		const uint16_t *row = f->pixels + y * GBP_WIDTH;
		for (unsigned x = 0; x < GBP_WIDTH; x++)
			if (row[x] & 0x7FFF)
				return false;
	}
	return true;
}

static bool want_crop(const gbp_frame_t *f)
{
	if (!f->gb_mode || gbp_mode_crop == GBP_CROP_OFF)
		return false;
	if (gbp_mode_crop == GBP_CROP_ON)
		return true;
	if (gbp_mode_crop == GBP_CROP_LINES)
		return lines_black(f);
	return gbp_gb_border_is_plain(f->pixels);
}

/* The part of the GBA frame shown. */
static void crop_rect(unsigned *x, unsigned *y, unsigned *w, unsigned *h)
{
	if (!cropped) {
		*x = *y = 0; *w = GBP_WIDTH; *h = GBP_HEIGHT;
	} else if (crop_mode == GBP_CROP_LINES) {
		*x = 0; *y = GBP_GB_Y; *w = GBP_WIDTH; *h = GBP_GB_HEIGHT;
	} else {
		*x = GBP_GB_X; *y = GBP_GB_Y; *w = GBP_GB_WIDTH; *h = GBP_GB_HEIGHT;
	}
}

/* The frame's picture into a frontend source buffer (GX tile order). */
static void tile(uint16_t *dst, const gbp_frame_t *f)
{
	/* The frontend takes the GBA's BGR order (it swaps red and blue back
	 * in TEV, as SameBoy's frames need); the GBP sends RGB. */
	unsigned x, y, w, h;
	crop_rect(&x, &y, &w, &h);
	gbp_tile_rgb5a3(dst, f->pixels, x, y, w, h, true);
	DCStoreRange(dst, tex_w * tex_h * sizeof *dst);
}

/* Follows Game Boy crop changes for a new frame; true if the source was
 * rebuilt. */
static bool follow_crop(const gbp_frame_t *f)
{
	bool crop = want_crop(f);
	if (crop && cropped && (crop_mode == GBP_CROP_LINES) != (gbp_mode_crop == GBP_CROP_LINES))
		resize = true;
	if (crop != cropped && (++crop_votes >= CROP_STABLE || gbp_mode_crop != GBP_CROP_AUTO))
		resize = true;
	else if (crop == cropped)
		crop_votes = 0;
	if (FrontendSourceStale())
		resize = true;
	if (!resize)
		return false;
	resize = false;
	cropped = crop;
	crop_mode = gbp_mode_crop == GBP_CROP_LINES ? GBP_CROP_LINES : GBP_CROP_ON;
	crop_votes = 0;
	unsigned x, y, w, h;
	crop_rect(&x, &y, &w, &h);
	set_source(w, h, FrontendSourceStale());
	return true;
}

static void converted(unsigned slot)
{
	/* draw_interp tiles each frame as it arrives. */
}

/* GBI's Standard Edition interpolation: the frames that completed during the
 * last refresh interval, each covering those before by how much of the
 * interval was left (gbp_interp), over the last one shown. A blend covers them
 * all by the same amount instead (interp.h), so there the newest frame stands
 * out, and has to change as steadily as a single one. */
static void draw_interp(bool faded)
{
	uint64_t now = gettime();
	const gbp_frame_t *f = settings.blend ? next_frame() : newest;

	if (f && (!shown || f->number != taken)) {
		uint32_t first = shown ? taken + 1 : f->number;
		/* Only the newest GBP_FRAME_RING - 1 are still valid, and the
		 * ring holds the base and FRONTEND_RING_MAX - 1 more. */
		const unsigned keep = GBP_FRAME_RING - 1 < FRONTEND_RING_MAX - 1 ? GBP_FRAME_RING - 1 : FRONTEND_RING_MAX - 1;
		if (f->number - first >= keep)
			first = f->number - (keep - 1);

		gbp_interp_t in;
		uint64_t period = window_t0 && now > window_t0 ? now - window_t0 : 0;
		gbp_interp_begin(&in, window_t0, period);

		for (uint32_t n = first; n - first <= f->number - first; n++) {
			const gbp_frame_t *g = recent[n % GBP_FRAME_RING];
			if (!g || g->number != n)
				continue;
			if (follow_crop(g))
				have_base = false; /* the ring was rebuilt */
			if (!texture) {
				OSDNotify("Video memory full - change filter");
				return;
			}
			mark_shown(g);
			/* A frame outside the window (or the first) starts afresh,
			 * with weight 0: it hides the frames before it. */
			uint8_t w = 0;
			if (have_base && gbp_interp_add(&in, g->timestamp))
				w = in.weight[in.count - 1];
			tile(FrontendSourceBuffer(InterpNextSlot()), g);
			InterpFrameDoneAt(w);
			OSDFrameRun();
			have_base = true;
		}
	}
	window_t0 = now;

	if (have_base)
		InterpDraw(faded || !powered, converted);
}

static void count_frames(void)
{
	const gbp_frame_t *f = shown;
	OSDSetFrameCount(f && powered && (int32_t)(taken - counter_base) >= 0 ? taken - counter_base : 0);
}

static void restart_counter(void)
{
	const gbp_frame_t *f = newest;
	started_at = gettime();
	counter_base = f ? f->number : 0;
}

void GBPModeAllowCPU(bool allowed)
{
	cpu_allowed = allowed;
}

void GBPModeDraw(bool faded)
{
	if (!active)
		return;

	/* Whatever cut the power: when it comes back, the counter starts from
	 * zero, and so does the wait for a picture. */
	if (!gbp_power())
		restart_counter();

	/* High-Fidelity's CPU writer (colour.h): the newest frame straight
	 * into the XFB, not under a menu (which GX draws). */
	if (ColourCPU() && cpu_allowed && !faded && powered) {
		const gbp_frame_t *f = next_frame();
		if (f) {
			if (!shown || f->number != taken) {
				mark_shown(f);
				follow_crop(f);
				OSDFrameRun();
				cpu_only = true;
			}
			unsigned x, y, w, h;
			crop_rect(&x, &y, &w, &h);
			ColourWrite(f->pixels + y * GBP_WIDTH + x, 2, w, h, GBP_WIDTH);
		}
		count_frames();
		OSDDraw();
		return;
	}

	if (cpu_only) {
		/* GX needs a fresh base only on transition back from the CPU writer. */
		cpu_only = have_base = false;
		shown = NULL;
		InterpReset(0);
	}
	if (InterpActive()) {
		draw_interp(faded);
	} else {
		const gbp_frame_t *f = next_frame();
		if (f && (!shown || f->number != taken)) {
			mark_shown(f);
			follow_crop(f);
			if (texture)
				tile(texture, f);
			else
				OSDNotify("Video memory full - change filter");
			OSDFrameRun();
		}
		if (shown && texture)
			FrontendDrawFrame(faded || !powered);
	}
	count_frames();
	OSDDraw();
}

void GBPModeReset(void)
{
	if (active) {
		gbp_reset();
		powered = true;
	}
}

void GBPModeSetPower(bool on)
{
	if (active) {
		gbp_set_power(on);
		if (!on)
			GBAudioStop();
		powered = on;
	}
}

void GBPModeHoldReset(bool held)
{
	if (!active || held == held_reset)
		return;
	held_reset = held;
	/* Off while held; on release the GBA cold-boots. Switched off in the
	 * menu before, it comes on as well; switched off meanwhile, it doesn't. */
	if (held)
		powered = true;
	gbp_set_power(held ? false : powered);
}

bool GBPModePowered(void)
{
	return powered;
}

void GBPModeApplySettings(void)
{
	gbp_set_cart_watch(settings.cart_watch);
	bool rebuild = !texture || FrontendSourceStale() || state.filter != settings.filter ||
	               state.scaler != settings.scaler;
	state.filter = settings.filter;
	state.scale  = DisplayFilterScale(settings.filter);
	state.scaler = settings.scaler;
	state.dither = settings.dither;
	if (!rebuild) {
		FrontendSetScreenMode(settings.screen_mode);
		return;
	}
	set_source(texture ? tex_w : GBP_WIDTH, texture ? tex_h : GBP_HEIGHT, true);
	resize = true;
	shown = NULL; /* redraw into the new texture */
}

void GBPModeDescribe(char *out, unsigned size)
{
	gbp_control_t c = gbp_get_control();
	gbp_stats_t st;
	gbp_get_stats(&st);

	if (gbp_get_state() == GBP_STATE_OFF) {
		snprintf(out, size, "%s", c.powered ? "Powering off - wait"
			: powered ? "Held in reset until the menu closes"
			: "Power off. Change cartridge, then select Power on.");
		return;
	}
	const char *text = GBPModeNoPicture();
	if (text) {
		snprintf(out, size, "%s", text);
		return;
	}
	const char *what = !c.valid ? "Waiting for the Game Boy Player"
		: c.gb_mode ? (c.cart ? "GB/GBC cartridge" : "GB mode, no cartridge")
		: (c.cart ? "GBA cartridge" : "GBA mode, no cartridge");
	snprintf(out, size, "%s, %.2f fps", what, st.frame_hz);
}

bool GBPModeGB(void) { return gb_mode; }

bool GBPModeSignalLost(void)
{
	if (!active || !gbp_power())
		return false;
	const gbp_frame_t *f = newest;
	uint64_t last = f && f->timestamp > started_at ? f->timestamp : started_at;
	uint64_t now = gettime();
	return now > last && now - last > millisecs_to_ticks(1500);
}

const char *GBPModeNoPicture(void)
{
	if (!active)
		return NULL;
	switch (gbp_get_state()) {
		case GBP_STATE_NO_CART:    return "Cartridge out. Put one in to start.";
		case GBP_STATE_RESTARTING: return "Restarting";
		case GBP_STATE_ON:         return GBPModeSignalLost() ? "No video - waiting for signal" : NULL;
		default:                   return NULL; /* the player switched it off */
	}
}

const char *GBPModeSubtitle(void)
{
	if (!powered)
		return gbp_get_control().powered ? "Powering off - wait" : "Power off";
	return GBPModeSignalLost() ? "No signal" : gbp_power() ? "Game still running" : "Game not running";
}

void GBPModeDiagnostics(char *out, unsigned size)
{
	gbp_stats_t st;
	gbp_get_stats(&st);
	int n = snprintf(out, size, "%.1f fps %.0f Hz  skip %u  gaps %u", st.frame_hz,
	                 st.audio_hz, (unsigned)skipped, GBAudioUnderruns());
	if (n < 0 || (unsigned)n >= size || (!st.cart_drops && !st.cart_irqs))
		return;
	/* The console saw the cartridge as taken out: how often, for how long
	 * at most, and how many interrupts said so. */
	char time[16];
	if (st.cart_drop_us < 1000000)
		snprintf(time, sizeof time, "%ums", (unsigned)(st.cart_drop_us + 999) / 1000);
	else
		snprintf(time, sizeof time, "%.1fs", st.cart_drop_us / 1e6);
	snprintf(out + n, size - n, "  cart out %ux, %s, irq %u", (unsigned)st.cart_drops, time, (unsigned)st.cart_irqs);
}

bool GBPModeCartUnsteady(void)
{
	if (!active)
		return false;
	gbp_stats_t st;
	gbp_get_stats(&st);
	return st.cart_unsteady;
}
