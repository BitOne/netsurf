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
 * Interface to the loops for the pixels of videos.
 *
 * A build with NETSURF_FASM leaves the C code out and has to bring these
 * functions itself, see media_rows.asm in frontends/kolibrios/sys. Both know
 * the places of the members in these structures.
 */

#ifndef NETSURF_HTML_MEDIA_ROWS_H
#define NETSURF_HTML_MEDIA_ROWS_H

#include <stdint.h>

/** Samples that the loops work on at once */
#define PART 8

/** What eight samples of a new row are made of */
struct step {
	uint32_t place[PART];
	int16_t weight[PART];
};

/** Numbers for a row of pixels */
struct media_row {
	int16_t weight[PART];
	int16_t black[PART];
	int16_t factor[5][PART];
	const uint8_t *from[4];
};

/**
 * Make a row with another width.
 *
 * \param out    the new row
 * \param in     the old row
 * \param steps  what the samples of the new row are made of
 * \param count  samples in the new row, a multiple of PART
 */
void media_row_stretch(uint8_t *out, const uint8_t *in,
		const struct step *steps, int count);

/**
 * Mix two rows of brightness and give them their colours.
 *
 * \param out    the pixels: red, green, blue and 255
 * \param row    the numbers for this row
 * \param count  number of pixels, a multiple of PART
 */
void media_row_rgb(uint32_t *out, const struct media_row *row, int count);

#endif
