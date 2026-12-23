#!/usr/bin/env python3
# SPDX-License-Identifier: WTFPL
"""Prepare offline artwork and signed updates, or serve them over a local BBA connection."""
import argparse
import hashlib
import io
import json
import os
from pathlib import Path
import re
import socketserver
import struct
import tempfile
import threading
from urllib.parse import quote
from urllib.request import Request, urlopen

from cryptography.hazmat.primitives.asymmetric.ed25519 import Ed25519PrivateKey
from cryptography.hazmat.primitives.serialization import Encoding, PrivateFormat, NoEncryption, PublicFormat
from PIL import Image, ImageOps

APPS = ("sameboy-gc", "open-gameboy-player")
CHANNELS = ("stable", "experimental")
SYSTEMS = {".gb": "Nintendo - Game Boy", ".sgb": "Nintendo - Game Boy",
           ".gbc": "Nintendo - Game Boy Color", ".gba": "Nintendo - Game Boy Advance"}
KINDS = {"box": "Named_Boxarts", "title": "Named_Titles", "snap": "Named_Snaps"}
MAX_DOL = 6 * 1024 * 1024


def store(path, data):
    path.parent.mkdir(parents=True, exist_ok=True)
    with tempfile.NamedTemporaryFile(dir=path.parent, delete=False) as f:
        f.write(data)
    os.replace(f.name, path)


def get(url, limit):
    with urlopen(Request(url, headers={"User-Agent": "SameBoy-GC-companion"}), timeout=25) as r:
        data = r.read(limit + 1)
    if len(data) > limit:
        raise ValueError("Response exceeds size limit")
    return data


def field(text, length):
    return " ".join(text.split()).encode("ascii", "replace")[:length - 1].ljust(length, b"\0")


def pair(args):
    import ipaddress
    host = ipaddress.IPv4Address(args.host)
    if not args.key.exists():
        key = Ed25519PrivateKey.generate()
        store(args.key, key.private_bytes(Encoding.Raw, PrivateFormat.Raw, NoEncryption()))
    key = Ed25519PrivateKey.from_private_bytes(args.key.read_bytes())
    pub = key.public_key().public_bytes(Encoding.Raw, PublicFormat.Raw)
    store(args.output / "companion.cfg", f"{host}\n{pub.hex()}\n".encode())
    print("Copy companion.cfg to apps/sameboy-gc on the SD card. Keep the private key on this PC.")


def release(args):
    if args.repo:
        if not re.fullmatch(r"[\w.-]+/[\w.-]+", args.repo):
            raise ValueError("Expected owner/repo")
        api = f"https://api.github.com/repos/{args.repo}/releases"
        rows = json.loads(get(api, 4 << 20))
        row = next((r for r in rows if not r["draft"] and r["prerelease"] == (args.channel == "experimental")
                    and any(a["name"] == args.app + ".dol" for a in r["assets"])), None)
        if not row:
            raise ValueError("No matching GitHub release with a standalone DOL asset")
        asset = next(a for a in row["assets"] if a["name"] == args.app + ".dol")
        dol = get(asset["browser_download_url"], MAX_DOL)
        if asset.get("digest") and asset["digest"] != "sha256:" + hashlib.sha256(dol).hexdigest():
            raise ValueError("Release digest mismatch")
        version, notes = row["tag_name"], row.get("body") or ""
    else:
        if not args.version:
            raise ValueError("Local builds require --version")
        dol, version, notes = args.dol.read_bytes(), args.version, args.notes
    if not 256 < len(dol) <= MAX_DOL or not 0x80000000 <= int.from_bytes(dol[224:228], "big") < 0x81800000:
        raise ValueError("Expected a GameCube DOL")
    header = b"SGC1" + bytes([APPS.index(args.app), CHANNELS.index(args.channel)]) + b"\0\0"
    header += field(version, 32) + field(notes, 216)
    data = header + dol
    key = Ed25519PrivateKey.from_private_bytes(args.key.read_bytes())
    dest = args.output / f"{args.app}-{args.channel}.pkg"
    store(dest, key.sign(data) + data)
    print(dest, version, hashlib.sha256(dol).hexdigest())


def cover(data, label):
    with Image.open(io.BytesIO(data)) as im:
        if im.width * im.height > 24000000:
            raise ValueError("Image too large")
        im = ImageOps.pad(im.convert("RGB"), (128, 128), method=Image.Resampling.LANCZOS, color=(19, 23, 36))
    # The frontend applies its output gamma during the display copy.
    lut = [round((c / 255) ** 2.2 * 255) for c in range(256)]
    pixels = im.load()
    out = bytearray(b"ART1" + field(label, 124))
    for y in range(0, 128, 4):
        for x in range(0, 128, 4):
            for dy in range(4):
                for dx in range(4):
                    r, g, b = (lut[c] for c in pixels[x + dx, y + dy])
                    out.extend(struct.pack(">H", (r >> 3) << 11 | (g >> 2) << 5 | (b >> 3)))
    return out


def catalogue(system, kind):
    repo = system.replace(" ", "_")
    tree = json.loads(get(f"https://api.github.com/repos/libretro-thumbnails/{repo}/git/trees/master?recursive=1", 16 << 20))
    return [Path(i["path"]).stem for i in tree["tree"]
            if i["path"].startswith(kind + "/") and i["path"].endswith(".png")]


def artwork(system, kind, title):
    repo = system.replace(" ", "_")
    # GitHub serves repository symlinks as a relative filename for some revisions.
    base = f"https://raw.githubusercontent.com/libretro-thumbnails/{repo}/master/{kind}/"
    filename = title + ".png"
    for _ in range(4):
        data = get(base + quote(filename, safe=""), 12 << 20)
        if data.startswith(b"\x89PNG\r\n\x1a\n"):
            return data
        if len(data) > 512 or not data.strip().endswith(b".png") or b"/" in data:
            break
        filename = data.decode().strip()
    raise ValueError("Invalid artwork or circular artwork link")


class AutoCovers:
    """Resolve the console's existing filename hashes without needing its ROMs."""
    def __init__(self, region="Europe", kind="box"):
        self.region = region.casefold()
        self.kind = KINDS[kind]
        self.lock = threading.Lock()
        self.index = None

    def build(self):
        exact, aliases = {}, {}
        for system, extensions in [(SYSTEMS[".gb"], (".gb", ".sgb", ".zip")),
                                   (SYSTEMS[".gbc"], (".gbc", ".zip"))]:
            titles = catalogue(system, self.kind)
            titles.sort(key=lambda t: (self.region not in t.casefold(), "(world)" not in t.casefold(), t))
            for title in titles:
                # Also match shortened dumps, e.g. Title (World) or just Title.
                stem = title
                while stem:
                    table = exact if stem == title else aliases
                    for spelling in {stem, stem.lower(), stem.upper()}:
                        for ext in extensions:
                            for suffix in (ext, ext.upper()):
                                key = hashlib.sha256((spelling + suffix).encode()).hexdigest()
                                table.setdefault(key, (system, title))
                    short = re.sub(r" \([^()]*\)$", "", stem)
                    if short == stem:
                        break
                    stem = short
        aliases.update(exact)
        return aliases

    def fetch(self, path):
        with self.lock:
            if path.is_file():
                return
            if self.index is None:
                self.index = self.build()
            match = self.index.get(path.stem)
            if match:
                system, title = match
                store(path, cover(artwork(system, self.kind, title), title))


def art(args):
    import zipfile
    indexes = {}
    metadata = json.loads(args.metadata.read_text()) if args.metadata else {}
    roms = [args.roms] if args.roms.is_file() else sorted(args.roms.rglob("*"))
    for rom in roms:
        ext = rom.suffix.lower()
        if not rom.is_file() or ext not in (*SYSTEMS, ".zip"):
            continue
        try:
            dest = args.output / "art" / (hashlib.sha256(rom.name.encode()).hexdigest() + ".art")
            if dest.exists() and not args.refresh:
                continue
            stem = rom.stem
            if ext == ".zip":
                with zipfile.ZipFile(rom) as z:
                    member = next((Path(n) for n in z.namelist() if Path(n).suffix.lower() in SYSTEMS), None)
                if not member:
                    continue
                ext, stem = member.suffix.lower(), member.stem
            custom = (args.custom or rom.parent) / (rom.stem + ".png")
            if custom.is_file():
                data = custom.read_bytes()
            elif args.offline:
                print("No custom art:", rom.name)
                continue
            else:
                system = SYSTEMS[ext]
                kind = KINDS[args.kind]
                if system not in indexes:
                    indexes[system] = catalogue(system, kind)
                title = re.sub(r'[&*/:`<>?\\|"]', "_", stem)
                candidates = [n for n in indexes[system] if n.casefold() == title.casefold()]
                if not candidates:
                    base = re.sub(r" \(.*", "", title).casefold()
                    candidates = [n for n in indexes[system] if re.sub(r" \(.*", "", n).casefold() == base]
                    candidates.sort(key=lambda n: (not n.casefold().startswith(title.casefold() + " ("),
                                                    args.region.casefold() not in n.casefold(),
                                                    "(world)" not in n.casefold(), n))
                if not candidates:
                    print("No match:", rom.name)
                    continue
                data = artwork(system, kind, candidates[0])
            info = metadata.get(rom.name, {})
            label = "  /  ".join(str(info[k]) for k in ("publisher", "developer", "year", "region", "cartridge") if info.get(k))
            store(dest, cover(data, label or stem))
            print("Prepared", rom.name)
        except (OSError, ValueError, zipfile.BadZipFile) as exc:
            print(rom.name, exc)


class Handler(socketserver.StreamRequestHandler):
    def handle(self):
        self.connection.settimeout(10)
        name = self.rfile.readline(100).decode("ascii", "ignore").strip()
        if not re.fullmatch(r"(art/[a-f0-9]{64}\.art|(sameboy-gc|open-gameboy-player)-(stable|experimental)\.pkg)", name):
            return
        path = self.server.root / name
        resolver = getattr(self.server, "covers", None)
        if resolver and name.startswith("art/") and not path.is_file():
            try:
                resolver.fetch(path)
            except (OSError, ValueError, KeyError) as exc:
                print("Could not fetch artwork:", exc, flush=True)
                return  # Distinguish temporary failures from catalogue misses.
        if not path.is_file() or path.stat().st_size > MAX_DOL + 320:
            self.wfile.write(bytes(4))
            return
        data = path.read_bytes()
        self.wfile.write(struct.pack(">I", len(data)) + data)


def watch_releases(args, stop):
    # Only repositories explicitly selected on the PC can supply builds.
    while not stop.is_set():
        for spec in args.watch:
            app, channel, repo = spec.split(":", 2)
            try:
                release(argparse.Namespace(app=app, channel=channel, repo=repo,
                                           output=args.output, key=args.key))
            except (OSError, ValueError, KeyError) as exc:
                print("Release check failed:", spec, exc, flush=True)
        stop.wait(3600)


def serve(args):
    with socketserver.ThreadingTCPServer((args.bind, 5732), Handler) as server:
        server.root = args.output
        if not args.cache_only:
            server.covers = AutoCovers(args.region, args.kind)
        print("Serving artwork and updates on TCP 5732. Press Ctrl+C to stop.", flush=True)
        stop = threading.Event()
        if args.watch:
            threading.Thread(target=watch_releases, args=(args, stop), daemon=True).start()
        try:
            server.serve_forever()
        except KeyboardInterrupt:
            stop.set()


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("--output", type=Path, default=Path("companion-cache"))
    p.add_argument("--key", type=Path, default=Path.home() / ".sameboy-gc-signing-key")
    sub = p.add_subparsers(required=True)
    a = sub.add_parser("pair")
    a.add_argument("host")
    a.set_defaults(run=pair)
    a = sub.add_parser("release")
    a.add_argument("app", choices=APPS)
    a.add_argument("--channel", choices=CHANNELS, default="stable")
    g = a.add_mutually_exclusive_group(required=True)
    g.add_argument("--repo")
    g.add_argument("--dol", type=Path)
    a.add_argument("--version")
    a.add_argument("--notes", default="")
    a.set_defaults(run=release)
    a = sub.add_parser("art")
    a.add_argument("roms", type=Path)
    a.add_argument("--custom", type=Path)
    a.add_argument("--metadata", type=Path)
    a.add_argument("--kind", choices=KINDS, default="box")
    a.add_argument("--region", default="Europe")
    a.add_argument("--refresh", action="store_true")
    a.add_argument("--offline", action="store_true")
    a.set_defaults(run=art)
    a = sub.add_parser("serve")
    a.add_argument("--bind", required=True)
    a.add_argument("--cache-only", action="store_true", help="Never fetch missing covers online")
    a.add_argument("--region", default="Europe")
    a.add_argument("--kind", choices=KINDS, default="box")
    a.add_argument("--watch", action="append", default=[], metavar="APP:CHANNEL:OWNER/REPO",
                   help="Check and sign releases from this trusted repository hourly")
    a.set_defaults(run=serve)
    args = p.parse_args()
    for spec in getattr(args, "watch", []):
        if not re.fullmatch(r"(sameboy-gc|open-gameboy-player):(stable|experimental):[\w.-]+/[\w.-]+", spec):
            p.error("Expected app:channel:owner/repo for --watch")
    args.run(args)


if __name__ == "__main__":
    main()
