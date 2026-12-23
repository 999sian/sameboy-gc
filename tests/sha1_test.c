/* SPDX-License-Identifier: WTFPL */
/* Host test for source/sha1.c: FIPS 180 vectors and a file, if given
 * (compared with sha1sum by the Makefile). */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "sha1.h"

static int fails;

static void check(const void *data, size_t size, const char *want)
{
	uint8_t d[20];
	char hex[41];
	SHA1(data, size, d);
	SHA1Hex(d, hex);
	if (strcmp(hex, want)) {
		printf("FAIL: %zu bytes: %s, want %s\n", size, hex, want);
		fails++;
	}
}

int main(int argc, char **argv)
{
	check("", 0, "da39a3ee5e6b4b0d3255bfef95601890afd80709");
	check("abc", 3, "a9993e364706816aba3e25717850c26c9cd0d89d");
	check("abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq", 56,
		"84983e441c3bd26ebaae4aa1f95129e5e54670f1");
	char *million = malloc(1000000);
	memset(million, 'a', 1000000);
	check(million, 1000000, "34aa973cd4c4daa4f61eeb2bdbad27316534016f");
	free(million);
	/* Lengths about the padding's edges. */
	char buf[130];
	memset(buf, 'x', sizeof buf);
	check(buf, 55, "cef734ba81a024479e09eb5a75b6ddae62e6abf1");
	check(buf, 64, "bb2fa3ee7afb9f54c6dfb5d021f14b1ffe40c163");

	if (argc > 2) {
		FILE *f = fopen(argv[1], "rb");
		if (!f)
			return 2;
		fseek(f, 0, SEEK_END);
		long n = ftell(f);
		rewind(f);
		char *data = malloc(n ? n : 1);
		if (fread(data, 1, n, f) != (size_t)n)
			return 2;
		fclose(f);
		check(data, n, argv[2]);
		free(data);
	}
	if (fails)
		return 1;
	printf("sha1: all checks passed\n");
	return 0;
}
