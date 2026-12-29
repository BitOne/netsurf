/*
 * This file is part of NetSurf, http://www.netsurf-browser.org/
 *
 * NetSurf is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; version 2 of the License.
 */

/**
 * \file
 * Layout of tables.
 *
 * See CSS Table Module Level 3. The captions of a table are row groups with
 * is_caption set. They are inside the box of the table, above or
 * below its border.
 */

#include <dom/dom.h>
#include <dom/core/script.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "utils/errors.h"
#include "utils/utils.h"
#include "utils/talloc.h"
#include "utils/log.h"
#include "netsurf/content.h"
#include "netsurf/plot_style.h"
#include "netsurf/css.h"
#include "css/utils.h"
#include "netsurf/mouse.h"
#include "desktop/scrollbar.h"

#include "html/private.h"
#include "html/box.h"
#include "html/box_inspect.h"
#include "html/table.h"
#include "html/layout.h"
#include "html/layout_align.h"
#include "html/layout_place.h"
#include "html/layout_table.h"
#include "html/layout_internal.h"
#include "html/layout_turn.h"

/** Largest width of a table whose percentages leave no room */
#define WIDEST 100000

/** A row while its height is looked for. */
struct table_row {
	struct box *box;
	int height;
	int base; /**< baseline of its cells, from the top */
	int below; /**< largest part of a cell below the baseline */
	float percent; /**< height as part of the table, or 0 */
	bool fixed; /**< a style sets its height */
	bool spanned; /**< only cells that span rows start in it */
	bool hidden; /**< visibility: collapse */
	bool absent; /**< made for a group without rows */
};

/** A layout of a table. */
struct table_ctx {
	struct box *table;
	html_content *content;
	const css_unit_ctx *unit;
	struct column *col;
	int columns;
	struct table_row *row;
	int rows;
	int space_x, space_y; /**< border-spacing */
	bool collapse; /**< border-collapse: collapse */
	bool fixed; /**< table-layout: fixed is used */
};

/** Whether a box without a place in a table is for columns. */
static bool is_column_box(const struct box *box)
{
	enum css_display_e display = css_computed_display_static(box->style);

	return display == CSS_DISPLAY_TABLE_COLUMN ||
			display == CSS_DISPLAY_TABLE_COLUMN_GROUP;
}

/** Whether a cell was only made to fill a gap in a row. */
static bool is_gap(const struct box *cell)
{
	return cell->node == NULL && cell->children == NULL;
}

/** Whether a style hides a part of a table. */
static bool is_hidden(const struct box *box)
{
	return box->style != NULL && css_computed_visibility(box->style) ==
			CSS_VISIBILITY_COLLAPSE;
}

/** Get the first row group after a box in a table, without the captions. */
static struct box *skip_captions(struct box *group)
{
	while (group != NULL && group->is_caption)
		group = group->next;
	return group;
}

/** Fill in what the style of the table says about the layout. */
static void read_table(struct table_ctx *ctx, struct box *table,
		const html_content *content)
{
	css_fixed h = 0, v = 0, value = 0;
	css_unit hu = CSS_UNIT_PX, vu = CSS_UNIT_PX, unit = CSS_UNIT_PX;

	memset(ctx, 0, sizeof(*ctx));
	ctx->table = table;
	ctx->content = (html_content *) content;
	ctx->unit = &content->unit_len_ctx;
	ctx->col = table->col;
	ctx->columns = table->start_column;
	ctx->collapse = css_computed_border_collapse(table->style) ==
			CSS_BORDER_COLLAPSE_COLLAPSE;
	ctx->fixed = css_computed_table_layout(table->style) ==
			CSS_TABLE_LAYOUT_FIXED && css_computed_width(
			table->style, &value, &unit) == CSS_WIDTH_SET;
	if (ctx->collapse)
		return;
	css_computed_border_spacing(table->style, &h, &hu, &v, &vu);
	ctx->space_x = FIXTOINT(css_unit_len2device_px(table->style,
			ctx->unit, h, hu));
	ctx->space_y = FIXTOINT(css_unit_len2device_px(table->style,
			ctx->unit, v, vu));
}

/** Get a length in pixels, 0 for a percentage. */
static int plain_length(const struct table_ctx *ctx,
		const css_computed_style *style, css_fixed value,
		css_unit unit)
{
	if (css_unit_has_percent(value, unit))
		return 0;
	return max(FIXTOINT(css_unit_len2device_px(style, ctx->unit, value,
			unit)), 0);
}

/**
 * Get the padding and border of a cell on one axis.
 *
 * \param ctx   layout of the table
 * \param cell  the cell, with its borders
 * \param wide  whether to look at the left and right sides
 */
static int cell_edges(const struct table_ctx *ctx, const struct box *cell,
		bool wide)
{
	int side = wide ? LEFT : TOP, i, size = 0;
	css_fixed value = 0;
	css_unit unit = CSS_UNIT_PX;

	for (i = 0; i < 2; i++, side = wide ? RIGHT : BOTTOM) {
		padding_funcs[side](cell->style, &value, &unit);
		size += plain_length(ctx, cell->style, value, unit) +
				cell->border[side].width;
	}
	return size;
}

/** What a cell or a column wants. */
struct want {
	int min, max;
	float percent;
	bool fixed;
};

/** Find the widths of a cell with its padding and border. */
static struct want measure_cell(const struct table_ctx *ctx, struct box *cell)
{
	struct want want = { 0 };
	const css_computed_style *style = cell->style;
	css_fixed value = 0;
	css_unit unit = CSS_UNIT_PX;
	int fixed = 0, edges, size;
	float part = 0;
	bool inner;

	layout_minmax_block(cell, ctx->content->font_func, ctx->content);
	edges = cell_edges(ctx, cell, true);
	calculate_mbp_width(ctx->unit, style, LEFT, true, true, true,
			&fixed, &part);
	calculate_mbp_width(ctx->unit, style, RIGHT, true, true, true,
			&fixed, &part);
	inner = css_computed_box_sizing(style) != CSS_BOX_SIZING_BORDER_BOX;
	want.min = max(cell->min_width - max(fixed, 0), 0) + edges;
	want.max = max(cell->max_width - max(fixed, 0), 0) + edges;
	if (is_gap(cell))
		return want;

	if (css_computed_width(style, &value, &unit) == CSS_WIDTH_SET) {
		if (css_unit_has_percent(value, unit)) {
			if (unit == CSS_UNIT_PCT)
				want.percent = max(FIXTOFLT(value), 0.f);
		} else {
			size = plain_length(ctx, style, value, unit);
			if (size > 0 || cell->columns == 1) {
				want.max = max(size + (inner ? edges : 0),
						edges);
				want.fixed = true;
			}
		}
	}
	unit = CSS_UNIT_PX;
	if (css_computed_max_width(style, &value, &unit) ==
			CSS_MAX_WIDTH_SET && css_unit_has_percent(value,
			unit) == false) {
		size = max(plain_length(ctx, style, value, unit) +
				(inner ? edges : 0), edges);
		want.min = min(want.min, size);
		want.max = min(want.max, size);
	}
	unit = CSS_UNIT_PX;
	if (ns_computed_min_width(style, &value, &unit) ==
			CSS_MIN_WIDTH_SET && css_unit_has_percent(value,
			unit) == false) {
		size = plain_length(ctx, style, value, unit);
		if (size > 0)
			want.min = max(want.min, size + (inner ? edges : 0));
	}
	want.max = max(want.max, want.min);
	return want;
}

/** Add what a cell wants to a column. */
static void add_want(struct column *col, const struct want *want)
{
	col->min = max(col->min, want->min);
	if (want->fixed)
		col->max = col->fixed ? max(col->max, want->max) : want->max;
	else if (col->fixed == false)
		col->max = max(col->max, want->max);
	col->max = max(col->max, col->min);
	col->fixed = col->fixed || want->fixed;
	col->percent = max(col->percent, want->percent);
}

/** Groups of columns that share the width that is left. */
enum group { GROUP_AUTO, GROUP_FIXED, GROUP_PERCENT, GROUP_EMPTY, GROUP_ALL };

/** Tell how much of the width that is left a column takes. */
static float column_weight(const struct column *col, enum group group)
{
	if (col->merged)
		return 0;
	switch (group) {
	case GROUP_AUTO:
		return col->fixed || col->percent > 0 ? 0 : col->max;
	case GROUP_FIXED:
		return col->fixed && col->percent <= 0 ? col->max : 0;
	case GROUP_PERCENT:
		return col->percent;
	case GROUP_EMPTY:
		return col->fixed == false && col->used;
	default:
		return 1;
	}
}

/**
 * Share a width between columns.
 *
 * \param col     the columns
 * \param count   number of columns
 * \param target  width to share
 * \param span    whether the width is for a cell over these columns
 * \param out     set to the width of each column
 */
static void share_width(const struct column *col, int count, int target,
		bool span, int *out)
{
	static const enum group order[2][5] = {
		{ GROUP_AUTO, GROUP_FIXED, GROUP_PERCENT, GROUP_EMPTY,
			GROUP_ALL },
		{ GROUP_AUTO, GROUP_EMPTY, GROUP_FIXED, GROUP_PERCENT,
			GROUP_ALL }
	};
	enum group group = GROUP_AUTO;
	float sum[4] = { 0, 0, 0, 0 }, size[4], extra = 0, weight = 0, at = 0;
	int i, step, last = 0, turn;

	for (step = 0; step < 4; step++) {
		for (i = 0; i < count; i++) {
			size[1] = max((float) col[i].min,
					col[i].percent * target / 100);
			sum[step] += step > 0 && col[i].percent > 0 ? size[1] :
					step == 3 || (step == 2 &&
					col[i].fixed) ? col[i].max : col[i].min;
		}
		if (sum[step] >= target)
			break;
	}
	if (step == 4) {
		extra = target - sum[3];
		for (turn = 0; turn < 5 && weight <= 0; turn++) {
			group = order[span][turn];
			for (i = 0; i < count; i++)
				weight += column_weight(&col[i], group);
		}
	}
	for (i = 0; i < count; i++) {
		size[0] = col[i].min;
		size[1] = col[i].percent > 0 ? max((float) col[i].min,
				col[i].percent * target / 100) : col[i].min;
		size[2] = col[i].percent <= 0 && col[i].fixed ? col[i].max :
				size[1];
		size[3] = col[i].percent <= 0 ? col[i].max : size[1];
		if (step == 0)
			at += size[0];
		else if (step == 4)
			at += size[3] + (weight > 0 ? extra * column_weight(
					&col[i], group) / weight : 0);
		else
			at += size[step - 1] + (size[step] - size[step - 1]) *
					(target - sum[step - 1]) /
					(sum[step] - sum[step - 1]);
		out[i] = (int) floorf(at + 0.5f) - last;
		last += out[i];
	}
}

/** Share the width of a table with table-layout: fixed. */
static void share_fixed(const struct column *col, int count, int target,
		int *out)
{
	float fixed = 0, percent = 0, whole = 0, left, size, at = 0;
	int i, last = 0, open = 0;

	for (i = 0; i < count; i++) {
		if (col[i].fixed)
			fixed += col[i].max;
		else if (col[i].percent > 0)
			percent += col[i].percent;
		else
			open++;
	}
	whole = percent * target / 100;
	if (whole > target - fixed)
		whole = max(target - fixed, 0.f);
	left = max(target - fixed - whole, 0.f);
	for (i = 0; i < count; i++) {
		if (col[i].fixed)
			size = col[i].max + (open == 0 && fixed > 0 ?
					left * col[i].max / fixed : 0);
		else if (col[i].percent > 0)
			size = (whole + (open == 0 && fixed <= 0 ? left : 0)) *
					col[i].percent / percent;
		else
			size = left / open;
		if (open == 0 && fixed <= 0 && percent <= 0)
			size += left / count;
		at += size;
		out[i] = (int) floorf(at + 0.5f) - last;
		last += out[i];
	}
}

/** Add what a cell over several columns wants to these columns. */
static bool add_span(const struct table_ctx *ctx, const struct box *cell,
		struct want *want)
{
	struct column *col = ctx->col + cell->start_column;
	int count = cell->columns, i, empty = 0, *out;
	float percent = 0, most = 0;

	for (i = 0; i < count; i++) {
		percent += col[i].percent;
		if (i > 0 && col[i].merged == false) {
			want->min -= ctx->space_x;
			want->max -= ctx->space_x;
		}
		if (col[i].percent <= 0) {
			empty++;
			most += col[i].max;
		}
	}
	if (want->percent > percent && empty > 0) {
		percent = want->percent - percent;
		for (i = 0; i < count; i++)
			if (col[i].percent <= 0)
				col[i].percent = most > 0 ? percent *
						col[i].max / most :
						percent / empty;
	}
	out = malloc(count * sizeof(out[0]));
	if (out == NULL)
		return false;
	share_width(col, count, max(want->min, 0), true, out);
	for (i = 0; i < count; i++)
		col[i].min = max(col[i].min, out[i]);
	for (i = 0; i < count; i++)
		col[i].max = max(col[i].max, col[i].min);
	share_width(col, count, max(want->max, 0), true, out);
	for (i = 0; i < count; i++)
		col[i].max = max(col[i].max, out[i]);
	free(out);
	return true;
}

/** Whether a box of a table without a place is a group of columns. */
static bool is_group(const struct box *box)
{
	return css_computed_display_static(box->style) ==
			CSS_DISPLAY_TABLE_COLUMN_GROUP;
}

/** Whether a column element is a child of an element. */
static bool is_child(const struct box *col, const struct box *group)
{
	return dom_script_parent(col->node) == group->node;
}

/**
 * Give the elements for columns their numbers.
 *
 * \param table  the table
 * \param box    its last column element, the list goes backwards
 * \return the number of columns up to and with this element
 */
static int number_columns(const struct box *table, struct box *box)
{
	int count;

	if (box == NULL)
		return 0;
	count = number_columns(table, box->next);
	if (is_column_box(box) == false)
		return count;
	box->start_column = count;
	if (is_group(box) == false && box->next != NULL) {
		struct box *group = box->next;

		while (group != NULL && (is_column_box(group) == false ||
				is_group(group) == false))
			group = group->next;
		if (group != NULL && is_child(box, group)) {
			if (group->rows == 0) {
				group->rows = 1;
				count = group->start_column;
				box->start_column = count;
				group->columns = 0;
			}
			group->columns += box->columns;
		}
	}
	return count + box->columns;
}

/** Read the styles of the column elements of a table. */
static void read_columns(const struct table_ctx *ctx)
{
	const struct box *box;
	unsigned int i;

	for (box = ctx->table->contents; box != NULL; box = box->next) {
		struct want want = { 0 };
		css_fixed value = 0;
		css_unit unit = CSS_UNIT_PX;

		if (is_column_box(box) == false)
			continue;
		if (css_computed_width(box->style, &value, &unit) ==
				CSS_WIDTH_SET) {
			if (css_unit_has_percent(value, unit) == false) {
				want.max = plain_length(ctx, box->style,
						value, unit);
				want.fixed = want.max > 0;
			} else if (unit == CSS_UNIT_PCT) {
				want.percent = max(FIXTOFLT(value), 0.f);
			}
		}
		unit = CSS_UNIT_PX;
		if (ns_computed_min_width(box->style, &value, &unit) ==
				CSS_MIN_WIDTH_SET && ctx->fixed == false)
			want.min = plain_length(ctx, box->style, value, unit);
		want.max = max(want.min, want.max);
		for (i = 0; i < box->columns; i++) {
			struct column *col = &ctx->col[box->start_column + i];

			if (is_hidden(box))
				col->hidden = true;
			if (is_group(box) && (col->fixed || col->percent > 0))
				continue;
			if (is_group(box) == false || box->rows == 0)
				add_want(col, &want);
		}
	}
}

/** Read the widths that the first row of a fixed table sets. */
static void read_first_row(const struct table_ctx *ctx)
{
	struct box *group = skip_captions(ctx->table->children), *cell;
	unsigned int i;

	while (group != NULL && group->children == NULL)
		group = skip_captions(group->next);
	if (group == NULL)
		return;
	for (cell = group->children->children; cell != NULL;
			cell = cell->next) {
		struct want want = { 0 };
		css_fixed value = 0;
		css_unit unit = CSS_UNIT_PX;
		int edges = cell_edges(ctx, cell, true);

		if (css_computed_width(cell->style, &value, &unit) !=
				CSS_WIDTH_SET)
			continue;
		if (css_unit_has_percent(value, unit)) {
			want.percent = unit == CSS_UNIT_PCT ? max(
					FIXTOFLT(value), 0.f) / cell->columns :
					0;
		} else {
			want.max = plain_length(ctx, cell->style, value, unit);
			if (css_computed_box_sizing(cell->style) !=
					CSS_BOX_SIZING_BORDER_BOX)
				want.max += edges;
			want.max = max(want.max, edges) - (int)
					(cell->columns - 1) * ctx->space_x;
			want.max = max(want.max, 0) / (int) cell->columns;
			want.fixed = true;
		}
		for (i = 0; i < cell->columns; i++) {
			struct column *col = &ctx->col[cell->start_column + i];

			if (col->fixed == false && col->percent <= 0)
				add_want(col, &want);
		}
	}
}

/** Order cells by the number of columns that they span. */
static int compare_spans(const void *a, const void *b)
{
	const struct box *one = *(struct box *const *) a;
	const struct box *two = *(struct box *const *) b;

	if (one->columns != two->columns)
		return one->columns < two->columns ? -1 : 1;
	return one->start_column < two->start_column ? -1 :
			one->start_column > two->start_column;
}

/** Find what the cells of a table want for its columns. */
static bool measure_columns(const struct table_ctx *ctx)
{
	struct box *group, *row, *cell, **span = NULL;
	struct want want;
	size_t count = 0, i;
	bool ok = true;

	for (group = skip_captions(ctx->table->children); group != NULL;
			group = skip_captions(group->next))
	for (row = group->children; row != NULL; row = row->next)
	for (cell = row->children; cell != NULL; cell = cell->next) {
		if (ctx->collapse)
			table_used_border_for_cell(ctx->unit, cell);
		if (is_gap(cell) == false)
			ctx->col[cell->start_column].used = true;
		if (cell->columns > 1) {
			count++;
			continue;
		}
		want = measure_cell(ctx, cell);
		if (ctx->fixed == false && is_gap(cell) == false)
			add_want(&ctx->col[cell->start_column], &want);
	}
	for (i = 0; ctx->fixed == false && i < (size_t) ctx->columns; i++)
		ctx->col[i].merged = ctx->col[i].used == false &&
				ctx->col[i].element == false;
	if (ctx->fixed)
		read_first_row(ctx);
	if (count == 0)
		return true;

	span = malloc(count * sizeof(span[0]));
	if (span == NULL)
		return false;
	count = 0;
	for (group = skip_captions(ctx->table->children); group != NULL;
			group = skip_captions(group->next))
	for (row = group->children; row != NULL; row = row->next)
	for (cell = row->children; cell != NULL; cell = cell->next)
		if (cell->columns > 1)
			span[count++] = cell;
	qsort(span, count, sizeof(span[0]), compare_spans);
	for (i = 0; i < count && ok; i++) {
		want = measure_cell(ctx, span[i]);
		if (ctx->fixed == false && is_gap(span[i]) == false)
			ok = add_span(ctx, span[i], &want);
	}
	free(span);
	return ok;
}

/** Make the array of the columns of a table. */
static bool make_columns(struct table_ctx *ctx)
{
	struct box *table = ctx->table, *box;
	int count = 0, i;

	for (box = table->contents; box != NULL; box = box->next)
		if (is_column_box(box) && is_group(box))
			box->rows = 0;
	count = number_columns(table, table->contents);
	table->start_column = max(count, (int) table->columns);
	if (table->col != NULL)
		talloc_free(table->col);
	table->col = talloc_zero_array(table, struct column,
			table->start_column);
	if (table->col == NULL)
		return false;
	ctx->col = table->col;
	ctx->columns = table->start_column;
	for (i = 0; i < count; i++)
		ctx->col[i].element = true;
	read_columns(ctx);
	return true;
}

/** Get the space between and around the columns. */
static int column_spaces(const struct table_ctx *ctx)
{
	int i, count = 0;

	for (i = 0; i < ctx->columns; i++)
		if (ctx->col[i].merged == false)
			count++;
	return count == 0 ? 0 : (count + 1) * ctx->space_x;
}

/**
 * Get the borders and padding of a table.
 *
 * \param ctx     layout of the table
 * \param margin  whether to add the margins
 */
static int table_edges(const struct table_ctx *ctx, bool margin)
{
	const css_computed_style *style = ctx->table->style;
	int fixed = 0;
	float part = 0;

	calculate_mbp_width(ctx->unit, style, LEFT, margin,
			ctx->collapse == false, ctx->collapse == false,
			&fixed, &part);
	calculate_mbp_width(ctx->unit, style, RIGHT, margin,
			ctx->collapse == false, ctx->collapse == false,
			&fixed, &part);
	return fixed;
}

/** Get the smallest width that the captions need. */
static int caption_width(const struct table_ctx *ctx)
{
	struct box *group, *cell;
	int width = 0;

	for (group = ctx->table->children; group != NULL &&
			group->is_caption;
			group = group->next) {
		cell = group->children->children;
		layout_minmax_block(cell, ctx->content->font_func,
				ctx->content);
		width = max(width, cell->min_width);
	}
	return width;
}

/** Get a width limit of a table as the width of its content. */
static int table_length(const struct table_ctx *ctx, css_fixed value,
		css_unit unit, int edges)
{
	const css_computed_style *style = ctx->table->style;
	int size = plain_length(ctx, style, value, unit);

	if (css_computed_box_sizing(style) == CSS_BOX_SIZING_BORDER_BOX)
		size = max(size - edges, 0);
	return size;
}

/**
 * Whether the largest width of a table does not grow for its percentages.
 *
 * That is so where the width decides how space is shared: in cells, and in
 * flex and grid containers.
 */
static bool ignores_percent(const struct box *table)
{
	const struct box *b;
	css_fixed value = 0;
	css_unit unit = CSS_UNIT_PX;

	for (b = table->parent; b != NULL; b = b->parent) {
		if (b->style == NULL)
			continue;
		if (b->type == BOX_TABLE_CELL ||
				lh__box_is_flex_container(b) ||
				lh__box_is_grid(b))
			return true;
		if (lh__box_is_absolute(b) || (css_computed_width(b->style,
				&value, &unit) == CSS_WIDTH_SET &&
				css_unit_has_percent(value, unit) == false))
			return false;
	}
	return false;
}

/* exported function documented in html/layout_table.h */
void layout_minmax_table(struct box *table,
		const struct gui_layout_table *font_func,
		const html_content *content)
{
	struct table_ctx ctx;
	const css_computed_style *style = table->style;
	int least = 0, most = 0, i, edges, outer;
	css_fixed value = 0;
	css_unit unit = CSS_UNIT_PX;
	float percent = 0, wide = 0, plain = 0;

	if (table->max_width != UNKNOWN_MAX_WIDTH)
		return;
	if (layout_is_across(table)) {
		calculate_mbp_width(&content->unit_len_ctx, style, LEFT, true,
				false, false, &least, &percent);
		calculate_mbp_width(&content->unit_len_ctx, style, RIGHT, true,
				false, false, &least, &percent);
		most = layout_turned_extent(table, (html_content *) content);
		table->min_width = table->max_width = max(least + most, 0);
		least = 0;
		calculate_mbp_width(&content->unit_len_ctx, style, LEFT, false,
				true, true, &least, &percent);
		calculate_mbp_width(&content->unit_len_ctx, style, RIGHT, false,
				true, true, &least, &percent);
		table->natural[0] = table->natural[1] = max(most - least, 0);
		return;
	}

	read_table(&ctx, table, content);
	if (make_columns(&ctx) == false || measure_columns(&ctx) == false) {
		NSLOG(netsurf, ERROR, "No memory for the columns of a table");
		abort();
	}

	for (i = 0; i < ctx.columns; i++) {
		struct column *col = &ctx.col[i];

		col->percent = min(col->percent, 100 - percent);
		percent += col->percent;
		col->type = col->percent > 0 ? COLUMN_WIDTH_PERCENT :
				col->fixed ? COLUMN_WIDTH_FIXED :
				COLUMN_WIDTH_AUTO;
		least += ctx.fixed && col->fixed ? col->max : col->min;
		most += col->max;
		if (col->percent > 0)
			wide = max(wide, col->max * 100 / col->percent);
		else
			plain += col->max;
	}
	if (percent > 0 && ctx.fixed == false && !ignores_percent(table)) {
		if (plain > 0)
			wide = percent >= 100 ? WIDEST : max(wide, plain * 100 /
					(100 - percent));
		most = max(most, (int) min(ceilf(wide), (float) WIDEST));
	}
	least += column_spaces(&ctx);
	most += column_spaces(&ctx);
	edges = table_edges(&ctx, false);
	outer = table_edges(&ctx, true);
	i = caption_width(&ctx) - edges;
	least = max(least, i);
	most = max(most, i);
	table->min_width = max(least + outer, 0);
	table->max_width = max(most + outer, 0);
	table->natural[0] = least;
	table->natural[1] = most;

	switch (css_computed_width(style, &value, &unit)) {
	case CSS_WIDTH_SET:
		if (css_unit_has_percent(value, unit))
			break;
		least = most = max(least, table_length(&ctx, value, unit,
				edges));
		break;
	case CSS_WIDTH_MIN_CONTENT:
		most = least;
		break;
	case CSS_WIDTH_MAX_CONTENT:
		least = most;
		break;
	default:
		break;
	}
	unit = CSS_UNIT_PX;
	if (css_computed_max_width(style, &value, &unit) ==
			CSS_MAX_WIDTH_SET && css_unit_has_percent(value,
			unit) == false) {
		i = max(table_length(&ctx, value, unit, edges),
				table->natural[0]);
		least = min(least, i);
		most = min(most, i);
	}
	unit = CSS_UNIT_PX;
	if (ns_computed_min_width(style, &value, &unit) ==
			CSS_MIN_WIDTH_SET && css_unit_has_percent(value,
			unit) == false) {
		i = table_length(&ctx, value, unit, edges);
		least = max(least, i);
		most = max(most, i);
	}
	table->min_width = max(least + outer, 0);
	table->max_width = max(most + outer, 0);
}

/** Take the edges out of a size that is for the border box. */
static int inner_size(const struct table_ctx *ctx, int size, int edges)
{
	if (css_computed_box_sizing(ctx->table->style) ==
			CSS_BOX_SIZING_BORDER_BOX)
		size -= edges;
	return max(size, 0);
}

/** Get a length or percentage of a size, and -1 for one of an unknown size. */
static int resolve(const struct table_ctx *ctx, css_fixed value, css_unit unit,
		int whole)
{
	if (css_unit_has_percent(value, unit)) {
		if (whole == AUTO)
			return -1;
		return lh__percent(ctx->table->style, ctx->unit, value, unit,
				whole);
	}
	return FIXTOINT(css_unit_len2device_px(ctx->table->style, ctx->unit,
			value, unit));
}

/** Find the width of the content of a table. */
static int find_width(const struct table_ctx *ctx, int available_width)
{
	struct box *table = ctx->table;
	int least = table->natural[0], most = table->natural[1];
	int edges = table->padding[LEFT] + table->padding[RIGHT] +
			table->border[LEFT].width + table->border[RIGHT].width;
	int room = available_width - edges - lh__non_auto_margin(table, LEFT) -
			lh__non_auto_margin(table, RIGHT);
	int width, size;
	css_fixed value = 0;
	css_unit unit = CSS_UNIT_PX;

	if ((table->flags & WIDTH_KNOWN) != 0)
		return max(table->width, least);

	switch (css_computed_width(table->style, &value, &unit)) {
	case CSS_WIDTH_SET:
		width = inner_size(ctx, resolve(ctx, value, unit,
				available_width), edges);
		break;
	case CSS_WIDTH_MIN_CONTENT:
		width = least;
		break;
	case CSS_WIDTH_MAX_CONTENT:
		width = most;
		break;
	default:
		width = min(most, room);
		break;
	}
	unit = CSS_UNIT_PX;
	if (css_computed_max_width(table->style, &value, &unit) ==
			CSS_MAX_WIDTH_SET) {
		size = resolve(ctx, value, unit, available_width);
		width = min(width, inner_size(ctx, size, edges));
	}
	unit = CSS_UNIT_PX;
	if (ns_computed_min_width(table->style, &value, &unit) ==
			CSS_MIN_WIDTH_SET) {
		size = resolve(ctx, value, unit, available_width);
		width = max(width, inner_size(ctx, size, edges));
	}
	return max(width, least);
}

/** Find the height that the style gives a table, or -1. */
static int find_height(const struct table_ctx *ctx)
{
	struct box *table = ctx->table;
	int edges = table->padding[TOP] + table->padding[BOTTOM] +
			table->border[TOP].width + table->border[BOTTOM].width;
	int height = -1, size, base;
	css_fixed value = 0;
	css_unit unit = CSS_UNIT_PX;

	if ((table->flags & SIZE_KNOWN) != 0)
		return max(table->height, 0);

	base = layout_height_base(table, table->float_container, -1);
	if (css_computed_height(table->style, &value, &unit) ==
			CSS_HEIGHT_SET) {
		height = resolve(ctx, value, unit, base);
		if (height >= 0)
			height = inner_size(ctx, height, edges);
	}
	unit = CSS_UNIT_PX;
	if (ns_computed_min_height(table->style, &value, &unit) ==
			CSS_MIN_HEIGHT_SET) {
		size = resolve(ctx, value, unit, base);
		if (size > 0)
			height = max(height, inner_size(ctx, size, edges));
	}
	return height;
}

/** Lay out the captions of one side, and return their height. */
static bool layout_captions(const struct table_ctx *ctx, bool below, int y,
		int *height)
{
	struct box *table = ctx->table, *group, *row, *cell;
	int width = table->border[LEFT].width + table->padding[LEFT] +
			table->width + table->padding[RIGHT] +
			table->border[RIGHT].width;

	*height = 0;
	for (group = table->children; group != NULL &&
			group->is_caption;
			group = group->next) {
		row = group->children;
		cell = row->children;
		if ((css_computed_caption_side(cell->children->style) ==
				CSS_CAPTION_SIDE_BOTTOM) != below)
			continue;
		cell->x = cell->y = row->x = row->y = 0;
		cell->width = width;
		cell->height = AUTO;
		if (layout_block_context(cell, -1, ctx->content) == false)
			return false;
		group->x = -table->border[LEFT].width;
		group->y = y + *height;
		group->width = row->width = width;
		group->height = row->height = cell->height;
		*height += cell->height;
	}
	return true;
}

/** Get the space that scroll bars of a cell take. */
static void add_scrollbars(struct box *cell)
{
	enum css_overflow_e x = box_overflow_x(cell);
	enum css_overflow_e y = box_overflow_y(cell);

	if (box_hides_bars(cell))
		return;
	if (x == CSS_OVERFLOW_SCROLL || x == CSS_OVERFLOW_AUTO)
		cell->padding[BOTTOM] += SCROLLBAR_WIDTH;
	if (y == CSS_OVERFLOW_SCROLL || y == CSS_OVERFLOW_AUTO)
		cell->padding[RIGHT] += SCROLLBAR_WIDTH;
}

/** Get the padding and border of a cell above and below its content. */
static int cell_height_edges(const struct box *cell)
{
	return cell->border[TOP].width + cell->padding[TOP] +
			cell->padding[BOTTOM] + cell->border[BOTTOM].width;
}

/** Whether the baseline of a cell is on the baseline of its row. */
static bool on_baseline(const struct box *cell)
{
	css_fixed value = 0;
	css_unit unit = CSS_UNIT_PX;

	if (is_gap(cell))
		return false;
	switch (css_computed_align_content(cell->style)) {
	case CSS_ALIGN_CONTENT_NORMAL:
		break;
	case CSS_ALIGN_CONTENT_BASELINE:
		return true;
	default:
		return false;
	}
	switch (css_computed_vertical_align(cell->style, &value, &unit)) {
	case CSS_VERTICAL_ALIGN_TOP:
	case CSS_VERTICAL_ALIGN_MIDDLE:
	case CSS_VERTICAL_ALIGN_BOTTOM:
		return false;
	default:
		return true;
	}
}

/**
 * Lay out a cell with its final width, and add its height to its row.
 *
 * Until the cells have their final places, descendant_y0 holds the height of
 * the content, and descendant_y1 the baseline or INT_MIN.
 */
static bool measure_height(struct table_ctx *ctx, struct box *cell,
		struct table_row *row, int whole)
{
	const struct column *col = ctx->col + cell->start_column;
	int width = 0, height, size, base;
	unsigned int i;
	css_fixed value = 0;
	css_unit unit = CSS_UNIT_PX;

	if (ctx->collapse == false)
		table_used_border_for_cell(ctx->unit, cell);
	layout_find_dimensions(ctx->unit, ctx->table->width, -1, cell,
			cell->style, 0, 0, 0, 0, 0, 0, 0, cell->padding,
			cell->border);
	add_scrollbars(cell);
	for (i = 0; i < cell->columns; i++) {
		width += col[i].width;
		if (i > 0 && col[i].merged == false)
			width += ctx->space_x;
	}
	cell->width = max(width - cell->border[LEFT].width -
			cell->padding[LEFT] - cell->padding[RIGHT] -
			cell->border[RIGHT].width, 0);
	cell->height = AUTO;
	cell->flags &= ~SIZE_KNOWN;
	cell->part_hidden = false;
	if (layout_block_context(cell, -1, ctx->content) == false)
		return false;

	cell->descendant_y0 = cell->height;
	cell->descendant_y1 = INT_MIN;
	height = cell->height + cell_height_edges(cell);
	if (css_computed_height(cell->style, &value, &unit) ==
			CSS_HEIGHT_SET) {
		if (css_unit_has_percent(value, unit) == false) {
			size = FIXTOINT(css_unit_len2device_px(cell->style,
					ctx->unit, value, unit));
			if (css_computed_box_sizing(cell->style) !=
					CSS_BOX_SIZING_BORDER_BOX && size > 0)
				size += cell_height_edges(cell);
			height = max(height, size);
			if (cell->rows == 1 && size > 0)
				row->fixed = true;
		} else if (whole >= 0 && cell->rows == 1) {
			row->percent = max(row->percent, FIXTOFLT(value));
		}
	}
	unit = CSS_UNIT_PX;
	if (ns_computed_min_height(cell->style, &value, &unit) ==
			CSS_MIN_HEIGHT_SET && css_unit_has_percent(value,
			unit) == false) {
		size = FIXTOINT(css_unit_len2device_px(cell->style,
				ctx->unit, value, unit));
		if (css_computed_box_sizing(cell->style) !=
				CSS_BOX_SIZING_BORDER_BOX && size > 0)
			size += cell_height_edges(cell);
		height = max(height, size);
	}
	if (on_baseline(cell)) {
		base = layout_first_baseline(ctx->content, cell);
		if (base == INT_MIN)
			base = height - cell->border[TOP].width -
					cell->border[BOTTOM].width -
					cell->padding[BOTTOM];
		cell->descendant_y1 = base;
		base += cell->border[TOP].width;
		row->base = max(row->base, base);
		if (cell->rows == 1)
			row->below = max(row->below, height - base);
	}
	if (cell->rows == 1) {
		row->height = max(row->height, height);
		row->spanned = false;
	}
	cell->height = height;
	return true;
}

/** Tell how much of the height that is left a row takes. */
static float row_weight(const struct table_row *row, int step)
{
	if (row->absent)
		return 0;
	switch (step) {
	case 0:
		return row->fixed || row->percent > 0 ? 0 : row->height;
	case 1:
		return row->fixed == false && row->percent <= 0;
	case 2:
		return row->percent <= 0 ? row->height : 0;
	case 3:
		return row->height;
	default:
		return 1;
	}
}

/**
 * Share a height that is left between rows.
 *
 * \param row    the first row
 * \param count  number of rows
 * \param extra  height to share
 * \param span   whether the height is for a cell that spans the rows
 * \param whole  height that percentages are for, or -1
 */
static void share_height(struct table_row *row, int count, int extra,
		bool span, int whole)
{
	float weight = 0, at = 0, need = 0, want;
	int i, step, last = 0, given = 0;

	for (i = 0; i < count && whole >= 0; i++)
		need += max(row[i].percent * whole / 100 - row[i].height, 0.f);
	for (i = 0; i < count && need > 0; i++) {
		want = max(row[i].percent * whole / 100 - row[i].height, 0.f);
		at += need > extra ? want * extra / need : want;
		given = (int) floorf(at + 0.5f) - last;
		row[i].height += given;
		last += given;
	}
	extra -= last;
	if (extra <= 0)
		return;
	if (span) {
		for (i = count - 1; i >= 0; i--) {
			if (row[i].spanned && row[i].height == 0 &&
					row[i].absent == false &&
					row[i].fixed == false) {
				row[i].height += extra;
				return;
			}
		}
	}
	for (step = 0; step < 5 && weight <= 0; step++)
		for (i = 0; i < count; i++)
			weight += row_weight(&row[i], step);
	if (weight <= 0)
		return;
	step--;
	at = last = 0;
	for (i = 0; i < count; i++) {
		at += extra * row_weight(&row[i], step) / weight;
		given = (int) floorf(at + 0.5f) - last;
		row[i].height += given;
		last += given;
	}
}

/** Order cells by the number of rows that they span. */
static int compare_rows(const void *a, const void *b)
{
	const struct box *one = *(struct box *const *) a;
	const struct box *two = *(struct box *const *) b;

	return one->rows < two->rows ? -1 : one->rows > two->rows;
}

/** Get the height of rows with the space between them. */
static int rows_height(const struct table_ctx *ctx, int first, int count,
		bool all)
{
	int i, height = 0, seen = 0;

	for (i = first; i < first + count && i < ctx->rows; i++) {
		if (ctx->row[i].absent || (ctx->row[i].hidden && all == false))
			continue;
		height += ctx->row[i].height + (seen++ > 0 ? ctx->space_y : 0);
	}
	return height;
}

/** Give the rows the height that cells over several rows need. */
static bool add_row_spans(struct table_ctx *ctx, size_t count, int whole)
{
	struct box **span, *cell;
	size_t seen = 0, i;
	int r, more;

	if (count == 0)
		return true;
	span = malloc(count * sizeof(span[0]));
	if (span == NULL)
		return false;
	for (r = 0; r < ctx->rows; r++)
		for (cell = ctx->row[r].box->children; cell != NULL;
				cell = cell->next)
			if (cell->rows > 1) {
				cell->y = r;
				span[seen++] = cell;
			}
	qsort(span, seen, sizeof(span[0]), compare_rows);
	for (i = 0; i < seen; i++) {
		cell = span[i];
		more = cell->height - rows_height(ctx, cell->y, cell->rows,
				true);
		if (more > 0)
			share_height(ctx->row + cell->y, min((int) cell->rows,
					ctx->rows - cell->y), more, true,
					whole);
	}
	free(span);
	return true;
}

/** Whether the height of a cell is known before that of its content. */
static bool has_definite_height(const struct box *cell, bool whole)
{
	const struct box *box = cell;
	css_fixed value = 0;
	css_unit unit = CSS_UNIT_PX;

	for (; box != NULL && box->type != BOX_TABLE; box = box->parent)
		if (css_computed_height(box->style, &value, &unit) ==
				CSS_HEIGHT_SET && (whole ||
				css_unit_has_percent(value, unit) == false))
			return true;
	return whole;
}

/** Get the height of the content of a cell that has a height. */
static int content_height(const struct box *cell)
{
	const struct box *b;
	int height = 0;

	for (b = cell->children; b != NULL; b = b->next) {
		if (b->style != NULL && lh__box_is_absolute(b))
			continue;
		height = max(height, b->y + b->padding[TOP] + b->height +
				b->padding[BOTTOM] + b->border[BOTTOM].width +
				lh__non_auto_margin(b, BOTTOM));
	}
	return max(height - cell->padding[TOP], 0);
}

/** Give a cell its final height, and put its content in place. */
static bool place_cell(const struct table_ctx *ctx, struct box *cell, int r,
		bool whole)
{
	int height = rows_height(ctx, r, cell->rows, true);
	int shown = rows_height(ctx, r, cell->rows, false);
	int edges = cell_height_edges(cell), used, spare;
	css_fixed value = 0;
	css_unit unit = CSS_UNIT_PX;

	used = cell->descendant_y0;
	cell->height = max(height - edges, 0);
	if (layout_has_percent(cell) && has_definite_height(cell, whole)) {
		int inner = cell->height;

		cell->flags |= SIZE_KNOWN;
		if (layout_block_context(cell, -1, ctx->content) == false)
			return false;
		used = max(used, content_height(cell));
		cell->height = inner;
		if (cell->descendant_y1 != INT_MIN) {
			cell->descendant_y1 = layout_first_baseline(
					ctx->content, cell);
			if (cell->descendant_y1 == INT_MIN)
				cell->descendant_y1 = cell->padding[TOP] + used;
		}
	}
	spare = max(cell->height - used, 0);
	if (cell->descendant_y1 != INT_MIN && used == 0) {
		cell->descendant_y1 = INT_MIN;
	} else if (cell->descendant_y1 != INT_MIN) {
		layout_place_shift(cell, max(ctx->row[r].base -
				cell->border[TOP].width -
				cell->descendant_y1, 0));
	} else if (layout_place_is_root(cell)) {
		layout_place_content(cell, used);
	} else {
		switch (css_computed_vertical_align(cell->style, &value,
				&unit)) {
		case CSS_VERTICAL_ALIGN_MIDDLE:
			layout_place_shift(cell, spare / 2);
			break;
		case CSS_VERTICAL_ALIGN_BOTTOM:
			layout_place_shift(cell, spare);
			break;
		default:
			break;
		}
	}
	if (shown != height) {
		cell->part_hidden = true;
		cell->height = shown - edges;
		if (cell->height < 0) {
			cell->height = 0;
			cell->padding[TOP] = cell->padding[BOTTOM] = 0;
			cell->border[TOP].width = 0;
			cell->border[BOTTOM].width = 0;
		}
	}
	return true;
}

/** Give a cell its place and width in the row, without hidden columns. */
static void place_cell_x(const struct table_ctx *ctx, struct box *cell,
		int width)
{
	const struct column *col = ctx->col + cell->start_column;
	int size = 0, seen = 0;
	unsigned int i;
	bool hidden = false;

	for (i = 0; i < cell->columns; i++) {
		if (col[i].hidden) {
			hidden = true;
			continue;
		}
		size += col[i].width;
		if (col[i].merged == false && seen++ > 0)
			size += ctx->space_x;
	}
	if (hidden) {
		cell->part_hidden = true;
		cell->width = size - cell->border[LEFT].width -
				cell->padding[LEFT] - cell->padding[RIGHT] -
				cell->border[RIGHT].width;
		if (cell->width < 0) {
			cell->width = 0;
			cell->padding[LEFT] = cell->padding[RIGHT] = 0;
			cell->border[LEFT].width = 0;
			cell->border[RIGHT].width = 0;
		}
	}
	cell->x = col[0].x;
	if (css_computed_direction(ctx->table->style) == CSS_DIRECTION_RTL)
		cell->x = width - cell->x - size;
	cell->x += cell->border[LEFT].width;
	cell->y = cell->border[TOP].width;
}

/** Set the place of the columns from the first one, and return their width. */
static int place_columns(const struct table_ctx *ctx)
{
	int i, x = 0, seen = 0;

	for (i = 0; i < ctx->columns; i++) {
		struct column *col = &ctx->col[i];

		if (col->hidden == false && col->merged == false && seen++ > 0)
			x += ctx->space_x;
		col->x = x;
		if (col->hidden == false)
			x += col->width;
	}
	return x;
}

/** Give the elements for columns their places. */
static void place_column_boxes(const struct table_ctx *ctx, int x, int y,
		int width, int height)
{
	struct box *box;
	int first, last;

	for (box = ctx->table->contents; box != NULL; box = box->next) {
		if (is_column_box(box) == false)
			continue;
		box->parent = ctx->table;
		box->y = y;
		box->height = height;
		first = box->start_column;
		last = first + box->columns - 1;
		if (box->columns == 0)
			last = first;
		box->x = ctx->col[first].x;
		box->width = ctx->col[last].x + (ctx->col[last].hidden ? 0 :
				ctx->col[last].width) - box->x;
		if (css_computed_direction(ctx->table->style) ==
				CSS_DIRECTION_RTL)
			box->x = width - box->x - box->width;
		box->x += x;
	}
}

/** Fill in the array of the rows. */
static bool list_rows(struct table_ctx *ctx)
{
	struct box *group, *row, *cell;
	int count = 0;

	for (group = skip_captions(ctx->table->children); group != NULL;
			group = skip_captions(group->next))
		for (row = group->children; row != NULL; row = row->next)
			count++;
	ctx->rows = count;
	ctx->row = calloc(count + 1, sizeof(ctx->row[0]));
	if (ctx->row == NULL)
		return false;
	count = 0;
	for (group = skip_captions(ctx->table->children); group != NULL;
			group = skip_captions(group->next))
	for (row = group->children; row != NULL; row = row->next) {
		struct table_row *r = &ctx->row[count++];

		r->box = row;
		r->hidden = is_hidden(row);
		r->spanned = true;
		r->absent = row->node == NULL;
		for (cell = row->children; cell != NULL && r->absent;
				cell = cell->next)
			r->absent = is_gap(cell);
	}
	return true;
}

/** Give a row the height that its style sets. */
static void add_row_style(const struct table_ctx *ctx, struct table_row *row,
		int whole)
{
	css_fixed value = 0;
	css_unit unit = CSS_UNIT_PX;
	int size;

	if (row->base + row->below > row->height)
		row->height = row->base + row->below;
	if (css_computed_height(row->box->style, &value, &unit) !=
			CSS_HEIGHT_SET)
		return;
	if (css_unit_has_percent(value, unit)) {
		if (whole >= 0)
			row->percent = max(row->percent, FIXTOFLT(value));
		return;
	}
	size = FIXTOINT(css_unit_len2device_px(row->box->style, ctx->unit,
			value, unit));
	row->height = max(row->height, size);
	row->fixed = row->fixed || size > 0;
}

/** Give the rows of the groups the height that the groups have. */
static void add_group_styles(const struct table_ctx *ctx)
{
	struct box *group, *row;
	css_fixed value = 0;
	css_unit unit;
	int first = 0, count, more;

	for (group = skip_captions(ctx->table->children); group != NULL;
			group = skip_captions(group->next), first += count) {
		count = 0;
		for (row = group->children; row != NULL; row = row->next)
			count++;
		unit = CSS_UNIT_PX;
		if (css_computed_height(group->style, &value, &unit) !=
				CSS_HEIGHT_SET ||
				css_unit_has_percent(value, unit))
			continue;
		more = FIXTOINT(css_unit_len2device_px(group->style, ctx->unit,
				value, unit)) - rows_height(ctx, first, count,
				true);
		if (more > 0)
			share_height(ctx->row + first, count, more, false, -1);
	}
}

/**
 * Give a height that is left to the rows, first to those of the body.
 *
 * \param ctx    layout of the table
 * \param extra  height to share
 * \param whole  height that percentages are for
 */
static void add_table_height(const struct table_ctx *ctx, int extra, int whole)
{
	int first = 0, count = ctx->rows;
	enum css_display_e display;

	while (count > 0) {
		display = css_computed_display_static(
				ctx->row[first].box->parent->style);
		if (display != CSS_DISPLAY_TABLE_HEADER_GROUP)
			break;
		first++;
		count--;
	}
	while (count > 0) {
		display = css_computed_display_static(ctx->row[first + count -
				1].box->parent->style);
		if (display != CSS_DISPLAY_TABLE_FOOTER_GROUP)
			break;
		count--;
	}
	if (count == 0) {
		first = 0;
		count = ctx->rows;
	}
	share_height(ctx->row + first, count, extra, false, whole);
}

/** Lay out the cells and find the height of all rows. */
static bool find_rows(struct table_ctx *ctx, int whole)
{
	struct box *cell;
	size_t spans = 0;
	int r, spaces = 0, inner = -1, extra;

	for (r = 0; r < ctx->rows; r++)
		if (ctx->row[r].absent == false)
			spaces += ctx->space_y;
	if (spaces > 0)
		spaces += ctx->space_y;
	if (whole >= 0)
		inner = max(whole - spaces, 0);

	for (r = 0; r < ctx->rows; r++) {
		for (cell = ctx->row[r].box->children; cell != NULL;
				cell = cell->next) {
			if (measure_height(ctx, cell, &ctx->row[r], whole) ==
					false)
				return false;
			if (cell->rows > 1)
				spans++;
		}
		add_row_style(ctx, &ctx->row[r], whole);
	}
	if (add_row_spans(ctx, spans, inner) == false)
		return false;
	add_group_styles(ctx);
	extra = whole - rows_height(ctx, 0, ctx->rows, true) - 2 *
			(spaces > 0 ? ctx->space_y : 0);
	if (whole >= 0 && extra > 0)
		add_table_height(ctx, extra, inner);
	return true;
}

/**
 * Give all cells, rows and row groups their places.
 *
 * \param ctx    layout of the table
 * \param y      place of the first row group
 * \param width  width of the rows
 * \param whole  whether the table has a height of its own
 * \param end    set to the end of the last row
 */
static bool place_rows(const struct table_ctx *ctx, int y, int width,
		bool whole, int *end)
{
	struct box *group, *row, *cell, *table = ctx->table;
	int r = 0, at, x = table->padding[LEFT] + (column_spaces(ctx) > 0 ?
			ctx->space_x : 0);
	bool shown;

	for (group = skip_captions(table->children); group != NULL;
			group = skip_captions(group->next)) {
		group->x = x;
		group->y = y;
		group->width = width;
		at = 0;
		shown = false;
		for (row = group->children; row != NULL; row = row->next, r++) {
			for (cell = row->children; cell != NULL;
					cell = cell->next) {
				if (place_cell(ctx, cell, r, whole) == false)
					return false;
				place_cell_x(ctx, cell, width);
			}
			row->x = 0;
			row->y = at;
			row->width = width;
			row->height = 0;
			if (ctx->row[r].absent || ctx->row[r].hidden)
				continue;
			row->height = ctx->row[r].height;
			at += row->height + ctx->space_y;
			shown = true;
		}
		group->height = shown ? at - ctx->space_y : 0;
		if (shown)
			y += at;
	}
	*end = y;
	return true;
}

/* Documented in layout_internal.h */
bool layout_table(struct box *table, int available_width,
		html_content *content)
{
	struct table_ctx ctx;
	int above = 0, below = 0, width, whole, y, spaces, i, *share;
	bool ok, empty = true;

	assert(table->type == BOX_TABLE);
	assert(table->style != NULL);
	assert(table->children != NULL);

	if (layout_is_turned(table))
		return layout_turned_box(table, -1, content);
	layout_minmax_table(table, content->font_func, content);
	read_table(&ctx, table, content);

	layout_find_dimensions(ctx.unit, available_width, -1, table,
			table->style, 0, 0, 0, 0, 0, 0, table->margin,
			table->padding, table->border);
	if (ctx.collapse)
		memset(table->padding, 0, sizeof(table->padding));
	table->width = width = find_width(&ctx, available_width);
	whole = find_height(&ctx);

	share = calloc(ctx.columns + 1, sizeof(share[0]));
	if (share == NULL || list_rows(&ctx) == false) {
		free(share);
		return false;
	}
	spaces = column_spaces(&ctx);
	if (ctx.fixed == false)
		share_width(ctx.col, ctx.columns,
				max(width - spaces, 0), false, share);
	else
		share_fixed(ctx.col, ctx.columns,
			max(width - spaces, 0), share);
	for (i = 0; i < ctx.columns; i++) {
		ctx.col[i].width = share[i];
		if (ctx.col[i].hidden)
			table->width -= share[i] + (ctx.col[i].merged ? 0 :
					ctx.space_x);
	}
	free(share);
	for (i = 0; i < ctx.rows; i++)
		empty = empty && ctx.row[i].absent;

	ok = layout_captions(&ctx, false, -table->border[TOP].width, &above);
	if (whole >= 0 && (table->flags & SIZE_KNOWN) != 0) {
		ok = ok && layout_captions(&ctx, true, 0, &below);
		whole = max(whole - above - below, 0);
	}
	ok = ok && find_rows(&ctx, whole);
	width = place_columns(&ctx);
	y = above + table->padding[TOP] + (empty ? 0 : ctx.space_y);
	i = y;
	ok = ok && place_rows(&ctx, y, width, whole >= 0, &y);
	free(ctx.row);
	if (ok == false)
		return false;
	place_column_boxes(&ctx, table->padding[LEFT] + (spaces > 0 ?
			ctx.space_x : 0), i, width, y - i - (empty ? 0 :
			ctx.space_y));
	y -= above + table->padding[TOP];
	if (empty && whole >= 0)
		y = max(y, whole);
	ok = layout_captions(&ctx, true, above + table->padding[TOP] + y +
			table->padding[BOTTOM] + table->border[BOTTOM].width,
			&below);
	table->caption[0] = above;
	table->caption[1] = below;
	table->height = above + y + below;

	if (table->margin[TOP] == AUTO)
		table->margin[TOP] = 0;
	if (table->margin[BOTTOM] == AUTO)
		table->margin[BOTTOM] = 0;
	return ok;
}
