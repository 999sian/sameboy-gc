/* SPDX-License-Identifier: WTFPL */
/*
 * SameBoy GC: FlippyDrive microSD storage as a newlib device, "flippy:/".
 *
 * FlippyDrive replaces the disc drive and answers extra DVD-interface
 * commands (0xB5) that work on files: open, read, write, close, list a
 * directory, make a directory, delete and rename. That is file level, not
 * sector level, so this is a devoptab rather than a DISC_INTERFACE for libfat.
 * The wire format is in flippy_proto.[ch]; this file sends the commands.
 *
 * Safety: nothing here sends a FlippyDrive command until a DVD Inquiry has
 * answered with FlippyDrive's release date. Real Nintendo drives and GC
 * Loader only ever see that one standard Inquiry, and if nothing answers it
 * the probe gives up after PROBE_TIMEOUT_MS instead of waiting for libogc2's
 * 10-second timeout. Every later command also has libogc2's 10 s timeout.
 *
 * Copyright (c) 2026 SameBoy GC contributors.
 */

#include <errno.h>
#include <fcntl.h>
#include <malloc.h>
#include <string.h>
#include <unistd.h>
#include <limits.h>
#include <sys/iosupport.h>
#include <sys/syslimits.h>
#include <sys/stat.h>
#include <gccore.h>
#include <ogc/dvd.h>
#include <ogc/dvdlow.h>
#include <ogc/mutex.h>
#include <ogc/timesupp.h>

#include "flippy.h"

#define PROBE_TIMEOUT_MS 3000
#define DMA_PRIO 2
#define READ_CHUNK (64 * 1024) /* per command, well inside libogc2's 10 s timeout */
#define BOUNCE_SIZE 16384      /* >= FP_WRITE_CHUNK rounded up to 32 */

typedef struct {
	uint8_t handle;
	bool append;
	uint64_t size;
	uint64_t pos;
} fp_file_t;

typedef struct {
	uint8_t handle;
	char path[FP_PATH_MAX];
} fp_dir_t;

/* DMA buffers: 32-byte aligned and sized, so cache maintenance on them never
 * touches anything else. */
static uint8_t status_buf[FP_STATUS_SIZE] ATTRIBUTE_ALIGN(32);
static uint8_t stat_buf[2 * FP_STAT_SIZE] ATTRIBUTE_ALIGN(32);
static uint8_t *bounce;

/* The Inquiry block stays in flight if the drive never answers, so it can't
 * live on the stack. */
static dvdcmdblk probe_block;
static dvddrvinfo probe_info ATTRIBUTE_ALIGN(32);
static bool probe_pending;

static mutex_t lock = LWP_MUTEX_NULL;
static bool mounted;

/* ---- DVD-interface commands ---------------------------------------------- */

static bool cmd_imm(uint32_t w0, uint32_t w1)
{
	dvdcmdblk blk;
	dvdcmdbuf cmd = { w0, w1, 0 };
	return DVD_ReadImmPrio(&blk, cmd, NULL, 0, DMA_PRIO) >= 0;
}

static bool cmd_read(uint32_t w0, uint32_t w1, uint32_t w2, void *buf, uint32_t len)
{
	dvdcmdblk blk;
	dvdcmdbuf cmd = { w0, w1, w2 };
	return DVD_ReadDmaPrio(&blk, cmd, buf, len, DMA_PRIO) == (s32)len;
}

static bool cmd_write(uint32_t w0, uint32_t w1, uint32_t w2, const void *buf, uint32_t len)
{
	dvdcmdblk blk;
	dvdcmdbuf cmd = { w0, w1, w2 };
	return DVD_WriteDmaPrio(&blk, cmd, buf, len, DMA_PRIO) == (s32)len;
}

/* The result of the last OPEN, CLOSE, MKDIR, UNLINK or RENAME. */
static uint32_t read_status(fp_status_t *st)
{
	if (!cmd_read(fp_cmd_word(FP_SUB_STATUS, 0, 0), 0, 0, status_buf, FP_STATUS_SIZE)) {
		st->result = FP_TRANSPORT_ERR;
		return st->result;
	}
	fp_decode_status(status_buf, st);
	return st->result;
}

/* Sends a command whose body is one path record, then reads its status. */
static uint32_t path_command(uint8_t sub, const char *path, uint8_t type, uint8_t flags, fp_status_t *st)
{
	fp_status_t tmp;
	if (!st)
		st = &tmp;
	if (!fp_encode_path(stat_buf, path, type, flags)) {
		st->result = FP_INVALID_PARAMETER;
		return st->result;
	}
	if (!cmd_write(fp_cmd_word(sub, 0, 0), 0, 0, stat_buf, FP_STAT_SIZE)) {
		st->result = FP_TRANSPORT_ERR;
		return st->result;
	}
	return read_status(st);
}

static uint32_t fp_open(const char *path, uint8_t type, uint8_t flags, fp_status_t *st)
{
	uint32_t r = path_command(FP_SUB_OPEN, path, type, flags, st);
	if (r == FP_OK && (st->handle == 0 || st->handle > FP_MAX_HANDLE))
		st->result = r = FP_INT_ERR;
	return r;
}

static uint32_t fp_close(uint8_t handle)
{
	fp_status_t st;
	if (!cmd_imm(fp_cmd_word(FP_SUB_CLOSE, handle, 0), 0))
		return FP_TRANSPORT_ERR;
	return read_status(&st);
}

/* 32-byte-aligned spans go straight into the caller's buffer; an unaligned
 * head and a short tail go through the bounce buffer. */
static bool fp_pread(uint8_t handle, uint8_t *buf, uint32_t len, uint64_t off)
{
	while (len) {
		uint32_t misalign = -(uintptr_t)buf & 31;
		uint32_t n;
		if (!misalign && len >= 32) {
			n = len & ~31u;
			if (n > READ_CHUNK)
				n = READ_CHUNK;
			if (!cmd_read(fp_cmd_word(FP_SUB_READ, handle, 0), (uint32_t)off, n, buf, n))
				return false;
		} else {
			n = misalign && misalign < len ? misalign : len; /* < 32 */
			if (!cmd_read(fp_cmd_word(FP_SUB_READ, handle, 0), (uint32_t)off, 32, bounce, 32))
				return false;
			memcpy(buf, bounce, n);
		}
		buf += n;
		off += n;
		len -= n;
	}
	return true;
}

static bool fp_pwrite(uint8_t handle, const uint8_t *buf, uint32_t len, uint64_t off)
{
	while (len) {
		uint32_t n = len < FP_WRITE_CHUNK ? len : FP_WRITE_CHUNK;
		uint32_t padded = (n + 31) & ~31u;
		memcpy(bounce, buf, n);
		memset(bounce + n, 0, padded - n);
		if (!cmd_write(fp_cmd_word(FP_SUB_WRITE, handle, 0), (uint32_t)off, n, bounce, padded))
			return false;
		buf += n;
		off += n;
		len -= n;
	}
	return true;
}

/* ---- newlib device --------------------------------------------------------- */

static int fail(struct _reent *r, uint32_t result)
{
	r->_errno = fp_errno(result);
	return -1;
}

static bool to_device_path(struct _reent *r, const char *path, char *out)
{
	if (fp_device_path(path, out, FP_PATH_MAX))
		return true;
	r->_errno = ENAMETOOLONG;
	return false;
}

static int dev_open(struct _reent *r, void *fileStruct, const char *path, int flags, int mode)
{
	fp_file_t *f = fileStruct;
	char p[FP_PATH_MAX];
	if (!to_device_path(r, path, p))
		return -1;

	int acc = flags & O_ACCMODE;
	fp_status_t st;
	uint32_t res;

	LWP_MutexLock(lock);
	if (acc == O_RDONLY) {
		res = fp_open(p, FP_TYPE_FILE, FP_OPEN_DEFAULT, &st);
	} else {
		/* Opening for write never truncates and always creates, so the
		 * O_CREAT, O_EXCL and O_TRUNC rules are done here. */
		fp_status_t probe;
		bool exists = fp_open(p, FP_TYPE_FILE, FP_OPEN_DEFAULT, &probe) == FP_OK;
		if (exists)
			fp_close(probe.handle);

		if (exists && (flags & O_CREAT) && (flags & O_EXCL))
			res = FP_EXIST;
		else if (!exists && !(flags & O_CREAT))
			res = probe.result == FP_OK ? FP_NO_FILE : probe.result;
		else if (exists && (flags & O_TRUNC) && path_command(FP_SUB_UNLINK, p, 0, 0, &st) != FP_OK)
			res = st.result;
		else
			res = fp_open(p, FP_TYPE_FILE, FP_OPEN_DEFAULT | FP_OPEN_WRITE, &st);

		if (res == FP_OK && !(st.flags & FP_OPEN_WRITE)) {
			fp_close(st.handle);
			res = FP_WRITE_PROTECTED;
		}
	}
	LWP_MutexUnlock(lock);

	if (res != FP_OK)
		return fail(r, res);

	f->handle = st.handle;
	f->size = st.size;
	f->pos = 0;
	f->append = (flags & O_APPEND) != 0;
	return 0;
}

static int dev_close(struct _reent *r, void *fd)
{
	fp_file_t *f = fd;
	LWP_MutexLock(lock);
	uint32_t res = fp_close(f->handle);
	LWP_MutexUnlock(lock);
	return res == FP_OK ? 0 : fail(r, res);
}

static ssize_t dev_read(struct _reent *r, void *fd, char *ptr, size_t len)
{
	fp_file_t *f = fd;
	if (f->pos >= f->size)
		return 0;
	if (len > f->size - f->pos)
		len = f->size - f->pos;

	LWP_MutexLock(lock);
	bool ok = fp_pread(f->handle, (uint8_t *)ptr, len, f->pos);
	LWP_MutexUnlock(lock);
	if (!ok)
		return fail(r, FP_DISK_ERR);

	f->pos += len;
	return len;
}

static ssize_t dev_write(struct _reent *r, void *fd, const char *ptr, size_t len)
{
	fp_file_t *f = fd;
	if (f->append)
		f->pos = f->size;
	if (f->pos + len > UINT32_MAX) {
		r->_errno = EFBIG;
		return -1;
	}

	LWP_MutexLock(lock);
	bool ok = fp_pwrite(f->handle, (const uint8_t *)ptr, len, f->pos);
	LWP_MutexUnlock(lock);
	if (!ok)
		return fail(r, FP_DISK_ERR);

	f->pos += len;
	if (f->pos > f->size)
		f->size = f->pos;
	return len;
}

static off_t dev_seek(struct _reent *r, void *fd, off_t pos, int dir)
{
	fp_file_t *f = fd;
	int64_t base;
	switch (dir) {
		case SEEK_SET: base = 0; break;
		case SEEK_CUR: base = f->pos; break;
		case SEEK_END: base = f->size; break;
		default: r->_errno = EINVAL; return -1;
	}
	if (base + pos < 0) {
		r->_errno = EINVAL;
		return -1;
	}
	f->pos = base + pos;
	return f->pos;
}

static void fill_stat(struct stat *st, bool dir, uint64_t size, uint8_t attributes)
{
	memset(st, 0, sizeof *st);
	st->st_mode = dir ? S_IFDIR | 0777 : S_IFREG | ((attributes & FP_ATTR_READONLY) ? 0444 : 0666);
	st->st_nlink = 1;
	st->st_size = dir ? 0 : size;
	st->st_blksize = 512;
	st->st_blocks = (st->st_size + 511) / 512;
}

static int dev_fstat(struct _reent *r, void *fd, struct stat *st)
{
	fp_file_t *f = fd;
	fill_stat(st, false, f->size, 0);
	return 0;
}

static int dev_stat(struct _reent *r, const char *path, struct stat *st)
{
	char p[FP_PATH_MAX];
	if (!to_device_path(r, path, p))
		return -1;
	if (!strcmp(p, "/")) {
		fill_stat(st, true, 0, 0);
		return 0;
	}

	/* There's no stat command: try the path as a file, then as a directory. */
	fp_status_t fs;
	LWP_MutexLock(lock);
	uint32_t res = fp_open(p, FP_TYPE_FILE, FP_OPEN_DEFAULT, &fs);
	bool dir = false;
	if (res == FP_OK) {
		fp_close(fs.handle);
	} else if (fp_open(p, FP_TYPE_DIR, 0, &fs) == FP_OK) {
		fp_close(fs.handle);
		dir = true;
		res = FP_OK;
	}
	LWP_MutexUnlock(lock);

	if (res != FP_OK)
		return fail(r, res);
	fill_stat(st, dir, fs.size, 0);
	return 0;
}

static int simple_path_command(struct _reent *r, uint8_t sub, const char *path)
{
	char p[FP_PATH_MAX];
	if (!to_device_path(r, path, p))
		return -1;
	LWP_MutexLock(lock);
	uint32_t res = path_command(sub, p, 0, 0, NULL);
	LWP_MutexUnlock(lock);
	return res == FP_OK ? 0 : fail(r, res);
}

static int dev_unlink(struct _reent *r, const char *name)
{
	return simple_path_command(r, FP_SUB_UNLINK, name);
}

static int dev_mkdir(struct _reent *r, const char *path, int mode)
{
	return simple_path_command(r, FP_SUB_MKDIR, path);
}

static int dev_rename(struct _reent *r, const char *old_name, const char *new_name)
{
	char from[FP_PATH_MAX], to[FP_PATH_MAX];
	if (!to_device_path(r, old_name, from) || !to_device_path(r, new_name, to))
		return -1;

	LWP_MutexLock(lock);
	fp_status_t st;
	if (!fp_encode_path(stat_buf, from, 0, 0) || !fp_encode_path(stat_buf + FP_STAT_SIZE, to, 0, 0))
		st.result = FP_INVALID_PARAMETER;
	else if (!cmd_write(fp_cmd_word(FP_SUB_RENAME, 0, 0), 0, 0, stat_buf, 2 * FP_STAT_SIZE))
		st.result = FP_TRANSPORT_ERR;
	else
		read_status(&st);
	LWP_MutexUnlock(lock);

	return st.result == FP_OK ? 0 : fail(r, st.result);
}

static int dev_fsync(struct _reent *r, void *fd)
{
	/* No flush command: the drive commits a file when it is closed. */
	return 0;
}

static DIR_ITER *dev_diropen(struct _reent *r, DIR_ITER *dirState, const char *path)
{
	fp_dir_t *d = dirState->dirStruct;
	if (!to_device_path(r, path, d->path))
		return NULL;

	fp_status_t st;
	LWP_MutexLock(lock);
	uint32_t res = fp_open(d->path, FP_TYPE_DIR, 0, &st);
	LWP_MutexUnlock(lock);
	if (res != FP_OK) {
		fail(r, res);
		return NULL;
	}
	d->handle = st.handle;
	return dirState;
}

static int dev_dirreset(struct _reent *r, DIR_ITER *dirState)
{
	fp_dir_t *d = dirState->dirStruct;
	fp_status_t st;
	LWP_MutexLock(lock);
	fp_close(d->handle);
	uint32_t res = fp_open(d->path, FP_TYPE_DIR, 0, &st);
	LWP_MutexUnlock(lock);
	if (res != FP_OK)
		return fail(r, res);
	d->handle = st.handle;
	return 0;
}

static int dev_dirnext(struct _reent *r, DIR_ITER *dirState, char *filename, struct stat *filestat)
{
	fp_dir_t *d = dirState->dirStruct;
	fp_stat_t e;

	LWP_MutexLock(lock);
	do {
		if (!cmd_read(fp_cmd_word(FP_SUB_READDIR, d->handle, 0), 0, 0, stat_buf, FP_STAT_SIZE)) {
			e.result = FP_TRANSPORT_ERR;
			break;
		}
		fp_decode_stat(stat_buf, &e);
	} while (e.result == FP_OK && e.name[0] && fp_skip_entry(e.name));
	LWP_MutexUnlock(lock);

	if (e.result != FP_OK)
		return fail(r, e.result);
	if (!e.name[0]) {
		r->_errno = ENOENT; /* end of directory */
		return -1;
	}

	strncpy(filename, e.name, NAME_MAX);
	filename[NAME_MAX] = '\0';
	if (filestat)
		fill_stat(filestat, e.type == FP_TYPE_DIR || (e.attributes & FP_ATTR_DIRECTORY), e.size, e.attributes);
	return 0;
}

static int dev_dirclose(struct _reent *r, DIR_ITER *dirState)
{
	fp_dir_t *d = dirState->dirStruct;
	LWP_MutexLock(lock);
	uint32_t res = fp_close(d->handle);
	LWP_MutexUnlock(lock);
	return res == FP_OK ? 0 : fail(r, res);
}

static const devoptab_t flippy_devoptab = {
	.name         = FLIPPY_DEVICE,
	.structSize   = sizeof(fp_file_t),
	.open_r       = dev_open,
	.close_r      = dev_close,
	.write_r      = dev_write,
	.read_r       = dev_read,
	.seek_r       = dev_seek,
	.fstat_r      = dev_fstat,
	.stat_r       = dev_stat,
	.unlink_r     = dev_unlink,
	.rename_r     = dev_rename,
	.mkdir_r      = dev_mkdir,
	.dirStateSize = sizeof(fp_dir_t),
	.diropen_r    = dev_diropen,
	.dirreset_r   = dev_dirreset,
	.dirnext_r    = dev_dirnext,
	.dirclose_r   = dev_dirclose,
	.fsync_r      = dev_fsync,
	.rmdir_r      = dev_unlink, /* the drive's delete removes empty directories too */
	.lstat_r      = dev_stat,
};

/* ---- detection and mounting ----------------------------------------------- */

fp_drive_t FlippyProbe(uint32_t *version)
{
	if (version)
		*version = 0;

	/* An earlier Inquiry that nothing answered is still in libogc2's queue
	 * until its own timeout ends it; don't stack another behind it. */
	if (probe_pending) {
		s32 state = DVD_GetCmdBlockStatus(&probe_block);
		if (state != DVD_STATE_END && state != DVD_STATE_FATAL_ERROR && state != DVD_STATE_CANCELED)
			return FP_DRIVE_NONE;
		probe_pending = false;
	}

	DVD_Init();

	u64 start = gettime();
	s32 cover;
	while ((cover = DVD_LowGetCoverStatus()) == DVD_COVER_RESET) {
		if (diff_msec(start, gettime()) > PROBE_TIMEOUT_MS)
			return FP_DRIVE_NONE;
		usleep(1000);
	}
	if (cover == DVD_COVER_OPEN)
		return FP_DRIVE_NONE;

	DVD_Reset(DVD_RESETNONE);

	memset(&probe_info, 0, sizeof probe_info);
	if (!DVD_InquiryAsync(&probe_block, &probe_info, NULL))
		return FP_DRIVE_NONE;
	probe_pending = true;

	/* Poll rather than wait, so a missing drive costs PROBE_TIMEOUT_MS, not
	 * libogc2's 10 s command timeout. The block is left queued (not
	 * cancelled): libogc2 finishes it with its timeout and a drive reset. */
	for (;;) {
		s32 state = DVD_GetCmdBlockStatus(&probe_block);
		if (state == DVD_STATE_END)
			break;
		if (state == DVD_STATE_FATAL_ERROR || state == DVD_STATE_CANCELED) {
			probe_pending = false;
			return FP_DRIVE_NONE;
		}
		if (diff_msec(start, gettime()) > PROBE_TIMEOUT_MS || DVD_LowGetCoverStatus() == DVD_COVER_OPEN)
			return FP_DRIVE_NONE;
		usleep(1000);
	}
	probe_pending = false;

	fp_drive_t drive = fp_classify_drive(probe_info.rel_date);
	if (version && drive == FP_DRIVE_FLIPPY)
		*version = fp_version_from_inquiry(probe_info.pad);
	return drive;
}

bool FlippyMount(uint32_t version)
{
	if (mounted)
		return true;
	if (version < FP_MIN_VERSION)
		return false;

	if (lock == LWP_MUTEX_NULL && LWP_MutexInit(&lock, false) < 0)
		return false;
	if (!bounce && !(bounce = memalign(32, BOUNCE_SIZE)))
		return false;

	LWP_MutexLock(lock);
	/* Drop anything a previous program left open; then check that the card
	 * can be listed. */
	for (unsigned h = 1; h <= FP_MAX_HANDLE; h++)
		fp_close(h);

	fp_status_t st;
	bool ok = fp_open("/", FP_TYPE_DIR, 0, &st) == FP_OK;
	if (ok)
		fp_close(st.handle);
	LWP_MutexUnlock(lock);

	if (!ok || AddDevice(&flippy_devoptab) < 0)
		return false;
	mounted = true;
	return true;
}

void FlippyUnmount(void)
{
	if (!mounted)
		return;
	RemoveDevice(FLIPPY_DEVICE ":");
	mounted = false;
}
