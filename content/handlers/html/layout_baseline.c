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
 * Baselines of boxes, from their first or last line.
 *
 * See CSS Box Alignment Module Level 3, 9.1, and CSS 2.1, 17.5.3.
 */

#include <limits.h>
#include <dom/dom.h>

#include "utils/errors.h"
#include "utils/talloc.h"
#include "utils/utils.h"
#include "netsurf/content.h"
#include "netsurf/plot_style.h"
#include "netsurf/css.h"
#include "css/utils.h"

#include "html/private.h"
#include "html/box.h"
#include "html/box_inspect.h"
#include "html/layout_baseline.h"
#include "html/layout_contain.h"
#include "html/layout_align.h"
#include "html/layout_internal.h"
#include "html/layout_turn.h"

/** Height of the border box of a box. */
static int border_height(const struct box *box)
{
	return box->border[TOP].width + box->padding[TOP] + box->height +
			box->padding[BOTTOM] + box->border[BOTTOM].width;
}

/* exported function documented in html/layout_baseline.h */
void layout_baseline_keep(struct box *box, const struct box *first,
		const struct box *last)
{
	if (box->tracks == NULL)
		box->tracks = talloc_zero(box, struct grid_tracks);
	if (box->tracks == NULL)
		return;
	box->tracks->from[0] = first;
	box->tracks->from[1] = last;
}

/** Find the baseline of a flex or grid container from one of its items. */
static int find_in_items(const css_unit_ctx *unit, const struct box *box,
		bool last)
{
	const struct box *c, *from = box->tracks == NULL ? NULL :
			box->tracks->from[last ? 1 : 0];
	int base;

	for (c = box->children; c != NULL && c != from; c = c->next)
		;
	if (c == NULL)
		return INT_MIN;
	switch (lh__box_align_self(box, c)) {
	case CSS_ALIGN_SELF_BASELINE:
		last = false;
		break;
	case CSS_ALIGN_SELF_LAST_BASELINE:
		last = true;
		break;
	default:
		break;
	}
	base = layout_baseline_find(unit, c, last);
	if (base == INT_MIN)
		base = layout_empty_baseline(box->style, border_height(c)) -
				c->border[TOP].width;
	return c->y + base;
}

/**
 * Find the baseline of a row of a table.
 *
 * \param unit   Length conversion context
 * \param row    Row
 * \param lines  Take only cells that have a line, not the bottom of others
 */
static int find_in_row(const css_unit_ctx *unit, const struct box *row,
		bool lines)
{
	const struct box *c;
	css_fixed value = 0;
	css_unit length = CSS_UNIT_PX;
	int base, lowest = INT_MIN;

	for (c = row->children; c != NULL; c = c->next) {
		if (c->style == NULL || (c->node == NULL &&
				c->children == NULL))
			continue;
		switch (css_computed_vertical_align(c->style, &value,
				&length)) {
		case CSS_VERTICAL_ALIGN_TOP:
		case CSS_VERTICAL_ALIGN_MIDDLE:
		case CSS_VERTICAL_ALIGN_BOTTOM:
			break;
		default:
			base = layout_baseline_find(unit, c, false);
			if (base != INT_MIN)
				return c->y + base;
			break;
		}
		if (lines)
			continue;
		value = 0;
		length = CSS_UNIT_PX;
		css_computed_padding_bottom(c->style, &value, &length);
		base = c->y + c->padding[TOP] + c->height + c->padding[BOTTOM];
		if (css_unit_has_percent(value, length) == false)
			base -= FIXTOINT(css_unit_len2device_px(c->style, unit,
					value, length));
		lowest = max(lowest, base);
	}
	return lowest;
}

/** Find the baseline of a table from its first or last row. */
static int find_in_table(const css_unit_ctx *unit, const struct box *table,
		bool last, bool lines)
{
	const struct box *group, *row;
	int base;

	for (group = last ? table->last : table->children; group != NULL;
			group = last ? group->prev : group->next) {
		if (group->is_caption)
			continue;
		row = last ? group->last : group->children;
		if (row == NULL)
			continue;
		base = find_in_row(unit, row, lines);
		return base == INT_MIN ? INT_MIN : group->y + row->y + base;
	}
	return INT_MIN;
}

/** Whether a box is a table that stands in a line. */
static bool is_inline_table(const struct box *box)
{
	return box->type == BOX_TABLE && box->style != NULL &&
			css_computed_display_static(box->style) ==
			CSS_DISPLAY_INLINE_TABLE;
}

/** Find the baseline of a block from the lines and blocks in it. */
static int find_in_flow(const css_unit_ctx *unit, const struct box *box,
		bool last)
{
	const struct box *c;
	int base;

	for (c = last ? box->last : box->children; c != NULL;
			c = last ? c->prev : c->next) {
		if (c->style != NULL && lh__box_is_absolute(c))
			continue;
		if (c->type == BOX_INLINE_CONTAINER) {
			if (c->height > 0 && c->baseline != INT_MIN)
				return c->y + (last ? c->baseline :
						(int)c->rows);
			continue;
		}
		if (c->type == BOX_TABLE && is_inline_table(c) == false)
			base = find_in_table(unit, c, last, true);
		else
			base = layout_baseline_find(unit, c, last &&
					is_inline_table(c) == false);
		if (base != INT_MIN)
			return c->y + base;
	}
	return INT_MIN;
}

/* exported function documented in html/layout_baseline.h */
int layout_baseline_find(const css_unit_ctx *unit, const struct box *box,
		bool last)
{
	int base, top;

	if (layout_contain_layout(box) || layout_is_across(box))
		return INT_MIN;
	layout_settle((struct box *) box);
	if (lh__box_is_flex_container(box))
		base = find_in_items(unit, box, last);
	else if (box->type == BOX_TABLE)
		base = find_in_table(unit, box, last, false);
	else
		base = find_in_flow(unit, box, last);
	if (base == INT_MIN || box->style == NULL || box->type == BOX_TABLE ||
			lh__overflow_y(box->style) == CSS_OVERFLOW_VISIBLE)
		return base;
	top = -box->border[TOP].width;
	return min(max(base, top), top + border_height(box));
}

/* exported function documented in html/layout_baseline.h */
int layout_baseline_item(const css_unit_ctx *unit, const struct box *item,
		bool last)
{
	int base = layout_baseline_find(unit, item, last);

	return base == INT_MIN ? border_height(item) :
			base + item->border[TOP].width;
}
