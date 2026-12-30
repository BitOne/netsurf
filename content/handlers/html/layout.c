/*
 * Copyright 2005 Richard Wilson <info@tinct.net>
 * Copyright 2006 James Bursa <bursa@users.sourceforge.net>
 * Copyright 2008 Michael Drake <tlsa@netsurf-browser.org>
 * Copyright 2003 Phil Mellor <monkeyson@users.sourceforge.net>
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
 * HTML layout implementation.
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

#include <assert.h>
#include <limits.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <dom/dom.h>
#include <dom/core/script.h>

#include "utils/log.h"
#include "utils/talloc.h"
#include "utils/utils.h"
#include "utils/utf8.h"
#include "utils/nsoption.h"
#include "utils/corestrings.h"
#include "utils/nsurl.h"
#include "netsurf/inttypes.h"
#include "netsurf/content.h"
#include "netsurf/browser_window.h"
#include "netsurf/layout.h"
#include "content/content.h"
#include "content/content_protected.h"
#include "css/utils.h"
#include "desktop/scrollbar.h"
#include "desktop/textarea.h"

#include "html/html.h"
#include "html/html_save.h"
#include "html/private.h"
#include "html/box.h"
#include "html/control.h"
#include "html/box_construct.h"
#include "html/box_inspect.h"
#include "html/box_manipulate.h"
#include "html/font.h"
#include "html/form_internal.h"
#include "html/layout.h"
#include "html/layout_align.h"
#include "html/layout_internal.h"
#include "html/layout_text.h"
#include "html/layout_bidi.h"
#include "html/layout_contain.h"
#include "html/columns.h"
#include "html/layout_place.h"
#include "html/layout_table.h"
#include "html/layout_turn.h"
#include "html/transform.h"
#include "html/space.h"
#include "html/object.h"
#include "html/table.h"

/** Array of per-side access functions for computed style margins. */
const css_len_func margin_funcs[4] = {
	[TOP]    = css_computed_margin_top,
	[RIGHT]  = css_computed_margin_right,
	[BOTTOM] = css_computed_margin_bottom,
	[LEFT]   = css_computed_margin_left,
};

/** Array of per-side access functions for computed style paddings. */
const css_len_func padding_funcs[4] = {
	[TOP]    = css_computed_padding_top,
	[RIGHT]  = css_computed_padding_right,
	[BOTTOM] = css_computed_padding_bottom,
	[LEFT]   = css_computed_padding_left,
};

/** Array of per-side access functions for border widths in device pixels. */
const css_border_width_px_func border_width_px_funcs[4] = {
	[TOP]    = css_computed_border_top_width_px,
	[RIGHT]  = css_computed_border_right_width_px,
	[BOTTOM] = css_computed_border_bottom_width_px,
	[LEFT]   = css_computed_border_left_width_px,
};

/** Array of per-side access functions for computed style border styles. */
const css_border_style_func border_style_funcs[4] = {
	[TOP]    = css_computed_border_top_style,
	[RIGHT]  = css_computed_border_right_style,
	[BOTTOM] = css_computed_border_bottom_style,
	[LEFT]   = css_computed_border_left_style,
};

/** Array of per-side access functions for computed style border colors. */
const css_border_color_func border_color_funcs[4] = {
	[TOP]    = css_computed_border_top_color,
	[RIGHT]  = css_computed_border_right_color,
	[BOTTOM] = css_computed_border_bottom_color,
	[LEFT]   = css_computed_border_left_color,
};

/* forward declaration to break cycles */
static bool layout_has_scrollbar(const struct box *box, int which);

/** Get the own width or height of a picture from its size in pixels. */
static int own_size(const struct box *box, int pixels)
{
	return box->density > 0 ? (int) (pixels / box->density + 0.5f) :
			pixels;
}

/* exported function documented in html/layout_internal.h */
bool layout_has_picture(const struct box *box)
{
	if ((box->flags & NATURAL_SIZE) != 0)
		return true;
	return box->object != NULL && (box->flags & REPLACE_DIM) == 0 &&
			content_get_type(box->object) != CONTENT_HTML;
}

/**
 * Get the shape that aspect-ratio gives.
 *
 * \param box    the box
 * \param ratio  updated to the width for a height of 1
 * \param mixed  updated to whether the shape of a picture goes first
 * \return false if there is no shape
 */
static bool layout_ratio(const struct box *box, double *ratio, bool *mixed)
{
	lwc_string *text;
	const char *s;
	char *end;
	double w, h;

	if (box->style == NULL || box->type == BOX_TABLE ||
			box->type == BOX_TABLE_CELL ||
			box->type == BOX_TABLE_ROW ||
			box->type == BOX_TABLE_ROW_GROUP ||
			(box->type == BOX_INLINE &&
			(box->flags & IFRAME) == 0 &&
			layout_has_picture(box) == false))
		return false;
	text = css_computed_aspect_ratio(box->style);
	if (text == NULL)
		return false;
	s = lwc_string_data(text);
	*mixed = strncmp(s, "auto", 4) == 0;
	if (*mixed)
		s += 4;
	w = strtod(s, &end);
	if (end == s)
		return false;
	while (*end == ' ' || *end == '/')
		end++;
	h = strtod(end, NULL);
	if (!(w > 0) || !(h > 0))
		return false;
	*ratio = w / h;
	return *ratio > 1e-6 && *ratio < 1e6;
}

/**
 * Find a side of a box from its shape.
 *
 * \param box    box with borders and paddings
 * \param ratio  width for a height of 1
 * \param mixed  whether the shape is always the one of the content
 * \param wide   whether to find the width
 * \param other  size of the content on the other axis
 * \return size of the content
 */
static int layout_ratio_side(const struct box *box, double ratio, bool mixed,
		bool wide, int other)
{
	double size;
	int across = 0, down = 0;

	if (mixed == false && css_computed_box_sizing(box->style) ==
			CSS_BOX_SIZING_BORDER_BOX) {
		across = box->border[LEFT].width + box->padding[LEFT] +
				box->padding[RIGHT] + box->border[RIGHT].width;
		down = box->border[TOP].width + box->padding[TOP] +
				box->padding[BOTTOM] + box->border[BOTTOM].width;
	}
	size = wide ? (other + down) * ratio - across :
			(other + across) / ratio - down;
	return size < 0 ? 0 : size > INT_MAX / 4 ? INT_MAX / 4 :
			(int) (size + 0.5);
}

/**
 * Find a size from the other one and aspect-ratio.
 *
 * \param box    box with borders and paddings
 * \param wide   whether to find the width
 * \param other  size of the content on the other axis
 * \return size of the content, or AUTO if the box has no such shape
 */
int layout_ratio_size(const struct box *box, bool wide, int other)
{
	double ratio;
	bool mixed;

	if (layout_ratio(box, &ratio, &mixed) == false ||
			layout_has_picture(box))
		return AUTO;
	return layout_ratio_side(box, ratio, mixed, wide, other);
}

/* exported function documented in html/layout_internal.h */
bool layout_ratio_grows(const struct box *box, bool wide)
{
	return css_computed_min_is_auto(box->style, !wide) &&
			lh__overflow_x(box->style) ==
			CSS_OVERFLOW_VISIBLE;
}

/**
 * Give a box the height of its aspect-ratio, if its height is not known.
 *
 * \param box  box with a width
 */
void layout_ratio_height(struct box *box)
{
	int height;

	if (box->height != AUTO) {
		if ((box->flags & SIZE_KNOWN) != 0)
			box->flags &= ~RATIO_HEIGHT;
		return;
	}
	box->flags &= ~RATIO_HEIGHT;
	height = layout_ratio_size(box, false, box->width);
	if (height != AUTO) {
		box->height = height;
		box->flags |= RATIO_HEIGHT;
	}
}

/* exported function documented in html/layout_internal.h */
void layout_ratio_limits(const struct box *box, int low, int high,
		int *least, int *most)
{
	int limit = high < 0 ? AUTO : layout_ratio_size(box, true, high);
	const int first = *least;

	if (low > 0) {
		low = layout_ratio_size(box, true, low);
		if (low != AUTO)
			*least = max(*least, *most < 0 ? low :
					min(low, *most));
	}
	if (limit != AUTO) {
		limit = max(limit, first);
		*most = *most < 0 ? limit : min(*most, limit);
	}
}

/** Make the height from aspect-ratio larger if the content needs it. */
static void layout_ratio_grow(struct box *box, int height)
{
	if ((box->flags & RATIO_HEIGHT) != 0 && box->height != AUTO &&
			height > box->height && layout_ratio_grows(box, false))
		box->height = height;
}

/**
 * Get the size of the picture of a box, before any style.
 *
 * \param unit    length conversion context
 * \param box     box with the picture
 * \param known   whether the width of the parent is known already
 * \param width   updated to the width
 * \param height  updated to the height
 */
static void natural_size(const css_unit_ctx *unit, const struct box *box,
		bool known, int *width, int *height)
{
	double ratio;
	bool mixed;

	if (layout_contain_has_size(box)) {
		*width = layout_contain_size(unit, box, true, 0);
		*height = layout_contain_size(unit, box, false, 0);
		return;
	}
	if ((box->flags & NATURAL_SIZE) != 0) {
		*width = box->natural[0];
		*height = box->natural[1];
	} else if (layout_frame != 0 && content_get_shape(box->object) == 0) {
		*width = own_size(box, html_object_height(unit, box->object));
		*height = own_size(box, html_object_width(unit, box->object));
	} else {
		float shape = content_get_shape(box->object);

		if (shape == 0) {
			*width = own_size(box, html_object_width(unit,
					box->object));
			*height = own_size(box, html_object_height(unit,
					box->object));
		} else {
			*width = 300;
			if (shape > 0 && known && box->parent != NULL &&
					box->parent->width > 0 &&
					box->parent->width != UNKNOWN_WIDTH)
				*width = max(box->parent->width -
						lh__delta_outer_width(box), 0);
			*height = shape > 0 ? *width / shape + 0.5f : 150;
		}
	}
	if (layout_ratio(box, &ratio, &mixed) && (mixed == false ||
			(box->flags & IFRAME) != 0 ||
			*width <= 0 || *height <= 0)) {
		if (*width > 0 || *height <= 0)
			*height = layout_ratio_side(box, ratio, mixed, false,
					*width);
		else
			*width = layout_ratio_side(box, ratio, mixed, true,
					*height);
	}
	if (layout_contain_any(box)) {
		*width = layout_contain_size(unit, box, true, *width);
		*height = layout_contain_size(unit, box, false, *height);
	}
}

/**
 * Find a side of a picture from the other one.
 *
 * \param box     box with the picture
 * \param wide    whether to find the width
 * \param other   the other side
 * \param width   natural width
 * \param height  natural height
 */
static int picture_side(const struct box *box, bool wide, int other,
		int width, int height)
{
	double ratio;
	bool mixed;

	if (layout_ratio(box, &ratio, &mixed) && (mixed == false ||
			(box->flags & IFRAME) != 0 ||
			width <= 0 || height <= 0))
		return layout_ratio_side(box, ratio, mixed, wide, other);
	if (layout_contain_has_size(box) &&
			(box->flags & (NATURAL_SIZE | IFRAME)) ==
			NATURAL_SIZE) {
		width = box->natural[0];
		height = box->natural[1];
	} else if ((box->flags & IFRAME) != 0 ||
			layout_contain_has_size(box)) {
		return wide ? width : height;
	} else if (box->object != NULL) {
		ratio = content_get_ratio(box->object);
		if (ratio < 0)
			return wide ? width : height;
		if (ratio > 0)
			return (wide ? other * ratio : other / ratio) + 0.5;
	}
	if (wide)
		return height != 0 ? other * width / height : width;
	return width != 0 ? other * height / width : height;
}

/** Bring a size between its limits, which are negative if there are none. */
static int within(int size, int least, int most)
{
	if (most >= 0 && size > most)
		size = most;
	return least > 0 && size < least ? least : size;
}

/**
 * Bring the natural size of a picture between its limits.
 *
 * See the table in CSS 2.1 10.4.
 *
 * \param box     box with the picture
 * \param width   natural width, updated
 * \param height  natural height, updated
 * \param minw    smallest width
 * \param maxw    largest width, or negative
 * \param minh    smallest height
 * \param maxh    largest height, or negative
 */
static void fit_picture(const struct box *box, int *width, int *height,
		int minw, int maxw, int minh, int maxh)
{
	int w = *width, h = *height;
	bool wide, narrow, high, low;

	minw = max(minw, 0);
	minh = max(minh, 0);
	maxw = maxw < 0 ? INT_MAX : max(maxw, minw);
	maxh = maxh < 0 ? INT_MAX : max(maxh, minh);
	*width = within(w, minw, maxw);
	*height = within(h, minh, maxh);
	if (w <= 0 || h <= 0)
		return;
	wide = w > maxw;
	narrow = w < minw;
	high = h > maxh;
	low = h < minh;
	if ((wide && low) || (narrow && high))
		return;
	if (wide && high)
		wide = (double) maxw * h <= (double) maxh * w;
	else if (narrow && low)
		narrow = (double) minw * h > (double) minh * w;
	if (wide || narrow)
		*height = within(picture_side(box, false, *width, w, h), minh,
				maxh);
	else if (high || low)
		*width = within(picture_side(box, true, *height, w, h), minw,
				maxw);
}

/**
 * Compute the size of replaced boxes with auto dimensions, according to
 * content.
 *
 * \param  unit_len_ctx  Length conversion context
 * \param  box     Box with object
 * \param  known   Whether the width of the parent is known already
 * \param  width   Width value in px or AUTO.  If AUTO, updated to value in px.
 * \param  height  Height value in px or AUTO. If AUTO, updated to value in px.
 * \param  min_width  Box's min width, as given by layout_find_dimensions.
 * \param  max_width  Box's max width, as given by layout_find_dimensions.
 * \param  min_height  Box's min height, as given by layout_find_dimensions.
 * \param  max_height  Box's max height, as given by layout_find_dimensions.
 *
 * See CSS 2.1 sections 10.3 and 10.6.
 */
static void
picture_dimensions(
		const css_unit_ctx *unit_len_ctx,
		struct box *box, bool known,
		int *width, int *height,
		int min_width, int max_width,
		int min_height, int max_height)
{
	assert(box->object != NULL || (box->flags & NATURAL_SIZE) != 0);
	assert(width != NULL && height != NULL);

	if (*width == AUTO && *height == AUTO) {
		/* No given dimensions */

		natural_size(unit_len_ctx, box, known, width, height);
		fit_picture(box, width, height, min_width, max_width,
				min_height, max_height);

	} else if (*width == AUTO) {
		/* Have given height; width is calculated from the given height
		 * and ratio of intrinsic dimensions */
		int intrinsic_width, intrinsic_height;

		natural_size(unit_len_ctx, box, known, &intrinsic_width,
				&intrinsic_height);

		*height = within(*height, min_height, max_height);
		*width = picture_side(box, true, *height, intrinsic_width,
				intrinsic_height);

		if (max_width >= 0 && max_width < *width)
			*width = max_width;
		if (min_width >  0 && min_width > *width)
			*width = min_width;

	} else if (*height == AUTO) {
		/* Have given width; height is calculated from the given width
		 * and ratio of intrinsic dimensions */
		int intrinsic_width, intrinsic_height;

		natural_size(unit_len_ctx, box, known, &intrinsic_width,
				&intrinsic_height);

		if (max_width >= 0 && max_width < *width)
			*width = max_width;
		if (min_width >  0 && min_width > *width)
			*width = min_width;

		*height = within(picture_side(box, false, *width,
				intrinsic_width, intrinsic_height),
				min_height, max_height);
	} else {
		*width = within(*width, min_width, max_width);
		*height = within(*height, min_height, max_height);
	}
}

/* exported function documented in html/layout_internal.h */
void
layout_get_object_dimensions(
		const css_unit_ctx *unit_len_ctx,
		struct box *box,
		int *width, int *height,
		int min_width, int max_width,
		int min_height, int max_height)
{
	picture_dimensions(unit_len_ctx, box, true, width, height,
			min_width, max_width, min_height, max_height);
}


/**
 * Calculate the text-indent length.
 *
 * \param  style  style of block
 * \param  width  width of containing block
 * \return  length of indent
 */
static int layout_text_indent(
		const css_unit_ctx *unit_len_ctx,
		const css_computed_style *style, int width)
{
	css_fixed value = 0;
	css_unit unit = CSS_UNIT_PX;

	css_computed_text_indent(style, &value, &unit);

	if (css_unit_has_percent(value, unit)) {
		return lh__percent(style,
				unit_len_ctx, value, unit,
				width);
	} else {
		return FIXTOINT(css_unit_len2device_px(style, unit_len_ctx,
				value, unit));
	}
}


/**
 * Tell if a line is one of those that text-indent moves.
 *
 * \param style       style of the block
 * \param first_line  this is the first line of its container
 * \param first       first box of the line
 */
static bool layout_has_indent(const css_computed_style *style,
		bool first_line, const struct box *first)
{
	lwc_string *lines = css_computed_text_indent_lines(style);
	const char *words = lines == NULL ? "" : lwc_string_data(lines);
	const struct box *b = first_line ? first->parent->prev : NULL;

	for (; b != NULL && first_line; b = b->prev)
		if (b->type != BOX_INLINE_CONTAINER &&
				lh__box_is_float_box(b) == false &&
				(b->style == NULL || lh__box_is_absolute(b) ==
				false))
			first_line = false;
	if (strstr(words, "each-line") != NULL && first->prev != NULL &&
			first->prev->type == BOX_BR)
		first_line = true;
	return first_line != (strstr(words, "hanging") != NULL);
}

/**
 * Helper to check if a box has percentage max width.
 *
 * \param[in]  b  Box to check.
 * \return true iff box has percnetage max width.
 */
static inline bool box_has_percentage_max_width(struct box *b)
{
	css_unit unit = CSS_UNIT_PX;
	enum css_max_width_e type;
	css_fixed value = 0;

	assert(b != NULL);

	type = css_computed_max_width(b->style, &value, &unit);
	return ((type == CSS_MAX_WIDTH_SET) && (css_unit_has_percent(value, unit)));
}

/** Get a length in pixels, -1 for a percentage. */
static int layout_plain_length(const css_unit_ctx *unit_ctx,
		const css_computed_style *style, css_fixed value,
		css_unit unit)
{
	if (css_unit_has_percent(value, unit))
		return -1;
	return max(FIXTOINT(css_unit_len2device_px(style, unit_ctx, value,
			unit)), 0);
}

/** Whether an item is as high as the line of its flex container. */
static bool layout_fills_line(const struct box *item)
{
	uint8_t align = lh__box_align_self(item->parent, item);

	return align == CSS_ALIGN_SELF_STRETCH ||
			align == CSS_ALIGN_SELF_NORMAL;
}

/** Get the width of a border above or below a box. */
static int border_width(const css_unit_ctx *unit_ctx, const struct box *box,
		enum box_side side)
{
	int width = 0;

	if (border_style_funcs[side](box->style) != CSS_BORDER_STYLE_NONE)
		border_width_px_funcs[side](box->style, unit_ctx, &width);
	return width;
}

/** Get the edges of a box above and below its content that are no percentages. */
static int layout_style_edges(const css_unit_ctx *unit_ctx,
		const struct box *box, bool margin, bool inside)
{
	int fixed = 0;
	float frac = 0;

	calculate_mbp_width(unit_ctx, box->style, TOP, margin, inside, inside,
			&fixed, &frac);
	calculate_mbp_width(unit_ctx, box->style, BOTTOM, margin, inside,
			inside, &fixed, &frac);
	return fixed;
}

/** Whether a margin above or below a box is automatic. */
static bool layout_has_auto_margin(const struct box *box)
{
	css_fixed value = 0;
	css_unit unit = CSS_UNIT_PX;

	return css_computed_margin_top(box->style, &value, &unit) ==
			CSS_MARGIN_AUTO || css_computed_margin_bottom(
			box->style, &value, &unit) == CSS_MARGIN_AUTO;
}

/* exported function documented in html/layout_internal.h */
int layout_style_base(const css_unit_ctx *unit_ctx, struct box *box)
{
	int height = layout_style_height(unit_ctx, box->parent);

	return box->parent != NULL && lh__box_is_grid(box->parent) ?
			layout_grid_fixed_height(unit_ctx, box->parent, box,
			height) : height;
}

/** Give a box its borders and paddings, without those in percent. */
static void layout_find_edges(const css_unit_ctx *unit_ctx, struct box *box)
{
	css_fixed value = 0;
	css_unit unit = CSS_UNIT_PX;
	int i;

	for (i = 0; i < 4; i++) {
		box->border[i].width = border_width(unit_ctx, box, i);
		padding_funcs[i](box->style, &value, &unit);
		box->padding[i] = max(layout_plain_length(unit_ctx, box->style,
				value, unit), 0);
	}
}

/**
 * Find the height of an absolute box, or the height that its percentages are
 * for, from the styles alone.
 *
 * \param unit_ctx  length conversion context
 * \param box       absolute box
 * \param whole     whether to get the height of the containing block
 * \return the height, or AUTO if it is not known
 */
static int layout_style_inset_height(const css_unit_ctx *unit_ctx,
		struct box *box, bool whole)
{
	struct box *block = box->parent;
	css_fixed value[2] = { 0, 0 };
	css_unit unit[2] = { CSS_UNIT_PX, CSS_UNIT_PX };
	int height, i;

	while (block != NULL && (block->style == NULL || css_computed_position(
			block->style) == CSS_POSITION_STATIC ||
			block->type == BOX_INLINE))
		block = block->parent;
	if (block == NULL || css_computed_position(box->style) !=
			CSS_POSITION_ABSOLUTE)
		return AUTO;
	if (whole == false && (css_computed_top(box->style, &value[0],
			&unit[0]) != CSS_TOP_SET || css_computed_bottom(
			box->style, &value[1], &unit[1]) != CSS_BOTTOM_SET))
		return AUTO;
	height = layout_style_height(unit_ctx, block);
	if (height == AUTO)
		return AUTO;
	height += layout_style_edges(unit_ctx, block, false, true) -
			(border_width(unit_ctx, block, TOP) +
			border_width(unit_ctx, block, BOTTOM));
	if (whole)
		return height;
	for (i = 0; i < 2; i++)
		height -= css_unit_has_percent(value[i], unit[i]) ?
				lh__percent(box->style, unit_ctx, value[i],
				unit[i], height) : FIXTOINT(
				css_unit_len2device_px(box->style, unit_ctx,
				value[i], unit[i]));
	return height - layout_style_edges(unit_ctx, box, true, true);
}

/** A box whose height is known while its widths are looked for, or NULL */
static const struct box *known_height_box;

/** Height of the content of this box */
static int known_height;

/* exported function documented in html/layout_internal.h */
int layout_style_height(const css_unit_ctx *unit_ctx, struct box *box)
{
	css_fixed value = 0;
	css_unit unit = CSS_UNIT_PX;
	int height = AUTO;
	uint8_t type;

	while (box != NULL && (box->type == BOX_INLINE_CONTAINER ||
			lh__box_is_float_box(box))) {
		box->height_limits = true;
		box = box->parent;
	}
	if (box == NULL || box->style == NULL)
		return AUTO;
	if (box == known_height_box)
		return known_height;
	box->height_limits = true;
	type = css_computed_height(box->style, &value, &unit);
	if (type == CSS_HEIGHT_SET && css_unit_has_percent(value, unit)) {
		height = lh__box_is_absolute(box) ? layout_style_inset_height(
				unit_ctx, box, true) :
				layout_style_base(unit_ctx, box);
		if (height == AUTO)
			return AUTO;
		height = lh__percent(box->style, unit_ctx, value, unit,
				height);
	} else if (type == CSS_HEIGHT_SET) {
		height = FIXTOINT(css_unit_len2device_px(box->style, unit_ctx,
				value, unit));
	} else if (type == CSS_HEIGHT_AUTO && css_computed_aspect_ratio(
			box->style) != NULL && css_computed_width(box->style,
			&value, &unit) == CSS_WIDTH_SET &&
			css_unit_has_percent(value, unit) == false) {
		height = layout_plain_length(unit_ctx, box->style, value,
				unit);
		layout_handle_box_sizing(unit_ctx, box, 0, true, &height);
		layout_find_edges(unit_ctx, box);
		return layout_ratio_size(box, false, height);
	} else if (type == CSS_HEIGHT_AUTO && lh__box_is_absolute(box)) {
		return layout_style_inset_height(unit_ctx, box, false);
	} else if (type == CSS_HEIGHT_STRETCH || (type == CSS_HEIGHT_AUTO &&
			lh__box_is_flex_item(box) &&
			(lh__box_is_grid(box->parent) ||
			(lh__flex_main_is_horizontal(box->parent) &&
			css_computed_flex_wrap(box->parent->style) ==
			CSS_FLEX_WRAP_NOWRAP)) &&
			layout_has_auto_margin(box) == false &&
			layout_fills_line(box))) {
		height = layout_style_base(unit_ctx, box);
		return height == AUTO ? AUTO : max(0, height -
				layout_style_edges(unit_ctx, box, true, true));
	} else {
		return AUTO;
	}
	layout_handle_box_sizing(unit_ctx, box, 0, false, &height);
	return max(height, 0);
}

/**
 * Get a width limit of a picture for the limits of its container.
 *
 * \param percent  set if the limit is a percentage
 * \return width of the content, or -1 for a percentage
 */
static int layout_picture_limit(const css_unit_ctx *unit_ctx,
		const struct box *box, css_fixed value, css_unit unit,
		bool *percent)
{
	int width = layout_plain_length(unit_ctx, box->style, value, unit);

	*percent = width < 0;
	if (width > 0)
		layout_handle_box_sizing(unit_ctx, box, 0, true, &width);
	return width;
}

/**
 * Find what a picture adds to the limits of its container.
 *
 * A width or a largest width in percent lets the picture shrink to nothing.
 *
 * \param unit_ctx  length conversion context
 * \param box       box with the picture
 * \param min       set to the smallest width of the content
 * \param max       set to the largest width of the content
 */
static void layout_picture_limits(const css_unit_ctx *unit_ctx,
		struct box *box, int *min, int *max)
{
	const css_computed_style *style = box->style;
	css_fixed value = 0;
	css_unit unit = CSS_UNIT_PX;
	int width = AUTO, height = AUTO, low, high, least = 0, most = -1, base;
	bool shrinks = false, percent;

	base = layout_style_height(unit_ctx, box->parent);
	if (css_computed_height(style, &value, &unit) == CSS_HEIGHT_SET) {
		if (css_unit_has_percent(value, unit) == false)
			height = layout_plain_length(unit_ctx, style, value,
					unit);
		else if (base != AUTO)
			height = lh__percent(style, unit_ctx, value, unit,
					base);
		if (height != AUTO)
			layout_handle_box_sizing(unit_ctx, box, 0, false,
					&height);
	}
	low = layout_height_limit(unit_ctx, box, style, false, 0, base);
	high = layout_height_limit(unit_ctx, box, style, true, 0, base);
	unit = CSS_UNIT_PX;
	if (css_computed_width(style, &value, &unit) == CSS_WIDTH_SET) {
		width = layout_picture_limit(unit_ctx, box, value, unit,
				&shrinks);
		if (width < 0)
			width = AUTO;
	}
	unit = CSS_UNIT_PX;
	if (css_computed_max_width(style, &value, &unit) ==
			CSS_MAX_WIDTH_SET) {
		most = layout_picture_limit(unit_ctx, box, value, unit,
				&percent);
		shrinks = shrinks || percent;
	}
	unit = CSS_UNIT_PX;
	if (ns_computed_min_width(style, &value, &unit) == CSS_MIN_WIDTH_SET)
		least = max(layout_picture_limit(unit_ctx, box, value, unit,
				&percent), 0);
	if (ns_computed_min_width(style, &value, &unit) >=
			CSS_MIN_WIDTH_MIN_CONTENT && ns_computed_min_width(
			style, &value, &unit) != CSS_MIN_WIDTH_STRETCH) {
		int own = AUTO, across = height;

		picture_dimensions(unit_ctx, box, false, &own, &across, 0, -1,
				low, high);
		least = max(own, 0);
	}
	picture_dimensions(unit_ctx, box, false, &width, &height, least, most,
			low, high);
	if (css_computed_max_width(style, &value, &unit) >=
			CSS_MAX_WIDTH_MIN_CONTENT && css_computed_max_width(
			style, &value, &unit) != CSS_MAX_WIDTH_STRETCH) {
		int own = AUTO, across = height;

		picture_dimensions(unit_ctx, box, false, &own, &across, 0, -1,
				low, high);
		if (width > own || shrinks)
			width = own;
		shrinks = false;
	}
	*max = max(width, least);
	*min = shrinks ? least : *max;
	*max = max(*max, *min);
}

/**
 * Find how much wider a float makes a line.
 *
 * \param b       float with its largest width
 * \param beside  widths of the floats at the left and at the right, updated
 * \return the change of the width, which is negative if the float is below
 *         others
 */
static int layout_minmax_float(const struct box *b, int beside[2])
{
	uint8_t clear = css_computed_clear(b->children->style);
	int old = beside[0] + beside[1];

	if (clear == CSS_CLEAR_LEFT || clear == CSS_CLEAR_BOTH)
		beside[0] = 0;
	if (clear == CSS_CLEAR_RIGHT || clear == CSS_CLEAR_BOTH)
		beside[1] = 0;
	beside[b->type == BOX_FLOAT_RIGHT] += b->max_width;
	return beside[0] + beside[1] - old;
}

/**
 * Calculate minimum and maximum width of a line.
 *
 * \param first       a box in an inline container
 * \param line_min    updated to minimum width of line starting at first
 * \param line_max    updated to maximum width of line starting at first
 * \param first_line  true iff this is the first line in the inline container
 * \param line_has_height  updated to true or false, depending on line
 * \param font_func Font functions.
 * \return  first box in next line, or 0 if no more lines
 * \post  0 <= *line_min <= *line_max
 */
static struct box *
layout_minmax_line(struct box *first,
		   int *line_min,
		   int *line_max,
		   bool first_line,
		   bool *line_has_height,
		   const struct gui_layout_table *font_func,
		   const html_content *content)
{
	int max = 0, width, height, fixed, min, beside[2] = { 0, 0 }, most = 0;
	float frac;
	struct box *b;
	struct box *block;
	plot_font_style_t fstyle;
	struct text_min words = { 0 };
	bool need_min = (first->parent->flags & NEED_MIN) != 0;
	int text_indent = 0;

	assert(first->parent);
	assert(first->parent->parent);
	assert(first->parent->parent->style);

	block = first->parent->parent;
	*line_has_height = false;
	if (layout_has_indent(block->style, first_line, first))
		text_indent = words.run = layout_text_indent(
				&content->unit_len_ctx, block->style, 0);

	/* corresponds to the pass 1 loop in layout_line() */
	for (b = first; b; b = b->next) {
		enum css_width_e wtype;
		enum css_height_e htype;
		enum css_box_sizing_e bs;
		css_fixed value = 0;
		css_unit unit = CSS_UNIT_PX;

		assert(lh__box_is_inline_content(b));

		NSLOG(layout, DEBUG, "%p: max %i", b, max);

		if (b->type == BOX_BR) {
			b = b->next;
			break;
		}

		if (lh__box_is_float_box(b)) {
			assert(b->children);
			if (b->children->type == BOX_TABLE)
				layout_minmax_table(b->children, font_func,
						content);
			else
				layout_minmax_block(b->children, font_func,
						content);
			b->min_width = b->children->min_width;
			b->max_width = b->children->max_width;
			if (words.min < b->min_width)
				words.min = b->min_width;
			most = max(most, max);
			max += layout_minmax_float(b, beside);
			continue;
		}

		if (b->type == BOX_INLINE_BLOCK || b->type == BOX_INLINE_FLEX) {
			layout_minmax_block(b, font_func, content);
			if (lh__box_is_absolute(b))
				continue;
			layout_min_object(content, b, b->min_width, &words);
			max += b->max_width;
			if (b->next != NULL) {
				max += layout_space(content, b);
				layout_min_space(content, b, &words);
			}

			if (css_computed_position(b->style) !=
					CSS_POSITION_ABSOLUTE &&
					css_computed_position(b->style) !=
					CSS_POSITION_FIXED)
				*line_has_height = true;
			continue;
		}

		assert(b->style);
		font_plot_style_from_css(&content->unit_len_ctx, b->style, &fstyle);

		if (b->type == BOX_INLINE && !b->object &&
				!(b->flags & REPLACE_DIM) &&
				!(b->flags & IFRAME)) {
			fixed = frac = 0;
			calculate_mbp_width(&content->unit_len_ctx,
					b->style, LEFT, true, true, true,
					&fixed, &frac);
			if (!b->inline_end)
				calculate_mbp_width(&content->unit_len_ctx,
						b->style, RIGHT,
						true, true, true,
						&fixed, &frac);
			if (0 < fixed) {
				max += fixed;
				words.run += fixed;
			}
			*line_has_height = true;
		} else if (b->type == BOX_INLINE_END) {
			fixed = frac = 0;
			calculate_mbp_width(&content->unit_len_ctx,
					b->inline_end->style, RIGHT,
					true, true, true,
					&fixed, &frac);
			if (0 < fixed) {
				max += fixed;
				words.run += fixed;
			}

			if (b->next) {
				max += layout_space(content, b);
				layout_min_space(content, b, &words);
			}

			*line_has_height = true;
			continue;
		}

		if (lh__box_is_replace(b) == false) {
			/* inline non-replaced, 10.3.1 and 10.6.1 */
			if (!b->text)
				continue;

			if (layout_is_tab(b))
				b->width = layout_tab_width(content, b, max);
			if (b->width == UNKNOWN_WIDTH) {
				/** \todo handle errors */

				/* If it's a select element, we must use the
				 * width of the widest option text */
				if (b->parent->parent->gadget &&
						b->parent->parent->gadget->type
						== GADGET_SELECT) {
					int opt_maxwidth = 0;
					struct form_option *o;

					for (o = b->parent->parent->gadget->
							data.select.items; o;
							o = o->next) {
						int opt_width;
						font_func->width(&fstyle,
								o->text,
								strlen(o->text),
								&opt_width);

						if (opt_maxwidth < opt_width)
							opt_maxwidth =opt_width;
					}

					b->width = opt_maxwidth;
					if (nsoption_bool(core_select_menu) &&
							html_control_has_arrow(
							b->parent->parent))
						b->width += SCROLLBAR_WIDTH;

				} else {
					font_func->width(&fstyle, b->text,
						b->length, &b->width);
					b->flags |= MEASURED;
				}
			}
			max += b->width;
			if (need_min || layout_is_no_wrap(b->style))
				layout_min_text(content, b, &fstyle, &words);
			if (b->next) {
				max += layout_space(content, b);
				layout_min_space(content, b, &words);
			}

			*line_has_height = true;

			continue;
		}

		/* inline replaced, 10.3.2 and 10.6.2 */
		assert(b->style);

		if (layout_has_picture(b)) {
			layout_picture_limits(&content->unit_len_ctx, b, &height,
					&width);
			fixed = frac = 0;
			calculate_mbp_width(&content->unit_len_ctx, b->style,
					LEFT, true, true, true, &fixed, &frac);
			calculate_mbp_width(&content->unit_len_ctx, b->style,
					RIGHT, true, true, true, &fixed, &frac);
			layout_min_object(content, b, max(height + fixed, 0),
					&words);
			max += max(width + fixed, 0);
			if (b->next != NULL) {
				max += layout_space(content, b);
				layout_min_space(content, b, &words);
			}
			*line_has_height = true;
			continue;
		}

		bs = css_computed_box_sizing(block->style);

		/* calculate box width */
		wtype = css_computed_width_px(b->style,
				&content->unit_len_ctx, -1, &width);
		if (wtype == CSS_WIDTH_SET) {
			if (bs == CSS_BOX_SIZING_BORDER_BOX) {
				fixed = frac = 0;
				calculate_mbp_width(&content->unit_len_ctx,
						block->style, LEFT,
						false, true, true,
						&fixed, &frac);
				calculate_mbp_width(&content->unit_len_ctx,
						block->style, RIGHT,
						false, true, true,
						&fixed, &frac);
				if (width < fixed) {
					width = fixed;
				}
			}
			if (width < 0)
				width = 0;
		} else {
			width = AUTO;
		}

		/* height */
		htype = css_computed_height(b->style, &value, &unit);
		if (htype == CSS_HEIGHT_SET) {
			height = FIXTOINT(css_unit_len2device_px(
					b->style,
					&content->unit_len_ctx,
					value, unit));
		} else {
			height = AUTO;
		}

		if (b->object || (b->flags & (REPLACE_DIM | NATURAL_SIZE))) {
			if (b->object || (b->flags & NATURAL_SIZE) != 0) {
				int temp_height = height;
				picture_dimensions(
						&content->unit_len_ctx, b,
						false, &width, &temp_height,
						INT_MIN, INT_MAX,
						INT_MIN, INT_MAX);
			}

			fixed = frac = 0;
			if (bs == CSS_BOX_SIZING_BORDER_BOX) {
				calculate_mbp_width(&content->unit_len_ctx,
						b->style, LEFT,
						true, false, false,
						&fixed, &frac);
				calculate_mbp_width(&content->unit_len_ctx,
						b->style, RIGHT,
						true, false, false,
						&fixed, &frac);
			} else {
				calculate_mbp_width(&content->unit_len_ctx,
						b->style, LEFT,
						true, true, true,
						&fixed, &frac);
				calculate_mbp_width(&content->unit_len_ctx,
						b->style, RIGHT,
						true, true, true,
						&fixed, &frac);
			}
			if (0 < width + fixed)
				width += fixed;
		} else if (b->flags & IFRAME) {
			/* TODO: handle percentage widths properly */
			if (width == AUTO)
				width = layout_frame == 0 ? 300 : 150;

			fixed = frac = 0;
			if (bs == CSS_BOX_SIZING_BORDER_BOX) {
				calculate_mbp_width(&content->unit_len_ctx,
						b->style, LEFT,
						true, false, false,
						&fixed, &frac);
				calculate_mbp_width(&content->unit_len_ctx,
						b->style, RIGHT,
						true, false, false,
						&fixed, &frac);
			} else {
				calculate_mbp_width(&content->unit_len_ctx,
						b->style, LEFT,
						true, true, true,
						&fixed, &frac);
				calculate_mbp_width(&content->unit_len_ctx,
						b->style, RIGHT,
						true, true, true,
						&fixed, &frac);
			}

			if (0 < width + fixed)
				width += fixed;

		} else {
			/* form control with no object */
			if (width == AUTO)
				width = FIXTOINT(css_unit_len2device_px(
						b->style,
						&content->unit_len_ctx,
						INTTOFIX(1), CSS_UNIT_EM));
		}

		layout_min_object(content, b, width > 0 &&
				!box_has_percentage_max_width(b) ? width : 0,
				&words);
		if (width > 0)
			max += width;
		if (b->next != NULL) {
			max += layout_space(content, b);
			layout_min_space(content, b, &words);
		}

		*line_has_height = true;
	}

	max = max(max(max, most) + text_indent, 0);
	min = max(layout_min_end(&words), 0);
	if (max < min)
		max = min;

	*line_min = min;
	*line_max = max;

	NSLOG(layout, DEBUG,  "line_min %i, line_max %i", min, max);

	assert(b != first);
	assert(0 <= *line_min);
	assert(*line_min <= *line_max);
	return b;
}


/**
 * Calculate minimum and maximum width of an inline container.
 *
 * \param inline_container  box of type INLINE_CONTAINER
 * \param[out] has_height set to true if container has height
 * \param font_func Font functions.
 * \post  inline_container->min_width and inline_container->max_width filled in,
 *        0 <= inline_container->min_width <= inline_container->max_width
 */
static void
layout_minmax_inline_container(struct box *inline_container,
			       bool *has_height,
			       const struct gui_layout_table *font_func,
			       const html_content *content)
{
	struct box *child;
	int line_min = 0, line_max = 0;
	int min = 0, max = 0;
	bool first_line = true;
	bool line_has_height;

	assert(inline_container->type == BOX_INLINE_CONTAINER);

	/* check if the widths have already been calculated */
	if (inline_container->max_width != UNKNOWN_MAX_WIDTH)
		return;

	*has_height = false;

	for (child = inline_container->children; child; ) {
		child = layout_minmax_line(child, &line_min, &line_max,
				first_line, &line_has_height, font_func,
				content);
		if (min < line_min)
			min = line_min;
		if (max < line_max)
			max = line_max;
		first_line = false;
		*has_height |= line_has_height;
	}

	inline_container->min_width = min;
	inline_container->max_width = max;

	assert(0 <= inline_container->min_width &&
			inline_container->min_width <=
			inline_container->max_width);
}

/** Limit a box to the width that its height and aspect-ratio give. */
static void layout_minmax_ratio(const css_unit_ctx *unit_ctx, struct box *box,
		int *min, int *max)
{
	const css_computed_style *style = box->style;
	int height, width, base, low, high, least = 0, most = -1;

	if (css_computed_aspect_ratio(style) == NULL)
		return;
	height = layout_style_height(unit_ctx, box);
	base = layout_style_base(unit_ctx, box);
	low = layout_height_limit(unit_ctx, box, style, false, 0, base);
	high = layout_height_limit(unit_ctx, box, style, true, 0, base);
	layout_find_edges(unit_ctx, box);
	if (height == AUTO) {
		if (layout_has_picture(box))
			return;
		layout_ratio_limits(box, low, high, &least, &most);
		*min = within(*min, least, most);
		*max = within(*max, least, most);
		return;
	}
	height = within(height, low, high);
	width = layout_ratio_size(box, true, height);
	if (width == AUTO)
		return;
	if (layout_ratio_grows(box, true))
		width = max(width, *min);
	*min = *max = width;
}

/* exported function documented in html/layout_internal.h */
int layout_ratio_least(const css_unit_ctx *unit_ctx, struct box *box)
{
	int least = 0, most = -1;

	if (css_computed_aspect_ratio(box->style) == NULL)
		return 0;
	layout_find_edges(unit_ctx, box);
	layout_ratio_limits(box, layout_height_limit(unit_ctx, box, box->style,
			false, 0, layout_style_base(unit_ctx, box)), -1,
			&least, &most);
	return least;
}

/**
 * Find the width that a stretched picture has in a row of a known height.
 *
 * \param content  content of the container
 * \param flex     flex container
 * \param item     item with a picture
 * \param min      updated to the width with the edges
 * \param max      updated to the width with the edges
 */
static void layout_minmax_stretched(const html_content *content,
		struct box *flex, struct box *item, int *min, int *max)
{
	const css_unit_ctx *unit_ctx = &content->unit_len_ctx;
	enum css_align_self_e align = lh__box_align_self(flex, item);
	css_fixed value = 0;
	css_unit unit = CSS_UNIT_PX;
	int width = AUTO, height, up = 0, across = 0, minw, maxw, minh, maxh;
	int margin[4];
	float frac = 0;

	if (css_computed_flex_wrap(flex->style) != CSS_FLEX_WRAP_NOWRAP ||
			(align != CSS_ALIGN_SELF_STRETCH &&
			align != CSS_ALIGN_SELF_NORMAL) ||
			css_computed_width(item->style, &value, &unit) !=
			CSS_WIDTH_AUTO || css_computed_height(item->style,
			&value, &unit) != CSS_HEIGHT_AUTO ||
			css_computed_flex_basis(item->style, &value, &unit) !=
			CSS_FLEX_BASIS_AUTO)
		return;
	height = layout_style_height(unit_ctx, flex);
	if (height == AUTO)
		return;
	layout_find_dimensions(unit_ctx, 0, -1, item, item->style, NULL, NULL,
			&maxw, &minw, &maxh, &minh, margin, NULL, NULL);
	if (margin[TOP] == AUTO || margin[BOTTOM] == AUTO)
		return;
	calculate_mbp_width(unit_ctx, item->style, TOP, true, true, true, &up,
			&frac);
	calculate_mbp_width(unit_ctx, item->style, BOTTOM, true, true, true,
			&up, &frac);
	calculate_mbp_width(unit_ctx, item->style, LEFT, true, true, true,
			&across, &frac);
	calculate_mbp_width(unit_ctx, item->style, RIGHT, true, true, true,
			&across, &frac);
	height = within(max(height - up, 0), minh, maxh);
	layout_get_object_dimensions(unit_ctx, item, &width, &height, minw,
			maxw, minh, maxh);
	*min = *max = max(width + across, 0);
}

/**
 * Calculate minimum and maximum width of a block.
 *
 * \param block  box of type BLOCK, INLINE_BLOCK, or TABLE_CELL
 * \param font_func font functions
 * \param content The HTML content being layed out.
 * \post  block->min_width and block->max_width filled in,
 *        0 <= block->min_width <= block->max_width
 */
/**
 * Find what an item adds to the limits of a flex container.
 *
 * \param content     content of the container
 * \param horizontal  whether the items are in a row
 * \param item        item, with the limits of its content
 * \param min         updated to the smallest width
 * \param max         updated to the largest width
 */
static void layout_minmax_flex_item(const html_content *content,
		bool horizontal, struct box *item, int *min, int *max)
{
	const css_computed_style *style = item->style;
	const css_unit_ctx *unit_ctx = &content->unit_len_ctx;
	css_fixed value = 0, grow = 0, shrink = 0;
	css_unit unit = CSS_UNIT_PX;
	int edges = 0, inside = 0, extra, size, base, least, narrow, wide;
	float frac = 0;

	*min = item->min_width;
	*max = item->max_width;
	if (style == NULL)
		return;
	calculate_mbp_width(unit_ctx, style, LEFT, true, true, true, &edges,
			&frac);
	calculate_mbp_width(unit_ctx, style, RIGHT, true, true, true, &edges,
			&frac);
	calculate_mbp_width(unit_ctx, style, LEFT, false, true, true, &inside,
			&frac);
	calculate_mbp_width(unit_ctx, style, RIGHT, false, true, true, &inside,
			&frac);
	narrow = *min += min(edges, 0);
	wide = *max += min(edges, 0);
	extra = css_computed_box_sizing(style) == CSS_BOX_SIZING_BORDER_BOX ?
			edges - inside : edges;
	base = -1;
	switch (css_computed_width_px(style, unit_ctx, -1, &size)) {
	case CSS_WIDTH_SET:
		if (item->type != BOX_TABLE)
			*min = *max = base = max(size + extra, edges);
		break;
	case CSS_WIDTH_MIN_CONTENT:
		*max = *min;
		break;
	case CSS_WIDTH_MAX_CONTENT:
		*min = *max;
		break;
	case CSS_WIDTH_AUTO:
		if (css_computed_aspect_ratio(style) == NULL ||
				layout_has_picture(item))
			break;
		*min -= edges;
		*max -= edges;
		layout_minmax_ratio(unit_ctx, item, min, max);
		*min += edges;
		*max += edges;
		break;
	}
	least = min(*min, narrow);
	if (horizontal) {
		css_computed_flex_grow(style, &grow);
		css_computed_flex_shrink(style, &shrink);
		switch (css_computed_flex_basis(style, &value, &unit)) {
		case CSS_FLEX_BASIS_SET:
			size = layout_plain_length(unit_ctx, style, value,
					unit);
			base = size < 0 ? *max : max(size + extra, edges);
			break;
		case CSS_FLEX_BASIS_AUTO:
			break;
		case CSS_FLEX_BASIS_MIN_CONTENT:
			base = narrow;
			break;
		case CSS_FLEX_BASIS_MAX_CONTENT:
			base = wide;
			break;
		default:
			base = -1;
			break;
		}
		if (base >= 0 && shrink == 0) {
			*min = max(*min, base);
			*max = max(*max, base);
		}
		if (base >= 0 && grow == 0) {
			*max = min(*max, base);
			*min = min(*min, base);
		}
	}
	if (horizontal && css_computed_min_is_auto(style, false) &&
			lh__overflow_x(style) ==
			CSS_OVERFLOW_VISIBLE) {
		*min = max(*min, least);
		*max = max(*max, least);
	}
	if (css_computed_max_width(style, &value, &unit) ==
			CSS_MAX_WIDTH_SET) {
		size = layout_plain_length(unit_ctx, style, value, unit);
		if (size >= 0) {
			*min = min(*min, max(size + extra, edges));
			*max = min(*max, max(size + extra, edges));
		}
	}
	if (css_computed_min_width(style, &value, &unit) ==
			CSS_MIN_WIDTH_SET) {
		size = layout_plain_length(unit_ctx, style, value, unit);
		if (size >= 0) {
			*min = max(*min, max(size + extra, edges));
			*max = max(*max, max(size + extra, edges));
		}
	}
	*max = max(*max, *min);
}

/** Whether min-height gives a block a height without any content. */
static bool layout_has_least_height(const struct box *block)
{
	css_fixed value = 0;
	css_unit unit = CSS_UNIT_PX;

	return block->type == BOX_BLOCK && block->style != NULL &&
			css_computed_min_height(block->style, &value, &unit) ==
			CSS_MIN_HEIGHT_SET && value > 0 &&
			css_unit_has_percent(value, unit) == false;
}

/** Whether there is a float in a line or in a line of a block. */
static bool layout_holds_float(const struct box *box)
{
	const struct box *c;

	for (c = box->children; c != NULL; c = c->next)
		if (c->type == BOX_FLOAT_LEFT || c->type == BOX_FLOAT_RIGHT ||
				(c->type == BOX_INLINE_CONTAINER &&
				layout_holds_float(c)))
			return true;
	return false;
}

/** Whether the content of a block has no say in the width of the block. */
static bool layout_is_size_container(const struct box *block)
{
	lwc_string *type = block->style == NULL ||
			block->type == BOX_TABLE_CELL ? NULL :
			css_computed_container_type(block->style);

	return type != NULL && strncmp(lwc_string_data(type), "scroll", 6) != 0;
}

/** Get a width from a style without the edges of the box. */
static int layout_minmax_length(const css_unit_ctx *unit_ctx,
		const struct box *box, css_fixed value, css_unit unit)
{
	int width = FIXTOINT(css_unit_len2device_px(box->style, unit_ctx,
			value, unit));

	if (width > 0)
		layout_handle_box_sizing(unit_ctx, box, 0, true, &width);
	return width;
}

/**
 * Apply the widths of the style of a block to the limits of its content.
 *
 * Percentages are left out, because they need the width that is looked for.
 *
 * \param unit_ctx  length conversion context
 * \param box       the block
 * \param min       smallest width, without edges, updated
 * \param max       largest width, without edges, updated
 */
static void layout_minmax_style(const css_unit_ctx *unit_ctx,
		const struct box *box, int *min, int *max)
{
	const int own_min = *min, own_max = *max;
	const css_computed_style *style = box->style;
	css_unit unit = CSS_UNIT_PX;
	css_fixed value = 0;
	int low = *min, high = *max, limit;

	switch (css_computed_width(style, &value, &unit)) {
	case CSS_WIDTH_SET:
		if (css_unit_has_percent(value, unit) == false)
			low = high = max(layout_minmax_length(unit_ctx, box,
					value, unit), 0);
		break;
	case CSS_WIDTH_MIN_CONTENT:
		high = low;
		break;
	case CSS_WIDTH_MAX_CONTENT:
		low = high;
		break;
	default:
		break;
	}

	unit = CSS_UNIT_PX;
	switch (css_computed_max_width(style, &value, &unit)) {
	case CSS_MAX_WIDTH_SET:
		if (css_unit_has_percent(value, unit))
			break;
		limit = layout_minmax_length(unit_ctx, box, value, unit);
		if (limit >= 0) {
			low = min(low, limit);
			high = min(high, limit);
		}
		break;
	case CSS_MAX_WIDTH_MIN_CONTENT:
		low = min(low, own_min);
		high = min(high, own_min);
		break;
	case CSS_MAX_WIDTH_MAX_CONTENT:
		low = min(low, own_max);
		high = min(high, own_max);
		break;
	case CSS_MAX_WIDTH_FIT_CONTENT:
		low = min(low, own_min);
		high = min(high, own_max);
		break;
	default:
		break;
	}

	unit = CSS_UNIT_PX;
	switch (css_computed_min_width(style, &value, &unit)) {
	case CSS_MIN_WIDTH_SET:
		if (css_unit_has_percent(value, unit))
			break;
		limit = layout_minmax_length(unit_ctx, box, value, unit);
		low = max(low, limit);
		high = max(high, limit);
		break;
	case CSS_MIN_WIDTH_MIN_CONTENT:
		low = max(low, own_min);
		high = max(high, own_min);
		break;
	case CSS_MIN_WIDTH_MAX_CONTENT:
		low = max(low, own_max);
		high = max(high, own_max);
		break;
	case CSS_MIN_WIDTH_FIT_CONTENT:
		low = max(low, own_min);
		high = max(high, own_max);
		break;
	default:
		break;
	}
	*min = low;
	*max = max(low, high);
}

void layout_minmax_block(
		struct box *block,
		const struct gui_layout_table *font_func,
		const html_content *content)
{
	struct box *child;
	int min = 0, max = 0;
	int extra_fixed = 0;
	float extra_frac = 0;
	enum css_width_e wtype = CSS_WIDTH_AUTO;
	css_fixed width = 0;
	css_unit wunit = CSS_UNIT_PX;
	enum css_height_e htype = CSS_HEIGHT_AUTO;
	css_fixed height = 0;
	css_unit hunit = CSS_UNIT_PX;
	bool child_has_height = false;
	bool across = layout_is_across(block);

	assert(block->type == BOX_BLOCK ||
			block->type == BOX_FLEX ||
			block->type == BOX_INLINE_FLEX ||
			block->type == BOX_INLINE_BLOCK ||
			block->type == BOX_TABLE_CELL);

	/* check if the widths have already been calculated */
	if (block->max_width != UNKNOWN_MAX_WIDTH)
		return;

	if (block->style != NULL) {
		wtype = css_computed_width(block->style, &width, &wunit);
		htype = css_computed_height(block->style, &height, &hunit);
	}

	/* set whether the minimum width is of any interest for this box */
	if (((block->parent && lh__box_is_float_box(block->parent)) ||
			block->type == BOX_INLINE_BLOCK ||
			block->type == BOX_INLINE_FLEX ||
			lh__box_shrinks(block)) &&
			wtype != CSS_WIDTH_SET) {
		/* box shrinks to fit; need minimum width */
		block->flags |= NEED_MIN;
	} else if (block->type == BOX_TABLE_CELL) {
		/* box shrinks to fit; need minimum width */
		block->flags |= NEED_MIN;
	} else if (block->parent && (block->parent->flags & NEED_MIN) &&
			wtype != CSS_WIDTH_SET) {
		/* box inside shrink-to-fit context; need minimum width */
		block->flags |= NEED_MIN;
	} else if (block->style != NULL && (wtype == CSS_WIDTH_MIN_CONTENT ||
			css_computed_min_width(block->style, &width, &wunit) ==
			CSS_MIN_WIDTH_MIN_CONTENT ||
			css_computed_max_width(block->style, &width, &wunit) ==
			CSS_MAX_WIDTH_MIN_CONTENT)) {
		block->flags |= NEED_MIN;
	} else if (lh__box_is_flex_item(block)) {
		/* box is flex item */
		block->flags |= NEED_MIN;
	}

	if (block->gadget && (block->gadget->type == GADGET_TEXTBOX ||
			block->gadget->type == GADGET_PASSWORD ||
			block->gadget->type == GADGET_FILE ||
			block->gadget->type == GADGET_TEXTAREA) &&
			block->style && (wtype == CSS_WIDTH_AUTO ||
			(css_computed_width(block->style, &width, &wunit) ==
			CSS_WIDTH_SET && css_unit_has_percent(width,
			wunit)))) {
		css_fixed size = INTTOFIX(11);
		css_unit unit = CSS_UNIT_EM;

		if (block->control == HTML_CONTROL_RANGE)
			size = INTTOFIX(12);
		else if (block->control == HTML_CONTROL_RANGE_UP)
			size = FLTTOFIX(1.2);
		max = FIXTOINT(css_unit_len2device_px(block->style,
				&content->unit_len_ctx, size, unit));
		min = wtype == CSS_WIDTH_AUTO ? max : 0;

		block->flags |= HAS_HEIGHT;
	}

	if (block->gadget && (block->gadget->type == GADGET_RADIO ||
			block->gadget->type == GADGET_CHECKBOX) &&
			block->style && wtype == CSS_WIDTH_AUTO) {
		css_fixed size = INTTOFIX(1);
		css_unit unit = CSS_UNIT_EM;

		/* form checkbox or radio button
		 * if width is AUTO, set it to 1em */
		min = max = FIXTOINT(css_unit_len2device_px(block->style,
				&content->unit_len_ctx, size, unit));

		block->flags |= HAS_HEIGHT;
	}

	if (layout_has_picture(block)) {
		block->flags |= HAS_HEIGHT;
		if (lh__box_is_flex_item(block) == false) {
			layout_picture_limits(&content->unit_len_ctx, block,
					&min, &max);
			calculate_mbp_width(&content->unit_len_ctx,
					block->style, LEFT, true, true, true,
					&extra_fixed, &extra_frac);
			calculate_mbp_width(&content->unit_len_ctx,
					block->style, RIGHT, true, true, true,
					&extra_fixed, &extra_frac);
			block->min_width = max(min + extra_fixed, 0);
			block->max_width = max(max + extra_fixed, 0);
			return;
		}
		layout_picture_limits(&content->unit_len_ctx, block, &min,
				&max);
		min = max;
	} else if (block->object) {
		if (content_get_type(block->object) == CONTENT_HTML) {
			layout_minmax_block(html_get_box_tree(block->object),
					font_func, content);
			min = html_get_box_tree(block->object)->min_width;
			max = html_get_box_tree(block->object)->max_width;
		} else {
			min = max = own_size(block, html_object_width(
					&content->unit_len_ctx,
					block->object));
		}

		block->flags |= HAS_HEIGHT;
	} else if (block->flags & IFRAME) {
		/** \todo do we need to know the min/max width of the iframe's
		 * content? */
		block->flags |= HAS_HEIGHT;
	} else if (across) {
		min = max = layout_turned_extent(block, (html_content *)
				content);
		block->flags |= HAS_HEIGHT | MAKE_HEIGHT;
	} else {
		/* recurse through children */
		for (child = block->children; child; child = child->next) {
			switch (child->type) {
			case BOX_FLEX:
			case BOX_BLOCK:
				layout_minmax_block(child, font_func,
						content);
				if (child->flags & HAS_HEIGHT)
					child_has_height = true;
				break;
			case BOX_INLINE_CONTAINER:
				if (block->flags & NEED_MIN)
					child->flags |= NEED_MIN;

				layout_minmax_inline_container(child,
						&child_has_height, font_func,
						content);
				if (child_has_height &&
						child ==
						child->parent->children) {
					block->flags |= MAKE_HEIGHT;
				}
				break;
			case BOX_TABLE:
				layout_minmax_table(child, font_func,
						content);
				/* todo: fix for zero height tables */
				child_has_height = true;
				child->flags |= MAKE_HEIGHT;
				break;
			default:
				assert(0);
			}
			assert(child->max_width != UNKNOWN_MAX_WIDTH);

			if (child->style != NULL && child->prev != NULL &&
					child->type != BOX_INLINE_CONTAINER &&
					css_computed_clear(child->style) !=
					CSS_CLEAR_NONE &&
					layout_holds_float(child->prev))
				block->flags |= HAS_HEIGHT;

			if (child->style &&
					(css_computed_position(child->style) ==
							CSS_POSITION_ABSOLUTE ||
					css_computed_position(child->style) ==
							CSS_POSITION_FIXED)) {
				/* This child is positioned out of normal flow,
				 * so it will have no affect on width */
				continue;
			}

			if (lh__box_is_flex_container(block) &&
			    !lh__box_is_grid(block)) {
				bool row = lh__flex_main_is_horizontal(block);
				int least, most;

				layout_minmax_flex_item(content, row, child,
						&least, &most);
				if (row && layout_has_picture(child))
					layout_minmax_stretched(content, block,
							child, &least, &most);
				min = row && css_computed_flex_wrap(
						block->style) ==
						CSS_FLEX_WRAP_NOWRAP ?
						min + least : max(min, least);
				max = row ? max + most : max(max, most);
			} else {
				if (min < child->min_width)
					min = child->min_width;
				if (max < child->max_width)
					max = child->max_width;
			}

			if (child_has_height)
				block->flags |= HAS_HEIGHT;
		}
	}
	min = max(min, 0);
	if (lh__box_is_flex_container(block))
		max = max(max, min);
	if (block->style != NULL && css_computed_contain(block->style) !=
			NULL && block->gadget == NULL) {
		min = layout_contain_size(&content->unit_len_ctx, block, true,
				min);
		max = layout_contain_size(&content->unit_len_ctx, block, true,
				max);
		if (layout_contain_size(&content->unit_len_ctx, block, false,
				0) > 0)
			block->flags |= HAS_HEIGHT | MAKE_HEIGHT;
	}

	if (lh__box_is_flex_container(block) && !lh__box_is_grid(block)) {
		min = max(min, 0);
		max = max(max, min);
	}
	if (across == false && lh__box_is_flex_container(block) &&
			!lh__box_is_grid(block) &&
			lh__flex_main_is_horizontal(block)) {
		css_fixed gap = 0;
		css_unit unit = CSS_UNIT_PX;
		int count = 0;

		for (child = block->children; child; child = child->next)
			if (!lh__box_is_absolute(child))
				count++;
		if (count > 1 && css_computed_column_gap(block->style, &gap,
				&unit) == CSS_COLUMN_GAP_SET &&
				!css_unit_has_percent(gap, unit)) {
			count = (count - 1) * FIXTOINT(css_unit_len2device_px(
					block->style, &content->unit_len_ctx,
					gap, unit));
			max += count;
			if (css_computed_flex_wrap(block->style) ==
					CSS_FLEX_WRAP_NOWRAP)
				min += count;
		}
	}

	if (lh__box_is_flex_container(block))
		block->flags |= HAS_HEIGHT;
	if (across == false && lh__box_is_grid(block) &&
			layout_contain_has_size(block) == false)
		layout_grid_minmax(block, content, &min, &max);

	if (across == false && columns_wanted(block))
		columns_minmax(content, block, &min, &max);
	if (across == false && layout_is_size_container(block))
		min = max = 0;

	if (block->style != NULL && block->gadget == NULL &&
			block->object == NULL &&
			layout_has_scrollbar(block, RIGHT)) {
		min += SCROLLBAR_WIDTH + layout_bar(block, LEFT);
		max += SCROLLBAR_WIDTH + layout_bar(block, LEFT);
	}

	if (max < min) {
		box_dump(stderr, block, 0, true);
		assert(0);
	}

	if (block->type != BOX_TABLE_CELL && !lh__box_is_flex_item(block))
		layout_minmax_ratio(&content->unit_len_ctx, block, &min, &max);

	if ((block->flags & NATURAL_SIZE) == 0) {
		block->natural[0] = min;
		block->natural[1] = max;
	}

	/* fixed width takes priority */
	if (block->type != BOX_TABLE_CELL && !lh__box_is_flex_item(block))
		layout_minmax_style(&content->unit_len_ctx, block, &min, &max);

	if ((htype == CSS_HEIGHT_SET && css_unit_has_percent(height, hunit) ==
			false && height > INTTOFIX(0)) ||
			layout_has_least_height(block) || (max > 0 &&
			block->style != NULL && css_computed_aspect_ratio(
			block->style) != NULL)) {
		block->flags |= MAKE_HEIGHT;
		block->flags |= HAS_HEIGHT;
	}

	/* add margins, border, padding to min, max widths */
	/* A percentage of the width that is looked for counts as nothing. */
	calculate_mbp_width(&content->unit_len_ctx, block->style, LEFT,
			false, true, true, &extra_fixed, &extra_frac);
	calculate_mbp_width(&content->unit_len_ctx, block->style, RIGHT,
			false, true, true, &extra_fixed, &extra_frac);

	calculate_mbp_width(&content->unit_len_ctx, block->style, LEFT,
			true, false, false, &extra_fixed, &extra_frac);
	calculate_mbp_width(&content->unit_len_ctx, block->style, RIGHT,
			true, false, false, &extra_fixed, &extra_frac);

	if (extra_fixed < 0)
		extra_fixed = 0;
	min = min(max(min, 0), INT_MAX / 4);
	max = min(max(max, min), INT_MAX / 4);
	extra_fixed = min(extra_fixed, INT_MAX / 4);
	block->min_width = min + extra_fixed;
	block->max_width = max + extra_fixed;

	assert(0 <= block->min_width);
	assert(block->min_width <= block->max_width);
}


/** Forget the widths of the boxes in a box that depend on its height. */
static void layout_forget_limits(struct box *box)
{
	struct box *c;

	box->max_width = UNKNOWN_MAX_WIDTH;
	for (c = box->children; c != NULL; c = c->next)
		if (c->height_limits || c->type == BOX_INLINE_CONTAINER ||
				lh__box_is_float_box(c))
			layout_forget_limits(c);
}

/* exported function documented in html/layout_internal.h */
void layout_minmax_again(struct box *block, int height,
		const html_content *content)
{
	const struct box *box = known_height_box;
	int old = known_height;

	if (block->max_width == UNKNOWN_MAX_WIDTH)
		return;
	known_height_box = block;
	known_height = height;
	layout_forget_limits(block);
	if (block->type == BOX_TABLE)
		layout_minmax_table(block, content->font_func, content);
	else
		layout_minmax_block(block, content->font_func, content);
	known_height_box = box;
	known_height = old;
}

/** Add the bottom margin of a box in normal flow to the current margin. */
static void layout_bottom_margin(const struct box *box, int *max_pos_margin,
		int *max_neg_margin)
{
	if (box->holder != NULL || (box->style != NULL &&
			lh__box_is_absolute(box)))
		return;
	if (*max_pos_margin < box->margin[BOTTOM])
		*max_pos_margin = box->margin[BOTTOM];
	else if (*max_neg_margin < -box->margin[BOTTOM])
		*max_neg_margin = -box->margin[BOTTOM];
}

/** Whether a box shows a text that the user can change. */
static inline bool layout_is_text_field(const struct box *box)
{
	return box->gadget != NULL && (box->gadget->type == GADGET_TEXTAREA ||
			box->gadget->type == GADGET_PASSWORD ||
			box->gadget->type == GADGET_TEXTBOX);
}

/** Tell if a block starts a formatting context without its overflow. */
static inline bool layout_is_flow_root(const struct box *box)
{
	return box->type == BOX_BLOCK && box->style != NULL &&
			(css_computed_display_static(box->style) ==
			CSS_DISPLAY_FLOW_ROOT || layout_place_is_root(box) ||
			layout_contain_is_root(box) ||
			layout_is_turned(box) || layout_is_text_field(box) ||
			layout_is_size_container(box) || columns_wanted(box));
}

/** Get the vertical overflow that a box has for its own layout. */
static enum css_overflow_e layout_overflow_y(const struct box *box)
{
	enum css_overflow_e overflow = box_overflow_y(box);

	return overflow == CSS_OVERFLOW_CLIP ? CSS_OVERFLOW_VISIBLE : overflow;
}

/** Whether the bottom margins of the children stay inside a box. */
static bool layout_keeps_bottom_margin(const struct box *box)
{
	return box->type == BOX_BLOCK && ((box->flags & MAKE_HEIGHT) != 0 ||
			box->border[BOTTOM].width != 0 ||
			box->padding[BOTTOM] != 0);
}

/** Whether a block has nothing inside, or only positioned boxes. */
static bool layout_has_no_flow(const struct box *box)
{
	const struct box *c;

	for (c = box->children; c != NULL; c = c->next)
		if (c->style == NULL || (css_computed_position(c->style) !=
				CSS_POSITION_ABSOLUTE &&
				css_computed_position(c->style) !=
				CSS_POSITION_FIXED))
			return false;
	return true;
}

/** Get the height of a box without lines: a list marker needs one line. */
static int layout_empty_item(const html_content *content,
		const struct box *box)
{
	return box->list_marker == NULL || box->style == NULL ? 0 :
			layout_line_height(&content->unit_len_ctx,
			box->style);
}

/** Whether an inline element has a margin, border or padding at its sides. */
static bool layout_has_sides(const css_computed_style *style)
{
	css_fixed value = 0;
	css_unit unit;

	if ((css_computed_margin_left(style, &value, &unit) ==
			CSS_MARGIN_SET && value != 0) ||
			(css_computed_margin_right(style, &value, &unit) ==
			CSS_MARGIN_SET && value != 0))
		return true;
	css_computed_padding_left(style, &value, &unit);
	if (value != 0)
		return true;
	css_computed_padding_right(style, &value, &unit);
	if (value != 0)
		return true;
	if (css_computed_border_left_style(style) > CSS_BORDER_STYLE_HIDDEN) {
		css_computed_border_left_width(style, &value, &unit);
		if (value != 0)
			return true;
	}
	if (css_computed_border_right_style(style) > CSS_BORDER_STYLE_HIDDEN) {
		css_computed_border_right_width(style, &value, &unit);
		return value != 0;
	}
	return false;
}

/**
 * Tell if an inline container has no lines, only floats and spaces.
 *
 * Margins collapse through such a container.
 */
static bool layout_has_no_lines(const struct box *box)
{
	const struct box *c;

	if (box->type != BOX_INLINE_CONTAINER || box->children == NULL ||
			box->parent->gadget != NULL)
		return false;
	for (c = box->children; c != NULL; c = c->next) {
		if (lh__box_is_float_box(c) || lh__box_is_absolute(c) ||
				(c->type == BOX_INLINE_END &&
				c->object == NULL))
			continue;
		if (c->type == BOX_INLINE && c->object == NULL &&
				c->gadget == NULL && c->style != NULL &&
				(c->flags & (REPLACE_DIM | IFRAME |
				IS_REPLACED)) == 0 &&
				layout_has_sides(c->style) == false)
			continue;
		if (c->type != BOX_TEXT || c->object != NULL ||
				c->text == NULL || (c->length != 0 &&
				(c->length != 1 || c->text[0] != ' ')) ||
				css_computed_white_space(c->style) ==
				CSS_WHITE_SPACE_PRE ||
				css_computed_white_space(c->style) ==
				CSS_WHITE_SPACE_PRE_WRAP)
			return false;
	}
	return true;
}

/** Whether the margin of the first child of a block can be the block's own. */
static bool layout_starts_with_block(const struct box *box)
{
	return box->type == BOX_BLOCK && box->object == NULL &&
			box->gadget == NULL && box->children != NULL &&
			(box->flags & (IFRAME | NATURAL_SIZE | REPLACE_DIM)) ==
			0 && layout_has_no_flow(box) == false;
}

/**
 * Find next block that current margin collapses to.
 *
 * \param  unit_len_ctx  Length conversion context
 * \param  box    box to start tree-order search from (top margin is included)
 * \param  block  box responsible for current block fromatting context
 * \param  viewport_height  height of viewport in px
 * \param  max_pos_margin  updated to to maximum positive margin encountered
 * \param  max_neg_margin  updated to to maximum negative margin encountered
 * \return  next box that current margin collapses to, or NULL if none.
 */
static struct box*
layout_next_margin_block(
		const css_unit_ctx *unit_len_ctx,
		struct box *box,
		struct box *block,
		int viewport_height,
		int *max_pos_margin,
		int *max_neg_margin)
{
	assert(block != NULL);

	while (box != NULL) {

		if (block->multicol != NULL && columns_is_spanner(box))
			return box;
		if (box->type == BOX_INLINE_CONTAINER || (box->style &&
				(css_computed_position(box->style) !=
					CSS_POSITION_ABSOLUTE &&
				 css_computed_position(box->style) !=
					CSS_POSITION_FIXED))) {
			/* Not positioned */

			/* Get margins */
			if (box->style) {
				layout_find_dimensions(unit_len_ctx,
						box->parent->width,
						viewport_height, box,
						box->style,
						NULL, NULL, NULL, NULL,
						NULL, NULL, box->margin,
						box->padding, box->border);

				/* Apply top margin */
				if (*max_pos_margin < box->margin[TOP])
					*max_pos_margin = box->margin[TOP];
				else if (*max_neg_margin < -box->margin[TOP])
					*max_neg_margin = -box->margin[TOP];
			}

			/* Check whether box is the box current margin collapses
			 * to */
			if (((box->flags & MAKE_HEIGHT) != 0 &&
					layout_starts_with_block(box) ==
					false) ||
					(box->list_marker != NULL &&
					box->children == NULL) ||
					box->type == BOX_FLEX ||
					box->border[TOP].width ||
					box->padding[TOP] ||
					(box->style &&
					layout_overflow_y(box) !=
					CSS_OVERFLOW_VISIBLE) ||
					layout_is_flow_root(box) ||
					(box->type == BOX_BLOCK &&
					(box->border[BOTTOM].width ||
					box->padding[BOTTOM]) &&
					layout_has_no_flow(box)) ||
					(box->type == BOX_INLINE_CONTAINER &&
					(!box_is_first_child(box) ||
					(box->parent->flags & MAKE_HEIGHT) !=
					0) && !layout_has_no_lines(box))) {
				/* Collapse to this box; return it */
				return box;
			}
		}


		/* Find next box */
		if (box->type == BOX_BLOCK && !box->object && box->children &&
				box->style && lh__box_is_absolute(box) ==
				false && layout_overflow_y(box) ==
				CSS_OVERFLOW_VISIBLE &&
				layout_is_flow_root(box) == false) {
			/* Down into children. */
			box = box->children;
		} else {
			if (!box->next) {
				/* No more siblings:
				 * Go up to first ancestor with a sibling. */
				do {
					/* Apply bottom margin */
					layout_bottom_margin(box, max_pos_margin,
						max_neg_margin);

					box = box->parent;
					if (box != block &&
						layout_keeps_bottom_margin(box))
						return box;
				} while (box != block && !box->next);

				if (box == block) {
					/* Margins don't collapse with stuff
					 * outside the block formatting context
					 */
					return block;
				}
			}

			/* Apply bottom margin */
			layout_bottom_margin(box, max_pos_margin,
						max_neg_margin);

			/* To next sibling. */
			box = box->next;

			/* Get margins */
			if (box->style) {
				layout_find_dimensions(unit_len_ctx,
						box->parent->width,
						viewport_height, box,
						box->style,
						NULL, NULL, NULL, NULL,
						NULL, NULL, box->margin,
						box->padding, box->border);
			}
		}
	}

	return NULL;
}


/**
 * Find y coordinate which clears all floats on left and/or right.
 *
 * \param  fl	  first float in float list
 * \param  clear  type of clear
 * \return  y coordinate relative to ancestor box for floats
 */
static int layout_clear(struct box *fl, enum css_clear_e clear)
{
	int y = 0;
	for (; fl; fl = fl->next_float) {
		if ((clear == CSS_CLEAR_LEFT || clear == CSS_CLEAR_BOTH) &&
				fl->type == BOX_FLOAT_LEFT)
			if (y < fl->y + fl->height)
				y = fl->y + fl->height;
		if ((clear == CSS_CLEAR_RIGHT || clear == CSS_CLEAR_BOTH) &&
				fl->type == BOX_FLOAT_RIGHT)
			if (y < fl->y + fl->height)
				y = fl->y + fl->height;
	}
	return y;
}


/**
 * Find left and right edges in a vertical range.
 *
 * \param  fl	  first float in float list
 * \param  y0	  start of y range to search
 * \param  y1	  end of y range to search
 * \param  x0	  start left edge, updated to available left edge
 * \param  x1	  start right edge, updated to available right edge
 * \param  left	  returns float on left if present
 * \param  right  returns float on right if present
 */
static void
find_sides(struct box *fl,
	   int y0, int y1,
	   int *x0, int *x1,
	   struct box **left,
	   struct box **right)
{
	int fy0, fy1, fx0, fx1;

	NSLOG(layout, DEBUG, "y0 %i, y1 %i, x0 %i, x1 %i", y0, y1, *x0, *x1);

	*left = *right = 0;
	for (; fl; fl = fl->next_float) {
		fy1 = fl->y + fl->height;
		if (fy1 < y0) {
			/* Floats are sorted in order of decreasing bottom pos.
			 * Past here, all floats will be too high to concern us.
			 */
			return;
		}
		fy0 = fl->y;
		if (y0 < fy1 && fy0 <= y1) {
			if (fl->type == BOX_FLOAT_LEFT) {
				fx1 = fl->x + fl->width;
				if (*x0 < fx1) {
					*x0 = fx1;
					*left = fl;
				}
			} else {
				fx0 = fl->x;
				if (fx0 < *x1) {
					*x1 = fx0;
					*right = fl;
				}
			}
		}
	}

	NSLOG(layout, DEBUG,  "x0 %i, x1 %i, left %p, right %p", *x0, *x1,
	      *left, *right);
}




/**
 * Solve the width constraint as given in CSS 2.1 section 10.3.3.
 *
 * \param  box              Box to solve constraint for
 * \param  available_width  Max width available in pixels
 * \param  width	    Current box width
 * \param  lm		    Min left margin required to avoid floats in px.
 *				zero if not applicable
 * \param  rm		    Min right margin required to avoid floats in px.
 *				zero if not applicable
 * \param  max_width	    Box max-width ( -ve means no max-width to apply)
 * \param  min_width	    Box min-width ( <=0 means no min-width to apply)
 * \return		    New box width
 *
 * \post \a box's left/right margins will be updated.
 */
static int
layout_solve_width(struct box *box,
		   int available_width,
		   int width,
		   int lm,
		   int rm,
		   int max_width,
		   int min_width)
{
	bool auto_width = false;

	/* Increase specified left/right margins */
	if (box->margin[LEFT] != AUTO && box->margin[LEFT] < lm &&
			box->margin[LEFT] >= 0)
		box->margin[LEFT] = lm;
	if (box->margin[RIGHT] != AUTO && box->margin[RIGHT] < rm &&
			box->margin[RIGHT] >= 0)
		box->margin[RIGHT] = rm;

	/* Find width */
	if (width == AUTO) {
		int margin_left = box->margin[LEFT];
		int margin_right = box->margin[RIGHT];

		if (margin_left == AUTO) {
			margin_left = lm;
		}
		if (margin_right == AUTO) {
			margin_right = rm;
		}

		width = available_width -
				(margin_left + box->border[LEFT].width +
				box->padding[LEFT] + box->padding[RIGHT] +
				box->border[RIGHT].width + margin_right);
		width = width < 0 ? 0 : width;
		auto_width = true;
	}

	if (max_width >= 0 && width > max_width) {
		/* max-width is admissable and width exceeds max-width */
		width = max_width;
		auto_width = false;
	}

	if (min_width > 0 && width < min_width) {
		/* min-width is admissable and width is less than max-width */
		width = min_width;
		auto_width = false;
	}

	/* Width was auto, and unconstrained by min/max width, so we're done */
	if (auto_width) {
		/* any other 'auto' become 0 or the minimum required values */
		if (box->margin[LEFT] == AUTO) {
			box->margin[LEFT] = lm;
		}
		if (box->margin[RIGHT] == AUTO) {
			box->margin[RIGHT] = rm;
		}
		return width;
	}

	/* Width was not auto, or was constrained by min/max width
	 * Need to compute left/right margins */

	/* HTML alignment (only applies to over-constrained boxes) */
	if (box->margin[LEFT] != AUTO && box->margin[RIGHT] != AUTO &&
			box->parent != NULL && box->parent->style != NULL) {
		switch (css_computed_text_align(box->parent->style)) {
		case CSS_TEXT_ALIGN_LIBCSS_RIGHT:
			box->margin[LEFT] = AUTO;
			box->margin[RIGHT] = 0;
			break;
		case CSS_TEXT_ALIGN_LIBCSS_CENTER:
			box->margin[LEFT] = box->margin[RIGHT] = AUTO;
			break;
		case CSS_TEXT_ALIGN_LIBCSS_LEFT:
			box->margin[LEFT] = 0;
			box->margin[RIGHT] = AUTO;
			break;
		default:
			/* Leave it alone; no HTML alignment */
			break;
		}
	}

	if (box->margin[LEFT] == AUTO && box->margin[RIGHT] == AUTO) {
		/* make the margins equal, centering the element */
		box->margin[LEFT] = box->margin[RIGHT] =
				(available_width - lm - rm -
				(box->border[LEFT].width + box->padding[LEFT] +
				width + box->padding[RIGHT] +
				box->border[RIGHT].width)) / 2;

		if (box->margin[LEFT] < 0) {
			box->margin[RIGHT] += box->margin[LEFT];
			box->margin[LEFT] = 0;
		}

		box->margin[LEFT] += lm;

	} else if (box->margin[LEFT] == AUTO) {
		box->margin[LEFT] = available_width - lm -
				(box->border[LEFT].width + box->padding[LEFT] +
				width + box->padding[RIGHT] +
				box->border[RIGHT].width + box->margin[RIGHT]);
		box->margin[LEFT] = box->margin[LEFT] < lm
				? lm : box->margin[LEFT];
	} else if (box->margin[RIGHT] != AUTO && box->parent != NULL &&
			box->parent->style != NULL && css_computed_direction(
			box->parent->style) == CSS_DIRECTION_RTL) {
		box->margin[LEFT] = available_width - lm -
				(box->border[LEFT].width + box->padding[LEFT] +
				width + box->padding[RIGHT] +
				box->border[RIGHT].width + box->margin[RIGHT]);
	} else {
		/* margin-right auto or "over-constrained" */
		box->margin[RIGHT] = available_width - rm -
				(box->margin[LEFT] + box->border[LEFT].width +
				 box->padding[LEFT] + width +
				 box->padding[RIGHT] +
				 box->border[RIGHT].width);
	}

	return width;
}


/**
 * Set the margins of the annotation of a ruby element, so that its letters are
 * right above those of the text. It uses the space that the line of the text
 * has there, the line only gets higher if that is not enough.
 */
static void layout_place_ruby(const css_unit_ctx *unit_len_ctx,
		struct box *note)
{
	const css_computed_style *style = note->parent->style;
	int height = layout_line_height(unit_len_ctx, note->style);
	int base = layout_baseline(unit_len_ctx, style,
			layout_line_height(unit_len_ctx, style));
	int own_base = layout_baseline(unit_len_ctx, note->style, height);
	int own_ascent, own_descent, ascent, descent, more;

	layout_font_extent(unit_len_ctx, style, &ascent, &descent);
	layout_font_extent(unit_len_ctx, note->style, &own_ascent,
			&own_descent);
	more = max(0, own_ascent + own_descent + ascent - base);
	note->margin[TOP] = more + base - ascent - own_descent - own_base;
	note->margin[BOTTOM] = note->next == NULL ? 0 : more -
			note->margin[TOP] - height;
}

/**
 * Give a text field its usual size where the style has none. It does not
 * shrink to fit the text in it.
 *
 * \param unit    length conversion context
 * \param box     any box
 * \param width   updated if it is AUTO
 * \param height  updated if it is AUTO
 * \return whether the box is a text field
 */
static bool layout_control_size(const css_unit_ctx *unit,
		const struct box *box, int *width, int *height)
{
	float lines = 0, wide = 11;

	if (box->gadget == NULL)
		return false;
	if (box->control == HTML_CONTROL_RANGE)
		wide = 12, lines = 1.2;
	else if (box->control == HTML_CONTROL_RANGE_UP)
		wide = 1.2, lines = 12;
	switch (box->gadget->type) {
	case GADGET_TEXTAREA:
		if (*height == AUTO)
			*height = 2 * layout_line_height(unit, box->style);
		break;
	case GADGET_FILE:
		lines = 1.5;
		break;
	case GADGET_TEXTBOX:
	case GADGET_PASSWORD:
		break;
	default:
		return false;
	}
	if (*width == AUTO)
		*width = FIXTOINT(css_unit_len2device_px(box->style, unit,
				FLTTOFIX(wide), CSS_UNIT_EM));
	if (*height == AUTO && lines > 0)
		*height = FIXTOINT(css_unit_len2device_px(box->style, unit,
				FLTTOFIX(lines), CSS_UNIT_EM));
	return true;
}

/**
 * Compute dimensions of box, margins, paddings, and borders for a block-level
 * element.
 *
 * \param  unit_len_ctx          Length conversion context
 * \param  available_width  Max width available in pixels
 * \param  viewport_height  Height of viewport in pixels or -ve if unknown
 * \param  lm		    min left margin required to avoid floats in px.
 *				zero if not applicable
 * \param  rm		    min right margin required to avoid floats in px.
 *				zero if not applicable
 * \param  box		    box to find dimensions of. updated with new width,
 *			    height, margins, borders and paddings
 *
 * See CSS 2.1 10.3.3, 10.3.4, 10.6.2, and 10.6.3.
 */
static void
layout_block_find_dimensions(
		const css_unit_ctx *unit_len_ctx,
		int available_width,
		int viewport_height,
		int lm,
		int rm,
		struct box *box)
{
	int width, max_width, min_width, fixed;
	int height, max_height, min_height;
	int *margin = box->margin;
	int *padding = box->padding;
	struct box_border *border = box->border;
	const css_computed_style *style = box->style;

	layout_find_dimensions(unit_len_ctx, available_width, viewport_height, box,
			style, &width, &height, &max_width, &min_width,
			&max_height, &min_height, margin, padding, border);

	if (layout_has_picture(box) == false && css_computed_width_px(style,
			unit_len_ctx, available_width, &fixed) ==
			CSS_WIDTH_STRETCH)
		width = AUTO;
	else if (width == AUTO && layout_is_across(box))
		width = box->natural[1];
	if (layout_has_picture(box)) {
		/* block-level replaced element, see 10.3.4 and 10.6.2 */
		layout_get_object_dimensions(unit_len_ctx, box,
				&width, &height,
				min_width, max_width, min_height, max_height);
	} else if (layout_control_size(unit_len_ctx, box, &width, &height)) {
		width = max(width, 0);
	} else if (width == AUTO && lh__box_shrinks(box)) {
		width = max(0, min(max(box->min_width, available_width),
				box->max_width) - lh__delta_outer_width(box));
	}

	box->width = layout_solve_width(box, available_width, width, lm, rm,
			max_width, min_width);
	box->height = height;
	layout_ratio_height(box);

	if (margin[TOP] == AUTO)
		margin[TOP] = 0;
	if (margin[BOTTOM] == AUTO)
		margin[BOTTOM] = 0;
	if (box->ruby == RUBY_NOTE)
		layout_place_ruby(unit_len_ctx, box);
}


/**
 * Find the size of a box that can not have floats of other boxes inside.
 *
 * \param unit_len_ctx     length conversion context
 * \param box              the box
 * \param block            box with the floats
 * \param viewport_height  height of the viewport in pixels
 * \param cx               left of the parent, relative to the block
 * \param top              top of the box, relative to the block
 * \param clear            place that the box must be below, 0 if there is none.
 *                         Updated if the box has no space beside a float
 */
static void layout_beside_floats(const css_unit_ctx *unit_len_ctx,
		struct box *box, struct box *block, int viewport_height,
		int cx, int top, int *clear)
{
	const int right_edge = cx + box->parent->width;
	struct box *left, *right;
	int x0, x1, bottom, start;

	while (true) {
		top = max(top, *clear);
		x0 = cx;
		x1 = right_edge;
		find_sides(block->float_children, top, top, &x0, &x1, &left,
				&right);
		layout_block_find_dimensions(unit_len_ctx, box->parent->width,
				viewport_height, x0 - cx, right_edge - x1,
				box);
		start = right == NULL || box->margin[LEFT] == AUTO ? x0 :
				max(x0, cx + box->margin[LEFT]);
		if ((left == NULL && right == NULL) || box->border[LEFT].width +
				box->padding[LEFT] + box->width +
				box->padding[RIGHT] + box->border[RIGHT].width
				<= x1 - start)
			return;
		bottom = left == NULL ? right->y + right->height :
				left->y + left->height;
		if (right != NULL)
			bottom = min(bottom, right->y + right->height);
		*clear = max(bottom, top + 1);
	}
}

/**
 * Find a place beside or below floats for a table without a width.
 *
 * \param box    the table
 * \param block  box with the floats
 * \param cx     left of the parent, relative to the block
 * \param top    top of the table, relative to the block
 * \param lm     updated to the space that floats take on the left
 * \param rm     updated to the space that floats take on the right
 * \param clear  place that the table must be below, updated if it has no
 *               space beside a float
 */
static void layout_table_beside_floats(const struct box *box,
		struct box *block, int cx, int top, int *lm, int *rm,
		int *clear)
{
	const int right_edge = cx + box->parent->width;
	struct box *left, *right;
	int x0, x1, bottom;

	while (true) {
		top = max(top, *clear);
		x0 = cx;
		x1 = right_edge;
		find_sides(block->float_children, top, top, &x0, &x1, &left,
				&right);
		*lm = x0 - cx;
		*rm = right_edge - x1;
		if ((left == NULL && right == NULL) ||
				box->min_width <= x1 - x0)
			return;
		bottom = left == NULL ? right->y + right->height :
				left->y + left->height;
		if (right != NULL)
			bottom = min(bottom, right->y + right->height);
		*clear = max(bottom, top + 1);
	}
}

/** Whether a box keeps room for a vertical scroll bar that is not there. */
static bool layout_has_gutter(const struct box *box, int which)
{
	lwc_string *value = css_computed_scrollbar_gutter(box->style);
	enum css_overflow_e overflow;

	if (value == NULL || which == BOTTOM || which == TOP || strncmp(lwc_string_data(value),
			"stable", 6) != 0)
		return false;
	overflow = box_overflow_y(box);
	return overflow != CSS_OVERFLOW_VISIBLE &&
			overflow != CSS_OVERFLOW_CLIP && (which == RIGHT ||
			strstr(lwc_string_data(value), "both") != NULL);
}

/** Whether a side of a box has room for a scroll bar. The top never has. */
static bool layout_has_scrollbar(const struct box *box, int which)
{
	enum css_overflow_e overflow = which == BOTTOM ?
			box_overflow_x(box) : box_overflow_y(box);

	if (overflow == CSS_OVERFLOW_VISIBLE && box->object == NULL)
		return false;
	if (box_hides_bars(box))
		return false;
	if (layout_has_gutter(box, which))
		return true;
	if (which == LEFT || which == TOP)
		return false;
	if (overflow == CSS_OVERFLOW_SCROLL)
		return true;
	return (overflow == CSS_OVERFLOW_AUTO || (box->object != NULL &&
			content_get_type(box->object) == CONTENT_HTML)) &&
			(box->flags & (which == BOTTOM ? HAS_BAR_X :
			HAS_BAR_Y)) != 0;
}

/** Whether a style gives a box its height. */
static bool layout_has_css_height(const struct box *box)
{
	css_fixed height = 0;
	css_unit unit = CSS_UNIT_PX;

	return css_computed_height(box->style, &height, &unit) ==
			CSS_HEIGHT_SET;
}

/**
 * Take the place for a scroll bar from a block.
 *
 * \param  box	  Box to apply scrollbar space too. Must be BOX_BLOCK.
 * \param  which  Which scrollbar to make space for. Must be RIGHT or BOTTOM.
 */
static void layout_block_add_scrollbar(struct box *box, int which)
{
	assert((box->type == BOX_BLOCK || box->type == BOX_FLEX) &&
			(which == RIGHT || which == BOTTOM));

	if (box->style == NULL || box->gadget != NULL ||
			layout_has_scrollbar(box, which) == false)
		return;

	if (which == BOTTOM && box->height != AUTO) {
		if (layout_has_css_height(box))
			box->height = max(box->height - SCROLLBAR_WIDTH, 0);
		box->padding[layout_bar_side(BOTTOM)] += SCROLLBAR_WIDTH;
	} else if (which == RIGHT && box->width != AUTO) {
		box->width = max(box->width - SCROLLBAR_WIDTH -
				layout_bar(box, LEFT), 0);
		box->padding[layout_bar_side(RIGHT)] += SCROLLBAR_WIDTH;
		box->padding[LEFT] += layout_bar(box, LEFT);
	}
}

/* exported function documented in html/layout_internal.h */
int layout_bar(const struct box *box, int which)
{
	return box->style == NULL || box->gadget != NULL ||
			box->type == BOX_TABLE || layout_has_picture(box) ||
			layout_has_scrollbar(box, which) == false ? 0 :
			SCROLLBAR_WIDTH;
}

/* exported function documented in html/layout_internal.h */
void layout_take_bars(struct box *box, int *width, int *height, int *max_width,
		int *min_width, int *max_height, int *min_height)
{
	int right = layout_bar(box, RIGHT), bottom = layout_bar(box, BOTTOM);
	int left = layout_bar(box, LEFT);

	if (right == 0 && bottom == 0)
		return;
	box->padding[layout_bar_side(RIGHT)] += right;
	box->padding[LEFT] += left;
	right += left;
	box->padding[layout_bar_side(BOTTOM)] += bottom;
	if (*width != AUTO)
		*width = max(*width - right, 0);
	if (*height != AUTO)
		*height = max(*height - bottom, 0);
	*max_width = *max_width < 0 ? *max_width : max(*max_width - right, 0);
	*min_width = max(*min_width - right, 0);
	*max_height = *max_height < 0 ? *max_height :
			max(*max_height - bottom, 0);
	*min_height = max(*min_height - bottom, 0);
}

/* exported function documented in html/layout_internal.h */
bool layout_is_in_flow(const struct box *box)
{
	return box->parent != NULL && (box->parent->type == BOX_BLOCK ||
			box->parent->type == BOX_INLINE_BLOCK ||
			box->parent->type == BOX_TABLE_CELL) &&
			lh__box_is_absolute(box) == false;
}

/** Note which automatic scroll bars a box needs for what it holds. */
static void layout_note_scrollbars(html_content *content, struct box *box)
{
	box_flags bars = 0;

	if (box->style == NULL || box->type == BOX_INLINE ||
			box->type == BOX_TEXT || box->gadget != NULL)
		return;
	if (box_overflow_x(box) == CSS_OVERFLOW_AUTO &&
			box_hscrollbar_present(box))
		bars |= HAS_BAR_X;
	if (box_overflow_y(box) == CSS_OVERFLOW_AUTO &&
			box->padding[TOP] + box->height + box->padding[BOTTOM]
			> layout_bar(box, BOTTOM) &&
			box_vscrollbar_present(box))
		bars |= HAS_BAR_Y;
	if (bars != (box->flags & (HAS_BAR_X | HAS_BAR_Y))) {
		box->flags = (box->flags & ~(HAS_BAR_X | HAS_BAR_Y)) | bars;
		content->bars_changed = true;
		layout_forget(box);
		for (; box != NULL; box = box->parent)
			box->max_width = UNKNOWN_MAX_WIDTH;
	}
}


/**
 * Whether the places of all boxes inside a box only depend on its size.
 *
 * \param box    box to look into
 * \param place  the box or a box around it holds absolute boxes
 */
static bool layout_is_contained(const struct box *box, bool place)
{
	const struct box *c;
	css_fixed value;
	css_unit unit;
	bool inner;

	for (c = box->children; c != NULL; c = c->next) {
		inner = place;
		if (c->flags & IFRAME || (c->object != NULL &&
				content_get_type(c->object) == CONTENT_HTML))
			return false;
		if (c->style != NULL && c->type != BOX_TEXT) {
			switch (css_computed_position(c->style)) {
			case CSS_POSITION_FIXED:
				return false;
			case CSS_POSITION_ABSOLUTE:
				if (place == false)
					return false;
				inner = true;
				break;
			case CSS_POSITION_RELATIVE:
				if ((css_computed_top(c->style, &value, &unit)
						== CSS_TOP_SET &&
						css_unit_has_percent(value, unit)) ||
						(css_computed_bottom(c->style,
						&value, &unit) ==
						CSS_BOTTOM_SET &&
						css_unit_has_percent(value, unit)))
					return false;
				inner = true;
				break;
			default:
				inner = place || html_box_holds_all(c);
				break;
			}
		}
		if (layout_is_contained(c, inner) == false)
			return false;
	}
	return true;
}

/** Whether a later layout can use the layout of the content of a box. */
static bool layout_can_keep(struct box *b)
{
	const struct box *c;
	bool place;

	if ((b->flags & (CONTAINED | NOT_CONTAINED)) != 0)
		return (b->flags & CONTAINED) != 0;
	for (c = b->children; c != NULL && b->type == BOX_INLINE_CONTAINER;
			c = c->next) {
		if (lh__box_is_float_box(c)) {
			b->flags |= NOT_CONTAINED;
			return false;
		}
	}
	place = b->style != NULL && (css_computed_position(b->style) !=
			CSS_POSITION_STATIC || html_box_holds_all(b));
	b->flags |= layout_is_contained(b, place) ? CONTAINED : NOT_CONTAINED;
	return (b->flags & CONTAINED) != 0;
}

/* exported function documented in html/layout_internal.h */
bool layout_height_stretches(const css_computed_style *style)
{
	css_fixed value;
	css_unit unit;

	return css_computed_height(style, &value, &unit) ==
			CSS_HEIGHT_STRETCH ||
			css_computed_max_height(style, &value, &unit) ==
			CSS_MAX_HEIGHT_STRETCH ||
			css_computed_min_height(style, &value, &unit) ==
			CSS_MIN_HEIGHT_STRETCH;
}

/** Get the box whose height the height of a box depends on, or NULL. */
static struct box *layout_height_source(const struct box *b)
{
	struct box *p = b->float_container != NULL ? b->float_container :
			b->parent;
	css_fixed value;
	css_unit unit = CSS_UNIT_PX;

	if (b->style == NULL || ((css_computed_height(b->style, &value,
			&unit) != CSS_HEIGHT_SET ||
			!css_unit_has_percent(value, unit)) &&
			(css_computed_max_height(b->style, &value, &unit) !=
			CSS_MAX_HEIGHT_SET ||
			!css_unit_has_percent(value, unit)) &&
			(css_computed_min_height(b->style, &value, &unit) !=
			CSS_MIN_HEIGHT_SET ||
			!css_unit_has_percent(value, unit)) &&
			!layout_height_stretches(b->style)))
		return NULL;
	while (p != NULL && (p->type == BOX_INLINE_CONTAINER ||
			p->type == BOX_FLOAT_LEFT ||
			p->type == BOX_FLOAT_RIGHT))
		p = p->parent;
	return p;
}

/* exported function documented in html/layout_internal.h */
void layout_get_key(const struct box *b, int available_width,
		int viewport_height, struct layout_key *key)
{
	const struct box *p = layout_height_source(b);

	memset(key, 0, sizeof(*key));
	key->width = b->width;
	key->height = b->height;
	key->available_width = available_width;
	key->viewport_height = viewport_height;
	key->size_known = (b->flags & (SIZE_KNOWN | WIDTH_KNOWN |
			RATIO_HEIGHT)) | (b->height_free ? 1 : 0);
	memcpy(key->padding, b->padding, sizeof(key->padding));
	if (p != NULL)
		key->container_height = p->height;
	if (layout_is_across(b))
		key->container_height = layout_turned_room((struct box *) b,
				true);
}

/* exported function documented in html/layout_internal.h */
struct known_layouts *layout_get_known(html_content *content, struct box *b)
{
	struct known_layouts *known = b->known;

	if (known == NULL) {
		known = b->known = talloc(b, struct known_layouts);
		if (known == NULL)
			return NULL;
		known->layout = 0;
		known->epoch = content->layout_epoch - 1;
		known->room = 0;
		known->content = content;
		known->size = NULL;
	}
	if (known->layout != content->layout_number) {
		if (known->epoch != content->layout_epoch ||
				layout_can_keep(b) == false) {
			known->epoch = content->layout_epoch;
			known->count = 0;
			known->current = -1;
		}
		known->layout = content->layout_number;
		known->fresh = false;
		known->wanted = -1;
	}
	known->frame = layout_frame;
	return known;
}

/* exported function documented in html/layout_internal.h */
int layout_find_known(struct known_layouts *known, struct box *b,
		const struct layout_key *key)
{
	int i;

	for (i = 0; i < known->count; i++) {
		if (memcmp(&known->size[i].key, key, sizeof(*key)) != 0)
			continue;
		b->width = known->size[i].width;
		b->height = known->size[i].height;
		memcpy(b->padding, known->size[i].padding, sizeof(b->padding));
		if (b->type == BOX_TABLE) {
			memcpy(b->margin, known->size[i].margin,
					sizeof(b->margin));
			memcpy(b->border, known->size[i].border,
					sizeof(b->border));
		}
		return i;
	}
	return -1;
}

/* exported function documented in html/layout_internal.h */
int layout_add_known(struct known_layouts *known, const struct box *b,
		const struct layout_key *key)
{
	struct known_size *size;
	int i, room;

	if (known->count == known->room && known->room < KNOWN_LAYOUTS) {
		room = known->room == 0 ? 2 : 2 * known->room;
		size = talloc_realloc(known, known->size, struct known_size,
				room);
		if (size == NULL) {
			known->count = 0;
			known->current = -1;
			known->wanted = -1;
			return -1;
		}
		known->size = size;
		known->room = room;
	}
	if (known->count < known->room)
		i = known->count++;
	else
		i = known->oldest % KNOWN_LAYOUTS;
	known->oldest = i + 1;
	known->size[i].key = *key;
	known->size[i].width = b->width;
	known->size[i].height = b->height;
	memcpy(known->size[i].margin, b->margin, sizeof(b->margin));
	memcpy(known->size[i].padding, b->padding, sizeof(b->padding));
	memcpy(known->size[i].border, b->border, sizeof(b->border));
	known->current = i;
	known->wanted = -1;
	known->fresh = true;
	known->frame = layout_frame;
	return i;
}

/** Lay out the content of a box. */
static bool layout_content_now(struct box *b, int available_width,
		int viewport_height, html_content *content)
{
	switch (b->type) {
	case BOX_TABLE:
		return layout_table(b, available_width, content);
	case BOX_FLEX:
	case BOX_INLINE_FLEX:
		return layout_flex(b, available_width, content);
	default:
		return layout_block_context(b, viewport_height, content);
	}
}

/**
 * Lay out the content of a box, unless it already has the right places.
 *
 * \param b                box that starts a new context
 * \param available_width  width for a table or a flex container
 * \param viewport_height  height of the window, or -1
 * \param content          content of the box
 * \return true on success, false on memory exhaustion
 */
static bool layout_content(struct box *b, int available_width,
		int viewport_height, html_content *content)
{
	struct known_layouts *known;
	struct layout_key key;
	int width = b->width, height = b->height, padding[4], margin[4], i;
	struct box_border border[4];

	if (b->object != NULL || b->flags & (REPLACE_DIM | IFRAME) ||
			b->gadget != NULL || b->children == NULL)
		return layout_content_now(b, available_width, viewport_height,
				content);
	known = layout_get_known(content, b);
	if (known == NULL)
		return false;
	memcpy(padding, b->padding, sizeof(padding));
	memcpy(margin, b->margin, sizeof(margin));
	memcpy(border, b->border, sizeof(border));
	layout_get_key(b, available_width, viewport_height, &key);
	if (b->type == BOX_TABLE) {
		if ((b->flags & WIDTH_KNOWN) == 0)
			key.width = 0;
		if ((b->flags & SIZE_KNOWN) == 0)
			key.height = 0;
		memset(key.padding, 0, sizeof(key.padding));
	}
	i = layout_find_known(known, b, &key);
	if (i >= 0 && (i == known->current || layout_place_later(b, i))) {
		known->wanted = i;
		return true;
	}
	if (i >= 0) {
		b->width = width;
		b->height = height;
		memcpy(b->padding, padding, sizeof(padding));
		memcpy(b->margin, margin, sizeof(margin));
		memcpy(b->border, border, sizeof(border));
	}
	if (layout_content_now(b, available_width, viewport_height,
			content) == false)
		return false;
	if (i >= 0) {
		known->current = i;
		known->wanted = -1;
		known->fresh = true;
	} else {
		layout_add_known(known, b, &key);
	}
	return true;
}

/* exported function documented in html/layout_internal.h */
bool layout_place_later(struct box *b, int wanted)
{
	struct known_layouts *known = b->known;

	if (layout_frame != 0 || known->content->breaks != NULL ||
			b->type == BOX_TABLE || layout_is_turned(b) ||
			layout_can_keep(b) == false ||
			(lh__box_is_grid(b) && b->parent != NULL &&
			lh__box_is_grid(b->parent)))
		return false;
	known->wanted = wanted;
	return true;
}

/* exported function documented in html/layout_internal.h */
void layout_settle(struct box *b)
{
	struct known_layouts *known = b->known;
	const box_flags sizes = SIZE_KNOWN | WIDTH_KNOWN | RATIO_HEIGHT;
	const box_flags flags = b->flags;
	const bool height_free = b->height_free;
	struct box *above, *container = b->float_container;
	const struct layout_key *key;
	int width = b->width, height = b->height, above_height = 0;
	int padding[4], margin[4];

	if (known == NULL || known->layout != known->content->layout_number ||
			known->wanted < 0)
		return;
	if (known->wanted == known->current) {
		known->wanted = -1;
		return;
	}
	key = &known->size[known->wanted].key;
	memcpy(padding, b->padding, sizeof(padding));
	memcpy(margin, b->margin, sizeof(margin));
	above = layout_height_source(b);
	if (above != NULL) {
		above_height = above->height;
		above->height = key->container_height;
	}
	b->width = key->width;
	b->height = key->height;
	memcpy(b->padding, key->padding, sizeof(padding));
	b->flags = (flags & ~sizes) | (key->size_known & sizes);
	b->height_free = (key->size_known & 1) != 0;
	if (b->type == BOX_FLEX)
		b->float_container = b->parent;
	known->current = known->wanted;
	known->wanted = -1;
	known->fresh = true;
	layout_content_now(b, key->available_width, key->viewport_height,
			known->content);
	b->float_container = container;
	b->height_free = height_free;
	b->flags = (b->flags & ~sizes) | (flags & sizes);
	b->width = width;
	b->height = height;
	memcpy(b->padding, padding, sizeof(padding));
	memcpy(b->margin, margin, sizeof(margin));
	if (above != NULL)
		above->height = above_height;
}

/** Get the final size of a box. */
static void layout_get_outer(const struct box *b, int outer[6])
{
	outer[0] = b->width;
	outer[1] = b->height;
	memcpy(outer + 2, b->padding, sizeof(b->padding));
}

/**
 * Whether the content of a box has its final places from an earlier layout.
 *
 * If the box has another size now, its content is placed again.
 */
static bool layout_is_final(struct box *b, html_content *content)
{
	struct known_layouts *known = b->known;
	const struct layout_key *key;
	struct layout_turned old;
	bool turned = known != NULL && known->frame != 0;
	int outer[6];

	layout_settle(b);
	if (known == NULL || known->layout != content->layout_number ||
			known->fresh || known->current < 0)
		return false;
	layout_get_outer(b, outer);
	if (b->type == BOX_INLINE_CONTAINER ||
			memcmp(outer, known->outer, sizeof(outer)) == 0)
		return true;
	key = &known->size[known->current].key;
	if (turned)
		layout_turn(b, known->frame, true, &old);
	if (b->type != BOX_TABLE) {
		b->width = key->width;
		b->height = key->height;
		memcpy(b->padding, key->padding, sizeof(b->padding));
	}
	layout_content_now(b, key->available_width, key->viewport_height,
			content);
	if (turned)
		layout_turn_back(b, &old);
	b->width = outer[0];
	b->height = outer[1];
	memcpy(b->padding, outer + 2, sizeof(b->padding));
	known->fresh = true;
	return false;
}

/* exported function documented in html/layout.h */
void layout_forget(struct box *box)
{
	for (; box != NULL; box = box->parent) {
		box->flags &= ~(CONTAINED | NOT_CONTAINED);
		if (box->known != NULL) {
			box->known->count = 0;
			box->known->current = -1;
			box->known->wanted = -1;
		}
	}
}

/**
 * Manimpulate box height according to CSS min-height and max-height properties
 *
 * \param  unit_len_ctx      CSS length conversion context for document.
 * \param  box		block to modify with any min-height or max-height
 * \param  container	containing block for absolutely positioned elements, or
 *			NULL for non absolutely positioned elements.
 * \return		whether the height has been changed
 */
static bool layout_apply_minmax_height(
		const css_unit_ctx *unit_len_ctx,
		struct box *box,
		struct box *container)
{
	const struct box *block;
	int height = box->height;
	int base, limit, width, bar;

	if (box->style == NULL)
		return false;
	bar = layout_bar(box, BOTTOM);
	block = container != NULL ? container : box->parent != NULL &&
			box->parent->type == BOX_INLINE_CONTAINER ?
			box->parent->parent : box->parent;
	width = block != NULL && block->width != UNKNOWN_WIDTH &&
			block->width != AUTO ? block->width : 0;
	base = layout_height_base(box, container, -1);
	limit = layout_height_limit(unit_len_ctx, box, box->style, true,
			width, base);
	if (limit >= 0)
		height = min(height, max(limit - bar, 0));
	height = max(height, layout_height_limit(unit_len_ctx, box,
			box->style, false, width, base) - bar);
	if (height == box->height)
		return false;
	box->height = height;
	return true;
}


/**
 * Layout a block which contains an object.
 *
 * \param  block  box of type BLOCK, INLINE_BLOCK, TABLE, or TABLE_CELL
 * \return  true on success, false on memory exhaustion
 */
static bool layout_block_object(struct box *block)
{
	assert(block);
	assert(block->type == BOX_BLOCK ||
			block->type == BOX_FLEX ||
			block->type == BOX_INLINE_BLOCK ||
			block->type == BOX_INLINE_FLEX ||
			block->type == BOX_TABLE ||
			block->type == BOX_TABLE_CELL);
	assert(block->object);

	NSLOG(layout, DEBUG,  "block %p, object %p, width %i", block,
	      hlcache_handle_get_url(block->object), block->width);

	if (content_can_reformat(block->object)) {
		content_reformat(block->object, false, block->width, 1);
	} else {
		/* Non-HTML objects */
		/* this case handled already in
		 * layout_block_find_dimensions() */
	}

	return true;
}


/**
 * Insert a float into a container.
 *
 * \param  cont	  block formatting context block, used to contain float
 * \param  b      box to add to float
 *
 * This sorts floats in order of descending bottom edges.
 */
static void add_float_to_container(struct box *cont, struct box *b)
{
	struct box *box = cont->float_children;
	int b_bottom = b->y + b->height;

	assert(b->type == BOX_FLOAT_LEFT || b->type == BOX_FLOAT_RIGHT);

	if (box == NULL) {
		/* No other float children */
		b->next_float = NULL;
		cont->float_children = b;
		return;
	} else if (b_bottom >= box->y + box->height) {
		/* Goes at start of list */
		b->next_float = cont->float_children;
		cont->float_children = b;
	} else {
		struct box *prev = NULL;
		while (box != NULL && b_bottom < box->y + box->height) {
			prev = box;
			box = box->next_float;
		}
		if (prev != NULL) {
			b->next_float = prev->next_float;
			prev->next_float = b;
		}
	}
}


/**
 * Take the floats out of a container that go to a later line.
 *
 * \param  cont  block formatting context block that contains the floats
 * \param  from  first box of the next line, or NULL
 * \param  end   first box that was not placed, or NULL
 */
static void remove_later_floats(struct box *cont, struct box *from,
		const struct box *end)
{
	struct box **f;

	for (; from != NULL && from != end; from = from->next) {
		if (lh__box_is_float_box(from) == false)
			continue;
		for (f = &cont->float_children; *f != NULL && *f != from;
				f = &(*f)->next_float)
			;
		if (*f != NULL)
			*f = from->next_float;
	}
}


/** Give text fields in vertical lines a size, since their text is not turned. */
static void layout_size_across(const css_unit_ctx *unit_len_ctx,
		const struct box *box, int *width, int *height)
{
	int em = FIXTOINT(css_unit_len2device_px(box->style, unit_len_ctx,
			INTTOFIX(1), CSS_UNIT_EM));

	if (box->gadget->type != GADGET_TEXTBOX &&
			box->gadget->type != GADGET_PASSWORD &&
			box->gadget->type != GADGET_TEXTAREA)
		return;
	if (*width == AUTO)
		*width = box->gadget->type == GADGET_TEXTAREA ? em * 4 :
				em * 5 / 4;
	if (*height == AUTO)
		*height = em * 10;
}

/**
 * Compute dimensions of box, margins, paddings, and borders for a floating
 * element using shrink-to-fit. Also used for inline-blocks.
 *
 * \param  unit_len_ctx     CSS length conversion context for document.
 * \param  available_width  Max width available in pixels
 * \param  style            Box's style
 * \param  box              Box for which to find dimensions
 *                            Box margins, borders, paddings, width and
 *                            height are updated.
 */
static void
layout_float_find_dimensions(
		const css_unit_ctx *unit_len_ctx,
		int available_width,
		const css_computed_style *style,
		struct box *box)
{
	int width, height, max_width, min_width, max_height, min_height;
	int *margin = box->margin;
	int *padding = box->padding;
	struct box_border *border = box->border;

	layout_find_dimensions(unit_len_ctx, available_width, -1, box, style,
			&width, &height, &max_width, &min_width,
			&max_height, &min_height, margin, padding, border);

	if (margin[LEFT] == AUTO)
		margin[LEFT] = 0;
	if (margin[RIGHT] == AUTO)
		margin[RIGHT] = 0;

	layout_take_bars(box, &width, &height, &max_width, &min_width,
			&max_height, &min_height);

	if (box->gadget != NULL && layout_is_across(box))
		layout_size_across(unit_len_ctx, box, &width, &height);

	if (layout_has_picture(box)) {
		/* Floating replaced element, with intrinsic width or height.
		 * See 10.3.6 and 10.6.2 */
		layout_get_object_dimensions(unit_len_ctx, box,
				&width, &height,
				min_width, max_width, min_height, max_height);
	} else if (layout_control_size(unit_len_ctx, box, &width, &height)) {
		width = max(width, 0);
	} else if (width == AUTO) {
		/* CSS 2.1 section 10.3.5 */
		width = min(max(box->min_width, available_width),
				box->max_width);

		/* width includes margin, borders and padding */
		if (width == available_width) {
			width -= box->margin[LEFT] + box->border[LEFT].width +
					box->padding[LEFT] +
					box->padding[RIGHT] +
					box->border[RIGHT].width +
					box->margin[RIGHT];
		} else {
			/* width was obtained from a min_width or max_width
			 * value, so need to use the same method for calculating
			 * mbp as was used in layout_minmax_block() */
			int fixed = 0;
			float frac = 0;
			calculate_mbp_width(unit_len_ctx, box->style, LEFT,
					true, true, true, &fixed, &frac);
			calculate_mbp_width(unit_len_ctx, box->style, RIGHT,
					true, true, true, &fixed, &frac);
			if (fixed < 0)
				fixed = 0;

			width -= fixed + layout_bar(box, RIGHT) +
					layout_bar(box, LEFT);
		}

		if (max_width >= 0 && width > max_width) width = max_width;
		if (min_width >  0 && width < min_width) width = min_width;

	} else {
		if (max_width >= 0 && width > max_width) width = max_width;
		if (min_width >  0 && width < min_width) width = min_width;
	}

	box->width = width;
	box->height = height;
	layout_ratio_height(box);

	if (margin[TOP] == AUTO)
		margin[TOP] = 0;
	if (margin[BOTTOM] == AUTO)
		margin[BOTTOM] = 0;
}


/**
 * Layout the contents of a float or inline block.
 *
 * \param  b	  float or inline block box
 * \param  width  available width
 * \param  content  memory pool for any new boxes
 * \return  true on success, false on memory exhaustion
 */
static bool layout_float(struct box *b, int width, html_content *content)
{
	assert(b->type == BOX_TABLE ||
	       b->type == BOX_BLOCK ||
	       b->type == BOX_INLINE_BLOCK ||
	       b->type == BOX_FLEX ||
	       b->type == BOX_INLINE_FLEX);
	layout_float_find_dimensions(&content->unit_len_ctx, width, b->style, b);
	if (b->type == BOX_TABLE || b->type == BOX_INLINE_FLEX) {
		if (b->type == BOX_TABLE) {
			if (!layout_content(b, width, -1, content))
				return false;
		} else {
			if (!layout_content(b, width, -1, content))
				return false;
		}
		if (b->margin[LEFT] == AUTO)
			b->margin[LEFT] = 0;
		if (b->margin[RIGHT] == AUTO)
			b->margin[RIGHT] = 0;
		if (b->margin[TOP] == AUTO)
			b->margin[TOP] = 0;
		if (b->margin[BOTTOM] == AUTO)
			b->margin[BOTTOM] = 0;
	} else {
		return layout_content(b, width, -1, content);
	}
	return true;
}


/**
 * Position a float in the first available space.
 *
 * \param  c	  float box to position
 * \param  width  available width
 * \param  cx	  x coordinate relative to cont to place float right of
 * \param  y	  y coordinate relative to cont to place float below
 * \param  cont	  ancestor box which defines horizontal space, for floats
 */
static void
place_float_below(struct box *c, int width, int cx, int y, struct box *cont)
{
	int x0, x1, yy;
	struct box *left;
	struct box *right;

	yy = y > cont->cached_place_below_level ?
			y : cont->cached_place_below_level;

	NSLOG(layout, DEBUG,
	      "c %p, width %i, cx %i, y %i, cont %p", c,
	      width, cx, y, cont);

	do {
		y = yy;
		x0 = cx;
		x1 = cx + width;
		find_sides(cont->float_children, y, y + c->height, &x0, &x1,
				&left, &right);
		if (left != 0 && right != 0) {
			yy = (left->y + left->height <
					right->y + right->height ?
					left->y + left->height :
					right->y + right->height);
		} else if (left == 0 && right != 0) {
			yy = right->y + right->height;
		} else if (left != 0 && right == 0) {
			yy = left->y + left->height;
		}
	} while ((left != 0 || right != 0) && (c->width > x1 - x0));

	if (c->type == BOX_FLOAT_LEFT) {
		c->x = x0;
	} else {
		c->x = x1 - c->width;
	}
	c->y = y;
	cont->cached_place_below_level = y;
}


/**
 * Calculate line height from a style.
 */
int layout_line_height(
		const css_unit_ctx *unit_len_ctx,
		const css_computed_style *style)
{
	enum css_line_height_e lhtype;
	css_fixed lhvalue = 0;
	css_unit lhunit = CSS_UNIT_PX;
	css_fixed line_height;

	assert(style);

	lhtype = css_computed_line_height(style, &lhvalue, &lhunit);
	if (lhtype == CSS_LINE_HEIGHT_NORMAL)
		return layout_normal_line(unit_len_ctx, style);

	if (lhtype == CSS_LINE_HEIGHT_NUMBER ||
			css_unit_has_percent(lhvalue, lhunit)) {
		line_height = css_unit_len2device_px(style, unit_len_ctx,
				lhvalue, CSS_UNIT_EM);

		if (lhtype != CSS_LINE_HEIGHT_NUMBER)
			line_height = FDIV(line_height, F_100);
	} else {
		assert(css_unit_has_percent(lhvalue, lhunit) == false);

		line_height = css_unit_len2device_px(style, unit_len_ctx,
				lhvalue, lhunit);
	}

	return FIXTOINT(line_height);
}


/**
 * Tell if nothing on a line gives it a height: no text, no picture and no
 * inline element with an edge, only floats and positioned boxes.
 *
 * \param first  first box of the line
 * \param end    first box after the line, or NULL
 */
static bool line_is_empty(const struct box *first, const struct box *end)
{
	const struct box *b;

	for (b = first; b != end; b = b->next) {
		switch (b->type) {
		case BOX_FLOAT_LEFT:
		case BOX_FLOAT_RIGHT:
			break;
		case BOX_INLINE_BLOCK:
		case BOX_INLINE_FLEX:
			if (css_computed_position(b->style) !=
					CSS_POSITION_ABSOLUTE &&
					css_computed_position(b->style) !=
					CSS_POSITION_FIXED)
				return false;
			break;
		case BOX_TEXT:
			if (b->length != 0 || b->object != NULL ||
					b->flags & (REPLACE_DIM | IS_REPLACED))
				return false;
			break;
		case BOX_INLINE:
		case BOX_INLINE_END:
			if (b->object != NULL || b->gadget != NULL ||
					b->flags & (REPLACE_DIM | IFRAME |
					IS_REPLACED) ||
					b->margin[LEFT] || b->margin[RIGHT] ||
					b->padding[LEFT] || b->padding[RIGHT] ||
					b->border[LEFT].width ||
					b->border[RIGHT].width)
				return false;
			break;
		default:
			return false;
		}
	}
	return true;
}


/**
 * Find how far a line has to go down to have more space next to floats.
 *
 * \param left   float at the left, or NULL
 * \param right  float at the right, or NULL
 * \param cy     top of the line, relative to the container of the floats
 */
static int layout_float_space(const struct box *left, const struct box *right,
		int cy)
{
	int space = 0;

	if (left != NULL)
		space = left->y + left->height - cy + 1;
	if (right != NULL && space < right->y + right->height - cy + 1)
		space = right->y + right->height - cy + 1;
	return max(space, 0);
}

/**
 * Get how the text of a line is aligned.
 *
 * \param style   style of the block
 * \param forced  the text ends here, or there is a line break
 */
static enum css_text_align_e layout_line_align(const css_computed_style *style,
		bool forced)
{
	static const struct {
		const char *word;
		enum css_text_align_e align;
	} words[] = {
		{ "start", CSS_TEXT_ALIGN_DEFAULT },
		{ "end", CSS_TEXT_ALIGN_END },
		{ "left", CSS_TEXT_ALIGN_LEFT },
		{ "right", CSS_TEXT_ALIGN_RIGHT },
		{ "center", CSS_TEXT_ALIGN_CENTER },
		{ "justify", CSS_TEXT_ALIGN_JUSTIFY }
	};
	enum css_text_align_e align = css_computed_text_align(style);
	lwc_string *last = forced ? css_computed_text_align_last(style) : NULL;
	size_t i;

	if (last == NULL)
		return forced && align == CSS_TEXT_ALIGN_JUSTIFY ?
				CSS_TEXT_ALIGN_DEFAULT : align;
	for (i = 0; i < sizeof(words) / sizeof(*words); i++)
		if (strcmp(lwc_string_data(last), words[i].word) == 0)
			return words[i].align;
	return align;
}

/**
 * Align the text of a line.
 *
 * \param content  the document
 * \param first    first box of the line
 * \param end      box after the line, or NULL
 * \param width    width of the line
 * \param x        end of the text
 * \param forced   the text ends here, or there is a line break
 * \param rtl      the text goes from right to left
 * \return how far all boxes have to move
 */
static int layout_align_text(const html_content *content, struct box *first,
		const struct box *end, int width, int x, bool forced, bool rtl)
{
	enum css_text_align_e align = first->parent->parent->ruby ==
			RUBY_NONE ? layout_line_align(
			first->parent->parent->style, forced) :
			CSS_TEXT_ALIGN_CENTER;
	int space = width - x;

	if (align == CSS_TEXT_ALIGN_JUSTIFY && space > 0 &&
			layout_justify_line(content, first, end, space))
		return 0;
	if (space < 0)
		return rtl ? space : 0;
	switch (align) {
	case CSS_TEXT_ALIGN_RIGHT:
	case CSS_TEXT_ALIGN_LIBCSS_RIGHT:
		return space;
	case CSS_TEXT_ALIGN_CENTER:
	case CSS_TEXT_ALIGN_LIBCSS_CENTER:
		return space / 2;
	case CSS_TEXT_ALIGN_LEFT:
	case CSS_TEXT_ALIGN_LIBCSS_LEFT:
		return 0;
	case CSS_TEXT_ALIGN_END:
		return rtl ? 0 : space;
	default:
		return rtl ? space : 0;
	}
}

/** How much shorter lines get so that they all have about the same length */
static int balance_cut;

/** Whether a line had to be broken at a place that is not between words */
static bool balance_broke_word;

/** Tell if a box comes after another one in a line, or is the end of all. */
static bool layout_box_is_later(const struct box *b, const struct box *later)
{
	for (; b != NULL; b = b->next)
		if (b == later)
			return true;
	return later == NULL;
}

/**
 * Place the empty boxes that a line takes after the place where measuring it
 * stopped, such as an empty link behind a space that hangs over the end.
 *
 * \param content  the document
 * \param from     first box that was not measured, or NULL
 * \param end      first box of the next line, or NULL
 * \param x        end of the line
 */
static void layout_place_late(html_content *content, struct box *from,
		const struct box *end, int x)
{
	struct box *b;

	for (b = from; b != NULL && b != end; b = b->next) {
		if (layout_leaves_line(b)) {
			b->x = x;
		} else if ((b->type == BOX_INLINE ||
				b->type == BOX_INLINE_END) &&
				lh__box_is_replace(b) == false &&
				b->text == NULL) {
			b->x = x;
			b->width = 0;
			b->height = layout_line_height(&content->unit_len_ctx,
					b->style != NULL ? b->style :
					b->parent->parent->style);
		}
	}
}

/**
 * Position a line of boxes in inline formatting context.
 *
 * \param  first   box at start of line
 * \param  width   available width on input, updated with actual width on output
 *                 (may be incorrect if the line gets split?)
 * \param  y	   coordinate of top of line, updated on exit to bottom
 * \param  cx	   coordinate of left of line relative to cont
 * \param  cy	   coordinate of top of line relative to cont
 * \param  cont	   ancestor box which defines horizontal space, for floats
 * \param  indent  apply any first-line indent
 * \param  has_text_children  at least one TEXT in the inline_container
 * \param  next_box  updated to first box for next line, or 0 at end
 * \param  content  memory pool for any new boxes
 * \return  true on success, false on memory exhaustion
 */
static bool
layout_line(struct box *first,
	    int *width,
	    int *y,
	    int cx,
	    int cy,
	    struct box *cont,
	    bool indent,
	    bool has_text_children,
	    html_content *content,
	    struct align_state *align,
	    struct box **next_box)
{
	int height, used_height, line_height;
	int x0 = 0;
	int x1 = *width;
	int x, h;
	const int line_width = *width;
	bool rtl;
	int fy = cy;
	struct box *left;
	struct box *right;
	struct box *b;
	struct box *d;
	struct box *br_box = 0;
	bool forced = true;
	bool floats;
	bool seen = false;
	bool move_y = false;
	bool place_below = false;
	int below;
	bool move_below = false;
	int cont_base = 0;
	int hang = 0;
	int space_after = 0;
	int text_indent = 0;
	unsigned int i;
	const struct gui_layout_table *font_func = content->font_func;
	plot_font_style_t fstyle;

	NSLOG(layout, DEBUG,
	      "first %p, first->text '%.*s', width %i, y %i, cx %i, cy %i",
	      first,
	      (int)first->length,
	      first->text,
	      *width,
	      *y,
	      cx,
	      cy);

	/* find sides at top of line */
	x0 += cx;
	x1 += cx;
	find_sides(cont->float_children, cy, cy, &x0, &x1, &left, &right);
	x0 -= cx;
	x1 -= cx;

	rtl = layout_bidi_is_rtl(first);
	if (layout_has_indent(first->parent->parent->style, indent, first))
		text_indent = layout_text_indent(&content->unit_len_ctx,
				first->parent->parent->style, *width);
	if (rtl)
		x1 -= text_indent;
	else
		x0 += text_indent;

	if (x1 < x0)
		x1 = x0;

	/* get minimum line height from containing block.
	 * this is the line-height if there are text children and also in the
	 * case of an initially empty text input */
	if (has_text_children || first->parent->parent->gadget)
		used_height = height = layout_line_height(&content->unit_len_ctx,
				first->parent->parent->style);
	else
		/* inline containers with no text are usually for layout and
		 * look better with no minimum line-height */
		used_height = height = 0;

	/* pass 1: find height of line assuming sides at top of line: loop
	 * body executed at least once
	 * keep in sync with the loop in layout_minmax_line() */

	NSLOG(layout, DEBUG,  "x0 %i, x1 %i, x1 - x0 %i", x0, x1, x1 - x0);


	for (x = 0, b = first; b != NULL && (x <= x1 - x0 - balance_cut ||
			b->type == BOX_INLINE_END || layout_leaves_line(b) ||
			layout_has_break(first, b) == false); b = b->next) {
		int min_width, max_width, min_height, max_height;

		assert(lh__box_is_inline_content(b));

		NSLOG(layout, DEBUG,  "pass 1: b %p, x %i", b, x);

		if (b->type == BOX_BR)
			break;

		if (lh__box_is_float_box(b))
			continue;
		if (layout_leaves_line(b))
			continue;

		assert(b->style != NULL);
		font_plot_style_from_box(&content->unit_len_ctx, b, &fstyle);

		x += space_after;
		if (b->length > 0 || (b->type != BOX_INLINE &&
				b->type != BOX_INLINE_END) ||
				lh__box_is_replace(b))
			seen = true;

		if (b->type == BOX_INLINE_BLOCK ||
		    b->type == BOX_INLINE_FLEX) {
			if (b->max_width != UNKNOWN_WIDTH)
				if (!layout_float(b, *width, content))
					return false;
			h = b->border[TOP].width + b->padding[TOP] + b->height +
					b->padding[BOTTOM] +
					b->border[BOTTOM].width;
			if (height < h)
				height = h;
			x += b->margin[LEFT] + b->border[LEFT].width +
					b->padding[LEFT] + b->width +
					b->padding[RIGHT] +
					b->border[RIGHT].width +
					b->margin[RIGHT];
			space_after = seen ? layout_space(content, b) : 0;
			continue;
		}

		if (b->type == BOX_INLINE) {
			/* calculate borders, margins, and padding */
			layout_find_dimensions(&content->unit_len_ctx,
					*width, -1, b, b->style, 0, 0, 0, 0,
					0, 0, b->margin, b->padding, b->border);
			for (i = 0; i != 4; i++)
				if (b->margin[i] == AUTO)
					b->margin[i] = 0;
			x += b->margin[LEFT] + b->border[LEFT].width +
					b->padding[LEFT];
			if (b->inline_end) {
				b->inline_end->margin[RIGHT] = b->margin[RIGHT];
				b->inline_end->padding[RIGHT] =
						b->padding[RIGHT];
				b->inline_end->border[RIGHT] =
						b->border[RIGHT];
			} else {
				x += b->padding[RIGHT] +
						b->border[RIGHT].width +
						b->margin[RIGHT];
			}
		} else if (b->type == BOX_INLINE_END) {
			b->width = 0;
			space_after = seen ? layout_space(content, b) : 0;

			x += b->padding[RIGHT] + b->border[RIGHT].width +
					b->margin[RIGHT];
			continue;
		}

		if (lh__box_is_replace(b) == false) {
			/* inline non-replaced, 10.3.1 and 10.6.1 */
			b->height = layout_line_height(&content->unit_len_ctx,
					b->style ? b->style :
					b->parent->parent->style);
			if (height < b->height)
				height = b->height;

			if (!b->text) {
				b->width = 0;
				space_after = 0;
				continue;
			}

			if (layout_is_tab(b))
				b->width = layout_tab_width(content, b, x0 + x);
			if (b->width == UNKNOWN_WIDTH) {
				/** \todo handle errors */

				/* If it's a select element, we must use the
				 * width of the widest option text */
				if (b->parent->parent->gadget &&
						b->parent->parent->gadget->type
						== GADGET_SELECT) {
					int opt_maxwidth = 0;
					struct form_option *o;

					for (o = b->parent->parent->gadget->
							data.select.items; o;
							o = o->next) {
						int opt_width;
						font_func->width(&fstyle,
								o->text,
								strlen(o->text),
								&opt_width);

						if (opt_maxwidth < opt_width)
							opt_maxwidth =opt_width;
					}
					b->width = opt_maxwidth;
					if (nsoption_bool(core_select_menu) &&
							html_control_has_arrow(
							b->parent->parent))
						b->width += SCROLLBAR_WIDTH;
				} else {
					font_func->width(&fstyle, b->text,
							b->length, &b->width);
					b->flags |= MEASURED;
				}
			}

			/* If the current text has not been measured (i.e. its
			 * width was estimated after splitting), and it fits on
			 * the line, measure it properly, so next box is placed
			 * correctly. */
			if (b->text && (x + b->width < x1 - x0) &&
					!(b->flags & MEASURED) &&
					b->next) {
				font_func->width(&fstyle, b->text,
						 b->length, &b->width);
				b->flags |= MEASURED;
			}

			x += b->width;
			space_after = seen ? layout_space(content, b) : 0;
			continue;
		}

		space_after = seen ? layout_space(content, b) : 0;

		/* inline replaced, 10.3.2 and 10.6.2 */
		assert(b->style);

		layout_find_dimensions(&content->unit_len_ctx,
				*width, -1, b, b->style,
				&b->width, &b->height,
				&max_width, &min_width,
				&max_height, &min_height,
				NULL, NULL, NULL);

		if ((b->object && !(b->flags & REPLACE_DIM)) ||
				(b->flags & NATURAL_SIZE) != 0) {
			layout_get_object_dimensions(&content->unit_len_ctx,
					b, &b->width, &b->height,
					min_width, max_width,
					min_height, max_height);
		} else if (b->flags & IFRAME) {
			/* TODO: should we look at the content dimensions? */
			if (b->width == AUTO)
				b->width = layout_frame == 0 ? 300 : 150;
			b->width = within(b->width, min_width, max_width);
			layout_ratio_height(b);
			if (b->height == AUTO)
				b->height = layout_frame == 0 ? 150 : 300;
			b->height = within(b->height, min_height, max_height);

			/* We reformat the iframe browser window to new
			 * dimensions in pass 2 */
		} else {
			/* form control with no object */
			if (b->width == AUTO)
				b->width = FIXTOINT(css_unit_len2device_px(
						b->style,
						&content->unit_len_ctx, INTTOFIX(1),
						CSS_UNIT_EM));
			if (b->height == AUTO)
				b->height = FIXTOINT(css_unit_len2device_px(
						b->style,
						&content->unit_len_ctx, INTTOFIX(1),
						CSS_UNIT_EM));
		}

		/* Reformat object to new box size */
		if (b->object && content_can_reformat(b->object) &&
				b->width !=
				content_get_available_width(b->object)) {
			css_fixed value = 0;
			css_unit unit = CSS_UNIT_PX;
			enum css_height_e htype = css_computed_height(b->style,
					&value, &unit);

			content_reformat(b->object, false, b->width, b->height);

			if (htype == CSS_HEIGHT_AUTO &&
					layout_has_picture(b) == false)
				b->height = content_get_height(b->object);
		}

		if (height < b->height)
			height = b->height;

		x += b->width;
	}

	/* find new sides using this height */
	x0 = cx;
	x1 = cx + *width;
	find_sides(cont->float_children, cy, cy + height, &x0, &x1,
			&left, &right);
	x0 -= cx;
	x1 -= cx;

	if (indent)
		first->parent->start_column = left != NULL ? max(x0, 0) : 0;
	if (rtl)
		x1 -= text_indent;
	else
		x0 += text_indent;

	if (x1 < x0)
		x1 = x0;

	space_after = 0;

	/* pass 2: place boxes in line: loop body executed at least once */

	NSLOG(layout, DEBUG,  "x0 %i, x1 %i, x1 - x0 %i", x0, x1, x1 - x0);

	floats = left != NULL || right != NULL;
	seen = false;
	for (x = 0, b = first; b != NULL && (x <= x1 - x0 - balance_cut ||
			b->type == BOX_INLINE_END || b == first ||
			layout_leaves_line(b) || (floats == false &&
			layout_has_break(first, b) == false)); b = b->next) {

		NSLOG(layout, DEBUG,  "pass 2: b %p, x %i", b, x);

		if (layout_leaves_line(b)) {
			b->x = x + space_after;

		} else if (lh__box_is_inline_flow(b)) {
			assert(b->width != UNKNOWN_WIDTH);

			x += space_after;
			b->x = x;
			if (layout_is_tab(b))
				b->width = layout_tab_width(content, b, x0 +
						x);

			if ((b->type == BOX_INLINE && !b->inline_end) ||
					b->type == BOX_INLINE_BLOCK ||
					b->type == BOX_INLINE_FLEX) {
				b->x += b->margin[LEFT] + b->border[LEFT].width;
				x = b->x + b->padding[LEFT] + b->width +
						b->padding[RIGHT] +
						b->border[RIGHT].width +
						b->margin[RIGHT];
			} else if (b->type == BOX_INLINE) {
				b->x += b->margin[LEFT] + b->border[LEFT].width;
				x = b->x + b->padding[LEFT] + b->width;
			} else if (b->type == BOX_INLINE_END) {
				b->height = b->inline_end->height;
				x += b->padding[RIGHT] +
						b->border[RIGHT].width +
						b->margin[RIGHT];
			} else {
				x += b->width;
			}

			if (b->length > 0 || (b->type != BOX_INLINE &&
					b->type != BOX_INLINE_END) ||
					lh__box_is_replace(b))
				seen = true;
			space_after = seen ? layout_space(content, b) : 0;
			move_y = true;
		} else if (b->type == BOX_BR) {
			b->x = x;
			b->width = 0;
			br_box = b;
			b = b->next;
			move_y = true;
			break;

		} else {
			/* float */
			NSLOG(layout, DEBUG,  "float %p", b);

			floats = floats || seen == false;
			d = b->children;
			d->float_children = 0;
			d->cached_place_below_level = 0;
			b->float_container = d->float_container = cont;

			if (!layout_float(d, *width, content))
				return false;

			NSLOG(layout, DEBUG,
			      "%p : %d %d",
			      d,
			      d->margin[TOP],
			      d->border[TOP].width);

			d->x = d->margin[LEFT] + d->border[LEFT].width;
			d->y = d->margin[TOP] + d->border[TOP].width;
			b->width = d->margin[LEFT] + d->border[LEFT].width +
					d->padding[LEFT] + d->width +
					d->padding[RIGHT] +
					d->border[RIGHT].width +
					d->margin[RIGHT];
			b->height = d->margin[TOP] + d->border[TOP].width +
					d->padding[TOP] + d->height +
					d->padding[BOTTOM] +
					d->border[BOTTOM].width +
					d->margin[BOTTOM];

			if (b->width > (x1 - x0) - x)
				place_below = true;
			below = d->style == NULL ? 0 :
					layout_clear(cont->float_children,
					css_computed_clear(d->style));
			if (d->style && below <= cy &&
					(!place_below ||
					(left == 0 && right == 0 && x == 0)) &&
					cy >= cont->clear_level &&
					cy >= cont->cached_place_below_level) {
				/* + not cleared or,
				 *   cleared and there are no floats to clear
				 * + fits without needing to be placed below or,
				 *   this line is empty with no floats
				 * + current y, cy, is below the clear level
				 *
				 * Float affects current line */
				if (b->type == BOX_FLOAT_LEFT) {
					b->x = cx + x0;
					if (b->width > 0 && b->height > 0) {
						x0 += b->width;
						left = b;
					}
				} else {
					b->x = cx + x1 - b->width;
					if (b->width > 0 && b->height > 0) {
						x1 -= b->width;
						right = b;
					}
				}
				b->y = cy;
			} else {
				/* cleared or doesn't fit on line */
				/* place below into next available space */
				int fcy = (cy > cont->clear_level) ? cy :
						cont->clear_level;
				fcy = (fcy > cont->cached_place_below_level) ?
						fcy :
						cont->cached_place_below_level;
				fy = (fy > fcy) ? fy : fcy;
				fy = (fy == cy && x > 0) ? fy + height : fy;

				place_float_below(b, *width, cx, fy, cont);
				fy = b->y;
				if (below > cy) {
					/* to be cleared below existing
					 * floats */
					if (b->type == BOX_FLOAT_LEFT)
						b->x = cx;
					else
						b->x = cx + *width - b->width;

					fcy = below;
					if (fcy > cont->clear_level)
						cont->clear_level = fcy;
					if (b->y < fcy)
						b->y = fcy;
				}
				if (b->type == BOX_FLOAT_LEFT)
					left = b;
				else
					right = b;
			}
			add_float_to_container(cont, b);
		}
	}

	if (x1 - x0 - balance_cut < x && br_box == NULL && move_y) {
		struct box *stop = b;
		bool whole = true;

		if (layout_break_line(content, first, stop,
				max(x1 - x0 - balance_cut, 0),
				floats, &b, &x, &move_below, &whole) == false)
			return false;
		if (whole == false)
			balance_broke_word = true;
		if (layout_box_is_later(stop, b))
			layout_place_late(content, stop, b, x);
		if (cont->float_children != NULL)
			remove_later_floats(cont, b, stop);
		forced = b == NULL || b->type == BOX_BR;
		if (move_below)
			used_height = layout_float_space(left, right, cy);
		else if (b != NULL && b->type == BOX_BR) {
			br_box = b;
			b->x = x;
			b->width = 0;
			b = b->next;
		}
		move_y = true;
	}

	if (move_below == false) {
		h = layout_trim_line(content, first, b, x1 - x0, x, forced);
		hang = first->parent->bidi ? layout_bidi_width(first, b) : 0;
		if (forced)
			x = h;
		hang -= x;
		x0 += layout_align_text(content, first, b, x1 - x0, x, forced,
				rtl);
		if (first->parent->bidi && layout_bidi_order(content, first, b,
				hang) == false)
			return false;
	}

	for (d = first; d != b; d = d->next) {
		d->flags &= ~NEW_LINE;

		if (layout_leaves_line(d)) {
			/* positioned inline-blocks:
			 * set static position (x,y) only, rest of positioning
			 * is handled later */
			if (d->flags & BLOCK_IN_LINE)
				d->x = rtl ? line_width : 0;
			else if (rtl && line_is_empty(first, d))
				d->x = x1;
			else
				d->x += x0;
			d->flags &= ~FROM_RIGHT;
			d->from_bottom = false;
			if (rtl)
				d->flags |= FROM_RIGHT;
			d->y = *y;
			continue;
		} else if ((d->type == BOX_INLINE &&
				lh__box_is_replace(d) == false) ||
				d->type == BOX_BR ||
				d->type == BOX_TEXT ||
				d->type == BOX_INLINE_END) {
			/* regular (non-replaced) inlines */
			d->x += x0;
			d->y = *y - d->padding[TOP];

			if (d->type == BOX_TEXT && d->height > used_height) {
				/* text */
				used_height = d->height;
			}
		} else if ((d->type == BOX_INLINE) ||
				d->type == BOX_INLINE_FLEX ||
				d->type == BOX_INLINE_BLOCK) {
			/* replaced inlines and inline-blocks */
			d->x += x0;
			d->y = *y + d->border[TOP].width + d->margin[TOP];
			h = d->margin[TOP] + d->border[TOP].width +
					d->padding[TOP] + d->height +
					d->padding[BOTTOM] +
					d->border[BOTTOM].width +
					d->margin[BOTTOM];
			if (used_height < h)
				used_height = h;
		}
	}

	first->flags |= NEW_LINE;

	assert(b != first || (move_y && 0 < used_height && (left || right)));

	line_height = layout_align_line(content, align, first, b, *y,
			has_text_children || content->quirks ==
			DOM_DOCUMENT_QUIRKS_MODE_NONE ||
			first->parent->parent->gadget != NULL, &cont_base);
	if (first->parent->parent->gadget == NULL && line_is_empty(first, b))
		line_height = 0;
	if (used_height == 0 || move_below == false)
		used_height = line_height;
	first->parent->baseline = *y + cont_base;
	for (d = first; d != b; d = d->next)
		if ((d->flags & BLOCK_IN_LINE) &&
				line_is_empty(first, d) == false)
			d->y = *y + used_height;

	/* handle clearance for br */
	if (br_box && br_box->node != NULL &&
			css_computed_clear(br_box->style) != CSS_CLEAR_NONE) {
		int clear_y = layout_clear(cont->float_children,
				css_computed_clear(br_box->style));
		if (used_height < clear_y - cy)
			used_height = clear_y - cy;
	}

	if (move_y)
		*y += used_height;
	*next_box = b;
	*width = x; /* return actual width */
	return true;
}


/**
 * Join the texts that an earlier layout split at the ends of lines.
 *
 * \param inline_container  container of the texts
 * \param first             box to start with
 */
static void layout_join_texts(struct box *inline_container, struct box *first)
{
	struct box *b, *next;

	for (b = first; b != NULL; b = b->next) {
		while (b->text != NULL && (next = b->next) != NULL &&
				(next->flags & CLONE) &&
				next->text >= b->text + b->length &&
				next->text <= b->text + b->length + 1) {
			b->length = next->text + next->length - b->text;
			b->space = next->space;
			b->space_style = next->space_style;
			b->width = UNKNOWN_WIDTH;
			b->flags &= ~MEASURED;
			b->next = next->next;
			if (b->next != NULL)
				b->next->prev = b;
			else
				inline_container->last = b;
		}
	}
}

/**
 * Whether text-box-trim cuts the space at an edge of some lines.
 *
 * The property can be on the block with the lines, or on a block around it if
 * nothing is between that edge and the lines.
 *
 * \param box  inline container with the lines
 * \param end  whether to look at the lower edge
 */
static bool layout_trims(const struct box *box, bool end)
{
	const struct box *b;
	lwc_string *trim;
	const char *s;

	for (; box->parent != NULL; box = box->parent) {
		for (b = end ? box->next : box->prev; b != NULL;
				b = end ? b->next : b->prev)
			if (lh__box_is_float_box(b) == false && (b->style ==
					NULL || lh__box_is_absolute(b) ==
					false))
				return false;
		b = box->parent;
		if (b->style == NULL)
			continue;
		trim = css_computed_text_box_trim(b->style);
		s = trim == NULL ? "none" : lwc_string_data(trim);
		if (strcmp(s, "trim-both") == 0 || strcmp(s, end ? "trim-end" :
				"trim-start") == 0)
			return b->type != BOX_FLEX &&
					b->type != BOX_INLINE_FLEX;
		if (b->type != BOX_BLOCK || layout_is_flow_root(b) ||
				b->padding[end ? BOTTOM : TOP] != 0 ||
				b->border[end ? BOTTOM : TOP].width != 0)
			return false;
	}
	return false;
}

/**
 * Get the distance from the baseline to the edge of the letters at which
 * text-box-trim cuts.
 *
 * \param style  style of the block with the lines
 * \param end    whether to get the lower edge
 */
static int layout_text_edge(const html_content *content,
		const css_computed_style *style, bool end)
{
	const struct gui_layout_table *font_func = content->font_func;
	lwc_string *value = css_computed_text_box_edge(style);
	const char *s = value == NULL ? "auto" : lwc_string_data(value);
	int ascent = 0, descent = 0, line = 0;
	enum plot_font_measure kind = PLOT_FONT_MEASURE_NONE;
	plot_font_style_t fstyle;

	if (end && strstr(s, "alphabetic") != NULL)
		return 0;
	font_plot_style_from_css(&content->unit_len_ctx, style, &fstyle);
	if (end == false && strncmp(s, "cap", 3) == 0)
		kind = PLOT_FONT_MEASURE_CAP_HEIGHT;
	else if (end == false && strncmp(s, "ex", 2) == 0)
		kind = PLOT_FONT_MEASURE_EX_HEIGHT;
	if (kind != PLOT_FONT_MEASURE_NONE && font_func->measure != NULL)
		return font_func->measure(&fstyle, kind) * FIXTOFLT(
				css_unit_len2device_px(style,
				&content->unit_len_ctx, INTTOFIX(1),
				CSS_UNIT_EM)) + 0.5f;
	if (font_func->metrics == NULL || font_func->metrics(&fstyle, &ascent,
			&descent, &line) != NSERROR_OK)
		return 0;
	return end ? descent : ascent;
}

/**
 * Prepare the boxes of an inline container for a layout.
 *
 * \param inline_container   the container
 * \param first              box to start with, all lines before are ready
 * \param has_text_children  updated to whether there is text
 * \param content            memory pool for any new boxes
 * \return false on memory exhaustion
 */
static bool layout_start_lines(struct box *inline_container,
		struct box *first, bool *has_text_children, html_content *content)
{
	struct box *c;

	layout_join_texts(inline_container, first);
	if (layout_bidi_prepare(content, inline_container, first) == false)
		return false;
	for (c = first; c != NULL; c = c->next) {
		bool is_pre = false;

		layout_reset_text(c);

		if (c->style) {
			enum css_white_space_e whitespace;

			whitespace = css_computed_white_space(c->style);

			is_pre = (whitespace == CSS_WHITE_SPACE_PRE ||
				whitespace == CSS_WHITE_SPACE_PRE_LINE ||
				whitespace == CSS_WHITE_SPACE_PRE_WRAP ||
				whitespace == CSS_WHITE_SPACE_BREAK_SPACES);
		}

		if ((lh__box_is_object(c) == false &&
				c->text && (c->length || is_pre)) ||
				c->type == BOX_BR)
			*has_text_children = true;
	}
	return true;
}

/** Most lines that text-wrap: balance changes */
#define BALANCE_LINES 10

/** Whether the lines of a container shall have about the same length. */
static bool layout_is_balanced(const struct box *inline_container)
{
	const struct box *block = inline_container->parent;
	lwc_string *wrap = block->style == NULL ? NULL :
			css_computed_text_wrap_style(block->style);

	return wrap != NULL && strcmp(lwc_string_data(wrap), "balance") == 0;
}

/** The lines up to a forced break. */
struct paragraph {
	struct box *container; /**< container of the lines */
	struct box *first; /**< first box of the first line */
	struct box *cont; /**< box that holds the floats */
	int cx; /**< place of the container in it */
	int cy; /**< top of the first line in it */
	bool indent; /**< it has the first line of the block */
	bool has_text; /**< there is text in the container */
	int shown; /**< most lines that line-clamp lets be seen */
};

/**
 * Count the lines of a paragraph, up to one more than a number.
 *
 * \param p        the paragraph
 * \param content  the document
 * \param align    vertical alignment before the paragraph
 * \param most     the number
 * \param end      updated to what is after the last line that is seen
 * \param height   updated to the height of the lines
 */
static int layout_count_lines(const struct paragraph *p,
		html_content *content, struct align_state *align, int most,
		const void **end, int *height)
{
	struct align_state now = *align;
	struct box *c, *next;
	int count = 0, y = 0, width;
	int clear_level = p->cont->clear_level;
	int place_level = p->cont->cached_place_below_level;
	bool has_text = p->has_text;

	if (layout_start_lines(p->container, p->first, &has_text, content) ==
			false)
		return -1;
	for (c = p->first; c != NULL && count <= most; c = next) {
		width = p->container->width;
		if (layout_line(c, &width, &y, p->cx, p->cy + y, p->cont,
				p->indent && count == 0, p->has_text, content,
				&now, &next) == false)
			return -1;
		count++;
		*end = next == NULL ? NULL : next->text != NULL ?
				(const void *) next->text : next;
		if (next == NULL || (next->prev != NULL &&
				next->prev->type == BOX_BR) ||
				count == p->shown)
			break;
	}
	remove_later_floats(p->cont, p->first, NULL);
	p->cont->clear_level = clear_level;
	p->cont->cached_place_below_level = place_level;
	*height = y;
	return count;
}

/** Find how much shorter lines can get without making more of them. */
static int layout_find_balance(const struct paragraph *p,
		html_content *content, struct align_state *align)
{
	int low = 0, high = p->container->width, lines, now;
	int height = 0, now_height = 0;
	const void *end = NULL, *now_end = NULL;
	bool has_text = p->has_text;

	balance_cut = 0;
	lines = layout_count_lines(p, content, align, BALANCE_LINES, &end,
			&height);
	if (lines < 2 || lines > BALANCE_LINES)
		high = 1;
	while (high - low > 1) {
		balance_cut = (low + high) / 2;
		balance_broke_word = false;
		now = layout_count_lines(p, content, align, lines, &now_end,
				&now_height);
		if (now > lines || now < 0 || now_end != end ||
				now_height > height ||
				balance_broke_word)
			high = balance_cut;
		else
			low = balance_cut;
	}
	balance_cut = 0;
	layout_start_lines(p->container, p->first, &has_text, content);
	return low;
}

/**
 * Layout lines of text or inline boxes with floats.
 *
 * \param box inline container box
 * \param width horizontal space available
 * \param cont ancestor box which defines horizontal space, for floats
 * \param cx box position relative to cont
 * \param cy box position relative to cont
 * \param content  memory pool for any new boxes
 * \return true on success, false on memory exhaustion
 */
static bool layout_inline_container(struct box *inline_container, int width,
		struct box *cont, int cx, int cy, html_content *content)
{
	bool first_line = true;
	const int cut_before = balance_cut;
	bool balanced;
	int shown;
	bool has_text_children;
	struct box *c, *next;
	int y = 0, top;
	int curwidth,maxwidth = width;
	int cut;
	bool trims[2];
	const css_computed_style *style = inline_container->parent->style;
	struct align_state align;
	struct known_layouts *known;
	struct layout_key key;

	assert(inline_container->type == BOX_INLINE_CONTAINER);

	trims[0] = layout_trims(inline_container, false);
	trims[1] = layout_trims(inline_container, true);
	known = cont->float_children != NULL ||
			layout_can_keep(inline_container) == false ? NULL :
			layout_get_known(content, inline_container);
	if (known != NULL) {
		layout_get_key(inline_container, width, -1, &key);
		key.height = trims[0] + 2 * trims[1];
		if ((inline_container->parent->flags & SIZE_KNOWN) != 0)
			key.container_height = inline_container->parent->height;
		if (layout_find_known(known, inline_container, &key) ==
				known->current && known->current >= 0)
			return true;
	} else if (inline_container->known != NULL) {
		inline_container->known->layout = 0;
	}
	NSLOG(layout, DEBUG,
	      "inline_container %p, width %i, cont %p, cx %i, cy %i",
	      inline_container,
	      width,
	      cont,
	      cx,
	      cy);


	layout_align_start(&align, inline_container->parent);
	inline_container->baseline = INT_MIN;
	has_text_children = false;
	if (layout_start_lines(inline_container, inline_container->children,
			&has_text_children, content) == false)
		return false;
	balance_cut = 0;
	balanced = layout_is_balanced(inline_container);
	shown = balanced && css_computed_line_clamp(
			inline_container->parent->style) != NULL ?
			atoi(lwc_string_data(css_computed_line_clamp(
			inline_container->parent->style))) : 0;

	/** \todo fix wrapping so that a box with horizontal scrollbar will
	 * shrink back to 'width' if no word is wider than 'width' (Or just set
	 * curwidth = width and have the multiword lines wrap to the min width)
	 */
	for (c = inline_container->children; c; ) {

		NSLOG(layout, DEBUG, "c %p", c);

		if (balanced && (first_line || c->prev == NULL ||
				c->prev->type == BOX_BR)) {
			struct paragraph p = { inline_container, c, cont, cx,
					cy + y, first_line,
					has_text_children, shown };

			balance_cut = layout_find_balance(&p, content, &align);
		}
		if (shown > 0)
			shown--;
		curwidth = inline_container->width;
		top = y;
		if (!layout_line(c, &curwidth, &y, cx, cy + y, cont, first_line,
				has_text_children, content, &align, &next))
			return false;
		maxwidth = max(maxwidth,curwidth);
		if (first_line && y > 0 && style != NULL &&
				inline_container->baseline != INT_MIN &&
				trims[0]) {
			cut = inline_container->baseline - layout_text_edge(
					content, style, false);
			for (; c != next; c = c->next)
				c->y -= cut;
			inline_container->baseline -= cut;
			y -= cut;
		}
		c = next;
		if (first_line || top == 0)
			inline_container->rows = inline_container->baseline;
		first_line = false;
	}
	if (y > 0 && style != NULL && inline_container->baseline != INT_MIN &&
			trims[1])
		y = inline_container->baseline + layout_text_edge(content,
				style, true);

	balance_cut = cut_before;
	inline_container->width = maxwidth;
	inline_container->height = y;
	if (known != NULL) {
		known->count = 0;
		layout_add_known(known, inline_container, &key);
	}

	return true;
}

/**
 * Tell if a block has no height and no children but positioned ones.
 *
 * \param box  The box, with its dimensions
 */
static bool layout_only_absolute(const struct box *box)
{
	if (box->type != BOX_BLOCK || box->gadget != NULL ||
			lh__box_is_replace(box) ||
			box->object != NULL || (box->flags & IFRAME) != 0 ||
			box->padding[TOP] != 0 || box->padding[BOTTOM] != 0 ||
			box->border[TOP].width != 0 ||
			box->border[BOTTOM].width != 0 ||
			(box->height != AUTO && box->height != 0) ||
			css_computed_clear(box->style) != CSS_CLEAR_NONE ||
			layout_is_flow_root(box))
		return false;
	return layout_has_no_flow(box);
}

/**
 * Look for the end of the last line that line-clamp lets be seen.
 *
 * \param box   box with the lines
 * \param left  number of lines that are still seen, updated
 * \param y     updated to the end of the last line, from the top of the box
 * \return whether a line was found that is not seen
 */
static bool layout_find_cut(struct box *box, int *left, int *y)
{
	struct box *b, *text = NULL;
	int inner;

	for (b = box->children; b != NULL; b = b->next) {
		if (box->type != BOX_INLINE_CONTAINER) {
			if ((b->type != BOX_BLOCK && b->type !=
					BOX_INLINE_CONTAINER) || (b->style !=
					NULL && lh__box_is_absolute(b)))
				continue;
			if (layout_find_cut(b, left, &inner)) {
				*y = b->y + inner;
				return true;
			}
			continue;
		}
		if ((b->flags & NEW_LINE) && (*left)-- == 0) {
			*left = 0;
			*y = b->y;
			if (text != NULL)
				text->flags |= CUT_LINE;
			return true;
		}
		b->flags &= ~CUT_LINE;
		if (b->type == BOX_TEXT && b->text != NULL)
			text = b;
	}
	return false;
}

/** Make a block end after the lines that line-clamp lets be seen. */
static void layout_clamp_lines(struct box *block, int *bottom)
{
	lwc_string *value = block->style == NULL ? NULL :
			css_computed_line_clamp(block->style);
	int left, y;

	if (value == NULL)
		return;
	left = atoi(lwc_string_data(value));
	if (left > 0 && layout_find_cut(block, &left, &y))
		*bottom = min(*bottom, y);
}

/**
 * Lay out a block that layout_only_absolute() takes.
 *
 * The margins around it collapse through it. It is itself below them.
 *
 * \param box     The box, placed without the margin
 * \param margin  The margin
 */
static void layout_empty_block(struct box *box, int margin)
{
	struct box *c;

	box->height = 0;
	box->y += margin;
	for (c = box->children; c != NULL; c = c->next) {
		c->x = box->padding[LEFT];
		c->y = 0;
	}
}


/* exported function documented in html/layout_internal.h */
int layout_columns_limit(const html_content *content, struct box *box)
{
	int limit = layout_height_limit(&content->unit_len_ctx, box,
			box->style, true, 0, layout_height_base(box, NULL, -1));

	return limit < 0 ? INT_MAX : limit;
}

/* exported function documented in html/layout_internal.h */
bool layout_alone(struct box *box, struct box *block, int viewport_height,
		html_content *content)
{
	if (box->type == BOX_TABLE) {
		if (layout_content(box, block->width, -1, content) == false)
			return false;
		layout_solve_width(box, block->width, box->width, 0, 0, -1, -1);
		return true;
	}
	layout_block_find_dimensions(&content->unit_len_ctx, block->width,
			viewport_height, 0, 0, box);
	layout_block_add_scrollbar(box, RIGHT);
	layout_block_add_scrollbar(box, BOTTOM);
	if (layout_content(box, box->width, box->type == BOX_FLEX ? -1 :
			viewport_height, content) == false)
		return false;
	if (box->height == AUTO)
		box->height = 0;
	return true;
}

/** Whether a box is the first or last one with a place in its parent. */
static bool layout_is_end(const struct box *box, bool last)
{
	const struct box *b;

	for (b = last ? box->next : box->prev; b != NULL; b = last ? b->next :
			b->prev)
		if ((b->style == NULL || lh__box_is_absolute(b) == false) &&
				(b->type != BOX_INLINE_CONTAINER ||
				b->height != 0))
			return false;
	return true;
}

/**
 * Find the box that moves down instead of a box, because a break is not
 * possible between the top of a box and its first child.
 *
 * \param above  updated to the space between the tops of the two boxes
 */
static struct box *layout_first_above(struct box *box, struct box *block,
		int *above)
{
	*above = 0;
	while (box->parent != block && layout_is_end(box, false)) {
		*above += box->y - box->border[TOP].width +
				box->parent->border[TOP].width;
		box = box->parent;
	}
	return box;
}

/** Get the space below a box that a break does not take away from it. */
static int layout_edge_below(const struct box *box, const struct box *block)
{
	int below = 0;

	for (; box->parent != block && layout_is_end(box, true); box =
			box->parent) {
		if (box->parent->height != AUTO)
			break;
		below += box->parent->padding[BOTTOM] +
				box->parent->border[BOTTOM].width;
	}
	return below;
}

/**
 * Move a box down to the next column.
 *
 * \param box    the box
 * \param block  box with the strip
 * \param gap    how far
 * \param y      top of the border of the box in the strip
 * \param cy     current place in the strip, updated
 */
static void layout_move_down(html_content *content, struct box *box,
		struct box *block, int gap, int y, int *cy)
{
	int above;
	struct box *outer, *f;
	const struct box *b;

	if (gap <= 0)
		return;
	outer = layout_first_above(box, block, &above);
	if (outer != box) {
		if (columns_at_start(content, y - above))
			return;
		gap += above;
	}
	outer->y += gap;
	*cy += gap;
	for (f = block->float_children; f != NULL; f = f->next_float) {
		for (b = f->parent; b != NULL && b != outer; b = b->parent)
			;
		if (b == outer)
			f->y += gap;
	}
}

/** Move a box down if a break is asked for before it. */
static void layout_break_before(html_content *content, struct box *box,
		struct box *block, int *cy)
{
	const struct box *before = box->prev;
	struct box *outer;
	int above, gap;

	while (before != NULL && before->style != NULL &&
			lh__box_is_absolute(before))
		before = before->prev;
	if (columns_wants_break(box, false) == false && (before == NULL ||
			columns_wants_break(before, true) == false))
		return;
	outer = layout_first_above(box, block, &above);
	gap = columns_forced_gap(content, *cy - box->border[TOP].width -
			above);
	outer->y += gap;
	*cy += gap;
}

/**
 * Move a box down that is not cut by a break.
 *
 * \param box    the box, it was laid out
 * \param block  box with the strip
 * \param top    top of its padding in the strip
 * \param cy     current place in the strip, updated
 */
static void layout_break_whole(html_content *content, struct box *box,
		struct box *block, int top, int *cy)
{
	int from = top - box->border[TOP].width, above, below, gap;

	below = layout_edge_below(box, block);
	layout_first_above(box, block, &above);
	gap = columns_kept(content, box, top + box->padding[TOP] +
			box->height + box->padding[BOTTOM] +
			box->border[BOTTOM].width, above, below);
	if (gap == 0)
		gap = columns_gap(content, box, from, above, below);
	layout_move_down(content, box, block, gap, from, cy);
}

/** Tell the text area of a box how its style puts text on lines. */
static void layout_set_lines(const css_unit_ctx *unit, const struct box *box)
{
	const css_computed_style *style = box->style;
	bool rtl = css_computed_direction(style) == CSS_DIRECTION_RTL;
	uint8_t spaces = css_computed_white_space(style);
	css_color color = 0;
	struct textarea_lines how = {
		.align = rtl ? TEXTAREA_RIGHT : TEXTAREA_LEFT,
		.wrap = spaces != CSS_WHITE_SPACE_PRE &&
				spaces != CSS_WHITE_SPACE_NOWRAP,
		.breaks_words = css_computed_overflow_wrap(style) != NULL ||
				css_computed_word_break(style) != NULL,
		.keeps_spaces = spaces == CSS_WHITE_SPACE_BREAK_SPACES,
		.line_height = layout_line_height(unit, style)
	};

	how.baseline = layout_baseline(unit, style, how.line_height);

	switch (css_computed_text_align(style)) {
	case CSS_TEXT_ALIGN_CENTER:
		how.align = TEXTAREA_CENTER;
		break;
	case CSS_TEXT_ALIGN_LEFT:
		how.align = TEXTAREA_LEFT;
		break;
	case CSS_TEXT_ALIGN_RIGHT:
		how.align = TEXTAREA_RIGHT;
		break;
	case CSS_TEXT_ALIGN_END:
		how.align = rtl ? TEXTAREA_LEFT : TEXTAREA_RIGHT;
		break;
	default:
		break;
	}
	how.hides_bars = box_hides_bars(box) ||
			css_computed_overflow_y(style) == CSS_OVERFLOW_HIDDEN;
	css_computed_color(style, &color);
	how.hides_text = nscss_color_is_transparent(color);
	textarea_set_lines(box->gadget->data.text.ta, &how);
}

/** End a box that may have to stay in one piece, with its bottom at cy. */
static void layout_break_kept(html_content *content, struct box *box,
		struct box *block, int bottom, int *cy)
{
	int above, height = bottom - (box->border[TOP].width +
			box->padding[TOP] + box->height + box->padding[BOTTOM] +
			box->border[BOTTOM].width);

	layout_first_above(box, block, &above);
	layout_move_down(content, box, block, columns_kept(content, box,
			bottom, above, layout_edge_below(box, block)), height,
			cy);
}

/* Documented in layout_intertnal.h */
bool layout_block_context(
		struct box *block,
		int viewport_height,
		html_content *content)
{
	struct box *box;
	int cx, cy;  /**< current coordinates */
	int max_pos_margin = 0;
	int max_neg_margin = 0;
	int y = 0;
	int lm, rm, used;
	int before_max = 0, before_min = 0;
	struct box *margin_collapse = NULL, *first = NULL;
	bool in_margin = false, strip = columns_is_strip(content, block);
	bool early;
	css_fixed gadget_size;
	css_unit gadget_unit; /* Checkbox / radio buttons */

	if (layout_is_turned(block))
		return layout_turned_box(block, viewport_height, content);

	assert(block->type == BOX_BLOCK ||
			block->type == BOX_INLINE_BLOCK ||
			block->type == BOX_TABLE_CELL ||
			block->type == BOX_FLEX ||
			block->type == BOX_INLINE_FLEX);
	assert(block->width != UNKNOWN_WIDTH);
	assert(block->width != AUTO);

	block->float_children = NULL;
	block->cached_place_below_level = 0;
	block->clear_level = 0;
	early = strip == false && block->height == AUTO &&
			block->type == BOX_BLOCK &&
			layout_bar_side(BOTTOM) == TOP &&
			layout_is_in_flow(block);
	if (early)
		block->padding[TOP] += layout_bar(block, BOTTOM);

	/* special case if the block contains an object */
	if (block->object || (block->flags & NATURAL_SIZE) != 0) {
		int temp_width = block->width;
		if (block->object && !layout_block_object(block))
			return false;
		layout_get_object_dimensions(&content->unit_len_ctx,
				block, &temp_width,
				&block->height, INT_MIN, INT_MAX,
				INT_MIN, INT_MAX);
		return true;
	} else if (block->flags & REPLACE_DIM) {
		if (block->height == AUTO)
			block->height = 0;
		return true;
	}

	/* special case if the block contains an radio button or checkbox */
	if (block->gadget && (block->gadget->type == GADGET_RADIO ||
			block->gadget->type == GADGET_CHECKBOX)) {
		/* form checkbox or radio button
		 * if width or height is AUTO, set it to 1em */
		gadget_unit = CSS_UNIT_EM;
		gadget_size = INTTOFIX(1);
		if (block->height == AUTO)
			block->height = FIXTOINT(css_unit_len2device_px(
					block->style,
					&content->unit_len_ctx,
					gadget_size, gadget_unit));
	}

	box = block->children;
	/* set current coordinates to top-left of the block */
	cx = 0;
	y = cy = block->padding[TOP];
	if (strip == false && columns_wanted(block)) {
		if (columns_layout(block, viewport_height, content, &used) ==
				false)
			return false;
		cy += used;
		box = NULL;
	} else if (strip == false) {
		block->multicol = NULL;
	}
	if (box)
		box->y = block->padding[TOP];

	/* Step through the descendants of the block in depth-first order, but
	 * not into the children of boxes which aren't blocks. For example, if
	 * the tree passed to this function looks like this (box->type shown):
	 *
	 *  block -> BOX_BLOCK
	 *             BOX_BLOCK * (1)
	 *               BOX_INLINE_CONTAINER * (2)
	 *                 BOX_INLINE
	 *                 BOX_TEXT
	 *                 ...
	 *             BOX_BLOCK * (3)
	 *               BOX_TABLE * (4)
	 *                 BOX_TABLE_ROW
	 *                   BOX_TABLE_CELL
	 *                     ...
	 *                   BOX_TABLE_CELL
	 *                     ...
	 *               BOX_BLOCK * (5)
	 *                 BOX_INLINE_CONTAINER * (6)
	 *                   BOX_TEXT
	 *                   ...
	 * then the while loop will visit each box marked with *, setting box
	 * to each in the order shown. */
	while (box) {
		enum css_overflow_e overflow_x = CSS_OVERFLOW_VISIBLE;
		enum css_overflow_e overflow_y = CSS_OVERFLOW_VISIBLE;

		assert(box->type == BOX_BLOCK ||
				box->type == BOX_FLEX ||
				box->type == BOX_TABLE ||
				box->type == BOX_INLINE_CONTAINER);

		box->holder = NULL;
		if (strip && columns_is_spanner(box)) {
			y += max_pos_margin - max_neg_margin;
			cy += max_pos_margin - max_neg_margin;
			max_pos_margin = max_neg_margin = 0;
			in_margin = false;
			margin_collapse = NULL;
			if (columns_end_run(content, cy, box) == false)
				return false;
			goto advance_to_next_box;
		}

		/* Tables are laid out before being positioned, because the
		 * position depends on the width which is calculated in
		 * table layout. Blocks and inline containers are positioned
		 * before being laid out, because width is not dependent on
		 * content, and the position is required during layout for
		 * correct handling of floats.
		 */

		if (box->style &&
				(css_computed_position(box->style) ==
					CSS_POSITION_ABSOLUTE ||
				 css_computed_position(box->style) ==
					CSS_POSITION_FIXED)) {
			box->x = box->parent->padding[LEFT];
			box->flags &= ~FROM_RIGHT;
			box->from_bottom = false;
			if (css_computed_direction(box->parent->style) ==
					CSS_DIRECTION_RTL) {
				box->x += box->parent->width;
				box->flags |= FROM_RIGHT;
			}
			/* its static position is below the margin that waits,
			 * after a line the margin belongs to later boxes */
			if (box->prev == NULL || box->prev->type !=
					BOX_INLINE_CONTAINER ||
					box->prev->height == 0)
				box->y += max_pos_margin - max_neg_margin;
			/* absolute positioned; this element will establish
			 * its own block context when it gets laid out later,
			 * so no need to look at its children now. */
			goto advance_to_next_box;
		}

		/* If we don't know which box the current margin collapses
		 * through to, find out.  Update the pos/neg margin values. */
		if (margin_collapse == NULL) {
			before_max = max_pos_margin;
			before_min = max_neg_margin;
			first = box;
			margin_collapse = layout_next_margin_block(
					&content->unit_len_ctx, box, block,
					viewport_height,
					&max_pos_margin, &max_neg_margin);
			/* We have a margin that has not yet been applied. */
			in_margin = true;
		}

		/* Clearance. */
		y = 0;
		if (box->style && css_computed_clear(box->style) !=
				CSS_CLEAR_NONE)
			y = layout_clear(block->float_children,
					css_computed_clear(box->style));

		/* Find box's overflow properties */
		if (box->style) {
			overflow_x = lh__overflow_x(box->style);
			overflow_y = layout_overflow_y(box);
			if (overflow_y == CSS_OVERFLOW_VISIBLE)
				overflow_x = CSS_OVERFLOW_VISIBLE;
		}

		/* Blocks establishing a block formatting context get minimum
		 * left and right margins to avoid any floats. */
		lm = rm = 0;

		if (box->type == BOX_FLEX ||
		    box->type == BOX_BLOCK ||
		    box->flags & IFRAME) {
			if (lh__box_is_object(box) == false && box->style &&
					(box->type == BOX_FLEX ||
					overflow_x != CSS_OVERFLOW_VISIBLE ||
					overflow_y != CSS_OVERFLOW_VISIBLE ||
					layout_is_flow_root(box)))
				layout_beside_floats(&content->unit_len_ctx,
						box, block, viewport_height,
						cx, cy + max_pos_margin -
						max_neg_margin, &y);
			else
				layout_block_find_dimensions(
						&content->unit_len_ctx,
						box->parent->width,
						viewport_height, 0, 0, box);
			if (!(box->flags & IFRAME)) {
				layout_block_add_scrollbar(box, RIGHT);
				if (box->type == BOX_FLEX && box->height == AUTO)
					box->padding[BOTTOM] += layout_bar(box,
							BOTTOM);
				layout_block_add_scrollbar(box, BOTTOM);
			}
		} else if (box->type == BOX_TABLE) {
			if (box->style != NULL) {
				enum css_width_e wtype;
				css_fixed width = 0;
				css_unit unit = CSS_UNIT_PX;

				wtype = css_computed_width(box->style, &width,
						&unit);

				if (wtype == CSS_WIDTH_AUTO) {
					/* max available width may be
					 * diminished due to floats. */
					layout_table_beside_floats(box, block,
						cx, cy + max_pos_margin -
						max_neg_margin, &lm, &rm, &y);
				}
			}
			if (!layout_content(box, box->parent->width - lm - rm,
					-1, content))
				return false;
			layout_solve_width(box, box->parent->width, box->width,
					lm, rm, -1, -1);
		}

		/* Position box: horizontal. */
		box->x = box->parent->padding[LEFT] + box->margin[LEFT] +
				box->border[LEFT].width;
		cx += box->x;

		/* Position box: vertical. */
		if (box->border[TOP].width) {
			box->y += box->border[TOP].width;
			cy += box->border[TOP].width;
		}

		/* Vertical margin */
		if (((box->type == BOX_BLOCK && (box->flags & HAS_HEIGHT)) ||
		     box->type == BOX_FLEX ||
		     box->type == BOX_TABLE ||
		     (box->type == BOX_INLINE_CONTAINER &&
		      !box_is_first_child(box) &&
		      !layout_has_no_lines(box)) ||
		     margin_collapse == box) &&
		    in_margin == true) {
			/* Margin goes above this box. */
			used = max_pos_margin - max_neg_margin;
			if (strip)
				used = columns_margin(content, cy -
						box->border[TOP].width, used);
			cy += used;
			box->y += used;

			/* Current margin has been applied. */
			in_margin = false;
			max_pos_margin = max_neg_margin = 0;
		}

		if (in_margin && layout_only_absolute(box)) {
			used = max_pos_margin - max_neg_margin;
			if (first == box)
				used = max(before_max, box->margin[TOP]) -
						max(before_min,
						-box->margin[TOP]);
			layout_empty_block(box, used);
			cx -= box->x;
			y = box->y - used;
			goto advance_to_next_box;
		}

		/* Handle clearance */
		if (box->type != BOX_INLINE_CONTAINER && y > 0 &&
				cy - box->border[TOP].width < y) {
			/* box clears something*/
			box->y += y + box->border[TOP].width - cy;
			cy = y + box->border[TOP].width;
		}

		if (strip) {
			layout_break_before(content, box, block, &cy);
			columns_keep(content, box, cy -
					box->border[TOP].width);
		}

		/* Unless the box has an overflow style of visible, the box
		 * establishes a new block context. */
		if (box->type == BOX_FLEX ||
				(box->type == BOX_BLOCK && box->style &&
				 (overflow_x != CSS_OVERFLOW_VISIBLE ||
				  overflow_y != CSS_OVERFLOW_VISIBLE ||
				  layout_is_flow_root(box)))) {

			if (box->type == BOX_FLEX) {
				if (!layout_content(box, box->width, -1,
						content)) {
					return false;
				}
			} else {
				layout_content(box, box->width,
						viewport_height, content);
			}

			cy += box->padding[TOP];

			if (box->height == AUTO) {
				box->height = 0;
				layout_block_add_scrollbar(box, BOTTOM);
			}
			if (strip)
				layout_break_whole(content, box, block, cy -
						box->padding[TOP], &cy);

			cx -= box->x;
			cy += box->height + box->padding[BOTTOM] +
					box->border[BOTTOM].width;
			y = box->y + box->padding[TOP] + box->height +
					box->padding[BOTTOM] +
					box->border[BOTTOM].width;

			/* Skip children, because they are done in the new
			 * block context */
			goto advance_to_next_box;
		}

		if (box->type == BOX_BLOCK)
			box->float_children = NULL;

		NSLOG(layout, DEBUG,  "box %p, cx %i, cy %i, width %i",
				box, cx, cy, box->width);

		/* Layout (except tables). */
		if (box->object) {
			if (!layout_block_object(box))
				return false;

		} else if (box->type == BOX_INLINE_CONTAINER) {
			box->width = box->parent->width;
			y = in_margin ? max_pos_margin - max_neg_margin : 0;
			if (in_margin && first == box &&
					layout_has_no_lines(box))
				y = before_max - before_min;
			if (box->gaps != NULL)
				columns_join_lines(box);
			if (!layout_inline_container(box, box->width, block,
					cx, cy + y, content))
				return false;
			if (strip) {
				struct box *outer = layout_first_above(box,
						block, &used);

				used = columns_break_lines(content, box, cy +
						y, used, layout_edge_below(box,
						block));
				outer->y += used;
				cy += used;
			}

		} else if (box->type == BOX_TABLE) {
			/* Move down to avoid floats if necessary. */
			int x0, x1;
			struct box *left, *right;
			y = cy;
			while (1) {
				enum css_width_e wtype;
				css_fixed width = 0;
				css_unit unit = CSS_UNIT_PX;

				wtype = css_computed_width(box->style,
						&width, &unit);

				x0 = cx;
				x1 = cx + box->parent->width;
				find_sides(block->float_children, y,
						y + max(box->height - 1, 0),
						&x0, &x1, &left, &right);
				if (wtype == CSS_WIDTH_AUTO)
					break;
				if (box->width <= x1 - x0)
					break;
				if (!left && !right)
					break;
				else if (!left)
					y = right->y + right->height;
				else if (!right)
					y = left->y + left->height;
				else if (left->y + left->height <
						right->y + right->height)
					y = left->y + left->height;
				else
					y = right->y + right->height;
			}
			box->x += x0 - cx;
			cx = x0;
			box->y += y - cy;
			cy = y;
		}
		if (strip && (box->type == BOX_TABLE || box->object != NULL)) {
			layout_break_whole(content, box, block, cy, &cy);
		}

		/* Advance to next box. */
		if (box->type == BOX_BLOCK && !box->object && !(box->iframe) &&
				box->children) {
			/* Down into children. */

			if (box == margin_collapse) {
				/* Current margin collapsed though to this box.
				 * Unset margin_collapse. */
				margin_collapse = NULL;
			}

			y = box->padding[TOP];
			box = box->children;
			box->y = y;
			cy += y;
			continue;
		} else if (box->type == BOX_BLOCK || box->object ||
				box->flags & IFRAME)
			cy += box->padding[TOP];

		if (box->type == BOX_BLOCK && box->height == AUTO) {
			box->height = layout_contain_size(
					&content->unit_len_ctx, box, false,
					layout_empty_item(content, box));
			layout_block_add_scrollbar(box, BOTTOM);
			if (box->flags & MAKE_HEIGHT)
				layout_apply_minmax_height(
						&content->unit_len_ctx,
						box, NULL);
		} else if (box->type == BOX_BLOCK && (box->flags &
				RATIO_HEIGHT) != 0 && css_computed_position(
				box->style) != CSS_POSITION_ABSOLUTE) {
			layout_apply_minmax_height(&content->unit_len_ctx,
					box, NULL);
		}

		if (strip) {
			used = cy + box->height + box->padding[BOTTOM] +
					box->border[BOTTOM].width;
			layout_break_kept(content, box, block, used, &cy);
			if (box->type == BOX_BLOCK && layout_contain_height(
					box))
				layout_break_whole(content, box, block, cy -
						box->padding[TOP], &cy);
			columns_reach(content, cy + box->height +
					box->padding[BOTTOM] +
					box->border[BOTTOM].width);
		}
		cy += box->height + box->padding[BOTTOM] +
				box->border[BOTTOM].width;
		cx -= box->x;
		y = box->y + box->padding[TOP] + box->height +
				box->padding[BOTTOM] +
				box->border[BOTTOM].width;

	advance_to_next_box:
		if (!box->next) {
			/* No more siblings:
			 * up to first ancestor with a sibling. */

			do {
				if (box == margin_collapse) {
					/* Current margin collapsed though to
					 * this box.  Unset margin_collapse. */
					margin_collapse = NULL;
				}

				/* Apply bottom margin */
				layout_bottom_margin(box, &max_pos_margin,
						&max_neg_margin);

				box = box->parent;
				if (box == block)
					break;

				/* The margin stays in a box with a bottom
				 * edge or a height. */
				if (box->type == BOX_BLOCK &&
						(box->border[BOTTOM].width ||
						box->padding[BOTTOM] ||
						box->height != AUTO)) {
					if (box->height == AUTO) {
						y += max_pos_margin -
								max_neg_margin;
						cy += max_pos_margin -
								max_neg_margin;
					}
					margin_collapse = NULL;
					in_margin = false;
					max_pos_margin = max_neg_margin = 0;
				} else if (box->type == BOX_BLOCK &&
						box->flags & MAKE_HEIGHT) {
					margin_collapse = NULL;
				}

				if (box->height == AUTO && y ==
						box->padding[TOP] &&
						box->list_marker != NULL) {
					y += layout_empty_item(content, box);
					cy += y - box->padding[TOP];
				}
				layout_ratio_grow(box, y - box->padding[TOP]);
				if (box->height == AUTO) {
					box->height = layout_contain_size(
							&content->unit_len_ctx,
							box, false, y -
							box->padding[TOP]);
					cy += box->height -
							(y - box->padding[TOP]);
					y = box->height + box->padding[TOP];

					if (box->type == BOX_BLOCK)
						layout_block_add_scrollbar(box,
								BOTTOM);
				} else
					cy += box->height -
							(y - box->padding[TOP]);

				/* Apply any min-height and max-height to
				 * boxes in normal flow */
				if (box->style &&
					css_computed_position(box->style) !=
						CSS_POSITION_ABSOLUTE &&
						layout_apply_minmax_height(
							&content->unit_len_ctx,
							box, NULL)) {
					/* Height altered */
					/* Set current cy */
					cy += box->height -
							(y - box->padding[TOP]);
					if (in_margin == false || (box->flags &
							MAKE_HEIGHT) != 0) {
						in_margin = false;
						margin_collapse = NULL;
						max_pos_margin = 0;
						max_neg_margin = 0;
					}
				}

				cy += box->padding[BOTTOM] +
						box->border[BOTTOM].width;
				if (strip)
					layout_break_kept(content, box, block,
							cy, &cy);
				cx -= box->x;
				y = box->y + box->padding[TOP] + box->height +
						box->padding[BOTTOM] +
						box->border[BOTTOM].width;

			} while (box->next == NULL);
			if (box == block)
				break;
		}

		/* To next sibling. */

		if (box == margin_collapse) {
			/* Current margin collapsed though to this box.
			 * Unset margin_collapse. */
			margin_collapse = NULL;
		}

		layout_bottom_margin(box, &max_pos_margin,
						&max_neg_margin);

		box = box->next;
		box->y = y;
	}

	/* Account for bottom margin of last contained block */
	cy += max_pos_margin - max_neg_margin;
	block->flow_end = cy;

	/* Increase height to contain any floats inside (CSS 2.1 10.6.7). */
	for (box = block->multicol != NULL && strip == false ? NULL :
			block->float_children; box; box = box->next_float) {
		y = box->y + box->height + box->padding[BOTTOM] +
				box->border[BOTTOM].width + box->margin[BOTTOM];
		if (cy < y)
			cy = y;
	}

	if (strip)
		return columns_end_run(content, cy, NULL);
	layout_clamp_lines(block, &cy);
	block->flow_end = min(block->flow_end, cy);
	used = cy - block->padding[TOP];
	layout_ratio_grow(block, cy - block->padding[TOP]);
	if (block->height == AUTO) {
		block->height = layout_contain_size(&content->unit_len_ctx,
				block, false, cy - block->padding[TOP]);
		if (block->type == BOX_BLOCK && layout_is_in_flow(block) &&
				early == false)
			layout_block_add_scrollbar(block, BOTTOM);
	}

	if (block->style && css_computed_position(block->style) !=
			CSS_POSITION_ABSOLUTE) {
		/* Block is in normal flow */
		layout_apply_minmax_height(&content->unit_len_ctx, block, NULL);
	}
	if (block->style != NULL && block->type != BOX_TABLE_CELL &&
			layout_place_is_root(block))
		layout_place_content(block, used);

	if (block->gadget &&
			(block->gadget->type == GADGET_TEXTAREA ||
			block->gadget->type == GADGET_PASSWORD ||
			block->gadget->type == GADGET_TEXTBOX)) {
		plot_font_style_t fstyle;
		int ta_width = block->padding[LEFT] + block->width +
				block->padding[RIGHT];
		int ta_height = block->padding[TOP] + block->height +
				block->padding[BOTTOM];
		font_plot_style_from_css(&content->unit_len_ctx,
				block->style, &fstyle);
		fstyle.background = NS_TRANSPARENT;
		layout_set_lines(&content->unit_len_ctx, block);
		textarea_set_layout(block->gadget->data.text.ta,
				&fstyle, ta_width, ta_height,
				block->padding[TOP], block->padding[RIGHT],
				block->padding[BOTTOM], block->padding[LEFT]);
	}

	return true;
}

/** Find how far floats move the first line of a list item to the right. */
static int layout_marker_shift(const struct box *item)
{
	const struct box *c = item->children;
	int x = 0;

	for (; c != NULL && c->type == BOX_BLOCK; c = c->children)
		x += c->x;
	if (c == NULL || c->type != BOX_INLINE_CONTAINER ||
			c->start_column == 0)
		return 0;
	return max(x + c->x + (int) c->start_column - item->padding[LEFT], 0);
}

/** Find the size of an outside marker of a list item and place it. */
static void layout_marker(const html_content *content, struct box *item)
{
	struct box *marker = item->list_marker;
	int baseline = layout_first_baseline(content, item);
	plot_font_style_t fstyle;

	if (baseline == INT_MIN)
		baseline = item->padding[TOP] + layout_baseline(
				&content->unit_len_ctx, item->style,
				layout_line_height(&content->unit_len_ctx,
				item->style));
	marker->width = marker->height = 0;
	if (marker->object != NULL) {
		marker->width = html_object_width(&content->unit_len_ctx,
				marker->object);
		marker->height = html_object_height(&content->unit_len_ctx,
				marker->object);
		marker->y = baseline - marker->height;
	} else if (marker->text != NULL) {
		font_plot_style_from_css(&content->unit_len_ctx,
				marker->style, &fstyle);
		content->font_func->width(&fstyle, marker->text,
				marker->length, &marker->width);
		marker->height = layout_line_height(&content->unit_len_ctx,
				marker->style);
		marker->y = baseline - layout_baseline(&content->unit_len_ctx,
				marker->style, marker->height);
	}
	if (css_computed_direction(item->style) == CSS_DIRECTION_RTL)
		marker->x = item->padding[LEFT] + item->width +
				item->padding[RIGHT] +
				item->border[RIGHT].width +
				(marker->object != NULL ? 7 : 0);
	else
		marker->x = layout_marker_shift(item) - marker->width -
				item->border[LEFT].width -
				(marker->object != NULL ? 7 : 0);
}

/* exported function documented in html/layout_internal.h */
void
layout_lists(const html_content *content, struct box *box)
{
	struct box *child;

	for (child = box->children; child; child = child->next) {
		layout_settle(child);
		if (child->list_marker)
			layout_marker(content, child);
		if (layout_is_turned(child) == false)
			layout_lists(content, child);
	}
}


/**
 * Compute box offsets for a relatively or absolutely positioned box with
 * respect to a box.
 *
 * \param  unit_len_ctx           Length conversion context
 * \param  box               box to compute offsets for
 * \param  containing_block  box to compute percentages with respect to
 * \param  top               updated to top offset, or AUTO
 * \param  right             updated to right offset, or AUTO
 * \param  bottom            updated to bottom offset, or AUTO
 * \param  left              updated to left offset, or AUTO
 *
 * See CSS 2.1 9.3.2. containing_block must have width and height.
 */
static void
layout_compute_offsets(
		const css_unit_ctx *unit_len_ctx,
		struct box *box,
		struct box *containing_block,
		int *top,
		int *right,
		int *bottom,
		int *left)
{
	uint32_t type;
	css_fixed value = 0;
	css_unit unit = CSS_UNIT_PX;

	int cb_width = containing_block->width == UNKNOWN_WIDTH ||
			containing_block->width == AUTO ?
			0 : containing_block->width;
	int cb_height = containing_block->height == AUTO ?
			0 : containing_block->height;

	/* left */
	type = css_computed_left(box->style, &value, &unit);
	if (type == CSS_LEFT_SET) {
		if (css_unit_has_percent(value, unit)) {
			*left = lh__percent(box->style,
					unit_len_ctx, value, unit,
					cb_width);
		} else {
			*left = FIXTOINT(css_unit_len2device_px(
					box->style, unit_len_ctx,
					value, unit));
		}
	} else {
		*left = AUTO;
	}

	/* right */
	type = css_computed_right(box->style, &value, &unit);
	if (type == CSS_RIGHT_SET) {
		if (css_unit_has_percent(value, unit)) {
			*right = lh__percent(box->style,
					unit_len_ctx, value, unit,
					cb_width);
		} else {
			*right = FIXTOINT(css_unit_len2device_px(
					box->style, unit_len_ctx,
					value, unit));
		}
	} else {
		*right = AUTO;
	}

	/* top */
	type = css_computed_top(box->style, &value, &unit);
	if (type == CSS_TOP_SET) {
		if (css_unit_has_percent(value, unit)) {
			*top = lh__percent(box->style,
					unit_len_ctx, value, unit,
					cb_height);
		} else {
			*top = FIXTOINT(css_unit_len2device_px(
					box->style, unit_len_ctx,
					value, unit));
		}
	} else {
		*top = AUTO;
	}

	/* bottom */
	type = css_computed_bottom(box->style, &value, &unit);
	if (type == CSS_BOTTOM_SET) {
		if (css_unit_has_percent(value, unit)) {
			*bottom = lh__percent(box->style,
					unit_len_ctx, value, unit,
					cb_height);
		} else {
			*bottom = FIXTOINT(css_unit_len2device_px(
					box->style, unit_len_ctx,
					value, unit));
		}
	} else {
		*bottom = AUTO;
	}
}


/**
 * Layout and position an absolutely positioned box.
 *
 * \param  box               absolute box to layout and position
 * \param  containing_block  containing block
 * \param  cx                position of box relative to containing_block
 * \param  cy                position of box relative to containing_block
 * \param  content           memory pool for any new boxes
 * \return  true on success, false on memory exhaustion
 */
static bool
layout_absolute(struct box *box,
		struct box *containing_block,
		int cx, int cy,
		html_content *content)
{
	int static_left, static_top;  /* static position */
	int top, right, bottom, left;
	int width, height, max_width, min_width;
	int *margin = box->margin;
	int *padding = box->padding;
	struct box_border *border = box->border;
	int available_width, given_left, given_right, given_bottom;
	int max_height, min_height;
	int space;
	bool from_end;
	bool across, down, left_given, right_given;
	int used, full_height, safe_x = 0, safe_y = 0;
	bool fits;
	enum layout_place place_x = LAYOUT_PLACE_NORMAL;
	enum layout_place place_y = LAYOUT_PLACE_NORMAL;
	struct box cell;
	struct rect area;
	const struct box *grid = lh__box_is_grid(box->parent) ?
			box->parent : NULL;

	assert(box->type == BOX_BLOCK || box->type == BOX_TABLE ||
			box->type == BOX_INLINE_BLOCK ||
			box->type == BOX_FLEX ||
			box->type == BOX_INLINE_FLEX);

	/* The static position is where the box would be if it was not
	 * absolutely positioned. The x and y are filled in by
	 * layout_block_context(). */
	static_left = cx + box->x;
	static_top = cy + box->y;

	if (lh__box_is_grid(containing_block)) {
		/* The area of the grid stands for the containing block */
		layout_grid_area(containing_block, box, content, &area);
		cell = *containing_block;
		cell.width = area.x1 - area.x0;
		cell.height = area.y1 - area.y0;
		cell.type = BOX_BLOCK;
		memset(cell.padding, 0, sizeof(cell.padding));
		cx -= area.x0;
		cy -= area.y0;
		static_left -= area.x0;
		static_top -= area.y0;
		if (grid == containing_block) {
			static_left = static_top = 0;
			grid = &cell;
		}
		containing_block = &cell;
	}

	if (containing_block->type == BOX_BLOCK ||
			containing_block->type == BOX_INLINE_BLOCK ||
			containing_block->type == BOX_FLEX ||
			containing_block->type == BOX_INLINE_FLEX ||
			containing_block->type == BOX_TABLE_CELL) {
		/* Block level container => temporarily increase containing
		 * block dimensions to include padding (we restore this
		 * again at the end) */
		containing_block->width += containing_block->padding[LEFT] +
				containing_block->padding[RIGHT] -
				layout_bar(containing_block, RIGHT);
		containing_block->height += containing_block->padding[TOP] +
				containing_block->padding[BOTTOM] -
				layout_bar(containing_block, BOTTOM);
	}

	available_width = containing_block->width;
	full_height = containing_block->height;

	layout_compute_offsets(&content->unit_len_ctx, box, containing_block,
			&top, &right, &bottom, &left);

	/* Pass containing block into layout_find_dimensions via the float
	 * containing block box member. This is unused for absolutely positioned
	 * boxes because a box can't be floated and absolutely positioned. */
	box->float_container = containing_block;
	layout_find_dimensions(&content->unit_len_ctx, available_width, -1,
			box, box->style, &width, &height,
			&max_width, &min_width, &max_height, &min_height,
			margin, padding, border);
	layout_take_bars(box, &width, &height, &max_width, &min_width,
			&max_height, &min_height);
	box->float_container = NULL;
	if (width == AUTO && layout_is_across(box)) {
		layout_turn_set_room(max(0, full_height - (top == AUTO ? 0 :
				top) - (bottom == AUTO ? 0 : bottom)));
		layout_turn_measure(box, content);
		layout_turn_set_room(AUTO);
	}
	fits = layout_fits_height(box);
	if (box->type == BOX_TABLE)
		min_width = max(min_width, box->natural[0]);

	if (css_computed_width_px(box->style, &content->unit_len_ctx, -1,
			&space) == CSS_WIDTH_STRETCH)
		width = max(0, available_width - (left == AUTO ? 0 : left) -
				(right == AUTO ? 0 : right) -
				lh__delta_outer_width(box));
	if (layout_height_stretches(box->style) && height != AUTO)
		height = max(0, height - (top == AUTO ? 0 : top) -
				(bottom == AUTO ? 0 : bottom));

	given_right = right;
	given_left = left;
	left_given = left != AUTO;
	right_given = right != AUTO;
	if (width == AUTO && height == AUTO && !fits && top != AUTO &&
			bottom != AUTO &&
			(left == AUTO || right == AUTO))
		width = layout_ratio_size(box, true, max(0, full_height - top -
				bottom - lh__delta_outer_height(box)));

	if (left_given && right_given)
		place_x = layout_place_self(box, containing_block, true,
				&safe_x);
	if (top != AUTO && bottom != AUTO)
		place_y = layout_place_self(box, containing_block, false,
				&safe_y);
	if (layout_has_picture(box) && (box->flags & IFRAME) == 0 &&
			place_x != LAYOUT_PLACE_STRETCH &&
			place_y != LAYOUT_PLACE_STRETCH &&
			layout_is_across(box) == false)
		layout_get_object_dimensions(&content->unit_len_ctx, box,
				&width, &height, min_width, max_width,
				min_height, max_height);
	if (width == AUTO && left_given && right_given &&
			place_x != LAYOUT_PLACE_STRETCH &&
			(place_x != LAYOUT_PLACE_NORMAL ||
			box->type == BOX_TABLE || (box->gadget == NULL &&
			lh__box_is_replace(box))))
		width = min(max(box->min_width, available_width - left -
				right), box->max_width) -
				lh__delta_outer_width(box);
	if (width == AUTO && left_given && right_given) {
		space = available_width - left - right -
				lh__delta_outer_width(box);
		if (space > max_width && max_width >= 0)
			width = max_width;
		if (max(width, space) < min_width)
			width = min_width;
	}
	if (margin[LEFT] == AUTO || margin[RIGHT] == AUTO)
		place_x = LAYOUT_PLACE_NORMAL;

	/* 10.3.7 */
	NSLOG(layout, DEBUG,
	      "%i + %i + %i + %i + %i + %i + %i + %i + %i = %i",
	      left, margin[LEFT], border[LEFT].width, padding[LEFT], width,
	      padding[RIGHT], border[RIGHT].width, margin[RIGHT], right,
	      containing_block->width);


	across = left == AUTO && right == AUTO;
	down = top == AUTO && bottom == AUTO;

	if (left == AUTO && width == AUTO && right == AUTO) {
		if (margin[LEFT] == AUTO)
			margin[LEFT] = 0;
		if (margin[RIGHT] == AUTO)
			margin[RIGHT] = 0;
		left = static_left;
		if (grid == NULL && !lh__box_is_flex_container(box->parent))
			available_width = (box->flags & FROM_RIGHT) != 0 ?
					left : available_width - left;
		if (box->type == BOX_TABLE)
			available_width = min(available_width,
					containing_block->width);

		width = min(max(box->min_width, available_width),
			box->max_width);
		width -= box->margin[LEFT] + box->border[LEFT].width +
			box->padding[LEFT] + box->padding[RIGHT] +
			box->border[RIGHT].width + box->margin[RIGHT];

		/* Adjust for {min|max}-width */
		if (max_width >= 0 && width > max_width) width = max_width;
		if (width < min_width) width = min_width;

		right = containing_block->width -
			left -
			margin[LEFT] - border[LEFT].width - padding[LEFT] -
			width -
			padding[RIGHT] - border[RIGHT].width - margin[RIGHT];
	} else if (left != AUTO && width != AUTO && right != AUTO) {

		/* Adjust for {min|max}-width */
		if (max_width >= 0 && width > max_width) width = max_width;
		if (min_width >  0 && width < min_width) width = min_width;

		if (margin[LEFT] == AUTO && margin[RIGHT] == AUTO) {
			space = containing_block->width -
					left - border[LEFT].width -
					padding[LEFT] - width - padding[RIGHT] -
					border[RIGHT].width - right;
			if (space < 0) {
				margin[LEFT] = 0;
				margin[RIGHT] = space;
			} else {
				margin[LEFT] = margin[RIGHT] = space / 2;
			}
		} else if (margin[LEFT] == AUTO) {
			margin[LEFT] = containing_block->width -
					left - border[LEFT].width -
					padding[LEFT] - width - padding[RIGHT] -
					border[RIGHT].width - margin[RIGHT] -
					right;
		} else if (margin[RIGHT] == AUTO) {
			margin[RIGHT] = containing_block->width -
					left - margin[LEFT] -
					border[LEFT].width -
					padding[LEFT] - width - padding[RIGHT] -
					border[RIGHT].width - right;
		} else if (css_computed_direction(containing_block->style) ==
				CSS_DIRECTION_RTL) {
			left = containing_block->width -
					margin[LEFT] - border[LEFT].width -
					padding[LEFT] - width - padding[RIGHT] -
					border[RIGHT].width - margin[RIGHT] -
					right;
		} else {
			right = containing_block->width -
					left - margin[LEFT] -
					border[LEFT].width -
					padding[LEFT] - width - padding[RIGHT] -
					border[RIGHT].width - margin[RIGHT];
		}
	} else {
		if (margin[LEFT] == AUTO)
			margin[LEFT] = 0;
		if (margin[RIGHT] == AUTO)
			margin[RIGHT] = 0;

		if (left == AUTO && width == AUTO && right != AUTO) {
			available_width -= right;

			width = min(max(box->min_width, available_width),
				box->max_width);
			width -= box->margin[LEFT] + box->border[LEFT].width +
				box->padding[LEFT] + box->padding[RIGHT] +
				box->border[RIGHT].width + box->margin[RIGHT];

			/* Adjust for {min|max}-width */
			if (max_width >= 0 && width > max_width)
				width = max_width;
			if (width < min_width)
				width = min_width;

			left = containing_block->width -
					margin[LEFT] - border[LEFT].width -
					padding[LEFT] - width - padding[RIGHT] -
					border[RIGHT].width - margin[RIGHT] -
					right;
		} else if (left == AUTO && width != AUTO && right == AUTO) {

			/* Adjust for {min|max}-width */
			if (max_width >= 0 && width > max_width)
				width = max_width;
			if (min_width >  0 && width < min_width)
				width = min_width;

			left = static_left;
			right = containing_block->width -
					left - margin[LEFT] -
					border[LEFT].width -
					padding[LEFT] - width - padding[RIGHT] -
					border[RIGHT].width - margin[RIGHT];
		} else if (left != AUTO && width == AUTO && right == AUTO) {
			available_width -= left;

			width = min(max(box->min_width, available_width),
				box->max_width);
			width -= box->margin[LEFT] + box->border[LEFT].width +
				box->padding[LEFT] + box->padding[RIGHT] +
				box->border[RIGHT].width + box->margin[RIGHT];

			/* Adjust for {min|max}-width */
			if (max_width >= 0 && width > max_width)
				width = max_width;
			if (width < min_width)
				width = min_width;

			right = containing_block->width -
					left - margin[LEFT] -
					border[LEFT].width -
					padding[LEFT] - width - padding[RIGHT] -
					border[RIGHT].width - margin[RIGHT];
		} else if (left == AUTO && width != AUTO && right != AUTO) {

			/* Adjust for {min|max}-width */
			if (max_width >= 0 && width > max_width)
				width = max_width;
			if (width < min_width)
				width = min_width;

			left = containing_block->width -
					margin[LEFT] - border[LEFT].width -
					padding[LEFT] - width - padding[RIGHT] -
					border[RIGHT].width - margin[RIGHT] -
					right;
		} else if (left != AUTO && width == AUTO && right != AUTO) {
			width = containing_block->width -
					left - margin[LEFT] -
					border[LEFT].width -
					padding[LEFT] - padding[RIGHT] -
					border[RIGHT].width - margin[RIGHT] -
					right;

			/* Adjust for {min|max}-width */
			if (max_width >= 0 && width > max_width)
				width = max_width;
			if (width < min_width)
				width = min_width;

		} else if (left != AUTO && width != AUTO && right == AUTO) {

			/* Adjust for {min|max}-width */
			if (max_width >= 0 && width > max_width)
				width = max_width;
			if (width < min_width)
				width = min_width;

			right = containing_block->width -
					left - margin[LEFT] -
					border[LEFT].width -
					padding[LEFT] - width - padding[RIGHT] -
					border[RIGHT].width - margin[RIGHT];
		}
	}

	NSLOG(layout, DEBUG,
	      "%i + %i + %i + %i + %i + %i + %i + %i + %i = %i",
	      left, margin[LEFT], border[LEFT].width, padding[LEFT], width,
	      padding[RIGHT], border[RIGHT].width, margin[RIGHT], right,
	      containing_block->width);

	if (place_x > LAYOUT_PLACE_STRETCH)
		left = layout_place_between(place_x, safe_x, given_left,
				given_right, width + lh__delta_outer_width(box),
				containing_block->width, layout_starts_last(
				containing_block->style, true));
	used = margin[LEFT] + border[LEFT].width + padding[LEFT] + width +
			padding[RIGHT] + border[RIGHT].width + margin[RIGHT];
	from_end = (box->flags & FROM_RIGHT) != 0 && (grid == NULL ||
			content->has_vertical);
	if (across && from_end)
		left -= used;
	if (grid != NULL && across) {
		used = layout_grid_static(grid, box, !layout_is_across(grid),
				grid->width - used);
		left += from_end ? -used : used;
	}
	box->x = left + margin[LEFT] + border[LEFT].width - cx;
	if (containing_block->type == BOX_BLOCK ||
			containing_block->type == BOX_INLINE_BLOCK ||
			containing_block->type == BOX_FLEX ||
			containing_block->type == BOX_INLINE_FLEX ||
			containing_block->type == BOX_TABLE_CELL) {
		/* Block-level ancestor => reset container's width */
		containing_block->width -= containing_block->padding[LEFT] +
				containing_block->padding[RIGHT] -
				layout_bar(containing_block, RIGHT);
	} else {
		/** \todo inline ancestors */
	}
	box->width = width;
	box->height = height;
	box->flags &= ~SIZE_KNOWN;
	if (layout_is_across(box))
		layout_turn_set_room(max(0, full_height - (top == AUTO ? 0 :
				top) - (bottom == AUTO ? 0 : bottom)));
	if (top == AUTO || bottom == AUTO || (left_given && right_given))
		layout_ratio_height(box);
	height = box->height;
	if (height == AUTO && top != AUTO && bottom != AUTO &&
			box->type != BOX_TABLE && fits == false &&
			place_y <= LAYOUT_PLACE_STRETCH) {
		box->height = full_height - top - bottom -
				lh__delta_outer_height(box);
		if (box->height < 0)
			box->height = 0;
		layout_apply_minmax_height(&content->unit_len_ctx, box,
				containing_block);
		box->flags |= SIZE_KNOWN;
	}

	if (box->type == BOX_BLOCK || box->type == BOX_INLINE_BLOCK ||
			box->object || box->flags & IFRAME) {
		if (!layout_content(box, 0, -1, content))
			return false;
	} else if (box->type == BOX_TABLE) {
		/* layout_table also expects the containing block to be
		 * stored in the float_container field */
		box->float_container = containing_block;
		box->flags |= WIDTH_KNOWN;
		if (!layout_content(box, containing_block->width, -1, content))
			return false;
		box->float_container = NULL;
	} else if (box->type == BOX_FLEX || box->type == BOX_INLINE_FLEX) {
		/* layout_table also expects the containing block to be
		 * stored in the float_container field */
		box->float_container = containing_block;
		if (!layout_content(box, width, -1, content))
			return false;
		box->float_container = NULL;
	}

	layout_turn_set_room(AUTO);
	used = box->height;
	if (box->height != AUTO && layout_apply_minmax_height(
			&content->unit_len_ctx, box, containing_block) &&
			layout_is_across(box) == false &&
			box->type != BOX_FLEX && box->type != BOX_TABLE &&
			layout_place_is_root(box))
		layout_place_content(box, used);
	if ((box->flags & RATIO_HEIGHT) != 0 || (height == AUTO &&
			(place_y > LAYOUT_PLACE_STRETCH || top == AUTO ||
			bottom == AUTO || box->height != full_height - top -
			bottom - lh__delta_outer_height(box))))
		height = box->height;
	if (margin[TOP] == AUTO || margin[BOTTOM] == AUTO)
		place_y = LAYOUT_PLACE_NORMAL;
	given_bottom = bottom;

	/* 10.6.4 */
	NSLOG(layout, DEBUG,
	      "%i + %i + %i + %i + %i + %i + %i + %i + %i = %i",
	      top, margin[TOP], border[TOP].width, padding[TOP], height,
	      padding[BOTTOM], border[BOTTOM].width, margin[BOTTOM], bottom,
	      containing_block->height);

	if (top == AUTO && height == AUTO && bottom == AUTO) {
		top = static_top;
		height = box->height;
		if (margin[TOP] == AUTO)
			margin[TOP] = 0;
		if (margin[BOTTOM] == AUTO)
			margin[BOTTOM] = 0;
		bottom = containing_block->height -
				top - margin[TOP] - border[TOP].width -
				padding[TOP] - height - padding[BOTTOM] -
				border[BOTTOM].width - margin[BOTTOM];
	} else if (top != AUTO && height != AUTO && bottom != AUTO) {
		if (margin[TOP] == AUTO && margin[BOTTOM] == AUTO) {
			space = containing_block->height -
					top - border[TOP].width - padding[TOP] -
					height - padding[BOTTOM] -
					border[BOTTOM].width - bottom;
			margin[TOP] = margin[BOTTOM] = space / 2;
		} else if (margin[TOP] == AUTO) {
			margin[TOP] = containing_block->height -
					top - border[TOP].width - padding[TOP] -
					height - padding[BOTTOM] -
					border[BOTTOM].width - margin[BOTTOM] -
					bottom;
		} else if (margin[BOTTOM] == AUTO) {
			margin[BOTTOM] = containing_block->height -
					top - margin[TOP] - border[TOP].width -
					padding[TOP] - height -
					padding[BOTTOM] - border[BOTTOM].width -
					bottom;
		} else {
			bottom = containing_block->height -
					top - margin[TOP] - border[TOP].width -
					padding[TOP] - height -
					padding[BOTTOM] - border[BOTTOM].width -
					margin[BOTTOM];
		}
	} else {
		if (margin[TOP] == AUTO)
			margin[TOP] = 0;
		if (margin[BOTTOM] == AUTO)
			margin[BOTTOM] = 0;
		if (top == AUTO && height == AUTO && bottom != AUTO) {
			height = box->height;
			top = containing_block->height -
					margin[TOP] - border[TOP].width -
					padding[TOP] - height -
					padding[BOTTOM] - border[BOTTOM].width -
					margin[BOTTOM] - bottom;
		} else if (top == AUTO && height != AUTO && bottom == AUTO) {
			top = static_top;
			bottom = containing_block->height -
					top - margin[TOP] - border[TOP].width -
					padding[TOP] - height -
					padding[BOTTOM] - border[BOTTOM].width -
					margin[BOTTOM];
		} else if (top != AUTO && height == AUTO && bottom == AUTO) {
			height = box->height;
			bottom = containing_block->height -
					top - margin[TOP] - border[TOP].width -
					padding[TOP] - height -
					padding[BOTTOM] - border[BOTTOM].width -
					margin[BOTTOM];
		} else if (top == AUTO && height != AUTO && bottom != AUTO) {
			top = containing_block->height -
					margin[TOP] - border[TOP].width -
					padding[TOP] - height -
					padding[BOTTOM] - border[BOTTOM].width -
					margin[BOTTOM] - bottom;
		} else if (top != AUTO && height == AUTO && bottom != AUTO) {
			height = containing_block->height -
					top - margin[TOP] - border[TOP].width -
					padding[TOP] - padding[BOTTOM] -
					border[BOTTOM].width - margin[BOTTOM] -
					bottom;
		} else if (top != AUTO && height != AUTO && bottom == AUTO) {
			bottom = containing_block->height -
					top - margin[TOP] - border[TOP].width -
					padding[TOP] - height -
					padding[BOTTOM] - border[BOTTOM].width -
					margin[BOTTOM];
		}
	}

	NSLOG(layout, DEBUG,
	      "%i + %i + %i + %i + %i + %i + %i + %i + %i = %i",
	      top, margin[TOP], border[TOP].width, padding[TOP], height,
	      padding[BOTTOM], border[BOTTOM].width, margin[BOTTOM], bottom,
	      containing_block->height);

	if (place_y > LAYOUT_PLACE_STRETCH)
		top = layout_place_between(place_y, safe_y, top, given_bottom,
				height + lh__delta_outer_height(box),
				containing_block->height, layout_starts_last(
				containing_block->style, false));
	used = margin[TOP] + border[TOP].width + padding[TOP] + height +
			padding[BOTTOM] + border[BOTTOM].width + margin[BOTTOM];
	if (down && box->from_bottom)
		top -= used;
	if (grid != NULL && down) {
		used = layout_grid_static(grid, box, layout_is_across(grid),
				grid->height - used);
		top += box->from_bottom ? -used : used;
	}
	box->y = top + margin[TOP] + border[TOP].width - cy;
	box->height = height;
	layout_apply_minmax_height(&content->unit_len_ctx, box,
			containing_block);
	if (containing_block->type == BOX_BLOCK ||
			containing_block->type == BOX_INLINE_BLOCK ||
			containing_block->type == BOX_FLEX ||
			containing_block->type == BOX_INLINE_FLEX ||
			containing_block->type == BOX_TABLE_CELL) {
		/* Block-level ancestor => reset container's height */
		containing_block->height -= containing_block->padding[TOP] +
				containing_block->padding[BOTTOM] -
				layout_bar(containing_block, BOTTOM);
	} else {
		/** \todo Inline ancestors */
	}
	return true;
}


/**
 * Lay out and place an absolute box in the frame of its containing block.
 *
 * The parameters are those of layout_absolute().
 */
static bool layout_absolute_turned(struct box *box, struct box *block, int cx,
		int cy, html_content *content)
{
	struct box *parent = box->parent;
	struct box block_copy, parent_copy;
	int least = box->min_width, most = box->max_width;
	int natural[2] = { box->natural[0], box->natural[1] };
	bool ok, measure;

	if (content->has_vertical == false || (block->mode == 0 &&
			parent->mode == 0))
		return layout_absolute(box, block, cx, cy, content);
	box->x += cx;
	box->y += cy;
	measure = layout_frames_cross(block->mode, parent->mode) &&
			layout_has_picture(box) == false;
	layout_turn_absolute(box, block, block->mode, false);
	layout_turn_copy(&block_copy, block, 0);
	layout_turn_copy(&parent_copy, parent, 0);
	box->parent = block == parent ? &block_copy : &parent_copy;
	if (measure) {
		box->max_width = UNKNOWN_MAX_WIDTH;
		box->flags |= NEED_MIN;
		layout_turn_set_room(block_copy.height == AUTO ? AUTO :
				block_copy.padding[TOP] + block_copy.height +
				block_copy.padding[BOTTOM]);
		if (box->type == BOX_TABLE)
			layout_minmax_table(box, content->font_func, content);
		else
			layout_minmax_block(box, content->font_func, content);
		layout_turn_set_room(AUTO);
	}
	ok = layout_absolute(box, &block_copy, 0, 0, content);
	layout_turn_absolute(box, &block_copy, 0, true);
	box->parent = parent;
	if (measure) {
		box->min_width = least;
		box->max_width = most;
		box->natural[0] = natural[0];
		box->natural[1] = natural[1];
	}
	box->x -= cx;
	box->y -= cy;
	return ok;
}

/** Tell if a box is an inline box that is the containing block of others. */
static bool layout_is_inline_container(const struct box *box)
{
	return box != NULL && box->type == BOX_INLINE &&
			box->inline_end != NULL && box->style != NULL &&
			css_computed_position(box->style) ==
			CSS_POSITION_RELATIVE;
}

/**
 * Find the inline box that is the containing block of an absolute box.
 *
 * \param  box    the absolute box
 * \param  block  the nearest positioned box that is not inline
 * \return the start of the inline box, or NULL if there is none in the block
 */
static struct box *layout_find_inline_block(const struct box *box,
		const struct box *block)
{
	const struct box *b;
	struct box *found;
	dom_node *n = box->node;

	if (n == NULL) {
		for (b = box->prev; b != NULL && n == NULL; b = b->prev) {
			if (b->type == BOX_INLINE_END && b->inline_end != NULL)
				b = b->inline_end;
			else if (b->type == BOX_INLINE)
				n = b->node;
			if (b->parent != box->parent)
				return NULL;
		}
	} else {
		n = dom_script_shown_parent(n);
	}
	for (; n != NULL; n = dom_script_shown_parent(n)) {
		found = box_for_node(n);
		if (layout_is_inline_container(found))
			return found;
		if (found == block || (found != NULL && found->style != NULL &&
				found->type != BOX_INLINE &&
				css_computed_position(found->style) !=
				CSS_POSITION_STATIC))
			return NULL;
	}
	return NULL;
}

/**
 * Give an absolute box its place from its containing block if it is not in the
 * columns that its parent is in.
 *
 * \param box    absolute box
 * \param block  its containing block, or a box that stands for the window
 * \param cx     place of the parent in the containing block, updated
 * \param cy     the same from the top
 */
static void layout_hold(struct box *box, struct box *block, int *cx, int *cy)
{
	struct box *b, *top = box;
	bool columns = false;
	int x, y, block_x, block_y;

	box->holder = NULL;
	for (b = box->parent; b != NULL; b = b->parent) {
		top = b;
		columns = columns || b->multicol != NULL;
		if (b == block)
			break;
	}
	if (columns == false)
		return;
	box_coords(box, &x, &y);
	box_coords(top, &block_x, &block_y);
	box->x = x - block_x;
	box->y = y - block_y;
	box->holder = top;
	*cx = top == block ? 0 : top->x;
	*cy = top == block ? 0 : top->y;
}

/**
 * Layout and position an absolute box in its containing block, which can be
 * an inline box inside the given block.
 */
static bool layout_absolute_in(struct box *box, struct box *block,
		int cx, int cy, html_content *content)
{
	struct box *start = layout_find_inline_block(box, block), *end;
	struct box area;
	int x, y, block_x, block_y, end_x, end_y, part[4];

	if (start == NULL) {
		layout_hold(box, block, &cx, &cy);
		return layout_absolute_turned(box, block, cx, cy, content);
	}
	end = start->inline_end;
	box_coords(block, &block_x, &block_y);
	box_coords(start, &x, &y);
	box_coords(end, &end_x, &end_y);
	memset(&area, 0, sizeof(area));
	area.type = BOX_INLINE;
	area.style = start->style;
	area.width = end_x + end->width + end->padding[RIGHT] - x;
	area.height = end_y + start->padding[TOP] + end->height +
			start->padding[BOTTOM] - y;
	area.mode = start->mode;
	if (start->mode != 0) {
		box_inline_bounds(start, part);
		x += part[0] + start->border[LEFT].width;
		y += part[1] + start->border[TOP].width;
		area.width = part[2] - start->border[LEFT].width -
				start->border[RIGHT].width;
		area.height = part[3] - start->border[TOP].width -
				start->border[BOTTOM].width;
	}
	return layout_absolute_turned(box, &area, cx - (x - block_x),
			cy - (y - block_y), content);
}

/**
 * Recursively layout and position absolutely positioned boxes.
 *
 * \param  box               tree of boxes to layout
 * \param  containing_block  current containing block
 * \param  cx                position of box relative to containing_block
 * \param  cy                position of box relative to containing_block
 * \param  content           memory pool for any new boxes
 * \return  true on success, false on memory exhaustion
 */
static bool
layout_position_absolute(struct box *box,
			 struct box *containing_block,
			 int cx, int cy,
			 html_content *content)
{
	struct box *c;

	if (layout_is_final(box, content))
		return true;
	for (c = box->children; c; c = c->next) {
		if (c->style != NULL && css_computed_position(c->style) ==
				CSS_POSITION_FIXED)
			continue;
		if ((c->type == BOX_BLOCK || c->type == BOX_TABLE ||
				c->type == BOX_INLINE_BLOCK ||
				c->type == BOX_FLEX ||
				c->type == BOX_INLINE_FLEX) &&
				(css_computed_position(c->style) ==
						CSS_POSITION_ABSOLUTE ||
				 css_computed_position(c->style) ==
						CSS_POSITION_FIXED)) {
			if (!layout_absolute_in(c, containing_block,
					cx, cy, content))
				return false;
			if (!layout_position_absolute(c, c, 0, 0, content))
				return false;
		} else if (c->style && (css_computed_position(c->style) !=
				CSS_POSITION_STATIC ||
				html_box_holds_all(c))) {
			if (!layout_position_absolute(c, c, 0, 0, content))
				return false;
		} else {
			int px, py;
			if (c->style && (css_computed_float(c->style) ==
						CSS_FLOAT_LEFT ||
					css_computed_float(c->style) ==
						CSS_FLOAT_RIGHT)) {
				/* Float x/y coords are relative to nearest
				 * ansestor with float_children, rather than
				 * relative to parent. Need to get x/y relative
				 * to parent */
				struct box *p;
				px = c->x;
				py = c->y;
				for (p = box->parent; p && !p->float_children;
						p = p->parent) {
					px -= p->x;
					py -= p->y;
				}
			} else {
				/* Not a float, so box x/y coords are relative
				 * to parent */
				px = c->x;
				py = c->y;
			}
			if (!layout_position_absolute(c, containing_block,
					cx + px, cy + py, content))
				return false;
		}
	}

	return true;
}


/**
 * Get the height that percentages of a relative offset refer to.
 *
 * \param  unit_len_ctx  Length conversion context
 * \param  box           The containing block
 * \return the height, or AUTO if it depends on the content
 */
static int layout_offset_height(const css_unit_ctx *unit_len_ctx,
		const struct box *box)
{
	css_fixed value = 0;
	css_unit unit = CSS_UNIT_PX;
	int height;

	while (box->parent != NULL && (box->style == NULL ||
			box->type == BOX_INLINE_CONTAINER ||
			box->type == BOX_INLINE))
		box = box->parent;
	if (box->style == NULL || box->parent == NULL)
		return box->height;
	if (css_computed_position(box->style) == CSS_POSITION_ABSOLUTE ||
			css_computed_position(box->style) ==
			CSS_POSITION_FIXED || lh__box_is_flex_item(box) ||
			(box->flags & RATIO_HEIGHT) != 0)
		return box->height;
	if (css_computed_height(box->style, &value, &unit) != CSS_HEIGHT_SET)
		return AUTO;
	if (css_unit_has_percent(value, unit) == false)
		return box->type == BOX_TABLE_ROW_GROUP ||
				box->type == BOX_TABLE_ROW ?
				FIXTOINT(css_unit_len2device_px(box->style,
				unit_len_ctx, value, unit)) : box->height;
	height = layout_offset_height(unit_len_ctx, box->parent);
	return height == AUTO ? AUTO : lh__percent(box->style,
			unit_len_ctx, value, unit,
			height);
}

/**
 * Compute a box's relative offset as per CSS 2.1 9.4.3
 *
 * \param  unit_len_ctx  Length conversion context
 * \param  box	Box to compute relative offsets for.
 * \param  x	Receives relative offset in x.
 * \param  y	Receives relative offset in y.
 */
static void layout_compute_relative_offset(
		const css_unit_ctx *unit_len_ctx,
		struct box *box,
		int *x,
		int *y)
{
	int left, right, top, bottom, height;
	struct box *containing_block;
	css_fixed value = 0;
	css_unit unit = CSS_UNIT_PX;

	assert(box && box->parent && box->style &&
			css_computed_position(box->style) ==
			CSS_POSITION_RELATIVE);

	if (box->float_container &&
			(css_computed_float(box->style) == CSS_FLOAT_LEFT ||
			css_computed_float(box->style) == CSS_FLOAT_RIGHT)) {
		containing_block = box->float_container;
	} else {
		containing_block = box->parent;
	}

	layout_compute_offsets(unit_len_ctx, box, containing_block,
			&top, &right, &bottom, &left);
	if (css_computed_top(box->style, &value, &unit) == CSS_TOP_SET &&
			css_unit_has_percent(value, unit)) {
		height = layout_offset_height(unit_len_ctx, containing_block);
		top = height == AUTO ? AUTO : lh__percent(box->style,
				unit_len_ctx, value, unit,
				height);
	}
	if (css_computed_bottom(box->style, &value, &unit) ==
			CSS_BOTTOM_SET && css_unit_has_percent(value, unit)) {
		height = layout_offset_height(unit_len_ctx, containing_block);
		bottom = height == AUTO ? AUTO :
				lh__percent(box->style,
						unit_len_ctx, value, unit,
						height);
	}

	if (left == AUTO && right == AUTO)
		left = right = 0;
	else if (left == AUTO)
		/* left is auto => computed = -right */
		left = -right;
	else if (right == AUTO)
		/* right is auto => computed = -left */
		right = -left;
	else {
		/* over constrained => examine direction property
		 * of containing block */
		if (containing_block->style && layout_starts_last(
				containing_block->style, true)) {
			/* right wins */
			left = -right;
		} else {
			/* assume LTR in all other cases */
			right = -left;
		}
	}

	assert(left == -right);

	if (top == AUTO && bottom == AUTO) {
		top = bottom = 0;
	} else if (top == AUTO || (bottom != AUTO &&
			containing_block->style != NULL && layout_starts_last(
			containing_block->style, false))) {
		top = -bottom;
	} else {
		/* bottom is AUTO, or neither are AUTO */
		bottom = -top;
	}

	NSLOG(layout, DEBUG,  "left %i, right %i, top %i, bottom %i", left,
	      right, top, bottom);

	*x = left;
	*y = top;
}


/**
 * Adjust positions of relatively positioned boxes.
 *
 * \param  unit_len_ctx  Length conversion context
 * \param  root  box to adjust the position of
 * \param  fp    box which forms the block formatting context for children of
 *		 "root" which are floats
 * \param  fx    x offset due to intervening relatively positioned boxes
 *               between current box, "root", and the block formatting context
 *               box, "fp", for float children of "root"
 * \param  fy    y offset due to intervening relatively positioned boxes
 *               between current box, "root", and the block formatting context
 *               box, "fp", for float children of "root"
 */
static void
layout_position_relative(
		html_content *content,
		struct box *root,
		struct box *fp,
		int fx,
		int fy)
{
	struct box *box; /* for children of "root" */
	struct box *fn;  /* for block formatting context box for children of
			  * "box" */
	struct box *fc;  /* for float children of the block formatting context,
			  * "fp" */
	int x, y;	 /* for the offsets resulting from any relative
			  * positioning on the current block */
	int fnx, fny;    /* for affsets which apply to flat children of "box" */

	/**\todo ensure containing box is large enough after moving boxes */

	assert(root);
	if (layout_is_final(root, content))
		return;

	/* Normal children */
	for (box = root->children; box; box = box->next) {

		if (box->type == BOX_TEXT)
			continue;
		/* layout_fixed() does this for each fixed box */
		if (box->style != NULL && css_computed_position(box->style) ==
				CSS_POSITION_FIXED)
			continue;

		/* If relatively positioned, get offsets */
		if (box->style && css_computed_position(box->style) ==
				CSS_POSITION_RELATIVE)
			layout_compute_relative_offset(
					&content->unit_len_ctx, box, &x, &y);
		else
			x = y = 0;

		/* Adjust float coordinates.
		 * (note float x and y are relative to their block formatting
		 * context box and not their parent) */
		if (box->style && (css_computed_float(box->style) ==
					CSS_FLOAT_LEFT ||
				css_computed_float(box->style) ==
					CSS_FLOAT_RIGHT) &&
				(fx != 0 || fy != 0)) {
			/* box is a float and there is a float offset to
			 * apply */
			for (fc = fp->float_children; fc; fc = fc->next_float) {
				if (box == fc->children) {
					/* Box is floated in the block
					 * formatting context block, fp.
					 * Apply float offsets. */
					box->x += fx;
					box->y += fy;
					fx = fy = 0;
				}
			}
		}

		if (box->float_children) {
			fn = box;
			fnx = fny = 0;
		} else {
			fn = fp;
			fnx = fx + x;
			fny = fy + y;
		}

		/* recurse first */
		layout_position_relative(content, box, fn, fnx, fny);

		if (box->style != NULL)
			html_transform_box(box, &content->unit_len_ctx);

		/* Ignore things we're not interested in. */
		if (!box->style || (box->style &&
				css_computed_position(box->style) !=
				CSS_POSITION_RELATIVE))
			continue;

		box->x += x;
		box->y += y;

		/* Handle INLINEs - their "children" are in fact
		 * the sibling boxes between the INLINE and
		 * INLINE_END boxes */
		if (box->type == BOX_INLINE && box->inline_end) {
			struct box *b;
			for (b = box->next; b && b != box->inline_end;
					b = b->next) {
				b->x += x;
				b->y += y;
			}
		}
	}
}


/** Get how far the letters may stick out above a box with low lines. */
static int layout_text_reach(const css_unit_ctx *unit_len_ctx,
		const css_computed_style *style)
{
	css_fixed font_size = 0;
	css_unit font_unit = CSS_UNIT_PT;

	css_computed_font_size(style, &font_size, &font_unit);
	return FIXTOINT(css_unit_len2device_px(style, unit_len_ctx, font_size,
			font_unit) * 3 / 4);
}

/**
 * Find a box's bounding box relative to itself, i.e. the box's border edge box
 *
 * \param  unit_len_ctx  Length conversion context
 * \param  box      box find bounding box of
 * \param  desc_x0  updated to left of box's bbox
 * \param  desc_y0  updated to top of box's bbox
 * \param  desc_x1  updated to right of box's bbox
 * \param  desc_y1  updated to bottom of box's bbox
 */
static void
layout_get_box_bbox(
		const css_unit_ctx *unit_len_ctx,
		struct box *box,
		int *desc_x0, int *desc_y0,
		int *desc_x1, int *desc_y1)
{
	*desc_x0 = -box->border[LEFT].width;
	*desc_y0 = -box->border[TOP].width;
	*desc_x1 = box->padding[LEFT] + box->width + box->padding[RIGHT] +
			box->border[RIGHT].width;
	*desc_y1 = box->padding[TOP] + box->height + box->padding[BOTTOM] +
			box->border[BOTTOM].width;

	/* To stop the top of text getting clipped when css line-height is
	 * reduced, we increase the top of the descendant bbox. */
	if (box->type == BOX_BLOCK && box->style != NULL &&
			lh__overflow_y(box->style) ==
					CSS_OVERFLOW_VISIBLE &&
			box->object == NULL) {
		int text_height = layout_text_reach(unit_len_ctx, box->style);

		*desc_y0 = (*desc_y0 < -text_height) ? *desc_y0 : -text_height;
	}
}


/** Whether a box can be scrolled in a direction, by scripts at least. */
static bool layout_scrolls(uint8_t overflow)
{
	return overflow != CSS_OVERFLOW_VISIBLE &&
			overflow != CSS_OVERFLOW_CLIP;
}

/** Get the padding box of a box, relative to its place. */
static struct rect layout_padding_area(const struct box *box)
{
	return (struct rect) { 0, 0, box->padding[LEFT] + box->width +
			box->padding[RIGHT], box->padding[TOP] + box->height +
			box->padding[BOTTOM] };
}

/** Make an area reach over another one, unless one has no size at all. */
static void layout_join_area(struct rect *area, const struct rect *more)
{
	if (more->x0 >= more->x1 && more->y0 >= more->y1)
		return;
	if (area->x0 >= area->x1 && area->y0 >= area->y1) {
		*area = *more;
		return;
	}
	area->x0 = min(area->x0, more->x0);
	area->y0 = min(area->y0, more->y0);
	area->x1 = max(area->x1, more->x1);
	area->y1 = max(area->y1, more->y1);
}

/**
 * Find the area of a box with what is seen outside of it.
 *
 * \param  unit_len_ctx  Length conversion context
 * \param  child  the box
 * \param  all    the area that the box and its descendants cover, updated to
 *                what is seen of that around the box
 * \param  own    the area of the box alone
 */
static void layout_seen_area(const css_unit_ctx *unit_len_ctx,
		struct box *child, struct rect *all, const struct rect *own)
{
	const struct rect inner = *all;
	enum css_overflow_e overflow_x = CSS_OVERFLOW_VISIBLE;
	enum css_overflow_e overflow_y = CSS_OVERFLOW_VISIBLE;
	int m[4];

	if ((child->object && content_get_type(child->object) ==
			CONTENT_HTML) || layout_contain_layout(child)) {
		*all = *own;
		return;
	}
	if (child->style == NULL)
		return;
	overflow_x = box_overflow_x(child);
	overflow_y = box_overflow_y(child);
	if (overflow_x != CSS_OVERFLOW_VISIBLE) {
		all->x0 = own->x0;
		all->x1 = own->x1;
	}
	if (overflow_y != CSS_OVERFLOW_VISIBLE) {
		all->y0 = own->y0;
		all->y1 = own->y1;
	}
	if (box_clip_margin(unit_len_ctx, child, m) == false)
		return;
	if (overflow_x == CSS_OVERFLOW_CLIP) {
		all->x0 = min(all->x0, max(-m[LEFT], inner.x0));
		all->x1 = max(all->x1, min(m[RIGHT] + child->padding[LEFT] +
				child->width + child->padding[RIGHT],
				inner.x1));
	}
	if (overflow_y == CSS_OVERFLOW_CLIP) {
		all->y0 = min(all->y0, max(-m[TOP], inner.y0));
		all->y1 = max(all->y1, min(m[BOTTOM] + child->padding[TOP] +
				child->height + child->padding[BOTTOM],
				inner.y1));
	}
}

/** Whether an area in a box that scrolls is before the start of its content,
 * where scrolling never gets. */
static bool layout_is_out_of_reach(const struct box *box,
		const struct rect *area)
{
	enum box_side start[2];

	if (box->style == NULL || (box->parent != NULL &&
			layout_scrolls(box_overflow_x(box)) == false &&
			layout_scrolls(box_overflow_y(box)) == false) ||
			(area->x1 > 0 && area->y1 > 0 && box->mode == 0 &&
			css_computed_direction(box->style) !=
			CSS_DIRECTION_RTL && lh__box_is_flex_container(box) ==
			false))
		return false;
	layout_scroll_starts(box, start);
	return (start[0] == LEFT ? area->x1 <= 0 : area->x0 >=
			box->padding[LEFT] + box->width +
			box->padding[RIGHT]) ||
			(start[1] == TOP ? area->y1 <= 0 : area->y0 >=
			box->padding[TOP] + box->height +
			box->padding[BOTTOM]);
}

/**
 * Apply changes to the descendant_[xy][01] values and the extent of a box due
 * to given child.
 *
 * \param  unit_len_ctx  Length conversion context
 * \param  box      box to update
 * \param  child    a box, which may affect box's descendant bbox
 * \param  off_x    offset to apply to child->x coord to treat as child of box
 * \param  off_y    offset to apply to child->y coord to treat as child of box
 */
static void
layout_update_descendant_bbox(
		const css_unit_ctx *unit_len_ctx,
		struct box *box,
		struct box *child,
		int off_x,
		int off_y)
{
	struct rect own, all = { child->descendant_x0, child->descendant_y0,
			child->descendant_x1, child->descendant_y1 };
	double side[4];

	/* get coordinates of child relative to box */
	int child_x = child->x - off_x;
	int child_y = child->y - off_y;

	layout_get_box_bbox(unit_len_ctx, child, &own.x0, &own.y0, &own.x1,
			&own.y1);
	layout_seen_area(unit_len_ctx, child, &all, &own);
	if (child->transform != NULL) {
		side[0] = all.x0;
		side[1] = all.y0;
		side[2] = all.x1;
		side[3] = all.y1;
		html_space_reach(child, unit_len_ctx, side);
		all.x0 = floor(side[0]);
		all.y0 = floor(side[1]);
		all.x1 = ceil(side[2]);
		all.y1 = ceil(side[3]);
	}

	/* increase box's descendant bbox to contain descendants */
	box->descendant_x0 = min(box->descendant_x0, child_x + all.x0);
	box->descendant_y0 = min(box->descendant_y0, child_y + all.y0);
	box->descendant_x1 = max(box->descendant_x1, child_x + all.x1);
	box->descendant_y1 = max(box->descendant_y1, child_y + all.y1);

	/* the same for what can be scrolled into view */
	own.y0 = -child->border[TOP].width;
	all = own;
	layout_join_area(&all, &child->extent);
	layout_seen_area(unit_len_ctx, child, &all, &own);
	if (child->transform != NULL) {
		side[0] = all.x0;
		side[1] = all.y0;
		side[2] = all.x1;
		side[3] = all.y1;
		html_space_reach(child, unit_len_ctx, side);
		all.x0 = lround(side[0]);
		all.y0 = lround(side[1]);
		all.x1 = lround(side[2]);
		all.y1 = lround(side[3]);
	}
	all.x0 += child_x;
	all.y0 += child_y;
	all.x1 += child_x;
	all.y1 += child_y;
	if (layout_is_out_of_reach(box, &all) == false)
		layout_join_area(&box->extent, &all);
}


/**
 * Get the side where the lines or the blocks of a box end.
 *
 * \param box     box
 * \param lines   get the side where the lines end, not the blocks
 */
static enum box_side layout_end_side(const struct box *box, bool lines)
{
	unsigned char side[4];

	css_writing_mode_sides(css_computed_writing_mode(box->style),
			css_computed_direction(box->style) ==
			CSS_DIRECTION_RTL, side);
	return side[lines ? RIGHT : BOTTOM];
}

/* exported function documented in html/layout.h */
void layout_scroll_starts(const struct box *box, enum box_side start[2])
{
	enum box_side lines, blocks;
	bool row;

	start[0] = LEFT;
	start[1] = TOP;
	if (box->mode == 0 && lh__box_is_flex_container(box) == false &&
			css_computed_direction(box->style) !=
			CSS_DIRECTION_RTL)
		return;
	lines = (layout_end_side(box, true) + 2) % 4;
	blocks = (layout_end_side(box, false) + 2) % 4;
	if (lh__box_is_flex_container(box) && lh__box_is_grid(box) == false) {
		row = lh__flex_main_is_horizontal(box);
		if (lh__flex_direction_reversed(box)) {
			if (row)
				lines = (lines + 2) % 4;
			else
				blocks = (blocks + 2) % 4;
		}
		if (css_computed_flex_wrap(box->style) ==
				CSS_FLEX_WRAP_WRAP_REVERSE) {
			if (row)
				blocks = (blocks + 2) % 4;
			else
				lines = (lines + 2) % 4;
		}
	}
	start[lines == TOP || lines == BOTTOM] = lines;
	start[blocks == TOP || blocks == BOTTOM] = blocks;
}

/** Make a side of the content reach at least the margin of a box in it. */
static void layout_reach_margin(const struct box *c, enum box_side side,
		int margin, int x, int y, int end[4])
{
	switch (side) {
	case TOP:
		end[TOP] = min(end[TOP], y - c->border[TOP].width - margin);
		break;
	case RIGHT:
		end[RIGHT] = max(end[RIGHT], x + c->padding[LEFT] + c->width +
				c->padding[RIGHT] + c->border[RIGHT].width +
				margin);
		break;
	case BOTTOM:
		end[BOTTOM] = max(end[BOTTOM], y + c->padding[TOP] +
				c->height + c->padding[BOTTOM] +
				c->border[BOTTOM].width + margin);
		break;
	case LEFT:
		end[LEFT] = min(end[LEFT], x - c->border[LEFT].width - margin);
		break;
	}
}

/** Find how far a box is moved from its place in the flow. */
static void layout_moved_by(const css_unit_ctx *unit, struct box *box, int *x,
		int *y)
{
	*x = *y = 0;
	if (css_computed_position(box->style) == CSS_POSITION_RELATIVE)
		layout_compute_relative_offset(unit, box, x, y);
	if (box->transform != NULL) {
		*x += box->transform->x;
		*y += box->transform->y;
	}
}

/** Get the margin that the style of a block asks for, before the layout makes
 * it fit the width of the block around it. */
static int layout_asked_margin(const css_unit_ctx *unit, const struct box *box,
		const struct box *c, enum box_side side)
{
	css_fixed value = 0;
	css_unit u = CSS_UNIT_PX;

	if (c->type != BOX_BLOCK && c->type != BOX_FLEX &&
			c->type != BOX_TABLE)
		return lh__non_auto_margin(c, side);
	if (margin_funcs[side](c->style, &value, &u) != CSS_MARGIN_SET)
		return 0;
	return lh__percent(c->style, unit, value, u, side == LEFT ||
			side == RIGHT ? box->width : box->height);
}

/**
 * Find where the lines of a box end, before their boxes are moved by a
 * relative position.
 *
 * \param unit   length conversion context
 * \param lines  inline container
 * \param side   side where its lines end
 * \param end    ends of the content around it, updated
 */
static void layout_reach_lines(const css_unit_ctx *unit, struct box *lines,
		enum box_side side, int end[4])
{
	int moved_x = 0, moved_y = 0, x, y, far[4];
	struct box *c;

	memcpy(far, end, sizeof(far));
	for (c = lines->children; c != NULL; c = c->next) {
		if (lh__box_is_float_box(c) || c->style == NULL ||
				lh__box_is_absolute(c))
			continue;
		x = y = 0;
		if (c->type == BOX_INLINE_END && c->inline_end != NULL &&
				css_computed_position(c->inline_end->style) ==
				CSS_POSITION_RELATIVE) {
			layout_compute_relative_offset(unit, c->inline_end,
					&x, &y);
			moved_x -= x;
			moved_y -= y;
		} else if (c->type != BOX_TEXT && c->type != BOX_INLINE_END) {
			layout_moved_by(unit, c, &x, &y);
			if (c->type == BOX_INLINE && c->inline_end != NULL) {
				moved_x += x;
				moved_y += y;
				x = y = 0;
			}
		}
		if (c->type == BOX_INLINE && c->inline_end != NULL)
			continue;
		if (c->type == BOX_TEXT || c->type == BOX_INLINE_END ||
				c->type == BOX_BR) {
			struct box text = { .width = c->width,
					.height = c->height };

			layout_reach_margin(&text, side, 0, lines->x + c->x -
					moved_x, lines->y + c->y - moved_y,
					far);
		} else {
			layout_reach_margin(c, side, lh__non_auto_margin(c,
					side), lines->x + c->x - moved_x - x,
					lines->y + c->y -
					moved_y - y, far);
		}
	}
	if (abs(far[side] - end[side]) > 1)
		end[side] = far[side];
}

/** Find where the blocks in a box end, with the last margin. */
static void layout_reach_blocks(const struct box *box, enum box_side side,
		int room, const int plain[4], int end[4])
{
	int flow = box->flow_end;

	if (side == LEFT)
		flow = box->padding[LEFT] + box->width + box->padding[RIGHT] -
				flow;
	if (room <= 0 && (side == LEFT ? flow >= plain[side] :
			flow <= plain[side]))
		return;
	end[side] = side == LEFT ? min(end[side], flow) : max(end[side], flow);
}

/**
 * Find where the content of a box ends, with the margins of its children.
 *
 * A child counts where it is without its transform only if there is a margin
 * or a padding after it.
 *
 * \param unit  length conversion context
 * \param box   box that scrolls
 * \param room  its padding, without scroll bars
 * \param end   ends of the content, updated
 */
static void layout_content_ends(const css_unit_ctx *unit, struct box *box,
		const int room[4], int end[4])
{
	const struct grid_tracks *kept = box->tracks;
	bool flows = lh__box_is_flex_container(box) == false &&
			lh__box_is_grid(box) == false;
	enum box_side lines = layout_end_side(box, true);
	enum box_side blocks = layout_end_side(box, false);
	int a, size, x, y, margin, plain[4];
	struct box *c;

	memcpy(plain, end, sizeof(plain));
	for (c = box->children; c != NULL; c = c->next) {
		if (c->type == BOX_INLINE_CONTAINER) {
			layout_reach_lines(unit, c, lines, end);
			layout_reach_margin(c, blocks, 0, c->x, c->y, plain);
			continue;
		}
		if (c->style == NULL || lh__box_is_absolute(c) ||
				c->holder != NULL)
			continue;
		layout_moved_by(unit, c, &x, &y);
		x = c->x - x;
		y = c->y - y;
		if (flows) {
			margin = layout_asked_margin(unit, box, c, lines);
			if (c->transform == NULL || margin > 0 ||
					room[lines] > 0)
				layout_reach_margin(c, lines, margin, x, y,
						end);
			layout_reach_margin(c, blocks, 0, x, y, plain);
			if (c->transform == NULL && room[blocks] <= 0)
				layout_reach_margin(c, blocks, 0, x, y, end);
			continue;
		}
		for (a = 0; a < 4; a++) {
			margin = lh__non_auto_margin(c, a);
			if (c->transform == NULL || margin > 0 || room[a] > 0)
				layout_reach_margin(c, a, margin, x, y, end);
		}
	}
	if (flows)
		layout_reach_blocks(box, blocks, room[blocks], plain, end);
	if (kept == NULL || lh__box_is_grid(box) == false)
		return;
	for (a = 0; a < 2; a++) {
		if (kept->count[a] == 0)
			continue;
		size = roundf(kept->start[a][kept->count[a] - 1] +
				kept->size[a][kept->count[a] - 1]);
		switch (layout_end_side(box, a == 0)) {
		case RIGHT:
			end[RIGHT] = max(end[RIGHT], box->padding[LEFT] +
					size);
			break;
		case BOTTOM:
			end[BOTTOM] = max(end[BOTTOM], box->padding[TOP] +
					size);
			break;
		case LEFT:
			end[LEFT] = min(end[LEFT], box->padding[LEFT] +
					box->width - size);
			break;
		case TOP:
			end[TOP] = min(end[TOP], box->padding[TOP] +
					box->height - size);
			break;
		}
	}
}

/**
 * Extend the reach of a box that scrolls.
 *
 * The padding after the content can be scrolled into view, and so can the
 * margins of the children and the tracks of a grid. The reach becomes the
 * size of the box and what is hidden.
 *
 * \param unit  length conversion context
 * \param box  box with the reach of its children
 */
static void layout_scroll_reach(const css_unit_ctx *unit, struct box *box)
{
	int bar_x = layout_bar(box, RIGHT), bar_y = layout_bar(box, BOTTOM);
	int bar_left = layout_bar(box, LEFT);
	const int room[4] = { box->padding[TOP], box->padding[RIGHT] - bar_x,
			box->padding[BOTTOM] - bar_y, box->padding[LEFT] -
			bar_left };
	int outer_x = box->padding[LEFT] + box->width + box->padding[RIGHT];
	int outer_y = box->padding[TOP] + box->height + box->padding[BOTTOM];
	int end[4] = { outer_y, 0, 0, outer_x };
	struct rect *e = &box->extent;
	enum box_side start[2];

	box->scrolls_back = false;
	layout_scroll_starts(box, start);
	layout_content_ends(unit, box, room, end);
	if (layout_scrolls(box_overflow_x(box))) {
		end[LEFT] = min(end[LEFT] - room[LEFT],
				e->x0 < 0 ? e->x0 : bar_left);
		end[RIGHT] = max(end[RIGHT] + room[RIGHT],
				e->x1);
		e->x0 = start[0] == RIGHT ? min(end[LEFT] - bar_left, 0) : 0;
		e->x1 = outer_x + (start[0] == RIGHT ? 0 :
				max(end[RIGHT] - outer_x + bar_x, 0));
		box->scrolls_back = e->x0 < 0;
		box->descendant_x0 = e->x0 - box->border[LEFT].width;
		box->descendant_x1 = e->x1 + box->border[RIGHT].width;
	}
	if (layout_scrolls(box_overflow_y(box))) {
		end[TOP] = min(end[TOP] - room[TOP], e->y0);
		end[BOTTOM] = max(end[BOTTOM] + room[BOTTOM],
				e->y1);
		e->y0 = start[1] == BOTTOM ? min(end[TOP], 0) : 0;
		e->y1 = outer_y + (start[1] == BOTTOM ? 0 :
				max(end[BOTTOM] - outer_y + bar_y, 0));
		box->scrolls_back = box->scrolls_back || e->y0 < 0;
		box->descendant_y0 = e->y0 - box->border[TOP].width;
		box->descendant_y1 = e->y1 + box->border[BOTTOM].width;
	}
}

/** Move the area of the content of the columns to where they are. */
static void layout_cover_columns(const struct box *box, struct rect *area,
		const struct rect *strip)
{
	struct rect cover;

	if (strip->x0 > strip->x1 || strip->y0 > strip->y1)
		return;
	columns_cover(box->multicol, strip, &cover);
	area->x0 = min(area->x0, cover.x0);
	area->y0 = min(area->y0, cover.y0);
	area->x1 = max(area->x1, cover.x1);
	area->y1 = max(area->y1, cover.y1);
}

/** Find how far the content of a box with columns reaches. */
static void layout_columns_bbox(const css_unit_ctx *unit_len_ctx,
		struct box *box)
{
	const struct box_columns *c = box->multicol;
	struct rect own, strip, extent;
	struct box *b;
	int i;

	layout_get_box_bbox(unit_len_ctx, box, &own.x0, &own.y0, &own.x1,
			&own.y1);
	box->descendant_x0 = box->descendant_y0 = INT_MAX;
	box->descendant_x1 = box->descendant_y1 = INT_MIN;
	box->extent = (struct rect) { 0 };
	for (b = box->children; b != NULL; b = b->next)
		if (lh__box_is_float_box(b) == false && b->holder == NULL &&
				(b->style == NULL || css_computed_position(
				b->style) != CSS_POSITION_FIXED))
			layout_update_descendant_bbox(unit_len_ctx, box, b, 0,
					0);
	for (b = box->float_children; b != NULL; b = b->next_float)
		layout_update_descendant_bbox(unit_len_ctx, box, b, 0, 0);
	strip.x0 = box->descendant_x0;
	strip.y0 = box->descendant_y0;
	strip.x1 = box->descendant_x1;
	strip.y1 = box->descendant_y1;
	layout_cover_columns(box, &own, &strip);
	extent = layout_padding_area(box);
	if (box->extent.x0 < box->extent.x1 || box->extent.y0 <
			box->extent.y1)
		layout_cover_columns(box, &extent, &box->extent);
	box->extent = extent;
	box->descendant_x0 = own.x0;
	box->descendant_y0 = own.y0;
	box->descendant_x1 = own.x1;
	box->descendant_y1 = own.y1;
	for (i = 0; i < c->run_count; i++)
		if (c->runs[i].spanner != NULL)
			layout_update_descendant_bbox(unit_len_ctx, box,
					c->runs[i].spanner, 0, 0);
}

/**
 * Remove the scroll bars of a box whose reach to the left or up changes, and
 * keep how far it is scrolled. They come back when it is painted.
 */
static void layout_drop_bars(html_content *content, struct box *box)
{
	int x = box_scroll_x(box), y = box_scroll_y(box);

	box_handle_scrollbars((struct content *)content, box, false, false);
	box->shift_x = x;
	box->shift_y = y;
	box->scrolls_back = false;
}

/**
 * Recursively calculate the descendant_[xy][01] values for a laid-out box tree
 * and inform iframe browser windows of their size and position.
 *
 * \param  unit_len_ctx  Length conversion context
 * \param  box      tree of boxes to update
 */
static void layout_calculate_descendant_bboxes(
		html_content *content,
		struct box *box)
{
	const css_unit_ctx *unit_len_ctx = &content->unit_len_ctx;
	struct box *child;

	assert(box->width != UNKNOWN_WIDTH);
	assert(box->height != AUTO);
	/* assert((box->width >= 0) && (box->height >= 0)); */

	if (layout_is_final(box, content))
		return;
	if (box->known != NULL)
		layout_get_outer(box, box->known->outer);

	if (box->scrolls_back)
		layout_drop_bars(content, box);

	/* Initialise box's descendant box to border edge box */
	layout_get_box_bbox(unit_len_ctx, box,
			&box->descendant_x0, &box->descendant_y0,
			&box->descendant_x1, &box->descendant_y1);
	box->extent = layout_padding_area(box);
	if (box->style != NULL && layout_scrolls(box_overflow_x(box)))
		box->extent.x1 -= layout_bar(box, RIGHT);
	if (box->style != NULL && layout_scrolls(box_overflow_y(box)))
		box->extent.y1 -= layout_bar(box, BOTTOM);

	/* Extend it to contain HTML contents if box is replaced */
	if (box->object && content_get_type(box->object) == CONTENT_HTML) {
		if (box->descendant_x1 < content_get_width(box->object))
			box->descendant_x1 = content_get_width(box->object);
		if (box->descendant_y1 < content_get_height(box->object))
			box->descendant_y1 = content_get_height(box->object);
		box->extent.x1 = max(box->extent.x1,
				content_get_width(box->object));
		box->extent.y1 = max(box->extent.y1,
				content_get_height(box->object));
	}

	if (box->iframe != NULL) {
		int x, y;
		box_coords(box, &x, &y);

		browser_window_set_position(box->iframe, x, y);
		browser_window_set_dimensions(box->iframe,
				box->width, box->height);
		browser_window_reformat(box->iframe, true,
				box->width, box->height);
	}

	if (box->type == BOX_INLINE || box->type == BOX_TEXT)
		return;

	if (box->type == BOX_INLINE_END) {
		box = box->inline_end;
		for (child = box->next; child;
				child = child->next) {
			if (child->type == BOX_FLOAT_LEFT ||
					child->type == BOX_FLOAT_RIGHT)
				continue;

			layout_update_descendant_bbox(unit_len_ctx, box, child,
					box->x, box->y);

			if (child == box->inline_end)
				break;
		}
		return;
	}

	if (box->flags & REPLACE_DIM)
		/* Box's children aren't displayed if the box is replaced */
		return;

	for (child = box->children; child; child = child->next) {
		if (child->type == BOX_FLOAT_LEFT ||
				child->type == BOX_FLOAT_RIGHT)
			continue;

		layout_calculate_descendant_bboxes(content, child);

		if (child->style != NULL &&
				css_computed_position(child->style) ==
				CSS_POSITION_FIXED)
			continue;

		if (child->holder == NULL)
			layout_update_descendant_bbox(unit_len_ctx, box, child,
					0, 0);
	}

	for (child = box->float_children; child; child = child->next_float) {
		assert(child->type == BOX_FLOAT_LEFT ||
				child->type == BOX_FLOAT_RIGHT);

		layout_calculate_descendant_bboxes(content, child);

		layout_update_descendant_bbox(unit_len_ctx, box, child, 0, 0);
	}

	if (box->multicol != NULL)
		layout_columns_bbox(unit_len_ctx, box);

	if (box->object == NULL && box->gadget == NULL && box->style != NULL &&
			box->type != BOX_TABLE && (box_overflow_x(box) !=
			CSS_OVERFLOW_VISIBLE || box_overflow_y(box) !=
			CSS_OVERFLOW_VISIBLE))
		layout_scroll_reach(unit_len_ctx, box);
	if (box->scrolls_back && (box->scroll_x != NULL ||
			box->scroll_y != NULL)) {
		box->scrolls_back = false;
		layout_drop_bars(content, box);
		box->scrolls_back = true;
	}

	if (box->shift_x != 0 || box->shift_y != 0)
		box_set_scroll(box, box_scroll_x(box), box_scroll_y(box));

	if (box->list_marker) {
		child = box->list_marker;
		layout_calculate_descendant_bboxes(content, child);

		layout_update_descendant_bbox(unit_len_ctx, box, child, 0, 0);
	}
	layout_note_scrollbars(content, box);
}


/**
 * Lay out the boxes with a fixed position below a box.
 *
 * \param view  a box with the size of the window
 */
static void layout_fixed(struct box *box, struct box *view,
		html_content *content)
{
	struct box *c, *root;
	int x, y, root_x, root_y;

	if (layout_is_final(box, content))
		return;
	for (c = box->children; c != NULL; c = c->next) {
		if (c->style != NULL && css_computed_position(c->style) ==
				CSS_POSITION_FIXED && (c->type == BOX_BLOCK ||
				c->type == BOX_TABLE || c->type == BOX_FLEX ||
				c->type == BOX_INLINE_BLOCK ||
				c->type == BOX_INLINE_FLEX)) {
			root = html_transform_above(c);
			box_coords(box, &x, &y);
			if (root != NULL) {
				box_coords(root, &root_x, &root_y);
				x -= root_x;
				y -= root_y;
			}
			layout_hold(c, root != NULL ? root : view, &x, &y);
			layout_absolute_turned(c, root != NULL ? root : view, x, y,
					content);
			layout_position_absolute(c, c, 0, 0, content);
			layout_position_relative(content, c, c,
					0, 0);
			html_transform_box(c, &content->unit_len_ctx);
		}
		layout_fixed(c, view, content);
	}
}

/** Do the layout of a document, with the scroll bars that were noted. */
static bool layout_document_once(html_content *content, int width, int height)
{
	bool ret;
	int view_width = width;
	int view_height = height;
	struct box view = { 0 };
	struct box *doc = content->layout;
	struct layout_turned old;
	const struct gui_layout_table *font_func = content->font_func;

	NSLOG(layout, DEBUG, "Doing layout to %ix%i of %s",
			width, height, nsurl_access(content_get_url(
					&content->base)));

	content->layout_number++;
	if (content->layout_width != width || content->layout_height != height)
		content->layout_epoch++;
	content->layout_width = width;
	content->layout_height = height;
	content->bars_changed = false;
	if (doc->mode != 0) {
		layout_turn(doc, doc->mode, false, &old);
		width = view_height;
		height = view_width;
	}
	layout_minmax_block(doc, font_func, content);

	layout_block_find_dimensions(&content->unit_len_ctx,
			width, height, 0, 0, doc);
	doc->x = doc->margin[LEFT] + doc->border[LEFT].width;
	doc->y = doc->margin[TOP] + doc->border[TOP].width;
	width -= doc->margin[LEFT] + doc->border[LEFT].width +
			doc->padding[LEFT] + doc->padding[RIGHT] +
			doc->border[RIGHT].width + doc->margin[RIGHT];
	if (width < 0) {
		width = 0;
	}
	doc->width = width;

	doc->flags &= ~SIZE_KNOWN;
	if (doc->height != AUTO)
		doc->flags |= SIZE_KNOWN;
	ret = doc->type == BOX_FLEX ? layout_flex(doc, width, content) :
			layout_block_context(doc, height, content);

	/* make <html> and <body> fill available height */
	if (content->quirks == DOM_DOCUMENT_QUIRKS_MODE_FULL && doc->y + doc->padding[TOP] + doc->height + doc->padding[BOTTOM] +
			doc->border[BOTTOM].width + doc->margin[BOTTOM] <
			height) {
		doc->height = height - (doc->y + doc->padding[TOP] +
				doc->padding[BOTTOM] +
				doc->border[BOTTOM].width +
				doc->margin[BOTTOM]);
		if (doc->children)
			doc->children->height = doc->height -
					(doc->children->margin[TOP] +
					 doc->children->border[TOP].width +
					 doc->children->padding[TOP] +
					 doc->children->padding[BOTTOM] +
					 doc->children->border[BOTTOM].width +
					 doc->children->margin[BOTTOM]);
	}

	layout_lists(content, doc);
	view.type = BOX_BLOCK;
	view.width = view_width;
	view.height = view_height;
	view.mode = doc->mode;
	if (doc->mode != 0)
		layout_turn_absolute(doc, &(struct box) { .width =
				view_height, .height = view_width }, 0, true);
	view.style = doc->style;
	if (css_computed_position(doc->style) == CSS_POSITION_STATIC)
		layout_position_absolute(doc, &view, doc->x, doc->y, content);
	else
		layout_position_absolute(doc, doc, 0, 0, content);
	layout_position_relative(content, doc, doc, 0, 0);

	layout_fixed(doc, &view, content);

	layout_calculate_descendant_bboxes(content, doc);

	return ret;
}

/* exported function documented in html/layout.h */
bool layout_document(html_content *content, int width, int height)
{
	html_content *before = layout_turn_start(content);
	bool ok = layout_document_once(content, width, height);
	int i;

	for (i = 0; i < 2 && ok && content->bars_changed; i++) {
		layout_turn_start(content);
		ok = layout_document_once(content, width, height);
	}
	layout_turn_end(before);
	return ok;
}
