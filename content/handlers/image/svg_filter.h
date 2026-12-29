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
 * Filter elements of SVG, applied to pictures.
 */

#ifndef NETSURF_IMAGE_SVG_FILTER_H
#define NETSURF_IMAGE_SVG_FILTER_H

#include <stdbool.h>

struct picture;
struct rect;
struct svgtiny_filter;
struct svgtiny_filtering;
struct svgtiny_primitive;

/** Where a filter is used */
struct svg_filter_place {
	float sx, sy;		/**< size of a unit of user space in pixels */
	float tx, ty;		/**< place of its origin in the picture */
	float box[4];		/**< x, y, width and height of the box */
	float viewport[2];	/**< what lengths in percent refer to */
	/**
	 * Draws the image of a primitive.
	 *
	 * \param at    this place
	 * \param p     the primitive
	 * \param part  x, y, width and height of the image in the picture
	 * \param cut   part that can be drawn on, inside the picture
	 * \param out   picture without colours to draw on
	 */
	void (*image)(const struct svg_filter_place *at,
			const struct svgtiny_primitive *p,
			const float part[4], const struct rect *cut,
			struct picture *out);
	void *pw;		/**< for the function that draws images */
	bool in_box;		/**< set to whether primitives use the box */
	/** The picture may tell the page something, updated by filters */
	bool secret;
};

/**
 * Find what a filter can change.
 *
 * \param f      filter
 * \param place  where it is used
 * \param out    left, top, right and bottom in the picture
 */
void svg_filter_region(const struct svgtiny_filter *f,
		const struct svg_filter_place *place, float out[4]);

/** Get how far a filter needs pixels around those that are seen. */
float svg_filter_reach(const struct svgtiny_filter *f,
		const struct svg_filter_place *place);

/** Apply a filter to a picture. */
void svg_filter_apply(const struct svgtiny_filter *f,
		struct svg_filter_place *place, struct picture *p);

/**
 * Apply all filters of a group of shapes, or find how far they reach.
 *
 * \param f      filters
 * \param place  where they are used
 * \param p      picture to change, or NULL
 * \return how far they need pixels around those that are seen
 */
float svg_filter_group(const struct svgtiny_filtering *f,
		struct svg_filter_place *place, struct picture *p);

#endif
