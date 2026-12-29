/*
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
 * Order of text that goes from right to left (interface).
 *
 * This is the Unicode Bidirectional Algorithm, UAX #9.
 */

#ifndef NETSURF_UTILS_BIDI_H_
#define NETSURF_UTILS_BIDI_H_

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/** What a character says about the direction. */
enum bidi_class {
	BIDI_L, BIDI_R, BIDI_AL, BIDI_EN, BIDI_ES, BIDI_ET, BIDI_AN, BIDI_CS,
	BIDI_NSM, BIDI_BN, BIDI_B, BIDI_S, BIDI_WS, BIDI_ON, BIDI_LRE,
	BIDI_LRO, BIDI_RLE, BIDI_RLO, BIDI_PDF, BIDI_LRI, BIDI_RLI, BIDI_FSI,
	BIDI_PDI
};

/** Level of a paragraph that takes the direction of its first letter. */
#define BIDI_AUTO 2

/** Get the class of a character. */
enum bidi_class bidi_class(uint32_t c);

/**
 * Find the levels of the characters of a paragraph.
 *
 * Text of an even level goes from left to right.
 *
 * \param text    the characters
 * \param count   number of characters
 * \param base    level of the paragraph: 0, 1 or BIDI_AUTO
 * \param levels  updated with a level for each character
 * \return the level of the paragraph, or -1 on memory exhaustion
 */
int bidi_find_levels(const uint32_t *text, size_t count, int base,
		uint8_t *levels);

/**
 * Put the parts of a line in the order in which they are seen.
 *
 * \param levels  level of each part
 * \param count   number of parts
 * \param order   updated with the numbers of the parts from left to right
 */
void bidi_order(const uint8_t *levels, size_t count, size_t *order);

#endif
