/* SPDX-License-Identifier: WTFPL */
/*
 * SameBoy GC: user settings and the settings.ini file.
 *
 * The file is plain "key = value" lines in apps/sameboy-gc/ on the boot device.
 * Unknown keys and values are ignored, so older and newer versions can share
 * a file.
 *
 * Copyright (c) 2026 SameBoy GC contributors.
 */

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <Core/gb.h>

#include "settings.h"
#include "gbp_mode.h"
#include "state.h"
#include "storage.h"
#include "video_options.h"

/* Build-time defaults for the video mode (for testing without a
 * settings.ini), e.g. EXTRA_CFLAGS="-DSBGC_SCAN_MODE=SCAN_240P". */
#ifndef SBGC_SCAN_MODE
#define SBGC_SCAN_MODE SCAN_AUTO
#endif
#ifndef SBGC_VI_TIMING
#define SBGC_VI_TIMING TIMING_AUTO
#endif
#ifndef SBGC_CLOCK2X
#define SBGC_CLOCK2X SWITCH_AUTO
#endif
#ifndef SBGC_SIZE2X
#define SBGC_SIZE2X SWITCH_AUTO
#endif
/* Rewind length (index into the rewind lengths: 0 off, 3 = 30 s). */
#ifndef SBGC_REWIND
#define SBGC_REWIND 3
#endif
/* And for run-ahead (frames, 0 = off). */
#ifndef SBGC_RUN_AHEAD
#define SBGC_RUN_AHEAD 0
#endif

settings_t settings = {
	.scan_mode        = SBGC_SCAN_MODE,
	.video_timing     = SBGC_VI_TIMING,
	.clock2x          = SBGC_CLOCK2X,
	.size2x           = SBGC_SIZE2X,
	.filter           = FILTER_NONE,
	.scaler           = SCALER_AREA,
	.dither           = DITHER_THRESHOLD,
	.aspect           = ASPECT_AUTO,
	.screen_mode      = SM_DEFAULT,
	.model            = MODEL_AUTO,
	.sgb_cgb          = SGB_CGB_PREFER_CGB,
	.border           = BORDER_SGB,
	.color_correction = GB_COLOR_CORRECTION_MODERN_BALANCED,
	.palette          = PALETTE_GREY,
	.rumble           = 1,
	/* Batch 1 parity features: desktop SameBoy's defaults. */
	.cgb_revision      = CGB_REV_E,
	.agb_revision      = AGB_REV_AGB,
	.rtc_mode          = GB_RTC_MODE_SYNC_TO_HOST,
	.rewind            = SBGC_REWIND,
	.fast_forward      = 3,
	.ff_mode           = FF_MODE_HOLD,
	.ff_audio          = FF_AUDIO_MUTE,
	.slow_motion       = 0,
	.frame_blending    = BLEND_OFF,
	.light_temperature = 10,
	.highpass          = GB_HIGHPASS_ACCURATE,
	.interference      = 0,
	.turbo_rate        = 1,
	.bind = {
		[ACT_A] = BIND_A, [ACT_B] = BIND_B, [ACT_SELECT] = BIND_Z, [ACT_START] = BIND_START,
		[ACT_TURBO_A] = BIND_X, [ACT_TURBO_B] = BIND_Y,
		[ACT_FAST_FORWARD] = BIND_C_RIGHT, [ACT_REWIND] = BIND_C_LEFT,
		[ACT_SLOW_MOTION] = BIND_C_DOWN, [ACT_SCREENSHOT] = BIND_C_UP, [ACT_RECORD] = BIND_NONE,
	},
	.run_ahead        = SBGC_RUN_AHEAD,
	.offset_x         = VIDEO_OFFSET_X_ZERO,
	.offset_y         = VIDEO_OFFSET_Y_ZERO,
	/* The Standard profile's values (presets.c). */
	.profile          = PRESET_STANDARD,
	.video_buffers    = VBUF_DOUBLE,
	.vfilter          = VFILTER_AUTO,
	.poll             = POLL_1000,
	.chroma           = CHROMA_CENTER,
};

static settings_t saved;
static char dir[48];

int settings_active_scan_mode;
char settings_active_video[48];



/* Indexed by state.h's FILTER_*; NORMAL2X has no implementation in the frontend. */





static const char *const model_tokens[] = { "auto", "dmg", "mgb", "cgb", "agb", "sgb", "sgb2", "sgb-pal" };
static const char *const model_names[]  = {
	"Auto", "Game Boy (DMG)", "Game Boy Pocket", "Game Boy Color", "Game Boy Advance",
	"Super Game Boy", "Super Game Boy 2", "Super Game Boy (PAL)"
};

static const char *const sgb_cgb_tokens[] = { "cgb", "sgb" };
static const char *const sgb_cgb_names[]  = { "Game Boy Color", "Super Game Boy 2" };

/* Indexed by BORDER_*. */
static const char *const border_tokens[] = { "never", "sgb", "always" };
static const char *const border_names[]  = { "Never (crop)", "SGB only", "Always" };

static const char *const cc_tokens[] = {
	"off", "curves", "balanced", "boost-contrast", "reduce-contrast", "low-contrast", "accurate"
};
static const char *const cc_names[] = {
	"Off", "Correct curves", "Modern balanced", "Modern boost", "Reduce contrast", "Low contrast",
	"Modern accurate"
};

static const char *const palette_tokens[] = {
	"grey", "dmg", "mgb", "gbl",
	"canyon", "desert", "evening", "fog", "green-slate", "green-tea", "lavender",
	"magic-eggplant", "mystic-blue", "pink-pop", "radioactive-pea", "rose", "seaweed", "twilight",
	"custom"
};
static const char *const palette_names[]  = {
	"Greyscale", "DMG green", "Pocket", "Light",
	"Canyon", "Desert", "Evening", "Fog", "Green Slate", "Green Tea", "Lavender",
	"Magic Eggplant", "Mystic Blue", "Pink Pop", "Radioactive Pea", "Rose", "Seaweed", "Twilight",
	"Custom (settings.ini)"
};

static const char *const run_ahead_tokens[] = { "off", "1", "2", "3" };
static const char *const run_ahead_names[]  = { "Off", "1 frame", "2 frames", "3 frames" };

static const char *const onoff_tokens[] = { "off", "on" };
static const char *const onoff_names[]  = { "Off", "On" };

/* ---- Batch 1 parity features (source/features/) ---- */

static const char *const cgb_rev_tokens[] = { "cgb-0", "cgb-a", "cgb-b", "cgb-c", "cgb-d", "cgb-e" };
static const char *const cgb_rev_names[]  = { "CPU CGB 0", "CPU CGB A", "CPU CGB B", "CPU CGB C", "CPU CGB D", "CPU CGB E" };
static const char *const agb_rev_tokens[] = { "agb", "gbp" };
static const char *const agb_rev_names[]  = { "CPU AGB A (GBA)", "CPU AGB A (Player)" };
static const char *const rtc_tokens[] = { "sync", "accurate" };
static const char *const rtc_names[]  = { "Sync to console clock", "Accurate" };
static const char *const rewind_tokens[] = { "off", "10", "20", "30", "60" };
static const char *const rewind_names[]  = { "Off", "10 seconds", "20 seconds", "30 seconds", "1 minute" };
static const char *const ff_tokens[] = { "2", "3", "4", "max" };
static const char *const ff_names[]  = { "2x", "3x", "4x", "Unlimited" };
static const char *const ff_mode_tokens[] = { "hold", "toggle" };
static const char *const ff_mode_names[]  = { "Hold", "Toggle" };
static const char *const ff_audio_tokens[] = { "mute", "sped-up" };
static const char *const ff_audio_names[]  = { "Mute", "Sped up" };
static const char *const slow_tokens[] = { "0.5", "0.25" };
static const char *const slow_names[]  = { "0.5x", "0.25x" };
static const char *const blend_tokens[] = { "off", "simple", "accurate" };
static const char *const blend_names[]  = { "Off", "Simple", "Accurate" };
static const char *const temp_tokens[] = {
	"-10", "-9", "-8", "-7", "-6", "-5", "-4", "-3", "-2", "-1", "0",
	"1", "2", "3", "4", "5", "6", "7", "8", "9", "10"
};
static const char *const temp_names[] = {
	"-10 (cool)", "-9", "-8", "-7", "-6", "-5", "-4", "-3", "-2", "-1", "0 (neutral)",
	"+1", "+2", "+3", "+4", "+5", "+6", "+7", "+8", "+9", "+10 (warm)"
};
static const char *const highpass_tokens[] = { "off", "accurate", "remove-dc" };
static const char *const highpass_names[]  = { "Off (keep DC offset)", "Accurate", "Preserve waveform" };
static const char *const percent_tokens[] = {
	"0", "5", "10", "15", "20", "25", "30", "35", "40", "45", "50",
	"55", "60", "65", "70", "75", "80", "85", "90", "95", "100"
};
static const char *const percent_names[] = {
	"0%", "5%", "10%", "15%", "20%", "25%", "30%", "35%", "40%", "45%", "50%",
	"55%", "60%", "65%", "70%", "75%", "80%", "85%", "90%", "95%", "100%"
};
static const char *const turbo_rate_tokens[] = { "30", "15", "10", "7.5" };
static const char *const turbo_rate_names[]  = { "30 Hz", "15 Hz", "10 Hz", "7.5 Hz" };
static const char *const bind_tokens[] = {
	"none", "a", "b", "x", "y", "z", "start", "l", "r", "c-up", "c-down", "c-left", "c-right"
};
static const char *const bind_names[] = {
	"None", "A", "B", "X", "Y", "Z", "Start", "L", "R", "C up", "C down", "C left", "C right"
};

#define N(a) (int)(sizeof(a) / sizeof((a)[0]))

static const char *watch_name(void)
{
	return settings.cart_watch && GBPModeCartUnsteady() ? "On (signal unsteady)" : onoff_names[settings.cart_watch];
}

static bool chroma_available(void)
{
	return settings.colour_output == COUT_CPU || !TABLE_CSPACE_GX(settings.colourspace);
}

const option_t settings_options[] = {
	{ "profile",          "Profile",          "Profiles",   &settings.profile,          PRESET_PROFILE_COUNT,  preset_profile_tokens, preset_profile_names, APPLY_SOURCE, NULL, PresetsProfileValueName },
	{ "display",          "Display preset",   "Profiles",   &settings.display,          PRESET_DISPLAY_COUNT,  preset_display_tokens, preset_display_names, APPLY_SOURCE, NULL, PresetsDisplayValueName },
	{ "scan_mode",        "Scan mode",        "Video",     &settings.scan_mode,        SCAN_COUNT,       display_scan_tokens, display_scan_names,    APPLY_RESTART },
	{ "video_timing",     "Refresh rate",     "Video",     &settings.video_timing,     TIMING_COUNT,     display_timing_tokens, display_timing_names,  APPLY_RESTART },
	{ "clock2x",          "54 MHz clock",     "Video",     &settings.clock2x,          SWITCH_COUNT,     display_switch_tokens, display_switch_names,  APPLY_RESTART },
	{ "size2x",           "Double width",     "Video",     &settings.size2x,           SWITCH_COUNT,     display_switch_tokens, display_switch_names,  APPLY_RESTART },
	{ "aspect",           "Aspect ratio",     "Picture",     &settings.aspect,           ASPECT_COUNT,     display_aspect_tokens, display_aspect_names,  APPLY_RESTART },
	{ "screen",           "Screen size",      "Picture",     &settings.screen_mode,      DISPLAY_SCREEN_COUNT, display_screen_tokens, display_screen_names,  APPLY_SOURCE },
	{ "filter",           "Filter",           "Picture",     &settings.filter,           DISPLAY_FILTER_COUNT, display_filter_tokens, display_filter_names,  APPLY_SOURCE },
	{ "scaler",           "Scaler",           "Picture",     &settings.scaler,           DISPLAY_SCALER_COUNT, display_scaler_tokens, display_scaler_names,  APPLY_SOURCE },
	{ "dither",           "Dither",           "Picture",     &settings.dither,           DISPLAY_DITHER_COUNT, display_dither_tokens, display_dither_names,  APPLY_LIVE },
	/* GBI picture extras (video_options.c) */
	{ "interpolation",    "Frame interpolation", "Picture",  &settings.interpolation,    TABLE_INTERP_COUNT,    table_interp_tokens,   table_interp_names,   APPLY_SOURCE },
	{ "blend",            "Blend (LCD trail)","Picture",     &settings.blend,            IIR_COUNT,             table_blend_tokens,    table_blend_names,    APPLY_SOURCE },
	{ "colour_profile",   "Colour profile",   "Picture",     &settings.colour_profile,   TABLE_PROFILE_COUNT,   table_profile_tokens,  table_profile_names,  APPLY_SOURCE },
	{ "profile_intent",   "Profile intent",   "Picture",     &settings.profile_intent,   VIDEO_INTENT_COUNT,    video_intent_tokens,   video_intent_names,   APPLY_SOURCE, VideoOptionIntentAvailable },
	{ "strobe",           "Strobe (BFI)",     "Picture",     &settings.strobe,           N(onoff_tokens),       onoff_tokens,          onoff_names,          APPLY_LIVE, VideoOptionStrobeAvailable },
	{ "offset_x",         "Picture offset X", "Picture",     &settings.offset_x,         VIDEO_OFFSET_X_COUNT,  video_offset_x_tokens, video_offset_x_names, APPLY_LIVE },
	{ "offset_y",         "Picture offset Y", "Picture",     &settings.offset_y,         VIDEO_OFFSET_Y_COUNT,  video_offset_y_tokens, video_offset_y_names, APPLY_LIVE },
	{ "scaled_size",      "Scaled size",      "Picture",     &settings.scaled_size,      VIDEO_SCALED_COUNT,    video_scaled_tokens,   video_scaled_names,   APPLY_LIVE },
	{ "cropped_size",     "Cropped size",     "Picture",     &settings.cropped_size,     VIDEO_CROP_COUNT,      video_crop_tokens,     video_crop_names,     APPLY_LIVE },
	{ "picture_border",   "Picture border",   "Picture",     &settings.picture_border,   N(onoff_tokens),       onoff_tokens,          onoff_names,          APPLY_LIVE },
	{ "video_buffers",    "Video buffering",  "Video",     &settings.video_buffers,    VBUF_COUNT,            table_buffers_tokens,  table_buffers_names,  APPLY_LIVE },
	{ "vfilter",          "Copy filter",      "Video",     &settings.vfilter,          VFILTER_COUNT,         table_vfilter_tokens,  table_vfilter_names,  APPLY_LIVE },
	{ "colourspace",      "Colour space",     "Video",     &settings.colourspace,      CSPACE_COUNT,          table_colourspace_tokens, table_colourspace_names, APPLY_SOURCE },
	{ "colour_output",    "Picture writer",   "Video",     &settings.colour_output,    COUT_COUNT,            table_colour_output_tokens, table_colour_output_names, APPLY_SOURCE },
	{ "chroma_location",  "Chroma siting",    "Video",     &settings.chroma,           CHROMA_COUNT,          table_chroma_tokens,   table_chroma_names,   APPLY_SOURCE, chroma_available },
	{ "osd",              "On-screen display","Picture",     &settings.osd,              OSD_COUNT,             video_osd_tokens,      video_osd_names,      APPLY_LIVE },
	{ "input_viewer",     "Input viewer",     "Picture",     &settings.input_viewer,     VIEWER_COUNT,          table_viewer_tokens,   table_viewer_names,   APPLY_LIVE },
	{ "frame_counter",    "Frame counter",    "Picture",     &settings.frame_counter,    2,                     table_onoff_tokens,    table_onoff_names,    APPLY_LIVE },
	{ "model",            "Model",            "Game Boy", &settings.model,            N(model_tokens),   model_tokens,   model_names,   APPLY_RESET },
	{ "auto_sgb_cgb",     "Auto: SGB+CGB on", "Game Boy", &settings.sgb_cgb,          N(sgb_cgb_tokens), sgb_cgb_tokens, sgb_cgb_names, APPLY_RESET },
	{ "border",           "Border",           "Game Boy", &settings.border,           N(border_tokens),  border_tokens,  border_names,  APPLY_SOURCE },
	{ "color_correction", "Colour correction","Game Boy", &settings.color_correction, N(cc_tokens),      cc_tokens,      cc_names,      APPLY_LIVE },
	{ "dmg_palette",      "DMG palette",      "Game Boy", &settings.palette,          N(palette_tokens), palette_tokens, palette_names, APPLY_LIVE },
	/* Batch 1 parity features (source/features/). */
	{ "cgb_revision",     "GBC revision",     "Game Boy", &settings.cgb_revision,     N(cgb_rev_tokens), cgb_rev_tokens, cgb_rev_names, APPLY_RESET },
	{ "agb_revision",     "GBA revision",     "Game Boy", &settings.agb_revision,     N(agb_rev_tokens), agb_rev_tokens, agb_rev_names, APPLY_RESET },
	{ "rtc_mode",         "Real-time clock",  "Game Boy", &settings.rtc_mode,         N(rtc_tokens),     rtc_tokens,     rtc_names,     APPLY_LIVE },
	{ "light_temperature","Light temperature","Game Boy", &settings.light_temperature,N(temp_tokens),    temp_tokens,    temp_names,    APPLY_LIVE },
	{ "frame_blending",   "Frame blending",   "Game Boy", &settings.frame_blending,   N(blend_tokens),   blend_tokens,   blend_names,   APPLY_LIVE },
	{ "rewind",           "Rewind length",    "Game Boy", &settings.rewind,           N(rewind_tokens),  rewind_tokens,  rewind_names,  APPLY_LIVE },
	{ "fast_forward",     "Fast-forward speed", "Game Boy", &settings.fast_forward,   N(ff_tokens),      ff_tokens,      ff_names,      APPLY_LIVE },
	{ "fast_forward_mode","Fast-forward button", "Game Boy", &settings.ff_mode,       N(ff_mode_tokens), ff_mode_tokens, ff_mode_names, APPLY_LIVE },
	{ "fast_forward_audio","Fast-forward sound", "Game Boy", &settings.ff_audio,      N(ff_audio_tokens),ff_audio_tokens,ff_audio_names,APPLY_LIVE },
	{ "slow_motion",      "Slow motion",      "Game Boy", &settings.slow_motion,      N(slow_tokens),    slow_tokens,    slow_names,    APPLY_LIVE },
	{ "rumble",           "Rumble",           "Controls",     &settings.rumble,           N(onoff_tokens),   onoff_tokens,   onoff_names,   APPLY_LIVE },
	{ "run_ahead",        "Run-ahead",        "Controls",     &settings.run_ahead,        N(run_ahead_tokens), run_ahead_tokens, run_ahead_names, APPLY_LIVE },
	{ "socd",             "Opposite directions", "Controls",  &settings.socd,             SOCD_COUNT,            table_socd_tokens,     table_socd_names,     APPLY_LIVE },
	{ "poll",             "Controller polling", "Controls",   &settings.poll,             POLL_COUNT,            table_poll_tokens,     table_poll_names,     APPLY_LIVE },
	{ "reset_hold",       "Reset hold",       "Controls",     &settings.reset_hold,       RHOLD_COUNT,           table_reset_hold_tokens, table_reset_hold_names, APPLY_LIVE },
	{ "cart_watch",       "Cartridge watch",  "Controls",     &settings.cart_watch,       N(onoff_tokens),       onoff_tokens,          onoff_names,          APPLY_LIVE, GBPModeAvailable, watch_name },
	/* Batch 1 parity features (source/features/). */
	{ "map_a",            "Game Boy A",       "Controls",     &settings.bind[ACT_A],      N(bind_tokens),    bind_tokens,    bind_names,    APPLY_LIVE },
	{ "map_b",            "Game Boy B",       "Controls",     &settings.bind[ACT_B],      N(bind_tokens),    bind_tokens,    bind_names,    APPLY_LIVE },
	{ "map_select",       "Select",           "Controls",     &settings.bind[ACT_SELECT], N(bind_tokens),    bind_tokens,    bind_names,    APPLY_LIVE },
	{ "map_start",        "Start",            "Controls",     &settings.bind[ACT_START],  N(bind_tokens),    bind_tokens,    bind_names,    APPLY_LIVE },
	{ "map_turbo_a",      "Turbo A",          "Controls",     &settings.bind[ACT_TURBO_A],N(bind_tokens),    bind_tokens,    bind_names,    APPLY_LIVE },
	{ "map_turbo_b",      "Turbo B",          "Controls",     &settings.bind[ACT_TURBO_B],N(bind_tokens),    bind_tokens,    bind_names,    APPLY_LIVE },
	{ "turbo_rate",       "Turbo rate",       "Controls",     &settings.turbo_rate,       N(turbo_rate_tokens), turbo_rate_tokens, turbo_rate_names, APPLY_LIVE },
	{ "map_fast_forward", "Fast-forward", "Controls", &settings.bind[ACT_FAST_FORWARD], N(bind_tokens), bind_tokens,  bind_names,    APPLY_LIVE },
	{ "map_rewind",       "Rewind (hold)",    "Controls",     &settings.bind[ACT_REWIND], N(bind_tokens),    bind_tokens,    bind_names,    APPLY_LIVE },
	{ "map_slow_motion",  "Slow motion (hold)", "Controls",  &settings.bind[ACT_SLOW_MOTION], N(bind_tokens), bind_tokens,   bind_names,    APPLY_LIVE },
	{ "map_screenshot",   "Screenshot",       "Controls",     &settings.bind[ACT_SCREENSHOT], N(bind_tokens), bind_tokens,   bind_names,    APPLY_LIVE },
	{ "map_record",       "Audio recording",  "Controls",     &settings.bind[ACT_RECORD], N(bind_tokens),    bind_tokens,    bind_names,    APPLY_LIVE },
	{ "highpass_filter",  "High-pass filter", "Sound",     &settings.highpass,         N(highpass_tokens),highpass_tokens,highpass_names,APPLY_LIVE },
	{ "interference",     "Interference",     "Sound",     &settings.interference,     N(percent_tokens), percent_tokens, percent_names, APPLY_LIVE },
	{ "audio_buffer",     "Sound buffer",     "Sound",     &settings.audio_buffer,     AUDIOBUF_COUNT,    table_audio_buffer_tokens, table_audio_buffer_names, APPLY_LIVE },
};

const unsigned settings_option_count = N(settings_options);

const char *SettingsDir(void)
{
	if (!dir[0]) {
		const char *root = StorageBootRoot();
		if (!root)
			return NULL;
		snprintf(dir, sizeof dir, "%s" SBGC_DATA_DIR, root);
	}
	return dir;
}

static void parse_line(char *line)
{
	char *key, *value;
	if (!OptionsSplit(line, &key, &value))
		return;

	if (!strcmp(key, "gbp_lcd")) {
		settings.gbp_lcd = !strcmp(value, "on");
		return;
	}
	if (!strcmp(key, "last_dir")) {
		snprintf(settings.last_dir, sizeof settings.last_dir, "%s", value);
		return;
	}
	if (!strcmp(key, "last_file")) {
		snprintf(settings.last_file, sizeof settings.last_file, "%s", value);
		return;
	}
	if (!strcmp(key, "custom_palette")) {
		snprintf(settings.custom_palette, sizeof settings.custom_palette, "%s", value);
		return;
	}

	/* A "profile" or "display" line sets its bundle; the lines after it
	 * (the rest of the file) win. */
	PresetsSet(key, value);
}

void SettingsLoad(void)
{
	char path[64];
	const char *d = SettingsDir();

	PresetsInit(settings_options, settings_option_count, PRESET_HOST_EMU, &settings.profile, &settings.display);

	if (d) {
		snprintf(path, sizeof path, "%ssettings.ini", d);

		size_t size;
		StorageRecover(path);
		char *text = (char *)StorageReadFile(path, &size, 64 * 1024);
		if (text) {
			char *buf = realloc(text, size + 1);
			if (buf) {
				buf[size] = '\0';
				for (char *line = strtok(buf, "\r\n"); line; line = strtok(NULL, "\r\n"))
					parse_line(line);
				free(buf);
			} else
				free(text);
		}
	}
#ifdef SBGC_TEST_SETTINGS
	/* Test builds: settings.ini lines, comma-separated, after the file's
	 * (EXTRA_CFLAGS='-DSBGC_TEST_SETTINGS=\"profile=speedrun,osd=fps\"'). */
	{
		char lines[] = SBGC_TEST_SETTINGS, *save, *line;
		for (line = strtok_r(lines, ",", &save); line; line = strtok_r(NULL, ",", &save))
			parse_line(line);
	}
#endif
	/* A file from before profiles, or one whose settings since match
	 * another bundle. */
	PresetsRefresh();

	saved = settings;
}

bool SettingsSave(void)
{
	if (!memcmp(&saved, &settings, sizeof settings))
		return true;

	const char *d = SettingsDir();
	if (!d)
		return false;

	char path[64];
	snprintf(path, sizeof path, "%ssettings.ini", d);

	char text[5120];
	int n = snprintf(text, sizeof text, "# SameBoy GC settings\ngbp_lcd = %s\n", settings.gbp_lcd ? "on" : "off");
	n += OptionsFormat(settings_options, settings_option_count, text + n, sizeof text - n);
	if (n < (int)sizeof text)
		n += snprintf(text + n, sizeof text - n, "custom_palette = %s\nlast_dir = %s\nlast_file = %s\n",
			settings.custom_palette, settings.last_dir, settings.last_file);
	if (n >= (int)sizeof text)
		return false;

	StorageMakeParents(path);
	if (!StorageReplace(path, text, n))
		return false;

	saved = settings;
	return true;
}
