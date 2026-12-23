/* SPDX-License-Identifier: WTFPL */
/*
 * SameBoy GC: rewind, on run-ahead's fast snapshot (rewind_ring.c, over
 * snapshot.c).
 *
 * Every frame of the real Game Boy is recorded: the words of its state
 * that the frame changed, with their old values. That costs a comparison
 * of the state with the last one (cartridge RAM only after a write),
 * about as much as run-ahead's copy, and a few hundred bytes to a few KB
 * a frame (30 s: about 1 MB for uCity and Tobu, a few MB for a scrolling
 * Super Game Boy game).
 *
 * The history goes in ARAM (the DSP's 16 MB, which nothing else uses
 * while an emulated game runs): only the newest 256 KiB chunk is in main
 * RAM, and a full one goes over by DMA in the background. ARAM is never
 * touched while no game is loaded, so it can't meet Game Boy Player mode
 * (libgbp uses the ARAM DMA engine, above internal ARAM), which runs only
 * then. Without ARAM the chunks go in main RAM, and a guard watches the
 * free memory: below RESERVE_BYTES, the oldest chunk goes, so the history
 * gets shorter before malloc can fail.
 *
 * Copyright (c) 2026 SameBoy GC contributors.
 */

#include <malloc.h>
#include <stdio.h>
#include <gccore.h>
#include <ogc/aram.h>
#include <ogc/arqueue.h>
#include <ogc/lwp_watchdog.h>

#include "features.h"
#include "feat_internal.h"
#include "gbp_mode.h"
#include "rewind_ring.h"
#include "settings.h"

#define RESERVE_BYTES (3u << 20)
/* ARAM from here up: the bottom 16 KiB belong to the system; leave a
 * little more. */
#define ARAM_START    (1u << 20)
#define ARQ_OWNER     0x52574e44u /* "RWND" */

static const unsigned lengths[] = { 0, 10, 20, 30, 60 }; /* = settings.c's rewind_tokens */

static unsigned seconds;     /* length asked for */
static int applied = -1;     /* settings.rewind last applied */
static bool in_aram;
static bool warned;          /* the low-memory message was shown */

/* For the benchmark: what recording costs. */
static uint64_t record_ticks;
static unsigned records;

static unsigned setting_seconds(void)
{
	int i = settings.rewind;
	return i > 0 && i < (int)(sizeof lengths / sizeof lengths[0]) ? lengths[i] : 0;
}

/* ---- ARAM -------------------------------------------------------------- */

static uint32_t aram_base, aram_bytes;
static ARQRequest put_req[2], get_req;
static volatile bool put_busy[2];

static void put_done(ARQRequest *req)
{
	put_busy[req == &put_req[1]] = false;
}

static void aram_put(uint32_t offset, const void *data, uint32_t len, unsigned buf)
{
	DCFlushRange((void *)data, len);
	put_busy[buf] = true;
	ARQ_PostRequestAsync(&put_req[buf], ARQ_OWNER, ARQ_MRAMTOARAM, ARQ_PRIO_HI,
	                     aram_base + offset, (uint32_t)data, len, put_done);
}

static void aram_wait(unsigned buf)
{
	while (put_busy[buf])
		;
}

static void aram_get(uint32_t offset, void *data, uint32_t len)
{
	/* ARQ serves requests in order: a put still running lands first. */
	DCInvalidateRange(data, len);
	ARQ_PostRequest(&get_req, ARQ_OWNER, ARQ_ARAMTOMRAM, ARQ_PRIO_HI, aram_base + offset,
	                (uint32_t)data, len);
}

static bool aram_available(void)
{
	if (GBPModeActive())
		return false;
	if (!AR_CheckInit())
		AR_Init(NULL, 0);
	if (!ARQ_CheckInit())
		ARQ_Init();
	uint32_t size = AR_GetInternalSize();
	if (size <= ARAM_START + (2u << 20))
		return false;
	aram_base = ARAM_START;
	aram_bytes = size - ARAM_START;
	return true;
}

/* ---- Main RAM ---------------------------------------------------------- */

size_t FeatFreeMemory(void)
{
	/* The heap grows into arena 1; freed blocks can be reused too. */
	size_t arena = (size_t)((uint8_t *)SYS_GetArena1Hi() - (uint8_t *)SYS_GetArena1Lo());
	return arena + mallinfo().fordblks;
}

static bool may_grow(size_t bytes)
{
	if (FeatFreeMemory() >= RESERVE_BYTES + bytes)
		return true;
	if (!warned) {
		warned = true;
		FeaturesMessage("Low memory: rewind cut to %.0f s", FeatRewindSeconds());
	}
	return false;
}

/* ---- Interface --------------------------------------------------------- */

static void start(GB_gameboy_t *gb, unsigned s)
{
	RewindRingStop();
	seconds = s;
	warned = false;
	in_aram = false;
	if (!s)
		return;

	rewind_ring_config_t cfg = { .max_frames = s * 60, .may_grow = may_grow };
	if (aram_available()) {
		cfg.store_bytes = aram_bytes;
		cfg.put = aram_put;
		cfg.wait = aram_wait;
		cfg.get = aram_get;
		in_aram = true;
	}
	if (!RewindRingStart(gb, &cfg)) {
		in_aram = false;
		seconds = 0;
		FeaturesMessage("Not enough memory for rewind");
	}
}

void FeatRewindGameLoaded(GB_gameboy_t *gb)
{
	applied = settings.rewind;
	start(gb, setting_seconds());
}

void FeatRewindApply(GB_gameboy_t *gb)
{
	if (settings.rewind != applied)
		FeatRewindGameLoaded(gb);
}

void FeatRewindReset(GB_gameboy_t *gb)
{
	/* A new history from the state as it is now. */
	start(gb, seconds);
}

void FeatRewindUnloaded(void)
{
	RewindRingStop();
	seconds = 0;
	in_aram = false;
}

bool FeatRewindEnabled(void)
{
	return seconds != 0 && RewindRingActive();
}

void FeatRewindRecord(GB_gameboy_t *gb)
{
	if (!RewindRingActive())
		return;
	uint64_t t = gettime();
	RewindRingRecord(gb);
	record_ticks += gettime() - t;
	records++;
}

void FeatRewindFramesRun(GB_gameboy_t *gb, unsigned frames)
{
	(void)gb;
	(void)frames;
	if (!RewindRingActive() || in_aram)
		return;
	/* Something else took main RAM: give back the oldest history. */
	while (FeatFreeMemory() < RESERVE_BYTES && RewindRingShrink()) {
		if (!warned) {
			warned = true;
			FeaturesMessage("Low memory: rewind cut to %.0f s", FeatRewindSeconds());
		}
	}
}

bool FeatRewindStep(GB_gameboy_t *gb)
{
	(void)gb;
	return RewindRingPop();
}

void FeatRewindRestore(GB_gameboy_t *gb)
{
	RewindRingRestore(gb);
}

double FeatRewindSeconds(void)
{
	return RewindRingFrames() / 60.0;
}

void FeaturesRewindStats(char *out, size_t size)
{
	double us = records ? ticks_to_microsecs(record_ticks) / (double)records : 0;
	snprintf(out, size, "rewind %u s in %s: record %.0f us/frame, %u frames held, %.0f bytes/frame, %u KB main RAM",
	         seconds, in_aram ? "ARAM" : "main RAM", us, RewindRingFrames(),
	         RewindRingFrames() ? (double)RewindRingDeltaBytes() / RewindRingFrames() : 0.0,
	         (unsigned)(RewindRingRamBytes() >> 10));
	record_ticks = 0;
	records = 0;
}
