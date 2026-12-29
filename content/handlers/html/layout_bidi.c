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
 * Order of the boxes on lines with text from right to left (implementation).
 *
 * The boxes stay in the order of the document, only their places change.
 */

#include <limits.h>
#include <stdlib.h>
#include <string.h>

#include "utils/bidi.h"
#include "utils/talloc.h"
#include "utils/utf8.h"
#include "utils/utils.h"
#include "netsurf/plot_style.h"
#include "netsurf/layout.h"

#include "html/private.h"
#include "html/box.h"
#include "html/font.h"
#include "html/layout_bidi.h"
#include "html/layout_internal.h"
#include "html/layout_text.h"

/** What a box that is not text counts as */
#define OBJECT 0xfffc

/** Characters that set the direction */
enum {
	LRE = 0x202a, RLE, PDF, LRO, RLO, LRI = 0x2066, RLI, FSI, PDI
};

/** The characters of a paragraph. */
struct chars {
	uint32_t *text; /**< the characters */
	uint8_t *levels; /**< their levels */
	size_t count; /**< number of characters */
	size_t size; /**< number that there is room for */
	bool failed; /**< memory exhaustion */
};

/** Something on a line that has a place. */
struct leaf {
	struct box *box; /**< the box, or NULL for a space */
	struct box *owner; /**< the text before a space */
	int width; /**< its width */
};

/** An inline element on a line. */
struct element {
	struct box *start; /**< its first box, or NULL if on another line */
	struct box *end; /**< its last box, or NULL if on another line */
	size_t from; /**< first thing in it */
	size_t to; /**< the thing after it */
	size_t left; /**< place of the thing in it that is seen first */
	size_t right; /**< place of the thing in it that is seen last */
	bool rtl; /**< its text goes from right to left */
};

/** Whether a box is the start of an element that is not a box itself. */
static bool is_start(const struct box *b)
{
	return b->type == BOX_INLINE && b->inline_end != NULL &&
			lh__box_is_replace(b) == false;
}

/** Whether a box has no place in the text. */
static bool is_away(const struct box *b)
{
	return lh__box_is_float_box(b) || layout_leaves_line(b);
}

/** Whether a style says that the text goes from right to left. */
static bool style_is_rtl(const css_computed_style *style)
{
	return style != NULL && css_computed_direction(style) ==
			CSS_DIRECTION_RTL;
}

/** Whether a text has characters that go from right to left. */
static bool text_is_mixed(const char *s, size_t length)
{
	enum bidi_class what;
	size_t i;

	for (i = 0; i < length; i++) {
		if ((uint8_t) s[i] < 0xd6)
			continue;
		if ((uint8_t) s[i] >= 0xe3 && (uint8_t) s[i] <= 0xed)
			continue;
		what = bidi_class(utf8_to_ucs4(s + i, length - i));
		if (what == BIDI_R || what == BIDI_AL || what == BIDI_AN ||
				what >= BIDI_LRE)
			return true;
	}
	return false;
}

/** Whether some lines are not simply from left to right. */
static bool is_mixed(const struct box *container)
{
	const css_computed_style *style = container->parent->style;
	const struct box *b;

	if (style_is_rtl(style))
		return true;
	for (b = container->children; b != NULL; b = b->next) {
		if (b->type == BOX_TEXT) {
			if (b->length > 0 && text_is_mixed(b->text, b->length))
				return true;
		} else if (is_start(b) && b->style != NULL &&
				css_computed_unicode_bidi(b->style) !=
				CSS_UNICODE_BIDI_NORMAL &&
				style_is_rtl(b->style)) {
			return true;
		}
	}
	return false;
}

/** Add a character to a paragraph. */
static void add(struct chars *p, uint32_t c)
{
	uint32_t *text;
	uint8_t *levels;

	if (p->count == p->size) {
		text = realloc(p->text, (p->size * 2 + 256) * sizeof(*text));
		if (text != NULL)
			p->text = text;
		levels = realloc(p->levels, p->size * 2 + 256);
		if (levels != NULL)
			p->levels = levels;
		if (text == NULL || levels == NULL) {
			p->failed = true;
			return;
		}
		p->size = p->size * 2 + 256;
	}
	p->text[p->count++] = c;
}

/** Add the characters that set the direction for an element. */
static void add_start(struct chars *p, const css_computed_style *style)
{
	bool rtl = style_is_rtl(style);

	if (style == NULL)
		return;
	switch (css_computed_unicode_bidi(style)) {
	case CSS_UNICODE_BIDI_EMBED:
		add(p, rtl ? RLE : LRE);
		break;
	case CSS_UNICODE_BIDI_BIDI_OVERRIDE:
		add(p, rtl ? RLO : LRO);
		break;
	case CSS_UNICODE_BIDI_ISOLATE:
		add(p, rtl ? RLI : LRI);
		break;
	case CSS_UNICODE_BIDI_ISOLATE_OVERRIDE:
		add(p, FSI);
		add(p, rtl ? RLO : LRO);
		break;
	case CSS_UNICODE_BIDI_PLAINTEXT:
		add(p, FSI);
		break;
	default:
		break;
	}
}

/** Add the characters that end what add_start() did. */
static void add_end(struct chars *p, const css_computed_style *style)
{
	uint8_t kind = style == NULL ? CSS_UNICODE_BIDI_NORMAL :
			css_computed_unicode_bidi(style);

	if (kind == CSS_UNICODE_BIDI_EMBED ||
			kind == CSS_UNICODE_BIDI_BIDI_OVERRIDE ||
			kind == CSS_UNICODE_BIDI_ISOLATE_OVERRIDE)
		add(p, PDF);
	if (kind >= CSS_UNICODE_BIDI_ISOLATE)
		add(p, PDI);
}

/** Add the starts of the elements around a box, the outer one first. */
static void add_open(struct chars *p, const struct box *b,
		const struct box *first)
{
	const struct box *e, *c;
	int ends = 0;

	for (e = b; e != NULL; e = e == first ? NULL : e->prev)
		if (is_start(e) && e != b)
			ends++;
	if (ends == 0)
		return;
	for (e = first; e != b; e = e->next) {
		if (is_start(e) == false)
			continue;
		for (c = e; c != b && c != e->inline_end; c = c->next)
			;
		if (c == b)
			add_start(p, e->style);
	}
}

/** Split a text, so that a part of it can have another direction. */
static struct box *split(struct html_content *content, struct box *b,
		size_t at)
{
	struct box *c = talloc_memdup(content->bctx, b, sizeof(*c));

	if (c == NULL)
		return NULL;
	c->flags |= CLONE;
	c->flags &= ~(NEW_LINE | MEASURED);
	c->text += at;
	c->length -= at;
	c->width = UNKNOWN_WIDTH;
	b->length = at;
	b->space = 0;
	b->space_style = NULL;
	b->width = UNKNOWN_WIDTH;
	b->flags &= ~MEASURED;
	c->prev = b;
	b->next = c;
	if (c->next != NULL)
		c->next->prev = c;
	else
		c->parent->last = c;
	return c;
}

/**
 * Give the boxes of a paragraph the levels of their characters.
 *
 * \param content  memory pool for new boxes
 * \param p        the paragraph
 * \param at       place of the character of the first box
 * \param b        first box
 * \param end      box after the last one
 * \param base     level of the paragraph
 */
static bool set_levels(struct html_content *content, const struct chars *p,
		size_t at, struct box *b, const struct box *end, int base)
{
	struct chars skip = { 0 };
	uint8_t level = base;
	bool marker;
	size_t i;

	for (; b != end; b = b->next) {
		b->para = base;
		b->level = level;
		b->space_level = base;
		b->space_left = false;
		if (is_away(b) || b->type == BOX_BR)
			continue;
		skip.count = 0;
		if (is_start(b))
			add_start(&skip, b->style);
		else if (b->type == BOX_INLINE_END)
			add_end(&skip, b->inline_end->style);
		else if (b->type != BOX_TEXT)
			skip.count = 1;
		if (skip.count > 0)
			b->level = p->levels[at];
		at += skip.count;
		marker = b->type == BOX_TEXT && (b->flags & INSIDE_MARKER);
		if (marker)
			at++;
		for (i = 0; b->type == BOX_TEXT && i < b->length; at++) {
			if (i > 0 && p->levels[at] != b->level) {
				b = split(content, b, i);
				if (b == NULL) {
					free(skip.text);
					free(skip.levels);
					return false;
				}
				i = 0;
			}
			b->level = level = p->levels[at];
			i = utf8_next(b->text, b->length, i);
		}
		if (b->type == BOX_TEXT && b->space != 0)
			b->space_level = p->levels[at++];
		if (marker)
			at++;
	}
	free(skip.text);
	free(skip.levels);
	return true;
}

/** Whether a paragraph has a character with a direction of its own. */
static bool has_strong(const struct chars *p)
{
	enum bidi_class kind;
	size_t i;

	for (i = 0; i < p->count; i++) {
		kind = bidi_class(p->text[i]);
		if (kind == BIDI_L || kind == BIDI_R || kind == BIDI_AL)
			return true;
	}
	return false;
}

/* exported function documented in html/layout_bidi.h */
bool layout_bidi_prepare(struct html_content *content, struct box *container,
		struct box *from)
{
	const css_computed_style *style = container->parent->style;
	struct box *b, *first, *next;
	struct chars p = { 0 };
	size_t at, start;
	int base, kind;
	bool rtl = style_is_rtl(style);
	bool ok = true;

	container->bidi = is_mixed(container);
	if (container->bidi == false)
		return true;
	kind = style == NULL ? CSS_UNICODE_BIDI_NORMAL :
			css_computed_unicode_bidi(style);
	for (first = from; first != NULL && ok; first = next) {
		p.count = 0;
		if (kind == CSS_UNICODE_BIDI_BIDI_OVERRIDE ||
				kind == CSS_UNICODE_BIDI_ISOLATE_OVERRIDE)
			add(&p, style_is_rtl(style) ? RLO : LRO);
		add_open(&p, first, container->children);
		start = p.count;
		for (b = first; b != NULL; b = b->next) {
			if (is_away(b))
				continue;
			if (b->type == BOX_BR)
				break;
			if (is_start(b)) {
				add_start(&p, b->style);
			} else if (b->type == BOX_INLINE_END) {
				add_end(&p, b->inline_end->style);
			} else if (b->type != BOX_TEXT) {
				add(&p, OBJECT);
			} else {
				if (b->flags & INSIDE_MARKER)
					add(&p, style_is_rtl(b->style) ? RLI :
							LRI);
				for (at = 0; at < b->length; at = utf8_next(
						b->text, b->length, at))
					add(&p, utf8_to_ucs4(b->text + at,
							b->length - at));
				if (b->space != 0)
					add(&p, ' ');
				if (b->flags & INSIDE_MARKER)
					add(&p, PDI);
			}
		}
		next = b == NULL ? NULL : b->next;
		base = p.failed ? -1 : bidi_find_levels(p.text, p.count,
				kind == CSS_UNICODE_BIDI_PLAINTEXT &&
				has_strong(&p) ? BIDI_AUTO : rtl, p.levels);
		rtl = kind == CSS_UNICODE_BIDI_PLAINTEXT ? base == 1 : rtl;
		ok = base >= 0 && set_levels(content, &p, start, first, next,
				base);
	}
	free(p.text);
	free(p.levels);
	return ok;
}

/* exported function documented in html/layout_bidi.h */
bool layout_bidi_is_rtl(const struct box *first)
{
	return first->parent->bidi ? first->para == 1 :
			style_is_rtl(first->parent->parent->style);
}

/** Give the spaces at the end of a line the direction of the paragraph. */
static bool end_line(struct html_content *content, struct box *first,
		const struct box *end)
{
	const struct gui_layout_table *font = content->font_func;
	struct box *b, *last = NULL, *c;
	plot_font_style_t style;
	size_t at;
	int width;

	for (b = first; b != end; b = b->next)
		if (is_away(b) == false && is_start(b) == false &&
				b->type != BOX_INLINE_END && b->type != BOX_BR)
			last = b;
	for (b = last; b != NULL; b = b == first ? NULL : b->prev) {
		if (is_away(b) || is_start(b) || b->type == BOX_INLINE_END)
			continue;
		if (b->type != BOX_TEXT)
			break;
		for (at = b->length; at > 0 && (b->text[at - 1] == ' ' ||
				b->text[at - 1] == '\t'); at--)
			;
		if (at == b->length && at > 0)
			break;
		if (at == 0 || b->level == b->para) {
			b->level = b->para;
			if (at > 0)
				break;
			continue;
		}
		width = b->width;
		c = split(content, b, at);
		if (c == NULL)
			return false;
		font_plot_style_from_box(&content->unit_len_ctx, b, &style);
		font->width(&style, b->text, b->length, &b->width);
		c->width = max(width - b->width, 0);
		c->x = b->x + b->width;
		c->level = c->para;
		b->flags |= MEASURED;
		c->flags |= MEASURED;
		break;
	}
	return true;
}

/** Get the left edge of a box with its margin. */
static int left_of(const struct box *b)
{
	if (b->type == BOX_TEXT || b->type == BOX_INLINE_END ||
			b->type == BOX_BR)
		return b->x;
	return b->x - b->margin[LEFT] - b->border[LEFT].width;
}

/** Get the width of a box on a line, with its margins. */
static int width_of(const struct box *b)
{
	int width = b->width + b->padding[LEFT] + b->border[LEFT].width +
			b->margin[LEFT];

	if (b->type == BOX_TEXT || b->type == BOX_BR)
		return b->width;
	if (is_start(b))
		return width;
	if (b->type == BOX_INLINE_END)
		width = 0;
	return width + b->padding[RIGHT] + b->border[RIGHT].width +
			b->margin[RIGHT];
}

/** Put a box at a place, and return the place after it. */
static int put(struct box *b, int x)
{
	int width = width_of(b);

	b->x = x;
	if (b->type != BOX_TEXT && b->type != BOX_INLINE_END &&
			b->type != BOX_BR)
		b->x += b->margin[LEFT] + b->border[LEFT].width;
	return x + width;
}

/** Get the edge of an element that is seen at one side, or NULL. */
static struct box *edge_of(const struct element *e, bool right)
{
	if (e->start != NULL && e->end != NULL)
		return right ? e->end : e->start;
	return right == e->rtl ? e->start : e->end;
}

/** Find the elements and the things of a line. Returns the last place. */
static int read_line(struct box *first, const struct box *end,
		struct leaf *leaves, uint8_t *levels, size_t *leaf_count,
		struct element *elements, size_t *element_count)
{
	size_t n = 0, m = 0, i;
	struct box *b, *last = NULL;
	int x = 0, start = 0, gap;
	bool any = false;

	for (b = first; b != end; b = b->next) {
		if (is_away(b))
			continue;
		if (any == false)
			start = x = left_of(b);
		any = true;
		gap = left_of(b) - x;
		if (gap != 0) {
			levels[n] = last != NULL ? last->space_level : b->para;
			leaves[n++] = (struct leaf) { NULL, last, gap };
		}
		x += gap + width_of(b);
		if (b->type == BOX_TEXT && b->space != 0)
			last = b;
		if (is_start(b)) {
			elements[m++] = (struct element) { b, NULL, n, SIZE_MAX,
					0, 0, style_is_rtl(b->style) };
		} else if (b->type == BOX_INLINE_END) {
			for (i = m; i > 0 && elements[i - 1].start !=
					b->inline_end; i--)
				;
			if (i == 0) {
				memmove(elements + 1, elements,
						m * sizeof(*elements));
				m++;
				i = 1;
				elements[0] = (struct element) { NULL, b, 0, n,
						0, 0, style_is_rtl(
						b->inline_end->style) };
			}
			elements[i - 1].end = b;
			if (elements[i - 1].from == n) {
				levels[n] = b->level;
				leaves[n++] = (struct leaf) { NULL, NULL, 0 };
			}
			elements[i - 1].to = n;
		} else {
			levels[n] = b->level;
			leaves[n++] = (struct leaf) { b, NULL, width_of(b) };
		}
	}
	for (i = 0; i < m; i++) {
		if (elements[i].to != SIZE_MAX)
			continue;
		if (elements[i].from == n) {
			levels[n] = first->para;
			leaves[n++] = (struct leaf) { NULL, NULL, 0 };
		}
		elements[i].to = n;
	}
	*leaf_count = n;
	*element_count = m;
	return x - start;
}

/** Find where each element is seen first and last. */
static void find_sides(struct element *elements, size_t count,
		const size_t *order, size_t leaf_count)
{
	size_t i, k;

	for (i = 0; i < count; i++) {
		elements[i].left = SIZE_MAX;
		for (k = 0; k < leaf_count; k++) {
			if (order[k] < elements[i].from ||
					order[k] >= elements[i].to)
				continue;
			if (elements[i].left == SIZE_MAX)
				elements[i].left = k;
			elements[i].right = k;
		}
	}
}

/** Give everything on a line its place, from left to right. */
static void place(const struct leaf *leaves, const size_t *order,
		size_t leaf_count, const struct element *elements,
		size_t element_count, int x)
{
	const struct leaf *leaf;
	struct box *edge;
	size_t i, k;

	for (k = 0; k < leaf_count; k++) {
		for (i = 0; i < element_count; i++) {
			edge = edge_of(&elements[i], false);
			if (elements[i].left == k && edge != NULL)
				x = put(edge, x);
		}
		leaf = &leaves[order[k]];
		if (leaf->box != NULL)
			x = put(leaf->box, x);
		else
			x += leaf->width;
		if (leaf->owner != NULL)
			leaf->owner->space_left = k + 1 < leaf_count &&
					leaves[order[k + 1]].box ==
					leaf->owner;
		for (i = element_count; i > 0; i--) {
			edge = edge_of(&elements[i - 1], true);
			if (elements[i - 1].right == k && edge != NULL)
				x = put(edge, x);
		}
	}
}

/* exported function documented in html/layout_bidi.h */
int layout_bidi_width(const struct box *first, const struct box *end)
{
	const struct box *b;
	int start = INT_MAX, stop = 0;

	for (b = first; b != end; b = b->next) {
		if (is_away(b))
			continue;
		start = min(start, left_of(b));
		stop = left_of(b) + width_of(b);
	}
	return start == INT_MAX ? 0 : stop - start;
}

/* exported function documented in html/layout_bidi.h */
bool layout_bidi_order(struct html_content *content, struct box *first,
		const struct box *end, int hang)
{
	size_t count = 1, leaf_count, element_count, *order;
	struct element *elements;
	struct leaf *leaves;
	uint8_t *levels;
	struct box *b;
	int whole, x;

	if (end_line(content, first, end) == false)
		return false;
	for (b = first; b != end; b = b->next)
		count++;
	leaves = malloc(count * 3 * sizeof(*leaves));
	order = malloc(count * 3 * sizeof(*order));
	levels = malloc(count * 3);
	elements = malloc(count * sizeof(*elements));
	if (leaves != NULL && order != NULL && levels != NULL &&
			elements != NULL) {
		whole = read_line(first, end, leaves, levels, &leaf_count,
				elements, &element_count);
		bidi_order(levels, leaf_count, order);
		find_sides(elements, element_count, order, leaf_count);
		x = first->para == 1 ? -hang : 0;
		for (b = first; b != end; b = b->next)
			if (layout_leaves_line(b) && first->para == 1)
				b->x = whole - hang - b->x;
		place(leaves, order, leaf_count, elements, element_count, x);
	}
	free(leaves);
	free(order);
	free(levels);
	free(elements);
	return true;
}
