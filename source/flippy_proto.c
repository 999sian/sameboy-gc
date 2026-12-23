/* SPDX-License-Identifier: WTFPL */
/*
 * SameBoy GC: FlippyDrive file protocol encoding (see flippy_proto.h).
 *
 * Copyright (c) 2026 SameBoy GC contributors.
 */

#include <errno.h>
#include <string.h>

#include "flippy_proto.h"

/* filestat record layout */
#define ST_NAME   0
#define ST_TYPE   256
#define ST_FLAGS  257
#define ST_SIZE   258
#define ST_DATE   266
#define ST_TIME   270
#define ST_RESULT 274
#define ST_ATTR   278

static uint32_t rd32(const uint8_t *p)
{
	return p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24;
}

static uint64_t rd64(const uint8_t *p)
{
	return rd32(p) | (uint64_t)rd32(p + 4) << 32;
}

fp_drive_t fp_classify_drive(uint32_t rel_date)
{
	switch (rel_date) {
		case FP_DATE_FLIPPY:         return FP_DRIVE_FLIPPY;
		case FP_DATE_FLIPPY_BOOTING: return FP_DRIVE_FLIPPY_BOOTING;
		case FP_DATE_GC_LOADER:      return FP_DRIVE_GC_LOADER;
		default:                     return FP_DRIVE_OTHER;
	}
}

uint32_t fp_version(unsigned major, unsigned minor, unsigned build)
{
	return (major & 0xFF) << 24 | (minor & 0xFF) << 16 | (build & 0x7FFF) << 1;
}

uint32_t fp_version_from_inquiry(const uint8_t pad[24])
{
	/* pad[0..3] flags, [4] major, [5] minor, then a big-endian u16 holding
	 * a 15-bit build number above a "dirty build" bit. */
	unsigned build = (pad[6] << 8 | pad[7]) >> 1;
	return fp_version(pad[4], pad[5], build);
}

uint32_t fp_cmd_word(uint8_t sub, uint8_t handle, uint8_t handle2)
{
	return FP_CMD_IPC << 24 | (uint32_t)handle << 16 | (uint32_t)handle2 << 8 | (sub & 0x1F);
}

bool fp_encode_path(uint8_t out[FP_STAT_SIZE], const char *path, uint8_t type, uint8_t flags)
{
	memset(out, 0, FP_STAT_SIZE);
	size_t len = strlen(path);
	if (len >= FP_PATH_MAX)
		return false;
	memcpy(out + ST_NAME, path, len);
	out[ST_TYPE] = type;
	out[ST_FLAGS] = flags;
	return true;
}

void fp_decode_status(const uint8_t in[FP_STATUS_SIZE], fp_status_t *out)
{
	out->result = rd32(in);
	out->size = rd64(in + 4);
	out->handle = in[12];
	out->flags = in[13];
}

void fp_decode_stat(const uint8_t in[FP_STAT_SIZE], fp_stat_t *out)
{
	memcpy(out->name, in + ST_NAME, FP_PATH_MAX);
	out->name[FP_PATH_MAX - 1] = '\0';
	out->type = in[ST_TYPE];
	out->flags = in[ST_FLAGS];
	out->size = rd64(in + ST_SIZE);
	out->date = rd32(in + ST_DATE);
	out->time = rd32(in + ST_TIME);
	out->result = rd32(in + ST_RESULT);
	out->attributes = in[ST_ATTR];
}

bool fp_device_path(const char *path, char *out, size_t out_size)
{
	const char *colon = strchr(path, ':');
	const char *p = colon ? colon + 1 : path;
	size_t limit = out_size < FP_PATH_MAX ? out_size : FP_PATH_MAX;
	size_t n = 0;

	if (limit < 2)
		return false;
	out[n++] = '/';

	while (*p) {
		if (*p == '/') {
			p++;
			continue;
		}
		if (n > 1) {
			if (n + 1 >= limit)
				return false;
			out[n++] = '/';
		}
		while (*p && *p != '/') {
			if (n + 1 >= limit)
				return false;
			out[n++] = *p++;
		}
	}

	out[n] = '\0';
	return true;
}

int fp_errno(uint32_t result)
{
	switch (result) {
		case FP_OK:                  return 0;
		case FP_NO_FILE:
		case FP_NO_PATH:             return ENOENT;
		case FP_INVALID_NAME:        return EINVAL;
		case FP_DENIED:              return EACCES;
		case FP_EXIST:               return EEXIST;
		case FP_INVALID_OBJECT:      return EBADF;
		case FP_WRITE_PROTECTED:     return EROFS;
		case FP_INVALID_DRIVE:
		case FP_NOT_ENABLED:
		case FP_NO_FILESYSTEM:
		case FP_NOT_READY:           return ENODEV;
		case FP_TIMEOUT:             return ETIMEDOUT;
		case FP_LOCKED:              return EBUSY;
		case FP_NOT_ENOUGH_CORE:     return ENOMEM;
		case FP_TOO_MANY_OPEN_FILES: return EMFILE;
		case FP_INVALID_PARAMETER:   return EINVAL;
		default:                     return EIO;
	}
}

bool fp_skip_entry(const char *name)
{
	return !name[0] || !strcmp(name, ".") || !strcmp(name, "..") || !strcmp(name, "?");
}
