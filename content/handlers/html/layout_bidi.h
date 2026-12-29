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
 * Order of the boxes on lines with text from right to left (interface).
 */

#ifndef NETSURF_HTML_LAYOUT_BIDI_H
#define NETSURF_HTML_LAYOUT_BIDI_H

#include <stdbool.h>

struct box;
struct html_content;

/**
 * Find the directions of the text in some lines.
 *
 * Texts are split where the direction changes. The field bidi of the container
 * tells if there is something to put in order.
 *
 * \param content    memory pool for new boxes
 * \param container  inline container
 * \param from       first box of a paragraph, no lines are known from there
 * \return false on memory exhaustion
 */
bool layout_bidi_prepare(struct html_content *content, struct box *container,
		struct box *from);

/** Get the width of a line with the spaces that hang over its end. */
int layout_bidi_width(const struct box *first, const struct box *end);

/** Whether the lines of a paragraph start at the right. */
bool layout_bidi_is_rtl(const struct box *first);

/**
 * Put the boxes of a line in the order in which they are seen.
 *
 * \param content  memory pool for new boxes
 * \param first    first box of the line, in a container with something to order
 * \param end      box after the line, or NULL
 * \param hang     width of the spaces that hang over its end
 * \return false on memory exhaustion
 */
bool layout_bidi_order(struct html_content *content, struct box *first,
		const struct box *end, int hang);

#endif
