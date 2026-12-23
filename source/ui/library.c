/* SPDX-License-Identifier: WTFPL */
/* Small, bounded path lists. Never store a pointer into the browser menu. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "settings.h"
#include "storage.h"
#include "library.h"

static char paths[LIBRARY_COUNT][1024];
static char file[128];

const char *LibraryPath(unsigned index)
{
	return index < LIBRARY_COUNT ? paths[index] : "";
}

static unsigned find(const char *path, unsigned begin, unsigned end)
{
	for (unsigned i = begin; i < end; i++)
		if (!strcmp(paths[i], path))
			return i;
	return end;
}

bool LibraryFavourite(const char *path)
{
	return find(path, RECENT_COUNT, LIBRARY_COUNT) < LIBRARY_COUNT;
}

void LibraryInit(void)
{
	memset(paths, 0, sizeof paths);
	file[0] = 0;
	const char *dir = SettingsDir();
	if (!dir)
		return;
	snprintf(file, sizeof file, "%slibrary.txt", dir);
	StorageRecover(file);
	FILE *f = fopen(file, "r");
	if (!f)
		return;
	char line[1030];
	unsigned recent = 0, fav = RECENT_COUNT;
	while (fgets(line, sizeof line, f)) {
		line[strcspn(line, "\r\n")] = 0;
		if (!line[0] || line[1] != ' ' || !strstr(line + 2, ":/") || strlen(line + 2) >= sizeof paths[0])
			continue;
		if (line[0] == 'R' && recent < RECENT_COUNT)
			strcpy(paths[recent++], line + 2);
		if (line[0] == 'F' && fav < LIBRARY_COUNT)
			strcpy(paths[fav++], line + 2);
	}
	fclose(f);
}

static bool save(void)
{
	if (!file[0])
		return false;
	size_t cap = sizeof paths + LIBRARY_COUNT * 3 + 1;
	char *text = malloc(cap);
	if (!text)
		return false;
	size_t n = 0;
	for (unsigned i = 0; i < LIBRARY_COUNT; i++)
		if (paths[i][0])
			n += snprintf(text + n, cap - n, "%c %s\n", i < RECENT_COUNT ? 'R' : 'F', paths[i]);
	StorageMakeParents(file);
	bool ok = StorageReplace(file, text, n);
	free(text);
	return ok;
}

bool LibraryToggle(const char *path)
{
	unsigned i = find(path, RECENT_COUNT, LIBRARY_COUNT);
	bool adding = i == LIBRARY_COUNT;
	if (adding)
		i = find("", RECENT_COUNT, LIBRARY_COUNT);
	if (i == LIBRARY_COUNT || strlen(path) >= sizeof paths[0])
		return false;
	char old[sizeof paths[0]];
	strcpy(old, paths[i]);
	if (adding)
		strcpy(paths[i], path);
	else
		paths[i][0] = 0;
	if (save())
		return true;
	strcpy(paths[i], old);
	return false;
}

bool LibraryPlayed(const char *path)
{
	if (strlen(path) >= sizeof paths[0])
		return false;
	unsigned i = find(path, 0, RECENT_COUNT);
	if (!i)
		return true;
	if (i == RECENT_COUNT)
		i--;
	memmove(paths[1], paths[0], i * sizeof paths[0]);
	strcpy(paths[0], path);
	return save();
}
