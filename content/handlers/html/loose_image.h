/*
 * This file is part of NetSurf, http://www.netsurf-browser.org/
 *
 * NetSurf is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; version 2 of the License.
 */

/**
 * \file
 * Pictures of img elements that have no box.
 *
 * Scripts make such elements to load a picture before it is shown, or to draw
 * it on a canvas. An element with a box gets its picture with the box.
 */

#ifndef NETSURF_HTML_LOOSE_IMAGE_H
#define NETSURF_HTML_LOOSE_IMAGE_H

#include <stdbool.h>

struct html_content;
struct dom_node;
struct canvas_pixels;

/** What is known of the picture of an element */
enum html_image_state {
	HTML_IMAGE_NONE,
	HTML_IMAGE_LOADING,
	HTML_IMAGE_DONE,
	HTML_IMAGE_FAILED
};

/** Note that a script has changed the address of the picture of an element. */
void html_loose_image_changed(struct html_content *c, struct dom_node *n);

/**
 * Load the picture of an img element that nothing shows.
 *
 * An element with a box, one that has its picture already and one that says it
 * can wait are left alone.
 */
void html_loose_image_hidden(struct html_content *c, struct dom_node *n);

/** Load the pictures of all img elements of a page that nothing shows. */
void html_loose_image_hidden_all(struct html_content *c);

/**
 * Get the full address of the picture of an element.
 *
 * \return the address, free it with nsurl_unref(), or NULL
 */
struct nsurl *html_image_address(struct dom_node *n);

/**
 * Tell if scripts know already that a picture is there.
 *
 * \param n  element whose box has got its picture
 */
bool html_loose_image_was_told(struct dom_node *n);

/** Forget all of these pictures of a page. */
void html_loose_image_free(struct html_content *c);

/**
 * Get the state of the picture of an element.
 *
 * \param n     element with a box or without
 * \param size  updated to the own size of the picture in CSS pixels
 */
enum html_image_state html_image_state(struct dom_node *n, int size[2]);

/**
 * Tell if scripts may read the pixels of the picture of an element.
 *
 * The picture has to be from the site of the page. The server of another site
 * can allow it if the element asks for that.
 */
bool html_image_readable(struct dom_node *n);

/** Get the pixels of a picture, see html_canvas_source(). */
int html_loose_image_pixels(struct dom_node *n, struct canvas_pixels *out);

#endif
