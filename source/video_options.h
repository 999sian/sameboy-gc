/* SPDX-License-Identifier: WTFPL */
/*
 * SameBoy GC: the GBI picture extras' settings (interpolation, colour
 * profile, strobe, picture geometry, on-screen display) and how they reach
 * the frontend.
 *
 * Copyright (c) 2026 SameBoy GC contributors.
 */

#ifndef SBGC_VIDEO_OPTIONS_H
#define SBGC_VIDEO_OPTIONS_H

#include <stdbool.h>

#define VIDEO_INTENT_COUNT   4
#define VIDEO_OFFSET_X_COUNT 33 /* -32 to +32 VI pixels in steps of 2 */
#define VIDEO_OFFSET_Y_COUNT 33 /* -16 to +16 lines */
#define VIDEO_OFFSET_X_ZERO  16
#define VIDEO_OFFSET_Y_ZERO  16
#define VIDEO_SCALED_COUNT   6  /* auto, 1x to 5x */
#define VIDEO_CROP_COUNT     5

/* settings.ini values and menu names for settings.c's option table. */
extern const char *const video_intent_tokens[], *const video_intent_names[];
extern const char *const video_offset_x_tokens[], *const video_offset_x_names[];
extern const char *const video_offset_y_tokens[], *const video_offset_y_names[];
extern const char *const video_scaled_tokens[], *const video_scaled_names[];
extern const char *const video_crop_tokens[], *const video_crop_names[];
extern const char *const video_osd_tokens[], *const video_osd_names[];

/* For the menu: strobe needs a 120 Hz mode; the intent only matters with
 * a colour profile. */
bool VideoOptionStrobeAvailable(void);
bool VideoOptionIntentAvailable(void);

/* Sets the frontend state from the settings. Returns true if the GX surfaces
 * must be rebuilt (FrontendFreeSource + FrontendAllocSource), after which
 * VideoOptionsCommit must be called. The rest takes effect at once. */
bool VideoOptionsApply(void);
void VideoOptionsCommit(void);

/* The output colour space (colour.h) for the current pixels (the
 * emulator's or the Game Boy Player's); true if the GX surfaces must be
 * rebuilt, as for VideoOptionsApply. */
bool VideoOptionsColourSetup(void);

/* The settings that take effect at once (buffering, copy filter, polling,
 * input viewer, frame counter); VideoOptionsApply does these too. */
void VideoOptionsApplyLive(void);

/* SameBoy's colour correction for the setting: off while a colour profile
 * (which models the LCD itself) is chosen. */
int VideoOptionsColorCorrection(int setting);

#endif /* SBGC_VIDEO_OPTIONS_H */
