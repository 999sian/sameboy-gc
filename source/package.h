/* SPDX-License-Identifier: WTFPL */
#ifndef SBGC_PACKAGE_H
#define SBGC_PACKAGE_H
#include <stddef.h>
#include <stdint.h>
#include <stdbool.h>
#define PACKAGE_HEADER 320
#define MAX_DOL (6u << 20)
#define ART_SIZE (128 + 128 * 128 * 2)
bool PackageValid(const uint8_t *data, size_t size, unsigned app, unsigned channel, const uint8_t key[32]);
bool DolValid(const uint8_t *data, size_t size);
void ArtName(char out[73], const char *name);
#endif
