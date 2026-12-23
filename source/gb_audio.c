/* SPDX-License-Identifier: WTFPL */
/*
 * SameBoy GC: audio output.
 *
 * SameBoy makes sound per emulated second. The emulator runs one Game Boy
 * frame per displayed frame, so emulated seconds go by at display_hz / gb_hz.
 * On 60 Hz displays SameBoy is asked for exactly as many samples as the
 * GameCube plays, and the DSP plays them as they are. Otherwise the DSP
 * resamples. The buffering and the DSP are libgcfrontend's
 * (frontend/audio/gcaudio.c in Open GameBoy Player).
 *
 * Copyright (c) 2026 SameBoy GC contributors.
 */

#include <math.h>
#include <string.h>
#include "gb_audio.h"
#include "gcaudio.h"

_Static_assert(sizeof(GB_sample_t) == 4, "GB_sample_t must be {int16 left, int16 right}");

/* SameBoy's output rate. 32000 is an opt-in speed option (-DSBGC_SAMPLE_RATE=32000):
 * SameBoy's band-limited synthesis then runs 1/3 less often (about 4% of emulation
 * time on uCity) and the emulated state is identical. The DSP resamples it, and
 * it only loses treble above 16 kHz. */
#ifndef SBGC_SAMPLE_RATE
#define SBGC_SAMPLE_RATE 48000
#endif
#define SAMPLE_RATE SBGC_SAMPLE_RATE

/* Sound to hold ready. It arrives a displayed frame at a time (20 ms at
 * 50 Hz), and just before the next one a part-filled block (5 ms) and the
 * DSP's next two mixes (10 ms) must still be covered: 24 ms left gaps. */
#define PRIME_MS     40
#define PRIME_LOW_MS 32

/* The Game Boy whose sound we play, and the rate SameBoy is set to. */
static GB_gameboy_t *attached;
static unsigned core_rate = SAMPLE_RATE;

void GBAudioInit(void)
{
	GCAudioInit();
	GCAudioSetPrime(PRIME_MS);
}

void GBAudioSetLowLatency(bool on)
{
	GCAudioSetPrime(on ? PRIME_LOW_MS : PRIME_MS);
}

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
	(void)gb;
	/* Big-endian stereo 16-bit, left in the high half: on the Gekko that is
	 * exactly GB_sample_t's {left, right} layout, so copy it as one word. */
	uint32_t packed;
	memcpy(&packed, sample, sizeof packed);
	GCAudioPushFrame(packed);
}

void GBAudioPush(const int16_t *lr, unsigned frames)
{
	GCAudioPush(lr, frames);
}

unsigned GBAudioUnderruns(void) { return GCAudioUnderruns(); }

/* How far SameBoy's rate may be pulled to keep the buffer at its target:
 * 24 Hz in 48000, 0.9 cent, far below hearing. */
#define TRIM_MAX 24

void GBAudioSetRate(double gb_hz, double display_hz)
{
	if (!(gb_hz > 0) || !(display_hz > 0))
		return;

	/* Only near 48 kHz (60 Hz displays): on 50 Hz ones this would mean 57 kHz
	 * synthesis. There, and in the 32 kHz build, the DSP resamples. */
	double exact = GCAudioOutputRate() * gb_hz / display_hz;
	if (attached && SAMPLE_RATE == 48000 && fabs(exact / SAMPLE_RATE - 1) < .02) {
		/* The buffer steers the last few Hz (rounding, clock error). */
		int trim = ((int)GCAudioTarget() - (int)GCAudioBuffered()) / 16;
		trim = trim > TRIM_MAX ? TRIM_MAX : trim < -TRIM_MAX ? -TRIM_MAX : trim;
		core_rate = lrint(exact) + trim;
		GCAudioSetUnity();
	} else {
		core_rate = SAMPLE_RATE;
		GCAudioSetRate(SAMPLE_RATE * display_hz / gb_hz);
	}
	/* Asked of the Game Boy itself: a loaded state or rewind may have
	 * brought back another rate. */
	if (attached && GB_get_sample_rate(attached) != core_rate)
		GB_set_sample_rate(attached, core_rate);
}

void GBAudioSetStreamRate(double hz)
{
	GCAudioSetRate(hz);
}

void GBAudioStop(void)
{
	GCAudioStop();
}

void GBAudioFlush(void)
{
	GCAudioService();
}
