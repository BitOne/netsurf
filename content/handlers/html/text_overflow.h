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
 * Lines that are cut because they are too long (interface).
 *
 * This is for text-overflow and line-clamp.
 */

#ifndef NETSURF_HTML_TEXT_OVERFLOW_H
#define NETSURF_HTML_TEXT_OVERFLOW_H

#include <stdbool.h>
#include <stddef.h>
#include "netsurf/types.h"

struct box;
struct html_content;
struct redraw_context;

/** The place where a line is cut. */
struct text_cut {
	const struct box *box;	/**< first box that is not drawn whole */
	size_t length;		/**< bytes of its text that are drawn */
	bool whole;		/**< the box is drawn whole */
	int x;			/**< place of the sign, from the container */
	int shift;		/**< how far text from right to left moves */
	const char *sign;	/**< text that comes in place of the rest */
	size_t sign_length;	/**< bytes of the sign */
};

/**
 * Tell if lines of a container can be cut.
 *
 * \param container  the container of the lines
 */
bool html_can_cut_lines(const struct box *container);

/**
 * Find where a line is cut.
 *
 * \param html   content
 * \param first  first box of the line
 * \param cut    updated with the place
 * \return whether the line is cut
 */
bool html_find_cut(const struct html_content *html, const struct box *first,
		struct text_cut *cut);

/**
 * Draw the sign for the text that is left out.
 *
 * \param html        content
 * \param cut         place where the line is cut
 * \param x           coordinate of the container
 * \param y           coordinate of the container
 * \param scale       scale of the page
 * \param background  colour behind the text
 * \param ctx         current redraw context
 * \return false if drawing failed
 */
bool html_draw_cut(const struct html_content *html,
		const struct text_cut *cut, int x, int y, float scale,
		colour background, const struct redraw_context *ctx);

#endif
