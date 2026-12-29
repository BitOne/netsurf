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
 * Lines and marks drawn with a text (interface).
 */

#ifndef NETSURF_HTML_TEXT_DECORATION_H_
#define NETSURF_HTML_TEXT_DECORATION_H_

#include <stdbool.h>

struct box;
struct html_content;
struct plot_font_style;
struct rect;
struct redraw_context;

/**
 * Draw the lines of text-decoration of an element.
 *
 * \param html      the document
 * \param box       box of the element
 * \param x_parent  place of the parent of the box
 * \param y_parent  place of the parent of the box
 * \param clip      visible area
 * \param scale     scale of the page
 * \param over      draw the lines over the text, not those under it
 * \param ctx       context to draw with
 * \return false after an error
 */
bool html_draw_decoration(const struct html_content *html, struct box *box,
		int x_parent, int y_parent, const struct rect *clip,
		float scale, bool over, const struct redraw_context *ctx);

/**
 * Get how far the lines and shadows of a text can be outside its box.
 *
 * \param html   the document
 * \param style  style of the text
 * \return a distance in pixels
 */
int html_text_reach(const struct html_content *html,
		const css_computed_style *style);

/**
 * Draw the marks of text-emphasis.
 *
 * \param html    the document
 * \param box     box with the text
 * \param fstyle  style of the text
 * \param length  how much of the text is drawn
 * \param x       place of the box
 * \param y       place of the box
 * \param scale   scale of the page
 * \param ctx     context to draw with
 * \return false after an error
 */
bool html_draw_emphasis(const struct html_content *html,
		const struct box *box, const struct plot_font_style *fstyle,
		size_t length, int x, int y, float scale,
		const struct redraw_context *ctx);

/**
 * Get a shadow of a text.
 *
 * \param html    the document
 * \param style   style of the text
 * \param index   number of the shadow, 0 is the topmost
 * \param x       updated to its distance to the right
 * \param y       updated to its distance down
 * \param blur    updated to its blur
 * \param colour  updated to its colour
 * \return false if there are not so many shadows
 */
bool html_get_text_shadow(const struct html_content *html,
		const css_computed_style *style, int index, int *x, int *y,
		int *blur, css_color *colour);

/** Blur in pixels from which a shadow is too faint to be drawn. */
#define MAX_BLUR 6

#endif
