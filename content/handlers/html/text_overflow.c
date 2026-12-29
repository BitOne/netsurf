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
 * Lines that are cut because they are too long (implementation).
 */

#include <stdlib.h>
#include <string.h>
#include <dom/dom.h>

#include "utils/errors.h"
#include "utils/linebreak.h"
#include "utils/utils.h"
#include "netsurf/css.h"
#include "netsurf/layout.h"
#include "netsurf/plot_style.h"
#include "netsurf/plotters.h"

#include "html/private.h"
#include "html/box.h"
#include "html/box_inspect.h"
#include "html/font.h"
#include "html/layout.h"
#include "html/layout_internal.h"
#include "html/layout_align.h"
#include "html/layout_text.h"
#include "html/redraw_turn.h"
#include "html/text_overflow.h"

/** The sign that text was left out */
static const char ellipsis[] = "\xe2\x80\xa6";

/* exported function documented in html/text_overflow.h */
bool html_can_cut_lines(const struct box *container)
{
	const struct box *block = container->parent, *b;

	if (container->type != BOX_INLINE_CONTAINER || block == NULL ||
			block->style == NULL)
		return false;
	if (css_computed_text_overflow(block->style) != NULL &&
			box_overflow_x(block) !=
			CSS_OVERFLOW_VISIBLE)
		return true;
	for (; block != NULL; block = block->parent) {
		if (block->style != NULL && css_computed_line_clamp(
				block->style) != NULL)
			break;
	}
	if (block == NULL)
		return false;
	for (b = container->children; b != NULL; b = b->next)
		if (b->flags & CUT_LINE)
			return true;
	return false;
}

/** Whether a box of a line is a picture or a block. */
static bool is_object(const struct box *b)
{
	return b->type == BOX_INLINE_BLOCK || b->type == BOX_INLINE_FLEX ||
			(b->type == BOX_INLINE && lh__box_is_replace(b));
}

/** Get the place of the padding edge of a box along its line. */
static struct html_line_place place_of(const struct box *b)
{
	struct html_line_place place;

	html_turn_place(b->mode, b->x, b->y, b->padding[LEFT] + b->width +
			b->padding[RIGHT], b->padding[TOP] + b->height +
			b->padding[BOTTOM], &place);
	return place;
}

/** Get the right end of a box of a line. */
static int right_end(const struct box *b)
{
	struct html_line_place place;
	enum box_side end = html_line_end(b->parent->mode);

	if (b->parent->mode != 0) {
		html_turn_place(b->parent->mode, b->x, b->y, b->padding[LEFT] +
				b->width + b->padding[RIGHT], b->padding[TOP] +
				b->height + b->padding[BOTTOM], &place);
		return place.x + place.width + b->border[end].width +
				max(b->margin[end], 0);
	}
	if (b->type == BOX_TEXT)
		return b->x + b->width;
	return b->x + b->padding[LEFT] + b->width + b->padding[RIGHT] +
			b->border[RIGHT].width + max(b->margin[RIGHT], 0);
}

/** Get the place where a line has to end, from its container. */
static int line_limit(const struct box *first)
{
	const struct box *container = first->parent;
	const struct box *block = container->parent, *f;
	int right = block->padding[LEFT] + block->width, y;
	struct html_line_place place, start;

	if (block->mode != 0) {
		html_turn_place(block->mode, block->padding[LEFT],
				block->padding[TOP], block->width,
				block->height, &place);
		html_turn_place(block->mode, container->x, container->y, 0, 0,
				&start);
		return place.x + place.width - start.x;
	}
	y = container->y + first->y;
	for (f = block->float_children; f != NULL; f = f->next_float)
		if (f->type == BOX_FLOAT_RIGHT && f->y <= y &&
				f->y + f->height > y)
			right = min(right, f->x);
	return right - container->x + box_scroll_x(block);
}

/** Cut a text box after the letters that fit. */
static void cut_text(const html_content *html, const struct box *b,
		int width, bool keep, struct text_cut *cut)
{
	plot_font_style_t fstyle;
	size_t fits = 0, next;
	int w = 0;

	font_plot_style_from_box(&html->unit_len_ctx, b, &fstyle);
	if (width > 0)
		html->font_func->position(&fstyle, b->text, b->length, width,
				&fits, &w);
	cut->length = 0;
	while (cut->length < b->length) {
		next = linebreak_cluster(b->text, b->length, cut->length);
		if (next > fits && (cut->length > 0 || keep == false))
			break;
		cut->length = next;
	}
	w = 0;
	if (cut->length > 0)
		html->font_func->width(&fstyle, b->text, cut->length, &w);
	cut->box = b;
	cut->x = place_of(b).x + w;
}

/** Get the left end of a box of a line. */
static int left_end(const struct box *b)
{
	if (b->type == BOX_TEXT)
		return b->x;
	return b->x - b->border[LEFT].width - max(b->margin[LEFT], 0);
}

/** Get the place at the left where a line has to end. */
static int left_limit(const struct box *first)
{
	const struct box *container = first->parent;
	const struct box *block = container->parent, *f;
	int left = block->padding[LEFT], y = container->y + first->y;

	for (f = block->float_children; f != NULL; f = f->next_float)
		if (f->type == BOX_FLOAT_LEFT && f->y <= y &&
				f->y + f->height > y)
			left = max(left, f->x + f->width);
	return left - container->x + box_scroll_x(block);
}

/** Set the sign for the end of a line and return its width. */
static int set_sign(const html_content *html, const struct box *block,
		lwc_string *value, struct text_cut *cut)
{
	plot_font_style_t fstyle;
	int width = 0;

	cut->sign = ellipsis;
	cut->sign_length = sizeof(ellipsis) - 1;
	if (value != NULL && lwc_string_data(value)[0] == '"') {
		cut->sign = lwc_string_data(value) + 1;
		cut->sign_length = lwc_string_length(value) - 2;
	}
	font_plot_style_from_css(&html->unit_len_ctx, block->style, &fstyle);
	if (cut->sign_length > 0)
		html->font_func->width(&fstyle, cut->sign, cut->sign_length,
				&width);
	return width;
}

/** Find where a line that goes from right to left is cut. */
static bool find_left_cut(const html_content *html, const struct box *first,
		struct text_cut *cut)
{
	const struct box *block = first->parent->parent, *b, *last = NULL;
	lwc_string *value = css_computed_text_overflow(block->style);
	int limit = left_limit(first), end = INT_MAX, sign;
	bool clamp = false, seen = false;

	memset(cut, 0, sizeof(*cut));
	if (box_overflow_x(block) == CSS_OVERFLOW_VISIBLE)
		value = NULL;
	for (b = first; b != NULL && (b == first ||
			(b->flags & NEW_LINE) == 0); b = b->next) {
		clamp = clamp || (b->flags & CUT_LINE) != 0;
		if (((b->type == BOX_TEXT && b->length > 0) ||
				is_object(b)) &&
				layout_leaves_line(b) == false) {
			end = min(end, left_end(b));
			last = b;
		}
	}
	if (last == NULL || (value == NULL && clamp == false) ||
			(clamp == false && end >= limit))
		return false;
	sign = set_sign(html, block, value, cut);
	for (b = first; b != last->next; b = b->next) {
		if ((b->type != BOX_TEXT || b->length == 0) &&
				(is_object(b) == false ||
				layout_leaves_line(b)))
			continue;
		if (left_end(b) < limit + sign) {
			if (b->type == BOX_TEXT && (b->level & 1) != 0) {
				cut_text(html, b, b->x + b->width - limit -
						sign, seen == false, cut);
				cut->shift = b->x + b->width - cut->x;
				cut->x = b->x + cut->shift - sign;
				if (cut->length < b->length)
					return true;
			} else if (seen) {
				cut->box = b;
				cut->length = 0;
				cut->x = right_end(b) - sign;
				return true;
			}
		}
		seen = true;
	}
	cut->box = last;
	cut->length = last->length;
	cut->shift = 0;
	cut->whole = true;
	cut->x = left_end(last) - sign;
	return true;
}

/* exported function documented in html/text_overflow.h */
bool html_find_cut(const html_content *html, const struct box *first,
		struct text_cut *cut)
{
	const struct box *block = first->parent->parent, *b, *last = NULL;
	lwc_string *value = css_computed_text_overflow(block->style);
	bool clamp = false, seen = false;
	int right, end = INT_MIN, sign = 0;
	enum box_side start;

	if (first->parent->bidi && first->para == 1)
		return find_left_cut(html, first, cut);
	memset(cut, 0, sizeof(*cut));
	if (box_overflow_x(block) == CSS_OVERFLOW_VISIBLE)
		value = NULL;
	for (b = first; b != NULL && (b == first ||
			(b->flags & NEW_LINE) == 0); b = b->next) {
		if (b->flags & CUT_LINE)
			clamp = true;
		if (((b->type == BOX_TEXT && b->length > 0) ||
				is_object(b)) &&
				layout_leaves_line(b) == false) {
			end = max(end, right_end(b));
			last = b;
		}
	}
	if (last == NULL || (value == NULL && clamp == false))
		return false;
	right = line_limit(first);
	if (clamp == false && end <= right)
		return false;

	sign = set_sign(html, block, value, cut);
	for (b = first; b != last->next; b = b->next) {
		if ((b->type != BOX_TEXT || b->length == 0) &&
				(is_object(b) == false ||
				layout_leaves_line(b)))
			continue;
		if (right_end(b) > right - sign) {
			if (b->type == BOX_TEXT) {
				cut_text(html, b, right - sign - place_of(b).x,
						seen == false, cut);
				if (cut->length < b->length)
					return true;
			} else if (seen) {
				cut->box = b;
				cut->length = 0;
				start = html_line_start(b->parent->mode);
				cut->x = place_of(b).x - b->border[start].width
						- b->margin[start];
				return true;
			}
		}
		seen = true;
	}
	cut->box = last;
	cut->length = last->length;
	cut->whole = true;
	cut->x = right_end(last);
	return true;
}

/* exported function documented in html/text_overflow.h */
bool html_draw_cut(const html_content *html, const struct text_cut *cut,
		int x, int y, float scale, colour background,
		const struct redraw_context *ctx)
{
	const struct box *block = cut->box->parent->parent, *b;
	plot_font_style_t fstyle;
	struct html_line_place place;
	struct html_turned t;
	struct rect clip = { 0, 0, 0, 0 };
	int base;

	if (cut->sign_length == 0 || css_computed_visibility(block->style) !=
			CSS_VISIBILITY_VISIBLE)
		return true;
	font_plot_style_from_css(&html->unit_len_ctx, block->style, &fstyle);
	fstyle.background = background;
	plot_font_style_scale(&fstyle, scale);
	for (b = cut->box; b->type != BOX_TEXT && b->prev != NULL &&
			(b->flags & NEW_LINE) == 0; b = b->prev)
		;
	place = place_of(b->type == BOX_TEXT ? b : cut->box);
	if (b->type == BOX_TEXT)
		base = place.y + layout_baseline(&html->unit_len_ctx, b->style,
				place.height);
	else
		base = place.y + place.height;
	if (block->mode != 0) {
		html_turn_plotters(&t, block->mode, &clip, ctx);
		html_turn_place(block->mode, x, y, 0, 0, &place);
		ctx = &t.ctx;
		x = place.x;
		y = place.y;
	}
	return ctx->plot->text(ctx, &fstyle, (x + cut->x) * scale,
			(y + base) * scale, cut->sign, cut->sign_length) ==
			NSERROR_OK;
}
