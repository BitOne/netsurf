/*
 * Copyright 2026 The NetSurf Browser Project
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
 * Implementation of boxes with several columns.
 */

#include <assert.h>
#include <limits.h>
#include <stdlib.h>
#include <string.h>

#include "utils/errors.h"
#include "utils/talloc.h"
#include "utils/utils.h"
#include "netsurf/types.h"
#include "netsurf/content.h"
#include "css/utils.h"

#include "html/private.h"
#include "html/box.h"
#include "html/box_inspect.h"
#include "html/columns.h"
#include "html/layout_internal.h"
#include "html/layout_contain.h"
#include "html/layout_turn.h"

/** How often the height of the columns is changed at most. */
#define MAX_ROUNDS 40

/** The same for columns inside of columns. */
#define MAX_INNER_ROUNDS 8

/** A line that was moved down for a break. */
struct column_gap {
	struct box *line;	/**< First box of the line */
	int gap;		/**< How far it was moved */
};

/** The lines of an inline container that were moved. */
struct column_gaps {
	int count;
	struct column_gap moved[];
};

/** A run while the strip is laid out. */
struct run_state {
	int start;
	int end;
	int reach;		/**< Bottom of what sticks out below */
	bool filled;		/**< Whether the columns are not balanced */
	int height;		/**< Height of a column, 0 if not known yet */
	int tallest;		/**< Tallest thing that stays in one piece */
	int shortage;		/**< Least height that something did not have */
	int piece;		/**< Start of the content after the last break */
	int pieces[16];		/**< Heights between the wanted breaks */
	int piece_count;
	struct box *spanner;
};

struct column_breaks {
	struct box *box;	/**< The box with the columns */
	struct run_state *runs;
	int run;		/**< The run that is laid out */
	int size;		/**< Number of runs there is memory for */
	struct box *keep;	/**< Box that must stay in one piece */
	int keep_y;		/**< Where it starts */
	struct box **tall;	/**< Boxes that are too tall for one column */
	int tall_count;
	bool again;		/**< A box turned out to be too tall */
};

/* exported function documented in html/columns.h */
bool columns_wanted(const struct box *box)
{
	int32_t count;
	css_fixed width;
	css_unit unit;

	if (box->style == NULL || (box->type != BOX_BLOCK &&
			box->type != BOX_INLINE_BLOCK &&
			box->type != BOX_TABLE_CELL) || box->gadget != NULL ||
			box->object != NULL ||
			(box->flags & (IFRAME | REPLACE_DIM)) != 0)
		return false;
	return css_computed_column_count(box->style, &count) ==
			CSS_COLUMN_COUNT_SET ||
			css_computed_column_width(box->style, &width, &unit) ==
			CSS_COLUMN_WIDTH_SET;
}

/* exported function documented in html/columns.h */
bool columns_is_spanner(const struct box *box)
{
	return box->style != NULL && (box->type == BOX_BLOCK ||
			box->type == BOX_TABLE || box->type == BOX_FLEX) &&
			css_computed_column_span(box->style) ==
			CSS_COLUMN_SPAN_ALL;
}

/** Find the column of a place in the strip. */
static int find_column(const struct box_columns *c, int y, int *run)
{
	const struct column_run *r;
	int i, column;

	for (i = 0; i < c->run_count - 1 && y >= c->runs[i].end; i++)
		;
	*run = i;
	r = &c->runs[i];
	if (r->height <= 0 || y < r->start)
		return 0;
	column = (y - r->start) / r->height;
	return column >= r->count ? max(r->count - 1, 0) : column;
}

/* exported function documented in html/columns.h */
int columns_find(const struct box_columns *c, const struct rect *area,
		bool end, int *run)
{
	struct rect own = *area;

	if (c->frame != 0)
		layout_turn_area(c->box, c->frame, false, &own);
	return find_column(c, end ? own.y1 - 1 : own.y0, run);
}

/** Get how far a column is from its place in the strip, in its own frame. */
static void get_shift(const struct box_columns *c, int run, int column,
		int *dx, int *dy)
{
	const struct column_run *r = &c->runs[run];

	*dx = column * (c->width + c->gap);
	if (c->from_right)
		*dx = c->space - c->width - *dx;
	*dy = r->y - r->start - column * r->height;
}

/* exported function documented in html/columns.h */
void columns_shift(const struct box_columns *c, int run, int column, int *dx,
		int *dy)
{
	struct rect from = { 0, 0, 0, 0 }, to;

	get_shift(c, run, column, dx, dy);
	if (c->frame == 0)
		return;
	to.x0 = to.x1 = *dx;
	to.y0 = to.y1 = *dy;
	layout_turn_area(c->box, c->frame, true, &from);
	layout_turn_area(c->box, c->frame, true, &to);
	*dx = to.x0 - from.x0;
	*dy = to.y0 - from.y0;
}

/* exported function documented in html/columns.h */
void columns_rule(const struct box_columns *c, int run, int column, int width,
		struct rect *line)
{
	int dx, dy;

	get_shift(c, run, c->from_right ? column - 1 : column, &dx, &dy);
	line->x0 = c->left + dx - c->gap / 2 - width / 2;
	line->x1 = line->x0 + width;
	line->y0 = c->runs[run].y;
	line->y1 = line->y0 + c->runs[run].height;
	if (c->frame != 0)
		layout_turn_area(c->box, c->frame, true, line);
}

/* exported function documented in html/columns.h */
void columns_area(const struct box_columns *c, int run, int column,
		struct rect *area)
{
	const struct column_run *r = &c->runs[run];
	bool first = column == 0, last = column == r->count - 1;
	int dx, dy;

	get_shift(c, run, column, &dx, &dy);
	area->x0 = (c->from_right ? last : first) ? INT_MIN / 4 :
			c->left + dx - c->gap / 2;
	area->x1 = (c->from_right ? first : last) ? INT_MAX / 4 :
			c->left + dx + c->width + c->gap - c->gap / 2;
	area->y0 = first && run == 0 ? INT_MIN / 4 : r->y;
	area->y1 = last && run == c->run_count - 1 ? INT_MAX / 4 :
			r->y + r->height;
	if (c->frame != 0)
		layout_turn_area(c->box, c->frame, true, area);
}

/* exported function documented in html/columns.h */
void columns_cover(const struct box_columns *c, const struct rect *strip,
		struct rect *area)
{
	const struct column_run *r;
	int run, last_run, i, last, dx, dy, y0, y1;
	bool any = false;
	struct rect own = *strip;

	if (c->frame != 0)
		layout_turn_area(c->box, c->frame, false, &own);
	own.y1 = min(own.y1, c->runs[c->run_count - 1].end);
	strip = &own;
	i = find_column(c, strip->y0, &run);
	last = find_column(c, max(strip->y1 - 1, strip->y0), &last_run);
	for (; run <= last_run; run++, i = 0) {
		r = &c->runs[run];
		for (; i < r->count && (run < last_run || i <= last); i++) {
			get_shift(c, run, i, &dx, &dy);
			y0 = strip->y0 + dy;
			y1 = strip->y1 + dy;
			if (run > 0 || i > 0)
				y0 = max(y0, r->y);
			if (run < last_run || i < last)
				y1 = min(y1, r->y + r->height);
			if (any == false || strip->x0 + dx < area->x0)
				area->x0 = strip->x0 + dx;
			if (any == false || strip->x1 + dx > area->x1)
				area->x1 = strip->x1 + dx;
			if (any == false || y0 < area->y0)
				area->y0 = y0;
			if (any == false || y1 > area->y1)
				area->y1 = y1;
			any = true;
		}
	}
	if (any == false)
		*area = *strip;
	if (c->frame != 0)
		layout_turn_area(c->box, c->frame, true, area);
}

/* exported function documented in html/columns.h */
void columns_search(struct box_columns *c, int x, int y)
{
	struct rect area;
	int run, i;

	c->find_x = c->find_y = 0;
	for (run = c->run_count - 1; run >= 0; run--) {
		for (i = c->runs[run].count - 1; i >= 0; i--) {
			columns_area(c, run, i, &area);
			if (x < area.x0 || x >= area.x1 || y < area.y0 ||
					y >= area.y1)
				continue;
			columns_shift(c, run, i, &c->find_x, &c->find_y);
			return;
		}
	}
}

/** Get the space between two columns. */
static int get_gap(const html_content *content, const struct box *box,
		int width)
{
	css_fixed value = 0;
	css_unit unit = CSS_UNIT_PX;

	if (css_computed_column_gap(box->style, &value, &unit) !=
			CSS_COLUMN_GAP_SET) {
		value = INTTOFIX(1);
		unit = CSS_UNIT_EM;
	}
	if (css_unit_has_percent(value, unit))
		return max(0, lh__percent(box->style, &content->unit_len_ctx,
				value, unit, width));
	return max(0, FIXTOINT(css_unit_len2device_px(box->style,
			&content->unit_len_ctx, value, unit)));
}

/** Get the wanted number of columns and their width, 0 for auto. */
static void get_wanted(const html_content *content, const struct box *box,
		int *count, int *width)
{
	css_fixed value = 0;
	css_unit unit = CSS_UNIT_PX;
	int32_t number = 0;

	*count = css_computed_column_count(box->style, &number) ==
			CSS_COLUMN_COUNT_SET ? max(1, FIXTOINT(number)) : 0;
	*width = css_computed_column_width(box->style, &value, &unit) ==
			CSS_COLUMN_WIDTH_SET ? max(1,
			FIXTOINT(css_unit_len2device_px(box->style,
			&content->unit_len_ctx, value, unit))) : 0;
}

/* exported function documented in html/columns.h */
void columns_minmax(const html_content *content, const struct box *box,
		int *min, int *max)
{
	int count, width, gap = get_gap(content, box, 0);
	int span_min = 0, span_max = 0, own_min = 0, own_max = 0;
	const struct box *b;

	for (b = box->children; b != NULL; b = b->next) {
		if (columns_is_spanner(b)) {
			span_min = max(span_min, b->min_width);
			span_max = max(span_max, b->max_width);
		} else if (b->max_width != UNKNOWN_MAX_WIDTH) {
			own_min = max(own_min, b->min_width);
			own_max = max(own_max, b->max_width);
		}
	}
	if (span_max > 0) {
		*min = own_min;
		*max = own_max;
	}
	get_wanted(content, box, &count, &width);
	if (width != 0) {
		*min = min(*min, width);
		*max = max(*max, width);
	} else {
		*min = count * *min + (count - 1) * gap;
	}
	if (count != 0)
		*max = count * *max + (count - 1) * gap;
	*min = max(*min, span_min);
	*max = max(*max, span_max);
}

/* exported function documented in html/columns.h */
bool columns_is_strip(const html_content *content, const struct box *box)
{
	return content->breaks != NULL && content->breaks->box == box;
}

/** Get the state of the run that is laid out. */
static struct run_state *current_run(html_content *content)
{
	return &content->breaks->runs[content->breaks->run];
}

/* exported function documented in html/columns.h */
bool columns_at_start(html_content *content, int y)
{
	const struct run_state *r = current_run(content);

	return y <= r->start || (r->height > 0 &&
			(y - r->start) % r->height == 0);
}

/* exported function documented in html/columns.h */
void columns_reach(html_content *content, int y)
{
	struct run_state *r = current_run(content);

	if (content->breaks->keep == NULL)
		r->reach = max(r->reach, y);
}

/**
 * Get how far something has to move down so that no break cuts it.
 *
 * \param y       its top in the strip
 * \param height  its height
 * \param before  height above it that a break does not take away from it
 * \param after   the same for the height below it
 */
static int whole_gap(html_content *content, int y, int height, int before,
		int after)
{
	struct run_state *r = current_run(content);
	int at;

	if (height <= 0)
		return 0;
	r->tallest = max(r->tallest, before + height + after);
	r->reach = max(r->reach, y + height);
	if (r->height == 0 || y < r->start)
		return 0;
	if (before + height + after <= r->height)
		height += after;
	at = (y - r->start) % r->height;
	if (at + height <= r->height)
		return 0;
	r->shortage = min(r->shortage, at + height - r->height);
	return at == 0 ? 0 : r->height - at;
}

/** Whether a box is never cut by a break. */
static bool is_whole(const struct box *b)
{
	if (b->object != NULL || b->gadget != NULL ||
			(b->flags & (IFRAME | REPLACE_DIM)) != 0)
		return true;
	switch (b->type) {
	case BOX_TEXT:
	case BOX_INLINE_BLOCK:
	case BOX_INLINE_FLEX:
		return true;
	case BOX_BLOCK:
	case BOX_FLEX:
		return b->style != NULL && (layout_contain_height(b) ||
				box_overflow_y(b) !=
				CSS_OVERFLOW_VISIBLE);
	default:
		return false;
	}
}

/** Things in a box that breaks do not cut. */
struct pieces {
	int from;		/**< Place of the first break in the box */
	int step;		/**< Space between the breaks, 0 for no breaks */
	int tallest;		/**< Height of the tallest thing */
	bool cut;		/**< Whether a break goes through something */
};

/** Look for things that breaks do not cut in a box with its top at y. */
static void find_pieces(const struct box *box, int y, struct pieces *p)
{
	const struct box *b;
	int height = box->padding[TOP] + box->height + box->padding[BOTTOM] +
			box->border[TOP].width + box->border[BOTTOM].width;
	int next;

	if (is_whole(box)) {
		p->tallest = max(p->tallest, height);
		if (p->step > 0) {
			next = p->from;
			if (y >= next)
				next += ((y - next) / p->step + 1) * p->step;
			p->cut = p->cut || next < y + height;
		}
		return;
	}
	y += box->border[TOP].width;
	for (b = box->children; b != NULL; b = b->next)
		if (b->type != BOX_BR && b->type != BOX_INLINE_END &&
				b->type != BOX_INLINE && (b->style == NULL ||
				lh__box_is_absolute(b) == false))
			find_pieces(b, y + b->y - b->border[TOP].width, p);
}

/* exported function documented in html/columns.h */
int columns_gap(html_content *content, const struct box *box, int y,
		int before, int after)
{
	struct run_state *r;
	struct pieces p = { 0 }, moved = { 0 };
	int height, at;

	if (content->breaks == NULL || content->breaks->keep != NULL)
		return 0;
	r = current_run(content);
	height = box->border[TOP].width + box->padding[TOP] + box->height +
			box->padding[BOTTOM] + box->border[BOTTOM].width;
	if (is_whole(box))
		return whole_gap(content, y, height, before, after);
	r->reach = max(r->reach, y + height);
	if (r->height > 0 && y >= r->start) {
		p.step = moved.step = moved.from = r->height;
		at = (y - r->start) % r->height;
		p.from = r->height - at;
	}
	find_pieces(box, 0, &p);
	r->tallest = max(r->tallest, p.tallest);
	if (p.step == 0 || height <= p.from)
		return 0;
	r->shortage = min(r->shortage, height - p.from);
	if (p.cut == false || p.from == r->height)
		return 0;
	find_pieces(box, 0, &moved);
	return moved.cut ? 0 : p.from;
}

/* exported function documented in html/columns.h */
int columns_forced_gap(html_content *content, int y)
{
	struct run_state *r;
	int at;

	if (content->breaks == NULL)
		return 0;
	r = current_run(content);
	if (y <= r->start)
		return 0;
	if (r->piece_count < (int) (sizeof(r->pieces) / sizeof(*r->pieces)))
		r->pieces[r->piece_count++] = y - r->piece;
	r->piece = y;
	if (r->height == 0)
		return 0;
	at = (y - r->start) % r->height;
	return at == 0 ? 0 : r->height - at;
}

/* exported function documented in html/columns.h */
bool columns_wants_break(const struct box *box, bool after)
{
	uint8_t value;

	if (box->style == NULL)
		return false;
	value = after ? css_computed_break_after(box->style) :
			css_computed_break_before(box->style);
	return value == CSS_BREAK_AFTER_ALWAYS ||
			value == CSS_BREAK_AFTER_COLUMN;
}

/* exported function documented in html/columns.h */
int columns_margin(html_content *content, int y, int margin)
{
	struct run_state *r;
	int left;

	if (content->breaks == NULL || content->breaks->keep != NULL ||
			margin <= 0)
		return margin;
	r = current_run(content);
	if (r->height == 0 || y <= r->start)
		return margin;
	left = (r->height - (y - r->start) % r->height) % r->height;
	return min(margin, left == 0 ? 0 : left);
}

/** Start a run. */
static bool start_run(struct column_breaks *b, int y)
{
	struct run_state *list, *r;
	int size;

	if (b->run >= b->size) {
		size = b->size + 8;
		list = realloc(b->runs, size * sizeof(*list));
		if (list == NULL)
			return false;
		memset(list + b->size, 0, (size - b->size) * sizeof(*list));
		b->runs = list;
		b->size = size;
	}
	r = &b->runs[b->run];
	r->start = r->end = r->piece = y;
	r->tallest = 0;
	r->reach = y;
	r->shortage = INT_MAX;
	r->piece_count = 0;
	r->spanner = NULL;
	return true;
}

/* exported function documented in html/columns.h */
bool columns_end_run(html_content *content, int y, struct box *spanner)
{
	struct column_breaks *b = content->breaks;
	struct run_state *r = current_run(content);

	r->end = max(y, r->start);
	r->spanner = spanner;
	if (r->piece_count < (int) (sizeof(r->pieces) / sizeof(*r->pieces)))
		r->pieces[r->piece_count++] = r->end - r->piece;
	if (spanner == NULL)
		return true;
	spanner->holder = b->box;
	spanner->x = spanner->y = 0;
	spanner->height = 0;
	b->run++;
	return start_run(b, r->end);
}

/* exported function documented in html/columns.h */
void columns_join_lines(struct box *container)
{
	struct column_gaps *g = container->gaps;
	struct box *b, *end;
	int i, gap = 0;

	if (g == NULL)
		return;
	for (i = 0; i < g->count; i++) {
		gap += g->moved[i].gap;
		end = i + 1 < g->count ? g->moved[i + 1].line : NULL;
		for (b = g->moved[i].line; b != NULL && b != end; b = b->next)
			b->y -= gap;
	}
	container->height -= gap;
	talloc_free(g);
	container->gaps = NULL;
}

/** Get the first box of the next line. */
static struct box *next_line(struct box *b)
{
	for (b = b->next; b != NULL && (b->flags & NEW_LINE) == 0; b = b->next)
		;
	return b;
}

/** Get the top of a line, from its container. */
static int line_top(const struct box *line, const struct box *end)
{
	const struct box *b;
	int top = INT_MAX;

	for (b = line; b != end; b = b->next)
		if (b->type != BOX_FLOAT_LEFT && b->type != BOX_FLOAT_RIGHT)
			top = min(top, b->y - b->padding[TOP] * (b->type ==
					BOX_INLINE) - b->border[TOP].width);
	return top == INT_MAX ? line->y : top;
}

/**
 * Find the line that has to start the next column.
 *
 * \param i       the first line that does not fit
 * \param since   the first line of the column
 * \param count   number of lines
 * \param style   style of the block with the lines
 */
static int first_moved_line(int i, int since, int count,
		const css_computed_style *style)
{
	int32_t orphans = INTTOFIX(2), widows = INTTOFIX(2);

	if (style != NULL) {
		css_computed_orphans(style, &orphans);
		css_computed_widows(style, &widows);
	}
	orphans = FIXTOINT(orphans);
	widows = FIXTOINT(widows);
	if (count - i < widows && count - widows > since)
		i = count - widows;
	if (since == 0 && i < orphans)
		i = 0;
	return i;
}

/** Get how far a place is from the end of its column. */
static int left_in_column(const struct run_state *r, int y)
{
	int at = y > r->start && r->height > 0 ? (y - r->start) % r->height : 0;

	return at == 0 ? 0 : r->height - at;
}

/** Move the lines of an inline container by the gaps before them. */
static void move_lines(struct column_gaps *g)
{
	struct box *b, *end;
	int i, gap = 0;

	for (i = 0; i < g->count; i++) {
		gap += g->moved[i].gap;
		end = i + 1 < g->count ? g->moved[i + 1].line : NULL;
		for (b = g->moved[i].line; b != NULL && b != end; b = b->next)
			b->y += gap;
	}
}

/** Move the floats of an inline container that a break would cut. */
static void break_floats(html_content *content, struct box *container)
{
	struct box *b;

	for (b = container->children; b != NULL; b = b->next)
		if (b->type == BOX_FLOAT_LEFT || b->type == BOX_FLOAT_RIGHT)
			b->y += columns_gap(content, b->children != NULL &&
					is_whole(b->children) ? b->children : b,
					b->y, 0, 0);
}

/* exported function documented in html/columns.h */
int columns_break_lines(html_content *content, struct box *container, int y,
		int before, int after)
{
	struct column_gaps *g = NULL;
	struct box *b, *line, **lines;
	int count = 0, i, moved, gap, total = 0, since = 0, *tops, lead = 0;

	if (content->breaks->keep != NULL)
		return 0;
	for (line = container->children; line != NULL; line = next_line(line))
		count++;
	lines = malloc((count + 1) * sizeof(*lines));
	tops = malloc((count + 1) * sizeof(*tops));
	if (container->height > 0 && lines != NULL && tops != NULL)
		g = talloc_size(container, sizeof(*g) + count *
				sizeof(*g->moved));
	if (g == NULL) {
		free(lines);
		free(tops);
		break_floats(content, container);
		return 0;
	}
	i = 0;
	for (line = container->children; line != NULL; line = b) {
		b = next_line(line);
		lines[i] = line;
		tops[i++] = max(line_top(line, b), 0);
	}
	tops[count] = container->height;
	g->count = 0;
	for (i = 0; i < count; i++) {
		gap = whole_gap(content, y + tops[i] + total,
				tops[i + 1] - tops[i], i == 0 ? before +
				tops[0] : 0, i == count - 1 ? after : 0);
		if (gap == 0)
			continue;
		moved = first_moved_line(i, since, count,
				container->parent->style);
		if (moved == 0) {
			if (lead == 0 && columns_at_start(content, y - before)
					== false) {
				lead = total = left_in_column(
						current_run(content), y);
				since = i = 0;
				if (lead > 0)
					continue;
				total = lead = left_in_column(
						current_run(content),
						y - before);
				continue;
			}
			moved = i;
			if (i == 0)
				continue;
		}
		gap = left_in_column(current_run(content), y + tops[moved] +
				total);
		if (gap == 0) {
			moved = i;
			gap = left_in_column(current_run(content), y +
					tops[i] + total);
		}
		g->moved[g->count].line = lines[moved];
		g->moved[g->count++].gap = gap;
		total += gap;
		since = i = moved;
	}
	free(lines);
	free(tops);
	if (g->count == 0) {
		talloc_free(g);
	} else {
		move_lines(g);
		container->height += total - lead;
		container->gaps = g;
	}
	break_floats(content, container);
	return lead;
}

/* exported function documented in html/columns.h */
void columns_keep(html_content *content, struct box *box, int y)
{
	struct column_breaks *b = content->breaks;
	uint8_t value;
	int i;

	if (b == NULL || b->keep != NULL || box->style == NULL)
		return;
	value = css_computed_break_inside(box->style);
	if (value != CSS_BREAK_INSIDE_AVOID &&
			value != CSS_BREAK_INSIDE_AVOID_COLUMN)
		return;
	for (i = 0; i < b->tall_count; i++)
		if (b->tall[i] == box)
			return;
	b->keep = box;
	b->keep_y = y;
}

/* exported function documented in html/columns.h */
int columns_kept(html_content *content, struct box *box, int y, int before,
		int after)
{
	struct column_breaks *b = content->breaks;
	struct box **list;
	int gap, height;

	if (b == NULL || b->keep != box)
		return 0;
	b->keep = NULL;
	gap = whole_gap(content, b->keep_y, y - b->keep_y, before, after);
	height = current_run(content)->height;
	if (height != 0 && y - b->keep_y > height) {
		list = realloc(b->tall, (b->tall_count + 1) * sizeof(*list));
		if (list == NULL)
			return gap;
		b->tall = list;
		list[b->tall_count++] = box;
		b->again = true;
	}
	return gap;
}

/** Get the first guess for the height of the columns of a run. */
static int guess_height(const struct run_state *r, int count)
{
	int use[16], i, best, left = count - r->piece_count, height = 1;

	for (i = 0; i < r->piece_count; i++)
		use[i] = 1;
	while (left-- > 0) {
		best = 0;
		for (i = 1; i < r->piece_count; i++)
			if (r->pieces[i] * use[best] > r->pieces[best] * use[i])
				best = i;
		use[best]++;
	}
	for (i = 0; i < r->piece_count; i++)
		height = max(height, (r->pieces[i] + use[i] - 1) / use[i]);
	return max(height, r->tallest);
}

/** Get how many columns a run needs. */
static int needed_columns(const struct run_state *r)
{
	int end = r->spanner == NULL ? max(r->end, r->reach) : r->end;

	return r->height <= 0 || end <= r->start ? 1 :
			(end - r->start + r->height - 1) / r->height;
}

/** Lay out the strip once with the heights that are known. */
static bool layout_strip(struct box *block, int viewport_height,
		html_content *content)
{
	struct column_breaks *b = content->breaks;

	b->run = 0;
	b->keep = NULL;
	return start_run(b, block->padding[TOP]) &&
			layout_block_context(block, viewport_height, content);
}

/** Lay out a box that goes across all columns, below the ones above it. */
static bool layout_spanner(struct box *block, struct box *box, int *y,
		int *margin, int viewport_height, html_content *content)
{
	if (layout_alone(box, block, viewport_height, content) == false)
		return false;
	*y += max(*margin, box->margin[TOP]);
	box->x = block->padding[LEFT] + box->margin[LEFT] +
			box->border[LEFT].width;
	box->y = block->padding[TOP] + *y + box->border[TOP].width;
	*y += box->border[TOP].width + box->padding[TOP] + box->height +
			box->padding[BOTTOM] + box->border[BOTTOM].width;
	*margin = box->margin[BOTTOM];
	return true;
}

/** Keep the runs, and put the boxes between them in their places. */
static bool place_runs(struct box *block, struct column_breaks *b,
		int viewport_height, html_content *content, int *height)
{
	struct box_columns *c = block->multicol;
	struct run_state *r;
	int i, y = 0, margin = 0;

	talloc_free(c->runs);
	c->runs = talloc_array(c, struct column_run, b->run + 1);
	if (c->runs == NULL)
		return false;
	c->run_count = b->run + 1;
	for (i = 0; i <= b->run; i++) {
		r = &b->runs[i];
		if (r->end > r->start) {
			y += margin;
			margin = 0;
		}
		c->runs[i].start = r->start;
		c->runs[i].end = r->end;
		c->runs[i].y = block->padding[TOP] + y;
		c->runs[i].height = r->height;
		c->runs[i].count = needed_columns(r);
		c->runs[i].spanner = r->spanner;
		if (r->end > r->start)
			y += r->height;
		if (r->spanner != NULL && layout_spanner(block, r->spanner, &y,
				&margin, viewport_height, content) == false)
			return false;
	}
	*height = y + margin;
	return true;
}

/**
 * Give the runs better heights.
 *
 * \param c      the runs with their places
 * \param top    top of the first run
 * \param limit  height for all runs, or INT_MAX
 * \param fill   whether the last run is not balanced
 * \param round  number of the round, later ones take larger steps
 */
static bool change_heights(struct column_breaks *b, const struct box_columns *c,
		int top, int limit, bool fill, int round)
{
	struct run_state *r;
	bool changed = false;
	int i, before, extra, count, room = INT_MAX;

	for (i = 0; i <= b->run; i++) {
		r = &b->runs[i];
		before = r->height;
		if (limit != INT_MAX)
			room = max(1, limit - (c->runs[i].y - top));
		count = max(c->count, r->piece_count);
		if (fill && r->spanner == NULL) {
			r->height = room;
			r->filled = true;
		} else if (r->filled) {
			r->height = 0;
			r->filled = false;
		} else if (r->height == 0) {
			r->height = guess_height(r, c->count);
		} else if (needed_columns(r) > count) {
			extra = ((r->spanner == NULL ? max(r->end, r->reach) :
					r->end) - r->start - count * r->height +
					count - 1) / count;
			r->height += max(1 + round / 4, round < 12 ?
					min(extra, r->shortage) : extra);
		}
		r->height = min(r->height, room);
		changed |= r->height != before;
	}
	return changed;
}

/* exported function documented in html/columns.h */
bool columns_layout(struct box *block, int viewport_height,
		html_content *content, int *used)
{
	struct column_breaks b = { .box = block }, *outer = content->breaks;
	struct box_columns *c = block->multicol;
	int width = block->width, height = block->height, limit = INT_MAX;
	int count, wanted, most, i;
	bool fill, ok = false;

	if (c == NULL)
		c = block->multicol = talloc_zero(block, struct box_columns);
	if (c == NULL)
		return false;
	c->gap = get_gap(content, block, width);
	get_wanted(content, block, &count, &wanted);
	if (wanted != 0) {
		most = max(1, (width + c->gap) / (wanted + c->gap));
		count = count == 0 ? most : min(count, most);
	}
	c->box = block;
	c->frame = layout_frame;
	c->count = count;
	c->space = width;
	c->left = block->padding[LEFT];
	c->width = max(0, (width - (count - 1) * c->gap) / count);
	c->from_right = css_computed_direction(block->style) ==
			CSS_DIRECTION_RTL;
	if (height != AUTO)
		limit = height;
	limit = min(limit, layout_columns_limit(content, block));
	fill = limit != INT_MAX && css_computed_column_fill(block->style) ==
			CSS_COLUMN_FILL_AUTO;

	content->breaks = &b;
	block->width = c->width;
	if (start_run(&b, 0) == false)
		goto out;
	b.runs[0].filled = fill;
	if (fill)
		b.runs[0].height = max(1, limit);
	for (i = 0; ; i++) {
		b.again = false;
		block->height = height;
		if (layout_strip(block, viewport_height, content) == false)
			goto out;
		content->breaks = NULL;
		block->width = width;
		block->height = height;
		if (place_runs(block, &b, viewport_height, content, used) ==
				false)
			goto out;
		if (i >= (outer != NULL ? MAX_INNER_ROUNDS : MAX_ROUNDS) ||
				(change_heights(&b, c, block->padding[TOP],
				limit, fill, i) == false &&
				b.again == false))
			break;
		content->breaks = &b;
		block->width = c->width;
	}
	ok = true;
out:
	content->breaks = outer;
	block->width = width;
	free(b.runs);
	free(b.tall);
	return ok;
}
