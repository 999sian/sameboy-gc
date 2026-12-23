# Testing the GBA controller in Dolphin

Dolphin can put an emulated GBA ("GBA (Integrated)", mGBA) on a GameCube
port, but it won't start one without a GBA BIOS file. `stub_bios.s` and
`stub_main.c` build a 16 KiB stand-in that is just enough for this test: it
waits in JOY Bus mode the way the real BIOS does (JOYSTAT general flag
`0x10`), decrypts and checks the multiboot image SameBoy GC sends, and
starts it. Its backdrop is blue while it waits and flashes red on a bad
checksum. It is not a BIOS replacement and runs nothing else.

```sh
make -C tests/gba-link OUT=$PWD/build/stub    # -> build/stub/stub_bios.bin
```

Then, with a separate Dolphin user directory (so your own settings are
untouched):

1. Copy `stub_bios.bin` to `<userdir>/GBA/gba_bios.bin`.
2. Give the GBA keyboard keys in `<userdir>/Config/GBA.ini` (section
   `[GBA2]` for port 2).
3. Start Dolphin with the GBA on a port, for example port 2, and the GBA
   keys read even without focus:

   ```sh
   dolphin-emu -u <userdir> -b -C Dolphin.Core.SIDevice1=13 \
     -C Dolphin.Input.BackgroundInput=True -e sameboy-gc.dol
   ```

Within a second or two the GBA window shows "SameBoy GC controller, Player 2,
Connected", and its buttons drive SameBoy GC. The GBA window's right-click
menu has **Reset** (power-cycles the GBA: SameBoy GC uploads the program
again) and **Connected** (unplugs and replugs the cable).

What this can't show: timing on a real link cable, and the real BIOS's own
checks (the header logo and complement, which the gba Makefile checks
instead).
