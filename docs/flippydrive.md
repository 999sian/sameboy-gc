# FlippyDrive storage: protocol notes for SameBoy GC

Written 2026-12-19 while adding a FlippyDrive backend to SameBoy GC
(`source/flippy.c`, `source/flippy_proto.[ch]`). Clones and downloads of everything
below were made for this research (not part of this repo).

## Sources looked at, and their licences

| Source | What it gave | Licence | Used how |
|---|---|---|---|
| `OffBroadway/flippydrive` (official docs, be540bd, 2025-09-28) | Feature/version history only. Its `API.rst` ("libflippy API") and `di.rst` ("Disc Interface Commands") pages are **empty stubs**. There is no published libflippy. | no licence file | facts only |
| `emukidid/swiss-gc` `cube/swiss/source/devices/flippydrive/flippy.[ch]`, `deviceHandler-flippydrive.c` (bb71b93, 2026-12-12; the flippy code is by Extrems) | The only complete host-side implementation: command words, struct layouts, byte order, call sequences, detection, history (commits a0008df … 09ab593). | **GPL-2.0-or-later** | Read to learn the protocol. **No code copied.** Only interface facts (command numbers, field offsets, magic values, chunk sizes) were carried over. |
| `emukidid/swiss-gc` `source/util.c` `getExternalPath()`, `source/main.c` | Swiss passes FlippyDrive paths to launched DOLs as `dvd:/...` (`fldrv:/` → `dvd:`, the same as GC Loader). How the drive is detected at start-up. | GPL-2.0 | facts only |
| `OffBroadway/cubeboot` (main 0cd0d00) `cubeboot/source/loader.c` | cubeboot boots `/BOOT.DOL` etc. (or `default_program`) and sets argv[0] to that bare path with **no device prefix**. It also reads `<dol>.cli` for extra arguments. | GPL-2.0 | fact only |
| `TeamNotBroadway/Flippydrive-fw` (community decompilation of firmware 1.4.6) `main-ode/flippy.h`, `main-ode/ipc.c` | The firmware side of the same protocol, which confirms the Swiss reading: names for each sub-command, open mode (`FA_OPEN_ALWAYS`), readdir reply, no truncate. | **no licence** (all rights reserved by default) | read for facts only, nothing copied |
| `josephurban94/cubicle-gc`, `Roy-Meijer/gcremote` | Both carry modified copies of Swiss's `flippy.c` | GPL-3.0 | not used |
| `spencernorton/indigo` | Swiss fork | GPL-2.0 | not used |
| libogc2 (`extremscorner/libogc2` 17ad852, 2026-12-17 shallow clone, plus the installed headers) | **No FlippyDrive driver** (no "flippy" anywhere). It has `__io_gcode` (GC Loader, matched by `rel_date == 0x20196c64`) and the generic `DVD_{Read,Write}{Imm,Dma}AsyncPrio` custom-command calls a FlippyDrive driver needs (10 s per-command timeout). | libogc licence (zlib-style) | linked as usual |
| GCMM, Genesis Plus GX, FCE Ultra GX forks | No FlippyDrive file-API support found (GitHub code search for `flippy_open`, `FLIPPY_CMD_OPEN` and `0xB5 flippy` finds only Swiss and its copies). | — | — |

No permissively licensed implementation exists. SameBoy GC's `source/flippy*.c` is a
clean implementation written from the facts below, under the project's own licence.

## Detection

- Send a standard DVD **Inquiry** (`0x12`, 32-byte reply = libogc2 `dvddrvinfo`:
  `u16 rev_level, u16 dev_code, u32 rel_date, u8 pad[24]`). Every drive answers it,
  and libogc2's own GC Loader probe (`__gcode_Startup`) sends it too.
- `rel_date == 0x20220426`: FlippyDrive main firmware running ("ODE mode"). The file API is available.
- `rel_date == 0x20220420`: FlippyDrive is still in its boot stage. Swiss sends
  `0x12 ABADBEEF <magic>` boot commands to move it on. **SameBoy GC does not do this**
  (it doesn't happen when booted by cubeboot/Swiss, which have already done it).
- `rel_date` = a Nintendo date (`0x20010608`, `0x20010831`, `0x20020402`, `0x20020823`)
  while a FlippyDrive is in **Disc Mode / bypass**: the FlippyDrive is invisible. Swiss
  sends `0xDC E3F72BAB 72648977` (bypass exit) to bring it back, but only if its settings
  say a FlippyDrive is installed. **SameBoy GC does not do this**, because it would send an
  unknown command to a genuine Nintendo drive.
- `rel_date == 0x20196c64`: GC Loader.
- The firmware version is in `pad[0..7]`: `u32 flags; u8 major; u8 minor; u16 build:15, dirty:1`
  (PPC big-endian bitfield order: build = top 15 bits of the BE u16 at `pad+6`).
  Swiss packs it as `major<<24 | minor<<16 | build<<1` and requires **≥ 1.0.0**. It has
  quirks for 1.3.0–1.3.2 (byte-swapped `.fdi` sizes) and < 1.3.1 (`.fdi` exclusive open),
  and neither affects plain files.
- Safety rule (Swiss commit c62b8e0, "Prevent bricking GC Loader HW1 when attempting to
  browse FlippyDrive devices"): **never send any `0xB5` command unless the inquiry
  returned `0x20220426`.**
- With no drive at all the inquiry only fails at libogc2's 10 s timeout. Swiss polls the
  block asynchronously and gives up early if `DVD_LowGetCoverStatus()` says the lid is open.
  SameBoy GC polls the same way and gives up after its own 3 s deadline. It leaves the unanswered
  block for libogc2's timeout to finish, and doesn't queue a second probe behind it.

## Transport

All file commands are DI command `0xB5` (Swiss: "IPC"), sent with libogc2's custom-command
calls (each gets libogc2's 10 s timeout).

```
cmd word 0 = 0xB5 << 24 | handle << 16 | handle2 << 8 | sub    (sub = low 5 bits)
cmd word 1 = offset   (read/write)
cmd word 2 = length   (read/write)
```

| sub | name | DI transfer | afterwards |
|---|---|---|---|
| 0x00 | STATUS | DMA read 32 bytes → `file reply` | — |
| 0x01 | MOUNT h1,h2 (disc image) | immediate | no STATUS |
| 0x02 | RELOAD_CONFIG | | |
| 0x03 | NET_STATUS | | |
| 0x05 | RESET (`word1 = 0xAA55F641`) | immediate | FlippyDrive reboots |
| 0x06 | FS_INFO | DMA read 32: `u32 status, u64 free, u64 total` | |
| 0x07 | MKDIR | DMA write 288-byte `filestat` (name) | STATUS |
| 0x08 | READ h, offset, len | DMA read (32-byte multiple) | no STATUS |
| 0x09 | WRITE h, offset, len | DMA write `(len+31)&~31` bytes, `len` = real count (≤ 15872) | no STATUS |
| 0x0A | OPEN | DMA write 288-byte `filestat` (name, type, flags) | STATUS → handle, size |
| 0x0B | CLOSE h | immediate | STATUS |
| 0x0E | UNLINK | DMA write `filestat` (name) | STATUS |
| 0x0F | READDIR h | DMA read 288-byte `filestat` | result is inside |
| 0x10 | CONFIG_SET | | |
| 0x11 | FLASH_OPEN | as OPEN, internal flash (handle 64) | STATUS |
| 0x12 | FLASH_UNLINK | | STATUS |
| 0x13 | RENAME | DMA write two `filestat`s (576 bytes): old, new | STATUS |
| 0x14/0x15/0x18 | PRESENCE / REMOTE / NET_DISABLE (network) | | |

Other DI commands: `0xB4` boot status (256 bytes), `0xB3` DOL list, `0xDC` bypass,
`0x12 ABADBEEF magic` boot (`CAFE6969` boot, `DABFED69` update, `DECAF420` no-update).

### Structures (packed; multi-byte fields are **little-endian on the wire**)

The firmware is an RP2040 (ARM), and the host byte-swaps.

`file reply` (32 bytes), from STATUS:

| off | size | field |
|---|---|---|
| 0 | 4 | result (FatFs `FRESULT`) |
| 4 | 8 | size |
| 12 | 1 | handle |
| 13 | 1 | flags granted (`0x08` = writable) |
| 14 | 18 | padding |

`filestat` (288 bytes): the request body for OPEN/MKDIR/UNLINK/RENAME, and the READDIR reply:

| off | size | field |
|---|---|---|
| 0 | 256 | name: NUL-terminated. In requests, an absolute path from the card root (`/roms/x.gb`). In READDIR, the bare entry name. |
| 256 | 1 | type: 0 file, 1 dir, 0xFF unknown |
| 257 | 1 | open flags (OPEN only) |
| 258 | 8 | size |
| 266 | 4 | date (FAT `fdate`) |
| 270 | 4 | time (FAT `ftime`) |
| 274 | 4 | result (READDIR reply) |
| 278 | 1 | FAT attributes (`0x01` RO, `0x02` hidden, `0x04` system, `0x10` dir, `0x20` archive) |
| 279 | 9 | padding |

Open flags: `0x01` disable cache, `0x02` disable fast-seek, `0x04` disable DVD-speed
emulation, `0x08` write. Swiss's default is `0x07` for reading and `0x0F` for writing.

Results are FatFs `FRESULT`: 0 OK, 1 DISK_ERR, 2 INT_ERR, 3 NOT_READY, 4 NO_FILE, 5 NO_PATH,
6 INVALID_NAME, 7 DENIED, 8 EXIST, 9 INVALID_OBJECT, 10 WRITE_PROTECTED, 11 INVALID_DRIVE,
12 NOT_ENABLED, 13 NO_FILESYSTEM, 14 MKFS_ABORTED, 15 TIMEOUT, 16 LOCKED, 17 NOT_ENOUGH_CORE,
18 TOO_MANY_OPEN_FILES, 19 INVALID_PARAMETER.

Handles: 1..31 for microSD files and dirs, 64 for flash. Swiss closes them all at start-up
(CLOSE 1..64) to drop anything a previous program left open. SameBoy GC does the same for 1..31.

### Semantics

- **OPEN with the write flag = FatFs `FA_READ|FA_WRITE|FA_OPEN_ALWAYS`**: it creates a missing
  file and **never truncates**. Without the flag the open is read-only and the file must exist.
  There is no truncate command, so a shorter rewrite needs UNLINK, then OPEN.
- OPEN with `type = 1` opens a directory. READDIR returns one entry per call, and
  `name[0] == 0` means the end. Swiss skips `.`, `..` and `?`.
- There is no stat command. Swiss emulates it with a read-only OPEN (size from the reply),
  then a directory OPEN to tell directories apart.
- READ: 32-byte-aligned spans go straight into 32-byte-aligned buffers. The unaligned head
  and tail go through a 32-byte bounce buffer (reading a full 32 bytes at the tail offset).
- WRITE: at most 15872 bytes (`16384 - 512`) per command (before 2026-04 Swiss used 16352),
  with the DMA length rounded up to 32. Writing past EOF extends the file.
- On firmware 1.4.6, microSD file commands are forwarded to the ESP32 co-processor.
  Flash-handle commands are served by the RP2040 directly.

## Booting from FlippyDrive

- cubeboot (and "Boot Onboard DOL" in the bootloader menu) loads `/boot.dol` (or
  `default_program`) from the microSD with argv[0] = `"/BOOT.DOL"` (no device prefix).
  SameBoy GC treats a bare `/...` argv[0] as "the DVD-interface device" when the FlippyDrive is mounted.
- Swiss passes `dvd:/path/to.dol` for FlippyDrive (and for GC Loader). SameBoy GC maps
  `dvd:` to whichever DVD-interface device it mounted. It also accepts `fldrv:` and `flippy:`.

## Firmware versions

- File API: since 1.0.0 (Swiss's `FLIPPY_MINVER`; the first stable release was 2024-07-11).
- Stable releases: 1.0.0, 1.1.1, 1.2.2, 1.2.3, 1.3.0, 1.3.2, 1.4.0, 1.4.2. 1.4.3, 1.4.5 and 1.4.6 are pre-releases.
- 1.4.5/1.4.6: the docs say "creating folders on the microSD is broken" for *remote access*
  (FTP/SMB). It is not known whether DI MKDIR is affected. SameBoy GC uses MKDIR for `apps/sameboy-gc/`.

## Not verified (needs hardware)

Everything above comes from reading code. No FlippyDrive was available, and Dolphin cannot
emulate one: its DI answers the inquiry with a Nintendo date, or no drive at all. So Dolphin
only proves the "not present" path.

## Checks done for SameBoy GC (Dolphin 2609, 2026-12-19)

- Host unit test `make -C tests`: command words, record encoding/decoding, version
  packing and path mapping against hand-written bytes (ASan/UBSan, `-Wall -Wextra -Werror`).
- Dolphin, no disc: the lid reads open, so the probe returns at once and **no DVD command
  is sent at all**. The browser appears as quickly as before the change.
- Dolphin with a disc (a minimal GCM set as `Dolphin.Core.DefaultISO`): the log shows exactly
  **one `DVDLowInquiry`** per probe (start-up and each Rescan) and nothing else, so no
  `0xB5` command reaches an ordinary drive. Start-up time matches the build before the change.
