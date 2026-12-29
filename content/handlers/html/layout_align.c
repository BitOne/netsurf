/*
 * This file is part of NetSurf, http://www.netsurf-browser.org/
 *
 * NetSurf is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; version 2 of the License.
 */

/**
 * \file
 * Vertical position of the boxes of a line.
 */

#include <limits.h>
#include <dom/dom.h>

#include "utils/errors.h"
#include "utils/utils.h"
#include "netsurf/content.h"
#include "netsurf/layout.h"
#include "netsurf/plot_style.h"
#include "netsurf/css.h"
#include "css/utils.h"
#include "desktop/gui_internal.h"

#include "html/private.h"
#include "html/box.h"
#include "html/box_inspect.h"
#include "html/font.h"
#include "html/layout_align.h"
#include "html/layout_baseline.h"
#include "html/layout_turn.h"
#include "html/layout_contain.h"
#include "html/layout_internal.h"
#include "html/layout_turn.h"

/** Font ascent, descent and line height of a style in pixels. */
static void font_measure(const css_unit_ctx *unit_len_ctx,
		const css_computed_style *style, int *ascent, int *descent,
		int *line)
{
	plot_font_style_t fstyle;
	int size;

	if (guit->layout->metrics != NULL) {
		font_plot_style_from_css(unit_len_ctx, style, &fstyle);
		if (guit->layout->metrics(&fstyle, ascent, descent,
				line) == NSERROR_OK)
			return;
	}
	size = FIXTOINT(css_unit_len2device_px(style, unit_len_ctx,
			INTTOFIX(1), CSS_UNIT_EM));
	*ascent = size * 9 / 10;
	*descent = size * 2 / 10;
	*line = size * 12 / 10;
}

/** Whether lines of vertical text are aligned at the middle of the letters. */
static bool is_central(const css_computed_style *style)
{
	uint8_t mode = css_computed_writing_mode(style);
	lwc_string *value = css_computed_text_orientation(style);

	return (mode == CSS_WRITING_MODE_VERTICAL_RL ||
			mode == CSS_WRITING_MODE_VERTICAL_LR) &&
			(value == NULL || lwc_string_data(value)[0] != 's');
}

/** Whether the upper side of the letters looks to the next line. */
static bool is_flipped(void)
{
	return layout_frame == CSS_WRITING_MODE_VERTICAL_LR;
}

/* exported function documented in html/layout_align.h */
int layout_empty_baseline(const css_computed_style *style, int size)
{
	if (layout_frame == 0)
		return size;
	if (is_central(style))
		return is_flipped() ? size - size / 2 : size / 2;
	return is_flipped() ? 0 : size;
}

/** Font ascent and descent of a style in pixels. */
void layout_font_extent(const css_unit_ctx *unit_len_ctx,
		const css_computed_style *style, int *ascent, int *descent)
{
	int line, whole;

	font_measure(unit_len_ctx, style, ascent, descent, &line);
	if (layout_frame == 0)
		return;
	whole = *ascent + *descent;
	if (is_central(style))
		*descent = whole / 2;
	if (is_flipped())
		*descent = whole - *descent;
	*ascent = whole - *descent;
}

/* exported function documented in html/layout_align.h */
int layout_normal_line(const css_unit_ctx *unit_len_ctx,
		const css_computed_style *style)
{
	int ascent, descent, line;

	font_measure(unit_len_ctx, style, &ascent, &descent, &line);
	return line;
}

/* exported function documented in html/layout_align.h */
int layout_baseline(const css_unit_ctx *unit_len_ctx,
		const css_computed_style *style, int height)
{
	int ascent, descent, spare;

	layout_font_extent(unit_len_ctx, style, &ascent, &descent);
	spare = height - ascent - descent;
	spare = spare >= 0 ? spare / 2 : -((1 - spare) / 2);
	return is_flipped() ? height - spare - descent : spare + ascent;
}

/* exported function documented in html/layout_align.h */
void layout_align_start(struct align_state *state, const struct box *block)
{
	state->depth = 1;
	state->open[0].style = block->style;
	state->open[0].shift = 0;
	state->open[0].edge = ALIGN_BASELINE;
}

/**
 * Find how far the baseline of a box lies below the baseline of the line.
 *
 * \param above  distance from the top of the box to its baseline
 * \param below  distance from the baseline to the bottom of the box
 */
static int find_shift(const css_unit_ctx *unit_len_ctx,
		const struct align_state *state, const css_computed_style *style,
		int above, int below, enum align_edge *edge)
{
	const css_computed_style *parent = state->open[state->depth - 1].style;
	int shift = state->open[state->depth - 1].shift;
	int ascent, descent, em, up = is_flipped() ? -1 : 1;
	css_fixed value = 0;
	css_unit unit = CSS_UNIT_PX;

	*edge = state->open[state->depth - 1].edge;
	em = FIXTOINT(css_unit_len2device_px(parent, unit_len_ctx,
			INTTOFIX(1), CSS_UNIT_EM));

	switch (css_computed_vertical_align(style, &value, &unit)) {
	case CSS_VERTICAL_ALIGN_SUPER:
		return shift - up * em / 3;
	case CSS_VERTICAL_ALIGN_SUB:
		return shift + up * em / 5;
	case CSS_VERTICAL_ALIGN_TOP:
		*edge = up > 0 ? ALIGN_TOP : ALIGN_BOTTOM;
		return 0;
	case CSS_VERTICAL_ALIGN_BOTTOM:
		*edge = up > 0 ? ALIGN_BOTTOM : ALIGN_TOP;
		return 0;
	case CSS_VERTICAL_ALIGN_TEXT_TOP:
		layout_font_extent(unit_len_ctx, parent, &ascent, &descent);
		return up > 0 ? shift - ascent + above :
				shift + descent - below;
	case CSS_VERTICAL_ALIGN_TEXT_BOTTOM:
		layout_font_extent(unit_len_ctx, parent, &ascent, &descent);
		return up > 0 ? shift + descent - below :
				shift - ascent + above;
	case CSS_VERTICAL_ALIGN_MIDDLE:
		return shift - up * em / 4 + (above - below) / 2;
	case CSS_VERTICAL_ALIGN_SET:
		if (css_unit_has_percent(value, unit))
			return shift - up * lh__percent(style, unit_len_ctx, value,
					unit, layout_line_height(unit_len_ctx,
					style));
		return shift - up * FIXTOINT(css_unit_len2device_px(style,
				unit_len_ctx, value, unit));
	default:
		return shift;
	}
}

/* exported function documented in html/layout_align.h */
int layout_first_baseline(const struct html_content *content,
		const struct box *box)
{
	return layout_baseline_find(&content->unit_len_ctx, box, false);
}

/** Get the size of a box with its margins. */
static int whole_size(const struct box *box, bool down)
{
	return down ? lh__non_auto_margin(box, TOP) + box->border[TOP].width +
			box->padding[TOP] + box->height +
			box->padding[BOTTOM] + box->border[BOTTOM].width +
			lh__non_auto_margin(box, BOTTOM) :
			lh__non_auto_margin(box, LEFT) +
			box->border[LEFT].width + box->padding[LEFT] +
			box->width + box->padding[RIGHT] +
			box->border[RIGHT].width +
			lh__non_auto_margin(box, RIGHT);
}

/**
 * Find a baseline of an item in the frame of its own lines.
 *
 * \return distance from the edge of the margin where its first line is, or
 *         INT_MIN
 */
static int own_baseline(html_content *content, struct box *box, bool last)
{
	const css_unit_ctx *ctx = &content->unit_len_ctx;
	bool turned = layout_is_turned(box);
	struct layout_turned old;
	int base;

	if (layout_contain_layout(box))
		return INT_MIN;
	if (turned)
		layout_turn(box, box->mode, true, &old);
	base = layout_baseline_find(ctx, box, last);
	if (base != INT_MIN)
		base += lh__non_auto_margin(box, TOP) + box->border[TOP].width;
	if (turned)
		layout_turn_back(box, &old);
	return base;
}

/* exported function documented in html/layout_align.h */
int layout_shared_baseline(html_content *content, const struct box *container,
		struct box *box, bool down, bool last, bool *at_end)
{
	enum box_side start = down ? TOP : LEFT, under;
	unsigned char mode = box->mode;
	bool rtl = css_computed_direction(container->style) ==
			CSS_DIRECTION_RTL;
	bool lines = layout_is_across(box) != down;
	int base = lines ? own_baseline(content, box, last) : INT_MIN;
	int size, edge;

	if (lines == false)
		mode = down ? layout_frame : layout_frame != 0 ? 0 : rtl ?
				CSS_WRITING_MODE_VERTICAL_RL :
				CSS_WRITING_MODE_VERTICAL_LR;
	start = layout_side_of(mode, TOP);
	*at_end = (start == RIGHT || start == BOTTOM) != (down == false && rtl)
			;
	*at_end = *at_end != last;
	if (base != INT_MIN)
		return start == TOP || start == LEFT ? base :
				whole_size(box, down) - base;
	edge = lh__non_auto_margin(box, down ? TOP : LEFT);
	size = whole_size(box, down) - edge - lh__non_auto_margin(box, down ?
			BOTTOM : RIGHT);
	if (is_central(container->style))
		return edge + size - size / 2;
	under = layout_side_of(mode, mode == CSS_WRITING_MODE_VERTICAL_LR ?
			TOP : BOTTOM);
	return under == TOP || under == LEFT ? edge : edge + size;
}

/** Whether the box is a picture, a form control or an inline block. */
static bool is_atomic(const struct box *box)
{
	return box->type == BOX_INLINE_BLOCK || box->type == BOX_INLINE_FLEX ||
			(box->type == BOX_INLINE && lh__box_is_replace(box));
}

/** Whether the box takes no part in the height of the line. */
static bool is_outside(const struct box *box)
{
	return lh__box_is_float_box(box) || (box->type == BOX_INLINE_BLOCK &&
			lh__box_is_absolute(box));
}

/** Measure a box above and below its own baseline. */
static void measure(const css_unit_ctx *unit_len_ctx, const struct box *box,
		int *above, int *below)
{
	int height, base;

	if (is_atomic(box) == false) {
		*above = layout_baseline(unit_len_ctx, box->style, box->height);
		*below = box->height - *above;
		return;
	}
	height = box->margin[TOP] + box->border[TOP].width +
			box->padding[TOP] + box->height + box->padding[BOTTOM] +
			box->border[BOTTOM].width + box->margin[BOTTOM];
	*above = layout_frame == 0 ? height : layout_empty_baseline(
			box->parent->parent->style, height);
	if (box->type != BOX_INLINE && box->object == NULL &&
			layout_contain_layout(box) == false &&
			(box->style == NULL || box->type == BOX_INLINE_FLEX ||
			lh__overflow_y(box->style) ==
			CSS_OVERFLOW_VISIBLE)) {
		base = layout_baseline_find(unit_len_ctx, box,
				box->type != BOX_INLINE_FLEX);
		if (base != INT_MIN)
			*above = box->margin[TOP] + box->border[TOP].width +
					base;
	}
	*below = height - *above;
}

/** Find the top of a box that is aligned like an open inline box. */
static int align_y(const struct align_box *open, int base, int y, int height,
		int above, int below)
{
	if (open->edge == ALIGN_TOP)
		return y;
	if (open->edge == ALIGN_BOTTOM)
		return y + height - above - below;
	return base + open->shift - above;
}

/* exported function documented in html/layout_align.h */
int layout_align_line(const struct html_content *content,
		struct align_state *state, struct box *first,
		const struct box *end, int y, bool strut, int *base)
{
	const css_unit_ctx *ctx = &content->unit_len_ctx;
	struct align_state begin = *state;
	int top = INT_MAX, bottom = INT_MIN, tallest = 0;
	int above, below, height = 0, pass, shift;
	enum align_edge edge;
	struct box *d;

	if (strut) {
		const css_computed_style *style = state->open[0].style;
		int line = layout_line_height(ctx, style);
		above = layout_baseline(ctx, style, line);
		top = -above;
		bottom = line - above;
	}
	for (pass = 0; pass < 2; pass++) {
		*state = begin;
		if (pass == 1) {
			if (top > bottom)
				top = bottom = 0;
			height = max(bottom - top, tallest);
		}
		for (d = first; d != end; d = d->next) {
			if (is_outside(d))
				continue;
			if (d->type == BOX_INLINE_END) {
				if (pass == 1 && state->depth > 1) {
					measure(ctx, d->inline_end, &above,
							&below);
					d->y = align_y(&state->open[
							state->depth - 1],
							y - top, y, height,
							above, below) -
							d->inline_end->
							padding[TOP];
				} else if (pass == 1) {
					d->y = d->inline_end->y;
				}
				if (state->depth > 1)
					state->depth--;
				continue;
			}
			measure(ctx, d, &above, &below);
			if (d->type == BOX_TEXT || d->type == BOX_BR) {
				shift = state->open[state->depth - 1].shift;
				edge = state->open[state->depth - 1].edge;
			} else {
				shift = find_shift(ctx, state, d->style, above,
						below, &edge);
			}
			if (d->type == BOX_INLINE && d->inline_end != NULL &&
					state->depth < ALIGN_DEPTH) {
				state->open[state->depth].style = d->style;
				state->open[state->depth].shift = shift;
				state->open[state->depth].edge = edge;
				state->depth++;
			}
			if (pass == 0) {
				if (edge != ALIGN_BASELINE) {
					tallest = max(tallest, above + below);
				} else if (is_atomic(d) || d->type == BOX_TEXT ||
						d->type == BOX_BR || strut) {
					top = min(top, shift - above);
					bottom = max(bottom, shift + below);
				}
				continue;
			}
			if (edge == ALIGN_TOP)
				d->y = y;
			else if (edge == ALIGN_BOTTOM)
				d->y = y + height - above - below;
			else
				d->y = y + shift - above - top;
			if (is_atomic(d))
				d->y += d->margin[TOP] + d->border[TOP].width;
			else
				d->y -= d->padding[TOP];
		}
	}
	*base = -top;
	return height;
}
