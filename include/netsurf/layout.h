/*
 * Copyright 2016 Vincent Sanders <vince@netsurf-browser.org>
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
 *
 * Interface to platform-specific layout operation table.
 *
 * This table is part of the layout used to measure glyphs before
 * rendering, previously referred to as font functions.
 *
 * \note This is an old interface within the browser, it has been
 * broken out purely to make the API obvious not as an indication this
 * is the correct approach.
 */

#ifndef _NETSURF_LAYOUT_H_
#define _NETSURF_LAYOUT_H_

#include <stdint.h>

struct plot_font_style;
struct plot_font_face;

struct gui_layout_table
{
	/**
	 * Measure the width of a string.
	 *
	 * \param[in] fstyle plot style for this text
	 * \param[in] string UTF-8 string to measure
	 * \param[in] length length of string, in bytes
	 * \param[out] width updated to width of string[0..length)
	 * \return NSERROR_OK and width updated or appropriate error
	 *          code on faliure
	 */
	nserror (*width)(const struct plot_font_style *fstyle, const char *string, size_t length, int *width);


	/**
	 * Find the position in a string where an x coordinate falls.
	 *
	 * \param[in] fstyle style for this text
	 * \param[in] string UTF-8 string to measure
	 * \param[in] length length of string, in bytes
	 * \param[in] x coordinate to search for
	 * \param[out] char_offset updated to offset in string of actual_x, [0..length]
	 * \param[out] actual_x updated to x coordinate of character closest to x
	 * \return NSERROR_OK and char_offset and actual_x updated or appropriate error code on faliure
	 */
	nserror (*position)(const struct plot_font_style *fstyle, const char *string, size_t length, int x, size_t *char_offset, int *actual_x);


	/**
	 * Find where to split a string to make it fit a width.
	 *
	 * \param[in] fstyle       style for this text
	 * \param[in] string       UTF-8 string to measure
	 * \param[in] length       length of string, in bytes
	 * \param[in] x            width available
	 * \param[out] char_offset updated to offset in string of actual_x, [1..length]
	 * \param[out] actual_x updated to x coordinate of character closest to x
	 * \return NSERROR_OK or appropriate error code on faliure
	 *
	 * On exit, char_offset indicates first character after split point.
	 *
	 * \note char_offset of 0 must never be returned.
	 *
	 *   Returns:
	 *     char_offset giving split point closest to x, where actual_x <= x
	 *   else
	 *     char_offset giving split point closest to x, where actual_x > x
	 *
	 * Returning char_offset == length means no split possible
	 */
	nserror (*split)(const struct plot_font_style *fstyle, const char *string, size_t length, int x, size_t *char_offset, int *actual_x);


	/**
	 * Get the ascent and descent of a font in pixels.
	 *
	 * This entry is optional.
	 *
	 * \param[in] fstyle style of the text
	 * \param[out] ascent distance from the baseline to the top of the font
	 * \param[out] descent distance from the baseline to the bottom
	 * \param[out] line distance between lines that the font asks for
	 * \return NSERROR_OK or appropriate error code on failure
	 */
	nserror (*metrics)(const struct plot_font_style *fstyle, int *ascent, int *descent, int *line);


	/**
	 * Get a measure of the first font of a style, an enum
	 * plot_font_measure, in parts of the size of the style.
	 *
	 * This entry is optional.
	 */
	float (*measure)(const struct plot_font_style *fstyle, uint8_t measure);


	/**
	 * Find the columns of a text that have ink between two heights.
	 *
	 * This entry is optional.
	 *
	 * \param[in] fstyle style of the text
	 * \param[in] string the text in UTF-8
	 * \param[in] length its length in bytes
	 * \param[in] top    first row, relative to the baseline
	 * \param[in] bottom row after the last one, relative to the baseline
	 * \param[out] ink   columns with ink are set to 1, others not changed
	 * \param[in] width  number of columns from the start of the text
	 */
	void (*ink)(const struct plot_font_style *fstyle, const char *string, size_t length, int top, int bottom, uint8_t *ink, int width);


	/**
	 * Get the outline of a text as a path.
	 *
	 * Optional, may be NULL. The text starts at 0 and stands on 0.
	 *
	 * \param fstyle  style of the text
	 * \param string  UTF-8 string
	 * \param length  its length in bytes
	 * \param count   updated to the number of elements of the path
	 * \return the path for the path plotter, free it, or NULL
	 */
	float *(*outline)(const struct plot_font_style *fstyle,
			const char *string, size_t length,
			unsigned int *count);

	/**
	 * Add a font that belongs to a page.
	 *
	 * This entry is optional.
	 *
	 * \param[in] face what the font is for
	 * \param[in] data font file, valid until the font is removed
	 * \param[in] size size of the font file
	 * \return NSERROR_OK or appropriate error code on failure
	 */
	nserror (*add_font)(const struct plot_font_face *face, const uint8_t *data, size_t size);


	/**
	 * Remove the fonts of a page.
	 *
	 * This entry is optional.
	 *
	 * \param[in] document the document given when they were added
	 * \param[in] owner the owner of one font, or NULL for all
	 */
	void (*remove_fonts)(const void *document, const void *owner);
};

#endif
