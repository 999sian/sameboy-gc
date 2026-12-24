# Feature parity

SameBoy GC aims for feature parity with desktop SameBoy, plus the useful
extras from Game Boy Interface (GBI). This file tracks it.

Status: ✅ done · 🔄 in progress · 📋 planned · ⛔ not possible on GameCube (reason given)

## Desktop SameBoy

| Feature | Status | Notes |
|---|---|---|
| Models: DMG-B, MGB, CGB-E, AGB, SGB, SGB2 | ✅ | Auto picks CGB or DMG from the header |
| Model revisions (CGB-0…E, AGB-A/B, SGB PAL) | ✅ | GBC revision CGB-0…E (CGB-0 boot ROM built too), GBA revision AGB or Game Boy Player (SameBoy has no AGB-B; desktop offers the same two). SGB PAL is a Model choice |
| Auto-select SGB for SGB-enhanced games | ✅ | SGB2. Setting decides SGB+CGB games (CGB default) |
| SGB borders, palettes, multiplayer (MLT_REQ) | ✅ | Border modes never/SGB/always. Ports 1–4 = players. Big-endian border fix in emu.c |
| SGB sound effects (SNES APU) | ⛔ upstream | SameBoy has no SNES APU emulation. Listed as a known limitation |
| Boot ROMs (all models) | ✅ | Built from SameBoy's sources |
| Battery saves | ✅ | `.sav` beside the ROM |
| Save states | ✅ | Ten slots, `.s1`–`.s9` and `.s0` as on desktop. Desktop states load and ours load on desktop: needed `-DGB_BIG_ENDIAN=` (defs.h picked its byte-order macros before gb.h set it, so BESS blocks, RTC data and SGB data were stored in the wrong order) |
| RTC (MBC3, HuC3, TPP1), set from the GameCube clock | ✅ | Timekeeping compiled in. Real-time clock setting: sync to the console clock (default) or accurate. `.sav` RTC data now moves between PC and GameCube |
| Rewind | ✅ | Our own, on run-ahead's snapshot (`rewind_ring.c`): one whole state, plus per-frame backward deltas of the changed 32-bit words, with no key frames. 10/20/30/60 s, hold a button (C-left), muted. **On by default (30 s).** Recording costs 2.8% (uCity) and 1.1% (Tobu) in Dolphin, against 22–54% for SameBoy's `GB_set_rewind_length` (now compiled out). 30 s takes about 1 MB (3.6 MB for a scrolling SGB test ROM), in ARAM, with about 1 MB of main RAM. Without ARAM it uses main RAM, with the 3 MB free-RAM guard. Exact: the host test replays frames bit for bit after rewinds, across cartridge RAM writes, the RTC and SGB. Not undone: SameBoy's global random generator, which only feeds the SGB jingle's noise and the Camera's sensor noise. No rewind during movie playback |
| Cheats (Game Genie, GameShark) and cheat search | ✅ | SameBoy's cheats; `.cht` beside the ROM in desktop format. Cheat search is our own (SameBoy's needs the debugger). Free while no cheat is on; about 5% with cheats active |
| Turbo / fast-forward and slow motion | ✅ | 2×/3×/4×/unlimited, hold or toggle, frameskip (undrawn frames, as many as fit per displayed frame), sound muted or sped up. Slow motion 0.5×/0.25×. `>> 3x` on screen, through the batch 3 OSD (shown with the OSD setting off too) |
| Colour correction modes | ✅ | |
| DMG palettes: presets | ✅ | grey, DMG, MGB, GBL |
| DMG palettes: custom | ✅ | SameBoy's 14 themes, plus Custom: colours in settings.ini or a desktop `.sbp` file |
| Light temperature | ✅ | |
| Frame blending (LCD ghosting) | ✅ | SameBoy's Simple and Accurate modes, in linear light as its shader does |
| Audio high-pass filter mode, interference volume | ✅ | |
| Button remapping, turbo buttons | ✅ | A, B, Select, Start, turbo A/B and the hotkeys bindable to any button or C-stick direction |
| Screenshots (PNG) | ✅ | `apps/sameboy-gc/screenshots/` on the boot device |
| Audio recording (WAV) | ✅ | `apps/sameboy-gc/recordings/`, written by a background thread |
| Rumble | ✅ | |
| Accelerometer (MBC7, Kirby Tilt 'n' Tumble) | 📋 | Analogue stick |
| Game Boy Printer, saving PNGs | 📋 | |
| Link cable between two emulated Game Boys | 📋 | Needs speed headroom (two cores) |
| Infrared between two emulated GBCs | 📋 | |
| Workboy | 📋 | GameCube ASCII keyboard controller |
| Game Boy Camera | 📋 | No camera on GameCube. Load an image file instead |
| GBS music player | 📋 | |
| ISX ROM format | 📋 | |
| Debugger | 📋 later | Possible over USB Gecko |
| Shader filters | ✅ partly | emgba GX filters. SameBoy's GLSL shaders don't apply |

## Game Boy Interface extras

| Feature | Status | Notes |
|---|---|---|
| Custom VI timings (59.73 Hz), HD, 960i, 54 MHz clock, double width, quasi-interlace | ✅ | |
| Filters (scale2x, eagle, etc.) and dithering | ✅ | emgba, plus our own Scale3x filter and Sharp bilinear scaler |
| Frame interpolation (time-weighted blending) | ✅ | `interpolation` = off/auto/on. GBI's algorithm (notes 07 §2) over emulated frames, blended on the GPU with emgba's `gx_prescale.c`; the game keeps 59.73 Hz at any display rate |
| Colour profiles (Gambatte and GBA matrices) | ✅ | `colour_profile`, `profile_intent`: all of emgba's/GBI's profiles. A profile replaces SameBoy's colour correction (switched off while one is chosen) |
| Strobe (black frame insertion) | ✅ | `strobe`; offered only at ≥ 2× the Game Boy rate (54 MHz 119 Hz modes). Needs real hardware to judge |
| Picture offset, scaled size, cropped size, border | ✅ | `offset_x`/`offset_y` (VI position), `scaled_size` (whole lines per pixel), `cropped_size`, `picture_border` |
| On-screen display | ✅ | `osd` = off/messages/fps: messages, emulated fps, speed % and draw rate. Off by default. Also draws the hotkey feedback (fast-forward, rewind, slow motion, REC, screenshot), which shows even when off |
| Profiles: Standard / Speedrun / High-Fidelity, display presets, Custom | ✅ | `profile`, `display` (libgcfrontend `presets.c`). Choosing one sets a bundle of ordinary settings; changing any of them shows *Custom*. 13 display presets (GCVideo, CRT/VGA, component HDTV, OSSC, OSSC + Carby, XRGB-mini, RetroTINK 4K/5X, RetroGEM SDR/HDR, Vision), each citing its notes |
| GBI SR: input viewer, frame counter | ✅ | `input_viewer` (off, or five positions) is drawn into the picture from the keys the game saw; `frame_counter` shows frames and m:ss.cc since load or reset |
| GBI SR: SOCD cancelling | ✅ | `socd` = neutral: Left+Right and Up+Down from different sources cancel; one D-pad reporting both passes through (the "relaxed" rule) |
| GBI SR: 48 ms audio buffer | ✅ | `audio_buffer` = low: 32 ms held ready, plus up to 16 ms in the DSP's queue |
| GBI SR: poll rate, delay-video, vfilter/gamma, blend, delay-reset | ✅ | `poll` (vsync, 100–1000 Hz, auto 2x at 120 Hz), `video_buffers` (0 races the beam, 1 default, 2 queues), `vfilter` (pass, 2:1, deflicker, scanlines, hybrid: a two-pass copy per line parity, which Dolphin can't emulate and so falls back to one pass there), `blend` (one-pole 75/50/25 %), `reset_hold` (63/73 frames held off) |
| GBI HF: colour spaces, chroma siting, CPU writer | ✅ | `colourspace` ycc601/ycc709 on the GX path (709 by pre-compensating the picture: nearly right; exact with the CPU writer); rgb709, ycc2020, rgb2020, hlg601, hlg2020 and `chroma_location` through `colour_output` = cpu, a 32768-entry table and integer line replication into the XFB. Off by default; it skips the GX filters and costs emulation time (see README) |
| GBI `.cli` importer | ✅ | Settings → Import GBI .cli file: maps `--format`, `--scan-mode`, `--colorspace`, `--output-matrix`, `--chroma-location`, `--delay-video`, `--delay-reset`, `--poll`, `--vfilter`, `--gamma`, `--blend`, `--osd-input`, `--profile`, `--scaler`, `--filter`, `--dither`, ... and lists what was ignored |
| ROM SHA-1 | ✅ | In-game menu, for speedrun verification |
| TAS movie playback | ✅ | In-game menu → Play movie: GBI input logs (`.txt`, `.gz`, sub-frame timing) and BizHawk `.bk2`. No recording yet |
| Run-ahead (input-lag hiding, as RetroArch) | ✅ | 1–3 frames. Exact: the real Game Boy is never rewound. A speed guard lowers N when the console can't keep up. Off for the Game Boy Camera |
| Game Boy Player hardware | 🔄 | Game Boy Player mode, through Open GameBoy Player's libgbp (see below). ROM files can't run on it |

## Game Boy Player (Open GameBoy Player)

Game Boy Player mode runs the cartridge in the Game Boy Player on the real
hardware. The driver, `libgbp`, and the standalone `open-gameboy-player.dol`
live in the Open GameBoy Player submodule (`third_party/open-gameboy-player`).
Nothing here has run on a real Game Boy Player yet (its
`docs/hardware-tests.md` is the checklist). A simulated one
(`GBP_CFLAGS=-DGBP_SIMULATE=2`) tests everything above the bus in Dolphin,
and Dolphin's own mGBA-backed Game Boy Player (`HSPDevice=2`) gave a smoke
test with a homebrew GBA ROM: picture, sound rate and keys.

Both programs draw through **libgcfrontend** (Open GameBoy Player's
`frontend/`): the VI modes, the emgba pipeline, interpolation, colour
profiles, OSD, controller input (GBA included), menus and settings tables.
A picture feature added there reaches both.

| Feature | SameBoy GC | Open GameBoy Player app | Notes |
|---|---|---|---|
| Detection (echo/complement probe) at start and on rescan | ✅ | ✅ | Leaves ARAM intact and answers in about 10 µs without a Game Boy Player (checked in Dolphin) |
| Picture: 240x160 frames through the video pipeline | ✅ | ✅ | Filters, scalers, dithering, 59.73 Hz modes |
| Sound: PWM decode, pitch follows the measured rate | ✅ | ✅ | 65536 Hz from the GBA's clock |
| Keys, including L/R | ✅ | ✅ | L/R are kept from the GBA in GB mode, so its stretch toggle never runs (the app has a setting to pass them) |
| Reset and power | ✅ | ✅ | Off for at least a second, as with the Start-up Disc. The Reset button and B+X+Start hold the power off while held; in the app, B+X+Start for 0.5 s exits |
| GBA sleep (stop mode) | ✅ | ✅ | Woken at once with L+R+Select, then L+R |
| Sound decoder window (512/256 GBA cycles) and stream choice | Auto | ✅ setting | To settle on hardware |
| Game Boy crop (160x144 out of the GBA frame) | ✅ in-game menu | ✅ setting | Auto crops in GB mode unless the GBA is stretching |
| GB/GBC vs GBA cartridge shown | ✅ | ✅ | GB vs GBC can't be told apart (no such bit) |
| Temporal interpolation (as in Game Boy Interface Standard Edition) | ✅ | ✅ | The `interpolation` setting: blends the frames by their libgbp arrival times (`gbp_interp`) |
| Profiles and the Speedrun / High-Fidelity options | ✅ | ✅ | The same settings in both (libgcfrontend `tables.h`, `presets.c`); High-Fidelity uses the CPU writer by default only in the app, where it costs nothing that matters |
| Crop-auto (GBI HF: only the black lines go) | ✅ crop "Black lines only" | ✅ `gb_crop = lines` | 240x144 while the lines above and below are black |
| Cartridge taken out while on: power cut, on again with the next one | ✅ | ✅ | `cart_watch`, off by default until the cartridge signal has been measured on hardware; both programs count how often it goes away |
| Reset hold (GBI's `--delay-reset`) | ✅ | ✅ | `reset_hold`: the GBA stays off for 63 or 73 frames and until Reset is let go |
| Colour profiles (Game Boy Interface, Gambatte, GBA, GBA SP, GBC, ...) | ✅ | ✅ | The `colour_profile` setting, as for emulated games |
| In-game menu | ✅ L+R | ✅ X or L+R | The game keeps running |
| Settings saved | game settings | ✅ `open-gameboy-player/settings.ini` | SameBoy GC's crop setting isn't saved yet |
| GBA multiboot / "GBP utilities" (upload a GBA program, dumper RPC) | 📋 | 📋 | The link tunnel is in libgbp (`gbp_link_send`, `on_link`); the multiboot protocol isn't yet |
| Rumble (GBP enhancement handshake) | 📋 | ✅ | Tested with a simulated Game Boy Player, not yet on real hardware |
| TAS movies, screenshots, overlays | 📋 OSD only | 📋 | The OSD (fps, messages) shows in Game Boy Player mode too; movies are for emulated games |

## GameCube hardware and boot

| Feature | Status | Notes |
|---|---|---|
| GC pad, WaveBird, N64 pad, bongos, wheel | ✅ | |
| GBA as controller (link cable) | ✅ | Own GBA program (MIT; now in libgcfrontend's `frontend/gba/`). Tested in Dolphin with a stand-in BIOS |
| SD Gecko, SD2SP2, MMCE, GC Loader | ✅ | Untested on hardware |
| FlippyDrive | ✅ | flippy:/ (firmware 1.0.0+). Untested on hardware |
| 480i / 240p / 480p, component cable | ✅ | |
| Boot packages (.dol + .cli, GC Loader boot.iso, .gci, etc.) | 📋 | |

## Beyond GBI

These items are ranked.

| Feature | Status | Notes |
|---|---|---|
| Live menu with Standard / Speedrun / High-Fidelity presets in one DOL | ✅ | GBI's top complaint for 11 years. Both programs; see above |
| One app for real carts and ROM files | ✅ | Game Boy Player mode via libgbp. Untested on hardware |
| Video clock locked to the GBP's frame timing (no tearing or drift) | 🔄 | In Open GameBoy Player as *Lock to Game Boy Player*, off by default; not yet tried on real hardware |
| Wii build | 📋 | GBI can't run on a Wii |
| Save states, rewind, fast-forward and run-ahead for ROM files | ✅ |  |
| State thumbnails ("Memories") | 📋 | |
| Per-game profiles (ROM checksum or cart header) | 📋 | Open GameBoy Player has per-game settings, with the game picked by hand |
| Versioned releases, stable defaults, GBI `.cli` importer | 🔄 | The importer is done |
| Colour science: per-model "original display", colour-blind filters, `.cube` LUTs, linear-light scaling | 📋 | |
| Full remapping, per-button turbo, first-run display wizard | 📋 | Remapping is done |
| Capture: network stream + PC receiver, "save last N seconds" input, GBI movies in emulation and on carts | 📋 | Movie playback ✅ |
| Speedrun extras GBI lacks: frame counter, timer | ✅ | `frame_counter`: frames and time since reset |
