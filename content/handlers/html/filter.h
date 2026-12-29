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
 * Filters, masks and clip paths that are elements of SVG, used by boxes.
 */

#ifndef NETSURF_HTML_FILTER_H
#define NETSURF_HTML_FILTER_H

#include <stdbool.h>

struct box;
struct html_content;
struct html_paint;
struct picture;
struct rect;
struct redraw_context;

/** Start to fetch the files that the filters of a box are in. */
bool html_filter_fetch(struct html_content *c, struct box *box);

/** Get the text after a url() and the spaces that follow it. */
const char *html_filter_skip(const char *s);

/**
 * Apply a filter element to a picture.
 *
 * \param p     place of the box
 * \param s     value that starts with url()
 * \param area  place of the picture on the screen
 * \param secret  whether the picture depends on the colour of the text
 * \param out   picture to change
 */
void html_filter_apply(const struct html_paint *p, const char *s,
		const struct rect *area, bool *secret, struct picture *out);

/** Get how far a filter reaches out of a box or needs pixels around it. */
float html_filter_reach(const struct html_paint *p, const char *s);

/** Tell if a value is the address of an element of the page that is there. */
bool html_reference_found(const struct html_paint *p, const char *s);

/**
 * Draw what a mask or a clip path lets through.
 *
 * \param p     place of the box
 * \param s     value that starts with url()
 * \param name  name of the property
 * \param clip  area to draw
 */
bool html_reference_draw(const struct html_paint *p, const char *s,
		const char *name, const struct rect *clip);

/**
 * Tell if a clip path that is an element hides a point.
 *
 * \param x,y  the point in pixels, from the corner of the border of the box
 */
bool html_reference_hides(const struct html_paint *p, const char *s, float x,
		float y);

/** Tell if a value refers to a mask element that is there. */
bool html_reference_is_mask(const struct html_paint *p, const char *s);

/** Free all that is known about references of boxes. */
void html_reference_forget(struct html_content *c);

#endif
