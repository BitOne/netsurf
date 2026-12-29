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

#ifndef NETSURF_HTML_LAYOUT_ALIGN_H
#define NETSURF_HTML_LAYOUT_ALIGN_H

#include <stdbool.h>

struct box;
struct html_content;

#define ALIGN_DEPTH 48

/** Edge of the line that a box follows, or none for the baseline. */
enum align_edge { ALIGN_BASELINE, ALIGN_TOP, ALIGN_BOTTOM };

/** An inline element that is open at a place in the text. */
struct align_box {
	const css_computed_style *style;
	int shift;
	enum align_edge edge;
};

/** The inline elements that are open at a place in the text. */
struct align_state {
	int depth;
	struct align_box open[ALIGN_DEPTH];
};

/**
 * Find the height of a line with 'line-height: normal'.
 *
 * \param unit_len_ctx  length conversion context
 * \param style         style of the text
 * \return the height in pixels
 */
int layout_normal_line(const css_unit_ctx *unit_len_ctx,
		const css_computed_style *style);

/**
 * Find how far a font reaches above and below the baseline.
 *
 * \param unit_len_ctx  length conversion context
 * \param style         style with the font
 * \param ascent        updated to the space above the baseline
 * \param descent       updated to the space below the baseline
 */
void layout_font_extent(const css_unit_ctx *unit_len_ctx,
		const css_computed_style *style, int *ascent, int *descent);

/** Distance from the top of a line box of the height to the baseline. */
int layout_baseline(const css_unit_ctx *unit_len_ctx,
		const css_computed_style *style, int height);

/**
 * Find the baseline of the first line in a box.
 *
 * \return distance from the top padding edge, or INT_MIN without a line
 */
int layout_first_baseline(const struct html_content *content,
		const struct box *box);

/**
 * Get the place of the baseline of a box without text.
 *
 * \param style  style of what holds the box
 * \param size   height of the box
 */
int layout_empty_baseline(const css_computed_style *style, int size);

/**
 * Find the baseline of an item along an axis of its container, to align it
 * with those of other items.
 *
 * \param content    content of the box
 * \param container  flex or grid container, whose frame is the current one
 * \param box        item with its size
 * \param down       the axis goes down in the frame, not to the right
 * \param last       use the last line, not the first one
 * \param at_end     set if it shares its baseline with items at the end
 * \return distance from the upper or left margin edge
 */
int layout_shared_baseline(struct html_content *content,
		const struct box *container, struct box *box, bool down,
		bool last, bool *at_end);

/** Start an inline container that belongs to the block. */
void layout_align_start(struct align_state *state, const struct box *block);

/**
 * Set the y position of all boxes from first up to end.
 *
 * \param state   open inline elements, updated for the next line
 * \param y       top of the line
 * \param strut   the line has at least the line height of its block
 * \param base    set to the baseline, from the top of the line
 * \return the height of the line
 */
int layout_align_line(const struct html_content *content,
		struct align_state *state, struct box *first,
		const struct box *end, int y, bool strut, int *base);

/** Line height of a style in pixels. */
int layout_line_height(const css_unit_ctx *unit_len_ctx,
		const css_computed_style *style);

#endif
