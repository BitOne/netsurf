/*
 * This file is part of NetSurf, http://www.netsurf-browser.org/
 *
 * NetSurf is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; version 2 of the License.
 */

/**
 * \file
 * Containment of boxes: contain and contain-intrinsic-size.
 */

#ifndef NETSURF_HTML_LAYOUT_CONTAIN_H
#define NETSURF_HTML_LAYOUT_CONTAIN_H

#include <stdbool.h>

#include <libcss/libcss.h>

struct box;

/** Whether the height of a box does not depend on its content. */
bool layout_contain_height(const struct box *box);

/** Whether contain has layout: the box has no baseline, and what sticks out of
 * it can not be scrolled to. */
bool layout_contain_layout(const struct box *box);

/** Whether content-visibility keeps the content of a box from being seen. */
bool layout_contain_hides(const struct box *box);

/** Whether a box has any value of contain but none. */
bool layout_contain_any(const struct box *box);

/** Whether counters and quotes in an element do not change those outside. */
bool layout_contain_style(const css_computed_style *style);

/** Whether contain makes a box hold its margins, floats and positioned boxes. */
bool layout_contain_is_root(const struct box *box);

/**
 * Get the size that a box has instead of the size of its content.
 *
 * \param unit  length conversion context
 * \param box   the box
 * \param wide  whether to get the width
 * \param size  size of the content
 * \return the size to use, that of the content for most boxes
 */
int layout_contain_size(const css_unit_ctx *unit, const struct box *box,
		bool wide, int size);

/** Whether the size of a box does not depend on its content. */
bool layout_contain_has_size(const struct box *box);

#endif
