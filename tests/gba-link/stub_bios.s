@ SameBoy GC test tool: a 16 KiB stand-in for the GBA BIOS, for testing
@ the GBA controller in Dolphin's "GBA (Integrated)" (mGBA), which won't
@ start without a BIOS file. It is NOT a BIOS replacement: all it does is
@ receive a JOY Bus multiboot image the way SameBoy GC sends it and start
@ it, and implement the one SWI the controller program uses (Halt).
@ mGBA accepts any 16 KiB file whose first seven vectors are short forward
@ branches.
@
@ Copyright (c) 2026 SameBoy GC contributors. MIT licence, see tests/LICENSE.

	.section .vectors, "ax"
	.arm
	.global _start
_start:
	b	reset		@ 0x00 reset
	b	hang		@ 0x04 undefined instruction
	b	swi		@ 0x08 SWI
	b	hang		@ 0x0C prefetch abort
	b	hang		@ 0x10 data abort
	b	hang		@ 0x14 reserved
	b	irq		@ 0x18 IRQ (never enabled)
	b	irq		@ 0x1C FIQ

irq:	subs	pc, lr, #4
hang:	b	hang

@ Every SWI is Halt (SWI 2): enough for the controller program.
swi:
	mov	r0, #0x04000000
	mov	r1, #0
	strb	r1, [r0, #0x301]	@ HALTCNT
	movs	pc, lr

reset:
	mov	r0, #0xD3		@ SVC, IRQ/FIQ off
	msr	cpsr_c, r0
	ldr	sp, =0x03007FE0
	mov	r0, #0xDF		@ System
	msr	cpsr_c, r0
	ldr	sp, =0x03007F00
	bl	stub_main		@ returns the entry point
	mov	r1, #0x1F		@ System, interrupts on (IME is 0)
	msr	cpsr_c, r1
	bx	r0

	.pool
