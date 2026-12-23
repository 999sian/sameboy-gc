/* SPDX-License-Identifier: WTFPL */
/*
 * Host-side test of the FlippyDrive wire format in source/flippy_proto.c.
 *
 *   make -C tests        (builds with the host compiler and runs it)
 *
 * The expected bytes are written out by hand from the documented layouts
 * (docs/flippydrive.md), independently of the encoder.
 *
 * Copyright (c) 2026 SameBoy GC contributors.
 */

#include <errno.h>
#include <stdio.h>
#include <string.h>

#include "flippy_proto.h"

static int failures;

#define CHECK(cond) do { \
	if (!(cond)) { \
		fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #cond); \
		failures++; \
	} \
} while (0)

static void put32(uint8_t *p, uint32_t v)
{
	p[0] = v; p[1] = v >> 8; p[2] = v >> 16; p[3] = v >> 24;
}

static void put64(uint8_t *p, uint64_t v)
{
	put32(p, (uint32_t)v);
	put32(p + 4, (uint32_t)(v >> 32));
}

static void test_command_words(void)
{
	/* Word 0 is 0xB5, then the handle, a second handle and the sub-command. */
	CHECK(fp_cmd_word(FP_SUB_STATUS, 0, 0) == 0xB5000000u);
	CHECK(fp_cmd_word(FP_SUB_OPEN, 0, 0) == 0xB500000Au);
	CHECK(fp_cmd_word(FP_SUB_READ, 3, 0) == 0xB5030008u);
	CHECK(fp_cmd_word(FP_SUB_WRITE, 31, 0) == 0xB51F0009u);
	CHECK(fp_cmd_word(FP_SUB_CLOSE, 7, 0) == 0xB507000Bu);
	CHECK(fp_cmd_word(FP_SUB_READDIR, 2, 0) == 0xB502000Fu);
	CHECK(fp_cmd_word(FP_SUB_MKDIR, 0, 0) == 0xB5000007u);
	CHECK(fp_cmd_word(FP_SUB_UNLINK, 0, 0) == 0xB500000Eu);
	CHECK(fp_cmd_word(FP_SUB_RENAME, 0, 0) == 0xB5000013u);
	CHECK(fp_cmd_word(0x01, 4, 5) == 0xB5040501u); /* mount: two handles */
	CHECK(fp_cmd_word(0xFF, 0, 0) == 0xB500001Fu); /* sub is 5 bits */
}

static void test_encode_path(void)
{
	uint8_t rec[FP_STAT_SIZE];
	memset(rec, 0xAA, sizeof rec);
	CHECK(fp_encode_path(rec, "/roms/Tetris.gb", FP_TYPE_FILE, FP_OPEN_DEFAULT | FP_OPEN_WRITE));
	CHECK(!memcmp(rec, "/roms/Tetris.gb", 16)); /* includes the NUL */
	for (int i = 16; i < 256; i++)
		CHECK(rec[i] == 0);
	CHECK(rec[256] == 0);    /* type: file */
	CHECK(rec[257] == 0x0F); /* flags */
	for (int i = 258; i < FP_STAT_SIZE; i++)
		CHECK(rec[i] == 0);

	CHECK(fp_encode_path(rec, "/", FP_TYPE_DIR, 0));
	CHECK(rec[0] == '/' && rec[1] == 0 && rec[256] == 1 && rec[257] == 0);

	char longest[256], too_long[257];
	memset(longest, 'a', 255); longest[0] = '/'; longest[255] = 0;
	memset(too_long, 'a', 256); too_long[0] = '/'; too_long[256] = 0;
	CHECK(fp_encode_path(rec, longest, FP_TYPE_FILE, 0));
	CHECK(rec[254] == 'a' && rec[255] == 0);
	CHECK(!fp_encode_path(rec, too_long, FP_TYPE_FILE, 0));
}

static void test_decode_status(void)
{
	uint8_t buf[FP_STATUS_SIZE] = {0};
	put32(buf + 0, FP_NO_FILE);
	put64(buf + 4, 0x0000000123456789ull);
	buf[12] = 5;
	buf[13] = FP_OPEN_WRITE | FP_OPEN_NO_CACHE;

	fp_status_t st;
	fp_decode_status(buf, &st);
	CHECK(st.result == FP_NO_FILE);
	CHECK(st.size == 0x0000000123456789ull);
	CHECK(st.handle == 5);
	CHECK(st.flags == 0x09);

	/* Little-endian on the wire: 01 00 00 00 is 1, not 0x01000000. */
	memset(buf, 0, sizeof buf);
	buf[0] = 1;
	buf[4] = 0x00; buf[5] = 0x80; /* 0x8000 */
	fp_decode_status(buf, &st);
	CHECK(st.result == 1);
	CHECK(st.size == 0x8000);
}

static void test_decode_stat(void)
{
	uint8_t buf[FP_STAT_SIZE] = {0};
	memcpy(buf, "Pokemon Crystal.gbc", 20);
	buf[256] = FP_TYPE_FILE;
	buf[257] = 0;
	put64(buf + 258, 2 * 1024 * 1024);
	put32(buf + 266, 0x5A93);  /* FAT date */
	put32(buf + 270, 0x6C21);  /* FAT time */
	put32(buf + 274, FP_OK);
	buf[278] = 0x21;           /* archive | read-only */

	fp_stat_t e;
	fp_decode_stat(buf, &e);
	CHECK(!strcmp(e.name, "Pokemon Crystal.gbc"));
	CHECK(e.type == FP_TYPE_FILE);
	CHECK(e.size == 2 * 1024 * 1024);
	CHECK(e.date == 0x5A93);
	CHECK(e.time == 0x6C21);
	CHECK(e.result == FP_OK);
	CHECK(e.attributes == 0x21);

	/* A directory, and a name with no terminator inside the field. */
	memset(buf, 'x', 256);
	buf[256] = FP_TYPE_DIR;
	buf[278] = FP_ATTR_DIRECTORY;
	put32(buf + 274, FP_DISK_ERR);
	fp_decode_stat(buf, &e);
	CHECK(strlen(e.name) == 255);
	CHECK(e.type == FP_TYPE_DIR);
	CHECK(e.result == FP_DISK_ERR);

	/* End of directory: an empty name. */
	memset(buf, 0, sizeof buf);
	fp_decode_stat(buf, &e);
	CHECK(e.name[0] == 0 && e.result == FP_OK);
}

static void test_drive_and_version(void)
{
	CHECK(fp_classify_drive(0x20220426) == FP_DRIVE_FLIPPY);
	CHECK(fp_classify_drive(0x20220420) == FP_DRIVE_FLIPPY_BOOTING);
	CHECK(fp_classify_drive(0x20196c64) == FP_DRIVE_GC_LOADER);
	CHECK(fp_classify_drive(0x20010608) == FP_DRIVE_OTHER);
	CHECK(fp_classify_drive(0x20020823) == FP_DRIVE_OTHER);
	CHECK(fp_classify_drive(0) == FP_DRIVE_OTHER);

	/* Inquiry pad: u32 flags, u8 major, u8 minor, big-endian u16 holding a
	 * 15-bit build above a dirty bit. */
	uint8_t pad[24] = {0};
	pad[4] = 1; pad[5] = 4; pad[6] = 0x00; pad[7] = 6 << 1;   /* 1.4.6 */
	CHECK(fp_version_from_inquiry(pad) == fp_version(1, 4, 6));
	pad[7] |= 1;                                              /* dirty */
	CHECK(fp_version_from_inquiry(pad) == fp_version(1, 4, 6));
	pad[6] = 0x01; pad[7] = 0x00;                             /* build 128 */
	CHECK(fp_version_from_inquiry(pad) == fp_version(1, 4, 128));

	CHECK(fp_version(1, 0, 0) == 0x01000000u);
	CHECK(fp_version(1, 4, 6) == 0x0104000Cu);
	CHECK(fp_version(0, 3, 3) < FP_MIN_VERSION);
	CHECK(fp_version(1, 0, 0) >= FP_MIN_VERSION);
	CHECK(fp_version(1, 3, 2) < fp_version(1, 4, 0));
	CHECK(fp_version(1, 4, 0) < fp_version(1, 4, 6));
}

static void test_device_path(void)
{
	char out[FP_PATH_MAX];
	CHECK(fp_device_path("flippy:/", out, sizeof out) && !strcmp(out, "/"));
	CHECK(fp_device_path("flippy:", out, sizeof out) && !strcmp(out, "/"));
	CHECK(fp_device_path("flippy:/roms/", out, sizeof out) && !strcmp(out, "/roms"));
	CHECK(fp_device_path("flippy:/roms//gb/x.gb", out, sizeof out) && !strcmp(out, "/roms/gb/x.gb"));
	CHECK(fp_device_path("flippy:/sameboy-gc/settings.ini", out, sizeof out) &&
		!strcmp(out, "/sameboy-gc/settings.ini"));
	CHECK(fp_device_path("/a/b", out, sizeof out) && !strcmp(out, "/a/b"));
	CHECK(fp_device_path("a", out, sizeof out) && !strcmp(out, "/a"));

	char small[8];
	CHECK(fp_device_path("flippy:/abcdef", small, sizeof small) && !strcmp(small, "/abcdef"));
	CHECK(!fp_device_path("flippy:/abcdefg", small, sizeof small));

	char big[400] = "flippy:/";
	memset(big + 8, 'z', 300);
	big[308] = 0;
	CHECK(!fp_device_path(big, out, sizeof out));
}

static void test_errno_and_skip(void)
{
	CHECK(fp_errno(FP_OK) == 0);
	CHECK(fp_errno(FP_NO_FILE) == ENOENT);
	CHECK(fp_errno(FP_NO_PATH) == ENOENT);
	CHECK(fp_errno(FP_EXIST) == EEXIST);
	CHECK(fp_errno(FP_DENIED) == EACCES);
	CHECK(fp_errno(FP_WRITE_PROTECTED) == EROFS);
	CHECK(fp_errno(FP_TOO_MANY_OPEN_FILES) == EMFILE);
	CHECK(fp_errno(FP_TRANSPORT_ERR) == EIO);
	CHECK(fp_errno(FP_DISK_ERR) == EIO);

	CHECK(fp_skip_entry("."));
	CHECK(fp_skip_entry(".."));
	CHECK(fp_skip_entry("?"));
	CHECK(fp_skip_entry(""));
	CHECK(!fp_skip_entry(".hidden"));
	CHECK(!fp_skip_entry("game.gb"));
}

int main(void)
{
	/* Sizes the DMA code depends on. */
	CHECK(FP_STATUS_SIZE % 32 == 0);
	CHECK(FP_STAT_SIZE % 32 == 0);
	CHECK(FP_WRITE_CHUNK == 16384 - 512);

	test_command_words();
	test_encode_path();
	test_decode_status();
	test_decode_stat();
	test_drive_and_version();
	test_device_path();
	test_errno_and_skip();

	if (failures) {
		fprintf(stderr, "%d check(s) failed\n", failures);
		return 1;
	}
	puts("flippy_proto: all checks passed");
	return 0;
}
