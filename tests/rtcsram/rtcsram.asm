; SameBoy GC: rewind test ROM for the real-time clock and cartridge RAM.
;
; An MBC3 cartridge with a clock and 32 KiB of RAM (SGB-enhanced, so it
; also runs on the Super Game Boy). Every frame it latches the clock and
; reads its seconds; when they change it beeps, at a pitch from the
; seconds. Every eighth frame, and every frame a button is held, it writes
; a byte that depends on the clock, the buttons and the byte's old value
; into cartridge RAM (walking through all four banks), and shows it: in the
; scroll position, the palette and a tile. Every 256 frames it sets the
; clock's seconds. So the picture and the sound depend on everything
; rewind must put back: the clock, cartridge RAM, RAM, VRAM and the APU.
;
; Build with `make` (RGBDS). Copyright (c) 2026 SameBoy GC contributors;
; Expat (MIT) licence, like SameBoy.

INCLUDE "hardware.inc"

SECTION "VBlank", ROM0[$40]
	reti

SECTION "Header", ROM0[$100]
	nop
	jp Start
	ds $150 - @, 0

SECTION "Main", ROM0
Start:
	di
	ld sp, $DFFF

.wait
	ldh a, [rLY]
	cp 144
	jr c, .wait
	xor a
	ldh [rLCDC], a

	; Tiles $8000-$8FFF: a pattern from the address; the map: 16 tiles.
	ld hl, $8000
	ld bc, $1000
.tiles
	ld a, l
	xor h
	ld [hli], a
	dec bc
	ld a, b
	or c
	jr nz, .tiles
	ld hl, $9800
	ld bc, $400
.map
	ld a, l
	and $0F
	ld [hli], a
	dec bc
	ld a, b
	or c
	jr nz, .map

	ld a, $80
	ldh [rNR52], a
	ld a, $77
	ldh [rNR50], a
	ld a, $FF
	ldh [rNR51], a

	ld a, CART_SRAM_ENABLE
	ld [rRAMG], a
	xor a
	ldh [Frame], a
	ldh [Frame + 1], a
	ldh [LastSec], a

	ld a, %11100100
	ldh [rBGP], a
	ld a, LCDCF_ON | LCDCF_BGON | LCDCF_BG8000
	ldh [rLCDC], a
	ld a, IEF_VBLANK
	ldh [rIE], a
	xor a
	ldh [rIF], a
	ei

.loop
	halt
	nop

	ld hl, Frame
	inc [hl]
	jr nz, .counted
	inc hl
	inc [hl]
.counted

	; Latch the clock and read its seconds into b.
	xor a
	ld [rRTCLATCH], a
	inc a
	ld [rRTCLATCH], a
	ld a, RTC_S
	ld [rRAMB], a
	ld a, [_SRAM]
	ld b, a

	; Every 256 frames: set the seconds (0-31) from the frame count.
	ldh a, [Frame]
	and a
	jr nz, .no_set
	ldh a, [Frame + 1]
	and $1F
	ld [_SRAM], a
.no_set

	; A beep when the seconds change.
	ldh a, [LastSec]
	cp b
	jr z, .no_beep
	ld a, b
	ldh [LastSec], a
	ld a, $80
	ldh [rNR11], a
	ld a, $F3
	ldh [rNR12], a
	ld a, b
	add a
	add a
	ldh [rNR13], a
	ld a, $86
	ldh [rNR14], a
.no_beep

	; The buttons, set bits held, into c.
	ld a, P1F_GET_BTN
	ldh [rP1], a
	ldh a, [rP1]
	ldh a, [rP1]
	ldh a, [rP1]
	cpl
	and $0F
	ld c, a
	ld a, P1F_GET_NONE
	ldh [rP1], a

	; Write cartridge RAM every eighth frame, or with a button held.
	ldh a, [Frame]
	and 7
	or a
	jr z, .write
	ld a, c
	and a
	jp z, .loop
.write
	ldh a, [Frame]
	and 3
	ld [rRAMB], a
	ldh a, [Frame]
	ld l, a
	ldh a, [Frame + 1]
	and $1F
	or $A0
	ld h, a
	ld a, [hl]
	xor b
	xor c
	inc a
	ld [hl], a
	ld d, a

	; Show it.
	ldh [rSCX], a
	rlca
	xor %11100100
	ldh [rBGP], a
	ldh a, [Frame]
	ld l, a
	ld h, $80
	ld [hl], d
	jp .loop

SECTION "HRAM", HRAM
Frame: ds 2
LastSec: ds 1
