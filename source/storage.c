/* SPDX-License-Identifier: WTFPL */
/*
 * SameBoy GC: storage devices and whole-file helpers.
 *
 * Every device is mounted through libogc2's libdvm, which probes the
 * partition table and picks the FAT/exFAT driver. Mount order follows the
 * usual GameCube convention: slot A, slot B, serial port 2, then the DVD
 * interface. SD adapters (SD Gecko, SD2SP2) and MMCE memory-card emulators
 * share the EXI ports, so each port tries both.
 *
 * The DVD interface holds a Nintendo drive, a GC Loader or a FlippyDrive (or
 * nothing). One DVD Inquiry (flippy.c) tells which, before anything else is
 * sent: GC Loader is then mounted through libogc2/libdvm, FlippyDrive through
 * its own file-level device (flippy.c, "flippy:/"), and a Nintendo drive or
 * an empty bay is left alone.
 *
 * Copyright (c) 2026 SameBoy GC contributors.
 */

#include <malloc.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include <gccore.h>
#include <dvm.h>
#include <fat.h>
#include <sdcard/gcsd.h>
#include <ogc/mmce.h>
#include <ogc/dvd.h>

#include "build_options.h"
#include "flippy.h"
#include "storage.h"

#ifdef SBGC_TESTDISK
#include "testdisk_bin.h"
#endif

extern unsigned g_dvmDefaultCachePages;
extern unsigned g_dvmDefaultSectorsPerPage;

#ifdef SBGC_TESTDISK
/* A RAM-backed disc made from the FAT image embedded at build time. */
#define DEVICE_TYPE_SBGC_RAM (('S'<<24)|('B'<<16)|('R'<<8)|'M')

static uint8_t *ramdisk;

static bool ram_startup(DISC_INTERFACE *disc)
{
	if (!ramdisk) {
		ramdisk = memalign(32, testdisk_bin_size);
		if (!ramdisk)
			return false;
		memcpy(ramdisk, testdisk_bin, testdisk_bin_size);
	}
	return true;
}

static bool ram_inserted(DISC_INTERFACE *disc) { return ramdisk != NULL; }

static bool ram_read(DISC_INTERFACE *disc, sec_t sector, sec_t count, void *buffer)
{
	if ((sector + count) * 512 > testdisk_bin_size)
		return false;
	memcpy(buffer, ramdisk + sector * 512, count * 512);
	return true;
}

static bool ram_write(DISC_INTERFACE *disc, sec_t sector, sec_t count, const void *buffer)
{
	if ((sector + count) * 512 > testdisk_bin_size)
		return false;
	memcpy(ramdisk + sector * 512, buffer, count * 512);
	return true;
}

static bool ram_erase(DISC_INTERFACE *disc, sec_t sector, sec_t count) { return true; }
static bool ram_flush(DISC_INTERFACE *disc) { return true; }
static bool ram_shutdown(DISC_INTERFACE *disc) { return true; }

static DISC_INTERFACE io_ramdisk = {
	DEVICE_TYPE_SBGC_RAM,
	FEATURE_MEDIUM_CANREAD | FEATURE_MEDIUM_CANWRITE,
	ram_startup, ram_inserted, ram_read, ram_write, ram_erase, ram_flush, ram_shutdown,
	~0, 1, 512
};
#endif

enum { DEV_CARDA, DEV_CARDB, DEV_SD2, DEV_DVD, DEV_FLIPPY, DEV_RAM, DEV_COUNT };

static storage_device_t devices[DEV_COUNT] = {
	[DEV_CARDA] = { "carda", "Slot A" },
	[DEV_CARDB] = { "cardb", "Slot B" },
	[DEV_SD2]   = { "sd",    "Serial Port 2 (SD2SP2)" },
	[DEV_DVD]   = { "dvd",   "GC Loader" },
	[DEV_FLIPPY] = { FLIPPY_DEVICE, "FlippyDrive" },
	[DEV_RAM]   = { "ram",   "Test disk (RAM)" },
};

static unsigned device_count;
static char boot_root[16];

static bool mount(const char *name, DISC_INTERFACE *iface)
{
	if (!iface)
		return false;
	return dvmProbeMountDiscIface(name, iface, g_dvmDefaultCachePages, g_dvmDefaultSectorsPerPage) > 0;
}

/* An EXI port holds either an SD adapter or an MMCE device. */
static bool mount_exi(const char *name, DISC_INTERFACE *sd, DISC_INTERFACE *mmce)
{
	return mount(name, sd) || mount(name, mmce);
}

static void mount_dvd_interface(void)
{
	uint32_t version = 0;
	switch (FlippyProbe(&version)) {
		case FP_DRIVE_GC_LOADER:
			devices[DEV_DVD].mounted = mount("dvd", &__io_gcode);
			break;
		case FP_DRIVE_FLIPPY:
			devices[DEV_FLIPPY].mounted = FlippyMount(version);
			break;
		default:
			/* A Nintendo drive, a FlippyDrive in disc mode, or nothing. */
			break;
	}
}

static void mount_all(void)
{
	devices[DEV_CARDA].mounted = mount_exi("carda", get_io_gcsda(), &__io_mmcea);
	devices[DEV_CARDB].mounted = mount_exi("cardb", get_io_gcsdb(), &__io_mmceb);
	devices[DEV_SD2].mounted   = mount_exi("sd",    get_io_gcsd2(), &__io_mmce2);
	mount_dvd_interface();
	device_count = DEV_FLIPPY + 1;

#ifdef SBGC_TESTDISK
	devices[DEV_RAM].mounted = mount("ram", &io_ramdisk);
	device_count = DEV_RAM + 1;
#endif
}

/* The device a loader's argv[0] names, or -1. Loaders spell the DVD
 * interface differently: Swiss passes "dvd:/..." for both GC Loader and
 * FlippyDrive, and cubeboot (FlippyDrive's boot menu) passes a bare
 * "/boot.dol". */
static int boot_device(const char *arg)
{
	const char *colon = strchr(arg, ':');
	size_t n = colon ? (size_t)(colon - arg) : 0;

	if (!colon) {
		if (arg[0] == '/' && devices[DEV_FLIPPY].mounted)
			return DEV_FLIPPY;
		return -1;
	}

	if ((n == 3 && !strncmp(arg, "dvd", 3)) || (n == 5 && !strncmp(arg, "fldrv", 5)) ||
		(n == strlen(FLIPPY_DEVICE) && !strncmp(arg, FLIPPY_DEVICE, n))) {
		if (devices[DEV_FLIPPY].mounted)
			return DEV_FLIPPY;
		if (devices[DEV_DVD].mounted)
			return DEV_DVD;
		return -1;
	}

	for (unsigned i = 0; i < device_count; i++) {
		if (devices[i].mounted && strlen(devices[i].name) == n && !strncmp(arg, devices[i].name, n))
			return i;
	}
	return -1;
}

void StorageInit(int argc, char **argv)
{
	dvmRegisterFsDriver(&g_vfatFsDriver);
	dvmRegisterFsDriver(&g_exfatFsDriver);
	mount_all();

	/* The boot device, if the loader told us where the DOL came from. */
	if (argc > 0 && argv && argv[0]) {
		int dev = boot_device(argv[0]);
		if (dev >= 0)
			snprintf(boot_root, sizeof boot_root, "%s:/", devices[dev].name);
	}

	if (!boot_root[0]) {
		for (unsigned i = 0; i < device_count; i++) {
			if (devices[i].mounted) {
				snprintf(boot_root, sizeof boot_root, "%s:/", devices[i].name);
				break;
			}
		}
	}
}

void StorageRescan(void)
{
	StorageForget();
	for (unsigned i = 0; i < device_count; i++) {
		if (devices[i].mounted) {
			if (i == DEV_FLIPPY)
				FlippyUnmount();
			else
				dvmUnmountVolume(devices[i].name);
		}
		devices[i].mounted = false;
	}
	mount_all();
}

unsigned StorageDeviceCount(void)
{
	return device_count;
}

const storage_device_t *StorageDevice(unsigned index)
{
	return index < device_count ? &devices[index] : NULL;
}

unsigned StorageMountedCount(void)
{
	unsigned n = 0;
	for (unsigned i = 0; i < device_count; i++)
		n += devices[i].mounted;
	return n;
}

const char *StorageBootRoot(void)
{
	return boot_root[0] ? boot_root : NULL;
}

uint8_t *StorageReadFile(const char *path, size_t *size, size_t max_size)
{
	FILE *f = fopen(path, "rb");
	if (!f)
		return NULL;

	uint8_t *data = NULL;
	struct stat st;
	if (fstat(fileno(f), &st) == 0 && st.st_size > 0 && (size_t)st.st_size <= max_size) {
		data = malloc(st.st_size);
		if (data && fread(data, 1, st.st_size, f) != (size_t)st.st_size) {
			free(data);
			data = NULL;
		}
		if (data && size)
			*size = st.st_size;
	}

	fclose(f);
	return data;
}

bool StorageWriteFile(const char *path, const void *data, size_t size)
{
	FILE *f = fopen(path, "wb");
	if (!f) {
		StorageMakeParents(path);
		f = fopen(path, "wb");
		if (!f)
			return false;
	}

	bool ok = fwrite(data, 1, size, f) == size;
	ok &= fflush(f) == 0;
	ok &= fsync(fileno(f)) == 0;
	ok &= fclose(f) == 0;
	return ok;
}

bool StorageExists(const char *path)
{
	struct stat st;
	return stat(path, &st) == 0;
}

void StorageMakeParents(const char *path)
{
	char buf[1024];
	snprintf(buf, sizeof buf, "%s", path);

	char *root = strstr(buf, ":/");
	char *p = root ? root + 2 : buf;

	while ((p = strchr(p, '/'))) {
		*p = '\0';
		mkdir(buf, 0777);
		*p++ = '/';
	}
}
