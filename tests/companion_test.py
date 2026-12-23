# SPDX-License-Identifier: WTFPL
"""Host interoperability test for the Python packer and the GameCube verifier."""
import ctypes
import io
from unittest.mock import patch
import hashlib
from pathlib import Path
import socket
import socketserver
import struct
import subprocess
import sys
import tempfile
import threading
import unittest

from PIL import Image

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools"))
import companion


class CompanionTest(unittest.TestCase):
    def test_automatic_covers(self):
        png = io.BytesIO()
        Image.new("RGB", (16, 16), "red").save(png, format="PNG")
        titles = ["Game (USA)", "Game (Europe)"]
        with tempfile.TemporaryDirectory() as tmp, socketserver.TCPServer(("127.0.0.1", 0), companion.Handler) as server:
            server.root = Path(tmp)
            server.covers = companion.AutoCovers()

            def request(name):
                key = "art/" + hashlib.sha256(name.encode()).hexdigest() + ".art"
                thread = threading.Thread(target=server.handle_request)
                thread.start()
                with socket.create_connection(server.server_address, timeout=5) as client:
                    client.sendall(key.encode() + b"\n")
                    with client.makefile("rb") as stream:
                        data = stream.read()
                thread.join()
                self.assertEqual(data[:4], struct.pack(">I", len(data) - 4))
                return data[4:]

            with patch.object(companion, "catalogue", return_value=titles), patch.object(
                    companion, "get", side_effect=[b"Game.png", png.getvalue()]) as get:
                art = request("GAME.ZIP")
                self.assertEqual(len(art), 32896)
                self.assertTrue(art.startswith(b"ART1Game (Europe)"))
                self.assertTrue(get.call_args.args[0].endswith("/Game.png"))
                self.assertEqual(request("GAME.ZIP"), art)
                self.assertEqual(request("Unknown.gb"), b"")
                custom = server.root / "art" / (hashlib.sha256(b"Game.gb").hexdigest() + ".art")
                custom.write_bytes(b"custom")
                self.assertEqual(request("Game.gb"), b"custom")
                self.assertEqual(get.call_count, 2)

    def test_round_trip(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            cache = root / "cache"
            cmd = [sys.executable, str(ROOT / "tools/companion.py"), "--key", str(root / "key"), "--output", str(cache)]
            subprocess.run(cmd + ["pair", "127.0.0.1"], check=True)
            dol = bytearray(512)
            for offset, value in [(0, 256), (72, 0x80003100), (144, 256), (224, 0x80003100)]:
                struct.pack_into(">I", dol, offset, value)
            (root / "test.dol").write_bytes(dol)
            subprocess.run(cmd + ["release", "sameboy-gc", "--dol", str(root / "test.dol"), "--version", "v1.2"], check=True)
            subprocess.run(["cc", "-shared", "-fPIC", str(ROOT / "source/package.c"), "-lsodium", "-o", str(root / "package.so")], check=True)
            lib = ctypes.CDLL(str(root / "package.so"))
            valid = lib.PackageValid
            valid.restype = ctypes.c_bool
            valid.argtypes = [ctypes.c_char_p, ctypes.c_size_t, ctypes.c_uint, ctypes.c_uint, ctypes.c_char_p]
            pkg = (cache / "sameboy-gc-stable.pkg").read_bytes()
            pub = bytes.fromhex((cache / "companion.cfg").read_text().splitlines()[1])
            self.assertTrue(valid(pkg, len(pkg), 0, 0, pub))
            self.assertFalse(valid(pkg, len(pkg), 1, 0, pub))
            self.assertFalse(valid(pkg, len(pkg), 0, 1, pub))
            self.assertFalse(valid(pkg, 160, 0, 0, pub))
            self.assertFalse(valid(pkg[:-1] + b"X", len(pkg), 0, 0, pub))
            self.assertFalse(valid(pkg, len(pkg), 0, 0, bytes(32)))
            rom = root / "Test (Europe).gb"
            rom.touch()
            Image.new("RGB", (128, 128), "red").save(rom.with_suffix(".png"))
            subprocess.run(cmd + ["art", str(rom), "--offline"], check=True)
            key = ctypes.create_string_buffer(73)
            lib.ArtName(key, rom.name.encode())
            self.assertEqual(key.value.decode(), "art/" + hashlib.sha256(rom.name.encode()).hexdigest() + ".art")
            art = (cache / key.value.decode()).read_bytes()
            self.assertEqual(len(art), 32896)
            self.assertEqual(art[128:], b"\xf8\x00" * 16384)
            with socketserver.TCPServer(("127.0.0.1", 0), companion.Handler) as server:
                server.root = cache
                for name, expected in [(key.value, art), (b"sameboy-gc-stable.pkg", pkg),
                                       (b"open-gameboy-player-stable.pkg", b"")]:
                    thread = threading.Thread(target=server.handle_request)
                    thread.start()
                    with socket.create_connection(server.server_address, timeout=5) as client:
                        client.sendall(name + b"\n")
                        with client.makefile("rb") as stream:
                            self.assertEqual(stream.read(), struct.pack(">I", len(expected)) + expected)
                    thread.join()


if __name__ == "__main__":
    unittest.main()
