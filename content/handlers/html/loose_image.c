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
 */

#include <math.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <dom/dom.h>
#include <dom/core/script.h>

#include "utils/corestrings.h"
#include "utils/errors.h"
#include "utils/nsoption.h"
#include "utils/nsurl.h"
#include "utils/utils.h"
#include "netsurf/bitmap.h"
#include "netsurf/content.h"
#include "netsurf/misc.h"
#include "netsurf/plotters.h"
#include "netsurf/types.h"
#include "content/content_protected.h"
#include "content/hlcache.h"
#include "content/llcache.h"
#include "desktop/gui_internal.h"
#include "javascript/js.h"

#include "html/box.h"
#include "html/box_construct.h"
#include "html/box_inspect.h"
#include "html/canvas.h"
#include "html/html.h"
#include "html/image_source.h"
#include "html/loose_image.h"
#include "html/picture.h"
#include "html/private.h"
#include "html/rebuild.h"
#include "html/redraw_group.h"

/** Milliseconds to wait for the boxes of a page */
#define WAIT 20

/** The picture of an element without a box */
struct loose_image {
	struct loose_image *next;
	html_content *c;	/**< page, or NULL if it is gone */
	dom_node *node;
	hlcache_handle *h;
	enum html_image_state state;
	bool held;		/**< it keeps the element */
};

/** Picture that is painted alone */
struct drawing {
	hlcache_handle *h;
	const struct redraw_context *ctx;
	int w, rows;
	uint32_t *out;		/**< its pixels */
};

static void start(void *pw);
static html_content *page_of(dom_node *n);

/** Get the picture of an element, or NULL. */
static struct loose_image *image_of(dom_node *n)
{
	void *found = NULL;

	if (dom_node_get_user_data(n, corestring_dom___ns_key_loose_image,
			&found) != DOM_NO_ERR)
		return NULL;
	return found;
}

/** Take a picture out of the list of its page. */
static void leave(struct loose_image *image)
{
	struct loose_image **link;

	if (image->c == NULL)
		return;
	for (link = &image->c->loose_images; *link != NULL;
			link = &(*link)->next) {
		if (*link == image) {
			*link = image->next;
			break;
		}
	}
	image->c = NULL;
}

/** Free the picture of an element that is freed. */
static void on_node(dom_node_operation operation, dom_string *key, void *data,
		struct dom_node *src, struct dom_node *dst)
{
	struct loose_image *image = data;

	if (operation != DOM_NODE_DELETED || image == NULL)
		return;
	guit->misc->schedule(-1, start, image);
	leave(image);
	if (image->h != NULL)
		hlcache_handle_release(image->h);
	free(image);
}

/** Let go of an element. This can free the picture. */
static void let_go(struct loose_image *image)
{
	if (image->held == false)
		return;
	image->held = false;
	dom_node_unref(image->node);
}

/** Note that the wait for a picture is over, and tell scripts. */
static void finish(struct loose_image *image, enum html_image_state state)
{
	html_content *c = image->c;

	image->state = state;
	c->loose_loading--;
	if (c->jsthread != NULL && state != HTML_IMAGE_NONE)
		js_fire_event(c->jsthread, state == HTML_IMAGE_DONE ? "load" :
				"error", c->document, image->node);
	if (image->c != NULL)
		html_check_load(c);
	if (image->state != HTML_IMAGE_LOADING)
		let_go(image);
}

/** Handle news of a picture. */
static nserror on_picture(hlcache_handle *h, const hlcache_event *event,
		void *pw)
{
	struct loose_image *image = pw;

	switch (event->type) {
	case CONTENT_MSG_DONE:
		if (image->state == HTML_IMAGE_LOADING)
			finish(image, HTML_IMAGE_DONE);
		break;
	case CONTENT_MSG_ERROR:
		hlcache_handle_release(h);
		image->h = NULL;
		if (image->state == HTML_IMAGE_LOADING)
			finish(image, HTML_IMAGE_FAILED);
		break;
	default:
		break;
	}
	return NSERROR_OK;
}

/** Whether an element is in the tree of its page. */
static bool is_in_page(const html_content *c, dom_node *n)
{
	bool within = false;

	return dom_node_contains(c->document, n, &within) == DOM_NO_ERR &&
			within;
}

/** Load a picture, unless a box does it. */
static void start(void *pw)
{
	struct loose_image *image = pw;
	html_content *c = image->c;
	nsurl *url = NULL;
	dom_string *address;
	float density;

	if (c == NULL)
		return;
	if (is_in_page(c, image->node)) {
		if (c->layout == NULL || c->dirty || c->rebuilding) {
			guit->misc->schedule(WAIT, start, image);
			return;
		}
		if (box_for_node(image->node) != NULL) {
			finish(image, HTML_IMAGE_NONE);
			return;
		}
	}
	address = html_image_source(c, image->node, &density);
	if (address == NULL || nsoption_bool(foreground_images) == false) {
		if (address != NULL)
			dom_string_unref(address);
		finish(image, address == NULL ? HTML_IMAGE_FAILED :
				HTML_IMAGE_NONE);
		return;
	}
	if (nsurl_join(c->base_url, dom_string_data(address), &url) !=
			NSERROR_OK || hlcache_handle_retrieve(url,
			HLCACHE_RETRIEVE_SNIFF_TYPE, content_get_url(&c->base),
			NULL, on_picture, image, NULL, CONTENT_IMAGE,
			&image->h) != NSERROR_OK) {
		image->h = NULL;
		finish(image, HTML_IMAGE_FAILED);
	}
	if (url != NULL)
		nsurl_unref(url);
	dom_string_unref(address);
}

/* exported function documented in html/loose_image.h */
void html_loose_image_changed(html_content *c, dom_node *n)
{
	struct loose_image *image = image_of(n);
	void *old = NULL;

	if (image == NULL) {
		image = calloc(1, sizeof(*image));
		if (image == NULL || dom_node_set_user_data(n,
				corestring_dom___ns_key_loose_image, image,
				on_node, &old) != DOM_NO_ERR) {
			free(image);
			return;
		}
		image->node = n;
	}
	if (image->c != c) {
		if (image->state == HTML_IMAGE_LOADING && image->c != NULL)
			image->c->loose_loading--;
		if (image->state == HTML_IMAGE_LOADING)
			c->loose_loading++;
		leave(image);
		image->c = c;
		image->next = c->loose_images;
		c->loose_images = image;
	}
	if (image->h != NULL)
		hlcache_handle_release(image->h);
	image->h = NULL;
	if (image->state != HTML_IMAGE_LOADING)
		c->loose_loading++;
	image->state = HTML_IMAGE_LOADING;
	if (image->held == false)
		dom_node_ref(n);
	image->held = true;
	guit->misc->schedule(0, start, image);
}

/* exported function documented in html/loose_image.h */
void html_loose_image_hidden(html_content *c, dom_node *n)
{
	dom_string *address, *loading;
	float density;
	bool lazy;

	if (c->jsthread == NULL || box_for_node(n) != NULL ||
			image_of(n) != NULL)
		return;
	loading = dom_script_attribute((dom_element *)n, "loading", 7);
	lazy = loading != NULL && strcasecmp(dom_string_data(loading),
			"lazy") == 0;
	address = lazy ? NULL : html_image_source(c, n, &density);
	if (address == NULL)
		return;
	if (dom_string_byte_length(address) > 0)
		html_loose_image_changed(c, n);
	dom_string_unref(address);
}

/** Load the hidden pictures below a node. */
static void look_below(html_content *c, dom_node *parent)
{
	dom_html_element_type tag;
	dom_node *n;

	for (n = dom_script_first(parent); n != NULL; n = dom_script_next(n)) {
		if (dom_script_type(n) != DOM_ELEMENT_NODE)
			continue;
		if (dom_html_element_get_tag_type(n, &tag) == DOM_NO_ERR &&
				tag == DOM_HTML_ELEMENT_TYPE_IMG)
			html_loose_image_hidden(c, n);
		if (dom_script_shadow(n) != NULL)
			look_below(c, dom_script_shadow(n));
		look_below(c, n);
	}
}

/* exported function documented in html/loose_image.h */
void html_loose_image_hidden_all(html_content *c)
{
	if (c->jsthread != NULL && nsoption_bool(foreground_images))
		look_below(c, (dom_node *)c->document);
}

/* exported function documented in html/loose_image.h */
nsurl *html_image_address(dom_node *n)
{
	html_content *c = page_of(n);
	dom_string *address;
	nsurl *url = NULL;
	float density;

	if (c == NULL)
		return NULL;
	address = html_image_source(c, n, &density);
	if (address == NULL)
		return NULL;
	if (dom_string_byte_length(address) > 0 && nsurl_join(c->base_url,
			dom_string_data(address), &url) != NSERROR_OK)
		url = NULL;
	dom_string_unref(address);
	return url;
}

/* exported function documented in html/loose_image.h */
bool html_loose_image_was_told(dom_node *n)
{
	const struct loose_image *image = image_of(n);

	return image != NULL && image->state == HTML_IMAGE_DONE;
}

/* exported function documented in html/loose_image.h */
void html_loose_image_free(html_content *c)
{
	struct loose_image *image;

	while ((image = c->loose_images) != NULL) {
		guit->misc->schedule(-1, start, image);
		leave(image);
		if (image->h != NULL)
			hlcache_handle_release(image->h);
		image->h = NULL;
		image->state = HTML_IMAGE_NONE;
		let_go(image);
	}
	c->loose_loading = 0;
}

/** Get the page of an element. */
static html_content *page_of(dom_node *n)
{
	dom_document *document = NULL;
	void *c = NULL;

	if (dom_node_get_owner_document(n, &document) != DOM_NO_ERR ||
			document == NULL)
		return NULL;
	if (dom_node_get_user_data(document,
			corestring_dom___ns_key_html_content_data, &c) !=
			DOM_NO_ERR)
		c = NULL;
	dom_node_unref(document);
	return c;
}

/** Get the picture of an element that has a box or none. */
static hlcache_handle *find_picture(dom_node *n, enum html_image_state *state)
{
	const struct loose_image *image = image_of(n);
	const struct content_html_object *o;
	struct box *box = box_for_node(n);
	html_content *c = page_of(n);

	*state = HTML_IMAGE_NONE;
	if (image != NULL && image->state != HTML_IMAGE_NONE) {
		*state = image->state;
		return image->state == HTML_IMAGE_DONE ? image->h : NULL;
	}
	if (box != NULL && box->object != NULL && content_get_status(
			box->object) == CONTENT_STATUS_DONE) {
		*state = HTML_IMAGE_DONE;
		return box->object;
	}
	for (o = c == NULL || box == NULL ? NULL : c->object_list; o != NULL;
			o = o->next) {
		if (o->box != box || o->background)
			continue;
		*state = o->failed ? HTML_IMAGE_FAILED : HTML_IMAGE_LOADING;
		break;
	}
	return NULL;
}

/** Give a drawing that no page has shown yet a size. */
static void need_size(hlcache_handle *h)
{
	if (content_get_width(h) == 0 && content_can_reformat(h))
		content_reformat(h, false, 300, 150);
}

/* exported function documented in html/loose_image.h */
enum html_image_state html_image_state(dom_node *n, int size[2])
{
	enum html_image_state state;
	hlcache_handle *h = find_picture(n, &state);
	html_content *c = page_of(n);
	dom_string *address;
	float density = 1;

	size[0] = size[1] = 0;
	if (h == NULL)
		return state;
	need_size(h);
	size[0] = content_get_width(h);
	size[1] = content_get_height(h);
	address = c == NULL ? NULL : html_image_source(c, n, &density);
	if (address != NULL && density > 0) {
		size[0] = lroundf(size[0] / density);
		size[1] = lroundf(size[1] / density);
	}
	if (address != NULL)
		dom_string_unref(address);
	return state;
}

/* exported function documented in html/loose_image.h */
bool html_image_readable(dom_node *n)
{
	enum html_image_state state;
	hlcache_handle *h = find_picture(n, &state);
	const html_content *c = page_of(n);
	const char *allowed = NULL;
	dom_string *asks = NULL;
	struct content *picture;
	char *origin = NULL;
	size_t length;
	bool ok = false;

	if (h == NULL || c == NULL)
		return h == NULL;
	if (nsurl_get_scheme_type(hlcache_handle_get_url(h)) == NSURL_SCHEME_DATA ||
			nsurl_compare(hlcache_handle_get_url(h), content_get_url(&c->base),
			NSURL_SCHEME | NSURL_HOST | NSURL_PORT))
		return true;
	if (dom_element_get_attribute(n, corestring_dom_crossorigin, &asks) !=
			DOM_NO_ERR || asks == NULL)
		return false;
	dom_string_unref(asks);
	picture = hlcache_handle_get_content(h);
	if (picture != NULL && picture->llcache != NULL)
		allowed = llcache_handle_get_header(picture->llcache,
				"Access-Control-Allow-Origin");
	if (allowed == NULL)
		return false;
	if (strcmp(allowed, "*") == 0)
		return true;
	if (nsurl_get(content_get_url(&c->base), NSURL_SCHEME | NSURL_HOST | NSURL_PORT,
			&origin, &length) == NSERROR_OK) {
		ok = strncmp(origin, allowed, strlen(allowed)) == 0 &&
				(length == strlen(allowed) ||
				(length == strlen(allowed) + 1 &&
				origin[length - 1] == '/'));
		free(origin);
	}
	return ok;
}

/** Paint a picture that has no pixels of its own. */
static bool paint_picture(void *pw, const struct rect *area)
{
	const struct drawing *d = pw;
	struct content_redraw_data data = {
		.width = d->w, .height = d->rows,
		.background_colour = NS_TRANSPARENT, .scale = 1
	};

	return content_redraw(d->h, &data, area, d->ctx);
}

/** Find the pixels of a picture that has none of its own. */
static void paint_alone(const struct redraw_context *ctx, void *pw)
{
	struct drawing *d = pw;
	const struct rect area = { 0, 0, d->w, d->rows };
	struct picture picture = { 0, 0, NULL };
	const struct dot *p;
	size_t i, count = (size_t) d->w * d->rows;
	float k;

	d->ctx = ctx;
	if (html_group_alone(ctx, &area, paint_picture, d, &picture) == false)
		return;
	d->out = calloc(count, sizeof(*d->out));
	for (i = 0, p = picture.dot; i < count && d->out != NULL; i++, p++) {
		if (p->a <= 0)
			continue;
		k = 255 / p->a;
		d->out[i] = (uint32_t) min(p->r * k + .5f, 255.f) |
				(uint32_t) min(p->g * k + .5f, 255.f) << 8 |
				(uint32_t) min(p->b * k + .5f, 255.f) << 16 |
				(uint32_t) (p->a * 255 + .5f) << 24;
	}
	free(picture.dot);
}

/* exported function documented in html/loose_image.h */
int html_loose_image_pixels(dom_node *n, struct canvas_pixels *out)
{
	enum html_image_state state;
	struct drawing d = { .h = find_picture(n, &state) };
	struct bitmap *bitmap;
	size_t i, count;

	if (d.h == NULL)
		return state == HTML_IMAGE_FAILED ? -1 : 0;
	bitmap = content_get_bitmap(d.h);
	if (bitmap != NULL) {
		out->w = guit->bitmap->get_width(bitmap);
		out->h = guit->bitmap->get_height(bitmap);
		out->stride = guit->bitmap->get_rowstride(bitmap) / 4;
		out->p = (const uint32_t *) (const void *)
				guit->bitmap->get_buffer(bitmap);
		if (out->p == NULL || out->w <= 0 || out->h <= 0)
			return 0;
		if (guit->bitmap->get_opaque(bitmap) == false ||
				out->p[0] >> 24 == 255)
			return 1;
		count = (size_t) out->stride * out->h;
		out->own = malloc(count * sizeof(*out->own));
		for (i = 0; i < count && out->own != NULL; i++)
			out->own[i] = out->p[i] | 0xff000000;
		out->p = out->own;
		return out->own != NULL ? 1 : 0;
	}
	need_size(d.h);
	d.w = content_get_width(d.h);
	d.rows = content_get_height(d.h);
	if (d.w <= 0 || d.rows <= 0 || d.w > 4096 || d.rows > 4096)
		return 0;
	bitmap = guit->bitmap->create(d.w, d.rows, BITMAP_OPAQUE);
	if (bitmap == NULL)
		return 0;
	guit->bitmap->paint(bitmap, paint_alone, &d);
	guit->bitmap->destroy(bitmap);
	out->own = d.out;
	out->p = d.out;
	out->w = out->stride = d.w;
	out->h = d.rows;
	return d.out != NULL ? 1 : 0;
}
