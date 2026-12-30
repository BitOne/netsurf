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
 * Effects on a box and all that is in it: opacity, clip-path, masks, filters
 * and blend modes.
 */

#ifndef NETSURF_HTML_REDRAW_GROUP_H
#define NETSURF_HTML_REDRAW_GROUP_H

#include <stdbool.h>

struct box;
struct html_paint;
struct rect;
struct redraw_context;
struct picture;
struct bitmap;

/** Paint something that is inside an area. */
typedef bool (*html_group_painter)(void *pw, const struct rect *area);

/** Whether a style has an effect other than opacity. */
bool html_group_has_effect(const struct box *box);

/** Get the blend mode of a box, or NULL. */
const char *html_group_blend_mode(const struct box *box);

/** Get how far the filters of a box reach out of it, in pixels. */
int html_group_reach(const struct html_paint *p);

/** Whether a box changes the look of what is below it. */
bool html_group_has_backdrop(const struct box *box);

/** Whether a box or its content is changed by a filter. */
bool html_group_has_filter(const struct box *box);

/** Whether what is outside of a box is not seen by filters of the backdrop. */
bool html_group_is_backdrop_root(const struct box *box);

/** How to paint a group */
struct html_group {
	const struct html_paint *place;	/**< place of the box */
	const double *matrix;	/**< from the place to the screen, or NULL */
	struct rect area;	/**< area to paint */
	struct rect seen;	/**< part of the area that is changed */
	float opacity;		/**< from 0 to 1 */
	bool filters;		/**< use the filters */
	bool others;		/**< use all other effects */
	const struct picture *below;	/**< size of the area, or NULL */
	/** What the box is blended with, NULL if it is all on the screen */
	const struct picture *behind;
};

/**
 * Paint a group with its effects.
 *
 * \param g      what to paint
 * \param paint  function that paints the group
 * \param pw     context for the function
 * \return false if drawing failed
 */
bool html_group_paint(const struct html_group *g, html_group_painter paint,
		void *pw);

/** Keep what is on the screen as an opaque picture. */
struct bitmap *html_group_keep(const struct redraw_context *ctx,
		const struct rect *area);

/** Paint something alone. The caller frees the pixels of the picture. */
bool html_group_alone(const struct redraw_context *ctx,
		const struct rect *area, html_group_painter paint, void *pw,
		struct picture *out);

/**
 * Read what is on the screen as an opaque picture.
 *
 * \return false if the area can not be read, else the caller frees the pixels
 */
bool html_group_read(const struct redraw_context *ctx, const struct rect *area,
		struct picture *out);

/**
 * Apply the backdrop filters of a box.
 *
 * \param g      place and area of the group
 * \param edge   area of the picture, the box and nothing else
 * \param below  picture of what is below the box, gets the size of the area
 */
void html_group_filter_backdrop(const struct html_group *g,
		const struct rect *edge, struct picture *below);

/**
 * Paint what the backdrop filters of a box make of the picture below it. Only
 * the box itself is painted, not all that hangs out of it.
 *
 * \param g      place and area of the group
 * \param edge   area of the picture, the box and nothing else
 * \param below  picture of what is below the box, changed if this is done
 * \return false if the box has other effects, then nothing is painted
 */
bool html_group_paint_backdrop(const struct html_group *g,
		const struct rect *edge, struct picture *below);

/**
 * Paint something so that it is only seen where there is text.
 *
 * \param ctx    redraw context
 * \param area   area, inside the screen
 * \param paint  function that paints the thing
 * \param text   function that paints the text in black
 * \param pw     context for the functions
 * \return false if drawing failed
 */
bool html_group_in_text(const struct redraw_context *ctx,
		const struct rect *area, html_group_painter paint,
		html_group_painter text, void *pw);

/**
 * Blend a picture with the one below it, and keep the result in the first.
 *
 * \param mode  text that starts with a blend mode
 */
void html_group_blend(struct picture *top, const struct picture *below,
		const char *mode);

/** Draw a picture over an area of the screen. */
bool html_group_show(const struct redraw_context *ctx, const struct rect *area,
		const struct picture *p);

/**
 * Tell if the clip path of a box hides a point.
 *
 * \param x,y  the point in pixels, from the corner of the border of the box
 */
bool html_group_hides(const struct html_content *c, struct box *box, float x,
		float y);

/** Tell if a path of a drawing has a point inside. */
bool html_group_in_path(const float *path, unsigned int length, bool even_odd,
		float x, float y);

#endif
