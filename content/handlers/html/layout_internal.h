/*
 * Copyright 2003 James Bursa <bursa@users.sourceforge.net>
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
 * HTML layout private interface.
 */

#ifndef NETSURF_HTML_LAYOUT_INTERNAL_H
#define NETSURF_HTML_LAYOUT_INTERNAL_H

#include "html/form_internal.h"

#define AUTO INT_MIN

/** Get the largest height of a box with columns, INT_MAX if there is none. */
int layout_columns_limit(const html_content *content, struct box *box);

/**
 * Lay out a box that goes across the columns of another one.
 *
 * \param box              The box
 * \param block            The box with the columns, with its full width
 * \param viewport_height  Height of the window
 * \param content          Content of the box
 */
bool layout_alone(struct box *box, struct box *block, int viewport_height,
		html_content *content);

/**
 * Layout a block formatting context.
 *
 * \param  block            BLOCK, INLINE_BLOCK, or TABLE_CELL to layout
 * \param  viewport_height  Height of viewport in pixels or -ve if unknown
 * \param  content          Memory pool for any new boxes
 * \return  true on success, false on memory exhaustion
 *
 * This function carries out layout of a block and its children, as described
 * in CSS 2.1 9.4.1.
 */
bool layout_block_context(
		struct box *block,
		int viewport_height,
		html_content *content);

/**
 * Layout a table.
 *
 * \param  table            table to layout
 * \param  available_width  width of containing block
 * \param  content          memory pool for any new boxes
 * \return  true on success, false on memory exhaustion
 */
bool layout_table(
		struct box *table,
		int available_width,
		html_content *content);

/** Most layouts remembered for a box */
#define KNOWN_LAYOUTS 16

/** What the layout of the content of a box depends on. */
#include <stdio.h>

struct layout_key {
	int width;
	int height;
	int available_width;
	int viewport_height;
	int container_height; /**< only used for heights in percent */
	int size_known; /**< the height counts as set by the style */
	int padding[4];
};

/** Size that was found for the content of a box. */
struct known_size {
	struct layout_key key;
	int width;
	int height;
	int margin[4];
	int padding[4];
	struct box_border border[4];
};

/**
 * Layouts that were found for the content of a box.
 *
 * A layout needs the size of some boxes several times, with different limits.
 * Nested boxes would repeat the work at each level. The next layout of the
 * page can use the sizes again too, if the content of the box is contained.
 */
struct known_layouts {
	unsigned int layout; /**< number of the layout that used them last */
	unsigned int epoch; /**< they are wrong if this number is old */
	bool fresh; /**< the content was placed by this layout */
	unsigned char frame; /**< frame of the sizes, see layout_turn.h */
	int count; /**< number of sizes */
	int current; /**< size the content is placed for, or -1 */
	int wanted; /**< size to place the content for, see layout_settle() */
	struct html_content *content; /**< content of the box */
	int outer[6]; /**< last size and padding of the box */
	int room; /**< number of sizes that the list has room for */
	struct known_size *size; /**< list of sizes */
	int oldest;		/**< Layout that is replaced if there are too many */
};

/**
 * Ask for the content of a box to be placed for a known size.
 *
 * It is placed when its places are needed, as many sizes are only measured.
 *
 * \param b       box
 * \param wanted  number of the size
 * \return false if it has to be placed at once
 */
bool layout_place_later(struct box *b, int wanted);

/** Place the content of a box, if that has not been done yet. */
void layout_settle(struct box *b);

/** Find the height of the content of a box from the styles alone, or AUTO. */
int layout_style_height(const css_unit_ctx *unit_ctx, struct box *box);

/** Find the height that the percentages of a box in the flow are for. */
int layout_style_base(const css_unit_ctx *unit_ctx, struct box *box);

/** Whether a box is placed below other blocks, in the flow of its parent. */
bool layout_is_in_flow(const struct box *box);

/** Place the markers of the list items below a box. */
void layout_lists(const html_content *content, struct box *box);

/** Fill in what the layout of the content of a box depends on. */
void layout_get_key(const struct box *b, int available_width,
		int viewport_height, struct layout_key *key);

/**
 * Get the known layouts of a box, without those that are out of date.
 *
 * \return the layouts, or NULL on memory exhaustion
 */
struct known_layouts *layout_get_known(html_content *content, struct box *b);

/** Set the size of a box to a known one. Returns its number, or -1. */
int layout_find_known(struct known_layouts *known, struct box *b,
		const struct layout_key *key);

/** Remember a layout that was just made. Returns its number. */
int layout_add_known(struct known_layouts *known, const struct box *b,
		const struct layout_key *key);

/**
 * Where the rows and columns of a grid are, from its content edge.
 *
 * A flex container has only the items with its baselines.
 */
struct grid_tracks {
	int count[2]; /**< number of columns and of rows */
	int before[2]; /**< tracks before the first line of the style */
	float *start[2];
	float *size[2];
	const struct box *from[2]; /**< items with the first and the last
					baseline, or NULL */
};

/**
 * Find how long the lines of an item that crosses the lines of its grid can be.
 *
 * \param unit    length conversion context
 * \param grid    the grid
 * \param item    the item
 * \param height  height of the grid, or AUTO
 * \return the length, or AUTO if the styles do not limit it
 */
int layout_grid_room(const css_unit_ctx *unit, struct box *grid,
		const struct box *item, int height);

/**
 * Find the height of the area of a grid item from the styles alone.
 *
 * \param unit    length conversion context
 * \param grid    grid container
 * \param item    child of the container
 * \param height  height of the container, or AUTO
 * \return the height, or AUTO if it depends on the content
 */
int layout_grid_fixed_height(const css_unit_ctx *unit, struct box *grid,
		const struct box *item, int height);

/** Whether a child of a box has a height that depends on it. */
bool layout_has_percent(const struct box *b);

/**
 * Calculate minimum and maximum width of a block.
 *
 * \param block      box of type BLOCK, INLINE_BLOCK, or TABLE_CELL
 * \param font_func  font functions
 * \param content    The HTML content being layed out.
 * \post  block->min_width and block->max_width filled in,
 *        0 <= block->min_width <= block->max_width
 */
void layout_minmax_block(struct box *block,
		const struct gui_layout_table *font_func,
		const html_content *content);

/**
 * Find the least and the greatest width of a box again for a known height.
 *
 * \param block    box that has these widths already
 * \param height   height of its content
 * \param content  content of the box
 */
void layout_minmax_again(struct box *block, int height,
		const html_content *content);

/**
 * Find the height of the content of a box from the styles alone.
 *
 * The boxes on the way to a box that has the height are marked, as their
 * smallest and largest widths can depend on it.
 *
 * \param unit_ctx  length conversion context
 * \param box       the box, or NULL
 * \return the height, or AUTO if it depends on the content
 */
int layout_style_height(const css_unit_ctx *unit_ctx, struct box *box);

/** Find the width that min-height and aspect-ratio give a box at least. */
int layout_ratio_least(const css_unit_ctx *unit_ctx, struct box *box);

/** Whether a flex container is a grid. */
bool lh__box_is_grid(const struct box *b);

/**
 * Layout a grid container.
 *
 * \param grid     box to lay out, its width is known
 * \param content  memory pool for any new boxes
 * \return true on success, false on memory exhaustion
 */
bool layout_grid(struct box *grid, html_content *content);

/**
 * Find the least and the greatest width of the content of a grid container.
 *
 * \param grid       box whose children have these widths already
 * \param content    content of the box
 * \param min_width  updated to the least width
 * \param max_width  updated to the greatest width
 */
void layout_grid_minmax(struct box *grid, const html_content *content,
		int *min_width, int *max_width);

/** Write the used values of grid-template-columns and grid-template-rows. */
void layout_grid_dump(FILE *f, struct box *grid, html_content *content);

/**
 * Find the containing block of an absolute child of a grid container.
 *
 * \param grid     grid container that was laid out
 * \param b        child
 * \param content  content of the box
 * \param area     updated to the area, from the padding edge of the grid
 */
void layout_grid_area(struct box *grid, const struct box *b,
		html_content *content, struct rect *area);

/**
 * Find how far an absolute child without offsets is moved by its alignment.
 *
 * \param grid    grid container
 * \param b       child
 * \param across  whether to look at the horizontal direction
 * \param space   free space
 */
float layout_grid_static(const struct box *grid, const struct box *b,
		bool across, int space);

/**
 * Find the size of a flex or grid item, and lay it out if this size is new.
 *
 * The descendants may be left placed for another size. When all sizes are
 * known, layout_item_place puts them right.
 *
 * \param content          content of the box
 * \param b                item to lay out
 * \param available_width  available width for the item in pixels
 * \param wanted           updated to the number of the size
 * \return true on success, false on memory exhaustion
 */
bool layout_item(html_content *content, struct box *b, int available_width,
		int *wanted);

/**
 * Place the descendants of a flex or grid item for its final size.
 *
 * \param content  content of the box
 * \param b        item
 * \param wanted   number of the size, or -1 if there is nothing to do
 * \return true on success, false on memory exhaustion
 */
bool layout_item_place(html_content *content, struct box *b, int wanted);

/**
 * Get the space that a scroll bar takes from the content of a box.
 *
 * \param box    box with a style
 * \param which  RIGHT or BOTTOM
 */
int layout_bar(const struct box *box, int which);

/**
 * Take the place of the scroll bars of a box from its sizes.
 *
 * The scroll bars become a part of the padding.
 *
 * \param box         box with its padding
 * \param width       updated, may be AUTO, like the other sizes
 * \param height      updated
 * \param max_width   updated, negative if there is none
 * \param min_width   updated
 * \param max_height  updated, negative if there is none
 * \param min_height  updated
 */
void layout_take_bars(struct box *box, int *width, int *height, int *max_width,
		int *min_width, int *max_height, int *min_height);

/** Whether a height of a style is that of the container. */
bool layout_height_stretches(const css_computed_style *style);

/** Whether a box holds a picture with a size and a shape of its own. */
bool layout_has_picture(const struct box *box);

/** Find a size from the other one and aspect-ratio. Documented in layout.c. */
int layout_ratio_size(const struct box *box, bool wide, int other);

/** Give a box the height of its aspect-ratio. Documented in layout.c. */
void layout_ratio_height(struct box *box);

/**
 * Bring the limits of a height over to the width, if there is aspect-ratio.
 *
 * \param box    box with borders and paddings
 * \param low    smallest height of the content
 * \param high   largest height of the content, or -1
 * \param least  smallest width, updated
 * \param most   largest width or -1, updated
 */
void layout_ratio_limits(const struct box *box, int low, int high,
		int *least, int *most);

/** Whether a box from aspect-ratio grows with its content. */
bool layout_ratio_grows(const struct box *box, bool wide);

/** Compute the size of a picture. Documented in layout.c. */
void layout_get_object_dimensions(const css_unit_ctx *unit_len_ctx,
		struct box *box, int *width, int *height,
		int min_width, int max_width, int min_height, int max_height);

/**
 * Layout a flex container.
 *
 * \param[in] flex             table to layout
 * \param[in] available_width  width of containing block
 * \param[in] content          memory pool for any new boxes
 * \return  true on success, false on memory exhaustion
 */
bool layout_flex(
		struct box *flex,
		int available_width,
		html_content *content);

typedef uint8_t (*css_len_func)(
		const css_computed_style *style,
		css_fixed *length, css_unit *unit);
typedef uint8_t (*css_border_width_px_func)(
		const css_computed_style *style,
		const css_unit_ctx *unit_ctx,
		int *px_out);
typedef uint8_t (*css_border_style_func)(
		const css_computed_style *style);
typedef uint8_t (*css_border_color_func)(
		const css_computed_style *style,
		css_color *color);

/** Array of per-side access functions for computed style margins. */
extern const css_len_func margin_funcs[4];

/** Array of per-side access functions for computed style paddings. */
extern const css_len_func padding_funcs[4];

/** Array of per-side access functions for border widths in device pixels. */
extern const css_border_width_px_func border_width_px_funcs[4];

/** Array of per-side access functions for computed style border styles. */
extern const css_border_style_func border_style_funcs[4];

/** Array of per-side access functions for computed style border colors. */
extern const css_border_color_func border_color_funcs[4];

/** Layout helper: Check whether box is a float. */
/** Get the horizontal overflow. Content that is only cut counts as visible,
 * because this does not change the layout. */
static inline enum css_overflow_e lh__overflow_x(
		const css_computed_style *style)
{
	enum css_overflow_e x = css_computed_overflow_x(style);

	return x == CSS_OVERFLOW_CLIP ? CSS_OVERFLOW_VISIBLE : x;
}

/** Get the vertical overflow, like \ref lh__overflow_x. */
static inline enum css_overflow_e lh__overflow_y(
		const css_computed_style *style)
{
	enum css_overflow_e y = css_computed_overflow_y(style);

	return y == CSS_OVERFLOW_CLIP ? CSS_OVERFLOW_VISIBLE : y;
}

static inline bool lh__box_is_float_box(const struct box *b)
{
	return b->type == BOX_FLOAT_LEFT ||
	       b->type == BOX_FLOAT_RIGHT;
}

/** Layout helper: Check whether box is a button. */
static inline bool lh__box_is_button(const struct box *b)
{
	return b->gadget != NULL && (b->gadget->type == GADGET_BUTTON ||
			b->gadget->type == GADGET_SUBMIT ||
			b->gadget->type == GADGET_RESET);
}

/** Layout helper: Check whether box is a control as wide as its content. */
static inline bool lh__box_shrinks(const struct box *b)
{
	return lh__box_is_button(b) || (b->gadget != NULL &&
			b->gadget->type == GADGET_SELECT);
}

/** Layout helper: Check whether box takes part in inline flow. */
static inline bool lh__box_is_inline_flow(const struct box *b)
{
	return b->type == BOX_INLINE ||
	       b->type == BOX_INLINE_FLEX ||
	       b->type == BOX_INLINE_BLOCK ||
	       b->type == BOX_TEXT ||
	       b->type == BOX_INLINE_END;
}

/** Layout helper: Check whether box takes part in inline flow. */
static inline bool lh__box_is_flex_container(const struct box *b)
{
	return b->type == BOX_FLEX ||
	       b->type == BOX_INLINE_FLEX;
}

/** Layout helper: Check whether box takes part in inline flow. */
static inline bool lh__box_is_flex_item(const struct box *b)
{
	return (b->parent != NULL) && lh__box_is_flex_container(b->parent);
}

/** Layout helper: Check whether box is inline level. (Includes BR.) */
static inline bool lh__box_is_inline_level(const struct box *b)
{
	return lh__box_is_inline_flow(b) ||
	       b->type == BOX_BR;
}

/** Layout helper: Check whether box is inline level. (Includes BR, floats.) */
static inline bool lh__box_is_inline_content(const struct box *b)
{
	return lh__box_is_float_box(b) ||
	       lh__box_is_inline_level(b);
}

/** Layout helper: Check whether box is an object. */
static inline bool lh__box_is_object(const struct box *b)
{
	return b->object ||
	       (b->flags & (IFRAME | REPLACE_DIM));
}

/**
 * Compute a length or a percentage.
 *
 * \param style         Style that the length is from
 * \param unit_len_ctx  Length conversion context
 * \param value         The length
 * \param unit          Its unit
 * \param base          What 100% is, in pixels
 * \return the length in pixels
 */
static inline int lh__percent(const css_computed_style *style,
		const css_unit_ctx *unit_len_ctx, css_fixed value,
		css_unit unit, int base)
{
	return FIXTOINT(css_unit_len2device_px_of(style, unit_len_ctx, value,
			unit, INTTOFIX(base)));
}

/**
 * Split a length with a percentage in a fixed part and a fraction.
 *
 * \param style         Style that the length is from
 * \param unit_len_ctx  Length conversion context
 * \param value         The length
 * \param unit          Its unit
 * \param fixed         The fixed part is added here
 * \param frac          The fraction is added here
 */
static inline void lh__split_percent(const css_computed_style *style,
		const css_unit_ctx *unit_len_ctx, css_fixed value,
		css_unit unit, int *fixed, float *frac)
{
	css_fixed none = css_unit_len2device_px_of(style, unit_len_ctx, value,
			unit, 0);

	*fixed += FIXTOINT(none);
	*frac += FIXTOFLT(css_unit_len2device_px_of(style, unit_len_ctx, value,
			unit, INTTOFIX(1000)) - none) / 1000;
}

/** Layout helper: Check whether box is replaced. */
static inline bool lh__box_is_replace(const struct box *b)
{
	return b->gadget ||
	       lh__box_is_object(b);
}

static inline bool lh__box_is_absolute(const struct box *b)
{
	return css_computed_position(b->style) == CSS_POSITION_ABSOLUTE ||
	       css_computed_position(b->style) == CSS_POSITION_FIXED;
}

static inline bool lh__flex_main_is_horizontal(const struct box *flex)
{
	const css_computed_style *style = flex->style;

	assert(style != NULL);

	switch (css_computed_flex_direction(style)) {
	default:                        /* Fallthrough. */
	case CSS_FLEX_DIRECTION_ROW:    /* Fallthrough. */
	case CSS_FLEX_DIRECTION_ROW_REVERSE:
		return true;
	case CSS_FLEX_DIRECTION_COLUMN: /* Fallthrough. */
	case CSS_FLEX_DIRECTION_COLUMN_REVERSE:
		return false;
	}
}

static inline bool lh__flex_direction_reversed(const struct box *flex)
{
	switch (css_computed_flex_direction(flex->style)) {
	default:                             /* Fallthrough. */
	case CSS_FLEX_DIRECTION_ROW_REVERSE: /* Fallthrough. */
	case CSS_FLEX_DIRECTION_COLUMN_REVERSE:
		return true;
	case CSS_FLEX_DIRECTION_ROW: /* Fallthrough. */
	case CSS_FLEX_DIRECTION_COLUMN:
		return false;
	}
}

static inline int lh__non_auto_margin(const struct box *b, enum box_side side)
{
	return (b->margin[side] == AUTO) ? 0 : b->margin[side];
}

static inline int lh__delta_outer_height(const struct box *b)
{
	return b->padding[TOP] +
	       b->padding[BOTTOM] +
	       b->border[TOP].width +
	       b->border[BOTTOM].width +
	       lh__non_auto_margin(b, TOP) +
	       lh__non_auto_margin(b, BOTTOM);
}

static inline int lh__delta_outer_width(const struct box *b)
{
	return b->padding[LEFT] +
	       b->padding[RIGHT] +
	       b->border[LEFT].width +
	       b->border[RIGHT].width +
	       lh__non_auto_margin(b, LEFT) +
	       lh__non_auto_margin(b, RIGHT);
}

static inline int lh__delta_outer_main(
		const struct box *flex,
		const struct box *b)
{
	if (lh__flex_main_is_horizontal(flex)) {
		return lh__delta_outer_width(b);
	} else {
		return lh__delta_outer_height(b);
	}
}

static inline int lh__delta_outer_cross(
		const struct box *flex,
		const struct box *b)
{
	if (lh__flex_main_is_horizontal(flex) == false) {
		return lh__delta_outer_width(b);
	} else {
		return lh__delta_outer_height(b);
	}
}

static inline int *lh__box_size_main_ptr(
		bool horizontal,
		struct box *b)
{
	return horizontal ? &b->width : &b->height;
}

static inline int *lh__box_size_cross_ptr(
		bool horizontal,
		struct box *b)
{
	return horizontal ? &b->height : &b->width;
}

static inline int lh__box_size_main(
		bool horizontal,
		const struct box *b)
{
	return horizontal ? b->width : b->height;
}

static inline int lh__box_size_cross(
		bool horizontal,
		const struct box *b)
{
	return horizontal ? b->height : b->width;
}

/** Whether the size of an item across its line is the keyword stretch. */
static inline bool lh__box_stretches_cross(
		bool horizontal,
		const struct box *b)
{
	css_fixed length;
	css_unit unit;

	return horizontal ? css_computed_height(b->style, &length, &unit) ==
			CSS_HEIGHT_STRETCH : css_computed_width(b->style,
			&length, &unit) == CSS_WIDTH_STRETCH;
}

static inline bool lh__box_size_cross_is_auto(
		bool horizontal,
		const struct box *b)
{
	css_fixed length;
	css_unit unit;

	if (horizontal) {
		return css_computed_height(b->style,
				&length, &unit) == CSS_HEIGHT_AUTO ||
				lh__box_stretches_cross(horizontal, b);
	} else {
		return css_computed_width(b->style,
				&length, &unit) == CSS_WIDTH_AUTO ||
				lh__box_stretches_cross(horizontal, b);
	}
}

static inline enum css_align_self_e lh__box_align_self(
		const struct box *flex,
		const struct box *item)
{
	enum css_align_self_e align_self = css_computed_align_self(item->style);

	if (align_self == CSS_ALIGN_SELF_AUTO) {
		align_self = css_computed_align_items(flex->style);
	}

	return align_self;
}

/**
 * Determine width of margin, borders, and padding on one side of a box.
 *
 * \param unit_len_ctx  CSS length conversion context for document
 * \param style    style to measure
 * \param side     side of box to measure
 * \param margin   whether margin width is required
 * \param border   whether border width is required
 * \param padding  whether padding width is required
 * \param fixed    increased by sum of fixed margin, border, and padding
 * \param frac     increased by sum of fractional margin and padding
 */
static inline void calculate_mbp_width(
		const css_unit_ctx *unit_len_ctx,
		const css_computed_style *style,
		unsigned int side,
		bool margin,
		bool border,
		bool padding,
		int *fixed,
		float *frac)
{
	css_fixed value = 0;
	css_unit unit = CSS_UNIT_PX;

	assert(style);

	/* margin */
	if (margin) {
		enum css_margin_e type;

		type = margin_funcs[side](style, &value, &unit);
		if (type == CSS_MARGIN_SET) {
			if (css_unit_has_percent(value, unit)) {
				lh__split_percent(style, unit_len_ctx,
						value, unit, fixed, frac);
			} else {
				*fixed += FIXTOINT(css_unit_len2device_px(
						style, unit_len_ctx,
						value, unit));
			}
		}
	}

	/* border */
	if (border) {
		int width = 0;

		border_width_px_funcs[side](style, unit_len_ctx, &width);
		*fixed += width;
	}

	/* padding */
	if (padding) {
		padding_funcs[side](style, &value, &unit);
		if (css_unit_has_percent(value, unit)) {
			lh__split_percent(style, unit_len_ctx,
						value, unit, fixed, frac);
		} else {
			*fixed += FIXTOINT(css_unit_len2device_px(
					style, unit_len_ctx,
					value, unit));
		}
	}
}

/**
 * Adjust a specified width or height for the box-sizing property.
 *
 * This turns the specified dimension into a content-box dimension.
 *
 * \param  unit_len_ctx          Length conversion context
 * \param  box		    gadget to adjust dimensions of
 * \param  available_width  width of containing block
 * \param  setwidth	    set true if the dimension to be tweaked is a width,
 *				else set false for a height
 * \param  dimension	    current value for given width/height dimension.
 *				updated to new value after consideration of
 *				gadget properties.
 */
static inline void layout_handle_box_sizing(
		const css_unit_ctx *unit_len_ctx,
		const struct box *box,
		int available_width,
		bool setwidth,
		int *dimension)
{
	enum css_box_sizing_e bs;

	assert(box && box->style);

	bs = css_computed_box_sizing(box->style);

	if (bs == CSS_BOX_SIZING_BORDER_BOX) {
		int orig = *dimension;
		int fixed = 0;
		float frac = 0;

		calculate_mbp_width(unit_len_ctx, box->style,
				setwidth ? LEFT : TOP,
				false, true, true, &fixed, &frac);
		calculate_mbp_width(unit_len_ctx, box->style,
				setwidth ? RIGHT : BOTTOM,
				false, true, true, &fixed, &frac);
		orig -= frac * available_width + fixed;
		*dimension = orig > 0 ? orig : 0;
	}
}

/**
 * Find the height that percentages of the height of a box are for.
 *
 * It is not known for a grid item, as the layout of the grid takes care of the
 * area of the item.
 *
 * \param  box              Box to look at
 * \param  container        Containing block, if the box is absolute
 * \param  viewport_height  Height of the window, or -1
 * \return the height, or AUTO if it depends on the content
 */
static inline int layout_height_base(const struct box *box,
		const struct box *container, int viewport_height)
{
	const struct box *block = NULL;
	bool absolute = css_computed_position(box->style) ==
			CSS_POSITION_ABSOLUTE || (container != NULL &&
			css_computed_position(box->style) ==
			CSS_POSITION_FIXED);
	css_fixed value = 0;
	css_unit unit = CSS_UNIT_PX;

	if (absolute && box->parent != NULL) {
		block = container;
	} else if (box->float_container != NULL && box->parent != NULL &&
			(css_computed_float(box->style) == CSS_FLOAT_LEFT ||
			css_computed_float(box->style) == CSS_FLOAT_RIGHT) &&
			(box->parent->type == BOX_FLOAT_LEFT ||
			box->parent->type == BOX_FLOAT_RIGHT)) {
		block = box->parent->parent->parent;
	} else if (box->parent != NULL) {
		block = box->parent->type == BOX_INLINE_CONTAINER ?
				box->parent->parent : box->parent;
	}
	if (block != NULL && lh__box_is_absolute(box) == false &&
			(block->height_free || lh__box_is_grid(block)))
		return AUTO;
	if (block != NULL && block->height != AUTO && (absolute ||
			(block->flags & (SIZE_KNOWN | RATIO_HEIGHT)) != 0))
		return block->height;
	if (block != NULL && block->height != AUTO && block->style != NULL) {
		switch (css_computed_height(block->style, &value, &unit)) {
		case CSS_HEIGHT_SET:
			return block->height;
		case CSS_HEIGHT_STRETCH:
			if (layout_height_base(block, block->float_container,
					viewport_height) != AUTO)
				return block->height;
			break;
		}
	}
	if ((box->parent == NULL || box->parent->parent == NULL) &&
			viewport_height >= 0)
		return viewport_height;
	return AUTO;
}

/** Get the height of the content of a box that fills its container. */
static inline int layout_stretch_height(const css_unit_ctx *unit_len_ctx,
		const struct box *box, int available_width, int base)
{
	int fixed = 0;
	float frac = 0;

	calculate_mbp_width(unit_len_ctx, box->style, TOP, true, true, true,
			&fixed, &frac);
	calculate_mbp_width(unit_len_ctx, box->style, BOTTOM, true, true, true,
			&fixed, &frac);
	return max(base - fixed - (int) (frac * max(available_width, 0)), 0);
}

/** Whether a height keyword asks for the height of the content. */
static inline bool layout_fits_height(const struct box *box)
{
	css_fixed value = 0;
	css_unit unit = CSS_UNIT_PX;
	uint8_t type = css_computed_height(box->style, &value, &unit);

	return type >= CSS_HEIGHT_MIN_CONTENT && type <= CSS_HEIGHT_FIT_CONTENT;
}

/**
 * Get the largest or smallest height of the content of a box.
 *
 * \param  unit_len_ctx     Length conversion context
 * \param  box              Box to look at
 * \param  style            Its style
 * \param  most             Whether to get the largest height
 * \param  available_width  Width of the containing block
 * \param  base             Height that percentages are for, or AUTO
 * \return the height, or -1 if there is no limit
 */
static inline int layout_height_limit(const css_unit_ctx *unit_len_ctx,
		const struct box *box, const css_computed_style *style,
		bool most, int available_width, int base)
{
	css_fixed value = 0;
	css_unit unit = CSS_UNIT_PX;
	int height;
	uint8_t type = most ? css_computed_max_height(style, &value, &unit) :
			ns_computed_min_height(style, &value, &unit);

	if (type == CSS_MAX_HEIGHT_STRETCH && base != AUTO)
		return layout_stretch_height(unit_len_ctx, box,
				available_width, base);
	if (type != CSS_MAX_HEIGHT_SET)
		return -1;
	if (css_unit_has_percent(value, unit)) {
		if (base == AUTO)
			return -1;
		height = lh__percent(style, unit_len_ctx, value, unit, base);
	} else {
		height = FIXTOINT(css_unit_len2device_px(style, unit_len_ctx,
				value, unit));
	}
	if (height > 0)
		layout_handle_box_sizing(unit_len_ctx, box, available_width,
				false, &height);
	return max(height, 0);
}

/** Get the width of the content of a box with a keyword as its width. */
static inline int layout_content_width(const css_unit_ctx *unit_len_ctx,
		const struct box *box, uint8_t type, int available_width)
{
	int least = box->min_width, most = box->max_width, room;
	int fixed = 0;
	float frac = 0;

	calculate_mbp_width(unit_len_ctx, box->style, LEFT, true, true, true,
			&fixed, &frac);
	calculate_mbp_width(unit_len_ctx, box->style, RIGHT, true, true, true,
			&fixed, &frac);
	room = available_width - fixed - (int) (frac * max(available_width,
			0));
	if (layout_has_picture(box) || box->gadget != NULL) {
		least = max(least - max(fixed, 0), 0);
		most = max(most - max(fixed, 0), 0);
	} else {
		least = box->natural[0];
		most = box->natural[1];
	}
	switch (type) {
	case CSS_WIDTH_MIN_CONTENT:
		return least;
	case CSS_WIDTH_MAX_CONTENT:
		return most;
	case CSS_WIDTH_STRETCH:
		return max(room, 0);
	default:
		return min(max(least, room), most);
	}
}

/** Whether the width of a style is not a length. */
static inline bool layout_width_is_free(const css_computed_style *style)
{
	css_fixed value = 0;
	css_unit unit = CSS_UNIT_PX;

	return css_computed_width(style, &value, &unit) != CSS_WIDTH_SET;
}

/**
 * Calculate width, height, and thickness of margins, paddings, and borders.
 *
 * \param  unit_len_ctx     Length conversion context
 * \param  available_width  width of containing block
 * \param  viewport_height  height of viewport in pixels or -ve if unknown
 * \param  box              current box
 * \param  style            style giving width, height, margins, paddings,
 *                          and borders
 * \param  width            updated to width, may be NULL
 * \param  height           updated to height, may be NULL
 * \param  max_width        updated to max-width, may be NULL
 * \param  min_width        updated to min-width, may be NULL
 * \param  max_height       updated to max-height, may be NULL
 * \param  min_height       updated to min-height, may be NULL
 * \param  margin           filled with margins, may be NULL
 * \param  padding          filled with paddings, may be NULL
 * \param  border           filled with border widths, may be NULL
 */
static inline void layout_find_dimensions(
		const css_unit_ctx *unit_len_ctx,
		int available_width,
		int viewport_height,
		const struct box *box,
		const css_computed_style *style,
		int *width,
		int *height,
		int *max_width,
		int *min_width,
		int *max_height,
		int *min_height,
		int margin[4],
		int padding[4],
		struct box_border border[4])
{
	unsigned int i;

	if (width) {
		uint8_t type = css_computed_width_px(style, unit_len_ctx,
				available_width, width);

		if (type == CSS_WIDTH_SET) {
			layout_handle_box_sizing(unit_len_ctx, box,
					available_width, true, width);
		} else if (type == CSS_WIDTH_AUTO ||
				box->max_width == UNKNOWN_MAX_WIDTH) {
			*width = AUTO;
		} else {
			*width = layout_content_width(unit_len_ctx, box, type,
					available_width);
		}
	}

	if (height) {
		enum css_height_e htype;
		css_fixed value = 0;
		css_unit unit = CSS_UNIT_PX;

		htype = css_computed_height(style, &value, &unit);

		if (htype == CSS_HEIGHT_SET) {
			if (css_unit_has_percent(value, unit)) {
				int base = layout_height_base(box,
						box->float_container,
						viewport_height);

				*height = base == AUTO ? AUTO :
						lh__percent(style, unit_len_ctx,
						value, unit, base);
			} else {
				*height = FIXTOINT(css_unit_len2device_px(
						style, unit_len_ctx,
						value, unit));
			}
		} else {
			*height = AUTO;
			if (htype == CSS_HEIGHT_STRETCH)
				*height = layout_height_base(box,
						box->float_container,
						viewport_height);
			if (*height != AUTO)
				*height = layout_stretch_height(unit_len_ctx,
						box, available_width, *height);
		}

		if (*height != AUTO && htype == CSS_HEIGHT_SET) {
			layout_handle_box_sizing(unit_len_ctx, box,
					available_width, false, height);
		}
	}

	if (max_width) {
		enum css_max_width_e type;
		css_fixed value = 0;
		css_unit unit = CSS_UNIT_PX;

		type = css_computed_max_width(style, &value, &unit);

		if (type == CSS_MAX_WIDTH_SET) {
			if (css_unit_has_percent(value, unit)) {
				*max_width = lh__percent(style,
						unit_len_ctx, value, unit,
						available_width);
			} else {
				*max_width = FIXTOINT(css_unit_len2device_px(
						style, unit_len_ctx,
						value, unit));
			}
		} else {
			/* Inadmissible */
			*max_width = -1;
		}

		if (type >= CSS_MAX_WIDTH_MIN_CONTENT &&
				box->max_width != UNKNOWN_MAX_WIDTH) {
			*max_width = layout_content_width(unit_len_ctx, box,
					type, available_width);
		} else if (*max_width != -1) {
			layout_handle_box_sizing(unit_len_ctx, box,
					available_width, true, max_width);
		}
	}

	if (min_width) {
		enum css_min_width_e type;
		css_fixed value = 0;
		css_unit unit = CSS_UNIT_PX;

		type = ns_computed_min_width(style, &value, &unit);

		if (type == CSS_MIN_WIDTH_SET) {
			if (css_unit_has_percent(value, unit)) {
				*min_width = lh__percent(style,
						unit_len_ctx, value, unit,
						available_width);
			} else {
				*min_width = FIXTOINT(css_unit_len2device_px(
						style, unit_len_ctx,
						value, unit));
			}
		} else {
			/* Inadmissible */
			*min_width = 0;
		}

		if (type >= CSS_MIN_WIDTH_MIN_CONTENT &&
				box->max_width != UNKNOWN_MAX_WIDTH) {
			*min_width = layout_content_width(unit_len_ctx, box,
					type, available_width);
		} else if (*min_width != 0) {
			layout_handle_box_sizing(unit_len_ctx, box,
					available_width, true, min_width);
		}
	}

	if (max_height)
		*max_height = layout_height_limit(unit_len_ctx, box, style,
				true, available_width, layout_height_base(box,
				box->float_container, viewport_height));

	if (min_height)
		*min_height = max(0, layout_height_limit(unit_len_ctx, box,
				style, false, available_width,
				layout_height_base(box, box->float_container,
				viewport_height)));

	for (i = 0; i != 4; i++) {
		if (margin) {
			enum css_margin_e type = CSS_MARGIN_AUTO;
			css_fixed value = 0;
			css_unit unit = CSS_UNIT_PX;

			type = margin_funcs[i](style, &value, &unit);

			if (type == CSS_MARGIN_SET) {
				if (css_unit_has_percent(value, unit)) {
					margin[i] = lh__percent(style,
							unit_len_ctx, value, unit,
							available_width);
				} else {
					margin[i] = FIXTOINT(css_unit_len2device_px(
							style, unit_len_ctx,
							value, unit));
				}
			} else {
				margin[i] = AUTO;
			}
		}

		if (padding) {
			css_fixed value = 0;
			css_unit unit = CSS_UNIT_PX;

			padding_funcs[i](style, &value, &unit);

			if (css_unit_has_percent(value, unit)) {
				padding[i] = lh__percent(style,
						unit_len_ctx, value, unit,
						available_width);
			} else {
				padding[i] = FIXTOINT(css_unit_len2device_px(
						style, unit_len_ctx,
						value, unit));
			}
		}

		/* Table cell borders are populated in table.c */
		if (border && box->type != BOX_TABLE_CELL) {
			css_color color = 0;
			int width = 0;

			border_width_px_funcs[i](style, unit_len_ctx, &width);
			border_color_funcs[i](style, &color);

			border[i].style = border_style_funcs[i](style);
			border[i].c = color;
			border[i].width = width;

			/* Special case for border-collapse: make all borders
			 * on table/table-row-group/table-row zero width. */
			if (css_computed_border_collapse(style) ==
					CSS_BORDER_COLLAPSE_COLLAPSE &&
					(box->type == BOX_TABLE ||
					 box->type == BOX_TABLE_ROW_GROUP ||
					 box->type == BOX_TABLE_ROW))
				border[i].width = 0;
		}
	}

	if (css_computed_aspect_ratio(style) != NULL && min_width != NULL &&
			max_width != NULL && min_height != NULL &&
			max_height != NULL && height != NULL &&
			*height == AUTO && layout_width_is_free(style) &&
			(box->parent == NULL ||
			lh__box_is_flex_container(box->parent) == false))
		layout_ratio_limits(box, *min_height, *max_height, min_width,
				max_width);

	if (width != NULL && height != NULL && *width == AUTO &&
			*height != AUTO) {
		i = *height;
		if (max_height != NULL && *max_height >= 0)
			i = min((int) i, *max_height);
		if (min_height != NULL && *min_height > 0)
			i = max((int) i, *min_height);
		*width = layout_ratio_size(box, true, i);
		if (*width != AUTO && box->max_width != UNKNOWN_MAX_WIDTH &&
				layout_ratio_grows(box, true))
			*width = max(*width, layout_content_width(unit_len_ctx,
					box, CSS_WIDTH_MIN_CONTENT,
					available_width));
	}
}

#endif
