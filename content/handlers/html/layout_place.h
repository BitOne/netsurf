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
 */

#ifndef NETSURF_HTML_LAYOUT_PLACE_H
#define NETSURF_HTML_LAYOUT_PLACE_H

#include <stdbool.h>

struct box;

/** Where a box goes on an axis: START is at the left or at the top. */
enum layout_place {
	LAYOUT_PLACE_NORMAL,
	LAYOUT_PLACE_STRETCH,
	LAYOUT_PLACE_START,
	LAYOUT_PLACE_CENTER,
	LAYOUT_PLACE_END
};

/** Whether align-content makes a block hold its margins and floats. */
bool layout_place_is_root(const struct box *box);

/**
 * Whether an item that is too big stays at the start of its place.
 *
 * \param item     the item
 * \param parent   its flex or grid container
 * \param justify  whether to look at justify-self, not at align-self
 */
bool layout_place_is_safe(const struct box *item, const struct box *parent,
		bool justify);

/**
 * Move all that is in a block down, with the floats of its context.
 *
 * \param block  block that starts a formatting context
 * \param y      distance, can be negative
 */
void layout_place_shift(struct box *block, int y);

/**
 * Move the content of a block to where align-content wants it.
 *
 * \param block  block with its final height
 * \param used   height of its content
 */
void layout_place_content(struct box *block, int used);

/**
 * Find where align-self or justify-self puts an absolute box.
 *
 * \param box     the box
 * \param holder  containing block
 * \param wide    whether to look at the horizontal axis
 * \param safety  updated to CSS_ALIGN_SAFE, CSS_ALIGN_UNSAFE or 0
 */
enum layout_place layout_place_self(const struct box *box,
		const struct box *holder, bool wide, int *safety);

/**
 * Find the offset of an absolute box that has both insets on an axis.
 *
 * \param place   where the box goes
 * \param safety  what layout_place_self() found
 * \param before  first inset
 * \param after   last inset
 * \param size    size of the box with its margins
 * \param whole   size of the containing block
 * \return place of the outer edge in the containing block
 */
int layout_place_between(enum layout_place place, int safety, int before,
		int after, int size, int whole, bool last);

#endif
