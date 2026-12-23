/* SPDX-License-Identifier: WTFPL */
/*
 * Copyright (c) 2026 SameBoy GC contributors.
 */

#ifndef SBGC_STORAGE_H
#define SBGC_STORAGE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "safe_file.h"

/* Everything SameBoy GC writes lives here on the boot device, next to the
 * .dol in Swiss's apps/ folder. */
#define SBGC_DATA_DIR "apps/sameboy-gc/"

typedef struct {
	const char *name;  /* mount name, e.g. "carda" (paths are "carda:/...") */
	const char *label; /* human-readable, e.g. "SD Gecko (Slot A)" */
	bool mounted;
} storage_device_t;

/* Mounts every storage device found: SD adapters/MMCE in slot A, slot B and
 * serial port 2, then GC Loader or FlippyDrive on the DVD interface (and the
 * embedded test disk in SBGC_TESTDISK builds). argv[0], if a loader passed
 * one, names the boot device ("dvd:" means whichever DVD-interface device is
 * mounted; a bare "/path", as cubeboot passes, means the FlippyDrive). */
void StorageInit(int argc, char **argv);

/* Unmounts everything and probes again (a card was inserted). */
void StorageRescan(void);

unsigned StorageDeviceCount(void);
const storage_device_t *StorageDevice(unsigned index);
unsigned StorageMountedCount(void);

/* The device we were started from, or the first mounted one; NULL if none.
 * Returned as a path prefix such as "carda:/". */
const char *StorageBootRoot(void);

/* Reads a whole file into a malloc'd buffer. Returns NULL on failure. */
uint8_t *StorageReadFile(const char *path, size_t *size, size_t max_size);
/* Writes a whole file and syncs it to the medium. Returns true on success. */
bool StorageWriteFile(const char *path, const void *data, size_t size);
bool StorageExists(const char *path);
/* mkdir -p for the directory part of a path ("carda:/a/b/file" makes a and a/b). */
void StorageMakeParents(const char *path);

#endif /* SBGC_STORAGE_H */
