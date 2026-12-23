; SameBoy GC: Super Game Boy multiplayer (MLT_REQ) test ROM.
;
; Asks the SGB for four players, then shows each player's buttons as a row of
; boxes: row n is player n (its number is the count of grey squares on the
; left), and the boxes are Right, Left, Up, Down, A, B, Select, Start, filled
; while held. Press nothing on any controller to see four empty rows.
;
; Build with `make` (RGBDS). Copyright (c) 2026 SameBoy GC contributors;
; Expat (MIT) licence, like SameBoy.

INCLUDE "hardware.inc"

DEF PLAYERS    EQU 4
DEF FIRST_ROW  EQU 4
DEF ROW_STEP   EQU 3
DEF BOX_COLUMN EQU 5

SECTION "Header", ROM0[$100]
	nop
	jp Start
	ds $150 - @, 0

SECTION "Main", ROM0
Start:
	di
	ld sp, $DFFF

	; LCD off (in VBlank) to load tiles and clear the map.
	call WaitVBlank
	xor a
	ldh [rLCDC], a

	ld hl, $8000
	ld de, Tiles
	ld bc, TilesEnd - Tiles
.copy
	ld a, [de]
	ld [hli], a
	inc de
	dec bc
	ld a, b
	or c
	jr nz, .copy

	ld hl, $9800
	ld bc, 32 * 32
.clear
	xor a
	ld [hli], a
	dec bc
	ld a, b
	or c
	jr nz, .clear

	; Player numbers: player n has n grey squares from column 1.
	ld hl, $9800 + FIRST_ROW * 32 + 1
	ld b, 1
.label
	push hl
	ld c, b
.square
	ld a, 3
	ld [hli], a
	dec c
	jr nz, .square
	pop hl
	ld de, ROW_STEP * 32
	add hl, de
	inc b
	ld a, b
	cp PLAYERS + 1
	jr nz, .label

	; WRAM starts out random: no keys yet.
	ld hl, Keys
	ld b, PLAYERS
	xor a
.nokeys
	ld [hli], a
	dec b
	jr nz, .nokeys

	ld a, %11100100
	ldh [rBGP], a
	ld a, LCDCF_ON | LCDCF_BGON | LCDCF_BG8000 | LCDCF_BG9800
	ldh [rLCDC], a

	; The SGB BIOS needs a few frames before it takes commands.
	ld b, 30
.settle
	call WaitVBlank
	dec b
	jr nz, .settle

	ld hl, MltReq4
	call SendPacket

MainLoop:
	call WaitVBlank

	; Draw last frame's keys while in VBlank: tile 1 held, tile 2 released.
	ld de, Keys
	ld hl, $9800 + FIRST_ROW * 32 + BOX_COLUMN
	ld b, PLAYERS
.row
	push hl
	ld a, [de]
	inc de
	ld c, 8
.box
	rrca
	push af
	ld a, 2
	jr nc, .up
	dec a
.up
	ld [hli], a
	inc hl
	pop af
	dec c
	jr nz, .box
	pop hl
	push de
	ld de, ROW_STEP * 32
	add hl, de
	pop de
	dec b
	jr nz, .row


	; Read each player once: the ID read (P14 and P15 high) gives
	; $F - player, and raising P15 again moves to the next player.
	ld b, PLAYERS
.read
	ld a, P1F_GET_NONE
	ldh [rP1], a
	ldh a, [rP1]
	ldh a, [rP1]
	cpl
	and $03            ; player index (0-3)
	ld e, a

	ld a, P1F_GET_DPAD
	ldh [rP1], a
	ldh a, [rP1]
	ldh a, [rP1]
	ldh a, [rP1]
	ldh a, [rP1]
	cpl
	and $0F
	ld c, a

	ld a, P1F_GET_BTN
	ldh [rP1], a
	ldh a, [rP1]
	ldh a, [rP1]
	ldh a, [rP1]
	ldh a, [rP1]
	cpl
	and $0F
	swap a
	or c
	ld d, 0
	ld hl, Keys
	add hl, de
	ld [hl], a

	ld a, P1F_GET_NONE
	ldh [rP1], a
	dec b
	jr nz, .read

	jr MainLoop

; Returns as line 144, the first of VBlank, starts.
WaitVBlank:
	ldh a, [rLY]
	cp 144
	jr z, WaitVBlank
.wait
	ldh a, [rLY]
	cp 144
	jr nz, .wait
	ret

; Sends the 16-byte SGB packet at hl: a reset pulse, 128 bits LSB first
; (P15 low = 1, P14 low = 0, each followed by both high), and a 0 stop bit.
SendPacket:
	xor a
	ldh [rP1], a
	ld a, P1F_GET_NONE
	ldh [rP1], a
	ld b, 16
.byte
	ld a, [hli]
	ld d, a
	ld c, 8
.bit
	ld a, P1F_GET_DPAD   ; P15 high, P14 low: a 0
	srl d
	jr nc, .send
	ld a, P1F_GET_BTN    ; P14 high, P15 low: a 1
.send
	ldh [rP1], a
	ld a, P1F_GET_NONE
	ldh [rP1], a
	dec c
	jr nz, .bit
	dec b
	jr nz, .byte
	ld a, P1F_GET_DPAD
	ldh [rP1], a
	ld a, P1F_GET_NONE
	ldh [rP1], a
	ret

MltReq4:
	db ($11 << 3) | 1, $03
	ds 14, 0

Tiles:
	ds 16, $00                                      ; 0: blank
	ds 16, $FF                                      ; 1: filled (black)
	db $FF,$FF, $81,$81, $81,$81, $81,$81           ; 2: outline box
	db $81,$81, $81,$81, $81,$81, $FF,$FF
	db $00,$00, $7E,$00, $7E,$00, $7E,$00           ; 3: grey square
	db $7E,$00, $7E,$00, $7E,$00, $00,$00
TilesEnd:

SECTION "Keys", WRAM0
Keys: ds PLAYERS
