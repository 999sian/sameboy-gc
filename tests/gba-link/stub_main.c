/*
 * SameBoy GC test tool: the JOY Bus multiboot receiver of the stand-in GBA
 * BIOS (see stub_bios.s). It undoes the encryption in
 * source/input/gba.c's gba_upload() and checks its CRC.
 *
 * Copyright (c) 2026 SameBoy GC contributors. MIT licence, see tests/LICENSE.
 */

#include <stdint.h>

#define REG16(a) (*(volatile uint16_t *)(a))
#define REG32(a) (*(volatile uint32_t *)(a))

#define REG_DISPCNT   REG16(0x04000000)
#define REG_RCNT      REG16(0x04000134)
#define REG_JOYCNT    REG16(0x04000140)
#define REG_JOY_RECV  REG32(0x04000150)
#define REG_JOY_TRANS REG32(0x04000154)
#define REG_JOYSTAT   REG16(0x04000158)
#define BG_PALETTE    ((volatile uint16_t *)0x05000000)

#define JOYCNT_RESET 0x0001
#define JOYCNT_RECV  0x0002
#define JOYCNT_SEND  0x0004

/* The GameCube side's multichar constants, byte-swapped (as it uses them). */
#define KEY_SEDO 0x6F646573u /* bswap32('sedo') */
#define KEY_KAWA 0x6177614Bu /* bswap32('Kawa') */
#define KEY_BY   0x20796220u /* bswap32(' by ') */

#define SESSION 0x1234ABCDu /* what the GameCube reads first */

/* Waits for the next word the GameCube writes. Returns 0 and *v on success,
 * -1 if the GameCube reset the link instead. */
static int recv_word(uint32_t *v)
{
	for (;;) {
		uint16_t cnt = REG_JOYCNT;
		if (cnt & JOYCNT_RECV) {
			*v = REG_JOY_RECV;
			REG_JOYCNT = JOYCNT_RECV;
			return 0;
		}
		if (cnt & JOYCNT_RESET) {
			REG_JOYCNT = JOYCNT_RESET;
			return -1;
		}
	}
}

static int decode_size(uint32_t v, uint32_t *size)
{
	for (int i = 0; i < 2; i++) {
		uint32_t x = v ^ (i ? KEY_KAWA : KEY_SEDO);
		if ((x & 0x00F08080) != 0x00F08080)
			continue;
		if (!!(x & 0x200) != (i == 0))
			continue;
		uint32_t s = (x & 0x7F) | (x >> 1 & 0x3F80) | (x >> 2 & 0x4000);
		*size = (s << 3) + 0x200;
		return 0;
	}
	return -1;
}

static uint32_t checksum(uint32_t crc, uint32_t val)
{
	crc ^= val;
	for (int bit = 0; bit < 32; bit++)
		crc = crc & 1 ? crc >> 1 ^ 0xA1C1 : crc >> 1;
	return crc;
}

static void backdrop(uint16_t colour)
{
	BG_PALETTE[0] = colour;
	REG_DISPCNT = 0; /* mode 0, nothing on: the backdrop colour */
}

uint32_t stub_main(void)
{
	volatile uint32_t *ewram = (volatile uint32_t *)0x02000000;

	REG_RCNT = 0xC000; /* JOY Bus mode */

	for (;;) {
		uint32_t v, size, off, key, crc;

		backdrop(0x7C00); /* blue: waiting */
		REG_JOYCNT = JOYCNT_RESET | JOYCNT_RECV | JOYCNT_SEND;
		REG_JOY_TRANS = SESSION;
		REG_JOYSTAT = 0x10; /* waiting for a multiboot image */

		if (recv_word(&v) || decode_size(v, &size) || size > 0x40000)
			continue;
		REG_JOYSTAT = 0; /* busy: don't start another upload */

		for (off = 0; off < 0xC0; off += 4) {
			if (recv_word(&v))
				break;
			ewram[off / 4] = v;
		}
		if (off < 0xC0)
			continue;

		key = KEY_SEDO ^ SESSION;
		crc = 0x15A0;
		for (; off < size; off += 4) {
			if (recv_word(&v))
				break;
			key = key * KEY_KAWA + 1;
			v ^= key ^ -(0x02000000 + off) ^ KEY_BY;
			crc = checksum(crc, v);
			ewram[off / 4] = v;
		}
		if (off < size || recv_word(&v))
			continue;

		key = key * KEY_KAWA + 1;
		v ^= key ^ -(0x02000000 + off) ^ KEY_BY;
		if (v != (crc | size << 16)) {
			backdrop(0x001F); /* red: bad checksum */
			for (volatile int i = 0; i < 1000000; i++)
				;
			continue;
		}

		/* Let the GameCube's last read through, then start the program. */
		while (!(REG_JOYCNT & JOYCNT_SEND))
			;
		REG_JOYCNT = JOYCNT_RESET | JOYCNT_RECV | JOYCNT_SEND;
		*(volatile uint8_t *)0x020000C4 = 3; /* boot mode: JOY Bus */
		return 0x020000E0;
	}
}
