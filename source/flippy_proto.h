/* SPDX-License-Identifier: WTFPL */
/*
 * SameBoy GC: FlippyDrive file protocol, the parts that don't touch hardware.
 *
 * FlippyDrive (Team OffBroadway) answers custom DVD-interface commands that
 * open, read, write and list files on its microSD card. This header holds the
 * wire format: command words, the 32-byte status reply and the 288-byte
 * file-stat record. Multi-byte fields in those records are little-endian (the
 * drive is an RP2040). Everything here is plain C, so it builds on the host
 * for tests/flippy_proto_test.c.
 *
 * Written from the protocol facts listed in docs/flippydrive.md; no code was
 * taken from other implementations.
 *
 * Copyright (c) 2026 SameBoy GC contributors.
 */

#ifndef SBGC_FLIPPY_PROTO_H
#define SBGC_FLIPPY_PROTO_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* DVD Inquiry release dates that identify the drive. */
#define FP_DATE_FLIPPY         0x20220426u /* FlippyDrive firmware running */
#define FP_DATE_FLIPPY_BOOTING 0x20220420u /* FlippyDrive still in its boot stage */
#define FP_DATE_GC_LOADER      0x20196c64u

/* DI command 0xB5 sub-commands (low 5 bits of the first command word). */
#define FP_CMD_IPC       0xB5u
#define FP_SUB_STATUS    0x00u
#define FP_SUB_FS_INFO   0x06u
#define FP_SUB_MKDIR     0x07u
#define FP_SUB_READ      0x08u
#define FP_SUB_WRITE     0x09u
#define FP_SUB_OPEN      0x0Au
#define FP_SUB_CLOSE     0x0Bu
#define FP_SUB_UNLINK    0x0Eu
#define FP_SUB_READDIR   0x0Fu
#define FP_SUB_RENAME    0x13u

/* Open flags (filestat.flags in an OPEN request; granted flags in the reply). */
#define FP_OPEN_NO_CACHE    0x01u
#define FP_OPEN_NO_FASTSEEK 0x02u
#define FP_OPEN_NO_DVDSPEED 0x04u
#define FP_OPEN_WRITE       0x08u
#define FP_OPEN_DEFAULT     (FP_OPEN_NO_CACHE | FP_OPEN_NO_FASTSEEK | FP_OPEN_NO_DVDSPEED)

#define FP_TYPE_FILE 0
#define FP_TYPE_DIR  1

#define FP_ATTR_READONLY  0x01u
#define FP_ATTR_DIRECTORY 0x10u

#define FP_MAX_HANDLE   31   /* microSD handles are 1..31 */
#define FP_PATH_MAX     256  /* including the terminating NUL */
#define FP_STATUS_SIZE  32
#define FP_STAT_SIZE    288
#define FP_WRITE_CHUNK  15872 /* most bytes one WRITE command carries */

/* Results are FatFs FRESULT codes. */
enum {
	FP_OK = 0, FP_DISK_ERR, FP_INT_ERR, FP_NOT_READY, FP_NO_FILE, FP_NO_PATH,
	FP_INVALID_NAME, FP_DENIED, FP_EXIST, FP_INVALID_OBJECT, FP_WRITE_PROTECTED,
	FP_INVALID_DRIVE, FP_NOT_ENABLED, FP_NO_FILESYSTEM, FP_MKFS_ABORTED,
	FP_TIMEOUT, FP_LOCKED, FP_NOT_ENOUGH_CORE, FP_TOO_MANY_OPEN_FILES,
	FP_INVALID_PARAMETER,
	FP_TRANSPORT_ERR = 0x100 /* ours: the DVD command itself failed */
};

/* What a DVD Inquiry says is on the DVD interface. */
typedef enum {
	FP_DRIVE_NONE,           /* nothing answered (no drive, lid open, timed out) */
	FP_DRIVE_OTHER,          /* a Nintendo drive, or something we don't know */
	FP_DRIVE_GC_LOADER,
	FP_DRIVE_FLIPPY,
	FP_DRIVE_FLIPPY_BOOTING, /* FlippyDrive that hasn't started its firmware */
} fp_drive_t;

typedef struct {
	uint32_t result;
	uint64_t size;
	uint8_t handle;
	uint8_t flags;
} fp_status_t;

typedef struct {
	char name[FP_PATH_MAX];
	uint8_t type;
	uint8_t flags;
	uint64_t size;
	uint32_t date;
	uint32_t time;
	uint32_t result;
	uint8_t attributes;
} fp_stat_t;

fp_drive_t fp_classify_drive(uint32_t rel_date);

/* Firmware version from the 24 pad bytes of the Inquiry reply, packed as
 * fp_version(major, minor, build) so versions compare as integers. */
uint32_t fp_version(unsigned major, unsigned minor, unsigned build);
uint32_t fp_version_from_inquiry(const uint8_t pad[24]);
#define FP_MIN_VERSION fp_version(1, 0, 0)

/* First command word: 0xB5, handle, second handle, sub-command. */
uint32_t fp_cmd_word(uint8_t sub, uint8_t handle, uint8_t handle2);

/* Fills a 288-byte request record with a path. False if the path is too long. */
bool fp_encode_path(uint8_t out[FP_STAT_SIZE], const char *path, uint8_t type, uint8_t flags);

void fp_decode_status(const uint8_t in[FP_STATUS_SIZE], fp_status_t *out);
void fp_decode_stat(const uint8_t in[FP_STAT_SIZE], fp_stat_t *out);

/* Turns "flippy:/a//b/" (or "/a/b") into the drive's "/a/b": the device prefix
 * goes, repeated and trailing slashes go, and the result always starts with
 * '/'. False if it doesn't fit in FP_PATH_MAX. */
bool fp_device_path(const char *path, char *out, size_t out_size);

/* An errno value for a result code. */
int fp_errno(uint32_t result);

/* True for the names READDIR returns that aren't real entries. */
bool fp_skip_entry(const char *name);

#endif /* SBGC_FLIPPY_PROTO_H */
