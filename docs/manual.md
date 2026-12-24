# SameBoy GC manual

## Controls and storage

SameBoy GC starts in a ROM browser. `.gb`, `.gbc`, `.sgb` and `.zip` files are listed. It finds:

- SD cards in an SD Gecko or SD adapter in memory-card slot A or B (`carda:`, `cardb:`), or an SD2SP2 in serial port 2 (`sd:`)
- MMCE devices in any of those ports
- a GC Loader (`dvd:`), FAT or exFAT
- a FlippyDrive's microSD card (`flippy:`), through FlippyDrive's own file commands. This needs FlippyDrive firmware 1.0.0 or later, running in its normal mode. A FlippyDrive in Disc Mode (bypass) can't be seen. FlippyDrive support was written from the protocol and hasn't been tried on a real FlippyDrive yet. See [docs/flippydrive.md](flippydrive.md).

To find out what is on the disc-drive port, SameBoy GC sends one standard drive-information request, which every drive answers. It sends FlippyDrive commands only to a FlippyDrive that has identified itself, so Nintendo drives and GC Loaders never see them. With no drive, or the lid open, the check gives up within 3 seconds.

| Where | Button | Does |
|---|---|---|
| Menus | D-pad / stick | move |
| | A | open / choose |
| | B | back |
| | L / R | page up / down |
| | Start | settings (from the browser) |
| | Left / Right | change a setting or the save-state slot |
| In game | **L + R together**, or **R + Z** | open the in-game menu (pauses the game and sound) |
| | Reset button, or B + X + Start | reset the game (held: hold it in reset) |
| | X / Y | turbo A / turbo B |
| | C-stick right | fast-forward (hold, or toggle: see settings) |
| | C-stick left | rewind (hold) |
| | C-stick down | slow motion (hold) |
| | C-stick up | save a screenshot |
| At power-on | hold B | use 480i this time, whatever the scan-mode setting |

Game Boy controls: A and B as labelled, Start, Z = Select, D-pad or stick. L and R aren't Game Boy buttons, so the menu combo never reaches the game. The Input settings rebind A, B, Select, Start, the turbo buttons and the hotkeys to any GameCube button or C-stick direction (and add one for starting and stopping an audio recording). With L or R bound, holding both still opens the menu instead.

## Cover art and application updates

Press **Z** in a ROM folder or choose **Artwork and updates** on the device list. With a Broadband Adapter and the paired PC companion running, Grid, Details and List + art automatically download missing covers as you browse and save them on the boot card. Plain List skips downloads. The [companion guide](companion.md) explains how to prepare custom or Libretro artwork, use offline SD files, pair a Broadband Adapter and install signed builds of SameBoy GC and OpenGameBoy Player.

## Library and quick settings

Press **Y** in the browser or choose **Recent and favourites** from the device list. The library remembers eight recent games and up to sixteen favourites. Press **X** on a ROM to add or remove a favourite. On a GBA or N64 controller use Select or Z. Left and Right jump between initials in a directory. GB, GBC, SGB and ZIP labels reflect file extensions.

On **Continue playing**, A starts the ROM with its normal battery save. Z (Select on a linked GBA) loads the most recently modified state when available. The timestamp comes from the storage device. New states have a small preview in a separate `.thumb` file. Press A again to overwrite an occupied slot, or B to cancel.

**Quick** applies a picture setup with A. Original LCD adds a light trail, Pixel Perfect chooses nearest sampling at 2x, CRT adds scanlines, Low Latency shortens audio buffering, Smooth Motion interpolates frames, and High Fidelity uses the direct CPU writer. L and R move to the detailed settings. The Quick choices leave the hardware model and console refresh rate alone.

## Game Boy Advance as a controller

A GBA on the GameCube–GBA link cable, in any controller port, works as a controller. Switch it on with no cartridge in, or hold Start + Select as it starts with one in. SameBoy GC sends it a small controller program within a second or two, and the GBA shows "SameBoy GC controller" and its player number (its port). A, B, Select, Start and the D-pad are the Game Boy's own buttons. **L + R together** opens the in-game menu, and in the menus the GBA works like a pad (D-pad, A, B, Start, with L / R as page up / down). Plugging in, unplugging and switching the GBA off and on again are all handled; the program is sent again whenever the GBA is waiting for one. Its source is in Open GameBoy Player's `frontend/gba/` (see `tests/gba-link/` for testing it in Dolphin).

The in-game menu is a panel over the dimmed game: Resume, Reset, Save state and Load state (Left/Right choose one of ten slots), Cheats, Screenshot / Record / Movie on one row, Settings, and Quit to ROM browser. It shows the game's name, the time, a line about the selected item and the buttons to press. Settings is in pages (Quick, Profiles, Video, Picture, Game Boy, Controls, Sound, More), switched with L and R, and its help line says what each setting does and when it takes effect.

## Desktop SameBoy features

- **Rewind**: hold C-stick left to step back in time, silently (`<< 12 s` on screen). It is on by default with 30 seconds of history; *Rewind length* also offers 10, 20 or 60 seconds, or off. See [Rewind](#rewind) for how it works and what it costs (about 1–3% in Dolphin). No rewind while a TAS movie plays.
- **Fast-forward**: 2×, 3×, 4× or unlimited, holding the button or toggling it. Frames in between aren't drawn, so the speed is limited only by the CPU: SameBoy GC runs as many as fit in each frame the TV shows and steps down when one is missed, so a speed the CPU can't reach runs as fast as it can. The sound is muted or played sped up. The speed reached shows on screen (`>> 3x`). Fast-forwarded frames are recorded for rewind too, at the same small cost per frame.
- **Slow motion**: 0.5× or 0.25× while held, pitched down as on desktop.
- **Cheats** (in-game menu): add Game Genie (`ABC-DEF`, `ABC-DEF-GHI`) and GameShark (`01VVAAAA`) codes, switch each on or off, or all of them. **Cheat search** narrows work RAM, cartridge RAM and HRAM down by value, changed, unchanged, increased or decreased, and turns a result into a cheat. Cheats are free while none is on; with some on, emulation is about 5% slower.
- **Screenshots** are 160x144 PNGs (256x224 with an SGB border), and **audio recordings** are 48 kHz WAVs, as on desktop.
- **Real-time clock**: MBC3, HuC3 and TPP1 clocks follow the GameCube's clock (*Sync to console clock*), or count emulated time (*Accurate*).

## Game Boy Player mode

With a Game Boy Player under the GameCube, the device list offers **Game Boy
Player**. It runs the cartridge in the Game Boy Player on the real hardware and
shows its picture through SameBoy GC's video modes and filters, plays its sound
and sends it your controller's keys (L and R too in GBA mode; L + R together
open the menu). The in-game menu has Reset, Power, a **Game Boy crop** (in GB
mode, show only the 160x144 Game Boy picture) and Settings. The game keeps
running while the menu is open. The console's Reset button or B + X + Start
resets the GBA: it is off for as long as you hold it, and for at least a second.

**Live diagnostics** shows the incoming frame and audio rates, skipped frames and audio restarts. **Match cartridge LCD** optionally selects GBC colour for GB mode or GBA colour for GBA mode. The hardware only reports those two modes. Use the GX writer for colour profiles. After signal loss, video resumes when frames return. Reset while the signal is missing reconnects and restarts the cartridge.

Confirm Power off and wait for the power-off indication before changing cartridges, or hold Reset while you do. The Player keeps running in the menu until powered off.

**Cartridge watch** (Settings, Controls) cuts the Player's power when the cartridge has been out for half a second, or when one is put into an empty slot, while it is on; it comes on again by itself once a cartridge is in. It is off at first, because it needs a cartridge whose signal is steady: if the signal goes away for longer than half a second by itself, the game starts again in the middle of play. If it was back within a second, that happens only once, and the watch then stops until the next start. On or off, Live diagnostics counts: *cart out 3x, 25ms, irq 1* means that the console saw the cartridge as taken out three times, for 25 ms at most, with one interrupt. It hasn't been tried on real hardware yet.

What it can and can't play:

- **Game Boy and Game Boy Color cartridges** run in the GBA's GB mode, including
  GB flash carts with their own SD card (such as the EverDrive GB).
- **Game Boy Advance cartridges** run too.
- **ROM files** from an SD card or GC Loader **can't** run on the Game Boy Player
  in GB mode: only the cartridge-slot switch puts the GBA in GB mode, and the only
  software way in, GBA multiboot, works in GBA mode only. SameBoy GC plays ROM
  files by emulating the Game Boy on the GameCube instead.

The driver comes from [Open GameBoy Player](../third_party/open-gameboy-player), a
separate free Game Boy Player program in the spirit of Game Boy Interface. The
picture extras below (frame interpolation, colour profiles, strobe, geometry and the
on-screen display) apply in Game Boy Player mode too. The current build has not been tested on a real Game Boy Player; the
[hardware checklist](../third_party/open-gameboy-player/docs/hardware-tests.md)
lists what to check.

## Files

Battery saves, save states, settings and the library are first written to a second file beside them (`.new`) and read back. Then the file itself is written and checked, and the `.new` is deleted, so keep room for a second copy. If the power goes or the card refuses to write, the next start has the old version or the new one, and the next try works. A failed battery write retries after a quiet interval. Quitting with an unresolved failure requires confirmation. A game whose save can't be read doesn't start, because it would soon write a new save over it: check the card and press A again. Library paths are stored in `apps/sameboy-gc/library.txt` on the boot device.

- **Battery saves**: `<rom name>.sav` beside the ROM (for `game.zip`, `game.sav`). They are written a few seconds after the game last changes its save RAM, when the in-game menu opens, on reset and on quitting. Each write is skipped if the contents haven't changed.
- **Save states**: `<rom name>.s1` … `.s9` and `.s0` beside the ROM, in SameBoy's format. They load in desktop SameBoy and desktop states load here.
- **Cheats**: `<rom name>.cht` beside the ROM, in desktop SameBoy's format (desktop's files load here and ours load on desktop).
- **Screenshots** and **audio recordings**: `apps/sameboy-gc/screenshots/` and `apps/sameboy-gc/recordings/` on the boot device, named after the game and the console's date and time.
- **Palettes**: `apps/sameboy-gc/palettes/<name>.sbp`, desktop SameBoy palette files, for the Custom DMG palette.
- **Settings**: `apps/sameboy-gc/settings.ini` on the boot device: the device the DOL was loaded from, if the loader says so, otherwise the first device found. Swiss's `dvd:` means the GC Loader or FlippyDrive. A bare path such as `/boot.dol`, which is what FlippyDrive's cubeboot passes, means the FlippyDrive. It is plain `key = value` text and is only rewritten when a setting changes. It also remembers the last folder and ROM.

## Settings

| Setting | Values | Takes effect |
|---|---|---|
| Profile | Standard, Speedrun, High-Fidelity (*Custom* once a setting differs; see Profiles below) | at once (video mode settings: next launch) |
| Display preset | None, GCVideo HDMI 480p, GCVideo HDMI HD 4:4:4, CRT monitor (VGA) strobe, Component to HDTV, OSSC 240p, OSSC 360p, OSSC + Carby, XRGB-mini, RetroTINK-4K, RetroTINK-5X + Carby, RetroGEM SDR, RetroGEM HDR (HLG), Datapath Vision capture | as Profile |
| Scan mode | Auto, 480i, 240p, 480p, 480i field-rendered, 480i quasi-interlace, 960i | next launch (480p and 960i need a component cable; fall back to 480i) |
| Refresh rate | Auto, Game Boy 59.73 Hz, GB at NTSC line rate, Console's own, NTSC, PAL-60, PAL, PAL-M, NTSC-50, HD Game Boy 59.73 Hz, HD 60/50/48 Hz | next launch |
| 54 MHz clock | Auto, Off, On | next launch |
| Double width | Auto, Off, On | next launch |
| Aspect ratio | Auto, 4:3, 16:9 | next launch |
| Screen size | Default, Normal, Full, Stretch | at once |
| Filter | None, Blend, Deflicker, Accumulate, Scale2xEx, Scale2x+, Scale2x, Eagle2x, Scan2x, Scale3x (Scale2x with a Super Game Boy border) | at once |
| Scaler | Nearest, Bilinear, Area, Box, Sharp bilinear (whole-pixel enlargement up to 3x, then a thin blended edge) | at once |
| Dither | None, Threshold, Bayer, Cluster | at once |
| Frame interpolation | Off, Auto (not at 59.73 Hz), On | at once |
| Blend (LCD trail) | Off, 0.75 (light), 0.5, 0.25 (heavy) | at once |
| Colour profile | Off, sRGB, Gambatte, Game Boy Advance, GBA SP, Game Boy Color, GBI, Hi-colour (VBA), higan, Nintendo DS, Palm, PSP | at once |
| Profile intent | Perceptual, Relative, Saturation, Absolute (shown with a colour profile) | at once |
| Strobe (BFI) | Off, On (shown in 120 Hz modes only) | at once |
| Picture offset X / Y | −32…+32 VI pixels / −16…+16 lines | at once |
| Scaled size | Screen size, 1x–5x | at once |
| Cropped size | Full, 704x480, 640x480, Title-safe (90%), Game Boy screen | at once |
| Picture border | Off, On | at once |
| Video buffering | 0: racing (may tear), 1: next retrace, 2: one queued | at once |
| Copy filter | Auto (deflicker in 480i), Pass-through, 2:1 line average, Deflicker, Scanlines, Hybrid scanlines | at once |
| Colour space | YCbCr BT.601, YCbCr BT.709 (nearly right through GX, less so with the Saturation intent; exact with the CPU writer), and with the CPU writer: RGB limited, YCbCr BT.2020, RGB BT.2020, HLG via BT.601, HLG YCbCr BT.2100 | at once |
| Picture writer | GX (filters, interpolation), CPU (exact colour) | at once |
| Chroma siting | Left, Centre, Right (shown when the CPU writer is used) | at once |
| On-screen display | Off, Messages, Messages + fps | at once |
| Input viewer | Off, Bottom, Top left, Top right, Bottom left, Bottom right | at once |
| Frame counter | Off, On | at once |
| Model | Auto, DMG, Pocket, CGB, AGB, SGB, SGB2, SGB (PAL) | on reset or the next ROM |
| Auto: SGB+CGB on | Game Boy Color, Super Game Boy 2 | on reset or the next ROM |
| Border | Never (crop), SGB only, Always | at once |
| Colour correction | SameBoy's modes | at once |
| DMG palette | Greyscale, DMG green, Pocket, Light, SameBoy's 14 themes, Custom | at once |
| GBC revision | CPU CGB 0, A, B, C, D, E | on reset or the next ROM |
| GBA revision | CPU AGB A (GBA), CPU AGB A (Game Boy Player) | on reset or the next ROM |
| Real-time clock | Sync to console clock, Accurate | at once |
| Light temperature | -10 (cool) … +10 (warm) | at once |
| Frame blending | Off, Simple, Accurate | at once |
| Rewind length | Off, 10, 20, 30 seconds (default), 1 minute | at once (drops the history) |
| Fast-forward speed | 2x, 3x, 4x, Unlimited | at once |
| Fast-forward button | Hold, Toggle | at once |
| Fast-forward sound | Mute, Sped up | at once |
| Slow motion | 0.5x, 0.25x | at once |
| Rumble | On, Off | at once |
| Run-ahead | Off, 1, 2, 3 frames | at once |
| Opposite directions | Off (both reach the game), Neutral (cancel) | at once |
| Controller polling | Auto (about 1000 Hz), Once a field, 1000 … 100 Hz | at once |
| Reset hold | Off, 63 frames, 73 frames (as the Start-up Disc) | at once |
| Cartridge watch | Off, On (shown with a Game Boy Player attached) | at once |
| Game Boy A, B, Select, Start, Turbo A, Turbo B, Fast-forward, Rewind, Slow motion, Screenshot, Audio recording | None, A, B, X, Y, Z, Start, L, R, C up/down/left/right | at once |
| Turbo rate | 30, 15, 10, 7.5 Hz | at once |
| High-pass filter | Off, Accurate, Preserve waveform | at once |
| Interference | 0–100% | at once |
| Sound buffer | Normal (40 ms held ready), Low (32 ms) | at once |

The Custom DMG palette is the `custom_palette` line in `settings.ini`: four or five colours as
`RRGGBB` (darkest to lightest, the fifth for the screen when it's off), or the name of a `.sbp`
file in `apps/sameboy-gc/palettes/`.

## Profiles

The **Profile** setting sets a bundle of the ordinary settings at once, after Game Boy
Interface's three editions. Change any of them afterwards and the menu
shows *Custom*; the settings themselves are what's saved. They are the same in Open GameBoy
Player (both come from libgcfrontend's `presets.c`).

| | Standard (default) | Speedrun | High-Fidelity |
|---|---|---|---|
| Frame interpolation | Off | Off | Off |
| Refresh rate | Auto | Game Boy 59.73 Hz | Game Boy 59.73 Hz |
| Video buffering, copy filter | 1, Auto | 1, Pass-through | 1, Pass-through |
| Blend | Off | Off | Off |
| Polling | 1000 Hz | 1000 Hz | 1000 Hz |
| Opposite directions | Off | Neutral | Neutral |
| Sound buffer | Normal | Low | Low |
| Reset hold | Off | 73 frames | Off |
| Input viewer, frame counter | Off | Bottom, On | Off |
| Colour profile | Off (SameBoy's correction) | sRGB | sRGB |
| Colour space, siting, writer | BT.601, centre, GX | BT.601, centre, GX | BT.601, centre, GX |
| Scaler, dither | Area, Threshold | Area, None | Nearest, None |
| Run-ahead, frame blending | (left alone) | Off, Off | Off, Off |

The video mode settings (refresh rate) take effect at the next launch, as always.

The **Display preset** sets what a display chain needs (scan mode, refresh rate, double width,
colour space, ...): GCVideo at 480p or HD, a CRT or
VGA monitor, a component HDTV, the OSSC (with or without a Carby), the XRGB-mini, the
RetroTINK 4K and 5X, the RetroGEM in SDR or HDR (HLG), and Vision. The profile leaves the
display preset's settings alone. The presets are in `presets.c`.

**Import GBI .cli file...** (top of the settings menu) reads a Game Boy Interface `.cli` file and
maps what it can onto these settings; the screen after lists each argument, applied (`+`) or
ignored (`-`) and why. A `gbisr-*` or `gbihf-*` file selects the Speedrun or High-Fidelity profile
first, as those editions' defaults.

Speedrun and High-Fidelity notes:

- The **input viewer** is drawn into the picture (so captures show it) from the keys the game saw
  after cancelling; the **frame counter** counts emulated frames since the game was loaded or reset.
  The in-game menu shows the ROM file's **SHA-1** for verification.
- **Reset hold** (GBI's `--delay-reset`) keeps the game in reset for that many frames after Reset is
  pressed, and until it is let go, as the Game Boy Player Start-up Disc does.
- **Copy filter** Scanlines and Hybrid use a second copy for the odd lines (GBI SR's two-pass copy);
  Dolphin ignores the copy's field bits, so there they fall back to the even lines' taps.
- **Picture writer CPU** writes the Game Boy picture straight into the framebuffer as GBI HF
  does: exact 4:4:4 where whole pixel pairs come from one Game Boy pixel, and the colour spaces
  the GX copy can't make. It skips filters, interpolation and colour profiles, and is only used
  without a menu open. It costs emulation time (see [development](development.md)), so no
  profile turns it on here; in Open GameBoy Player it is High-Fidelity's default.

## Run-ahead

Run-ahead hides the game's own input lag, as RetroArch's does. Most games
take a frame or two to show the effect of a button press. With run-ahead at N
frames, each displayed frame runs the real Game Boy for one frame, with sound
and no picture, and then a copy of it for N more frames with the same buttons.
The copy is silent and has no side effects. Only its last frame is shown. A
press then shows up N frames sooner. Set N to the game's lag: more than that
gains nothing and can make the picture jitter, because the copy guesses the
buttons stay as they are.

The copy is refreshed from the real Game Boy by copying memory, so the real
Game Boy is never rewound. Sound, saves and the game itself are exactly as
with run-ahead off. `make -C tests` checks this against a plain run, frame by
frame and sample by sample.

Run-ahead costs speed: N extra frames per frame, plus about 0.1–0.15 ms to
take the copy (a save state plus a load state takes 0.33–0.78 ms). In
Dolphin, over the first 600 frames from boot, with
`tools/runahead-bench/bench.sh`:

| Game | Off | 1 | 2 | 3 |
|---|---|---|---|---|
| uCity (CGB) | 85 fps | 51 | 37 | 29 |
| Tobu (DMG) | 116 fps | 74 | 55 | 44 |

On `tests/lag/lag.gb`, which shows a press two frames late, a press shows up
2 frames late with run-ahead off, 1 frame late at 1, and in the first frame
drawn after it at 2 and 3, in Dolphin as in the host test.

Full speed is 59.73 fps. When the console can't keep up, run-ahead lowers N
by itself, and the settings menu shows it as, say, "2 frames (max 1
frame)". It tries the full setting again when the setting changes or a game
loads, and raises N again once there is room to spare. It pauses during
fast-forward, slow motion and rewind. Run-ahead is off for the Game Boy
Camera, whose sensor noise the copy would disturb. On Super Game
Boy models every frame is drawn, because the SGB's screen freeze needs the
last picture, so run-ahead costs a little more there.

## Rewind

Rewind is built on run-ahead's snapshot (`source/snapshot.c`): a Game Boy's
whole state is its SameBoy struct plus RAM, VRAM, cartridge RAM and the SGB's
data, copied with `memcpy` rather than serialised as a save state.
`source/features/rewind_ring.c` keeps one full copy of that state, as of the
last frame, and for every frame before it a backward delta: the 32-bit words
the frame changed, with their old values. Each frame it compares the Game Boy
with the copy word by word, eight at a time, and stores only the words that
differ. Cartridge RAM is compared only after the game writes it. A few large
fields that restoring never takes back are skipped: the boot ROM, the borrowed
SGB border, the cheat table, and the printer's buffer while no printer is
connected. SGB screen buffers, which change all over in scrolling games, are
packed 2 bits a pixel. Stepping back writes the old values into the copy, and
restoring copies it into the Game Boy. Restoring keeps everything that belongs
to the frontend rather than the game: buffers, callbacks, settings, cheats and
the borrowed border. There are no key frames. The newest state is always whole,
and the oldest frames simply drop off the end.

Deltas average a few hundred bytes a frame. Holding 30 seconds takes about
0.6–0.9 MB for uCity and 1.2–1.4 MB for Tobu Tobu Girl, depending on play. SGB
games that scroll take more: the SGB test ROM below takes 3.6 MB. The history is kept in ARAM, the DSP's 16 MB, which nothing
else uses while an emulated game runs. Only the newest 256 KiB chunk is in main
RAM, and a full chunk goes to ARAM by DMA in the background. Rewind uses about
1 MB of main RAM in all. ARAM is left alone while no game is loaded, and Game
Boy Player mode, which uses the ARAM DMA engine, runs only then. If ARAM can't
be used, the chunks go in main RAM, and the oldest are dropped if free memory
falls under 3 MB.

Recording costs about one comparison of the state per frame (Dolphin,
`EXTRA_CFLAGS=-DSBGC_BENCH`, 1800 draws after 600 of warm-up, 30 s of history
held throughout):

| Game | Rewind off | Rewind 30 s | Cost | Recording | Delta |
|---|---|---|---|---|---|
| uCity (CGB) | 164.0 fps | 159.4 fps | 2.8% | 175 µs/frame | 335 bytes/frame |
| Tobu Tobu Girl | 125.0 fps | 123.6 fps | 1.1% | 91 µs/frame | 771 bytes/frame |

With rewind off, the speed is the same as before rewind was rebuilt. (SameBoy's
own rewind, which saved a whole state each frame, cost 22–54%. The core is now
built without it, `GB_DISABLE_REWIND`.)

Rewind is exact: rewinding to a frame and playing the same buttons again gives
the same pictures and sound, sample for sample, as the first time. `make -C
tests` checks this (`tests/rewind_test.c`) with Tobu on DMG, CGB and SGB2, uCity
on CGB, and `tests/rtcsram/`, a test ROM whose picture and sound depend on its
real-time clock and cartridge RAM, on DMG, CGB, SGB2 and SGB. Each runs with the
history in main RAM and in an ARAM-like store that finishes its copies late, and
with the clock counting emulated time and following the host clock. Each run
rewinds both straight back, up to the whole history, and the way the button
does it, and checks every frame. Run-ahead runs alongside and must match too.
One thing can't be taken back: SameBoy's random number generator is global, not
part of the Game Boy. It feeds only the noise in the SGB's start-up jingle and
the Game Boy Camera's sensor, so after a rewind those come out different.

## Super Game Boy

**Model: Auto** reads the cartridge header. Games marked as Super Game Boy-enhanced
(`0x146` = `0x03` with the old licensee code `0x33` at `0x14B`, which is what a real SGB
checks) run on a **Super Game Boy 2**, which clocks the Game Boy at its own 4.194304 MHz
(the first SGB runs 2.4% fast, see below). Other games run on a Game Boy Color if they are
CGB-capable (`0x143` bit 7), otherwise on a DMG. Games that are both SGB-enhanced and
CGB-capable run on the Game Boy Color unless **Auto: SGB+CGB on** is set to *Super Game Boy 2*;
CGB-only games (`0x143` = `0xC0`) always run on the Game Boy Color. The SGB, SGB2 and SGB (PAL)
models can still be chosen by hand for any game.

**Border**: *SGB only* shows the 256x224 SNES picture with the game's border on SGB models.
It fills the height of the screen at the default screen size (2x in 480-line modes, 1:1 in
240p, the same share of the screen in PAL, HD and 960i modes), with square pixels like the
rest of SameBoy GC. *Never* crops it away and shows the 160x144 game alone at the usual
Game Boy size. *Always* also gives DMG and CGB games a border: SGB-enhanced games get their
own SGB border (SameBoy runs the game as an SGB in the background to fetch it, which pauses
the start of the game, typically a second or two, but over ten seconds if the game never
sends a border), others a plain one. The SGB's colour palettes and
attribute effects work whatever the border setting. (`source/emu.c` works around two SameBoy
byte-order bugs on big-endian machines such as the GameCube: SGB border tiles and attribute
files, and the built-in borders of the *Always* mode.)

**Multiplayer**: when an SGB game asks for 2 or 4 players (`MLT_REQ`), controller port 1 is
player 1, port 2 player 2 and so on. Every controller in a port counts (GameCube pad,
WaveBird, DK Bongos, steering wheel, N64 pad, GBA on the link cable). With one player, or
on other models, every port drives the one Game Boy, as before. The L+R menu combo works
from any port.

**Speed**: the first Super Game Boy runs the Game Boy 2.4% fast (4.295 MHz from the SNES
clock, 61.17 frames a second; SGB PAL 1.5% fast, 60.61). SameBoy GC shows each emulated
frame once, so with the *Game Boy 59.73 Hz* refresh rate an SGB game runs at 59.73 frames a
second, exactly like on an SGB2 or a Game Boy, with no dropped or repeated frames. Its sound
is slowed to match and stays in sync, so it plays 2.4% (about 0.4 semitone) lower than on a
real SGB. This is what most emulator frontends do with a fixed display rate. On 60 Hz
timings the game runs at the display's rate in the same way.

**Sound effects**: SGB games can play SNES sound effects and music through the `SOUND` and
`SOU_TRN` commands, run by the SNES's SPC700 sound processor. SameBoy emulates the SGB's
picture side at a high level and has no SPC700 or SNES APU, so these commands are ignored:
the Game Boy's own sound plays, but SNES-side sound effects (for example the extra effects in
*Kirby's Dream Land 2* or *Donkey Kong*) and music sent with `SOU_TRN` are silent. The SGB
intro jingle is synthesised by SameBoy and does play.

## Video modes

The VI modes are those of Game Boy Interface (GBI), set up with libogc-rice's VI code
(`vi_rice.c` in the shared frontend, see below).

- **Refresh rate** picks the timing (GBI's `--format`). *Game Boy 59.73 Hz* is NTSC-like
  timing retimed so the TV refreshes at the Game Boy's own 59.7275 Hz: exactly (59.7276 Hz)
  in 240p and 480p, 59.71 Hz in 480i, 59.72 Hz in 960i. Every Game Boy frame is then shown
  once, with no dropped or repeated frames. *GB at NTSC line rate* keeps NTSC's 15.734 kHz
  line rate and adds lines instead, for scalers that insist on it (59.74 Hz in 240p/480p).
  *HD* timings are for digital video adapters (GCVideo and similar): 720i/360p, 540p and
  1080i at 60, 50 or 48 Hz, or the Game Boy's rate. *Auto* uses the Game Boy rate for 240p
  and 480p and the console's own standard otherwise (and on 50 Hz PAL consoles).
- **Scan mode** *Auto* (the default) is 480p when the console's progressive scan setting is on
  or Swiss was showing 480p when it started SameBoy GC, and a component or digital cable (GCVideo
  reports one) is in; 480i otherwise. A GameCube can't ask the TV what it takes, so this follows
  what was already on screen. Hold B at power-on for plain 480i.
- **Aspect ratio** *Auto* (the default) is 16:9 with 480p, 960i or HD timing, which only modern
  TVs take, and 4:3 with 480i and 240p (likely a CRT), as emgba and GBI do. The game picture
  and the menus both follow it: on 16:9 the menu text is drawn 12 pixels wide instead of 16 so
  the TV's stretch brings it back to shape. Set it by hand if the TV is set otherwise.
- **Scan mode**: 480i deflickers a double-field picture; *field-rendered* draws each field;
  *quasi-interlace* shows whole frames over both fields (30 Hz, like PSF; two Game Boy frames
  per picture); *960i* is interlace at 31 kHz (1080i with HD timing).
- **54 MHz clock** (clock2x) and **Double width** (size2x, 1440 samples per line). *Auto*
  is the standard signal: 27 MHz and 720 samples a line in 15 kHz modes (240p, 480i), as
  games and Swiss send, and 54 MHz in 31 kHz ones (480p, 960i). GBI's default turns both on
  in 15 kHz modes when a component or digital cable is reported; set both to *On* for
  that. It needs GCVideo-DVI 3.0 or later: older GCVideo firmware, GCVideo Lite and some
  TVs show no picture. The 54 MHz clock without double width doubles a 15 kHz mode's
  refresh rate (120 Hz); the frontend then draws every other refresh.

Hold B at power-on to start in plain 480i (27 MHz, the console's own timing), whatever is
saved, if the picture doesn't show.

The picture is laid out for the source size: 160x144 for a Game Boy, 256x224 with an SGB
border. *Default* screen size fills 3/4 of the screen height with a Game Boy picture and
448/480 of it with a 256x224 one; *Normal*, *Full* and *Stretch* scale either to the screen.

## Picture extras

These follow Game Boy Interface's picture options. All are off by default,
and nothing they need is drawn or computed while they are off.

- **Frame interpolation** (GBI's Standard Edition interpolation). The game runs at its own
  rate (59.73 Hz; 61.17 Hz on SGB1), and each display refresh blends the Game Boy frames of the previous refresh
  interval, each weighted by how long it was current (a box filter in time, in linear light,
  on the GPU; the shared frontend's `interp.c`). Without it, the game runs one frame per display refresh:
  0.35 % fast at NTSC's 59.94 Hz, and 16 % slow at PAL's 50 Hz. With it, the game keeps its
  own speed, and motion stays smooth instead of judder from dropped or repeated frames. *Auto* turns it on whenever the display rate isn't the Game
  Boy's own. At *Game Boy 59.73 Hz* timing every frame is shown once, so there is nothing to
  blend. The emulator's speed is unchanged: if it can't keep up, the game slows down as before.
  In Game Boy Player mode the GBA's frames are blended by when they actually arrived, as on GBI.
  While it is on, desktop SameBoy's *Frame blending* (an LCD ghosting effect) is not applied,
  and fast-forward's undrawn frames are left out of the blend. With *Run-ahead* on, the picture
  is run-ahead's frame alone (the real frames under it aren't drawn), so interpolation then
  only keeps the game at its own speed.
- **Colour profile** (GBI's `--profile`, emgba's colour matrices and transfer curves) models a
  particular screen: the GBA, GBA SP and GBC LCDs, Gambatte's and VBA's corrections, the DS,
  PSP and so on. A profile replaces SameBoy's own **colour correction**, which is switched off
  while one is chosen (both model the same LCD, so applying both would correct twice). With the
  profile *Off*, SameBoy's colour correction applies as usual. **Profile intent** picks the
  white point and level handling, as GBI's `--profile-intent`: *perceptual* also maps the
  screen's black and white levels, *saturation* keeps the colours unmixed.
- **Strobe** inserts a black frame after every picture (GBI High-Fidelity's black frame
  insertion), for sharper motion on CRTs and low-persistence displays. It needs a refresh
  rate of twice the Game Boy's, so it is only offered in the 120 Hz modes (54 MHz clock on,
  double width off, 240p).
- **Picture offset** moves the whole picture on the TV (VI position, GBI's
  `--format=offset=H:V`), to centre it on a CRT. It adds to the console's own display offset
  from the IPL settings.
- **Scaled size** sets the picture to whole lines per Game Boy pixel (GBI's
  `--format=scaled-size`), overriding Screen size: 1x is 144 lines (one per pixel), so 3x
  fills 432 of 480i's lines and 1x in 240p is pixel-exact. **Cropped size** limits the
  visible window (GBI's `--format=cropped-size`): 704 or 640 VI pixels wide, the 90 %
  title-safe area, or just the Game Boy's 160×144 screen (which hides an SGB border).
  **Picture border** keeps 1/16 of the height clear above and below the picture (GBI's
  `--format=border`); with Screen size, the picture shrinks to fit.
- **On-screen display** shows short messages (state saved or loaded, movie playing or
  stopped) and, optionally, the emulated frame rate, the speed as a percentage of the Game
  Boy's and the display's draw rate. Feedback for the hotkeys (screenshot saved, recording,
  the rewind / fast-forward / slow-motion status and `REC`) shows even with it off.

## TAS movies

*Play movie...* in the in-game menu opens a file browser (starting beside the ROM). Choosing a
movie resets the game and plays the movie's inputs in place of the controllers'. The OSD
shows *Movie playing* and then *Movie stopped* when the inputs run out. *Stop movie* in the
same menu stops it early. Loading a state, resetting or quitting also stops it.

- **Game Boy Interface input logs** (`.txt`, or gzipped `.txt.gz` / `.gz`): one
  `TIME KEYS` line per change, both hexadecimal. TIME counts Game Boy Player audio blocks
  (4096 a second, 1024 Game Boy cycles) from power-on, and KEYS is the GBA key mask (A, B,
  Select, Start, Right, Left, Up, Down from bit 0; L and R are ignored). Inputs change
  mid-frame at that resolution, as on GBI. Movies recorded on real hardware through GBI start
  from the Game Boy Player's power-on, so they may not stay in sync with the emulator's boot.
- **BizHawk movies** (`.bk2`): the `Input Log.txt` inside, one line per frame, buttons named
  by its `LogKey` line (Up, Down, Left, Right, Start, Select, B, A and Power, which resets).
