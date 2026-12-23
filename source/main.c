/* SPDX-License-Identifier: WTFPL */
/*
 * SameBoy GC: entry point and main loop.
 *
 * Starts in the ROM browser (or, in a ROM=... build, straight in the
 * embedded game). While a game runs, L+R (or R+Z) together open the in-game menu.
 *
 * Copyright (c) 2026 SameBoy GC contributors.
 */

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <stdarg.h>
#include <string.h>
#include <gccore.h>
#include <ogc/usbgecko.h>
#include <Core/gb.h>

#include "build_options.h"
#include "display.h"
#include "emu.h"
#include "romfile.h"
#include "features/features.h"
#include "gb_audio.h"
#include "gcaudio.h"
#include "gb_input.h"
#include "gba.h"
#include "gbp_mode.h"
#include "input.h"
#include "link.h"
#include "interp.h"
#include "movie.h"
#include "osd.h"
#include "reset_hold.h"
#include "tables.h"
#ifdef SBGC_BENCH
#include "bench.h"
#endif
#include "settings.h"
#include "storage.h"
#include "ui/ui.h"
#include "ui_draw.h"
#include "frontend.h"
#include "state.h"
#include "video.h"

#ifdef SBGC_EMBEDDED_ROM
#include "rom_bin.h"
#endif

/* Opens the in-game menu. No Game Boy button is on L or R, so holding both
 * never reaches the game. R + Z also does, with one hand on the right
 * shoulder (Z is Select by default: the game sees it only if Z goes first). */
#define PAD_COMBO_MENU (PAD_TRIGGER_L | PAD_TRIGGER_R)
#define PAD_COMBO_MENU2 (PAD_TRIGGER_R | PAD_TRIGGER_Z)
#define N64_COMBO_MENU (N64_BUTTON_L | N64_BUTTON_R)
#define GBA_COMBO_MENU (SBGC_LINK_KEY_L | SBGC_LINK_KEY_R)

/* Debug log over USB Gecko (EXI channel 1); a no-op when none is attached.
 * usb_isgeckoalive() checks the device ID first, so nothing is ever sent to an
 * SD adapter (SD Gecko) or memory card in slot B. */
bool GeckoPresent(void)
{
	static int present = -1;
	if (present < 0)
		present = usb_isgeckoalive(EXI_CHANNEL_1) ? 1 : 0;
	return present;
}

static void dbg(const char *fmt, ...)
{
	if (!GeckoPresent())
		return;
	char buf[160];
	va_list ap;
	va_start(ap, fmt);
	int n = vsnprintf(buf, sizeof buf, fmt, ap);
	va_end(ap);
	if (n > 0)
		usb_sendbuffer(EXI_CHANNEL_1, buf, n < (int)sizeof buf ? n : (int)sizeof buf - 1);
}

static void setup_video(void)
{
	display_config_t cfg = {
		.scan_mode = settings.scan_mode, .timing = settings.video_timing,
		.clock2x = settings.clock2x, .size2x = settings.size2x, .aspect = settings.aspect,
	};
	/* The console's Reset button resets the game (state.reset). */
	settings_active_scan_mode = DisplaySetup(&cfg, settings_active_video, sizeof settings_active_video);
	const video_mode_t *m = VideoGetMode();
	dbg("video set up: %s (mode %x:%x:%u), %ux%u xfb\n", settings_active_video,
		(unsigned)m->fmt, (unsigned)m->flags, (unsigned)m->xfbMode, rmode.fbWidth, rmode.xfbHeight);
}

#ifdef SBGC_VI_DEBUG
/* Test builds: an on-screen readout of the VI mode, the refresh rate measured
 * against the OS timer, and controller polling, for emulators without a USB
 * Gecko connection. */
static void vi_debug_draw(unsigned frame)
{
	char line[80];
	volatile uint16_t *vi = (volatile uint16_t *)0xCC002000;
	uint32_t poll = *(volatile uint32_t *)0xCC006430;
	double secs, hz = VideoMeasuredRate(&secs);

	UIDrawBegin();
	UIDrawRect(0, 0, UIScreenWidth(), UICharHeight() * 7, UI_RGBA(0, 0, 0, 192));
	int y = 0, h = UICharHeight();
	UIDrawText(8, y, UI_RGBA(255, 255, 0, 255), settings_active_video, 0);
	y += h;
	snprintf(line, sizeof line, "VI %.4f Hz (1 s), %.5f Hz over %.0f s", viclock.hz, hz, secs);
	UIDrawText(8, y, UI_RGBA(255, 255, 255, 255), line, 0);
	y += h;
	snprintf(line, sizeof line, "nominal %.4f Hz, AI %.1f Hz, %u ret/draw", VideoRefreshRate(),
		GCAudioOutputRate(), VideoRetracesPerDraw());
	UIDrawText(8, y, UI_RGBA(255, 255, 255, 255), line, 0);
	y += h;
	snprintf(line, sizeof line, "PAD err/btn %d %04x %d %04x %d %04x %d %04x SIPOLL %08x",
		gc_controller.status[0].err, gc_controller.status[0].button,
		gc_controller.status[1].err, gc_controller.status[1].button,
		gc_controller.status[2].err, gc_controller.status[2].button,
		gc_controller.status[3].err, gc_controller.status[3].button, (unsigned)poll);
	UIDrawText(8, y, UI_RGBA(255, 255, 255, 255), line, 0);
	y += h;
	snprintf(line, sizeof line, "VTR %04x DCR %04x HTR0 %04x %04x CLK %u", vi[0], vi[1], vi[2], vi[3], vi[54]);
	UIDrawText(8, y, UI_RGBA(255, 255, 255, 255), line, 0);
	y += h;
	snprintf(line, sizeof line, "VTO %04x %04x DI0 %04x %04x HSW %04x HSR %04x", vi[6], vi[7], vi[24] & 0x7fff, vi[25], vi[36], vi[37]);
	UIDrawText(8, y, UI_RGBA(255, 255, 255, 255), line, 0);
	y += h;
	snprintf(line, sizeof line, "fb %ux%u vi %ux%u efb %u", rmode.fbWidth, rmode.xfbHeight, rmode.viWidth, rmode.viHeight, rmode.efbHeight);
	UIDrawText(8, y, UI_RGBA(255, 255, 255, 255), line, 0);
	UIDrawEnd();

	if (frame % 600 == 0)
		dbg("%s: VI %.5f Hz over %.0f s, PAD0 err %d\n", settings_active_video, hz, secs,
			gc_controller.status[0].err);
}
#endif

static bool menu_combo(void)
{
	for (int chan = 0; chan < SI_MAX_CHAN; chan++) {
		uint16_t held = gc_controller.data[chan].held;
		if ((held & PAD_COMBO_MENU) == PAD_COMBO_MENU ||
		    (held & PAD_COMBO_MENU2) == PAD_COMBO_MENU2)
			return true;
		if ((n64_controller.data[chan].held & N64_COMBO_MENU) == N64_COMBO_MENU)
			return true;
		if ((GBAKeys(chan) & GBA_COMBO_MENU) == GBA_COMBO_MENU)
			return true;
	}
	return false;
}

static bool reset_combo(void)
{
	return (gc_controller.data[0].held & PAD_COMBO_RESET) == PAD_COMBO_RESET;
}

int main(int argc, char **argv)
{
	DisplayNoteBootVideo();
	VIDEO_Init();
	dbg("SameBoy GC starting\n");

	StorageInit(argc, argv);
	SettingsLoad();
	dbg("%u storage device(s), settings in %s\n", StorageMountedCount(), SettingsDir() ? SettingsDir() : "(none)");

	setup_video();
	FrontendInit();
	UIDrawInit();
	GBInputInit();
	GBAudioInit();
	GBPModeProbe();
	FeaturesInit();
	UIInit();
	EmuApplySettings(); /* the picture extras (strobe, offset, OSD, profile) */
#ifdef SBGC_BENCH
	BenchInit();
#endif

#ifdef SBGC_EMBEDDED_ROM
	{
		/* Saves for the embedded ROM go in the settings directory. */
		char path[96];
		const char *dir = SettingsDir();
		snprintf(path, sizeof path, "%sembedded.gb", dir ? dir : "");
		uint8_t *rom = malloc(RomBufferSize(rom_bin_size)); /* EmuLoad keeps it */
		if (rom) {
			memcpy(rom, rom_bin, rom_bin_size);
			EmuLoad(dir ? path : "", rom, rom_bin_size);
		} else
			UIOpenBrowser();
	}
#else
	UIOpenBrowser();
#endif

	unsigned suppress[GB_INPUT_PORTS] = {0}; /* game keys held since the menu closed */
	bool was_menu = false;
	reset_hold_t reset_hold = {0};
	bool reset_was = false;
	double last_gb_hz = 0;

	for (unsigned frame = 0;; frame++) {
		unsigned keys[GB_INPUT_PORTS];
		GBInputPoll(keys);
		/* Interpolation and the OSD's speed readout run against it. */
		FrontendSetSourceRate(EmuFrameRate());
#ifdef SBGC_BENCH
		BenchKeys(keys);
#endif
		bool running = false;

		if (UIActive()) {
			state.reset = false; /* the Reset button does nothing in menus */
			reset_was = SYS_ResetButtonDown() || reset_combo();
			UIUpdate();
			GBPModeIdle();
		} else if ((EmuLoaded() || GBPModeActive()) && (menu_combo()
#ifdef SBGC_TEST_MENU_AT
			|| frame == SBGC_TEST_MENU_AT
#endif
			)) {
			UIOpenGameMenu();
			GBPModeIdle();
#if defined(SBGC_TEST_MENU_AT) && defined(SBGC_TEST_SETTINGS_PAGE)
			UIOpenSettingsPage(SBGC_TEST_SETTINGS_PAGE);
#endif
		} else if (EmuLoaded() || GBPModeActive()) {
			running = true;
		} else {
			UIOpenBrowser();
		}

		if (running && GBPModeActive()) {
			/* The game runs on the Game Boy Player's own hardware. Every
			 * controller drives it. */
			unsigned live[GB_INPUT_PORTS];
			for (unsigned port = 0; port < GB_INPUT_PORTS; port++) {
				if (was_menu)
					suppress[port] = keys[port];
				suppress[port] &= keys[port];
				live[port] = keys[port] & ~suppress[port];
			}
			/* Reset (button or B+X+Start): a reset, or with reset_hold
			 * the GBA stays off for that many frames and until let go
			 * (GBI's --delay-reset). */
			bool reset = SYS_ResetButtonDown() || reset_combo();
			if ((reset && !reset_was) || state.reset) {
				if (TableResetHoldFrames(settings.reset_hold))
					ResetHoldPress(&reset_hold, TableResetHoldFrames(settings.reset_hold));
				else
					GBPModeReset();
			}
			reset_was = reset;
			state.reset = false;
			GBPModeHoldReset(ResetHoldTick(&reset_hold, reset));
			GBPModeRunFrame(GBInputMerge(live));
		} else if (running) {
			for (unsigned port = 0; port < GB_INPUT_PORTS; port++) {
				if (was_menu)
					suppress[port] = keys[port];
				suppress[port] &= keys[port];
				keys[port] &= ~suppress[port];
			}

			/* Reset button (or B+X+Start): hold to keep the game in reset,
			 * and with reset_hold for at least that many frames (GBI's
			 * --delay-reset); it starts again when let go. */
			bool reset = SYS_ResetButtonDown() || reset_combo();
			/* (state.reset: the button's interrupt, or still set from
			 * holding.) */
			if ((reset && !reset_was) || (state.reset && !EmuResetHeld())) {
				ResetHoldPress(&reset_hold, TableResetHoldFrames(settings.reset_hold));
				EmuSetResetHeld(true);
			}
			reset_was = reset;
			if (!ResetHoldTick(&reset_hold, reset) && EmuResetHeld()) {
				EmuSetResetHeld(false);
				EmuReset();
			}

			/* Whole Game Boy frames per drawn frame: one, or two in 30 Hz
			 * modes. The game runs at the display's rate, so a game on SGB1
			 * (61.17 Hz) on a 59.73 Hz display runs 2.4% slow, at the speed
			 * of every other model; see the README. Fast-forward, slow
			 * motion and rewind change how many run (source/features/).
			 * With frame interpolation the game runs at its own rate
			 * instead (interp.c). */
			double gb_hz = EmuFrameRate();
			unsigned frames_per_draw = lround(gb_hz * VideoRetracesPerDraw() / VideoRefreshRate());
			if (frames_per_draw < 1)
				frames_per_draw = 1;
			FeaturesRunFrames(keys, InterpTiming() ? InterpFramesThisDraw() : frames_per_draw);
			EmuRunAhead();
			EmuBatteryTick();

			/* Re-match the audio rate as the measured VI/AI clocks settle (and
			 * when the model changes): SameBoy makes 48000 samples per
			 * emulated second, and emulated frames run at the draw rate times
			 * frames_per_draw, so the voice plays at 48000 times that over the
			 * model's own frame rate. Interpolating, they run at that rate. */
			if (frame % 60 == 0 || gb_hz != last_gb_hz)
				GBAudioSetRate(gb_hz, InterpTiming() ? gb_hz :
					viclock.hz * frames_per_draw / VideoRetracesPerDraw());
			last_gb_hz = gb_hz;
			GBAudioFlush();
		}
		was_menu = !running;

		FrontendDrawStart();
		/* The CPU writer (colour_output = cpu) draws the picture only
		 * without a menu over it, which GX draws. */
		EmuAllowCPU(running);
		GBPModeAllowCPU(running);
		if (running && GBPModeActive()) {
			OSDSetStatus(GBPModeSignalLost() ? "No video - waiting for signal" : NULL);
			OSDSetCorner(NULL);
			OSDSetInfo(NULL);
			GBPModeDraw(false);
		} else if (running) {
			FeaturesUpdateOSD();
			if (settings.osd == OSD_FPS && MoviePlaying()) {
				char info[24];
				snprintf(info, sizeof info, "movie %u%%", MovieProgress());
				OSDSetInfo(info);
			} else if (settings.osd == OSD_FPS) {
				char info[24];
				snprintf(info, sizeof info, "Gaps %u %.0fms DSP%u%%", GBAudioUnderruns(),
				         GCAudioBuffered() * 1000. / GCAudioOutputRate(), GCAudioDSPLoad());
				OSDSetInfo(info);
			} else
				OSDSetInfo(NULL);
			EmuDrawFrame(false);
		} else {
			UIDraw();
#ifdef SBGC_TEST_MENU_AT
			if (frame % 60 == 0)
				dbg("menu quads %u\n", UIDrawQuadsUsed());
#endif
		}
#ifdef SBGC_VI_DEBUG
		if (running)
			vi_debug_draw(frame);
#endif
		FrontendDrawEnd();
#ifdef SBGC_BENCH
		if (running)
			BenchTick();
#endif

		if (frame % 300 == 0)
			dbg("frame %u, VI %.4f Hz, AI %.1f Hz, core %u Hz, gaps %u\n", frame, viclock.hz, GCAudioOutputRate(), GBAudioCoreRate(), GBAudioUnderruns());

	}

	return 0;
}
