/*
 * Copyright 2026 The NetSurf Browser Project
 *
 * This file is part of NetSurf, http://www.netsurf-browser.org/
 *
 * NetSurf is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; version 2 of the License.
 *
 * NetSurf is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program.  If not, see <http://www.gnu.org/licenses/>.
 */

/**
 * \file
 * Implementation of the loops for the pixels of videos.
 */

#include "html/media_rows.h"

#ifndef NETSURF_FASM

/** Multiply a colour with a factor and keep the upper half, rounded down. */
static int part_of(int colour, int factor)
{
	int product = colour * factor;

	return product >= 0 ? product / 65536 : -((65535 - product) / 65536);
}

/** Make a colour of a pixel from 32 times its value. */
static uint8_t to_byte(int value)
{
	return value < 0 ? 0 : value >= 256 * 32 ? 255 : value / 32;
}

/* exported function documented in html/media_rows.h */
void media_row_stretch(uint8_t *out, const uint8_t *in,
		const struct step *steps, int count)
{
	const uint8_t *at;
	int i, k;

	for (i = 0; i < count; i += PART, steps++) {
		for (k = 0; k < PART; k++) {
			at = in + steps->place[k];
			out[i + k] = (at[0] * (128 - steps->weight[k]) +
					at[1] * steps->weight[k] + 64) / 128;
		}
	}
}

/* exported function documented in html/media_rows.h */
void media_row_rgb(uint32_t *out, const struct media_row *row, int count)
{
	uint8_t *p = (uint8_t *) out;
	int i, y, u, v;

	for (i = 0; i < count; i++, p += 4) {
		y = (row->from[0][i] * (128 - row->weight[0]) +
				row->from[1][i] * row->weight[0] + 64) / 128;
		y = y > row->black[0] ? y - row->black[0] : 0;
		y = part_of(y * 256, row->factor[0][0]) + 16;
		u = (row->from[2][i / 2] - 128) * 256;
		v = (row->from[3][i / 2] - 128) * 256;
		p[0] = to_byte(y + part_of(v, row->factor[1][0]));
		p[1] = to_byte(y - part_of(u, row->factor[2][0]) -
				part_of(v, row->factor[3][0]));
		p[2] = to_byte(y + part_of(u, row->factor[4][0]));
		p[3] = 255;
	}
}

#endif
