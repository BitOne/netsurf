/*
 * This file is part of NetSurf, http://www.netsurf-browser.org/
 *
 * NetSurf is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; version 2 of the License.
 */

/**
 * \file
 * Positioned boxes in the order they are painted.
 */

#ifndef NETSURF_HTML_LAYERS_H
#define NETSURF_HTML_LAYERS_H

#include <stdbool.h>

struct box;
struct html_content;
struct rect;
struct hlcache_handle;

/** A box that is painted on its own, above or below the normal flow. */
struct html_layer {
	struct box *box;
	int z; /**< z-index, 0 for auto */
	int parent; /**< index of the layer that holds this one */
	bool context; /**< the box holds the layers of its descendants */
	bool fixed; /**< the box does not move when the page scrolls */
};

/** Find the positioned boxes. Layer 0 is the page. */
void html_layers_update(struct html_content *c);

/** Free the list of layers. */
void html_layers_free(struct html_content *c);

/** Find out in which directions a page does not let the user scroll it. */
void html_window_is_still(struct hlcache_handle *h, bool *x, bool *y);

/** Whether a part of the page does not move when the page scrolls. */
bool html_layers_have_fixed(struct hlcache_handle *h);

/**
 * Get how far scripts scrolled a page while it was loading.
 *
 * \return whether they scrolled it
 */
bool html_early_scroll(struct hlcache_handle *h, int *x, int *y);

/**
 * Find all boxes at a point of the page, the top one first.
 *
 * Hidden boxes, and boxes that take no pointer events, are left out.
 *
 * \return number of boxes found
 */
int html_hits(struct html_content *c, int x, int y, struct box **out,
		int size);

/** Get the number of parts of a layer, more than 1 if columns cut it. */
int html_layer_parts(const struct html_layer *layer);

/**
 * Get the place of a layer in the page.
 *
 * \param part  number of the part, see html_layer_parts()
 * \param x,y   set to the position of the box
 * \param clip  reduced to the visible part, in page coordinates
 * \return false if nothing is visible
 */
bool html_layer_place(const struct html_content *c,
		const struct html_layer *layer, int part, int *x, int *y,
		struct rect *clip);

/** Move the boxes with sticky position to where the scrolling puts them. */
void html_layers_stick(struct html_content *c);

/**
 * Find the box at which a search for a point must begin.
 *
 * \param box_x,box_y  set to the position of the box, less what it is scrolled
 */
struct box *html_layer_at_point(struct html_content *c, int x, int y,
		int *box_x, int *box_y);

/**
 * Get the part of a box that its clip property shows.
 *
 * \param r  set to the part, from the corner of the border of the box
 * \return false if the box has no such clip
 */
bool html_box_clip(const struct html_content *c, const struct box *box,
		struct rect *r);

/**
 * Find the boxes with round corners that cut a layer.
 *
 * \param c      document
 * \param layer  the layer
 * \param list   gets the boxes, the inner ones first
 * \param count  most boxes for the list
 * \return the number of boxes
 */
int html_layer_round_clips(const struct html_content *c,
		const struct html_layer *layer, struct box **list, int count);

/**
 * Get how far the shadows of a box and of what is in it hang out.
 */
int html_box_reach(const struct box *b);

#endif
