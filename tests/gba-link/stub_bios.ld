/* SameBoy GC test tool: the stand-in GBA BIOS, 16 KiB at address 0. */

OUTPUT_ARCH(arm)
ENTRY(_start)

MEMORY {
	bios : ORIGIN = 0x00000000, LENGTH = 16K
}

SECTIONS {
	.text : {
		KEEP(*(.vectors))
		*(.text .text.*)
		*(.rodata .rodata.*)
		. = 16K; /* mGBA only loads a BIOS of exactly 16 KiB */
	} > bios

	/DISCARD/ : {
		*(.data .data.* .bss .bss.* COMMON .ARM.exidx* .ARM.extab* .comment .note*)
	}
}
