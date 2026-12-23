# Developing SameBoy GC

Requires devkitPPC, libogc2, libansnd (`libogc2-libansnd`), ppc-libsodium, devkitARM (for the GBA controller program in Open GameBoy Player's `frontend/gba/`) and RGBDS (for SameBoy's boot ROMs).

```sh
git submodule update --init   # SameBoy and Open GameBoy Player
make
```

This produces `sameboy-gc.dol`.

The presentation layer is **libgcfrontend**, which lives in Open GameBoy
Player (`third_party/open-gameboy-player/frontend`) and is shared with it:
the VI modes, the emgba GX pipeline, frame interpolation, colour profiles,
the OSD, controller input, the GBA controller program, the menu drawing and
the settings tables. `make` builds it into `build/gcfrontend/` with SameBoy
GC's own optimisation flags (so `-flto` inlines it as before). Its API is in
its [README](../third_party/open-gameboy-player/frontend/README.md).

Development options:

- `make ROM=path/to/game.gb` embeds a ROM and starts it straight away (saves then go in `apps/sameboy-gc/` on the boot device as `embedded.sav`, if there is one).
- `make TESTDISK=path/to/fat.img` embeds a FAT image and mounts it as `ram:/`, for emulators without an SD adapter such as Dolphin. Writes go to RAM and are lost at exit. Test builds also list non-ROM files in the browser, with their sizes.
- `GBP_CFLAGS=-DGBP_SIMULATE=2` (1 for GBA mode) builds in a simulated Game Boy
  Player, which offers Game Boy Player mode in Dolphin with a test pattern (D-pad
  moves the square, L/R stretch, A plays a tone).
- `EXTRA_CFLAGS=-DSBGC_BENCH` with `ROM=...`: a benchmark build. It runs the game through the whole frontend
  without waiting for vsync and prints the emulated frame rate over the USB Gecko.
  `-DSBGC_TEST_MOVIE='"ram:/path"'` plays a movie as soon as the game loads.
  `-DSBGC_TEST_SETTINGS='\"profile=speedrun,osd=fps\"'` applies `settings.ini` lines
  (comma-separated) after the file's. `-DSBGC_TEST_MENU_AT=600` opens the in-game menu at frame
  600 and logs the menu's quad count over the USB Gecko (the overlay holds 1200; the Picture
  settings page uses 363), and with it `-DSBGC_TEST_SETTINGS_PAGE=2` opens that settings page
  instead, for screenshots. Measured this way in Dolphin with Tobu: 123.6 fps with the
  GX picture path (Standard, or High-Fidelity as shipped), 97.5 fps with the CPU writer
  (`colour_output = cpu`, any colour space), so it costs about 2.2 ms a frame there.
- `EXTRA_CFLAGS="-DSBGC_SCAN_MODE=SCAN_240P -DSBGC_VI_TIMING=TIMING_GB"` (also `SBGC_CLOCK2X`, `SBGC_SIZE2X`; values from `source/settings.h`) changes the video defaults used without a `settings.ini`. `-DSBGC_MEM_DEBUG` shows the free main RAM and the rewind history held. `-DSBGC_VI_DEBUG` overlays the VI mode, its refresh rate measured against the OS timer, the SI poll register and controller 1's state on the game.
- `python3 tools/vi_custom_timings.py --table` derives the Game Boy-rate timing records in `vi_rice.c` and lists their rates.

Host-side unit tests (the FlippyDrive wire format, the controller port to SGB player
mapping, run-ahead and rewind) run with `make -C tests`. The run-ahead tests need Tobu and uCity
(`tobu.gb` and `ucity.gbc` in the folder `TESTROMS=` names), the boot ROMs from a `make`
and RGBDS for `tests/lag/`, a ROM that shows A presses two frames late. `RA_FRAMES=6000`
runs the full 6000-frame check, `RW_FRAMES=` sets the rewind test's length (3000).
`-DSBGC_RUN_AHEAD=n` in `EXTRA_CFLAGS` sets the default run-ahead, and
`-DSBGC_REWIND=n` the default rewind length (0 off, 1–4 = 10, 20, 30, 60 s). `tests/sgb_mlt/` is a small SGB multiplayer test ROM
(`make -C tests/sgb_mlt`, needs RGBDS): it asks for four players and shows each player's
buttons as a row of boxes.
