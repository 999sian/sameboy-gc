/* SPDX-License-Identifier: WTFPL */
/*
 * Host test: Game Boy Player mode (gbp_mode.c, with the frontend's interp.c)
 * with a Game Boy Player and a display that each run on their own clock. Which
 * picture every draw shows, and which keys the GBA gets.
 *
 * Copyright (c) 2026 SameBoy GC contributors.
 */

#include <stdio.h>
#include <string.h>
#include <gccore.h>
#include <gbp/gbp.h>
#include <Core/gb.h>
#include "colour.h"
#include "emu.h"
#include "frontend.h"
#include "gb_audio.h"
#include "gba.h"
#include "gbp_mode.h"
#include "gcaudio.h"
#include "input.h"
#include "interp.h"
#include "link.h"
#include "osd.h"
#include "settings.h"
#include "state.h"
#include "tables.h"
#include "video.h"

static int failures;

settings_t settings;
state_t state;
gc_controller_t gc_controller;
n64_controller_t n64_controller;
static uint16_t gba_held[SI_MAX_CHAN];
uint16_t GBAKeys(int32_t chan) { return gba_held[chan]; }

static double now_us = 1e6;
uint64_t gettime(void) { return (uint64_t)now_us; }

static double spread(double us)
{
	static uint32_t seed = 1;
	seed = seed * 1103515245u + 12345u;
	return us * ((seed >> 16) % 1000) / 1000.;
}

/* ---- The Game Boy Player ---- */

#define GBA_US 16742.706 /* 280896 cycles at 16.777216 MHz */

static gbp_config_t cfg;
static gbp_frame_t ring[GBP_FRAME_RING];
static uint32_t made;
static double beat, due, jitter;
static uint16_t sent;
static gbp_state_t doing = GBP_STATE_ON;

static void gba_until(double t)
{
	while (due <= t) {
		gbp_frame_t *f = &ring[made % GBP_FRAME_RING];
		f->number = made++;
		f->pixels[0] = f->number & 0x7FFF;
		f->pixels[1] = f->number >> 15 & 0x7FFF;
		f->timestamp = (uint64_t)due;
		cfg.on_frame(f, cfg.user);
		beat += GBA_US;
		due = beat + spread(jitter);
	}
	if (now_us < t)
		now_us = t;
}

bool gbp_probe(void) { return true; }
bool gbp_start(const gbp_config_t *config) { cfg = *config; made = 0; return true; }
void gbp_stop(void) {}
void gbp_reset(void) { doing = GBP_STATE_ON; }
void gbp_set_power(bool on) { doing = on ? GBP_STATE_ON : GBP_STATE_OFF; }
bool gbp_power(void) { return doing == GBP_STATE_ON; }
gbp_state_t gbp_get_state(void) { return doing; }
static bool slow; /* the power isn't cut yet */
gbp_control_t gbp_get_control(void)
{
	return (gbp_control_t){ .valid = true, .cart = true, .powered = doing == GBP_STATE_ON || slow };
}
static gbp_stats_t stats;
void gbp_get_stats(gbp_stats_t *out) { *out = stats; }
static bool watched;
void gbp_set_cart_watch(bool on) { watched = on; }
void gbp_set_keys(uint16_t keys) { sent = keys; }

/* ---- The display ---- */

/* The pictures' numbers, plus one, by where they are. */
static uint16_t slots[FRONTEND_RING_MAX][2];
static unsigned slot_count = 1, repeats, passed, used;
static uint32_t on_show;
static bool cpu;

static uint32_t number_in(const uint16_t *p) { return (p[0] | (uint32_t)p[1] << 15) + 1; }

static void show(uint32_t n)
{
	if (n == on_show)
		repeats++;
	else
		passed += n - on_show - 1;
	on_show = n;
}

void gbp_tile_rgb5a3(uint16_t *dst, const uint16_t *src, unsigned x, unsigned y, unsigned w, unsigned h, bool swap)
{
	(void)x; (void)y; (void)w; (void)h; (void)swap;
	memcpy(dst, src, sizeof slots[0]);
	used++;
}
bool gbp_gb_border_is_plain(const uint16_t p[GBP_HEIGHT * GBP_WIDTH]) { (void)p; return true; }

void FrontendSetFrameRing(unsigned n) { slot_count = n; }
unsigned FrontendFrameRing(void) { return slot_count; }
void *FrontendAllocSource(unsigned w, unsigned h) { (void)w; (void)h; return slots[0]; }
void FrontendFreeSource(void) {}
void *FrontendSourceBuffer(unsigned slot) { return slots[slot]; }
bool FrontendSourceStale(void) { return false; }
void FrontendSetScreenMode(unsigned mode) { (void)mode; }
void FrontendFilterFrame(unsigned slot) { (void)slot; }
double FrontendSourceRate(void) { return 1e6 / GBA_US; }
void FrontendDrawFrame(bool faded) { (void)faded; show(number_in(slots[0])); }
void FrontendComposite(const uint8_t *slot, const uint8_t *weight, unsigned count, bool faded)
{
	(void)weight; (void)faded;
	show(number_in(slots[slot[count - 1]]));
}
bool ColourCPU(void) { return cpu; }
void ColourWrite(const void *pixels, unsigned bpp, unsigned w, unsigned h, unsigned stride)
{
	(void)bpp; (void)w; (void)h; (void)stride;
	show(number_in(pixels));
}
unsigned DisplayFilterScale(int filter) { (void)filter; return 1; }
timing_t viclock;
double VideoRefreshRate(void) { return 60.; }
unsigned VideoRetracesPerDraw(void) { return 1; }

/* ---- The rest ---- */

void EmuReleaseSource(void) {}
void EmuApplySettings(void) {}
bool EmuLoaded(void) { return false; }
void GBAudioPush(const int16_t *lr, unsigned n) { (void)lr; (void)n; }
void GBAudioStop(void) {}
void GBAudioFlush(void) {}
void GBAudioSetStreamRate(double hz) { (void)hz; }
unsigned GBAudioUnderruns(void) { return 0; }
void OSDDraw(void) {}
void OSDFrameRun(void) {}
void OSDNotify(const char *format, ...) { (void)format; }
static unsigned counted;
void OSDSetFrameCount(unsigned n) { counted = n; }
void OSDSetInput(unsigned keys, bool gba) { (void)keys; (void)gba; }

static void pacing(void)
{
	/* The display and the GBA pass each other once in 1 / (difference)
	 * seconds: that takes one picture shown twice, or one passed over. */
	static const double rates[] = { 59.826, 59.94, 60., 59.7276, 59.7245, 50. };
	static const struct { const char *name; bool cpu, interp; int blend; } modes[] = {
		{ "GX", false, false, 0 },
		{ "the CPU writer", true, false, 0 },
		{ "the CPU writer with interpolation on", true, true, 0 },
		{ "Blend", false, false, IIR_50 },
		{ "Blend with interpolation on", false, true, IIR_75 },
		{ "interpolation", false, true, 0 },
	};
	for (unsigned m = 0; m < sizeof modes / sizeof modes[0]; m++)
		for (unsigned r = 0; r < sizeof rates / sizeof rates[0]; r++)
			for (unsigned phase = 0; phase < 17; phase++) {
				GBPModeStop();
				InterpEnable(modes[m].interp);
				settings.blend = modes[m].blend;
				InterpSetBlend(TableBlendWeight(settings.blend));
				cpu = modes[m].cpu;
				jitter = 1300.;
				if (!GBPModeStart()) {
					puts("FAIL it doesn't start");
					failures++;
					return;
				}
				double refresh = 1e6 / rates[r], t = now_us + phase * 1000.;
				due = beat = now_us + 1000.;
				uint32_t first = 0;
				for (double end = t + 30.5e6; t < end; t += refresh) {
					if (t < end - 30e6)
						repeats = passed = used = 0, first = made;
					gba_until(t + spread(jitter));
					GBPModeDraw(false);
					gba_until(now_us + 4000.);
				}
				double beats = 30. * (rates[r] - 1e6 / GBA_US);
				unsigned most_repeats = beats > 0 ? beats + 2 : 1, most_passed = beats < 0 ? 2 - beats : 1;
				bool smooth = modes[m].interp && !modes[m].cpu && !modes[m].blend;
				bool ok = smooth || (repeats <= most_repeats && passed <= most_passed);
				if (!cpu && (smooth || modes[m].blend)) /* every picture counts */
					ok = ok && made - first - used + 2 <= 4;
				if (!ok) {
					printf("FAIL %s, %.4f Hz, phase %u ms: %u repeats (at most %u), %u passed over (at most %u), "
						"%u of %u used\n", modes[m].name, rates[r], phase, repeats, most_repeats, passed,
						most_passed, used, (unsigned)(made - first));
					failures++;
					break;
				}
			}
	GBPModeStop();
}

/* L and R aren't Game Boy buttons: they come from each kind of controller
 * itself. Both together are the menu's. */
static void shoulders(void)
{
	GBPModeStart();
	for (int kind = 0; kind < 3; kind++)
		for (int chan = 0; chan < SI_MAX_CHAN; chan++)
			for (int which = 1; which < 4; which++) {
				bool l = which & 1, r = which & 2;
				gc_controller.data[chan].held = kind == 0 ? (l ? PAD_TRIGGER_L : 0) | (r ? PAD_TRIGGER_R : 0) : 0;
				n64_controller.data[chan].held = kind == 1 ? (l ? N64_BUTTON_L : 0) | (r ? N64_BUTTON_R : 0) : 0;
				gba_held[chan] = kind == 2 ? (l ? SBGC_LINK_KEY_L : 0) | (r ? SBGC_LINK_KEY_R : 0) : 0;
				GBPModeRunFrame(GB_KEY_A_MASK);
				uint16_t want = GBP_KEY_A | (l && r ? 0 : l ? GBP_KEY_L : GBP_KEY_R);
				if (sent != want) {
					printf("FAIL kind %d on port %d, %s%s: keys %03X instead of %03X\n", kind, chan + 1,
						l ? "L" : "", r ? "R" : "", sent, want);
					failures++;
				}
				gc_controller.data[chan].held = n64_controller.data[chan].held = gba_held[chan] = 0;
			}
	GBPModeRunFrame(0);
	if (sent) {
		printf("FAIL keys %03X with nothing held\n", sent);
		failures++;
	}
	GBPModeStop();
}

/* What is said while there is no picture, and the frame counter, which
 * starts from 0 whenever the GBA does. */
static void messages(void)
{
	static const struct { gbp_state_t state; const char *text; } states[] = {
		{ GBP_STATE_RESTARTING, "Restarting" },
		{ GBP_STATE_NO_CART, "Cartridge out. Put one in to start." },
	};
	jitter = 0;
	cpu = false;
	InterpEnable(false);
	InterpSetBlend(settings.blend = 0);
	for (unsigned i = 0; i < sizeof states / sizeof states[0]; i++) {
		GBPModeStart();
		due = beat = now_us + 1000.;
		for (int f = 0; f < 60; f++) {
			gba_until(now_us + GBA_US);
			GBPModeDraw(false);
		}
		const char *playing = GBPModeNoPicture();
		unsigned before = counted;
		doing = states[i].state; /* no pictures come from here on */
		due = 1e18;
		const char *text = NULL;
		for (int f = 0; f < 180; f++) {
			gba_until(now_us + GBA_US);
			GBPModeDraw(false);
			text = GBPModeNoPicture();
			if (!text || strcmp(text, states[i].text))
				break;
		}
		unsigned while_off = counted;
		doing = GBP_STATE_ON;
		due = beat = now_us + 1000.;
		for (int f = 0; f < 30; f++) {
			gba_until(now_us + GBA_US);
			GBPModeDraw(false);
		}
		if (playing || before < 58 || before > 60 || !text || strcmp(text, states[i].text) || while_off ||
		    GBPModeNoPicture() || counted < 28 || counted > 30) {
			printf("FAIL %s: \"%s\" while playing, then \"%s\"; the counter %u, %u while off, %u after\n", states[i].text,
				playing ? playing : "", text ? text : "", before, while_off, counted);
			failures++;
		}
		/* The GBA is on, but nothing comes. */
		due = 1e18;
		gba_until(now_us + 1.4e6);
		bool early = GBPModeNoPicture();
		gba_until(now_us + .2e6);
		text = GBPModeNoPicture();
		if (early || !text || strcmp(text, "No video - waiting for signal")) {
			printf("FAIL no picture for 1.6 s: \"%s\"%s\n", text ? text : "", early ? ", too early" : "");
			failures++;
		}
		/* Switched off by the player: the menu says that itself. */
		doing = GBP_STATE_OFF;
		if (GBPModeNoPicture()) {
			puts("FAIL a message with the GBA switched off");
			failures++;
		}
		doing = GBP_STATE_ON;
		GBPModeStop();
	}
}

static void says(const char *when, const char *subtitle, const char *text)
{
	char note[96];
	GBPModeDescribe(note, sizeof note);
	if (strcmp(GBPModeSubtitle(), subtitle) || strcmp(note, text)) {
		printf("FAIL %s: the menu says \"%s\", \"%s\"\n", when, GBPModeSubtitle(), note);
		failures++;
	}
}

/* The Reset button and the menu's Power item, and what the menu says. */
static void power(void)
{
	static const char playing[] = "Game still running", *game = "GBA cartridge, 0.00 fps", *wait = "Powering off - wait";
	static const char held[] = "Held in reset until the menu closes";
	static const char off[] = "Power off. Change cartridge, then select Power on.";
	GBPModeStart();
	says("on", playing, game);
	GBPModeHoldReset(false);
	says("Reset not touched", playing, game);

	GBPModeHoldReset(true);
	slow = true;
	says("Reset just pressed", "Game not running", wait);
	slow = false;
	says("Reset held", "Game not running", held);
	GBPModeHoldReset(false);
	says("Reset let go", playing, game);

	GBPModeSetPower(false);
	slow = true;
	says("just switched off", wait, wait);
	slow = false;
	says("switched off", "Power off", off);
	GBPModeSetPower(true);
	says("switched on", playing, game);

	/* Reset starts it, too. */
	GBPModeSetPower(false);
	GBPModeHoldReset(true);
	says("switched off, Reset held", "Game not running", held);
	GBPModeHoldReset(false);
	says("switched off, Reset let go", playing, game);

	/* Switched off in the menu while Reset is held. */
	GBPModeHoldReset(true);
	GBPModeSetPower(false);
	GBPModeHoldReset(false);
	says("switched off while Reset was held", "Power off", off);
	GBPModeSetPower(true);

	/* However long that takes, it isn't a lost signal, which would make the
	 * menu offer to connect the Player again. */
	doing = GBP_STATE_RESTARTING;
	says("restarting", "Game not running", "Restarting");
	now_us += 1.6e6;
	says("still restarting", "Game not running", "Restarting");
	if (GBPModeSignalLost()) {
		puts("FAIL the signal counts as lost while the GBA is off");
		failures++;
	}
	doing = GBP_STATE_ON;
	now_us += 1.6e6;
	says("no picture", "No signal", "No video - waiting for signal");
	GBPModeStop();
}

/* The cartridge watch follows its setting, and the menu says how often the
 * cartridge's signal went away. */
static void cartridge(void)
{
	char text[96];
	bool ok = true;
	settings.cart_watch = 1;
	GBPModeStart();
	ok = ok && watched;
	settings.cart_watch = 0;
	GBPModeApplySettings();
	ok = ok && !watched;
	GBPModeDiagnostics(text, sizeof text);
	ok = ok && !strstr(text, "out") && !GBPModeCartUnsteady();
	stats = (gbp_stats_t){ .cart_drops = 3, .cart_drop_us = 24300, .cart_irqs = 2, .cart_unsteady = true };
	GBPModeDiagnostics(text, sizeof text);
	ok = ok && strstr(text, "  cart out 3x, 25ms, irq 2") && GBPModeCartUnsteady();
	stats.cart_drop_us = 13000000;
	GBPModeDiagnostics(text, sizeof text);
	ok = ok && strstr(text, "  cart out 3x, 13.0s, irq 2") && strlen(text) < 76;
	GBPModeStop();
	ok = ok && !GBPModeCartUnsteady();
	stats = (gbp_stats_t){0};
	if (!ok) {
		printf("FAIL the cartridge watch: \"%s\"\n", text);
		failures++;
	}
}

int main(void)
{
	shoulders();
	power();
	cartridge();
	messages();
	pacing();
	if (failures) {
		printf("Game Boy Player mode: %d failures\n", failures);
		return 1;
	}
	puts("Game Boy Player mode: all passed");
	return 0;
}
