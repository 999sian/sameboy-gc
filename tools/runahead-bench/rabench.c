/* SPDX-License-Identifier: WTFPL */
/*
 * SameBoy GC: run-ahead benchmark for the GameCube (Dolphin), built by
 * bench.sh into the shared gcbench harness in place of its main.c.
 *
 * For uCity (CGB) and Tobu (DMG) it runs 600 frames with run-ahead 0..3 the
 * way emu.c does (real frame with sound and no picture, snapshot, N frames
 * on the copy, the last one drawn) and prints the frame rate, and times the
 * snapshot against SameBoy's own save and load state. Output goes to the
 * screen and the USB Gecko.
 *
 * Copyright (c) 2026 SameBoy GC contributors.
 */

#include <gccore.h>
#include <ogc/lwp_watchdog.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <Core/gb.h>
#include "runahead.h"

void GB_random_seed(uint64_t seed);

#include "cgb_boot_bin.h"
#include "dmg_boot_bin.h"
#include "tobu_gb.h"
#include "ucity_gbc.h"

#define FRAMES 600

static GB_gameboy_t gb;
static uint32_t pixels[256 * 224];
static unsigned samples;
static const uint8_t *boot_rom;
static size_t boot_rom_size;

static uint32_t rgb_encode(GB_gameboy_t *g, uint8_t r, uint8_t gg, uint8_t b)
{
	return (r << 24) | (gg << 16) | (b << 8) | 0xFF;
}

static void sample(GB_gameboy_t *g, GB_sample_t *s)
{
	samples++;
}

static void boot_rom_load(GB_gameboy_t *g, GB_boot_rom_t type)
{
	GB_load_boot_rom_from_buffer(g, boot_rom, boot_rom_size);
}

static void say(const char *fmt, ...)
{
	char buf[256];
	va_list ap;
	va_start(ap, fmt);
	vsnprintf(buf, sizeof buf, fmt, ap);
	va_end(ap);
	printf("%s", buf);
	fflush(stdout);
}

static void step(GB_gameboy_t *g)
{
	GB_run_frame(g);
}

static void rabench(const char *name, GB_model_t model, const uint8_t *boot, size_t boot_size,
                    const uint8_t *rom, size_t rom_size, unsigned n)
{
	boot_rom = boot;
	boot_rom_size = boot_size;
	GB_random_seed(0x5EED1234ABCDULL);
	GB_init(&gb, model);
	GB_set_boot_rom_load_callback(&gb, boot_rom_load);
	GB_load_boot_rom_from_buffer(&gb, boot, boot_size);
	GB_load_rom_from_buffer(&gb, rom, rom_size);
	GB_set_pixels_output(&gb, pixels);
	GB_set_rgb_encode_callback(&gb, rgb_encode);
	GB_set_sample_rate(&gb, 48000);
	GB_apu_set_sample_callback(&gb, sample);
	GB_reset(&gb);
	RunaheadRestart(true);
	samples = 0;

	u64 worst = 0, snap_us = 0;
	u64 start = gettime();
	for (unsigned f = 0; f < FRAMES; f++) {
		/* Tap Start and A to leave the title screens (as gcbench). */
		GB_set_key_state(&gb, GB_KEY_START, (f % 60) < 5);
		GB_set_key_state(&gb, GB_KEY_A, (f % 37) < 3);
		u64 t0 = gettime();
		GB_set_rendering_disabled(&gb, n && !gb.sgb);
		RunaheadRealFrame(&gb, step, n);
		GB_clear_battery_dirty(&gb); /* as EmuBatteryTick */
		if (RunaheadSpeculate(&gb, step, NULL))
			snap_us += RunaheadLastSnapshotUs();
		RunaheadDrawn(f, 1, 16742.7);
		u64 dt = gettime() - t0;
		if (dt > worst)
			worst = dt;
	}
	u64 us = ticks_to_microsecs(gettime() - start);
	double fps = FRAMES * 1e6 / (double)us;
	say("%-22s runahead %u: %6.1f fps (%5.1f%% of 59.73), snapshot %4.0f us, worst frame %llu us, smp %u\n",
	    name, n, fps, fps / 59.7275 * 100.0, n ? (double)snap_us / FRAMES : 0.0,
	    (unsigned long long)ticks_to_microsecs(worst), samples);

	if (n == 0) {
		enum { REPS = 200 };
		size_t size = GB_get_save_state_size(&gb);
		uint8_t *buf = malloc(size);
		u64 tf = gettime();
		for (int i = 0; i < REPS; i++) {
			RunaheadRestart(false); /* the cartridge RAM is copied too */
			RunaheadSnapshot(&gb);
		}
		u64 t0 = gettime();
		for (int i = 0; i < REPS; i++)
			RunaheadSnapshot(&gb);
		u64 t1 = gettime();
		for (int i = 0; i < REPS; i++)
			GB_save_state_to_buffer(&gb, buf);
		u64 t2 = gettime();
		for (int i = 0; i < REPS; i++)
			GB_load_state_from_buffer(&gb, buf, size);
		u64 t3 = gettime();
		say("%-22s snapshot %.0f us (%.0f with cartridge RAM); save state %.0f us + load state %.0f us (%u bytes)\n",
		    name, ticks_to_microsecs(t1 - t0) / (double)REPS, ticks_to_microsecs(t0 - tf) / (double)REPS,
		    ticks_to_microsecs(t2 - t1) / (double)REPS, ticks_to_microsecs(t3 - t2) / (double)REPS,
		    (unsigned)size);
		free(buf);
	}
	GB_free(&gb);
	RunaheadFree();
}

int main(int argc, char **argv)
{
	VIDEO_Init();
	GXRModeObj *rmode = VIDEO_GetPreferredMode(NULL);
	void *xfb = MEM_K0_TO_K1(SYS_AllocateFramebuffer(rmode));
	console_init(xfb, 20, 20, rmode->fbWidth, rmode->xfbHeight, rmode->fbWidth * VI_DISPLAY_PIX_SZ);
	VIDEO_Configure(rmode);
	VIDEO_SetNextFramebuffer(xfb);
	VIDEO_SetBlack(false);
	VIDEO_Flush();
	VIDEO_WaitVSync();
	CON_EnableGecko(EXI_CHANNEL_1, false);

	say("SameBoy GC run-ahead benchmark, %d frames per run\n", FRAMES);
	say("SPEEDTEST-BEGIN\n");
	for (unsigned n = 0; n <= RUNAHEAD_MAX; n++)
		rabench("uCity (CGB model)", GB_MODEL_CGB_E, cgb_boot_bin, cgb_boot_bin_size, ucity_gbc, ucity_gbc_size, n);
	for (unsigned n = 0; n <= RUNAHEAD_MAX; n++)
		rabench("Tobu (DMG model)", GB_MODEL_DMG_B, dmg_boot_bin, dmg_boot_bin_size, tobu_gb, tobu_gb_size, n);
	say("SPEEDTEST-END\n");

	while (1)
		VIDEO_WaitVSync();
	return 0;
}
