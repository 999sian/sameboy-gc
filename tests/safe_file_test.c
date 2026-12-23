/* SPDX-License-Identifier: WTFPL */
#define _POSIX_C_SOURCE 200809L
#include <assert.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include "safe_file.h"

static int fail_commit, fail_sync;
int __real_rename(const char *, const char *);
int __wrap_rename(const char *a, const char *b)
{
	if (fail_commit && !strcmp(a, "game.sav.tmp")) {
		errno = EIO;
		return -1;
	}
	return __real_rename(a, b);
}

int __real_fsync(int);
int __wrap_fsync(int fd)
{
	return fail_sync ? -1 : __real_fsync(fd);
}

static void check(const char *name, const char *expected)
{
	FILE *f = fopen(name, "rb");
	char buf[32] = {0};
	assert(f && fread(buf, 1, sizeof buf, f) == strlen(expected));
	assert(!strcmp(buf, expected));
	assert(!fclose(f));
}

int main(void)
{
	char dir[] = "/tmp/sbgc-save-XXXXXX";
	assert(mkdtemp(dir) && !chdir(dir));
	assert(!StorageRecover("game.sav"));
	assert(StorageReplace("game.sav", "old", 3));
	fail_sync = 1;
	assert(!StorageReplace("game.sav", "lost", 4));
	check("game.sav", "old");
	fail_sync = 0;
	fail_commit = 1;
	assert(!StorageReplace("game.sav", "lost", 4));
	check("game.sav", "old");
	fail_commit = 0;
	assert(StorageReplace("game.sav", "new", 3));
	assert(StorageRecover("game.sav"));
	check("game.sav", "new");
	/* A finished replace leaves no backup behind. */
	assert(access("game.sav.bak", F_OK) && errno == ENOENT);

	/* Deleted by the user (a stray backup beside it): stays deleted. */
	FILE *f = fopen("game.sav.bak", "wb");
	assert(f && fwrite("old", 1, 3, f) == 3 && !fclose(f));
	assert(!remove("game.sav"));
	assert(!StorageRecover("game.sav"));
	assert(access("game.sav", F_OK) && errno == ENOENT);
	assert(!remove("game.sav.bak"));

	/* Power lost between the two renames: the verified new copy wins. */
	f = fopen("game.sav.bak", "wb");
	assert(f && fwrite("old", 1, 3, f) == 3 && !fclose(f));
	f = fopen("game.sav.tmp", "wb");
	assert(f && fwrite("newer", 1, 5, f) == 5 && !fclose(f));
	assert(StorageRecover("game.sav"));
	check("game.sav", "newer");
	assert(access("game.sav.tmp", F_OK) && errno == ENOENT);
	assert(!remove("game.sav"));
	remove("game.sav.bak");

	/* A brand-new file cut off while written: no backup, so the
	 * temporary may be partial and isn't trusted. */
	f = fopen("game.sav.tmp", "wb");
	assert(f && fwrite("par", 1, 3, f) == 3 && !fclose(f));
	assert(!StorageRecover("game.sav"));
	remove("game.sav.tmp");
	assert(!chdir("/") && !rmdir(dir));
	puts("safe_file: all checks passed");
}
