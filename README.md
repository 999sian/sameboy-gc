<img src="assets/icon.svg" width="64" height="64" alt="">

# SameBoy GC

[SameBoy](https://github.com/LIJI32/SameBoy) for the GameCube. Plays Game Boy and Game Boy Color games. The video code comes from [Enhanced mGBA](https://github.com/extremscorner/emgba).

Still a work in progress. The latest release runs on a real GameCube, but I haven't checked every feature on it.

## Features

- Game Boy, Game Boy Color and Super Game Boy (borders and multiplayer work)
- ROM browser with cover art
- Saves, save states and cheats, same formats as SameBoy on PC
- Rewind, run-ahead, fast-forward, slow motion
- 240p, 480i, 480p, 960i
- Filters and colour profiles
- GameCube pad, N64 pad, or a GBA on a link cable
- Can play real cartridges with a Game Boy Player, using [Open GameBoy Player](https://github.com/999sian/open-gameboy-player)
- Plays TAS movies (`.bk2` and Game Boy Interface logs)

## Install

1. Download `sameboy-gc-*.zip` from [Releases](https://github.com/999sian/sameboy-gc/releases).
2. Extract it to the root of your SD card.
3. Start `apps/sameboy-gc/default.dol` from Swiss or another loader.

Games can be `.gb`, `.gbc`, `.sgb` or `.zip`, on an SD Gecko, SD2SP2, MMCE, GC Loader or FlippyDrive. No games are included. FlippyDrive is untested on the real thing.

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

## More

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

My code is [WTFPL](LICENSE), no warranty. The rest:

| Part | Licence |
|---|---|
| `third_party/SameBoy`, by Lior Halphon, with GameCube speed-ups from this project ([`sameboy-core`](https://github.com/999sian/sameboy-gc/tree/sameboy-core) branch) | [MIT (Expat)](https://github.com/999sian/sameboy-gc/blob/sameboy-core/LICENSE) |
| `third_party/open-gameboy-player`, including code from Enhanced mGBA by Extrems | [MPL 2.0](https://github.com/999sian/open-gameboy-player/blob/main/LICENSE) |
| `source/features/feat_palettes.inc` and part of `source/movie.c`, from SameBoy | MIT (Expat) |
| Test ROMs in `tests/` | [MIT](tests/LICENSE) |

The DOL contains all of these and several libraries. Their notices are in `apps/sameboy-gc/licenses/` in each release.

SameBoy GC isn't affiliated with Nintendo, SameBoy or Extrems.
