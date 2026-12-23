/* SPDX-License-Identifier: WTFPL */
#include "package.h"
#include <string.h>
#include <sodium/crypto_hash_sha256.h>
#include <sodium/crypto_sign_ed25519.h>

static uint32_t read32(const uint8_t *p)
{
	return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3];
}

bool DolValid(const uint8_t *data, size_t size)
{
	if (!data || size <= 256 || size > MAX_DOL)
		return false;
	uint32_t entry = read32(data + 224);
	bool executable = false;
	for (unsigned i = 0; i < 18; i++) {
		uint32_t offset = read32(data + 4 * i);
		uint32_t address = read32(data + 72 + 4 * i);
		uint32_t length = read32(data + 144 + 4 * i);
		if (!length)
			continue;
		if (offset < 256 || offset > size || length > size - offset ||
		    address < 0x80003100 || address >= 0x81800000 || length > 0x81800000 - address)
			return false;
		if (i < 7 && entry >= address && entry - address < length)
			executable = true;
	}
	return executable && !(entry & 3);
}

bool PackageValid(const uint8_t *data, size_t size, unsigned app, unsigned channel, const uint8_t key[32])
{
	return data && size > PACKAGE_HEADER && size <= MAX_DOL + PACKAGE_HEADER &&
	       !memcmp(data + 64, "SGC1", 4) && data[68] == app && data[69] == channel &&
	       data[72] && !data[103] && !data[319] &&
	       !crypto_sign_ed25519_verify_detached(data, data + 64, size - 64, key) &&
	       DolValid(data + PACKAGE_HEADER, size - PACKAGE_HEADER);
}

void ArtName(char out[73], const char *name)
{
	static const char hex[] = "0123456789abcdef";
	uint8_t hash[32];
	crypto_hash_sha256(hash, (const unsigned char *)name, strlen(name));
	memcpy(out, "art/", 4);
	for (unsigned i = 0; i < 32; i++) {
		out[4 + 2 * i] = hex[hash[i] >> 4];
		out[5 + 2 * i] = hex[hash[i] & 15];
	}
	strcpy(out + 68, ".art");
}
