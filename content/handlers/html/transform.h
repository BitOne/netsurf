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
 * CSS transforms of boxes.
 *
 * A box that is only moved gets another place in the layout. A box that is
 * scaled, turned or skewed keeps its place, and is a layer that is painted
 * through its matrix.
 */

#ifndef NETSURF_HTML_TRANSFORM_H
#define NETSURF_HTML_TRANSFORM_H

#include <stdbool.h>
#include <stdio.h>
#include <libcss/libcss.h>

struct box;
struct rect;
struct redraw_context;

/** The transform of a box that was laid out. */
struct box_transform {
	int x; /**< part of the place of the box that is not from the layout */
	int y;
	/**
	 * Matrix for points from the padding corner of the box, for a box with
	 * the flag TRANSFORMED. The point x, y goes to
	 * m[0] * x + m[2] * y + m[4], m[1] * x + m[3] * y + m[5],
	 * both divided by m[6] * x + m[7] * y + m[8].
	 */
	double m[9];
	/** Matrix of the style without the move above, for points in space. */
	double full[16];
	/** Matrix of the box in the space that it shares with others. */
	double space[16];
	struct box *root; /**< outer box of that space, or NULL */
	bool hidden; /**< the box is behind the viewer or shows its back */
};

/** Whether a style has a transform. */
bool html_style_has_transform(const css_computed_style *style);

/**
 * Get the opacity of a box that is painted as a group.
 *
 * \return a value from 0 to 1, 1 also for a box that can not be a group
 */
float html_box_opacity(const struct box *box);

/**
 * Whether a box holds all positioned boxes in it, also the fixed ones.
 *
 * Such a box also is a stacking context.
 */
bool html_box_holds_all(const struct box *box);

/**
 * Get the box around a box, for all that clips, moves or holds it.
 *
 * \return NULL for the page and for fixed boxes in the top layer, which only
 *         the window holds
 */
struct box *html_box_above(const struct box *box);

/** Whether a box has a transform that applies to it. */
bool html_box_has_transform(const struct box *box);

/** Find the closest box above a box that has a transform, or NULL. */
struct box *html_transform_above(const struct box *box);

/** Find the closest box above a box that has a matrix, or NULL. */
struct box *html_matrix_above(const struct box *box);

/** Set the transform of a box from its style and size, and move the box. */
void html_transform_box(struct box *box, const css_unit_ctx *ctx);

/**
 * Get the transform of an SVG element, which may depend on the size of a box
 * that is not known here.
 *
 * \param style   style of the element
 * \param ctx     unit conversion context
 * \param m       updated with a matrix of six numbers, then with what is added
 *                to the fifth number for each unit of width and of height, and
 *                with the same for the sixth number
 * \param origin  updated with the place of the origin and what is added to it
 *                for each unit of width, then the same downwards with height
 */
void html_transform_svg(const css_computed_style *style,
		const css_unit_ctx *ctx, double m[10], double origin[4]);

/** Get the smallest rectangle around a rectangle after a matrix. */
void html_matrix_bounds(const double m[9], double side[4]);

/** Find the matrix that undoes another one. Returns false if there is none. */
bool html_matrix_invert(const double m[9], double out[9]);

/**
 * Find the point that a matrix moves to a place.
 *
 * \return false if there is none
 */
bool html_matrix_find(const double m[9], double *x, double *y);

/** Make the matrix for points in space that changes nothing. */
void html_matrix_identity(double m[16]);

/** Multiply a matrix for points in space by another one on its right side. */
void html_matrix_multiply(double m[16], const double by[16]);

/**
 * Get the perspective of a box.
 *
 * \param m  updated with a matrix for points from the padding corner of the box
 */
void html_transform_perspective(const struct box *box, const css_unit_ctx *ctx,
		double m[16]);

/**
 * Get where a rectangle in a box is on the page.
 *
 * \param box   box, its matrix and those of the boxes around it are used
 * \param side  left, top, right and bottom side in page coordinates, updated
 */
void html_transform_bounds(const struct box *box, double side[4]);

/** Do the same with whole numbers. */
void html_transform_rect(const struct box *box, struct rect *r);

/**
 * Write the computed values of transform and transform-origin.
 *
 * \param f       file to write to
 * \param style   style of the element
 * \param ctx     unit conversion context
 * \param width   width of the border box, 0 if there is no box
 * \param height  height of the border box
 */
void html_transform_dump(FILE *f, const css_computed_style *style,
		const css_unit_ctx *ctx, int width, int height);

/** Paints something. The clip rectangle is in the coordinates it paints in. */
typedef bool (*html_paint)(const struct redraw_context *ctx,
		const struct rect *clip, void *pw);

/**
 * Paint through a matrix.
 *
 * \param ctx    context to paint to
 * \param m      matrix from what is painted to the context
 * \param clip   visible part of the context
 * \param area   what is painted, before the matrix
 * \param paint  function that paints
 * \param pw     argument for it
 * \return false on failure
 */
bool html_paint_matrix(const struct redraw_context *ctx, const double m[9],
		const struct rect *clip, const struct rect *area,
		html_paint paint, void *pw);

/**
 * Paint to a bitmap, then through a matrix. The arguments are those of
 * html_paint_matrix(). What is painted can read the pixels below it exactly.
 * It is painted with some space around what is seen: the reach.
 */
bool html_paint_matrix_apart(const struct redraw_context *ctx,
		const double m[9], const struct rect *clip,
		const struct rect *area, int reach, html_paint paint, void *pw);

/** Whether a box is an inline one, its content is in the boxes after it. */
bool html_box_is_span(const struct box *box);

/** Whether a box and its content are painted as one, with an effect. */
bool html_box_is_group(const struct box *box);

#endif
