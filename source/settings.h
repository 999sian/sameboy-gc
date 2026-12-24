/* SPDX-License-Identifier: WTFPL */
/*
 * Copyright (c) 2026 SameBoy GC contributors.
 */

#ifndef SBGC_SETTINGS_H
#define SBGC_SETTINGS_H

#include <stdbool.h>
#include <stdint.h>

/* libgcfrontend: SCAN_*, TIMING_*, SWITCH_*, ASPECT_* (display.h), OSD_*
 * (osd.h) and option_t (options.h). */
#include "display.h"
#include "options.h"
#include "osd.h"
/* libgcfrontend: INTERP_* and the Speedrun / High-Fidelity settings'
 * values (tables.h), profiles and display presets (presets.h). */
#include "presets.h"
#include "tables.h"
enum {
	MODEL_AUTO, MODEL_DMG, MODEL_MGB, MODEL_CGB, MODEL_AGB, MODEL_SGB, MODEL_SGB2, MODEL_SGB_PAL, MODEL_COUNT
};
/* What Auto runs a game that is both Super Game Boy-enhanced and CGB-capable on. */
enum { SGB_CGB_PREFER_CGB, SGB_CGB_PREFER_SGB, SGB_CGB_COUNT };
/* The 256x224 border around the picture: never (the 160x144 game alone), on
 * Super Game Boy models only, or always (SameBoy then draws one for DMG and
 * CGB games too, borrowing an SGB game's own border). */
enum { BORDER_NEVER, BORDER_SGB, BORDER_ALWAYS, BORDER_COUNT };
/* Greyscale, DMG, MGB and GBL are SameBoy's built-in palettes; then the 14
 * themes SameBoy ships (feat_palette.c), then the user's own. */
enum { PALETTE_GREY, PALETTE_DMG, PALETTE_MGB, PALETTE_GBL, PALETTE_THEMES,
       PALETTE_CUSTOM = PALETTE_THEMES + 14, PALETTE_COUNT };

/* Batch 1 parity features (source/features/). */
enum { CGB_REV_0, CGB_REV_A, CGB_REV_B, CGB_REV_C, CGB_REV_D, CGB_REV_E, CGB_REV_COUNT };
enum { AGB_REV_AGB, AGB_REV_GBP, AGB_REV_COUNT };
enum { FF_MODE_HOLD, FF_MODE_TOGGLE, FF_MODE_COUNT };
enum { FF_AUDIO_MUTE, FF_AUDIO_SPED_UP, FF_AUDIO_COUNT };
enum { SLOW_HALF, SLOW_QUARTER, SLOW_COUNT };
enum { BLEND_OFF, BLEND_SIMPLE, BLEND_ACCURATE, BLEND_COUNT }; /* = GB_frame_blending_mode_t */
/* Pad inputs a Game Boy button or a hotkey can be mapped to. */
enum {
	BIND_NONE, BIND_A, BIND_B, BIND_X, BIND_Y, BIND_Z, BIND_START, BIND_L, BIND_R,
	BIND_C_UP, BIND_C_DOWN, BIND_C_LEFT, BIND_C_RIGHT, BIND_COUNT
};
enum {
	ACT_A, ACT_B, ACT_SELECT, ACT_START, ACT_TURBO_A, ACT_TURBO_B, ACT_FAST_FORWARD,
	ACT_REWIND, ACT_SLOW_MOTION, ACT_SCREENSHOT, ACT_RECORD, ACT_COUNT
};

typedef struct {
	/* Profiles (presets.h): which bundle was chosen; the menu shows
	 * "Custom" once a setting differs from it. */
	int profile;          /* PRESET_STANDARD, PRESET_SPEEDRUN, PRESET_HIFI */
	int display;          /* index into preset_displays, 0 none */
	int scan_mode;
	int video_timing;     /* TIMING_* */
	int clock2x;          /* SWITCH_*: 54 MHz VI clock */
	int size2x;           /* SWITCH_*: twice the samples per line */
	int filter;           /* state.h FILTER_* (subset, see settings.c) */
	int scaler;           /* SCALER_* */
	int dither;           /* DITHER_* */
	int aspect;
	int screen_mode;      /* SM_* */
	int model;
	int sgb_cgb;          /* SGB_CGB_*: Auto's choice for SGB + CGB games */
	int border;           /* BORDER_* */
	int color_correction; /* GB_color_correction_mode_t */
	int palette;
	int rumble;           /* 0 off, 1 on */
	int run_ahead;        /* frames, 0 (off) to RUNAHEAD_MAX */
	/* Batch 1 parity features (source/features/). */
	int cgb_revision;     /* CGB_REV_* */
	int agb_revision;     /* AGB_REV_* */
	int rtc_mode;         /* GB_rtc_mode_t */
	int rewind;           /* index into feat_rewind.c's lengths; 0 off */
	int fast_forward;     /* speed: 2x, 3x, 4x, as fast as possible */
	int ff_mode;          /* FF_MODE_* */
	int ff_audio;         /* FF_AUDIO_* */
	int slow_motion;      /* SLOW_* */
	int frame_blending;   /* BLEND_* */
	int light_temperature;/* 0..20, 10 neutral */
	int highpass;         /* GB_highpass_mode_t */
	int interference;     /* 0..20, x5 % */
	int turbo_rate;       /* 0: 30 Hz, 1: 15 Hz, 2: 10 Hz, 3: 7.5 Hz */
	int bind[ACT_COUNT];  /* BIND_* per ACT_* */
	char custom_palette[96]; /* "RRGGBB RRGGBB RRGGBB RRGGBB [RRGGBB]" or a .sbp name */
	/* GBI picture extras (video_options.c) */
	int interpolation;    /* INTERP_* */
	int gbp_lcd; /* choose the LCD profile from the hardware mode */
	int colour_profile;   /* profile.h COLOUR_PROFILE_* */
	int profile_intent;   /* state.h INTENT_* */
	int strobe;           /* 0 off, 1 on (120 Hz modes only) */
	int offset_x;         /* index into the offset tokens; OFFSET_X_ZERO is none */
	int offset_y;
	int scaled_size;      /* 0 screen mode, else lines per Game Boy pixel */
	int cropped_size;     /* CROP_* */
	int picture_border;   /* 0 off, 1 on (GBI's --format=border) */
	int osd;              /* OSD_* */
	/* Speedrun and High-Fidelity options (tables.h, gbi-notes/10). */
	int video_buffers;    /* VBUF_* */
	int vfilter;          /* VFILTER_* */
	int blend;            /* IIR_*: one-pole blend of each picture over the last */
	int poll;             /* POLL_* */
	int socd;             /* SOCD_* */
	int audio_buffer;     /* AUDIOBUF_* */
	int reset_hold;       /* RHOLD_* */
	int cart_watch;       /* 0 off, 1 on: taking the cartridge out of the Game Boy Player cuts its power */
	int input_viewer;     /* VIEWER_* */
	int frame_counter;    /* 0 off, 1 on */
	int colourspace;      /* CSPACE_* */
	int chroma;           /* CHROMA_* */
	int colour_output;    /* COUT_* */
	char last_dir[1024];
	char last_file[256];
} settings_t;

extern settings_t settings;
/* The scan mode actually in use (480p and 960i fall back to 480i without a
 * component cable, and holding B at power-on forces 480i), and a short
 * description of the whole video mode ("240p Game Boy 59.73 Hz"). */
extern int settings_active_scan_mode;
extern char settings_active_video[48];

/* How a change takes effect. */
enum {
	APPLY_LIVE,     /* at once */
	APPLY_SOURCE,   /* at once; the GX surfaces are rebuilt */
	APPLY_RESET,    /* on the next game reset or load */
	APPLY_RESTART,  /* on the next launch of SameBoy GC */
};


extern const option_t settings_options[];
extern const unsigned settings_option_count;

/* Reads <boot device>:/apps/sameboy-gc/settings.ini, if any. */
void SettingsLoad(void);
/* Writes it if anything changed since the last load/save. */
bool SettingsSave(void);
/* The settings directory ("carda:/apps/sameboy-gc/"), or NULL without storage. */
const char *SettingsDir(void);


#endif /* SBGC_SETTINGS_H */
