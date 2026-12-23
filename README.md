<img src="assets/icon.svg" width="64" height="64" alt="">

# SameBoy GC

A port of the [SameBoy](https://github.com/LIJI32/SameBoy) Game Boy and Game Boy Color emulator to the Nintendo GameCube. Its video pipeline comes from [Enhanced mGBA](https://github.com/extremscorner/emgba).

**Status:** work in progress. Earlier builds have run on a real GameCube. The current release has been tested in Dolphin and by the host tests only.

## Features

- Game Boy, Game Boy Color and Super Game Boy emulation, with SGB borders and multiplayer
- ROM browser with recent games, favourites and cover art
- Battery saves, save states and cheats that work with desktop SameBoy
- Rewind, run-ahead, fast-forward and slow motion
- 240p, 480i, 480p and 960i, including the Game Boy's own 59.73 Hz refresh rate
- Filters, colour profiles, frame interpolation and presets for common scalers
- GameCube and N64 controllers, or a Game Boy Advance on a link cable
- Real cartridges through the Game Boy Player, using [Open GameBoy Player](https://github.com/999sian/open-gameboy-player)
- Playback of TAS movies (`.bk2` and Game Boy Interface logs)

## Install

1. Download `sameboy-gc-*.zip` from [Releases](https://github.com/999sian/sameboy-gc/releases).
2. Extract it to the root of your SD card.
3. Start `apps/sameboy-gc/default.dol` from Swiss or another loader.

It reads `.gb`, `.gbc`, `.sgb` and `.zip` files from an SD Gecko, SD2SP2, MMCE device, GC Loader or FlippyDrive. No games are included. FlippyDrive support hasn't been tried on a real FlippyDrive.

## Main controls

| Button | Does |
|---|---|
| A, B, Start, D-pad or stick | the same Game Boy buttons |
| Z | Select |
| X / Y | turbo A / turbo B |
| L + R, or R + Z | in-game menu |
| C-stick right / left / down / up | fast-forward / rewind / slow motion / screenshot |
| B + X + Start, or the Reset button | reset the game |
| hold B at power-on | start in 480i if the picture doesn't show |

You can change the buttons in the settings.

## Documentation

- [Manual](docs/manual.md): every setting and feature
- [Artwork and updates](docs/companion.md): the PC companion
- [Development](docs/development.md): build options, tests and benchmarks
- [Feature list](docs/feature-parity.md): what's done and planned
- [FlippyDrive](docs/flippydrive.md): the protocol and its sources

## Build

You need devkitPPC, libogc2, libansnd (`libogc2-libansnd`), ppc-libsodium, devkitARM and RGBDS.

```sh
git clone --recurse-submodules https://github.com/999sian/sameboy-gc.git
cd sameboy-gc
make            # sameboy-gc.dol
make -C tests   # host tests
```

## Licence

SameBoy GC's own code is under the [WTFPL](LICENSE), with no warranty. Other parts keep their own licences:

| Part | Licence |
|---|---|
| `third_party/SameBoy`, by Lior Halphon, with GameCube speed-ups from this project ([`sameboy-core`](https://github.com/999sian/sameboy-gc/tree/sameboy-core) branch) | [MIT (Expat)](https://github.com/999sian/sameboy-gc/blob/sameboy-core/LICENSE) |
| `third_party/open-gameboy-player`, including code from Enhanced mGBA by Extrems | [MPL 2.0](https://github.com/999sian/open-gameboy-player/blob/main/LICENSE) |
| `source/features/feat_palettes.inc` and part of `source/movie.c`, from SameBoy | MIT (Expat) |
| Test ROMs in `tests/` | [MIT](tests/LICENSE) |

The DOL contains all of these and several libraries. Their notices are in `apps/sameboy-gc/licenses/` in each release.

SameBoy GC isn't affiliated with Nintendo, SameBoy or Extrems.
