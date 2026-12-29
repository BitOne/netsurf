/*
 * This file is part of NetSurf, http://www.netsurf-browser.org/
 *
 * NetSurf is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; version 2 of the License.
 */

/**
 * \file
 * Alignment of the content of blocks and of absolute boxes.
 *
 * See CSS Box Alignment Module Level 3, 5.1.1 and 6.
 */

#include <dom/dom.h>

#include "utils/errors.h"
#include "utils/utils.h"
#include "netsurf/content.h"
#include "netsurf/plot_style.h"
#include "netsurf/css.h"
#include "css/utils.h"

#include "html/private.h"
#include "html/box.h"
#include "html/layout_place.h"
#include "html/layout_internal.h"
#include "html/layout_turn.h"

/** Whether the content of a control is in the middle of its height. */
static bool is_centred(const struct box *box)
{
	return lh__box_shrinks(box) || (box->gadget != NULL &&
			(box->gadget->type == GADGET_TEXTBOX ||
			box->gadget->type == GADGET_PASSWORD));
}

/* exported function documented in html/layout_place.h */
bool layout_place_is_root(const struct box *box)
{
	return css_computed_align_content(box->style) !=
			CSS_ALIGN_CONTENT_NORMAL || is_centred(box);
}

/* exported function documented in html/layout_place.h */
bool layout_place_is_safe(const struct box *item, const struct box *parent,
		bool justify)
{
	const css_computed_style *style = item->style;
	uint8_t value = justify ? css_computed_justify_self(style) :
			css_computed_align_self(style);
	int property = justify ? CSS_PROP_JUSTIFY_SELF : CSS_PROP_ALIGN_SELF;

	if (value == CSS_ALIGN_SELF_AUTO) {
		style = parent->style;
		property = justify ? CSS_PROP_JUSTIFY_ITEMS :
				CSS_PROP_ALIGN_ITEMS;
	}
	return css_computed_align_overflow(style, property) == CSS_ALIGN_SAFE;
}

/* exported function documented in html/layout_place.h */
void layout_place_shift(struct box *block, int y)
{
	struct box *b;

	if (y == 0)
		return;
	for (b = block->children; b != NULL; b = b->next)
		b->y += y;
	for (b = block->float_children; b != NULL; b = b->next_float)
		b->y += y;
}

/* exported function documented in html/layout_place.h */
void layout_place_content(struct box *block, int used)
{
	int space = block->height - used;
	bool safe = css_computed_align_overflow(block->style,
			CSS_PROP_ALIGN_CONTENT) != CSS_ALIGN_UNSAFE;

	uint8_t place = css_computed_align_content(block->style);

	if (place == CSS_ALIGN_CONTENT_NORMAL && is_centred(block))
		place = CSS_ALIGN_CONTENT_CENTER;
	switch (place) {
	case CSS_ALIGN_CONTENT_SPACE_AROUND:
	case CSS_ALIGN_CONTENT_SPACE_EVENLY:
		safe = true;
		fallthrough;
	case CSS_ALIGN_CONTENT_CENTER:
		space = space >= 0 ? space / 2 : -(-space / 2);
		break;
	case CSS_ALIGN_CONTENT_LAST_BASELINE:
		safe = true;
		break;
	case CSS_ALIGN_CONTENT_FLEX_END:
	case CSS_ALIGN_CONTENT_END:
		break;
	default:
		return;
	}
	if (space > 0 || safe == false)
		layout_place_shift(block, space);
}

/* exported function documented in html/layout_place.h */
enum layout_place layout_place_self(const struct box *box,
		const struct box *holder, bool wide, int *safety)
{
	bool justify = wide != layout_is_across(holder);
	bool last = layout_starts_last(holder->style, wide);

	*safety = css_computed_align_overflow(box->style, justify ?
			CSS_PROP_JUSTIFY_SELF : CSS_PROP_ALIGN_SELF);
	switch (justify ? css_computed_justify_self(box->style) :
			css_computed_align_self(box->style)) {
	case CSS_ALIGN_SELF_STRETCH:
		return LAYOUT_PLACE_STRETCH;
	case CSS_ALIGN_SELF_CENTER:
		return LAYOUT_PLACE_CENTER;
	case CSS_ALIGN_SELF_START:
	case CSS_ALIGN_SELF_FLEX_START:
	case CSS_ALIGN_SELF_BASELINE:
		break;
	case CSS_ALIGN_SELF_END:
	case CSS_ALIGN_SELF_FLEX_END:
	case CSS_ALIGN_SELF_LAST_BASELINE:
		last = !last;
		break;
	case CSS_ALIGN_SELF_SELF_START:
		last = layout_starts_last(box->style, wide);
		break;
	case CSS_ALIGN_SELF_SELF_END:
		last = !layout_starts_last(box->style, wide);
		break;
	case CSS_ALIGN_SELF_LEFT:
		last = wide ? false : last;
		break;
	case CSS_ALIGN_SELF_RIGHT:
		last = wide ? true : last;
		break;
	default:
		return LAYOUT_PLACE_NORMAL;
	}
	return last ? LAYOUT_PLACE_END : LAYOUT_PLACE_START;
}

/* exported function documented in html/layout_place.h */
int layout_place_between(enum layout_place place, int safety, int before,
		int after, int size, int whole, bool last)
{
	int space = whole - before - after - size;
	int low = min(before, 0), high = max(whole, whole - after);
	int at = before;

	if (safety != CSS_ALIGN_SAFE || space >= 0)
		at += place == LAYOUT_PLACE_CENTER ? space / 2 :
				place == LAYOUT_PLACE_END ? space : 0;
	if (safety == CSS_ALIGN_UNSAFE || space >= 0)
		return at;
	return last ? min(max(at, low), high - size) :
			max(min(at, high - size), low);
}
