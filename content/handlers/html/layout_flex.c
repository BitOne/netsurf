/*
 * Copyright 2022 Michael Drake <tlsa@netsurf-browser.org>
 *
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
 * HTML layout implementation: display: flex.
 *
 * Layout is carried out in two stages:
 *
 * 1. + calculation of minimum / maximum box widths, and
 *    + determination of whether block level boxes will have >zero height
 *
 * 2. + layout (position and dimensions)
 *
 * In most cases the functions for the two stages are a corresponding pair
 * layout_minmax_X() and layout_X().
 */

#include <math.h>
#include <string.h>

#include "utils/log.h"
#include "utils/talloc.h"
#include "utils/utils.h"
#include "netsurf/content.h"

#include "html/box.h"
#include "html/html.h"
#include "html/private.h"
#include "html/box_inspect.h"
#include "html/layout_align.h"
#include "html/layout_baseline.h"
#include "html/layout_contain.h"
#include "html/layout_place.h"
#include "html/layout_internal.h"
#include "html/layout_turn.h"

/**
 * Flex item data
 */
struct flex_item_data {
	enum css_flex_basis_e basis;
	css_fixed basis_length;
	css_unit basis_unit;
	struct box *box;
	bool picture; /**< the content has a shape of its own */
	bool by_content; /**< the height came from the content at first */
	int wanted_size; /**< size to place the descendants for, or -1 */

	css_fixed shrink;
	css_fixed grow;
	int32_t order;
	int baseline; /**< from the outer top edge, or INT_MIN if not used */
	bool at_end; /**< its baseline is that of items at the end */

	int min_main;
	int max_main;
	int min_cross;
	int max_cross;

	int target_main_size;
	int base_size;
	int main_size;
	size_t line;

	bool freeze;
	bool min_violation;
	bool max_violation;
};

/**
 * Flex line data
 */
struct flex_line_data {
	int main_size;
	int cross_size;

	int used_main_size;
	int main_auto_margin_count;
	int in_flow; /**< number of items that are not absolute */
	int baseline[2]; /**< largest distance above the baseline of an item,
			  * for items at the start and those at the end */
	int below[2]; /**< largest distance below it */

	int pos;

	size_t first;
	size_t count;
	size_t frozen;
};

/**
 * Flex layout context
 */
struct flex_ctx {
	html_content *content;
	const struct box *flex;
	const css_unit_ctx *unit_len_ctx;

	int main_size;
	int cross_size;

	int available_main;
	int available_cross;
	int gap_main; /**< space between items */
	int gap_cross; /**< space between lines */

	bool horizontal;
	bool definite_main; /**< the height of a column is known */
	bool main_limited; /**< max-height ends the lines of a column */
	bool main_reversed;
	bool cross_reversed; /**< lines are placed from the right or bottom */
	bool cross_rtl; /**< the cross axis starts at the right */
	enum css_flex_wrap_e wrap;

	struct flex_items {
		size_t count;
		struct flex_item_data *data;
	} item;

	struct flex_lines {
		size_t count;
		size_t alloc;
		struct flex_line_data *data;
	} line;
};

/**
 * Destroy a flex layout context
 *
 * \param[in] ctx  Flex layout context
 */
static void layout_flex_ctx__destroy(struct flex_ctx *ctx)
{
	if (ctx != NULL) {
		free(ctx->item.data);
		free(ctx->line.data);
		free(ctx);
	}
}

/**
 * Create a flex layout context
 *
 * \param[in] content  HTML content containing flex box
 * \param[in] flex     Box to create layout context for
 * \return flex layout context or NULL on error
 */
static struct flex_ctx *layout_flex_ctx__create(
		html_content *content,
		const struct box *flex)
{
	struct flex_ctx *ctx;

	ctx = calloc(1, sizeof(*ctx));
	if (ctx == NULL) {
		return NULL;
	}
	ctx->line.alloc = 1;

	ctx->item.count = box_count_children(flex);
	ctx->item.data = calloc(ctx->item.count, sizeof(*ctx->item.data));
	if (ctx->item.data == NULL) {
		layout_flex_ctx__destroy(ctx);
		return NULL;
	}

	ctx->line.alloc = 1;
	ctx->line.data = calloc(ctx->line.alloc, sizeof(*ctx->line.data));
	if (ctx->line.data == NULL) {
		layout_flex_ctx__destroy(ctx);
		return NULL;
	}

	ctx->flex = flex;
	ctx->content = content;
	ctx->unit_len_ctx = &content->unit_len_ctx;

	ctx->wrap = css_computed_flex_wrap(flex->style);
	ctx->horizontal = lh__flex_main_is_horizontal(flex);
	ctx->main_reversed = lh__flex_direction_reversed(flex);
	if (css_computed_direction(flex->style) == CSS_DIRECTION_RTL) {
		ctx->cross_rtl = !ctx->horizontal;
		ctx->main_reversed ^= ctx->horizontal;
	}
	ctx->cross_reversed = ctx->cross_rtl !=
			(ctx->wrap == CSS_FLEX_WRAP_WRAP_REVERSE);

	return ctx;
}

/**
 * Find box side representing the start of flex container in main direction.
 *
 * \param[in] ctx   Flex layout context.
 * \return the start side.
 */
static enum box_side layout_flex__main_start_side(
		const struct flex_ctx *ctx)
{
	if (ctx->horizontal) {
		return (ctx->main_reversed) ? RIGHT : LEFT;
	} else {
		return (ctx->main_reversed) ? BOTTOM : TOP;
	}
}

/**
 * Find box side representing the end of flex container in main direction.
 *
 * \param[in] ctx   Flex layout context.
 * \return the end side.
 */
static enum box_side layout_flex__main_end_side(
		const struct flex_ctx *ctx)
{
	if (ctx->horizontal) {
		return (ctx->main_reversed) ? LEFT : RIGHT;
	} else {
		return (ctx->main_reversed) ? TOP : BOTTOM;
	}
}

/**
 * Perform layout on a flex or grid item
 *
 * \param[in] content          Content of the box
 * \param[in] b                Item to lay out
 * \param[in] available_width  Available width for item in pixels
 * \return true on success false on failure
 */
static bool layout_item_now(html_content *content, struct box *b,
		int available_width)
{
	bool success;

	switch (b->type) {
	case BOX_BLOCK:
		success = layout_block_context(b, -1, content);
		break;
	case BOX_TABLE:
		b->float_container = b->parent;
		success = layout_table(b, available_width, content);
		b->float_container = NULL;
		break;
	case BOX_FLEX:
		b->float_container = b->parent;
		success = layout_flex(b, available_width, content);
		b->float_container = NULL;
		break;
	default:
		assert(0 && "Bad flex item back type");
		success = false;
		break;
	}

	if (!success) {
		NSLOG(flex, ERROR, "box %p: layout failed", b);
	}

	return success;
}

/* exported function documented in html/layout_internal.h */
bool layout_item(html_content *content, struct box *b, int available_width,
		int *wanted)
{
	struct known_layouts *known = layout_get_known(content, b);
	struct layout_key key;

	if (known == NULL) {
		return false;
	}
	layout_ratio_height(b);
	layout_get_key(b, available_width, -1, &key);
	*wanted = layout_find_known(known, b, &key);
	if (*wanted >= 0) {
		return true;
	}
	if (!layout_item_now(content, b, available_width)) {
		return false;
	}
	*wanted = layout_add_known(known, b, &key);

	return true;
}

/* exported function documented in html/layout_internal.h */
bool layout_item_place(html_content *content, struct box *b, int wanted)
{
	struct known_layouts *known = b->known;
	int width = b->width;
	int height = b->height;
	box_flags sizes = SIZE_KNOWN | WIDTH_KNOWN | RATIO_HEIGHT;
	box_flags flags = b->flags;

	if (wanted < 0) {
		return true;
	}
	if (known->current == wanted || layout_place_later(b, wanted)) {
		known->wanted = wanted;
		return true;
	}
	b->flags = (flags & ~sizes) | known->size[wanted].key.size_known;
	b->width = known->size[wanted].key.width;
	b->height = known->size[wanted].key.height;
	memcpy(b->padding, known->size[wanted].key.padding,
			sizeof(b->padding));
	if (!layout_item_now(content, b,
			known->size[wanted].key.available_width)) {
		return false;
	}
	known->current = wanted;
	known->wanted = -1;
	known->fresh = true;
	b->flags = (b->flags & ~sizes) | (flags & sizes);
	b->width = width;
	b->height = height;

	return true;
}

/**
 * Find the size of a flex item, and lay it out if this size is new.
 *
 * \param[in] ctx              Flex layout context
 * \param[in] item             Item to lay out
 * \param[in] available_width  Available width for the item in pixels
 * \return true on success, false on memory exhaustion
 */
static bool layout_flex_item(
		const struct flex_ctx *ctx,
		struct flex_item_data *item,
		int available_width)
{
	return layout_item(ctx->content, item->box, available_width,
			&item->wanted_size);
}

/** Whether min-height is a keyword that asks for the height of the content. */
static bool layout_flex__min_is_keyword(const struct flex_ctx *ctx,
		const struct box *b)
{
	css_fixed value = 0;
	css_unit unit = CSS_UNIT_PX;
	uint8_t type = ns_computed_min_height(b->style, &value, &unit);

	return !ctx->horizontal && type >= CSS_MIN_HEIGHT_MIN_CONTENT &&
			type != CSS_MIN_HEIGHT_STRETCH;
}

/**
 * Whether the content of an item gives its smallest main size.
 *
 * \param[in] ctx  Flex layout context
 * \param[in] b    Item
 */
static bool layout_flex__min_is_content(const struct flex_ctx *ctx,
		const struct box *b)
{
	return (css_computed_min_is_auto(b->style, !ctx->horizontal) &&
			(ctx->horizontal ?
			lh__overflow_x(b->style) :
			lh__overflow_y(b->style)) ==
			CSS_OVERFLOW_VISIBLE) ||
			layout_flex__min_is_keyword(ctx, b);
}

/**
 * Clamp an outer main size of an item to its limits.
 *
 * \param[in] ctx   Flex layout context
 * \param[in] item  Item, with limits for its content
 * \param[in] size  Outer size
 */
static int layout_flex__clamp_main(const struct flex_ctx *ctx,
		const struct flex_item_data *item, int size)
{
	int delta = lh__delta_outer_main(ctx->flex, item->box);

	if (item->max_main >= 0 && size > item->max_main + delta) {
		size = item->max_main + delta;
	}

	return max(size, max(item->min_main, 0) + delta);
}

/**
 * Find the smallest height that the content of an item allows.
 *
 * \param[in] ctx        Flex layout context
 * \param[in] item       Item to look at
 * \param[in] specified  Height from the style, or AUTO
 * \return true on success false on failure
 */
static bool layout_flex__min_height(const struct flex_ctx *ctx,
		struct flex_item_data *item, int specified)
{
	struct box *b = item->box;
	int height = b->height;
	int wanted = item->wanted_size;
	int least;
	bool success;

	b->height = b->type == BOX_TABLE ? 0 : AUTO;
	if (b->type != BOX_BLOCK) {
		b->flags |= SIZE_KNOWN;
	}
	success = layout_flex_item(ctx, item, b->width);
	b->flags &= ~SIZE_KNOWN;
	if (!success) {
		return false;
	}
	least = b->height;
	b->height = height;
	item->wanted_size = wanted;
	if (b->type != BOX_BLOCK)
		b->flags &= ~SIZE_KNOWN;
	if (layout_flex__min_is_keyword(ctx, b)) {
		item->min_main = max(item->min_main, least);
		return true;
	}
	if (specified != AUTO) {
		least = min(least, specified);
	}
	if (item->max_main >= 0) {
		least = min(least, item->max_main);
	}
	item->min_main = max(item->min_main, least);
	return true;
}

/**
 * Get the main size of the content of an item in a row from a width that
 * layout_minmax_block() found, where percentages count as nothing.
 */
static int layout_flex__content_main(const struct flex_ctx *ctx,
		const struct box *b, int width)
{
	int fixed = 0;
	float frac = 0;

	calculate_mbp_width(ctx->unit_len_ctx, b->style, LEFT,
			true, true, true, &fixed, &frac);
	calculate_mbp_width(ctx->unit_len_ctx, b->style, RIGHT,
			true, true, true, &fixed, &frac);
	return width - max(fixed, 0) - layout_bar(b, RIGHT) -
			layout_bar(b, LEFT);
}

/**
 * Whether an item gets the cross size of its line.
 */
static bool layout_flex__stretches(const struct flex_ctx *ctx,
		const struct box *b)
{
	enum css_align_self_e align = lh__box_align_self(ctx->flex, b);

	return (align == CSS_ALIGN_SELF_STRETCH ||
			align == CSS_ALIGN_SELF_NORMAL ||
			lh__box_stretches_cross(ctx->horizontal, b)) &&
			b->margin[ctx->horizontal ? TOP : LEFT] != AUTO &&
			b->margin[ctx->horizontal ? BOTTOM : RIGHT] != AUTO;
}

/**
 * Find the size of a picture across the line if the picture has no say in it.
 *
 * \param[in] ctx   Flex layout context
 * \param[in] item  Item with a picture
 * \return size of the content, or AUTO
 */
static int layout_flex__picture_cross(const struct flex_ctx *ctx,
		const struct flex_item_data *item)
{
	const struct box *b = item->box;
	int size = ctx->horizontal ? b->height : b->width;

	if (!lh__box_size_cross_is_auto(ctx->horizontal, b)) {
		if (size == AUTO) {
			return AUTO;
		}
	} else if (ctx->wrap == CSS_FLEX_WRAP_NOWRAP &&
			ctx->available_cross != AUTO &&
			layout_flex__stretches(ctx, b)) {
		size = ctx->available_cross -
				lh__delta_outer_cross(ctx->flex, b);
	} else {
		return AUTO;
	}
	if (item->max_cross >= 0) {
		size = min(size, item->max_cross);
	}
	return max(size, max(item->min_cross, 0));
}

/**
 * Find a size of a picture from its shape.
 *
 * \param[in] ctx     Flex layout context
 * \param[in] item    Item with a picture
 * \param[in] main    Whether to find the main size, and not the cross size
 * \param[in] other   Size on the other axis, or AUTO
 * \return size of the content
 */
static int layout_flex__picture_size(const struct flex_ctx *ctx,
		const struct flex_item_data *item, bool main, int other)
{
	bool wide = ctx->horizontal == main;
	int width = wide ? AUTO : other;
	int height = wide ? other : AUTO;
	int least = main ? item->min_cross : item->min_main;
	int most = main ? item->max_cross : item->max_main;

	if (other != AUTO) {
		least = INT_MIN;
		most = INT_MAX;
	}
	layout_get_object_dimensions(ctx->unit_len_ctx, item->box,
			&width, &height,
			wide ? INT_MIN : least, wide ? INT_MAX : most,
			wide ? least : INT_MIN, wide ? most : INT_MAX);
	return wide ? width : height;
}

/**
 * Find the width of an item from aspect-ratio and the height of its line.
 *
 * \param[in] ctx   Flex layout context of a row
 * \param[in] item  Item with any content
 * \return width of the content, or AUTO
 */
static int layout_flex__ratio_main(const struct flex_ctx *ctx,
		const struct flex_item_data *item)
{
	int cross;

	if (css_computed_aspect_ratio(item->box->style) == NULL) {
		return AUTO;
	}
	cross = layout_flex__picture_cross(ctx, item);

	return cross == AUTO ? AUTO :
			layout_ratio_size(item->box, true, cross);
}

/** Keep the width of a content in the limits of the height, if it has them. */
static int layout_flex__limit_ratio(const struct flex_item_data *item,
		int width)
{
	int least = 0, most = -1;

	if (css_computed_aspect_ratio(item->box->style) == NULL)
		return width;
	layout_ratio_limits(item->box, item->min_cross, item->max_cross,
			&least, &most);
	if (most >= 0)
		width = min(width, most);
	return max(width, least);
}

/** Get the outer width of the content that a flex-basis keyword asks for. */
static int layout_flex__basis_width(
		const struct flex_ctx *ctx,
		const struct flex_item_data *item)
{
	const struct box *b = item->box;

	if (item->basis == CSS_FLEX_BASIS_MIN_CONTENT) {
		return b->min_width;
	}
	if (item->basis == CSS_FLEX_BASIS_FIT_CONTENT &&
	    ctx->available_main != AUTO) {
		return min(b->max_width, max(b->min_width,
				ctx->available_main));
	}

	return b->max_width;
}

/**
 * Calculate an item's base and target main sizes.
 *
 * \param[in] ctx              Flex layout context
 * \param[in] item             Item to get sizes of
 * \param[in] available_width  Available width in pixels
 * \return true on success false on failure
 */
static inline bool layout_flex__base_and_main_sizes(
		const struct flex_ctx *ctx,
		struct flex_item_data *item,
		int available_width)
{
	struct box *b = item->box;
	int content_min_width = b->min_width;
	int content_min_main = b->type == BOX_TABLE ? b->natural[0] :
			layout_flex__content_main(ctx, b, b->min_width);
	int content_max_width = b->max_width;
	bool success;
	int delta_outer_main = lh__delta_outer_main(ctx->flex, b);
	int specified = ctx->horizontal ? b->width : b->height;
	int inside, least;

	item->base_size = AUTO;
	if (item->basis == CSS_FLEX_BASIS_SET) {
		if (!css_unit_has_percent(item->basis_length,
				item->basis_unit)) {
			item->base_size = FIXTOINT(css_unit_len2device_px(
					b->style, ctx->unit_len_ctx,
					item->basis_length,
					item->basis_unit));
		} else if (ctx->available_main != AUTO) {
			item->base_size = lh__percent(b->style,
					ctx->unit_len_ctx, item->basis_length,
					item->basis_unit, ctx->available_main);
		}
		if (item->base_size != AUTO &&
		    css_computed_box_sizing(b->style) ==
				CSS_BOX_SIZING_BORDER_BOX) {
			inside = ctx->horizontal ?
					b->padding[LEFT] + b->padding[RIGHT] +
					b->border[LEFT].width +
					b->border[RIGHT].width :
					b->padding[TOP] + b->padding[BOTTOM] +
					b->border[TOP].width +
					b->border[BOTTOM].width;
			item->base_size = max(item->base_size - inside, 0);
		}
	} else if (item->basis == CSS_FLEX_BASIS_AUTO) {
		item->base_size = specified;
	}

	if (item->picture) {
		inside = layout_flex__picture_size(ctx, item, true,
				layout_flex__picture_cross(ctx, item));
		if (item->base_size == AUTO) {
			item->base_size = inside;
		}
		if (layout_flex__min_is_keyword(ctx, b)) {
			item->min_main = max(item->min_main, inside);
		} else if (css_computed_min_is_auto(b->style,
				!ctx->horizontal)) {
			least = specified != AUTO ? min(inside, specified) :
					inside;
			if (item->max_main >= 0) {
				least = min(least, item->max_main);
			}
			item->min_main = max(item->min_main, least);
		}
		goto found;
	}

	if (ctx->horizontal == false) {
		if (b->width == AUTO) {
			b->width = min(max(content_min_width, available_width),
					content_max_width);
			if (b->type != BOX_TABLE && css_computed_flex_wrap(
					ctx->flex->style) ==
					CSS_FLEX_WRAP_NOWRAP &&
					layout_flex__stretches(ctx, b))
				b->width = available_width;
			b->width -= lh__delta_outer_width(b);
			if (item->max_cross >= 0) {
				b->width = min(b->width, item->max_cross);
			}
			b->width = max(b->width, item->min_cross);
		}
		if (b->type == BOX_TABLE && !lh__box_is_absolute(b)) {
			b->flags |= WIDTH_KNOWN;
		}

		item->by_content = item->base_size == AUTO ||
				b->height == AUTO;
		if (item->base_size == AUTO) {
			b->height = AUTO;
			if (specified != AUTO && b->type != BOX_BLOCK) {
				b->flags |= SIZE_KNOWN;
			}
		}
		success = layout_flex_item(ctx, item, b->width);
		b->flags &= ~SIZE_KNOWN;
		if (!success) {
			return false;
		}
	}

	if (item->base_size == AUTO) {
		if (ctx->horizontal == false) {
			item->base_size = b->height;
		} else {
			item->base_size = layout_flex__ratio_main(ctx, item);
			if (item->base_size == AUTO)
				item->base_size = layout_flex__limit_ratio(
						item, layout_flex__content_main(
						ctx, b, layout_flex__basis_width(
						ctx, item)));
		}
	}

	if (ctx->horizontal == false && ((item->basis == CSS_FLEX_BASIS_SET &&
	    item->base_size < b->height) ||
	    layout_flex__min_is_keyword(ctx, b)) &&
	    layout_flex__min_is_content(ctx, b) &&
	    !layout_flex__min_height(ctx, item, specified)) {
		return false;
	}

	if (ctx->horizontal && b->type == BOX_TABLE) {
		item->min_main = max(item->min_main, b->natural[0]);
	} else if (ctx->horizontal && layout_flex__min_is_content(ctx, b)) {
		least = max(layout_flex__limit_ratio(item,
				content_min_main),
				layout_flex__ratio_main(ctx, item));
		if (specified != AUTO) {
			least = min(least, specified);
		}
		if (item->max_main >= 0) {
			least = min(least, item->max_main);
		}
		item->min_main = max(item->min_main, least);
	}

found:
	item->base_size += delta_outer_main;
	item->main_size = layout_flex__clamp_main(ctx, item, item->base_size);
	item->target_main_size = item->main_size;

	NSLOG(flex, DEEPDEBUG, "flex-item box: %p: base_size: %i, main_size %i",
			b, item->base_size, item->main_size);

	return true;
}

/**
 * Find the smallest heights of the items of a line that is too high.
 *
 * \param[in] ctx   Flex layout context
 * \param[in] line  Line to look at
 * \return true on success false on failure
 */
static bool layout_flex__find_min_heights(struct flex_ctx *ctx,
		struct flex_line_data *line)
{
	for (size_t i = line->first; i < line->first + line->count; i++) {
		struct flex_item_data *item = &ctx->item.data[i];
		struct box *b = item->box;

		if (item->picture ||
		    (item->shrink == 0 && item->basis == CSS_FLEX_BASIS_AUTO) ||
		    lh__box_is_absolute(b) ||
		    !layout_flex__min_is_content(ctx, b)) {
			continue;
		}
		if (!layout_flex__min_height(ctx, item,
				lh__box_size_cross_is_auto(true, b) ?
				AUTO : b->height)) {
			return false;
		}
		item->main_size = layout_flex__clamp_main(ctx, item,
				item->base_size);
	}

	return true;
}

/** Whether the content of an item of a column without a height sizes it. */
static bool layout_flex__is_free(const struct flex_item_data *item)
{
	const struct box *b = item->box;

	if (b->height == AUTO && css_computed_aspect_ratio(b->style) != NULL) {
		return false;
	}
	if (item->basis == CSS_FLEX_BASIS_AUTO) {
		return b->height == AUTO;
	}
	return item->basis != CSS_FLEX_BASIS_SET || css_unit_has_percent(
			item->basis_length, item->basis_unit);
}

/**
 * Fill out all item's data in a flex container.
 *
 * \param[in] ctx              Flex layout context
 * \param[in] flex             Flex box
 * \param[in] available_width  Available width in pixels
 */
static void layout_flex_ctx__populate_item_data(
		const struct flex_ctx *ctx,
		const struct box *flex,
		int available_width)
{
	size_t i = 0;
	bool horizontal = ctx->horizontal;

	for (struct box *b = flex->children; b != NULL; b = b->next) {
		struct flex_item_data *item = &ctx->item.data[i++];

		b->float_container = b->parent;
		layout_find_dimensions(ctx->unit_len_ctx, available_width, -1,
				b, b->style, &b->width, &b->height,
				horizontal ? &item->max_main : &item->max_cross,
				horizontal ? &item->min_main : &item->min_cross,
				horizontal ? &item->max_cross : &item->max_main,
				horizontal ? &item->min_cross : &item->min_main,
				b->margin, b->padding, b->border);
		b->float_container = NULL;
		if (!lh__box_is_absolute(b)) {
			layout_take_bars(b, &b->width, &b->height,
				horizontal ? &item->max_main : &item->max_cross,
				horizontal ? &item->min_main : &item->min_cross,
				horizontal ? &item->max_cross : &item->max_main,
				horizontal ? &item->min_cross :
				&item->min_main);
		}
		if (!lh__box_is_absolute(b) &&
		    lh__box_stretches_cross(horizontal, b)) {
			*lh__box_size_cross_ptr(horizontal, b) = AUTO;
		}

		NSLOG(flex, DEEPDEBUG, "flex-item box: %p: width: %i",
				b, b->width);

		item->box = b;
		item->picture = !lh__box_is_absolute(b) &&
				(layout_has_picture(b) || ((b->flags &
				REPLACE_DIM) != 0 && b->object != NULL &&
				content_get_type(b->object) != CONTENT_HTML));
		item->wanted_size = -1;
		item->baseline = INT_MIN;
		b->flags &= ~(SIZE_KNOWN | WIDTH_KNOWN | RATIO_HEIGHT);
		b->height_free = false;
		if (css_computed_order(b->style, &item->order) !=
				CSS_ORDER_SET) {
			item->order = 0;
		}
		item->basis = css_computed_flex_basis(b->style,
				&item->basis_length, &item->basis_unit);

		css_computed_flex_shrink(b->style, &item->shrink);
		css_computed_flex_grow(b->style, &item->grow);
		if (!horizontal && b->width != AUTO && !item->picture &&
		    !lh__box_is_absolute(b)) {
			if (item->max_cross >= 0) {
				b->width = min(b->width, item->max_cross);
			}
			b->width = max(b->width, item->min_cross);
		}
		if (!horizontal && ctx->available_main == AUTO &&
		    !lh__box_is_absolute(b)) {
			b->height_free = layout_flex__is_free(item);
		} else if (horizontal && b->height != AUTO &&
			   !item->picture && !lh__box_is_absolute(b)) {
			if (item->max_cross >= 0) {
				b->height = min(b->height, item->max_cross);
			}
			b->height = max(b->height, item->min_cross);
		}

		layout_flex__base_and_main_sizes(ctx, item, available_width);
	}

	for (i = 1; i < ctx->item.count; i++) {
		struct flex_item_data item = ctx->item.data[i];
		size_t to = i;

		while (to > 0 && ctx->item.data[to - 1].order > item.order) {
			ctx->item.data[to] = ctx->item.data[to - 1];
			to--;
		}
		ctx->item.data[to] = item;
	}
}

/**
 * Ensure context's lines array has a free space
 *
 * \param[in] ctx  Flex layout context
 * \return true on success false on out of memory
 */
static bool layout_flex_ctx__ensure_line(struct flex_ctx *ctx)
{
	struct flex_line_data *temp;
	size_t line_alloc = ctx->line.alloc * 2;

	if (ctx->line.alloc > ctx->line.count) {
		return true;
	}

	temp = realloc(ctx->line.data, sizeof(*ctx->line.data) * line_alloc);
	if (temp == NULL) {
		return false;
	}
	ctx->line.data = temp;

	memset(ctx->line.data + ctx->line.alloc, 0,
	       sizeof(*ctx->line.data) * (line_alloc - ctx->line.alloc));
	ctx->line.alloc = line_alloc;

	return true;
}

/**
 * Assigns flex items to the line and returns the line
 *
 * \param[in] ctx         Flex layout context
 * \param[in] item_index  Index to first item to assign to this line
 * \return Pointer to the new line, or NULL on error.
 */
static struct flex_line_data *layout_flex__build_line(struct flex_ctx *ctx,
		size_t item_index)
{
	enum box_side start_side = layout_flex__main_start_side(ctx);
	enum box_side end_side = layout_flex__main_end_side(ctx);
	struct flex_line_data *line;
	int used_main = 0;

	if (!layout_flex_ctx__ensure_line(ctx)) {
		return NULL;
	}

	line = &ctx->line.data[ctx->line.count];
	line->first = item_index;

	NSLOG(flex, DEEPDEBUG, "flex container %p: available main: %i",
			ctx->flex, ctx->available_main);

	while (item_index < ctx->item.count) {
		struct flex_item_data *item = &ctx->item.data[item_index];
		struct box *b = item->box;
		int pos_main;

		pos_main = item->main_size +
				(line->in_flow > 0 ? ctx->gap_main : 0);

		if (ctx->wrap == CSS_FLEX_WRAP_NOWRAP ||
		    pos_main + used_main <= ctx->available_main ||
		    lh__box_is_absolute(item->box) ||
		    ctx->available_main == AUTO ||
		    line->count == 0 ||
		    pos_main == 0) {
			if (lh__box_is_absolute(item->box) == false) {
				line->main_size += pos_main;
				line->in_flow++;
				used_main += pos_main;

				if (b->margin[start_side] == AUTO) {
					line->main_auto_margin_count++;
				}
				if (b->margin[end_side] == AUTO) {
					line->main_auto_margin_count++;
				}
			}
			item->line = ctx->line.count;
			line->count++;
			item_index++;
		} else {
			break;
		}
	}

	if (line->count > 0) {
		ctx->line.count++;
	} else {
		NSLOG(layout, ERROR, "Failed to fit any flex items");
	}

	return line;
}

/**
 * Freeze an item on a line
 *
 * \param[in] line  Line to containing item
 * \param[in] item  Item to freeze
 */
static inline void layout_flex__item_freeze(
		struct flex_line_data *line,
		struct flex_item_data *item)
{
	item->freeze = true;
	line->frozen++;

	if (!lh__box_is_absolute(item->box)){
		line->used_main_size += item->target_main_size;
	}

	NSLOG(flex, DEEPDEBUG, "flex-item box: %p: "
			"Frozen at target_main_size: %i",
			item->box, item->target_main_size);
}

/**
 * Calculate remaining free space and unfrozen item factor sum
 *
 * \param[in]  ctx                  Flex layout context
 * \param[in]  line                 Line to calculate free space on
 * \param[out] unfrozen_factor_sum  Returns sum of unfrozen item's flex factors
 * \param[in]  initial_free_main    Initial free space in main direction
 * \param[in]  available_main       Available space in main direction
 * \param[in]  grow                 Whether to grow or shrink
 * return remaining free space on line
 */
static inline int layout_flex__remaining_free_main(
		struct flex_ctx *ctx,
		struct flex_line_data *line,
		css_fixed *unfrozen_factor_sum,
		int initial_free_main,
		int available_main,
		bool grow)
{
	int remaining_free_main = available_main;
	size_t item_count = line->first + line->count;

	*unfrozen_factor_sum = 0;
	if (line->in_flow > 1) {
		remaining_free_main -= (line->in_flow - 1) * ctx->gap_main;
	}

	for (size_t i = line->first; i < item_count; i++) {
		struct flex_item_data *item = &ctx->item.data[i];

		if (lh__box_is_absolute(item->box)) {
			continue;
		} else if (item->freeze) {
			remaining_free_main -= item->target_main_size;
		} else {
			remaining_free_main -= item->base_size;

			*unfrozen_factor_sum += grow ?
					item->grow : item->shrink;
		}
	}

	if (*unfrozen_factor_sum < F_1) {
		int free_space = lround(initial_free_main *
				(double) FIXTOFLT(*unfrozen_factor_sum));

		if (abs(free_space) < abs(remaining_free_main)) {
			remaining_free_main = free_space;
		}
	}

	NSLOG(flex, DEEPDEBUG, "Remaining free space: %i",
			remaining_free_main);

	return remaining_free_main;
}

/**
 * Clamp flex item target main size and get min/max violations
 *
 * \param[in] ctx   Flex layout context
 * \param[in] line  Line to align items on
 * return total violation in pixels
 */
static inline int layout_flex__get_min_max_violations(
		struct flex_ctx *ctx,
		struct flex_line_data *line)
{

	int total_violation = 0;
	size_t item_count = line->first + line->count;

	for (size_t i = line->first; i < item_count; i++) {
		struct flex_item_data *item = &ctx->item.data[i];
		int target_main_size = item->target_main_size;

		NSLOG(flex, DEEPDEBUG, "item %p: target_main_size: %i",
					item->box, target_main_size);

		if (item->freeze) {
			continue;
		}

		target_main_size = layout_flex__clamp_main(ctx, item,
				target_main_size);
		item->min_violation = target_main_size >
				item->target_main_size;
		item->max_violation = target_main_size <
				item->target_main_size;

		total_violation += target_main_size - item->target_main_size;
		item->target_main_size = target_main_size;
	}

	NSLOG(flex, DEEPDEBUG, "Total violation: %i", total_violation);

	return total_violation;
}

/** Get the base size of an item without margins, borders and padding. */
static int layout_flex__inner_base(const struct flex_ctx *ctx,
		const struct flex_item_data *item)
{
	return max(item->base_size - lh__delta_outer_main(ctx->flex,
			item->box), 0);
}

/**
 * Distribute remaining free space proportional to the flex factors.
 *
 * Remaining free space may be negative.
 *
 * \param[in] ctx                  Flex layout context
 * \param[in] line                 Line to distribute free space on
 * \param[in] remaining_free_main  Remaining free space in main direction
 * \param[in] grow                 Whether to grow or shrink
 */
static inline void layout_flex__distribute_free_main(
		struct flex_ctx *ctx,
		struct flex_line_data *line,
		int remaining_free_main,
		bool grow)
{
	size_t item_count = line->first + line->count;
	double sum = 0, seen = 0;
	int given = 0, now;

	for (size_t i = line->first; i < item_count; i++) {
		struct flex_item_data *item = &ctx->item.data[i];

		if (!item->freeze) {
			sum += grow ? item->grow : (double)item->shrink *
					layout_flex__inner_base(ctx, item);
		}
	}
	for (size_t i = line->first; i < item_count; i++) {
		struct flex_item_data *item = &ctx->item.data[i];

		if (item->freeze) {
			continue;
		}
		if (sum == 0) {
			item->target_main_size = item->main_size;
			layout_flex__item_freeze(line, item);
			continue;
		}
		seen += grow ? item->grow : (double)item->shrink *
				layout_flex__inner_base(ctx, item);
		now = (int)floor(remaining_free_main * (seen / sum) + 0.5);
		item->target_main_size = item->base_size + now - given;
		given = now;
	}
}

/**
 * Resolve flexible item lengths along a line.
 *
 * See 9.7 of Tests CSS Flexible Box Layout Module Level 1.
 *
 * \param[in] ctx   Flex layout context
 * \param[in] line  Line to resolve
 * \return true on success, false on failure.
 */
static bool layout_flex__resolve_line(
		struct flex_ctx *ctx,
		struct flex_line_data *line)
{
	size_t item_count = line->first + line->count;
	int available_main = ctx->available_main;
	int initial_free_main;
	bool grow;

	if (available_main == AUTO) {
		available_main = line->main_size;
	}

	grow = (line->main_size <= available_main);
	initial_free_main = available_main;
	if (line->in_flow > 1) {
		initial_free_main -= (line->in_flow - 1) * ctx->gap_main;
		line->used_main_size = (line->in_flow - 1) * ctx->gap_main;
	}
	if (!grow && !ctx->horizontal &&
	    !layout_flex__find_min_heights(ctx, line)) {
		return false;
	}

	NSLOG(flex, DEEPDEBUG, "box %p: line %zu: first: %zu, count: %zu",
			ctx->flex, line - ctx->line.data,
			line->first, line->count);
	NSLOG(flex, DEEPDEBUG, "Line main_size: %i, available_main: %i",
			line->main_size, available_main);

	for (size_t i = line->first; i < item_count; i++) {
		struct flex_item_data *item = &ctx->item.data[i];

		/* 3. Size inflexible items */
		if (lh__box_is_absolute(item->box)) {
			item->target_main_size = item->main_size;
			layout_flex__item_freeze(line, item);
			continue;
		} else if (grow) {
			if (item->grow == 0 ||
			    item->base_size > item->main_size) {
				item->target_main_size = item->main_size;
				layout_flex__item_freeze(line, item);
			}
		} else {
			if (item->shrink == 0 ||
			    item->base_size < item->main_size) {
				item->target_main_size = item->main_size;
				layout_flex__item_freeze(line, item);
			}
		}

		/* 4. Calculate initial free space */
		if (item->freeze) {
			initial_free_main -= item->target_main_size;
		} else {
			initial_free_main -= item->base_size;
		}
	}

	/* 5. Loop */
	while (line->frozen < line->count) {
		css_fixed unfrozen_factor_sum;
		int remaining_free_main;
		int total_violation;

		NSLOG(flex, DEEPDEBUG, "flex-container: %p: Resolver pass",
				ctx->flex);

		/* b */
		remaining_free_main = layout_flex__remaining_free_main(ctx,
				line, &unfrozen_factor_sum, initial_free_main,
				available_main, grow);

		/* c */
		if (remaining_free_main != 0) {
			layout_flex__distribute_free_main(ctx,
					line, remaining_free_main, grow);
		}

		/* d */
		total_violation = layout_flex__get_min_max_violations(
				ctx, line);

		/* e */
		for (size_t i = line->first; i < item_count; i++) {
			struct flex_item_data *item = &ctx->item.data[i];

			if (item->freeze) {
				continue;
			}

			if (total_violation == 0 ||
			    (total_violation > 0 && item->min_violation) ||
			    (total_violation < 0 && item->max_violation)) {
				layout_flex__item_freeze(line, item);
			}
		}
	}

	return true;
}

/**
 * Get the distance from the outer edge of an item to its padding edge.
 *
 * \param[in] b     Item
 * \param[in] side  Side to look at
 * \return margin and border, 0 for absolute boxes as their layout adds them
 */
static int layout_flex__edge(const struct box *b, enum box_side side)
{
	if (lh__box_is_absolute(b))
		return 0;

	return lh__non_auto_margin(b, side) + b->border[side].width;
}

/**
 * Find where the free space along an axis goes.
 *
 * \param[in]  where    Value of justify-content, as FLEX_START, FLEX_END,
 *                      CENTER or a SPACE value
 * \param[in]  space    Free space, can be negative
 * \param[in]  count    Number of items or lines
 * \param[out] between  Extra space between items
 * \return space before the first item
 */
static float layout_flex__distribute(enum css_justify_content_e where,
		int space, int count, float *between)
{
	*between = 0;

	switch (where) {
	case CSS_JUSTIFY_CONTENT_FLEX_END:
		return space;
	case CSS_JUSTIFY_CONTENT_CENTER:
		return space / 2;
	case CSS_JUSTIFY_CONTENT_SPACE_BETWEEN:
		if (space > 0 && count > 1) {
			*between = (float) space / (count - 1);
		}
		return 0;
	case CSS_JUSTIFY_CONTENT_SPACE_AROUND:
		if (space > 0 && count > 0) {
			*between = (float) space / count;
		}
		return *between / 2;
	case CSS_JUSTIFY_CONTENT_SPACE_EVENLY:
		if (space > 0 && count > 0) {
			*between = (float) space / (count + 1);
		}
		return *between;
	default:
		return 0;
	}
}

/**
 * Get where justify-content puts the items, from the main start side.
 *
 * \param[in] ctx    Flex layout context
 * \param[in] space  Free space, can be negative
 */
static enum css_justify_content_e layout_flex__justify(
		const struct flex_ctx *ctx, int space)
{
	enum css_justify_content_e where = css_computed_justify_content(
			ctx->flex->style);
	bool end = false;
	bool rtl = ctx->horizontal && css_computed_direction(
			ctx->flex->style) == CSS_DIRECTION_RTL;

	if (space < 0 && css_computed_align_overflow(ctx->flex->style,
			CSS_PROP_JUSTIFY_CONTENT) == CSS_ALIGN_SAFE) {
		where = CSS_JUSTIFY_CONTENT_START;
	}
	switch (where) {
	case CSS_JUSTIFY_CONTENT_RIGHT:
	case CSS_JUSTIFY_CONTENT_LEFT:
		end = where == CSS_JUSTIFY_CONTENT_RIGHT;
		if (ctx->horizontal == false) {
			end = layout_faces_down(end);
		}
		break;
	case CSS_JUSTIFY_CONTENT_END:
		end = !rtl;
		break;
	case CSS_JUSTIFY_CONTENT_START:
		end = rtl;
		break;
	default:
		return where;
	}

	return end != ctx->main_reversed ? CSS_JUSTIFY_CONTENT_FLEX_END :
			CSS_JUSTIFY_CONTENT_FLEX_START;
}

/** Whether the content of an item can depend on the height of the item. */
static bool layout_flex__needs_height(const struct box *b)
{
	const struct box *c;

	if (layout_has_percent(b)) {
		return true;
	}
	for (c = b->children; c != NULL && b->type == BOX_FLEX; c = c->next) {
		if (c->type != BOX_TABLE && layout_flex__needs_height(c)) {
			return true;
		}
	}
	return false;
}

/**
 * Give an item its final main size, and lay it out.
 *
 * \param[in] ctx   Flex layout context
 * \param[in] item  Item to size
 * \return true on success, false on failure.
 */
static bool layout_flex__size_item(struct flex_ctx *ctx,
		struct flex_item_data *item)
{
	struct box *b = item->box;
	int height, cross, inside_main;

	if (item->picture) {
		inside_main = item->target_main_size -
				lh__delta_outer_main(ctx->flex, b);
		cross = layout_flex__picture_cross(ctx, item);
		if (cross == AUTO) {
			cross = layout_flex__picture_size(ctx, item, false,
					inside_main);
			if (item->max_cross >= 0) {
				cross = min(cross, item->max_cross);
			}
			cross = max(cross, max(item->min_cross, 0));
		}
		b->width = ctx->horizontal ? inside_main : cross;
		b->height = ctx->horizontal ? cross : inside_main;
		return layout_flex_item(ctx, item, b->width);
	}
	if (ctx->horizontal) {
		b->width = item->target_main_size - lh__delta_outer_width(b);
		if (b->type == BOX_TABLE && !lh__box_is_absolute(b)) {
			b->flags |= WIDTH_KNOWN;
		}
	} else {
		if (lh__box_is_absolute(b)) {
			return true;
		}
		height = item->target_main_size - lh__delta_outer_height(b);
		if (height == b->height && (ctx->definite_main == false ||
		    item->by_content == false ||
		    !layout_flex__needs_height(b))) {
			return true;
		}
		b->height = height;
		b->flags |= SIZE_KNOWN;
	}

	return layout_flex_item(ctx, item, b->width);
}

/**
 * Add an item to the cross size of its line.
 *
 * \param[in] ctx    Flex layout context
 * \param[in] line   Line of the item
 * \param[in] item   Item with its size
 */
static void layout_flex__add_cross(struct flex_ctx *ctx,
		struct flex_line_data *line, struct flex_item_data *item)
{
	struct box *b = item->box;
	int size = lh__box_size_cross(ctx->horizontal, b) +
			lh__delta_outer_cross(ctx->flex, b);

	enum box_side start = ctx->horizontal ? TOP : LEFT;
	enum box_side end = ctx->horizontal ? BOTTOM : RIGHT;
	enum css_align_self_e align = lh__box_align_self(ctx->flex, b);
	bool last = align == CSS_ALIGN_SELF_LAST_BASELINE;

	if (b->margin[start] != AUTO && b->margin[end] != AUTO &&
	    !lh__box_is_absolute(b) &&
	    (last || align == CSS_ALIGN_SELF_BASELINE)) {
		item->baseline = layout_shared_baseline(ctx->content,
				ctx->flex, b, ctx->horizontal, last,
				&item->at_end);
		if (ctx->wrap == CSS_FLEX_WRAP_WRAP_REVERSE) {
			item->at_end = !item->at_end;
		}
		line->baseline[item->at_end] = max(
				line->baseline[item->at_end], item->baseline);
		line->below[item->at_end] = max(line->below[item->at_end],
				size - item->baseline);
		size = line->baseline[item->at_end] +
				line->below[item->at_end];
	}
	if (line->cross_size < size) {
		line->cross_size = size;
	}
}

/**
 * Place an absolute box on the main axis as if it was the only item.
 *
 * \param[in] ctx   Flex layout context
 * \param[in] b     Box to place
 * \param[in] size  Main size of the container
 * \return offset from the start of the content of the container
 */
static int layout_flex__static_main(const struct flex_ctx *ctx,
		const struct box *b, int size)
{
	float between;
	int space = size - lh__box_size_main(ctx->horizontal, b) -
			lh__delta_outer_main(ctx->flex, b);
	int start;

	switch (css_computed_justify_content(ctx->flex->style)) {
	case CSS_JUSTIFY_CONTENT_SPACE_AROUND:
	case CSS_JUSTIFY_CONTENT_SPACE_EVENLY:
		return space / 2;
	}
	start = layout_flex__distribute(layout_flex__justify(ctx, space),
			space, 1, &between);

	return ctx->main_reversed ? space - start : start;
}

/**
 * Position items along a line
 *
 * \param[in] ctx   Flex layout context
 * \param[in] line  Line to resolve
 * \return true on success, false on failure.
 */
static bool layout_flex__place_line_items_main(
		struct flex_ctx *ctx,
		struct flex_line_data *line)
{
	enum box_side main_end = ctx->horizontal ? RIGHT : BOTTOM;
	enum box_side main_start = ctx->horizontal ? LEFT : TOP;
	float main_pos = ctx->flex->padding[main_start];
	size_t item_count = line->first + line->count;
	int size = ctx->available_main;
	int extra_remainder = 0;
	int extra = 0;
	float between = 0;
	float start = 0;

	line->baseline[0] = line->baseline[1] = INT_MIN / 2;
	line->below[0] = line->below[1] = INT_MIN / 2;
	if (size == AUTO || size == UNKNOWN_WIDTH) {
		size = line->used_main_size;
	}
	if (line->main_auto_margin_count > 0 && size > line->used_main_size) {
		extra = size - line->used_main_size;
		extra_remainder = extra % line->main_auto_margin_count;
		extra /= line->main_auto_margin_count;
	} else {
		start = layout_flex__distribute(layout_flex__justify(ctx,
				size - line->used_main_size),
				size - line->used_main_size, line->in_flow,
				&between);
	}
	between += ctx->gap_main;
	main_pos += ctx->main_reversed ? size - start : start;

	for (size_t i = line->first; i < item_count; i++) {
		struct flex_item_data *item = &ctx->item.data[i];
		struct box *b = item->box;
		int extra_post = 0;
		int extra_pre = 0;
		int outer_size;
		int *box_pos_main;

		if (!layout_flex__size_item(ctx, item)) {
			return false;
		}

		box_pos_main = ctx->horizontal ? &b->x : &b->y;

		if (lh__box_is_absolute(b)) {
			*box_pos_main = ctx->flex->padding[main_start] +
					layout_flex__static_main(ctx, b, size);
			continue;
		}

		if (b->margin[main_start] == AUTO) {
			extra_pre = extra + (extra_remainder-- > 0 ? 1 : 0);
		}
		if (b->margin[main_end] == AUTO) {
			extra_post = extra + (extra_remainder-- > 0 ? 1 : 0);
		}
		outer_size = extra_pre + extra_post +
				lh__box_size_main(ctx->horizontal, b) +
				lh__delta_outer_main(ctx->flex, b);

		if (ctx->main_reversed) {
			main_pos -= outer_size;
		}
		*box_pos_main = (int) floorf(main_pos + 0.5f) + extra_pre +
				layout_flex__edge(b, main_start);
		if (ctx->main_reversed) {
			main_pos -= between;
		} else {
			main_pos += outer_size + between;
		}

		layout_flex__add_cross(ctx, line, item);
	}

	return true;
}

/**
 * Collect items onto lines and place items along the lines
 *
 * \param[in] ctx    Flex layout context
 * \param[in] least  Smallest height of a column
 * \return true on success, false on failure.
 */
static bool layout_flex__collect_items_into_lines(
		struct flex_ctx *ctx, int least)
{
	size_t pos = 0;
	int used = 0;

	while (pos < ctx->item.count) {
		struct flex_line_data *line;

		line = layout_flex__build_line(ctx, pos);
		if (line == NULL) {
			return false;
		}

		pos += line->count;
		if (ctx->line.count > 1) {
			ctx->cross_size += ctx->gap_cross;
		}

		NSLOG(flex, DEEPDEBUG, "flex-container: %p: "
				"fitted: %zu (total: %zu/%zu)",
				ctx->flex, line->count,
				pos, ctx->item.count);

		if (!layout_flex__resolve_line(ctx, line)) {
			return false;
		}
		used = max(used, line->used_main_size);
	}

	if (ctx->main_limited && ctx->line.count > 1) {
		ctx->available_main = min(ctx->available_main, max(used,
				least));
	}

	for (size_t i = 0; i < ctx->line.count; i++) {
		struct flex_line_data *line = &ctx->line.data[i];

		if (!layout_flex__place_line_items_main(ctx, line)) {
			return false;
		}

		ctx->cross_size += line->cross_size;
		if (ctx->main_size < line->main_size) {
			ctx->main_size = line->main_size;
		}
	}

	return true;
}

/**
 * Align items on a line.
 *
 * \param[in] ctx    Flex layout context
 * \param[in] line   Line to align items on
 * \param[in] extra  Extra line width in pixels
 */
static void layout_flex__place_line_items_cross(struct flex_ctx *ctx,
		struct flex_line_data *line, int extra)
{
	enum box_side cross_start = ctx->horizontal ? TOP : LEFT;
	enum box_side cross_end = ctx->horizontal ? BOTTOM : RIGHT;
	size_t item_count = line->first + line->count;

	for (size_t i = line->first; i < item_count; i++) {
		struct flex_item_data *item = &ctx->item.data[i];
		struct box *b = item->box;
		enum css_align_self_e align = lh__box_align_self(ctx->flex, b);
		bool auto_start = b->margin[cross_start] == AUTO;
		bool auto_end = b->margin[cross_end] == AUTO;
		bool reversed = ctx->cross_reversed;
		bool rtl = ctx->cross_rtl;
		int *size = lh__box_size_cross_ptr(ctx->horizontal, b);
		int space = line->cross_size + extra - *size -
				lh__delta_outer_cross(ctx->flex, b);
		int offset = 0;
		int wanted;

		if ((auto_start || auto_end) && !lh__box_is_absolute(b)) {
			if (space > 0 && auto_start) {
				offset = auto_end ? space / 2 : space;
			}
			align = CSS_ALIGN_SELF_LEFT;
		} else if (item->baseline != INT_MIN) {
			offset = line->baseline[item->at_end] - item->baseline;
			if (item->at_end != rtl) {
				offset += line->cross_size + extra -
						line->baseline[item->at_end] -
						line->below[item->at_end];
			}
			align = CSS_ALIGN_SELF_LEFT;
		} else if (align == CSS_ALIGN_SELF_BASELINE) {
			align = CSS_ALIGN_SELF_START;
		}
		if (space < 0 && layout_place_is_safe(b, ctx->flex, false)) {
			align = CSS_ALIGN_SELF_START;
		}
		if (lh__box_stretches_cross(ctx->horizontal, b) &&
		    !lh__box_is_absolute(b)) {
			align = CSS_ALIGN_SELF_STRETCH;
		}

		switch (align) {
		default:
		case CSS_ALIGN_SELF_STRETCH:
			if (lh__box_size_cross_is_auto(ctx->horizontal, b) &&
			    !lh__box_is_absolute(b)) {
				wanted = *size + space;
				if (item->max_cross >= 0) {
					wanted = min(wanted, item->max_cross);
				}
				wanted = max(wanted, max(item->min_cross, 0));
				space -= wanted - *size;
				*size = wanted;
				if (ctx->horizontal) {
					b->flags |= SIZE_KNOWN;
				}

				/* Relayout children for stretch. */
				if (!layout_flex_item(ctx, item, b->width)) {
					return;
				}
			}
			fallthrough;
		case CSS_ALIGN_SELF_BASELINE:
		case CSS_ALIGN_SELF_FLEX_START:
			if (reversed) {
				offset = space;
			}
			break;

		case CSS_ALIGN_SELF_SELF_START:
		case CSS_ALIGN_SELF_SELF_END:
			rtl = layout_starts_last(b->style, !ctx->horizontal);
			offset = rtl == (align == CSS_ALIGN_SELF_SELF_START) ?
					space : 0;
			break;

		case CSS_ALIGN_SELF_START:
			offset = rtl ? space : 0;
			break;

		case CSS_ALIGN_SELF_LEFT:
			break;

		case CSS_ALIGN_SELF_FLEX_END:
			offset = reversed ? 0 : space;
			break;

		case CSS_ALIGN_SELF_END:
			offset = rtl ? 0 : space;
			break;

		case CSS_ALIGN_SELF_RIGHT:
		case CSS_ALIGN_SELF_LAST_BASELINE:
			offset = space;
			break;

		case CSS_ALIGN_SELF_CENTER:
			offset = space / 2;
			break;
		}
		*(ctx->horizontal ? &b->y : &b->x) =
				ctx->flex->padding[cross_start] + line->pos +
				offset + layout_flex__edge(b, cross_start);
	}
}

/**
 * Get where align-content puts the lines, from the cross start side.
 *
 * \param[in]  ctx      Flex layout context
 * \param[out] stretch  Set if the lines share the free space
 */
static enum css_justify_content_e layout_flex__align_lines(
		const struct flex_ctx *ctx, bool *stretch)
{
	bool reversed = ctx->cross_reversed;

	*stretch = false;

	switch (css_computed_align_content(ctx->flex->style)) {
	case CSS_ALIGN_CONTENT_FLEX_END:
		return CSS_JUSTIFY_CONTENT_FLEX_END;
	case CSS_ALIGN_CONTENT_CENTER:
		return CSS_JUSTIFY_CONTENT_CENTER;
	case CSS_ALIGN_CONTENT_SPACE_BETWEEN:
		return CSS_JUSTIFY_CONTENT_SPACE_BETWEEN;
	case CSS_ALIGN_CONTENT_SPACE_AROUND:
		return CSS_JUSTIFY_CONTENT_SPACE_AROUND;
	case CSS_ALIGN_CONTENT_SPACE_EVENLY:
		return CSS_JUSTIFY_CONTENT_SPACE_EVENLY;
	case CSS_ALIGN_CONTENT_START:
		return reversed != ctx->cross_rtl ? CSS_JUSTIFY_CONTENT_FLEX_END :
				CSS_JUSTIFY_CONTENT_FLEX_START;
	case CSS_ALIGN_CONTENT_END:
	case CSS_ALIGN_CONTENT_LAST_BASELINE:
		return reversed != ctx->cross_rtl ? CSS_JUSTIFY_CONTENT_FLEX_START :
				CSS_JUSTIFY_CONTENT_FLEX_END;
	case CSS_ALIGN_CONTENT_FLEX_START:
	case CSS_ALIGN_CONTENT_BASELINE:
		return CSS_JUSTIFY_CONTENT_FLEX_START;
	default:
		*stretch = true;
		return CSS_JUSTIFY_CONTENT_FLEX_START;
	}
}

/**
 * Place the lines and align the items on the line.
 *
 * \param[in] ctx  Flex layout context
 */
static void layout_flex__place_lines(struct flex_ctx *ctx)
{
	bool reversed = ctx->cross_reversed;
	int size = ctx->available_cross;
	int remainder = 0;
	float between = 0;
	int extra = 0;
	float line_pos = 0;
	int space;
	bool stretch;
	enum css_justify_content_e where = layout_flex__align_lines(ctx,
			&stretch);

	if (size == AUTO) {
		size = ctx->cross_size;
	}
	if (ctx->line.count == 0) {
		return;
	}
	space = size - ctx->cross_size;
	if (ctx->wrap == CSS_FLEX_WRAP_NOWRAP) {
		extra = space;
	} else if (stretch) {
		if (space > 0) {
			remainder = space % (int)ctx->line.count;
			extra = space / (int)ctx->line.count;
		}
	} else {
		if (space < 0 && css_computed_align_overflow(ctx->flex->style,
				CSS_PROP_ALIGN_CONTENT) == CSS_ALIGN_SAFE) {
			where = reversed != ctx->cross_rtl ?
					CSS_JUSTIFY_CONTENT_FLEX_END :
					CSS_JUSTIFY_CONTENT_FLEX_START;
		}
		line_pos = layout_flex__distribute(where, space,
				ctx->line.count, &between);
	}

	for (size_t i = 0; i < ctx->line.count; i++) {
		struct flex_line_data *line = &ctx->line.data[i];
		int more = extra + (remainder-- > 0 ? 1 : 0);

		line->pos = (int) floorf(0.5f + (reversed ?
				size - line_pos - line->cross_size - more :
				line_pos));
		line_pos += line->cross_size + more + between +
				ctx->gap_cross;

		layout_flex__place_line_items_cross(ctx, line, more);
	}
}

/**
 * Read the size of a gap of a container.
 *
 * \param[in] ctx     Flex layout context
 * \param[in] column  Whether it is the gap between columns
 * \param[in] size    Size that percentages are for, or AUTO
 * \return gap in pixels
 */
static int layout_flex__gap(const struct flex_ctx *ctx, bool column, int size)
{
	const css_computed_style *style = ctx->flex->style;
	css_fixed length = 0;
	css_unit unit = CSS_UNIT_PX;
	bool set = column ?
			css_computed_column_gap(style, &length, &unit) ==
			CSS_COLUMN_GAP_SET :
			css_computed_row_gap(style, &length, &unit) ==
			CSS_ROW_GAP_SET;

	if (!set) {
		return 0;
	}
	if (css_unit_has_percent(length, unit)) {
		return max(0, lh__percent(style, ctx->unit_len_ctx, length,
				unit, size == AUTO ? 0 : size));
	}
	return FIXTOINT(css_unit_len2device_px(style, ctx->unit_len_ctx,
			length, unit));
}

/**
 * Apply the smallest and largest height of a container with auto height.
 *
 * \param[in] ctx     Flex layout context
 * \param[in] height  Height of the content
 * \param[in] least   Smallest height
 * \param[in] most    Largest height, or negative
 */
static void layout_flex__limit_height(struct flex_ctx *ctx, int height,
		int least, int most)
{
	int limited = most >= 0 ? min(height, most) : height;

	limited = max(limited, least);
	if (limited == height) {
		return;
	}
	if (ctx->horizontal) {
		ctx->available_cross = limited;
	} else {
		ctx->available_main = limited;
		ctx->main_limited = limited < height;
	}
}

/**
 * Find the item that gives the container its first or its last baseline.
 *
 * \param[in] ctx   Flex layout context
 * \param[in] last  Whether to look for the last baseline
 * \return the item, or NULL if there is none
 */
static const struct box *layout_flex__baseline_item(const struct flex_ctx *ctx,
		bool last)
{
	const struct box *found = NULL;
	const struct flex_line_data *line;
	size_t i, count;
	bool reversed = lh__flex_direction_reversed(ctx->flex);
	bool end = last;

	if (ctx->line.count == 0)
		return NULL;
	if (ctx->wrap == CSS_FLEX_WRAP_WRAP_REVERSE)
		end = !end;
	line = &ctx->line.data[end ? ctx->line.count - 1 : 0];
	for (i = 0, count = line->count; i < count; i++) {
		const struct flex_item_data *item = &ctx->item.data[
				line->first + (reversed != last ?
				count - 1 - i : i)];

		if (lh__box_is_absolute(item->box))
			continue;
		if (found == NULL)
			found = item->box;
		if (ctx->horizontal == false)
			break;
		if (item->baseline != INT_MIN)
			return item->box;
	}

	return found;
}

/**
 * Place the descendants of all items for the final size of the items.
 *
 * \param[in] ctx  Flex layout context
 * \return true on success, false on memory exhaustion
 */
static bool layout_flex__place_descendants(struct flex_ctx *ctx)
{
	for (size_t i = 0; i < ctx->item.count; i++) {
		struct flex_item_data *item = &ctx->item.data[i];

		if (!layout_item_place(ctx->content, item->box,
				item->wanted_size)) {
			return false;
		}
	}

	return true;
}

/**
 * Layout a flex container.
 *
 * \param[in] flex             table to layout
 * \param[in] available_width  width of containing block
 * \param[in] content          memory pool for any new boxes
 * \return  true on success, false on memory exhaustion
 */
bool layout_flex(struct box *flex, int available_width,
		html_content *content)
{
	int max_height, min_height;
	struct flex_ctx *ctx;
	bool success = false;
	int height = flex->height, width = AUTO;

	if (layout_is_turned(flex)) {
		return layout_turned_box(flex, -1, content);
	}
	if (lh__box_is_grid(flex)) {
		return layout_grid(flex, content);
	}

	ctx = layout_flex_ctx__create(content, flex);
	if (ctx == NULL) {
		return false;
	}

	NSLOG(flex, DEEPDEBUG, "box %p: %s, available_width %i, width: %i",
			flex, ctx->horizontal ? "horizontal" : "vertical",
			available_width, flex->width);

	layout_find_dimensions(
			ctx->unit_len_ctx, available_width, -1,
			flex, flex->style, NULL, &flex->height,
			NULL, NULL, &max_height, &min_height,
			flex->margin, flex->padding, flex->border);
	layout_take_bars(flex, &width, &flex->height, &width, &width,
			&max_height, &min_height);
	if ((flex->flags & (SIZE_KNOWN | RATIO_HEIGHT)) != 0) {
		flex->height = height;
	} else if (flex->height != AUTO) {
		if (max_height >= 0) {
			flex->height = min(flex->height, max_height);
		}
		flex->height = max(flex->height, min_height);
	}

	available_width = min(available_width, flex->width);

	if (ctx->horizontal) {
		ctx->available_main = available_width;
		ctx->available_cross = ctx->flex->height;
	} else {
		ctx->available_main = ctx->flex->height;
		ctx->definite_main = flex->height != AUTO &&
				!flex->height_free;
		ctx->available_cross = available_width;
	}

	NSLOG(flex, DEEPDEBUG, "box %p: available_main: %i",
			flex, ctx->available_main);
	NSLOG(flex, DEEPDEBUG, "box %p: available_cross: %i",
			flex, ctx->available_cross);

	ctx->gap_main = layout_flex__gap(ctx, ctx->horizontal,
			ctx->available_main);
	ctx->gap_cross = layout_flex__gap(ctx, !ctx->horizontal,
			ctx->available_cross);

	layout_flex_ctx__populate_item_data(ctx, flex, available_width);
	if (ctx->available_main == AUTO) {
		int sum = 0, gap = 0;

		for (size_t i = 0; i < ctx->item.count; i++) {
			if (!lh__box_is_absolute(ctx->item.data[i].box)) {
				sum += gap + ctx->item.data[i].main_size;
				gap = ctx->gap_main;
			}
		}
		layout_flex__limit_height(ctx, sum, min_height, max_height);
	}

	/* Place items onto lines. */
	success = layout_flex__collect_items_into_lines(ctx, min_height);
	if (!success) {
		goto cleanup;
	}

	if (ctx->horizontal && ctx->available_cross == AUTO) {
		layout_flex__limit_height(ctx, ctx->cross_size, min_height,
				max_height);
	}
	layout_flex__place_lines(ctx);
	success = layout_flex__place_descendants(ctx);
	if (!success) {
		goto cleanup;
	}
	layout_baseline_keep(flex, layout_flex__baseline_item(ctx, false),
			layout_flex__baseline_item(ctx, true));

	if (flex->height == AUTO || ((flex->flags & RATIO_HEIGHT) != 0 &&
			layout_ratio_grows(flex, false) && flex->height <
			(ctx->horizontal ? ctx->cross_size : ctx->main_size))) {
		flex->height = layout_contain_size(ctx->unit_len_ctx, flex,
				false, ctx->horizontal ? ctx->cross_size :
				ctx->main_size);
	}

	if (flex->height != AUTO) {
		if (max_height >= 0 && flex->height > max_height) {
			flex->height = max_height;
		}
		if (min_height >  0 && flex->height < min_height) {
			flex->height = min_height;
		}
	}

	success = true;

cleanup:
	layout_flex_ctx__destroy(ctx);

	NSLOG(flex, DEEPDEBUG, "box %p: %s: w: %i, h: %i", flex,
			success ? "success" : "failure",
			flex->width, flex->height);
	return success;
}
