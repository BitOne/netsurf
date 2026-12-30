/*
 * This file is part of NetSurf, http://www.netsurf-browser.org/
 *
 * NetSurf is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; version 2 of the License.
 */

/**
 * \file
 * Pictures that scripts draw in canvas elements.
 *
 * The pixels are the bitmap that is painted on the page. Their colours are
 * not multiplied by the opacity, so that scripts read back what they wrote.
 */

#ifndef NETSURF_HTML_CANVAS_H
#define NETSURF_HTML_CANVAS_H

#include <stdbool.h>
#include <stdint.h>

struct bitmap;
struct dom_node;
struct plot_paint;

/** How new pixels are put on those that are there. Scripts know the order. */
enum canvas_operator {
	CANVAS_SOURCE_OVER,
	CANVAS_SOURCE_IN,
	CANVAS_SOURCE_OUT,
	CANVAS_SOURCE_ATOP,
	CANVAS_DESTINATION_OVER,
	CANVAS_DESTINATION_IN,
	CANVAS_DESTINATION_OUT,
	CANVAS_DESTINATION_ATOP,
	CANVAS_LIGHTER,
	CANVAS_COPY,
	CANVAS_XOR,
	CANVAS_CLEAR,
	CANVAS_BLEND	/**< the first blend mode, the others follow */
};

/** Pixels of a picture that is drawn */
struct canvas_pixels {
	const uint32_t *p;	/**< red in the lowest byte */
	int w, h;
	int stride;		/**< pixels from one row to the next */
	uint32_t *own;		/**< free this, or NULL */
};

/** A path with its fill rule */
struct canvas_path {
	const float *p;
	unsigned int n;
	bool even_odd;
};

/** What to draw */
struct canvas_draw {
	struct canvas_path path;
	double matrix[6];	/**< from the path to the canvas */
	bool stroke;
	enum canvas_operator op;
	double alpha;		/**< from 0 to 1 */
	uint32_t colour;	/**< with the opacity in the highest byte */
	const struct plot_paint *paint;	/**< instead of the colour, or NULL */
	double line_width, miter, dash_start;
	int cap, join;		/**< 0 is usual, 1 round, 2 square or bevel */
	const float *dash;
	unsigned int dash_count;
	uint32_t shadow;	/**< colour of the shadow */
	double shadow_blur, shadow_x, shadow_y;
	const struct canvas_path *clip;	/**< in the space of the canvas */
	unsigned int clip_count;
};

/** Give an element an empty canvas. It loses the one that it had. */
bool html_canvas_create(struct dom_node *n, int w, int h);

/** Get the bitmap of an element, or NULL. */
struct bitmap *html_canvas_bitmap(struct dom_node *n);

/** Draw on the canvas of an element. False without memory. */
bool html_canvas_draw(struct dom_node *n, const struct canvas_draw *draw);

/** Tell if a path covers a point. The rest of the drawing is not used. */
bool html_canvas_hit(const struct canvas_draw *draw, double x, double y);

/**
 * Get the pixels of the canvas or the picture of an element.
 *
 * \param n    canvas, img or image element
 * \param out  updated, free the member own
 * \return 1 for pixels, 0 if there are none yet, -1 if there will be none
 */
int html_canvas_source(struct dom_node *n, struct canvas_pixels *out);

/** Copy pixels from a canvas. What is outside of it is empty. */
void html_canvas_get(struct dom_node *n, int x, int y, int w, int h,
		uint32_t *out);

/** Copy an area of a picture to a canvas. */
void html_canvas_put(struct dom_node *n, const uint32_t *p, int stride, int x,
		int y, int w, int h);

/** Make a PNG file of a canvas. Free the result. */
unsigned char *html_canvas_png(struct dom_node *n, size_t *size);

#endif
