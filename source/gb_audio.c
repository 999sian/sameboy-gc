/* SPDX-License-Identifier: WTFPL */
/*
 * SameBoy GC: audio output.
 *
 * SameBoy produces 48 kHz stereo per emulated second. The emulator runs one
 * Game Boy frame per displayed frame, so it really produces
 * 48000 * display_hz / gb_hz samples per second. Like emgba, the voice pitch
 * is set to that rate (corrected for the measured audio-interface clock), so
 * ASND resamples and audio stays in step with video instead of drifting.
 *
 * Copyright (c) 2026 SameBoy GC contributors.
 */

#include <math.h>
#include <string.h>
#include <gccore.h>
#include <ogc/machine/processor.h>
#include <asndlib.h>
#include "gb_audio.h"

_Static_assert(sizeof(GB_sample_t) == 4, "GB_sample_t must be {int16 left, int16 right}");
#include "clock.h"

/* SameBoy's output rate. 32000 is an opt-in speed option (-DSBGC_SAMPLE_RATE=32000):
 * SameBoy's band-limited synthesis then runs 1/3 less often (about 4% of emulation
 * time on uCity) and the emulated state is identical. ASND resamples to its 48 kHz
 * mix either way; 32 kHz only loses treble above 16 kHz. */
#ifndef SBGC_SAMPLE_RATE
#define SBGC_SAMPLE_RATE 48000
#endif
#define SAMPLE_RATE SBGC_SAMPLE_RATE
#define RING_SIZE   16384              /* stereo samples, power of two */
/* Samples per voice buffer: about 21 ms, rounded to 8 samples (32 bytes). */
#define CHUNK_BASE  ((SAMPLE_RATE * 1024 / 48000 + 7) & ~7)
/* The audio_buffer = low setting: GBI SR/HF's ring of 4 x 576 samples at
 * 48 kHz, 12 ms each, so at most about 48 ms queued (gbi-notes/10 §3.C). */
#define CHUNK_LOW   ((SAMPLE_RATE * 576 / 48000 + 7) & ~7)
#define LOW_CHUNKS  4

/* The GameCube's AI really runs at 54 MHz / 1124; ASND assumes 48000. */
timing_t aiclock = { .reset = true, .hz = 54000000. / 1124. };

static uint32_t ring[RING_SIZE];
static volatile unsigned ring_read, ring_write;

static uint32_t voice_buf[2][RING_SIZE] ATTRIBUTE_ALIGN(32);
static unsigned voice_index;
static unsigned voice_rate = SAMPLE_RATE;
static unsigned chunk = CHUNK_BASE;
static bool low;

static unsigned chunk_for(unsigned rate)
{
	unsigned base = low ? CHUNK_LOW : CHUNK_BASE;
	/* Whole 32-byte lines (8 samples), as ASND wants its buffers. */
	return ((rate * base + SAMPLE_RATE - 1) / SAMPLE_RATE + 7) & ~7u;
}

void GBAudioSetLowLatency(bool on)
{
	low = on;
	chunk = chunk_for(voice_rate);
}

static void asnd_cb(void)
{
	ClockTick(&aiclock, 1024);
}

void GBAudioInit(void)
{
	ASND_Init();
	ASND_SetCallback(asnd_cb);
	ASND_Pause(0);
}

/* The Game Boy whose sound we play, and the rate SameBoy is set to. */
static GB_gameboy_t *attached;
static unsigned core_rate = SAMPLE_RATE;

void GBAudioAttach(GB_gameboy_t *gb)
{
	attached = gb;
	core_rate = SAMPLE_RATE;
	GB_set_sample_rate(gb, SAMPLE_RATE);
	GB_apu_set_sample_callback(gb, GBAudioSample);
}

unsigned GBAudioCoreRate(void)
{
	return core_rate;
}

void GBAudioSample(GB_gameboy_t *gb, GB_sample_t *sample)
{
	unsigned w = ring_write;
	if (((w + 1) & (RING_SIZE - 1)) == ring_read)
		return; /* full: drop */
	/* Big-endian stereo 16-bit, left in the high half: on the Gekko that is
	 * exactly GB_sample_t's {left, right} layout, so copy it as one word. */
	uint32_t packed;
	memcpy(&packed, sample, sizeof packed);
	ring[w] = packed;
	ring_write = (w + 1) & (RING_SIZE - 1);
}

/* Single producer (libgbp), single consumer (main loop). Publish only
 * after both portions of a wrapped block are in memory. */
void GBAudioPush(const int16_t *lr, unsigned frames)
{
	unsigned w = ring_write;
	unsigned space = (ring_read - w - 1) & (RING_SIZE - 1);
	if (frames > space)
		frames = space;
	if (!frames)
		return;
	unsigned first = RING_SIZE - w;
	if (first > frames)
		first = frames;
	memcpy(ring + w, lr, first * sizeof *ring);
	if (frames > first)
		memcpy(ring, lr + first * 2, (frames - first) * sizeof *ring);
	__asm__ volatile("sync" ::: "memory");
	ring_write = (w + frames) & (RING_SIZE - 1);
}

static bool started;
static unsigned underruns;
unsigned GBAudioUnderruns(void) { return underruns; }

static void set_voice_rate(unsigned rate)
{
	if (rate != voice_rate) {
		voice_rate = rate;
		chunk = chunk_for(rate);
		ASND_ChangePitchVoice(0, voice_rate);
	}
}

/* How far SameBoy's rate may be pulled to keep the ring at its target
 * fill: 10 Hz in 48000, 0.36 cent, far below hearing. */
#define TRIM_MAX 10

void GBAudioSetRate(double gb_hz, double display_hz)
{
	if (!(gb_hz > 0) || !(display_hz > 0) || !(aiclock.hz > 0))
		return;

	/* SameBoy makes its rate per emulated second, and emulated seconds go
	 * by at display_hz / gb_hz. Like desktop SameBoy, ask it for exactly
	 * what the output plays (the AI's measured rate), and set the voice
	 * to ASND's own rate: its mixer then passes samples through 1:1
	 * instead of resampling them by repeating or skipping one now and
	 * then. Only near 48 kHz (60 Hz displays); on 50 Hz ones that would
	 * mean 57 kHz synthesis, so there, and in the 32 kHz build, the core
	 * stays at SAMPLE_RATE and ASND resamples as before. */
	double exact = aiclock.hz * gb_hz / display_hz;
	if (attached && SAMPLE_RATE == 48000 && fabs(exact / SAMPLE_RATE - 1) < .02) {
		/* The ring's fill steers the last few Hz (rounding, clock error). */
		/* Two buffers queued: what a flush leaves while keeping up. */
		int target = 2 * (int)chunk;
		int fill = (int)((ring_write - ring_read) & (RING_SIZE - 1));
		int trim = (target - fill) / 256;
		trim = trim > TRIM_MAX ? TRIM_MAX : trim < -TRIM_MAX ? -TRIM_MAX : trim;
		unsigned rate = lrint(exact) + trim;
		/* Asked of the Game Boy itself: a loaded state or rewind may have
		 * brought back another rate. */
		core_rate = rate;
		if (GB_get_sample_rate(attached) != rate)
			GB_set_sample_rate(attached, rate);
		set_voice_rate(ASND_GetAudioRate());
		return;
	}

	core_rate = SAMPLE_RATE;
	if (attached && GB_get_sample_rate(attached) != SAMPLE_RATE)
		GB_set_sample_rate(attached, SAMPLE_RATE);
	double produced = SAMPLE_RATE * display_hz / gb_hz;
	set_voice_rate(lrint(produced * ASND_GetAudioRate() / aiclock.hz));
}

void GBAudioSetStreamRate(double hz)
{
	/* A stream at hz (the Game Boy Player's), not SameBoy: resampled. */
	if (!(hz > 0) || !(aiclock.hz > 0))
		return;
	set_voice_rate(lrint(hz * ASND_GetAudioRate() / aiclock.hz));
}

void GBAudioStop(void)
{
	/* Stops the voice rather than pausing it: when emulation resumes, playback
	 * starts from fresh samples instead of the stale end of the old buffers. */
	started = false;
	underruns = 0;
	ASND_StopVoice(0);
	ring_read = ring_write;
}

static unsigned ring_available(void)
{
	return (ring_write - ring_read) & (RING_SIZE - 1);
}

void GBAudioFlush(void)
{
	if (ASND_TestVoiceBufferReady(0) != SND_OK) {
		/* Voice busy and the ring is nearly full: we're producing faster than
		 * it plays (e.g. before the rate settles). Drop the backlog. */
		if (ring_available() >= RING_SIZE - chunk)
			ring_read = ring_write;
		else if (low && ring_available() > LOW_CHUNKS * chunk)
			ring_read = (ring_write - 2 * chunk) & (RING_SIZE - 1); /* keep it under 48 ms */
		return;
	}

	unsigned count = ring_available() / chunk * chunk;
	if (!count)
		return;

	/* At most two contiguous runs: up to the end of the ring, then from its start. */
	uint32_t *dst = voice_buf[voice_index];
	unsigned r = ring_read, first = RING_SIZE - r;
	if (first > count)
		first = count;
	memcpy(dst, ring + r, first * sizeof *dst);
	memcpy(dst + first, ring, (count - first) * sizeof *dst);
	/* Written back here, not inside the interrupts-off section below (ASND
	 * flushes again, but the lines are clean by then). */
	DCFlushRange(dst, count * sizeof *dst);

	uint32_t level;
	_CPU_ISR_Disable(level);

	/* The samples are consumed only once ASND takes the buffer: AddVoice
	 * refuses one until the DSP has picked up a voice just (re)started,
	 * and moving on anyway lost them (an audible gap after every start or
	 * underrun, which led to the next underrun). They go next flush. */
	s32 ok;
	bool restart = ASND_StatusVoice(0) == SND_UNUSED;
	if (restart)
		ok = ASND_SetVoice(0, VOICE_STEREO_16BIT, voice_rate, 0, dst, count * 4, MAX_VOLUME, MAX_VOLUME, NULL);
	else
		ok = ASND_AddVoice(0, dst, count * 4);
	if (ok == SND_OK) {
		if (restart && started)
			underruns++;
		started = true;
		ring_read = (r + count) & (RING_SIZE - 1);
		voice_index ^= 1;
	}

	_CPU_ISR_Restore(level);
}
