/* SPDX-License-Identifier: WTFPL */
/*
 * SameBoy GC: the benchmark build (see bench.h).
 *
 * Copyright (c) 2026 SameBoy GC contributors.
 */

#include <stdarg.h>
#include <stdio.h>
#include <gccore.h>
#include <ogc/lwp_watchdog.h>
#include <ogc/usbgecko.h>
#include <Core/gb.h>

#include "bench.h"
#include "osd.h"
#include "features/features.h"
#include "interp.h"
#include "settings.h"
#include "state.h"
#include "video.h"

#define WARMUP_DRAWS  600
#define MEASURE_DRAWS 1800

extern unsigned bench_frames_run; /* emu.c, counted by OSDFrameRun's caller */

static unsigned draws;
static unsigned frames_at_start;
static uint64_t start;
static unsigned frame;

bool GeckoPresent(void); /* main.c */

static char result[80];

static void say(const char *fmt, ...)
{
	if (!GeckoPresent())
		return;
	char buf[200];
	va_list ap;
	va_start(ap, fmt);
	int n = vsnprintf(buf, sizeof buf, fmt, ap);
	va_end(ap);
	if (n > 0)
		usb_sendbuffer(EXI_CHANNEL_1, buf, n < (int)sizeof buf ? n : (int)sizeof buf - 1);
}

void BenchInit(void)
{
	/* Measure throughput, not the display rate. */
	state.draw_wait = false;
}

void BenchKeys(unsigned keys[GB_INPUT_PORTS])
{
	/* As the core benchmark: tap Start every second, A now and then. */
	unsigned f = frame++;
	for (unsigned i = 0; i < GB_INPUT_PORTS; i++)
		keys[i] = 0;
	if (f % 60 < 5)
		keys[0] |= GB_KEY_START_MASK;
	if (f % 37 < 3)
		keys[0] |= GB_KEY_A_MASK;
}

void BenchTick(void)
{
	draws++;
	/* Keep the last result on screen, for consoles without a USB Gecko. */
	if (result[0])
		OSDMessage("%s", result);
	if (draws == WARMUP_DRAWS) {
		char stats[160];
		FeaturesRewindStats(stats, sizeof stats); /* from here on */
		start = gettime();
		frames_at_start = bench_frames_run;
	} else if (draws == WARMUP_DRAWS + MEASURE_DRAWS) {
		double secs = ticks_to_microsecs(diff_ticks(start, gettime())) / 1e6;
		unsigned frames = bench_frames_run - frames_at_start;
		double fps = frames / secs;
		say("frontend %-28s %6.1f fps (%5.1f%% of 59.73), %.1f draws/s, interpolation %s\n",
			settings_active_video, fps, fps / 59.7275 * 100., MEASURE_DRAWS / secs,
			InterpActive() ? "on" : "off");
		char stats[160];
		FeaturesRewindStats(stats, sizeof stats);
		say("%s\n", stats);
		say("SPEEDTEST-END\n");
		snprintf(result, sizeof result, "BENCH %.1f fps (%.0f%%) interp %s", fps,
			fps / 59.7275 * 100., InterpActive() ? "on" : "off");
		/* Measure again, so a run shows a fresh result every 40 s or so. */
		draws = WARMUP_DRAWS - 1;
	}
}
