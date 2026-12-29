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
 * Boxes in space: perspective, and boxes that share one space.
 */

#ifndef NETSURF_HTML_SPACE_H
#define NETSURF_HTML_SPACE_H

#include <stdbool.h>
#include <libcss/libcss.h>

struct box;
struct html_content;

/**
 * Get the box of the element that holds the element of a box.
 *
 * \return the box, or NULL if that element has none
 */
struct box *html_space_parent(const struct box *box);

/** Whether the children of a box are in the same space as the box. */
bool html_space_is_kept(const struct box *box);

/** Whether a box is in the same space as the one that holds it. */
bool html_space_has(const struct box *box);

/** Whether a box is not seen from its back. */
bool html_space_hides_back(const struct box *box);

/** Get the outer box of the space that a box is in, or NULL. */
struct box *html_space_root(const struct box *box);

/**
 * Get the area that a box reaches after its transform.
 *
 * \param side  left, top, right and bottom side from the padding corner of the
 *              box, updated
 */
void html_space_reach(const struct box *box, const css_unit_ctx *ctx,
		double side[4]);

/** Find the matrices of all layers, and put them in the right order. */
void html_space_update(struct html_content *c);

#endif
