# Artwork and updates

SameBoy GC manages both applications from the ROM browser. Press **Z** in a ROM folder with a GameCube pad, or go up to the device list and choose **Artwork and updates**. Change Browser view with Left and Right. Paired consoles default to List + art unless a view was saved. Unpaired consoles default to List. List + art adds a cover below the list, Grid shows eight tiles, and Details shows a larger cover, optional game information and session history. In Grid the D-pad moves between tiles and L/R change pages.

The PC companion prepares files for offline use or serves them over a trusted local network. Art views request missing covers automatically. Updates remain manual. No ROM contents or saves are sent. For artwork, the console asks for the SHA-256 of the exact filename, including the extension. Identically named files in different folders share artwork and play history. Session time includes menus and is recorded on quitting to the browser.

## Automatic downloads with a Broadband Adapter

Replace the example IP with your PC's LAN IPv4 address. Use a stable address or DHCP reservation.

```sh
python -m pip install Pillow cryptography
python tools/companion.py pair 192.168.1.20
python tools/companion.py serve --bind 192.168.1.20
```

Copy only `companion-cache/companion.cfg` to `apps/sameboy-gc/companion.cfg` on the boot card. The file contains the companion IP and its Ed25519 public key. Keep the private signing key at `~/.sameboy-gc-signing-key` on the PC. Pair again if the address changes. Use the global `--key` and `--output` options before a command to override the defaults.

Connect the BBA to a DHCP network. Allow TCP port 5732 from the GameCube on the PC's private network. The protocol is unencrypted. Keep it on a trusted LAN. Leave the companion running. Pause on a game in **List + art**, **Details** or **Grid**. Grid fetches the selection first, then the other visible covers. Plain List disables automatic requests. The first lookup may take longer while the PC loads the Libretro catalogues. The companion downloads matching images and caches them on the PC and the console saves them under `apps/sameboy-gc/art/` for offline use.

The PC matches hashes against catalogue filenames, including shortened titles and ZIP names. Renamed files may have no match and ambiguous names can pick the wrong edition. Use `serve --region USA` to change the Europe preference or `serve --kind title` for title screens. Use `serve --cache-only` to serve existing files without fetching missing art. For unmatched games, prepare custom artwork below.

**Download selected cover** and **Download missing covers** remain optional. Bulk downloads skip existing files. B asks to stop after the current transfer. If network setup fails, check the cable and DHCP server and restart the application.

## Optional offline preparation

Use Python 3.10 or newer with Pillow and cryptography. From this project's root, run the following in a Python environment.

```sh
python -m pip install Pillow cryptography
python tools/companion.py art /path/to/roms --region Europe
```

The command looks up filenames in the Libretro thumbnails repositories. It prefers an exact name, then the same title and region. Review ambiguous matches. ZIPs use the first supported ROM inside for lookup and the ZIP filename for the cache. A single file can replace the directory argument. Use `--kind title` or `--kind snap` for title screens or gameplay images. Use `--refresh` to replace prepared files.

For custom artwork, put a PNG beside the ROM, for example `My Game.png` next to `My Game.gbc`. Use `--custom /path/to/images` to look in a separate directory and `--offline` to skip Internet access. An optional `--metadata games.json` takes a JSON object keyed by the exact filename.

```json
{
  "My Game.gbc": {"publisher":"Publisher","developer":"Studio","year":2000,"region":"Europe","cartridge":"MBC5"}
}
```

The companion stores one 128×128 GX texture and a short description per file. Copy the resulting `companion-cache/art/` folder to `apps/sameboy-gc/art/` on the boot card. No pairing is needed for offline artwork. The browser recognises GB, GBC, SGB and ZIP files. GBA artwork can also be prepared on the PC, but the physical Player does not identify cartridge titles to the browser.


## Prepare and install updates

Each package contains one DOL and signed release information. The two targets are independent. These examples package local builds.

```sh
python tools/companion.py release sameboy-gc --dol sameboy-gc.dol --version local-1 --notes "Local GameCube build"
python tools/companion.py release open-gameboy-player --dol third_party/open-gameboy-player/app/open-gameboy-player.dol --version local-1
```

For GitHub releases, replace `OWNER/REPO` with a repository you trust. It must publish a release asset named exactly `sameboy-gc.dol` or `open-gameboy-player.dol`. Stable selects a regular release and experimental selects a prerelease. No public project repository is assumed.

```sh
python tools/companion.py release sameboy-gc --repo OWNER/REPO --channel stable
python tools/companion.py serve --bind 192.168.1.20 --watch sameboy-gc:stable:OWNER/REPO
```

The optional `--watch` checks and signs matching releases at startup and hourly while the companion runs. Repeat it for another app or channel. Anyone able to publish releases in a watched repository can supply a build your companion will sign. Use only repositories you trust. The signature identifies your paired companion. It does not establish who authored the original release.

On the console, choose Application and Channel, then **Check for update**. For offline updates copy the prepared `.pkg` alongside `companion.cfg` and choose **Read package from SD**. The console verifies the signature, application, channel and DOL structure, and compares the file with the installed build. Older installations may show Unversioned. A different signed build may be older, so read the version and notes before selecting **Install verified build**. Cancel is selected by default.

The installer writes only to these locations on the boot device.

- `apps/sameboy-gc/sameboy-gc.dol`
- `apps/open-gameboy-player/open-gameboy-player.dol`

If you normally launch from another path, use the new file in your loader. Leave room for a second copy. The new build is written beside the old one as `.dol.next` and checked, then the old one is renamed to `.dol.bak` and the new one to `.dol`. Keep power on during installation. Relaunch from Swiss or your loader. **Restore previous DOL** brings the backup back after confirmation, and the build it replaces becomes the backup. If the application cannot launch, use the loader or a PC to rename the adjacent `.dol.bak` back to `.dol`. Never remove an existing working backup until you know the new build boots.
