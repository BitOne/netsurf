/*
 * This file is part of NetSurf, http://www.netsurf-browser.org/
 *
 * NetSurf is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; version 2 of the License.
 */

/**
 * \file
 * Pictures with loading="lazy".
 */

#include <stdlib.h>
#include <strings.h>
#include <dom/dom.h>
#include <dom/core/script.h>

#include "utils/nsurl.h"
#include "netsurf/misc.h"
#include "netsurf/browser_window.h"
#include "netsurf/types.h"
#include "desktop/browser_private.h"
#include "desktop/gui_internal.h"
#include "html/private.h"
#include "html/box.h"
#include "html/box_construct.h"
#include "html/box_inspect.h"
#include "html/events.h"
#include "html/image_source.h"
#include "html/lazy_image.h"
#include "html/object.h"

/** Distance from the window, in pixels, from which a picture is needed. */
#define NEAR 800

/** A picture that has or had to wait. */
struct html_lazy_image {
	struct html_lazy_image *next;
	dom_node *node; /**< the img element */
	bool needed; /**< it was near to the window */
};

/** Request the picture for a box. */
static void request(html_content *c, dom_node *n, struct box *box)
{
	nsurl *url = NULL;
	dom_string *address;
	float density;

	address = html_image_source(c, n, &density);
	if (address == NULL)
		return;
	if (box_extract_link(c, address, c->base_url, &url) && url != NULL) {
		html_fetch_object(c, url, box, CONTENT_IMAGE, false);
		nsurl_unref(url);
	}
	dom_string_unref(address);
}

/** Request the pictures that are near to the window, or all in a frame. */
static void look(void *pw)
{
	html_content *c = pw;
	struct html_lazy_image *image;
	struct box *box;
	int left, top, x, y, height;

	if (c->layout == NULL || c->rebuilding || c->reflowing || c->dirty ||
			c->early_layout || c->aborted || c->bw == NULL)
		return;
	browser_window_scroll_position(c->bw, &left, &top);
	height = c->base.available_height;
	for (image = c->lazy_images; image != NULL; image = image->next) {
		if (image->needed || html_node_is_connected(image->node) ==
				false)
			continue;
		box = box_for_node(image->node);
		if (box == NULL)
			continue;
		box_coords(box, &x, &y);
		if (c->page == NULL && (y > top + height + NEAR ||
				y + box->height < top - NEAR))
			continue;
		image->needed = true;
		c->lazy_waiting--;
		if (box->object == NULL)
			request(c, image->node, box);
	}
}

/* exported function documented in html/lazy_image.h */
bool html_image_is_lazy(html_content *c, dom_node *n)
{
	dom_string *loading;

	if (c->enable_scripting == false)
		return false;
	loading = dom_script_attribute((dom_element *)n, "loading", 7);
	return loading != NULL && strcasecmp(dom_string_data(loading),
			"lazy") == 0;
}

/* exported function documented in html/lazy_image.h */
bool html_lazy_image_waits(html_content *c, dom_node *n)
{
	struct html_lazy_image *image;

	if (html_image_is_lazy(c, n) == false)
		return false;
	for (image = c->lazy_images; image != NULL; image = image->next)
		if (image->node == n)
			return image->needed == false;
	image = calloc(1, sizeof(*image));
	if (image == NULL)
		return false;
	image->node = dom_node_ref(n);
	image->next = c->lazy_images;
	c->lazy_images = image;
	c->lazy_waiting++;
	return true;
}

/* exported function documented in html/lazy_image.h */
void html_lazy_images_look(html_content *c)
{
	if (c->lazy_waiting > 0)
		guit->misc->schedule(0, look, c);
}

/* exported function documented in html/lazy_image.h */
void html_lazy_images_free(html_content *c)
{
	struct html_lazy_image *image;

	guit->misc->schedule(-1, look, c);
	while (c->lazy_images != NULL) {
		image = c->lazy_images;
		c->lazy_images = image->next;
		dom_node_unref(image->node);
		free(image);
	}
	c->lazy_waiting = 0;
}
