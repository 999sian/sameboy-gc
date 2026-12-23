/* SPDX-License-Identifier: WTFPL */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include "ui/library.h"

const char *SettingsDir(void) { return "./"; }
void StorageMakeParents(const char *path) { (void)path; }

int main(void)
{
	char dir[] = "/tmp/sbgc-library-XXXXXX";
	assert(mkdtemp(dir) && !chdir(dir));
	LibraryInit();
	assert(!*LibraryPath(0));
	char path[80];
	for (unsigned i = 0; i < FAVOURITE_COUNT; i++) {
		snprintf(path, sizeof path, "sd:/Game %u.gb", i);
		assert(LibraryPlayed(path));
		assert(LibraryToggle(path));
		assert(LibraryFavourite(path));
	}
	assert(!LibraryToggle("sd:/One too many.gb"));
	assert(LibraryPlayed("sd:/Game 9.gb"));
	LibraryInit();
	assert(!strcmp(LibraryPath(0), "sd:/Game 9.gb"));
	assert(!strcmp(LibraryPath(1), "sd:/Game 15.gb"));
	assert(!strcmp(LibraryPath(7), "sd:/Game 8.gb"));
	assert(LibraryToggle("sd:/Game 9.gb"));
	assert(!LibraryFavourite("sd:/Game 9.gb"));
	assert(LibraryToggle("sd:/Another.gb"));
	LibraryInit();
	assert(LibraryFavourite("sd:/Another.gb"));
	assert(!remove("library.txt"));
	assert(remove("library.txt.bak")); /* a finished save leaves none */
	assert(!chdir("/") && !rmdir(dir));
	puts("library: all checks passed");
}
