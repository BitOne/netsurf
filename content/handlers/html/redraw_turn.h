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
 * Painting of vertical text.
 *
 * Text is painted as if its lines were horizontal. The plotters here turn
 * what they get by 90 degrees. The point 0, 0 stays at its place.
 */

#ifndef NETSURF_HTML_REDRAW_TURN_H
#define NETSURF_HTML_REDRAW_TURN_H

#include <stdbool.h>
#include "utils/errors.h"
#include "netsurf/plotters.h"
#include "netsurf/types.h"
#include "html/box.h"

/** Plotters that turn. */
struct html_turned {
	struct redraw_context ctx; /**< what to paint with */
	struct rect clip; /**< the clip area for these plotters */
	const struct redraw_context *to; /**< what they paint to */
	bool left; /**< they turn to the left */
};

/** A box along its line. */
struct html_line_place {
	int x; /**< place along the line */
	int y; /**< place below the line above */
	int width; /**< length along the line */
	int height;
};

/**
 * Get plotters for vertical text.
 *
 * \param t     filled
 * \param mode  writing mode of the text, not 0
 * \param clip  current clip area
 * \param ctx   current plotters, they must live longer than t
 */
void html_turn_plotters(struct html_turned *t, unsigned char mode,
		const struct rect *clip, const struct redraw_context *ctx);

/**
 * Get a place for the plotters that turn.
 *
 * \param mode  writing mode, 0 for horizontal text
 * \param x     place of the padding edge of a box
 * \param y     place of the padding edge
 * \param w     width of the box
 * \param h     height of the box
 * \param out   filled with its place along the line
 */
void html_turn_place(unsigned char mode, int x, int y, int w, int h,
		struct html_line_place *out);

/**
 * Get the side of a box where its lines start.
 *
 * \param mode  writing mode, 0 for horizontal text
 */
static inline enum box_side html_line_start(unsigned char mode)
{
	return mode == 0 ? LEFT : mode == CSS_WRITING_MODE_SIDEWAYS_LR ?
			BOTTOM : TOP;
}

/** Get the side of a box where its lines end. */
static inline enum box_side html_line_end(unsigned char mode)
{
	return html_line_start(mode) ^ 2;
}

#endif
