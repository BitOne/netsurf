/*
 * This file is part of NetSurf, http://www.netsurf-browser.org/
 *
 * NetSurf is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; version 2 of the License.
 */

/**
 * \file
 * Pack a file as one LZ4 block without a frame, for the loader in boot.asm.
 *
 * Usage: pack FILE PACKED_FILE
 */

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/** Shortest match of the format */
#define LEAST 4
/** Farthest match of the format */
#define REACH 65535
/** Most places that are tried for a match */
#define TRIES 256
#define HASH_BITS 17
/** The format wants this many bytes at the end that are not in a match */
#define LAST_BYTES 5
/** The last match starts at least this far from the end */
#define LAST_START 12

static uint8_t *in, *out;
static size_t size, done;
static int32_t *head, *chain;

/** Get a sum over the four bytes at a place. */
static uint32_t hash_at(size_t at)
{
	uint32_t v;

	memcpy(&v, in + at, 4);
	return v * 2654435761u >> (32 - HASH_BITS);
}

/** Find the longest match for a place. Returns its length or 0. */
static size_t find_match(size_t at, size_t *from)
{
	size_t best = LEAST - 1, room = size - LAST_BYTES - at, n;
	int32_t p = head[hash_at(at)];
	int tries;

	for (tries = 0; p >= 0 && at - p <= REACH && tries < TRIES; tries++) {
		if (best < room && in[p + best] == in[at + best]) {
			for (n = 0; n < room && in[p + n] == in[at + n]; n++)
				;
			if (n > best) {
				best = n;
				*from = p;
			}
		}
		p = chain[p];
	}
	return best < LEAST ? 0 : best;
}

/** Write the rest of a length that did not fit in four bits. */
static void put_rest(size_t n)
{
	for (; n >= 255; n -= 255)
		out[done++] = 255;
	out[done++] = n;
}

/** Write bytes as they are and a match, which has length 0 at the end. */
static void put(size_t start, size_t count, size_t match, size_t distance)
{
	size_t more = match > 0 ? match - LEAST : 0;

	out[done++] = (count < 15 ? count : 15) << 4 | (more < 15 ? more : 15);
	if (count >= 15)
		put_rest(count - 15);
	memcpy(out + done, in + start, count);
	done += count;
	if (match == 0)
		return;
	out[done++] = distance;
	out[done++] = distance >> 8;
	if (more >= 15)
		put_rest(more - 15);
}

/** Make the places up to another one known. */
static size_t learn(size_t at, size_t end)
{
	uint32_t h;

	for (; at < end; at++) {
		if (at + LEAST > size)
			continue;
		h = hash_at(at);
		chain[at] = head[h];
		head[h] = at;
	}
	return end;
}

/** Pack all. A match waits if the next place has a longer one. */
static void pack(void)
{
	size_t at = 0, start = 0, from = 0, next_from = 0, n, next;

	while (at + LAST_START <= size) {
		n = find_match(at, &from);
		learn(at, at + 1);
		if (n == 0) {
			at++;
			continue;
		}
		while (at + 1 + LAST_START <= size) {
			next = find_match(at + 1, &next_from);
			if (next <= n)
				break;
			at++;
			learn(at, at + 1);
			n = next;
			from = next_from;
		}
		put(start, at - start, n, at - from);
		at = start = learn(at + 1, at + n);
	}
	put(start, size - start, 0, 0);
}

/** Read the file, pack it and write the result. */
int main(int argc, char **argv)
{
	FILE *f = argc == 3 ? fopen(argv[1], "rb") : NULL;
	size_t i;

	if (f == NULL) {
		fprintf(stderr, "usage: pack FILE PACKED_FILE\n");
		return 1;
	}
	fseek(f, 0, SEEK_END);
	size = ftell(f);
	rewind(f);
	in = malloc(size + 1);
	out = malloc(size + size / 255 + 64);
	head = malloc(sizeof(*head) << HASH_BITS);
	chain = malloc(sizeof(*chain) * (size + 1));
	if (in == NULL || out == NULL || head == NULL || chain == NULL ||
			fread(in, 1, size, f) != size)
		return 1;
	fclose(f);
	for (i = 0; i < (size_t) 1 << HASH_BITS; i++)
		head[i] = -1;
	pack();
	f = fopen(argv[2], "wb");
	if (f == NULL || fwrite(out, 1, done, f) != done || fclose(f) != 0)
		return 1;
	printf("%zu bytes packed to %zu\n", size, done);
	return 0;
}
