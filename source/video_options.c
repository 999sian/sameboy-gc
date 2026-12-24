/* SPDX-License-Identifier: WTFPL */
/*
 * SameBoy GC: the GBI picture extras' settings, and applying them.
 *
 *   interpolation   off / auto / on: time-weighted blending of Game Boy
 *                   frames across display refreshes (interp.c). Auto turns it
 *                   on when the display isn't at the Game Boy's 59.73 Hz.
 *   colour_profile  GBI's --profile (profile.c); profile_intent its
 *                   --profile-intent. A profile models the LCD itself, so it
 *                   replaces SameBoy's colour correction, which is then off.
 *   strobe          black frame insertion; only in 120 Hz (54 MHz) modes.
 *   offset_x/y      GBI's --format=offset: moves the picture on the TV.
 *   scaled_size     GBI's --format=scaled-size, as whole lines per pixel.
 *   cropped_size    GBI's --format=cropped-size: the visible window.
 *   border          GBI's --format=border: 1/16 of the height above and
 *                   below is kept clear.
 *   osd             the on-screen display (osd.c).
 *
 * And the Speedrun / High-Fidelity options shared with Open GameBoy Player
 * (libgcfrontend tables.h, gbi-notes/10):
 *
 *   blend           one-pole blend of each picture over the last (LCD trail).
 *   video_buffers   GBI's --delay-video: 0 copies into the buffer on show.
 *   vfilter         the EFB copy's vertical filter per line parity.
 *   poll            the controller polling rate.
 *   input_viewer, frame_counter   drawn into the picture.
 *   colourspace, chroma_location, colour_output   the output colour space;
 *                   the CPU writer (colour.c) is off unless chosen, as it
 *                   costs the emulator time and skips the GX picture path.
 *
 * (socd and reset_hold are gb_input.c's and main.c's; audio_buffer is
 * gb_audio.c's.)
 *
 * Copyright (c) 2026 SameBoy GC contributors.
 */

#include <math.h>
#include <gccore.h>
#include <Core/gb.h>

#include "emu.h"
#include "gbp_mode.h"
#include "interp.h"
#include "osd.h"
#include "settings.h"
#include "video_options.h"
#include "frontend.h"
#include "gx.h"
#include "profile.h"
#include "state.h"
#include "video.h"
#include "ui_draw.h"
#include "colour.h"
#include "tables.h"


const char *const video_intent_tokens[] = { "perceptual", "relative", "saturation", "absolute" };
const char *const video_intent_names[]  = { "Perceptual", "Relative", "Saturation", "Absolute" };

const char *const video_offset_x_tokens[] = {
	"-32", "-30", "-28", "-26", "-24", "-22", "-20", "-18", "-16", "-14", "-12", "-10", "-8",
	"-6", "-4", "-2", "0", "2", "4", "6", "8", "10", "12", "14", "16", "18", "20", "22", "24",
	"26", "28", "30", "32"
};
const char *const video_offset_x_names[] = {
	"-32", "-30", "-28", "-26", "-24", "-22", "-20", "-18", "-16", "-14", "-12", "-10", "-8",
	"-6", "-4", "-2", "0", "+2", "+4", "+6", "+8", "+10", "+12", "+14", "+16", "+18", "+20",
	"+22", "+24", "+26", "+28", "+30", "+32"
};
const char *const video_offset_y_tokens[] = {
	"-16", "-15", "-14", "-13", "-12", "-11", "-10", "-9", "-8", "-7", "-6", "-5", "-4", "-3",
	"-2", "-1", "0", "1", "2", "3", "4", "5", "6", "7", "8", "9", "10", "11", "12", "13", "14",
	"15", "16"
};
const char *const video_offset_y_names[] = {
	"-16", "-15", "-14", "-13", "-12", "-11", "-10", "-9", "-8", "-7", "-6", "-5", "-4", "-3",
	"-2", "-1", "0", "+1", "+2", "+3", "+4", "+5", "+6", "+7", "+8", "+9", "+10", "+11", "+12",
	"+13", "+14", "+15", "+16"
};

const char *const video_scaled_tokens[] = { "auto", "1x", "2x", "3x", "4x", "5x" };
const char *const video_scaled_names[]  = { "Screen size", "1x", "2x", "3x", "4x", "5x" };

/* Visible window in VI pixels x frame lines; "safe" is the 90% title-safe area. */
const char *const video_crop_tokens[] = { "full", "704x480", "640x480", "safe", "gb" };
const char *const video_crop_names[]  = { "Full", "704x480", "640x480", "Title-safe (90%)", "Game Boy screen" };

const char *const video_osd_tokens[] = { "off", "messages", "fps" };
const char *const video_osd_names[]  = { "Off", "Messages", "Messages + fps" };

_Static_assert(TABLE_PROFILE_COUNT == COLOUR_PROFILE_COUNT, "profile tables");

/* What VideoOptionsApply last set up, to see what changed. */
static bool applied;
static int applied_profile, applied_intent, applied_colourspace, applied_dither, applied_blend;

static bool strobe_possible(void)
{
	/* At least twice the Game Boy rate (the 119 Hz 54 MHz modes). */
	return VideoRefreshRate() >= 2. * EmuFrameRate() * .99;
}

bool VideoOptionStrobeAvailable(void)
{
	return strobe_possible();
}

bool VideoOptionIntentAvailable(void)
{
	return settings.colour_profile != COLOUR_PROFILE_OFF;
}

static bool want_interp(void)
{
	switch (settings.interpolation) {
		case INTERP_ON:
			return true;
		case INTERP_AUTO: {
			/* Frames per drawn frame: exactly 1 at the Game Boy's own rate. */
			double ratio = EmuFrameRate() * VideoRetracesPerDraw() / VideoRefreshRate();
			return fabs(ratio - 1.) > .001;
		}
		default:
			return false;
	}
}

static void apply_crop(void)
{
	/* Screen units per VI pixel (twice the pixels with size2x). */
	float ux = screen.w / (float)rmode.viWidth;
	unsigned wide = rmode.viWidth > 720 ? 2 : 1;

	state.crop.w = state.crop.h = 0;
	state.crop_src.w = state.crop_src.h = 0;

	switch (settings.cropped_size) {
		case 1:
			state.crop.w = 704 * wide * ux;
			break;
		case 2:
			state.crop.w = 640 * wide * ux;
			break;
		case 3:
			state.crop.w = screen.w * .9;
			state.crop.h = screen.h * .9;
			break;
		case 4:
			/* Hides an SGB border: only the 160x144 game screen shows. */
			state.crop_src.w = 160;
			state.crop_src.h = 144;
			break;
	}
}

bool VideoOptionsColourSetup(void)
{
	/* YCC709 changes the preview pass's colour matrix; the CPU writer
	 * needs its table, for SameBoy's pixels (red low) or the Game Boy
	 * Player's (red high). */
	return ColourSetup(settings.colourspace, settings.chroma, settings.colour_output == COUT_CPU,
		GBPModeActive());
}

bool VideoOptionsApply(void)
{
	bool rebuild = false;
	int profile = settings.colour_profile, intent = settings.profile_intent;
	if (GBPModeActive() && settings.gbp_lcd)
		profile = GBPModeGB() ? COLOUR_PROFILE_GBC : COLOUR_PROFILE_GBA;

	if (!applied || profile != applied_profile || intent != applied_intent ||
	    settings.colourspace != applied_colourspace) {
		if (ProfileSet(profile, intent, settings.colourspace) || !applied)
			rebuild = true;
		applied_profile = profile;
		applied_intent = intent;
		applied_colourspace = settings.colourspace;
	}

	/* The dither pattern texture is set up for one pattern, and the colour
	 * tables are 8-bit without dithering and 16-bit with it. */
	if (!applied || settings.dither != applied_dither) {
		if (applied && (settings.dither == DITHER_NONE) != (applied_dither == DITHER_NONE))
			rebuild = true;
		GXPrescaleAllocState();
		applied_dither = settings.dither;
	}

	if (VideoOptionsColourSetup())
		rebuild = true;

	bool interp = want_interp();
	int blend = TableBlendWeight(settings.blend);
	if (!applied || interp != InterpTiming() || blend != applied_blend) {
		InterpEnable(interp);
		InterpSetBlend(blend);
		applied_blend = blend;
		rebuild = true;
	}
	applied = true;

	FrontendSetStrobe(settings.strobe && strobe_possible());
	VideoSetPictureOffset((settings.offset_x - VIDEO_OFFSET_X_ZERO) * 2, settings.offset_y - VIDEO_OFFSET_Y_ZERO);

	state.scaled = settings.scaled_size;
	state.border = settings.picture_border;
	apply_crop();
	FrontendSetScreenMode(settings.screen_mode);

	OSDSetMode(settings.osd);
	VideoOptionsApplyLive();
	return rebuild;
}

void VideoOptionsApplyLive(void)
{
	VideoSetBuffering(settings.video_buffers);
	FrontendSetVFilter(settings.vfilter);
	FrontendSetPoll(settings.poll);
	OSDSetInputViewer(settings.input_viewer);
	OSDSetFrameCounter(settings.frame_counter);
}

void VideoOptionsCommit(void)
{
	/* The preview display lists may still be in use. */
	GX_DrawDone();
	ProfileCommit();
	/* The hybrid filter follows the output gamma. */
	FrontendSetVFilter(settings.vfilter);
	/* The menus' colours are linearised for the output gamma. */
	UIDrawInit();
}

int VideoOptionsColorCorrection(int setting)
{
	return settings.colour_profile != COLOUR_PROFILE_OFF ? GB_COLOR_CORRECTION_DISABLED : setting;
}
