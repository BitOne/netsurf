/*
 * This file is part of NetSurf, http://www.netsurf-browser.org/
 *
 * NetSurf is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; version 2 of the License.
 */

/**
 * \file
 * Update of the layout after a change of the document.
 *
 * The box tree is built again from the document. Pictures, frames, form
 * controls and scroll positions are kept.
 */

#include <ctype.h>
#include <stdlib.h>
#include <string.h>
#include "utils/talloc.h"
#include <dom/dom.h>
#include <dom/core/script.h>
#include <nsutils/time.h>

#include "utils/corestrings.h"
#include "utils/errors.h"
#include "utils/log.h"
#include "utils/nsurl.h"
#include "utils/nsoption.h"
#include "utils/utils.h"
#include "netsurf/misc.h"
#include "netsurf/content.h"
#include "netsurf/browser_window.h"
#include "content/hlcache.h"
#include "content/content_protected.h"
#include "content/quiet.h"
#include "content/textsearch.h"
#include "css/utils.h"
#include "css/hints.h"
#include "desktop/gui_internal.h"
#include "desktop/frames.h"
#include "desktop/scrollbar.h"
#include "javascript/js.h"

#include "html/html.h"
#include "html/animation.h"
#include "html/private.h"
#include "html/box.h"
#include "html/box_construct.h"
#include "html/box_inspect.h"
#include "html/css.h"
#include "html/fonts.h"
#include "html/form_internal.h"
#include "html/imagemap.h"
#include "html/interaction.h"
#include "html/loose_image.h"
#include "html/object.h"
#include "html/rebuild.h"
#include "html/styles.h"
#include "html/xml.h"

/** Most builds for the sizes of containers in containers */
#define MAX_CONTAINER_ROUNDS 8
/** Longest wait between two updates, in milliseconds */
#define SHORT_REST 1000
/** Busy scripts get this many times the time of an update before the next */
#define REST 3
/** Updates that are faster than this do not wait for busy scripts */
#define SLOW_UPDATE 30
/** Shortest wait between two updates while scripts are busy */
#define BUSY_REST 700
/** Longest wait between two updates while scripts are busy */
#define LONG_REST 3000

/** Scroll position of an element, kept over an update. */
struct kept_scroll {
	struct kept_scroll *next;
	dom_node *node;
	int x, y;
};

/** State of the search for frames and style sheets. */
struct scan {
	html_content *content;
	struct content_html_iframe **last;
	unsigned int order;
	bool changed;
	/** Look at frames, pictures, maps and forms too */
	bool all;
};

/** Take the boxes of a tree away from their nodes. */
static void forget_node_boxes(struct box *box)
{
	for (; box != NULL; box = box->next) {
		if (box->node != NULL && box_for_node(box->node) == box)
			dom_script_set_box(box->node, NULL);
		if (box->list_marker != NULL)
			forget_node_boxes(box->list_marker);
		forget_node_boxes(box->contents);
		forget_node_boxes(box->children);
	}
}

/** Remember the scroll positions of a tree. */
static void keep_scroll(struct box *box, struct kept_scroll **list)
{
	struct kept_scroll *k;
	int x, y;

	for (; box != NULL; box = box->next) {
		x = box_scroll_x(box);
		y = box_scroll_y(box);
		if (box->node != NULL && (x != 0 || y != 0)) {
			k = malloc(sizeof(*k));
			if (k != NULL) {
				k->node = dom_node_ref(box->node);
				k->x = x;
				k->y = y;
				k->next = *list;
				*list = k;
			}
		}
		keep_scroll(box->children, list);
	}
}

/** Put the remembered scroll positions back. */
static void restore_scroll(struct kept_scroll *list)
{
	struct kept_scroll *next;
	struct box *box;

	for (; list != NULL; list = next) {
		next = list->next;
		box = box_for_node(list->node);
		if (box != NULL)
			box_set_scroll(box, list->x, list->y);
		dom_node_unref(list->node);
		free(list);
	}
}

/* exported function documented in html/rebuild.h */
void html_restore_scroll(html_content *c)
{
	struct kept_scroll *list = c->kept_scroll;

	c->kept_scroll = NULL;
	restore_scroll(list);
}

/** Read an attribute as text in the memory of a frame description. */
static char *get_text(struct content_html_iframe *f, dom_node *node,
		dom_string *name)
{
	dom_string *s = NULL;
	char *text = NULL;

	if (dom_element_get_attribute(node, name, &s) == DOM_NO_ERR &&
			s != NULL) {
		text = talloc_strndup(f, dom_string_data(s),
				dom_string_byte_length(s));
		dom_string_unref(s);
	}
	return text;
}

/**
 * Make the address of a page that is written in the srcdoc attribute.
 *
 * The page uses the addresses of its parent, so a base element is added.
 */
static nsurl *page_in_attribute(html_content *c, const char *text)
{
	static const char start[] = "data:text/html;charset=utf-8,";
	static const char digits[] = "0123456789ABCDEF";
	const char *base = nsurl_access(c->base_url), *part[3], *s;
	size_t head = strspn(text, " \t\r\n"), i;
	char *address, *to;
	nsurl *url = NULL;

	if (strncasecmp(text + head, "<!doctype", 9) == 0)
		head += strcspn(text + head, ">") + 1;
	else
		head = 0;
	if (head > strlen(text))
		head = strlen(text);
	address = malloc(sizeof(start) + 3 * (strlen(text) + strlen(base) +
			32));
	if (address == NULL)
		return NULL;
	to = address + sprintf(address, "%s", start);
	part[0] = "<base href='";
	part[1] = base;
	part[2] = "'>";
	for (i = 0; i < head; i++)
		to += sprintf(to, "%%%02X", (unsigned char)text[i]);
	for (i = 0; i < 3; i++)
		for (s = part[i]; *s != '\0'; s++)
			to += sprintf(to, "%%%02X", (unsigned char)*s);
	for (s = text + head; *s != '\0'; s++) {
		if (isalnum((unsigned char)*s)) {
			*to++ = *s;
		} else {
			*to++ = '%';
			*to++ = digits[(unsigned char)*s >> 4];
			*to++ = digits[(unsigned char)*s & 15];
		}
	}
	*to = '\0';
	nsurl_create(address, &url);
	free(address);
	return url;
}

/** Release the address of a frame when its description is freed. */
static int iframe_destructor(struct content_html_iframe *f)
{
	if (f->url != NULL)
		nsurl_unref(f->url);
	return 0;
}

bool html_is_written_page(html_content *c, dom_node *iframe, nsurl *url)
{
	struct content_html_iframe *f = talloc_zero(NULL,
			struct content_html_iframe);
	char *page = f != NULL ? get_text(f, iframe, corestring_dom_srcdoc) :
			NULL;
	nsurl *own = page != NULL ? page_in_attribute(c, page) : NULL;
	bool same = own != NULL && nsurl_compare(own, url, NSURL_COMPLETE);

	if (own != NULL)
		nsurl_unref(own);
	talloc_free(f);
	return same;
}

/** Add the description of an inline frame to the content. */
static void add_iframe(struct scan *scan, dom_node *node)
{
	html_content *c = scan->content;
	struct content_html_iframe *f;
	char *text, *page;
	css_color color;

	f = talloc_zero(NULL, struct content_html_iframe);
	if (f == NULL)
		return;
	talloc_set_destructor(f, iframe_destructor);
	f->node = node;
	f->box = box_for_node(node);
	if (f->box != NULL && (f->box->flags & IFRAME) == 0)
		f->box = NULL;
	f->scrolling = BW_SCROLLING_AUTO;
	f->border = true;
	f->name = get_text(f, node, corestring_dom_name);
	text = get_text(f, node, corestring_dom_src);
	page = get_text(f, node, corestring_dom_srcdoc);
	if (page != NULL)
		f->url = page_in_attribute(c, page);
	else if (text != NULL && nsurl_join(c->base_url, text, &f->url) ==
			NSERROR_OK && nsurl_compare(c->base_url, f->url,
			NSURL_COMPLETE)) {
		nsurl_unref(f->url);
		f->url = NULL;
	}
	if (f->url == NULL)
		f->url = nsurl_ref(corestring_nsurl_about_blank);
	text = get_text(f, node, corestring_dom_frameborder);
	if (text != NULL)
		f->border = atoi(text) != 0;
	text = get_text(f, node, corestring_dom_bordercolor);
	if (text != NULL && nscss_parse_colour(text, &color))
		f->border_colour = nscss_color_to_ns(color);
	text = get_text(f, node, corestring_dom_scrolling);
	if (text != NULL && strcasecmp(text, "yes") == 0)
		f->scrolling = BW_SCROLLING_YES;
	else if (text != NULL && strcasecmp(text, "no") == 0)
		f->scrolling = BW_SCROLLING_NO;
	text = get_text(f, node, corestring_dom_marginwidth);
	if (text != NULL)
		f->margin_width = atoi(text);
	text = get_text(f, node, corestring_dom_marginheight);
	if (text != NULL)
		f->margin_height = atoi(text);
	*scan->last = f;
	scan->last = &f->next;
}

/** Tell if html_scan_document() does something for a kind of element. */
static bool is_scanned(dom_html_element_type tag)
{
	return tag == DOM_HTML_ELEMENT_TYPE_IFRAME ||
			tag == DOM_HTML_ELEMENT_TYPE_STYLE ||
			tag == DOM_HTML_ELEMENT_TYPE_LINK ||
			tag == DOM_HTML_ELEMENT_TYPE_MAP ||
			tag == DOM_HTML_ELEMENT_TYPE_IMG ||
			tag == DOM_HTML_ELEMENT_TYPE_FORM;
}

/**
 * Look at the elements below a node in document order.
 *
 * A part of the document without such elements is not looked at again until
 * it changes.
 *
 * \return true if there is nothing to look at below the node
 */
static bool scan_children(struct scan *scan, dom_node *parent)
{
	html_content *c = scan->content;
	dom_html_element_type tag;
	dom_node *node, *shadow;
	unsigned int i;
	bool plain = true, node_plain;

	for (node = dom_script_first(parent); node != NULL;
			node = dom_script_next(node)) {
		if (dom_script_type(node) != DOM_ELEMENT_NODE ||
				dom_script_is_plain(node))
			continue;
		if (dom_html_element_get_tag_type(node, &tag) != DOM_NO_ERR)
			tag = DOM_HTML_ELEMENT_TYPE__UNKNOWN;
		if (tag == DOM_HTML_ELEMENT_TYPE_IFRAME && scan->all) {
			c->has_iframes = true;
			if (c->bctx != NULL)
				add_iframe(scan, node);
		} else if (tag == DOM_HTML_ELEMENT_TYPE_STYLE ||
				tag == DOM_HTML_ELEMENT_TYPE_LINK) {
			for (i = STYLESHEET_START; i < c->stylesheet_count;
					i++) {
				if (c->stylesheets[i].node != node)
					continue;
				scan->order++;
				if (c->stylesheets[i].order != scan->order)
					scan->changed = true;
				c->stylesheets[i].order = scan->order;
				c->stylesheets[i].seen = true;
			}
		}
		if (tag == DOM_HTML_ELEMENT_TYPE_MAP && scan->all)
			c->has_maps = true;
		if (tag == DOM_HTML_ELEMENT_TYPE_IMG && c->loaded && scan->all)
			html_loose_image_hidden(c, node);
		if (tag == DOM_HTML_ELEMENT_TYPE_FORM && c->rebuilding)
			html_forms_add(c, node);
		shadow = dom_script_shadow(node);
		if (shadow != NULL)
			scan_children(scan, shadow);
		node_plain = scan_children(scan, node) && shadow == NULL &&
				is_scanned(tag) == false;
		if (node_plain)
			dom_script_set_plain(node);
		else
			plain = false;
	}
	return plain;
}

/** Look at the elements of a document, or at its style sheets only. */
static void scan_document(html_content *c, bool all)
{
	struct scan scan = { .content = c, .last = &c->iframe, .all = all };
	unsigned int i;

	if (all) {
		html_destroy_iframe(c->iframe);
		c->iframe = NULL;
		c->has_maps = false;
		c->has_iframes = false;
	}
	for (i = STYLESHEET_START; i < c->stylesheet_count; i++)
		c->stylesheets[i].seen = false;
	scan_children(&scan, (dom_node *)c->document);
	for (i = STYLESHEET_START; i < c->stylesheet_count; i++) {
		if (c->stylesheets[i].seen == false &&
				c->stylesheets[i].order != 0) {
			c->stylesheets[i].order = 0;
			scan.changed = true;
		}
	}
	if (scan.changed)
		c->sheets_dirty = true;
	c->scanned_sheets = c->stylesheet_count;
	c->scan_stale = false;
}

/* exported function documented in html/rebuild.h */
void html_scan_document(html_content *c)
{
	scan_document(c, true);
}

/** Make a new style selection context when the style sheets changed. */
static void update_styles(html_content *c)
{
	css_select_ctx *ctx;

	if (c->sheets_dirty == false)
		return;
	if (c->select_ctx == NULL || html_css_update_trees(c) == false) {
		if (html_css_new_selection_context(c, &ctx) != NSERROR_OK)
			return;
		css_select_ctx_destroy(c->select_ctx);
		c->select_ctx = ctx;
	}
	c->sheets_dirty = false;
	html_fonts_recheck(c);
	html_css_free_old_sheets(c);
}

/* exported function documented in html/rebuild.h */
bool html_prepare_styles(html_content *c)
{
	html_css_refresh_styles(c);
	if (c->scan_stale || c->scanned_sheets != c->stylesheet_count)
		scan_document(c, false);
	if (c->select_ctx != NULL) {
		update_styles(c);
		html_settle_has(c);
		return false;
	}
	return html_css_new_selection_context(c, &c->select_ctx) == NSERROR_OK;
}

/** Drop references to boxes that are about to go away. */
static void forget_boxes(html_content *c)
{
	if (c->visible_select_menu != NULL) {
		form_free_select_menu(c->visible_select_menu);
		c->visible_select_menu = NULL;
	}
	if (c->base.textsearch.context != NULL) {
		content_textsearch_destroy(c->base.textsearch.context);
		c->base.textsearch.context = NULL;
	}
	if (c->drag_type != HTML_DRAG_NONE &&
			c->drag_type != HTML_DRAG_SELECTION) {
		c->drag_type = HTML_DRAG_NONE;
		c->drag_owner.no_owner = true;
	}
	if (c->selection_type == HTML_SELECTION_CONTENT) {
		c->selection_type = HTML_SELECTION_NONE;
		c->selection_owner.none = true;
	}
}

/** Note the result of building the tree. */
static void built(html_content *c, bool success)
{
	c->box_conversion_context = NULL;
	c->rebuild_ok = success;
}

/** Keep the objects of the boxes that were kept. */
static void keep_objects(html_content *c)
{
	struct content_html_object *o, **link = &c->old_objects;

	while ((o = *link) != NULL) {
		if (o->box == NULL || o->box->build != c->build) {
			link = &o->next;
			continue;
		}
		*link = o->next;
		o->next = c->object_list;
		c->object_list = o;
	}
}

/** Build the box tree again and lay it out. */
static void rebuild(html_content *c)
{
	struct box *old_layout = c->layout;
	int *old_bctx = c->bctx;
	struct content_html_object *old_objects = c->object_list;
	struct kept_scroll *scroll = NULL;
	struct form_control *focus = NULL, *selected = NULL;
	dom_node *root = NULL;
	uint64_t before, after;
	uint32_t time;

	if (dom_document_get_document_element(c->document, &root) !=
			DOM_NO_ERR || root == NULL)
		return;

	nsu_getmonotonic_ms(&before);
	c->rebuilding = true;
	c->dirty = false;
	forget_boxes(c);
	if (c->focus_type == HTML_FOCUS_TEXTAREA)
		focus = c->focus_owner.textarea->gadget;
	if (c->selection_type == HTML_SELECTION_TEXTAREA)
		selected = c->selection_owner.textarea->gadget;

	html_css_refresh_styles(c);
	html_scan_document(c);
	update_styles(c);
	html_settle_has(c);
	html_animations_check(c);
	html_refresh_styles(c, root);
	html_svg_refresh(c);
	time = dom_script_time();

	c->bctx = NULL;
	c->old_objects = old_objects;
	c->object_list = NULL;
	c->rebuild_ok = false;
	c->keep_boxes = c->drop_boxes == false;
	c->drop_boxes = false;
	c->build++;
	dom_to_box_now(root, c, built);
	c->keep_boxes = false;
	dom_node_unref(root);

	c->built_time = time;
	keep_scroll(old_layout, &scroll);
	forget_node_boxes(old_layout);
	keep_objects(c);

	if (c->rebuild_ok == false) {
		NSLOG(netsurf, ERROR, "No memory to build the layout again");
		abort();
	}

	html_object_free_list(c, c->old_objects);
	c->old_objects = NULL;
	if (c->has_iframes)
		html_scan_document(c);
	imagemap_destroy(c);
	if (c->has_maps)
		imagemap_extract(c);

	c->focus_type = HTML_FOCUS_SELF;
	c->focus_owner.self = true;
	if (focus != NULL && focus->box != NULL &&
			box_for_node(focus->node) == focus->box) {
		c->focus_type = HTML_FOCUS_TEXTAREA;
		c->focus_owner.textarea = focus->box;
	}
	if (c->selection_type == HTML_SELECTION_TEXTAREA) {
		if (selected != NULL && box_for_node(selected->node) ==
				selected->box && selected->box != NULL) {
			c->selection_owner.textarea = selected->box;
		} else {
			c->selection_type = HTML_SELECTION_NONE;
			c->selection_owner.none = true;
		}
	}
	if (c->bw != NULL && c->page == NULL)
		browser_window_create_iframes(c->bw);
	talloc_free(old_bctx);

	content__reformat(&c->base, false, c->base.available_width,
			c->base.available_height);
	restore_scroll(scroll);
	c->rebuilding = false;
	nsu_getmonotonic_ms(&after);
	c->rebuild_ms = after - before;
	html_animations_plan(c);
}

#ifdef CHECK_BOXES
/** Write the places of the boxes of a tree. */
static void write_boxes(FILE *f, struct box *box, int depth)
{
	dom_string *name;

	for (; box != NULL; box = box->next) {
		name = box->node == NULL ? NULL :
				dom_script_name(box->node);
		fprintf(f, "%d %s type %d at %d,%d size %d,%d min %d max %d "
				"inside %d,%d,%d,%d flags %x %.*s\n",
				depth,
				name == NULL ? "" : dom_string_data(name),
				box->type, box->x, box->y,
				box->width, box->height,
				box->min_width, box->max_width,
				box->descendant_x0, box->descendant_y0,
				box->descendant_x1, box->descendant_y1,
				box->flags & ~(MEASURED | HAS_HEIGHT |
				MAKE_HEIGHT | CONTAINED | NOT_CONTAINED),
				box->text == NULL ? 0 : (int) box->length,
				box->text == NULL ? "" : box->text);
		if (box->list_marker != NULL)
			write_boxes(f, box->list_marker, depth + 1);
		write_boxes(f, box->children, depth + 1);
	}
}

/** Update the layout, then make all of it again and compare. */
static void checked_rebuild(html_content *c)
{
	char *text[2] = { NULL, NULL }, *a, *b, *la, *lb;
	size_t size;
	FILE *f;
	int i;

	for (i = 0; i < 2; i++) {
		c->drop_boxes |= i == 1;
		rebuild(c);
		f = open_memstream(&text[i], &size);
		write_boxes(f, c->layout, 0);
		fclose(f);
	}
	for (a = la = text[0], b = lb = text[1]; *a != 0 && *a == *b;
			a++, b++) {
		if (*a == '\n') {
			la = a + 1;
			lb = b + 1;
		}
	}
	if (*a != *b)
		fprintf(stderr, "BOXES DIFFER\n  %.*s\n  %.*s\n",
				(int) strcspn(la, "\n"), la,
				(int) strcspn(lb, "\n"), lb);
	if (*a != *b && getenv("BOXES") != NULL) {
		static int number;
		char name[200];

		snprintf(name, sizeof(name), "%s.%d.part", getenv("BOXES"),
				++number);
		f = fopen(name, "w");
		fputs(text[0], f);
		fclose(f);
		snprintf(name, sizeof(name), "%s.%d.full", getenv("BOXES"),
				number);
		f = fopen(name, "w");
		fputs(text[1], f);
		fclose(f);
	}
	free(text[0]);
	free(text[1]);
}
#define rebuild checked_rebuild
#endif

/** Whether the layout exists and may be replaced now. An open menu keeps the
 * layout it belongs to. */
static bool can_rebuild(html_content *c)
{
	return c->layout != NULL && c->select_ctx != NULL &&
			c->box_conversion_context == NULL &&
			c->rebuilding == false && c->reflowing == false &&
			c->visible_select_menu == NULL &&
			(c->base.status == CONTENT_STATUS_READY ||
			c->base.status == CONTENT_STATUS_DONE);
}

/** Give the boxes their places for the size of the window. */
static void lay_out(html_content *c)
{
	int width = FIXTOINT(css_unit_css2device_px(
			c->unit_len_ctx.viewport_width,
			nscss_screen_dpi));
	int height = FIXTOINT(css_unit_css2device_px(c->media.height,
			nscss_screen_dpi));

	c->base.handler->reformat(&c->base, width, height);
}

/** Lay the page out for a script that runs before the window asks for it. */
static void first_layout(html_content *c)
{
	html_get_dimensions(c);
	lay_out(c);
}

/** Bring the layout up to date. A container that got another size can change the
 * sizes of the containers in it, so this can take some rounds. */
static void update(html_content *c)
{
	bool dirty;
	int rounds;

	js_flush_sheets(c->jsthread);
	dirty = c->dirty;
	if (can_rebuild(c) == false)
		return;
	if (dirty)
		rebuild(c);
	if (c->had_initial_layout == false)
		first_layout(c);
	else if (dirty == false && c->relayout)
		content__reformat(&c->base, false, c->base.available_width,
				c->base.available_height);
	c->relayout = false;
	for (rounds = 0; rounds < MAX_CONTAINER_ROUNDS &&
			html_containers_changed(c); rounds++)
		rebuild(c);
}

/** Do the planned update. */
static void rebuild_timer(void *pw)
{
	html_content *c = pw;

	c->rebuild_planned = false;
	update(c);
	if (c->dirty && c->base.status != CONTENT_STATUS_ERROR)
		html_dirty(c);
}

/** Plan an update. */
static void plan(html_content *c)
{
	int delay = 10;

	if (c->rebuild_planned || c->select_ctx == NULL || c->aborted)
		return;
	if (c->rebuild_ms >= SLOW_UPDATE && quiet_busy())
		delay = max(BUSY_REST, min(c->rebuild_ms * REST, LONG_REST));
	else
		delay = max(delay, min(c->rebuild_ms, SHORT_REST));
	if (c->visible_select_menu != NULL)
		delay = 100;
	c->rebuild_planned = true;
	c->rebuild_rests = delay >= BUSY_REST;
	guit->misc->schedule(delay, rebuild_timer, c);
}

/* exported function documented in html/rebuild.h */
bool html_update_waits(const html_content *c)
{
	return c->rebuild_planned && c->rebuild_rests && quiet_busy();
}

/* exported function documented in html/rebuild.h */
void html_hurry(html_content *c)
{
	quiet_user();
	if (c->rebuild_planned && c->rebuild_rests) {
		c->rebuild_planned = false;
		plan(c);
	}
}

/** How often boxes have moved, in all pages. */
static unsigned int move_count;

/* exported function documented in html/rebuild.h */
void html_moved(void)
{
	move_count++;
}

/* exported function documented in html/rebuild.h */
unsigned int html_move_count(void)
{
	return move_count;
}

/* exported function documented in html/rebuild.h */
void html_dirty(html_content *c)
{
	html_moved();
	c->dirty = true;
	plan(c);
}

/* exported function documented in html/rebuild.h */
void html_relayout(html_content *c)
{
	c->relayout = true;
	plan(c);
}

/* exported function documented in html/rebuild.h */
void html_drop_early_layout(html_content *c)
{
	if (c->early_layout == false)
		return;
	html_moved();
	keep_scroll(c->layout, &c->kept_scroll);
	forget_node_boxes(c->layout);
	forget_boxes(c);
	html_object_free_objects(c);
	talloc_free(c->bctx);
	c->bctx = NULL;
	c->layout = NULL;
	html_destroy_iframe(c->iframe);
	c->iframe = NULL;
	if (c->select_ctx != NULL)
		css_select_ctx_destroy(c->select_ctx);
	c->select_ctx = NULL;
	c->had_initial_layout = false;
	c->early_layout = false;
}

/** Make a layout of the part of the page that is there. */
static void make_early_layout(html_content *c)
{
	css_select_ctx *ctx;
	dom_node *root = NULL;

	if (c->early_layout && c->dirty == false)
		return;
	if (c->early_layout) {
		ctx = c->select_ctx;
		c->select_ctx = NULL;
		html_drop_early_layout(c);
		c->select_ctx = ctx;
	}
	if (dom_document_get_document_element(c->document, &root) !=
			DOM_NO_ERR || root == NULL)
		return;

	c->rebuilding = true;
	c->dirty = false;
	html_get_dimensions(c);
	html_prepare_styles(c);
	c->sheets_dirty = false;
	if (c->select_ctx != NULL) {
		c->early_layout = true;
		c->rebuild_ok = false;
		dom_to_box_now(root, c, built);
		if (c->rebuild_ok && c->layout != NULL) {
			lay_out(c);
		} else {
			html_drop_early_layout(c);
		}
	}
	dom_node_unref(root);
	c->rebuilding = false;
}

/* exported function documented in html/rebuild.h */
void html_flush(html_content *c)
{
	int rounds;

	js_flush_sheets(c->jsthread);
	html_animations_sync(c);
	if (c->base.status == CONTENT_STATUS_LOADING && c->parser != NULL &&
			c->box_conversion_context == NULL &&
			c->rebuilding == false && c->reflowing == false &&
			(c->select_ctx == NULL || c->early_layout)) {
		make_early_layout(c);
		for (rounds = 0; rounds < MAX_CONTAINER_ROUNDS &&
				c->early_layout && html_containers_changed(c);
				rounds++) {
			c->dirty = true;
			make_early_layout(c);
		}
	}
	else
		update(c);
}

/** Fire the load event from the main loop. */
static void load_timer(void *pw)
{
	html_content *c = pw;
	struct browser_window *bw = c->bw;

	if (c->loaded || c->modules_loading || c->loose_loading > 0 ||
			c->base.status != CONTENT_STATUS_DONE ||
			html_css_events_waiting(c))
		return;
	if (bw != NULL && c->page == NULL && browser_window_frames_loading(bw))
		return;
	if (c->looked_for_images == false) {
		c->looked_for_images = true;
		html_loose_image_hidden_all(c);
		if (c->loose_loading > 0)
			return;
	}
	c->loaded = true;
	if (c->jsthread != NULL)
		js_fire_event(c->jsthread, "load", c->document, NULL);
	if (bw != NULL && c->page == NULL)
		browser_window_loaded(bw);
}

/** Tell scripts that the window has another size. */
static void resize_timer(void *pw)
{
	html_content *c = pw;

	if (c->jsthread != NULL)
		js_fire_event(c->jsthread, "resize", c->document, NULL);
}

/* exported function documented in html/rebuild.h */
void html_plan_resize_event(html_content *c)
{
	guit->misc->schedule(0, resize_timer, c);
}

/* exported function documented in html/rebuild.h */
void html_check_load(html_content *c)
{
	if (c->loaded == false)
		guit->misc->schedule(0, load_timer, c);
}

/* exported function documented in html/rebuild.h */
void html_set_done(html_content *c)
{
	content_set_done(&c->base);
	html_check_load(c);
}

/* exported function documented in html/rebuild.h */
void html_rebuild_cancel(html_content *c)
{
	guit->misc->schedule(-1, rebuild_timer, c);
	guit->misc->schedule(-1, load_timer, c);
	guit->misc->schedule(-1, resize_timer, c);
	c->rebuild_planned = false;
}

/* exported function documented in html/rebuild.h */
void html_frame_loaded(struct hlcache_handle *h, dom_node *element)
{
	html_content *c = (html_content *)hlcache_handle_get_content(h);

	if (c == NULL || content_get_type(h) != CONTENT_HTML)
		return;
	if (c->jsthread != NULL && element != NULL)
		js_fire_event(c->jsthread, "load", c->document, element);
	html_check_load(c);
}

/** Get the document of a content, or NULL if it is something else. */
static html_content *document_of(struct hlcache_handle *h)
{
	return h == NULL || content_get_type(h) != CONTENT_HTML ? NULL :
			(html_content *)hlcache_handle_get_content(h);
}

/* exported function documented in html/rebuild.h */
bool html_visit(struct hlcache_handle *h, int count, bool go)
{
	html_content *c = document_of(h);

	if (c == NULL || c->jsthread == NULL || (count > 0 ? c->script_back :
			c->script_forward) <= 0)
		return false;
	if (go)
		js_go_back(c->jsthread, count);
	return true;
}

/* exported function documented in html/rebuild.h */
struct nsurl *html_script_url(struct hlcache_handle *h)
{
	html_content *c = document_of(h);

	return c == NULL ? NULL : c->script_url;
}

/* exported function documented in html/rebuild.h */
bool html_is_loaded(struct hlcache_handle *h)
{
	html_content *c = (html_content *)hlcache_handle_get_content(h);

	return c == NULL || content_get_type(h) != CONTENT_HTML || c->loaded;
}
