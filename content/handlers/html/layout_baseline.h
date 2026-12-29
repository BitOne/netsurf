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
 * Baselines of boxes, from their first or last line.
 */

#ifndef NETSURF_HTML_LAYOUT_BASELINE_H
#define NETSURF_HTML_LAYOUT_BASELINE_H

#include <stdbool.h>

#include <libcss/libcss.h>

struct box;

/**
 * Find the baseline of a box that was laid out.
 *
 * \param unit  length conversion context
 * \param box   box to look into
 * \param last  whether to look for the last line and not for the first one
 * \return distance from the top padding edge, or INT_MIN without a line
 */
int layout_baseline_find(const css_unit_ctx *unit, const struct box *box,
		bool last);

/**
 * Find the baseline of an item of a flex or grid container.
 *
 * An item without a line has its baseline at its bottom border edge.
 *
 * \param unit  length conversion context
 * \param item  item that was laid out
 * \param last  whether to look for the last line and not for the first one
 * \return distance from the top border edge
 */
int layout_baseline_item(const css_unit_ctx *unit, const struct box *item,
		bool last);

/**
 * Remember the items that give a flex or grid container its baselines.
 *
 * \param box    the container
 * \param first  item with the first baseline, or NULL
 * \param last   item with the last baseline, or NULL
 */
void layout_baseline_keep(struct box *box, const struct box *first,
		const struct box *last);

#endif
