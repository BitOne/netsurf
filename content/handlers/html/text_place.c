/*
 * This file is part of NetSurf, http://www.netsurf-browser.org/
 *
 * NetSurf is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; version 2 of the License.
 */


/**
 * \file
 * Implementation of the places in the text of a page.
 *
 * The text of a box is not the same as the text of the document: spaces are
 * joined, and lines are cut. A reader goes through both texts at the same time
 * and skips the spaces that are not in the boxes.
 */

#include <stdbool.h>
#include <stdlib.h>
#include <string.h>
#include <dom/dom.h>
#include <dom/core/script.h>

#include "utils/utils.h"
#include "utils/errors.h"
#include "utils/utf8.h"
#include "netsurf/content.h"
#include "netsurf/layout.h"
#include "netsurf/plot_style.h"
#include "content/content.h"
#include "content/content_protected.h"
#include "desktop/gui_internal.h"
#include "desktop/textarea.h"
#include "html/box.h"
#include "html/box_construct.h"
#include "html/box_inspect.h"
#include "html/form_internal.h"
#include "html/font.h"
#include "html/private.h"
#include "html/interaction.h"
#include "html/text_place.h"

/** Reader of the text of a node. */
struct reader {
	const struct dom_node *node;
	dom_string *data;
	const char *s;
	const char *end;
	unsigned int units;	/**< offset of s */
};

/** Function that gets each text box. Returns false to stop. */
typedef bool (*visit)(struct box *box, void *pw);

/** Whether a character is a space that can be joined to others. */
static bool is_space(char ch)
{
	return ch == ' ' || ch == '\t' || ch == '\n' || ch == '\r' ||
			ch == '\f';
}

/** Give back what a reader holds. */
static void reader_end(struct reader *r)
{
	if (r->data != NULL)
		dom_string_unref(r->data);
	memset(r, 0, sizeof(*r));
}

/** Start to read a text node, unless the reader is in it already. */
static bool reader_open(struct reader *r, struct dom_node *node)
{
	if (r->node == node)
		return r->data != NULL;
	reader_end(r);
	r->node = node;
	if (dom_characterdata_get_data((dom_characterdata *) node,
			&r->data) != DOM_NO_ERR || r->data == NULL)
		return false;
	r->s = dom_string_data(r->data);
	r->end = r->s + dom_string_byte_length(r->data);
	return true;
}

/** Go past one character. */
static void reader_step(struct reader *r)
{
	size_t n;

	if (r->s >= r->end)
		return;
	n = utf8_next(r->s, r->end - r->s, 0);
	r->units += n == 4 ? 2 : 1;
	r->s += n;
}

/** Go past the character of the document that a character of a box shows. */
static void reader_match(struct reader *r, char shown)
{
	if (is_space(shown) == false)
		while (r->s < r->end && is_space(*r->s))
			reader_step(r);
	else if (r->s < r->end && is_space(*r->s) == false)
		return;
	reader_step(r);
}

/** Go past the spaces that are not in a box before one of its characters. */
static void reader_enter(struct reader *r, const struct box *box, size_t at)
{
	if (at < box->length && is_space(box->text[at]) == false)
		while (r->s < r->end && is_space(*r->s))
			reader_step(r);
}

/** Go past the end of a line that the text has. */
static void reader_line(struct reader *r)
{
	while (r->s < r->end && *r->s != '\n' && *r->s != '\r')
		reader_step(r);
	if (r->s + 1 < r->end && r->s[0] == '\r' && r->s[1] == '\n')
		reader_step(r);
	reader_step(r);
}

/**
 * Go through the text of a box up to an offset.
 *
 * \return number of bytes of the box that are before the offset
 */
static size_t reader_find(struct reader *r, const struct box *box,
		unsigned int units)
{
	size_t i;

	for (i = 0; i < box->length; i = utf8_next(box->text, box->length, i)) {
		reader_enter(r, box, i);
		if (r->units >= units)
			break;
		reader_match(r, box->text[i]);
	}
	return i;
}

/** Go through some bytes of the text of a box. */
static void reader_pass(struct reader *r, const struct box *box, size_t from,
		size_t to)
{
	size_t i;

	for (i = from; i < to && i < box->length;
			i = utf8_next(box->text, box->length, i))
		reader_match(r, box->text[i]);
	reader_enter(r, box, i);
}

/** Give each text box inside a box to a function. */
static bool walk(struct box *box, visit f, void *pw)
{
	struct box *b;

	for (b = box->children; b != NULL; b = b->next) {
		if ((b->type == BOX_TEXT && b->text_node != NULL &&
				b->text != NULL) || b->type == BOX_BR) {
			if (f(b, pw) == false)
				return false;
		} else if (walk(b, f, pw) == false) {
			return false;
		}
	}
	return true;
}

/** Give each text box inside an element to a function. */
static void walk_node(struct dom_node *n, visit f, void *pw)
{
	struct box *box = box_for_node(n), *b;

	while (box == NULL && n != NULL) {
		n = dom_script_parent(n);
		if (n == NULL || dom_script_type(n) != DOM_ELEMENT_NODE)
			return;
		box = box_for_node(n);
	}
	if (box == NULL)
		return;
	if (box->type != BOX_INLINE || box->inline_end == NULL) {
		walk(box, f, pw);
		return;
	}
	for (b = box->next; b != NULL && b != box->inline_end; b = b->next) {
		if ((b->type == BOX_TEXT && b->text_node != NULL &&
				b->text != NULL) || b->type == BOX_BR) {
			if (f(b, pw) == false)
				return;
		} else if (walk(b, f, pw) == false) {
			return;
		}
	}
}

/** Measure the start of the text of a box. */
static int measure(struct html_content *c, const struct box *box, size_t bytes)
{
	plot_font_style_t style;
	int width = 0;

	if (bytes == 0)
		return 0;
	if (bytes >= box->length)
		return box->width;
	font_plot_style_from_box(&c->unit_len_ctx, box, &style);
	guit->layout->width(&style, box->text, bytes, &width);
	return width;
}

/** Whether the text of a box goes from right to left. */
static bool is_backward(const struct box *box)
{
	return box->parent != NULL && box->parent->bidi &&
			(box->level & 1) != 0;
}

/** What is looked for with html_text_rects() */
struct wanted_part {
	struct html_content *c;
	struct dom_node *text;
	unsigned int from, to;
	int (*out)[4];
	int size, count;
	struct reader r;
};

/** Note the part between two widths of a box. */
static void note_part(struct wanted_part *w, struct box *box, int from, int to,
		bool again)
{
	int x, y, *r;

	if (again && w->count > 0)
		w->count--;
	if (w->count >= w->size)
		return;
	box_coords(box, &x, &y);
	r = w->out[w->count++];
	if (box->mode != 0) {
		r[0] = x;
		r[1] = y;
		r[2] = box->width;
		r[3] = box->height;
		return;
	}
	r[0] = x + (is_backward(box) ? box->width - to : from);
	r[1] = y;
	r[2] = to - from;
	r[3] = box->height;
}

/** Look at a box for html_text_rects(). */
static bool look_part(struct box *box, void *pw)
{
	struct wanted_part *w = pw;
	bool caret = w->from == w->to;
	size_t start, end;
	int space;

	if (box->text_node != w->text)
		return true;
	if (reader_open(&w->r, w->text) == false)
		return false;
	if (box->type == BOX_BR) {
		if (caret == false && w->r.units >= w->to)
			return false;
		if (w->from <= w->r.units && w->count == 0)
			note_part(w, box, 0, 0, false);
		reader_line(&w->r);
		if (caret && w->from == w->r.units && box->next == NULL) {
			note_part(w, box, 0, 0, true);
			w->out[0][0] = 0;
			box_coords(box->parent, &w->out[0][0], &space);
			w->out[0][1] += box->height;
		}
		return true;
	}
	reader_enter(&w->r, box, 0);
	if (w->r.units > w->to || (caret == false && w->r.units >= w->to)) {
		if (caret && w->count == 0)
			note_part(w, box, 0, 0, false);
		return false;
	}
	start = reader_find(&w->r, box, w->from);
	if (w->r.units < w->from) {
		if (caret)
			note_part(w, box, box->width + max(box->space, 0),
					box->width + max(box->space, 0), true);
		return true;
	}
	if (caret) {
		note_part(w, box, measure(w->c, box, start),
				measure(w->c, box, start), true);
		reader_pass(&w->r, box, start, box->length);
		return true;
	}
	for (end = start; end < box->length && w->r.units < w->to;
			end = utf8_next(box->text, box->length, end))
		reader_match(&w->r, box->text[end]);
	space = end == box->length && w->r.units < w->to ?
			max(box->space, 0) : 0;
	if (end > start || space > 0)
		note_part(w, box, measure(w->c, box, start),
				measure(w->c, box, end) + space, false);
	return w->r.units < w->to;
}

/* exported function documented in html/text_place.h */
int html_text_rects(struct html_content *c, struct dom_node *text,
		unsigned int from, unsigned int to, int (*out)[4], int size)
{
	struct wanted_part w = { .c = c, .text = text, .from = from, .to = to,
			.out = out, .size = size };
	struct dom_node *parent = dom_script_parent(text);

	if (parent == NULL || c->layout == NULL || size < 1)
		return 0;
	walk_node(parent, look_part, &w);
	reader_end(&w.r);
	return w.count;
}

/** What is looked for with html_text_at() */
struct wanted_box {
	int x, y;
	struct box *best;
	int dx, dy;	/**< distance of the best box */
	int left;	/**< place of the best box */
};

/** Compare the distance of a box for html_text_at(). */
static bool look_near(struct box *box, void *pw)
{
	struct wanted_box *w = pw;
	int x, y, dx, dy;

	if (box->type == BOX_BR && box->node == NULL)
		return true;
	box_coords(box, &x, &y);
	dx = w->x < x ? x - w->x : max(w->x - x - box->width, 0);
	dy = w->y < y ? y - w->y : max(w->y - y - box->height + 1, 0);
	if (w->best == NULL || dy < w->dy || (dy == w->dy && dx < w->dx)) {
		w->best = box;
		w->dx = dx;
		w->dy = dy;
		w->left = x;
	}
	return true;
}

/** What is looked for to know the offset of a box */
struct wanted_offset {
	struct box *box;
	size_t bytes;
	struct reader r;
};

/** Read up to a box. */
static bool look_offset(struct box *box, void *pw)
{
	struct wanted_offset *w = pw;

	if (box->text_node != w->box->text_node)
		return true;
	if (reader_open(&w->r, w->box->text_node) == false)
		return false;
	if (box->type == BOX_BR) {
		reader_line(&w->r);
		return true;
	}
	reader_enter(&w->r, box, 0);
	reader_pass(&w->r, box, 0, box == w->box ? w->bytes : box->length);
	return box != w->box;
}

/* exported function documented in html/text_place.h */
struct dom_node *html_text_at(struct html_content *c, struct dom_node *root,
		int x, int y, unsigned int *at)
{
	struct wanted_box w = { .x = x, .y = y };
	struct wanted_offset o = { NULL };
	plot_font_style_t style;
	int along;

	*at = 0;
	if (c->layout == NULL)
		return NULL;
	walk_node(root, look_near, &w);
	if (w.best == NULL || w.best->type == BOX_BR)
		return w.best != NULL ? w.best->node : NULL;
	o.box = w.best;
	along = is_backward(w.best) ? w.left + w.best->width - x : x - w.left;
	if (along >= w.best->width) {
		o.bytes = w.best->length;
	} else if (along > 0) {
		font_plot_style_from_box(&c->unit_len_ctx, w.best, &style);
		guit->layout->position(&style, w.best->text, w.best->length,
				along, &o.bytes, &along);
	}
	walk_node(dom_script_parent(o.box->text_node), look_offset, &o);
	*at = o.r.units;
	reader_end(&o.r);
	return o.box->text_node;
}

/** Whether a place is out of the seen part of a box around it. */
static bool is_cut(struct box *box, int x, int y)
{
	int bx, by;

	for (; box != NULL; box = box->parent) {
		if (box->style == NULL || box->type == BOX_INLINE ||
				css_computed_overflow_y(box->style) ==
				CSS_OVERFLOW_VISIBLE)
			continue;
		box_coords(box, &bx, &by);
		if (x < bx || y < by || x > bx + box->padding[LEFT] +
				box->width + box->padding[RIGHT] ||
				y >= by + box->padding[TOP] + box->height +
				box->padding[BOTTOM])
			return true;
	}
	return false;
}

/** Get the place of the caret. */
static bool find_caret(struct html_content *c, int r[1][4])
{
	struct dom_node *n = c->caret_node;
	struct box *box;

	if (dom_script_type(n) != DOM_ELEMENT_NODE) {
		if (html_text_rects(c, n, c->caret_at, c->caret_at, r, 1) == 0)
			return false;
		box = box_for_node(dom_script_parent(n));
	} else {
		box = box_for_node(n);
		if (box == NULL)
			return false;
		box_coords(box, &r[0][0], &r[0][1]);
		r[0][0] += box->type == BOX_BR ? 0 : box->padding[LEFT];
		r[0][1] += box->type == BOX_BR ? 0 : box->padding[TOP];
		r[0][3] = box->height;
	}
	if (r[0][3] <= 0 || r[0][3] > 60)
		r[0][3] = 18;
	return is_cut(box, r[0][0], r[0][1] + r[0][3] / 2) == false;
}

/* exported function documented in html/text_place.h */
void html_caret_update(struct html_content *c)
{
	union content_msg_data msg;
	int r[1][4];

	if (c->reflowing == false && c->focus_type == HTML_FOCUS_TEXTAREA &&
			c->focus_owner.textarea->gadget != NULL)
		textarea_show_caret(c->focus_owner.textarea->gadget->
				data.text.ta);
	if (c->caret_node == NULL || c->layout == NULL || c->reflowing ||
			c->focus_type != HTML_FOCUS_SELF)
		return;
	if (find_caret(c, r)) {
		msg.caret.type = CONTENT_CARET_SET_POS;
		msg.caret.pos.x = r[0][0];
		msg.caret.pos.y = r[0][1];
		msg.caret.pos.height = r[0][3];
		msg.caret.pos.clip = NULL;
	} else {
		msg.caret.type = CONTENT_CARET_HIDE;
	}
	content_broadcast((struct content *) c, CONTENT_MSG_CARET, &msg);
}

/* exported function documented in html/text_place.h */
void html_caret_set(struct html_content *c, struct dom_node *n,
		unsigned int at)
{
	union content_msg_data msg;
	union html_focus_owner owner = { .self = true };
	struct dom_node *old = c->caret_node;

	c->caret_node = n != NULL ? dom_node_ref(n) : NULL;
	c->caret_at = at;
	if (n == NULL && old != NULL && c->focus_type == HTML_FOCUS_SELF) {
		msg.caret.type = CONTENT_CARET_REMOVE;
		content_broadcast((struct content *) c, CONTENT_MSG_CARET,
				&msg);
	}
	if (old != NULL)
		dom_node_unref(old);
	if (n == NULL)
		return;
	if (c->focus_type != HTML_FOCUS_SELF)
		html_set_focus(c, HTML_FOCUS_SELF, owner, true, 0, 0, 0, NULL);
	html_caret_update(c);
}
