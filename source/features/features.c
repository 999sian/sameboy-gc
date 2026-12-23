/* SPDX-License-Identifier: WTFPL */
/*
 * SameBoy GC: desktop SameBoy parity features — settings, the frame loop
 * (fast-forward, slow motion, rewind, turbo buttons, hotkeys) and the
 * on-screen messages. See features.h.
 *
 * Copyright (c) 2026 SameBoy GC contributors.
 */

#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
#include <gccore.h>
#include <ogc/lwp_watchdog.h>

#include "features.h"
#include "feat_internal.h"
#include "emu.h"
#include "settings.h"
#include "storage.h"
#include "osd.h"
#include "video.h"

/* Unlimited fast-forward: at most this many frames per drawn frame. */
#define FF_MAX_FRAMES 16

static char game_name[64];

static bool fast_forward, ff_latched, slow_motion, rewinding;
static unsigned ff_speed; /* frames per drawn frame while fast-forwarding, for the OSD */
static unsigned slow_phase;
static double clock_multiplier = 1.0;

const char *FeatGameName(void)
{
	return game_name;
}

void FeaturesMessage(const char *fmt, ...)
{
	char message[80];
	va_list ap;
	va_start(ap, fmt);
	vsnprintf(message, sizeof message, fmt, ap);
	va_end(ap);
	OSDNotify("%s", message);
}

void FeaturesInit(void)
{
	FeatMediaInit();
}

/* ---- Models ---------------------------------------------------------- */

GB_model_t FeaturesModelRevision(GB_model_t model)
{
	static const GB_model_t cgb[CGB_REV_COUNT] = {
		GB_MODEL_CGB_0, GB_MODEL_CGB_A, GB_MODEL_CGB_B, GB_MODEL_CGB_C, GB_MODEL_CGB_D, GB_MODEL_CGB_E
	};
	int rev = settings.cgb_revision >= 0 && settings.cgb_revision < CGB_REV_COUNT ? settings.cgb_revision : CGB_REV_E;

	if (model == GB_MODEL_CGB_E)
		return cgb[rev];
	if (model == GB_MODEL_AGB_A)
		return settings.agb_revision == AGB_REV_GBP ? GB_MODEL_GBP_A : GB_MODEL_AGB_A;
	return model;
}

/* ---- Game lifetime --------------------------------------------------- */

static void set_game_name(const char *base_path)
{
	const char *slash = strrchr(base_path, '/');
	const char *name = slash ? slash + 1 : base_path;
	snprintf(game_name, sizeof game_name, "%s", *name ? name : "game");
	/* Characters FAT can't store. */
	for (char *c = game_name; *c; c++)
		if (strchr("\\/:*?\"<>|", *c))
			*c = '_';
}

static void stop_modes(GB_gameboy_t *gb)
{
	fast_forward = ff_latched = slow_motion = rewinding = false;
	feat_audio_muted = false;
	feat_audio_keep = 0x10000;
	if (clock_multiplier != 1.0) {
		clock_multiplier = 1.0;
		GB_set_clock_multiplier(gb, 1.0);
	}
	GB_set_rendering_disabled(gb, false);
}

void FeaturesGameLoaded(GB_gameboy_t *gb, const char *base_path)
{
	set_game_name(base_path);
	stop_modes(gb);
	GB_apu_set_sample_callback(gb, FeatAudioSample);
	FeatRewindGameLoaded(gb);
	FeatVideoReset();
	FeatCheatsLoad(gb, base_path);
	FeaturesApplySettings(gb);
}

void FeaturesGameUnloaded(GB_gameboy_t *gb)
{
	stop_modes(gb);
	FeatRecordingStop();
	FeatCheatsUnload(gb);
	FeatRewindUnloaded();
}

void FeaturesGameReset(GB_gameboy_t *gb)
{
	stop_modes(gb);
	FeatRewindReset(gb);
	FeatVideoReset();
	FeaturesApplySettings(gb);
}

void FeaturesApplySettings(GB_gameboy_t *gb)
{
	GB_set_rtc_mode(gb, settings.rtc_mode ? GB_RTC_MODE_ACCURATE : GB_RTC_MODE_SYNC_TO_HOST);
	GB_set_light_temperature(gb, (settings.light_temperature - 10) / 10.0);
	GB_set_highpass_filter_mode(gb, settings.highpass);
	GB_set_interference_volume(gb, settings.interference * 5 / 100.0);
	FeatRewindApply(gb);
}

/* ---- The frame loop -------------------------------------------------- */

/* Fast-forward speed: 2x, 3x, 4x or 0 = as fast as possible
 * (= settings.c's ff_tokens). */
static unsigned ff_cap(void)
{
	static const unsigned caps[] = { 2, 3, 4, 0 };
	int i = settings.fast_forward;
	return i >= 0 && i < (int)(sizeof caps / sizeof caps[0]) ? caps[i] : 0;
}

static void run_one(GB_gameboy_t *gb, const unsigned keys[GB_INPUT_PORTS], bool render)
{
	unsigned k[GB_INPUT_PORTS];
	memcpy(k, keys, sizeof k);
	FeatExtraKeys(k);
	GB_set_rendering_disabled(gb, !render);
	if (render)
		FeatVideoBeforeFrame(gb);
	EmuRunFrame(k);
	FeatRewindRecord(gb);
}

static void hotkeys(unsigned pressed)
{
	if (pressed & (1u << ACT_SCREENSHOT)) {
		const char *name = FeaturesScreenshot();
		if (name)
			FeaturesMessage("Saved %s", name);
		else
			FeaturesMessage("Couldn't save the screenshot");
	}
	if (pressed & (1u << ACT_RECORD)) {
		bool was = FeaturesRecording();
		if (FeaturesToggleRecording())
			FeaturesMessage(was ? "Recording stopped" : "Recording audio");
		else
			FeaturesMessage("Couldn't start recording");
	}
}

/* Runs up to frames_per_draw * speed frames, only the last one drawn.
 * Frames that aren't drawn cost less, so fast-forward is frameskip:
 * presenting never caps it. How many fit is found by watching the loop:
 * if the last fast-forward draw missed a retrace, one frame fewer; after
 * a while without a miss, one more. A speed the CPU can't reach so runs
 * as fast as it can, at the display's full rate. With sound on, a
 * matching share of the samples is kept, so it plays sped up and pitched
 * up and the audio buffer stays level. */
static void run_fast(GB_gameboy_t *gb, const unsigned keys[GB_INPUT_PORTS], unsigned frames_per_draw)
{
	static unsigned target, hold, backoff;
	static bool probing;
	static uint64_t last_call;
	unsigned cap = ff_cap();
	unsigned max = (cap ? cap : FF_MAX_FRAMES) * frames_per_draw;
	uint64_t now = gettime();
	double period_us = 1e6 * VideoRetracesPerDraw() / VideoRefreshRate();
	double since_us = last_call ? ticks_to_microsecs(now - last_call) : 1e9;
	last_call = now;

	if (since_us > 3 * period_us) {
		/* Just started: begin at the setting (2x when unlimited). */
		target = (cap ? cap : 2) * frames_per_draw;
		hold = 0;
		backoff = 60;
		probing = false;
	} else if (since_us > period_us * 1.3) {
		if (target > frames_per_draw + 1)
			target--;
		/* A failed try waits twice as long before the next one. */
		if (probing && backoff < 1600)
			backoff *= 2;
		hold = backoff;
		probing = false;
	} else if (hold) {
		hold--;
		if (!hold)
			probing = false;
	} else if (target < max) {
		target++;
		hold = 30;
		probing = true;
	}
	if (target > max)
		target = max;
	if (target < frames_per_draw)
		target = frames_per_draw;

	bool sound = settings.ff_audio == FF_AUDIO_SPED_UP;
	feat_audio_muted = !sound;
	feat_audio_keep = (unsigned)((0x10000ull * frames_per_draw) / target);
	for (unsigned n = 1; n < target; n++)
		run_one(gb, keys, false);
	feat_audio_muted = false;
	run_one(gb, keys, true);
	feat_audio_keep = 0x10000;

	ff_speed = (target + frames_per_draw / 2) / frames_per_draw;
	FeatRewindFramesRun(gb, target);
}

void FeaturesRunFrames(const unsigned keys[GB_INPUT_PORTS], unsigned frames_per_draw)
{
	GB_gameboy_t *gb = EmuGB();
	unsigned held, pressed;
	FeatInputPoll(&held, &pressed);
	hotkeys(pressed);

	bool want_rewind = held & (1u << ACT_REWIND);
	/* A movie plays its own inputs from where it is: no going back. */
	if (want_rewind && EmuMoviePlaying()) {
		if (pressed & (1u << ACT_REWIND))
			FeaturesMessage("No rewind while a movie plays");
		want_rewind = false;
	}
	if (settings.ff_mode == FF_MODE_TOGGLE) {
		if (pressed & (1u << ACT_FAST_FORWARD)) {
			ff_latched = !ff_latched;
		}
	} else {
		ff_latched = held & (1u << ACT_FAST_FORWARD);
	}
	bool want_ff = !want_rewind && ff_latched;
	bool want_slow = !want_rewind && !want_ff && (held & (1u << ACT_SLOW_MOTION));

	if (want_rewind && !rewinding) {
		if (!FeatRewindEnabled())
			FeaturesMessage("Rewind is off (Settings, Rewind length)");
		else if (!FeatRewindSeconds())
			FeaturesMessage("Nothing to rewind");
	}
	rewinding = want_rewind && FeatRewindEnabled();
	fast_forward = want_ff;

	/* Slow motion underclocks, as SameBoy does: the sound is pitched down
	 * and one Game Boy frame makes several drawn frames' worth of samples. */
	unsigned div = settings.slow_motion == SLOW_QUARTER ? 4 : 2;
	double multiplier = want_slow ? 1.0 / div : 1.0;
	if (multiplier != clock_multiplier) {
		clock_multiplier = multiplier;
		GB_set_clock_multiplier(gb, multiplier);
		slow_phase = 0;
	}
	slow_motion = want_slow;
	/* Run-ahead's copy would only slow these down, and rewinding moves
	 * the real Game Boy back under it. */
	EmuSetRunAheadSuspended(rewinding || fast_forward || slow_motion);

	if (rewinding) {
		/* As desktop SameBoy: step back one state more than the frames
		 * drawn, then run (and record) one frame, which draws the picture.
		 * At the oldest state this holds still. Rewinds in real time,
		 * silently. */
		unsigned popped = 0;
		while (popped < frames_per_draw + 1 && FeatRewindStep(gb))
			popped++;
		if (popped) {
			FeatRewindRestore(gb);
			feat_audio_muted = true;
			run_one(gb, keys, true);
			feat_audio_muted = false;
			FeatRewindFramesRun(gb, 1);
		}
		return;
	}

	if (slow_motion) {
		if (slow_phase++ % div == 0) {
			run_one(gb, keys, true);
			FeatRewindFramesRun(gb, 1);
		}
		return;
	}

	if (fast_forward) {
		/* Frame interpolation can ask for none this draw. */
		run_fast(gb, keys, frames_per_draw ? frames_per_draw : 1);
		return;
	}

	for (unsigned i = 0; i < frames_per_draw; i++)
		run_one(gb, keys, true);
	FeatRewindFramesRun(gb, frames_per_draw);
}

/* ---- On-screen text -------------------------------------------------- */

/* The status and REC lines, drawn by the OSD (osd.c) with the frame. */
void FeaturesUpdateOSD(void)
{
	char status[80] = "";

	FeatMediaTick();

	if (rewinding)
		snprintf(status, sizeof status, "<< %.0f s", FeatRewindSeconds());
	else if (fast_forward)
		snprintf(status, sizeof status, ">> %ux", ff_speed); /* the speed reached */
	else if (slow_motion)
		snprintf(status, sizeof status, "> %sx", settings.slow_motion == SLOW_QUARTER ? "0.25" : "0.5");

#ifdef SBGC_MEM_DEBUG
	/* -DSBGC_MEM_DEBUG: free main RAM and rewind history, always shown. */
	size_t len = strlen(status);
	snprintf(status + len, sizeof status - len, "%sfree %.1f MB, rewind %.0f s", len ? "  " : "",
		FeatFreeMemory() / 1048576.0, FeatRewindSeconds());
#endif
	OSDSetStatus(status);

	char rec[24] = "";
	if (FeaturesRecording()) {
		unsigned s = FeatRecordingSeconds();
		snprintf(rec, sizeof rec, "REC %u:%02u", s / 60, s % 60);
	}
	OSDSetCorner(rec);
}

/* ---- Output files ---------------------------------------------------- */

bool FeaturesOutputPath(char *out, size_t size, const char *sub, const char *ext)
{
	const char *root = StorageBootRoot();
	if (!root)
		return false;

	time_t t = time(NULL);
	struct tm tm;
	localtime_r(&t, &tm);
	char stamp[32];
	strftime(stamp, sizeof stamp, "%Y-%m-%d %H.%M.%S", &tm);

	/* Two in the same second get a suffix. */
	for (int n = 0; n < 100; n++) {
		if (n)
			snprintf(out, size, "%s" SBGC_DATA_DIR "%s/%s %s-%d%s", root, sub, game_name, stamp, n, ext);
		else
			snprintf(out, size, "%s" SBGC_DATA_DIR "%s/%s %s%s", root, sub, game_name, stamp, ext);
		if (!StorageExists(out))
			break;
	}
	StorageMakeParents(out);
	return true;
}
