/* SPDX-License-Identifier: WTFPL */
/*
 * SameBoy GC: the audio sample hook and WAV recording.
 *
 * SameBoy's own GB_start_audio_recording writes each sample with fwrite
 * from inside the emulation, so a slow SD card write would stall a frame.
 * Here samples go to a RAM ring instead, and a low-priority thread writes
 * them to the card while the main loop waits for the next retrace. The file
 * is the same as SameBoy's: 16-bit stereo PCM WAV at the core's 48 kHz.
 *
 * Copyright (c) 2026 SameBoy GC contributors.
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <gccore.h>

#include "features.h"
#include "feat_internal.h"
#include "gb_audio.h"

#define SAMPLE_RATE  GBAudioCoreRate() /* what SameBoy produces: 48000, or 32000 in that build */
#define RING_SAMPLES (512 * 1024)         /* 2 MB: about 11 s of slack */
#define WRITE_CHUNK  (16 * 1024)          /* samples per write (64 KB) */

bool feat_audio_muted;
unsigned feat_audio_keep = 0x10000;

static uint32_t *ring;                    /* little-endian L/R pairs */
static volatile unsigned ring_read, ring_write;
static volatile bool recording, stopping, write_failed;
static uint64_t samples_recorded;
static unsigned dropped;

static FILE *file;
static lwp_t writer = LWP_THREAD_NULL;
static sem_t wake = LWP_SEM_NULL;
static uint8_t writer_stack[16 * 1024] __attribute__((aligned(32)));

void FeatMediaInit(void)
{
	LWP_SemInit(&wake, 0, 1);
}

void FeatAudioSample(GB_gameboy_t *gb, GB_sample_t *sample)
{
	if (!feat_audio_muted) {
		if (feat_audio_keep >= 0x10000) {
			GBAudioSample(gb, sample);
		} else {
			/* Fast-forward with sound: keep every (1/keep)th sample. */
			static unsigned phase;
			phase += feat_audio_keep;
			if (phase >= 0x10000) {
				phase -= 0x10000;
				GBAudioSample(gb, sample);
			}
		}
	}

	if (__builtin_expect(recording, 0)) {
		unsigned w = ring_write;
		if (((w + 1) & (RING_SAMPLES - 1)) == ring_read) {
			dropped++;
			return;
		}
		uint16_t l = sample->left, r = sample->right;
		/* WAV is little-endian: bytes L-lo L-hi R-lo R-hi. */
		ring[w] = (uint32_t)(l & 0xFF) << 24 | (uint32_t)(l >> 8) << 16 | (r & 0xFF) << 8 | r >> 8;
		ring_write = (w + 1) & (RING_SAMPLES - 1);
		samples_recorded++;
	}
}

static void put_le32(uint8_t *p, uint32_t v)
{
	p[0] = v; p[1] = v >> 8; p[2] = v >> 16; p[3] = v >> 24;
}

static void wav_header(uint8_t h[44], uint32_t data_bytes)
{
	memcpy(h, "RIFF", 4);
	put_le32(h + 4, 36 + data_bytes);
	memcpy(h + 8, "WAVEfmt ", 8);
	put_le32(h + 16, 16);           /* fmt chunk size */
	h[20] = 1; h[21] = 0;           /* PCM */
	h[22] = 2; h[23] = 0;           /* stereo */
	put_le32(h + 24, SAMPLE_RATE);
	put_le32(h + 28, SAMPLE_RATE * 4);
	h[32] = 4; h[33] = 0;           /* block align */
	h[34] = 16; h[35] = 0;          /* bits */
	memcpy(h + 36, "data", 4);
	put_le32(h + 40, data_bytes);
}

/* Writes what is in the ring (all of it, or only whole chunks). */
static void drain(bool all)
{
	for (;;) {
		unsigned r = ring_read, w = ring_write;
		unsigned avail = (w - r) & (RING_SAMPLES - 1);
		if (!avail || (!all && avail < WRITE_CHUNK))
			return;
		unsigned n = avail;
		if (n > WRITE_CHUNK) n = WRITE_CHUNK;
		if (n > RING_SAMPLES - r) n = RING_SAMPLES - r;
		if (!write_failed && fwrite(ring + r, 4, n, file) != n)
			write_failed = true;
		ring_read = (r + n) & (RING_SAMPLES - 1);
	}
}

static void *writer_main(void *arg)
{
	(void)arg;
	while (!stopping) {
		LWP_SemWait(wake);
		drain(false);
	}
	drain(true);
	return NULL;
}

void FeatMediaTick(void)
{
	if (recording && ((ring_write - ring_read) & (RING_SAMPLES - 1)) >= WRITE_CHUNK)
		LWP_SemPost(wake);
}

bool FeaturesRecording(void)
{
	return recording;
}

double FeatRecordingSeconds(void)
{
	return samples_recorded / (double)SAMPLE_RATE;
}

static bool start(void)
{
	char path[256];
	if (!FeaturesOutputPath(path, sizeof path, "recordings", ".wav"))
		return false;
	if (!ring && !(ring = malloc(RING_SAMPLES * sizeof *ring)))
		return false;

	file = fopen(path, "wb");
	if (!file)
		return false;
	setvbuf(file, NULL, _IOFBF, 32 * 1024);

	uint8_t header[44];
	wav_header(header, 0);
	if (fwrite(header, sizeof header, 1, file) != 1) {
		fclose(file);
		file = NULL;
		return false;
	}

	ring_read = ring_write = 0;
	samples_recorded = 0;
	dropped = 0;
	stopping = write_failed = false;
	/* Below the main loop, which blocks on every retrace. */
	if (LWP_CreateThread(&writer, writer_main, NULL, writer_stack, sizeof writer_stack, 40) < 0) {
		fclose(file);
		file = NULL;
		return false;
	}
	recording = true;
	return true;
}

void FeatRecordingStop(void)
{
	if (!recording)
		return;

	recording = false;
	stopping = true;
	LWP_SemPost(wake);
	LWP_JoinThread(writer, NULL);
	writer = LWP_THREAD_NULL;

	long end = ftell(file);
	uint32_t data = end > 44 ? end - 44 : 0;
	uint8_t header[44];
	wav_header(header, data);
	fseek(file, 0, SEEK_SET);
	fwrite(header, sizeof header, 1, file);
	fclose(file);
	file = NULL;
}

bool FeaturesToggleRecording(void)
{
	if (recording) {
		FeatRecordingStop();
		return true;
	}
	return start();
}
