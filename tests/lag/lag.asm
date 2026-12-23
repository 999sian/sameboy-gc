; SameBoy GC: input-lag test ROM for run-ahead.
;
; The screen is white; holding A turns it black. Like many games, it reads
; the pad once per frame and shows the result two frames later (one frame of
; game logic, one of double-buffered drawing): the pad is read at each
; VBlank, and BGP is written at VBlank from the reading two VBlanks earlier.
; So without run-ahead the picture changes 2 frames after the press; with
; run-ahead 1 frame after, and with 2 or more on the press frame itself.
;
; Build with `make` (RGBDS). Copyright (c) 2026 SameBoy GC contributors;
; Expat (MIT) licence, like SameBoy.

INCLUDE "hardware.inc"

DEF WHITE EQU %00000000
DEF BLACK EQU %00000011 ; colour 0 (every pixel) black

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

	; LCD off (in VBlank) to clear tile 0 and the map: every pixel is colour 0.
.wait
	ldh a, [rLY]
	cp 144
	jr c, .wait
	xor a
	ldh [rLCDC], a

	ld hl, $8000
	ld bc, $10 + $9C00 - $8000 ; tile data and the first map
.clear
	xor a
	ld [hli], a
	dec bc
	ld a, b
	or c
	jr nz, .clear

	ld a, WHITE
	ldh [rBGP], a
	ldh [Delay], a
	ldh [Delay + 1], a

	ld a, LCDCF_ON | LCDCF_BGON
	ldh [rLCDC], a
	ld a, IEF_VBLANK
	ldh [rIE], a
	xor a
	ldh [rIF], a
	ei

.loop
	halt
	nop

	; Show the reading from two VBlanks ago, then move the queue along.
	ldh a, [Delay + 1]
	ldh [rBGP], a
	ldh a, [Delay]
	ldh [Delay + 1], a

	; Read the buttons (A is bit 0, low when held).
	ld a, P1F_GET_BTN
	ldh [rP1], a
	ldh a, [rP1]
	ldh a, [rP1]
	ldh a, [rP1]
	ld b, a
	ld a, P1F_GET_NONE
	ldh [rP1], a
	ld a, WHITE
	bit 0, b
	jr nz, .store
	ld a, BLACK
.store
	ldh [Delay], a
	jr .loop

SECTION "HRAM", HRAM
Delay: ds 2
