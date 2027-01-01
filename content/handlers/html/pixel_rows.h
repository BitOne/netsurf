/*
 * This file is part of NetSurf, http://www.netsurf-browser.org/
 *
 * NetSurf is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; version 2 of the License.
 */

/**
 * \file
 * Work on rows of pixels, several at once where the processor can.
 */

#ifndef NETSURF_HTML_PIXEL_ROWS_H
#define NETSURF_HTML_PIXEL_ROWS_H

#include <stdint.h>

#ifdef __SSE2__
#include <emmintrin.h>
#endif

/** Make all pixels of a row opaque. */
static inline void pixel_row_opaque(uint32_t *row, int count)
{
	int x = 0;

#ifdef __SSE2__
	const __m128i alpha = _mm_set1_epi32((int) 0xff000000);

	for (; x + 4 <= count; x += 4)
		_mm_storeu_si128((__m128i *) (row + x), _mm_or_si128(alpha,
				_mm_loadu_si128((__m128i *) (row + x))));
#endif
	for (; x < count; x++)
		row[x] |= 0xff000000;
}

/**
 * Mix a row of opaque pixels with another one.
 *
 * \param row    pixels, updated
 * \param from   pixels that go above them
 * \param count  number of pixels
 * \param part   how much of the pixels above is seen, 0 to 32767
 */
static inline void pixel_row_mix(uint32_t *row, const uint32_t *from,
		int count, int part)
{
	int x = 0, i, a, b;
	uint32_t out;

#ifdef __SSE2__
	const __m128i alpha = _mm_set1_epi32((int) 0xff000000);
	const __m128i parts = _mm_set1_epi32((32768 - part) << 16 | part);
	const __m128i half = _mm_set1_epi32(16384);
	const __m128i zero = _mm_setzero_si128();

	for (; part > 0 && x + 4 <= count; x += 4) {
		__m128i over = _mm_loadu_si128((const __m128i *) (from + x));
		__m128i below = _mm_loadu_si128((__m128i *) (row + x));
		__m128i low = _mm_unpacklo_epi8(over, below);
		__m128i high = _mm_unpackhi_epi8(over, below);
		__m128i p[4] = { _mm_unpacklo_epi8(low, zero),
				_mm_unpackhi_epi8(low, zero),
				_mm_unpacklo_epi8(high, zero),
				_mm_unpackhi_epi8(high, zero) };

		if (_mm_movemask_epi8(_mm_cmpeq_epi8(over, below)) == 0xffff)
			continue;
		for (i = 0; i < 4; i++)
			p[i] = _mm_srli_epi32(_mm_add_epi32(_mm_madd_epi16(
					p[i], parts), half), 15);
		_mm_storeu_si128((__m128i *) (row + x), _mm_or_si128(alpha,
				_mm_packus_epi16(_mm_packs_epi32(p[0], p[1]),
				_mm_packs_epi32(p[2], p[3]))));
	}
#endif
	for (; x < count; x++) {
		out = 0xff000000;
		for (i = 0; i < 24; i += 8) {
			a = from[x] >> i & 255;
			b = row[x] >> i & 255;
			out |= (uint32_t) ((a * part + b * (32768 - part) +
					16384) >> 15) << i;
		}
		row[x] = out;
	}
}

#endif
