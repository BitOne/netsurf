/*
 * Copyright 2007-2008 James Bursa <bursa@users.sourceforge.net>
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

/** \file
 * Content for image/svg (interface).
 */

#ifndef _NETSURF_IMAGE_SVG_H_
#define _NETSURF_IMAGE_SVG_H_

struct content;

nserror svg_init(void);

/**
 * Get the size that a picture asks for.
 *
 * \param c       content
 * \param width   gets the width, 0 if it has none
 * \param height  gets the height, 0 if it has none
 * \param ratio   gets width / height, 0 if it has none
 * \return false if the content is not a SVG picture
 */
bool svg_own_size(struct content *c, float *width, float *height,
		float *ratio);

struct svgtiny_diagram;
struct svg_filter_place;
struct svgtiny_primitive;
struct picture;
struct rect;
struct redraw_context;

/** Draw a diagram with a matrix. */
bool svg_draw_diagram(const struct redraw_context *ctx,
		struct svgtiny_diagram *d, const float m[6],
		const struct rect *clip);

/** Draw the image of a filter if it is a part of the drawing. */
void svg_draw_filter_image(const struct svg_filter_place *at,
		const struct svgtiny_primitive *p, const float part[4],
		const struct rect *cut, struct picture *out);

/** Prepare a picture for drawing with a size, if it is a SVG picture. */
void svg_set_size(struct content *c, int width, int height);

#endif
