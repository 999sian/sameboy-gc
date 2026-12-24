/* SPDX-License-Identifier: WTFPL */
/* Modal jobs borrow the browser directory. Automatic downloads only receive
 * a copied cache key and never touch the filesystem on the network thread. */
#include <gccore.h>
#include <network.h>
#include <ogc/lwp_watchdog.h>
#include <stdio.h>
#include <sys/stat.h>
#include <stdlib.h>
#include <string.h>
#include <stdatomic.h>
#include "connect.h"
#include "package.h"
#include "settings.h"
#include "storage.h"
#include "romfile.h"
#include "ui_input.h"

enum { LAYOUT, FETCH, FETCH_ALL, APP, CHANNEL, CHECK, OFFLINE, RESTORE, BACK, INSTALL };
static const char *const apps[] = { "sameboy-gc", "open-gameboy-player" };
static const char *const channels[] = { "stable", "experimental" };
static const char *const layouts[] = { "List", "Grid", "Details", "List + art" };
static unsigned app, channel, layout;
static char **entries;
static unsigned count;
static const char *selected;
static char root[64], target[160], result[96], installed[40];
static uint8_t *package;
static size_t package_size;
static int job;
static bool busy, connected, preview, rollback;
static atomic_bool done, cancel;
static atomic_uint progress;
static lwp_t worker;
static struct sockaddr_in peer;
static bool paired, fetching;
static char automatic_key[73];
static uint8_t *automatic_data;
static size_t automatic_size;
static uint64_t retry_at;
static bool config(uint8_t key[32]);

int BrowserLayout(void) { return layout; }

static void path(char out[160], const char *name)
{
	snprintf(out, 160, "%s%s", root, name);
}

void LayoutInit(void)
{
	const char *dir = SettingsDir();
	if (!dir)
		return;
	snprintf(root, sizeof root, "%s", dir);
	char file[160];
	uint8_t key[32];
	if (!fetching && !busy)
		paired = config(key);
	layout = paired ? 3 : 0;
	path(file, "layout.dat");
	FILE *f = fopen(file, "rb");
	if (f) {
		int n = fgetc(f);
		if (n >= 0 && n < 4)
			layout = n;
		fclose(f);
	}
}

static bool config(uint8_t key[32])
{
	char file[160], host[32], hex[66];
	path(file, "companion.cfg");
	FILE *f = fopen(file, "rb");
	if (!f)
		return false;
	bool ok = fscanf(f, "%31s %65s", host, hex) == 2;
	fclose(f);
	if (!ok || strlen(hex) != 64 || strspn(hex, "0123456789abcdefABCDEF") != 64)
		return false;
	for (unsigned i = 0; i < 32; i++) {
		char pair[3] = { hex[2*i], hex[2*i+1], 0 };
		key[i] = strtoul(pair, NULL, 16);
	}
	peer = (struct sockaddr_in){ .sin_len = sizeof peer, .sin_family = AF_INET, .sin_port = htons(5732) };
	return inet_aton(host, &peer.sin_addr) != 0;
}

static bool receive(int fd, uint8_t *buf, size_t left)
{
	while (left && !atomic_load(&cancel)) {
		int n = net_read(fd, buf, left > 16384 ? 16384 : left);
		if (n <= 0)
			return false;
		buf += n;
		left -= n;
	}
	return !left;
}

static uint8_t *download(const char *name, size_t limit, size_t *size)
{
	int fd = net_socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
	if (fd < 0)
		return NULL;
	uint32_t timeout = limit == ART_SIZE ? 60000 : 10000, length;
	net_setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof timeout);
	char request[100];
	int n = snprintf(request, sizeof request, "%s\n", name);
	uint8_t *buf = NULL;
	*size = 0;
	if (!net_connect(fd, (struct sockaddr *)&peer, sizeof peer) &&
	    net_write(fd, request, n) == n && receive(fd, (uint8_t *)&length, sizeof length)) {
		length = ntohl(length);
		if (length && length <= limit && (buf = malloc(length))) {
			if (receive(fd, buf, length))
				*size = length;
			else {
				free(buf);
				buf = NULL;
			}
		} else if (!length)
			*size = SIZE_MAX; /* A valid response, but no matching file. */
	}
	net_close(fd);
	return buf;
}

static bool online(void)
{
	if (!connected)
		connected = if_config(NULL, NULL, NULL, true) >= 0 && net_gethostip() != 0;
	return connected;
}

static void *automatic(void *unused)
{
	automatic_size = 0;
	automatic_data = online() ? download(automatic_key, ART_SIZE, &automatic_size) : NULL;
	atomic_store(&done, true);
	return NULL;
}

bool ConnectCover(const char *name)
{
	if (!paired || busy || fetching || gettime() < retry_at)
		return false;
	ArtName(automatic_key, name);
	atomic_store(&done, false);
	atomic_store(&cancel, false);
	fetching = LWP_CreateThread(&worker, automatic, NULL, NULL, 65536, 65) == 0;
	if (!fetching)
		retry_at = gettime() + secs_to_ticks(30);
	return fetching;
}

/* Called only from the browser. A download can finish while a game runs,
 * but joining it and committing to the card wait for the next browser visit. */
const char *ConnectCoverPoll(void)
{
	if (!fetching || !atomic_load(&done))
		return NULL;
	LWP_JoinThread(worker, NULL);
	fetching = false;
	bool saved = false;
	const char *dir = SettingsDir();
	uint8_t key[32];
	if (automatic_data && automatic_size == ART_SIZE && dir && !strcmp(dir, root) &&
	    (paired = config(key)) &&
	    !memcmp(automatic_data, "ART1", 4) && !automatic_data[127]) {
		char file[160];
		path(file, automatic_key);
		StorageMakeParents(file);
		saved = StorageReplace(file, automatic_data, ART_SIZE);
	}
	free(automatic_data);
	automatic_data = NULL;
	if (!saved && automatic_size != SIZE_MAX)
		retry_at = gettime() + secs_to_ticks(60);
	return saved ? automatic_key : NULL;
}

static void fetch_art(void)
{
	unsigned saved = 0, missing = 0;
	unsigned total = job == FETCH ? 1 : count;
	for (unsigned i = 0; i < total && !atomic_load(&cancel); i++) {
		const char *name = job == FETCH ? selected : entries[i];
		atomic_store(&progress, i + 1);
		if (!name || !RomFileIsRom(name))
			continue;
		char key[73], file[160];
		ArtName(key, name);
		path(file, key);
		struct stat st;
		if (job == FETCH_ALL && !stat(file, &st) && st.st_size == ART_SIZE)
			continue;
		StorageMakeParents(file);
		size_t size = 0;
		uint8_t *buf = download(key, ART_SIZE, &size);
		if (!buf && size == SIZE_MAX) {
			missing++;
			continue;
		}
		if (!buf || size != ART_SIZE || memcmp(buf, "ART1", 4) || buf[127] ||
		    !StorageReplace(file, buf, size)) {
			free(buf);
			snprintf(result, sizeof result, "Transfer failed after %u. Check network and storage.", saved);
			return;
		}
		free(buf);
		saved++;
	}
	snprintf(result, sizeof result, "%u covers saved, %u unavailable", saved, missing);
}

static void version(void)
{
	const char *boot = StorageBootRoot();
	snprintf(target, sizeof target, "%sapps/%s/%s.dol", boot ? boot : "", apps[app], apps[app]);
	snprintf(installed, sizeof installed, "%s", StorageExists(target) ? "Unversioned" : "Not found");
	char file[180];
	snprintf(file, sizeof file, "%s.version", target);
	FILE *f = fopen(file, "rb");
	if (f) {
		char text[32] = {0};
		if (fread(text, 1, 31, f) == 31 && StorageExists(target))
			snprintf(installed, sizeof installed, "%s", text);
		fclose(f);
	}
}

static void *run(void *unused)
{
	uint8_t key[32];
	if (job != RESTORE && job != INSTALL && !config(key)) {
		strcpy(result, "Missing or invalid companion.cfg. See the setup guide.");
		goto finish;
	}
	if (job == FETCH || job == FETCH_ALL || job == CHECK) {
		if (!online()) {
			strcpy(result, "No BBA or DHCP lease. Check cable and restart.");
			goto finish;
		}
	}
	if (job == FETCH || job == FETCH_ALL) {
		fetch_art();
	} else if (job == INSTALL) {
		uint8_t *dol = package + (rollback ? 0 : PACKAGE_HEADER);
		size_t size = package_size - (rollback ? 0 : PACKAGE_HEADER);
		StorageMakeParents(target);
		if (StorageInstall(target, dol, size)) {
			char file[180];
			snprintf(file, sizeof file, "%s.version", target);
			if (rollback || !StorageWriteFile(file, package + 72, 31))
				remove(file);
			strcpy(result, "Saved. Relaunch the DOL from the loader.");
		} else
			strcpy(result, "Write failed. Check storage and the .bak file.");
	} else {
		char name[80], file[180];
		snprintf(name, sizeof name, "%s-%s.pkg", apps[app], channels[channel]);
		rollback = job == RESTORE;
		if (rollback)
			snprintf(file, sizeof file, "%s.bak", target);
		else
			path(file, name);
		package = job == CHECK ? download(name, MAX_DOL + PACKAGE_HEADER, &package_size) :
		          StorageReadFile(file, &package_size, MAX_DOL + PACKAGE_HEADER);
		if (!package)
			strcpy(result, rollback ? "No backup yet. Each installation makes one." :
			                          "Package unavailable. Check the companion or SD card.");
		else if (!(rollback ? DolValid(package, package_size) :
		           PackageValid(package, package_size, app, channel, key)))
			strcpy(result, "Invalid package, signature or DOL. Nothing changed.");
		else {
			/* Compare bytes, even for older installations with no version file. */
			size_t old_size;
			uint8_t *old = StorageReadFile(target, &old_size, MAX_DOL);
			size_t offset = rollback ? 0 : PACKAGE_HEADER;
			if (old && old_size == package_size - offset && !memcmp(old, package + offset, old_size))
				strcpy(result, "This build is already installed.");
			else
				preview = true;
			free(old);
		}
	}
finish:
	atomic_store(&done, true);
	return NULL;
}

static void row(menu_t *m, const char *label, int id, const char *value, const char *help)
{
	menu_item_t *it = MenuAdd(m, label, id);
	if (it) {
		it->help = help;
		if (value)
			snprintf(it->value, sizeof it->value, "%s", value);
	}
}

static void build(menu_t *m, int focus)
{
	MenuClear(m);
	snprintf(m->title, sizeof m->title, "%s", preview ? "Review update" : "Art and updates");
	snprintf(m->subtitle, sizeof m->subtitle, "%s", apps[app]);
	snprintf(m->hint, sizeof m->hint, "A:select B:back");
	if (preview) {
		char folder[96];
		snprintf(folder, sizeof folder, "%sapps/%s/", StorageBootRoot(), apps[app]);
		MenuAddHeader(m, folder);
		MenuAddHeader(m, strrchr(target, '/') + 1);
		MenuAddHeader(m, rollback ? "Restore local backup" : (char *)package + 72);
		if (!rollback) {
			const char *notes = (char *)package + 104;
			while (*notes) {
				char line[31];
				snprintf(line, sizeof line, "%.30s", notes);
				if (strlen(notes) > 30) {
					char *space = strrchr(line, ' ');
					if (space && space > line + 12)
						*space = 0;
				}
				MenuAddHeader(m, line);
				notes += strlen(line);
				while (*notes == ' ') notes++;
			}
		}
		row(m, "Cancel", BACK, NULL, "Keep the installed file.");
		row(m, rollback ? "Restore backup" : "Install verified build", INSTALL, NULL, "Replaces the displayed DOL. Relaunch after saving.");
	} else {
		version();
		row(m, "Browser view", LAYOUT, layouts[layout], "Left/Right change the layout in ROM folders.");
		if (selected)
			row(m, "Download selected cover", FETCH, NULL, selected);
		if (count)
			row(m, "Download missing covers", FETCH_ALL, NULL, "Checks this folder. B stops after the current transfer.");
		row(m, "Application", APP, app ? "Open GB Player" : "SameBoy GC", "Choose which application to update.");
		row(m, "Channel", CHANNEL, channels[channel], "Experimental includes prerelease builds.");
		row(m, "Check for update", CHECK, installed, "Check for a signed build over the Broadband Adapter.");
		row(m, "Read package from SD", OFFLINE, NULL, "Open a signed package in apps/sameboy-gc.");
		row(m, "Restore previous DOL", RESTORE, NULL, "Use the local backup made during installation.");
		row(m, "Back", BACK, NULL, NULL);
	}
	MenuSelect(m, 0);
	for (unsigned i = 0; i < m->count; i++)
		if (!m->items[i].header && m->items[i].id == focus)
			MenuSelect(m, i);
}

void ConnectOpen(menu_t *m, char **names, unsigned n, const char *rom)
{
	entries = names;
	count = n;
	selected = rom;
	LayoutInit();
	build(m, LAYOUT);
}

bool ConnectUpdate(menu_t *m, unsigned buttons)
{
	if (busy) {
		if (buttons & UI_B && job != INSTALL)
			atomic_store(&cancel, true);
		if (!atomic_load(&done)) {
			if (job == FETCH_ALL)
				MenuStatus(m, "Checking %u/%u. B stops after transfer.", atomic_load(&progress), count);
			else
				MenuStatus(m, "%s", job == INSTALL ? "Writing and verifying. Keep power on." : "Working...");
			return true;
		}
		LWP_JoinThread(worker, NULL);
		busy = false;
		if (atomic_load(&cancel)) {
			preview = false;
			strcpy(result, "Cancelled.");
		}
		if (!preview) {
			free(package);
			package = NULL;
		}
		build(m, preview ? BACK : job);
		if (*result)
			MenuStatus(m, "%s", result);
		return true;
	}
	MenuNavigate(m, buttons);
	menu_item_t *it = MenuSelected(m);
	if ((buttons & UI_B) || (it && it->id == BACK && (buttons & UI_A))) {
		if (!preview)
			return false;
		preview = false;
		free(package);
		package = NULL;
		build(m, CHECK);
		return true;
	}
	if (!it || !(buttons & (UI_A | UI_LEFT | UI_RIGHT)))
		return true;
	int id = it->id;
	if (id == LAYOUT || id == APP || id == CHANNEL) {
		bool saved = true;
		if (id == LAYOUT) {
			layout = (layout + (buttons & UI_LEFT ? 3 : 1)) % 4;
			uint8_t value = layout;
			char file[160];
			path(file, "layout.dat");
			saved = *root && StorageWriteFile(file, &value, 1);
		} else if (id == APP)
			app ^= 1;
		else
			channel ^= 1;
		build(m, id);
		if (!saved)
			MenuStatus(m, "View changed for this session. Cannot write layout.");
	} else if (buttons & UI_A) {
		if (!*root || !StorageBootRoot()) {
			MenuStatus(m, "No boot storage available.");
			return true;
		}
		if (fetching) {
			MenuStatus(m, "Finishing an automatic cover download. Try again shortly.");
			return true;
		}
		job = id;
		atomic_store(&done, false);
		atomic_store(&cancel, false);
		atomic_store(&progress, 0);
		result[0] = 0;
		preview = false;
		busy = LWP_CreateThread(&worker, run, NULL, NULL, 65536, 65) == 0;
		if (busy)
			MenuStatus(m, "Working...");
		else {
			preview = id == INSTALL;
			MenuStatus(m, "Not enough memory for transfer.");
		}
	}
	return true;
}
