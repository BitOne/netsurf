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
 * HTML layout implementation: display: grid.
 *
 * A grid container has the box type of a flex container, as both hold the same
 * boxes. The layout finds the lines of the grid, gives each item its cells,
 * finds the widths of the columns, lays out the items to find the heights of
 * the rows, and places the items.
 *
 * See CSS Grid Layout Module Level 1. Section numbers below are from there.
 */

#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "utils/log.h"
#include "utils/talloc.h"
#include "utils/utils.h"

#include "netsurf/content.h"
#include "content/content_protected.h"
#include "content/hlcache.h"
#include "css/value.h"
#include "html/box.h"
#include "html/html.h"
#include "html/private.h"
#include "html/box_inspect.h"
#include "html/form_internal.h"
#include "html/layout_align.h"
#include "html/layout_baseline.h"
#include "html/layout_contain.h"
#include "html/layout_place.h"
#include "html/layout_internal.h"
#include "html/layout_turn.h"

/** Most items of a grid whose heights are looked for before the layout */
#define FIXED_ITEMS 200
/** Farthest line from the first one that a style can ask for */
#define LINE_LIMIT 10000

/** Index of what belongs to columns and to rows */
enum { COLUMNS, ROWS };

/** What sets a side of the size of a track */
enum size_kind {
	SIZE_LENGTH,
	SIZE_AUTO,
	SIZE_MIN_CONTENT,
	SIZE_MAX_CONTENT,
	SIZE_FLEX
};

/** A row or a column */
struct track {
	enum size_kind min_kind;
	enum size_kind max_kind;
	float min;
	float max; /**< length or flex factor */
	float fit; /**< limit of fit-content(), or -1 */
	bool collapsed; /**< an empty track of repeat(auto-fit) */

	float base;
	float limit;
	float planned;
	float extra;
	bool frozen;
	bool endless; /**< the limit can grow more in the next step */
};

/** A name of a line */
struct line_name {
	const char *name;
	int length;
	const char *suffix; /**< "-start" or "-end" for areas, or "" */
	int line;
};

/** How free space is shared between tracks */
enum share {
	SHARE_START,
	SHARE_END,
	SHARE_CENTER,
	SHARE_BETWEEN,
	SHARE_AROUND,
	SHARE_EVENLY,
	SHARE_STRETCH
};

/** Rows or columns of a grid */
struct axis {
	struct track *track;
	int count;
	int alloc;
	int before; /**< number of tracks before the explicit ones */
	int explicit; /**< number of explicit tracks */
	int fit_first; /**< first explicit track of repeat(auto-fit) */
	int fit_end; /**< track behind the last one of it */

	struct line_name *name;
	int name_count;
	int name_alloc;

	float available; /**< space for the tracks, or -1 if it is not known */
	bool percent; /**< a size depends on the space */
	float gap;
	enum share share;
	float *start; /**< start of each track */

	bool sub; /**< the tracks are those of the grid outside */
	bool flipped; /**< they are in the other direction there */
	bool placed; /**< the tracks have their sizes and starts */
	bool given; /**< a subgrid has these from the grid outside */
	int own_names; /**< number of names from the style of the grid */
};

/** How an item is placed in its area */
enum place {
	PLACE_START,
	PLACE_CENTER,
	PLACE_END,
	PLACE_BASELINE,
	PLACE_LAST_BASELINE,
	PLACE_STRETCH,
	PLACE_NORMAL
};

/** A grid item */
struct grid_item {
	struct box *box;
	int32_t order;
	int wanted; /**< known layout to place the descendants for, or -1 */
	bool definite[2]; /**< the style gives the lines */
	int start[2];
	int span[2];
	enum place place[2];
	float least[2]; /**< minimum contribution */
	float min[2]; /**< min-content contribution */
	float max[2]; /**< max-content contribution */
	int shift[2]; /**< space before the item, or after it for items at the
		       * end, to align the baseline */
	int baseline[2]; /**< from the same edge as the shift */
	bool at_end[2]; /**< shares its baseline with items at the end */
};

/** What an item, or an item of a subgrid, wants from the tracks of an axis */
struct wish {
	int start;
	int span;
	float least; /**< minimum contribution */
	float min; /**< min-content contribution */
	float max; /**< max-content contribution */
	int baseline; /**< from the start of the first track, or from the end
			of the last one, or INT_MIN */
	bool last; /**< it is the last baseline */
};

/** Reason for a layout without a known size */
enum constraint {
	WANT_NONE,
	WANT_MIN_CONTENT,
	WANT_MAX_CONTENT
};

/** Grid layout context */
struct grid_ctx {
	html_content *content;
	const css_unit_ctx *unit;
	struct box *grid;
	struct axis axis[2];
	struct grid_item *item;
	int item_count;
	bool by_column; /**< grid-auto-flow: column */
	bool dense;
	bool rtl;
	bool failed; /**< there was no memory */

	struct wish *wish[2]; /**< what decides the sizes of the tracks */
	int wish_count[2];
	int wish_alloc[2];
	int *most[2]; /**< first and last baseline of each track, or NULL */

	unsigned char **cell; /**< used cells, for each line of the flow */
	int cell_lines;
	int cell_width; /**< cells of a line, there is a bit for each */
};

/** A grid whose subgrid is looked at */
struct outer {
	const struct grid_ctx *ctx;
	const struct grid_item *item; /**< the subgrid */
	struct outer *next; /**< another one further out */
};

/** The grids around the subgrid that is laid out now, the nearest first */
static struct outer *outers;

/** The line of one side of an item, as the style gives it */
struct line_spec {
	enum { LINE_AUTO, LINE_NUMBER, LINE_SPAN } kind;
	int number;
	const char *name;
	int length;
};

/* exported function documented in html/layout_internal.h */
bool lh__box_is_grid(const struct box *b)
{
	uint8_t display;

	if (lh__box_is_flex_container(b) == false || b->style == NULL)
		return false;
	display = css_computed_display(b->style, false);
	return display == CSS_DISPLAY_GRID || display == CSS_DISPLAY_INLINE_GRID;
}

static void create(struct grid_ctx *ctx, const css_unit_ctx *unit,
		struct box *grid, float width, float height);
static void find_items(struct grid_ctx *ctx);
static float area_size(const struct grid_ctx *ctx,
		const struct grid_item *item, int a);
static void area_edges(const struct grid_ctx *ctx,
		const struct grid_item *item, int a, int edge[2]);
static void list_wishes(struct grid_ctx *ctx, int a);

/** Round to a whole pixel, halves go to the right or to the bottom. */
static float to_pixel(float at)
{
	return floorf(at + 0.5f);
}

/** Get the text of a value, or NULL for the initial value. */
static const char *text_of(lwc_string *s)
{
	return s == NULL ? NULL : lwc_string_data(s);
}

/** Add a name for a line. */
static void add_name(struct grid_ctx *ctx, struct axis *axis, const char *name,
		int length, const char *suffix, int line)
{
	struct line_name *list = axis->name;

	if (axis->name_count == axis->name_alloc) {
		list = realloc(list, (axis->name_alloc * 2 + 8) *
				sizeof(*list));
		if (list == NULL) {
			ctx->failed = true;
			return;
		}
		axis->name = list;
		axis->name_alloc = axis->name_alloc * 2 + 8;
	}
	list += axis->name_count++;
	list->name = name;
	list->length = length;
	list->suffix = suffix;
	list->line = line;
}

/** Add a track at the end of an axis. */
static struct track *add_track(struct grid_ctx *ctx, struct axis *axis)
{
	struct track *list = axis->track;

	if (axis->count == axis->alloc) {
		list = realloc(list, (axis->alloc * 2 + 8) * sizeof(*list));
		if (list == NULL) {
			ctx->failed = true;
			return NULL;
		}
		axis->track = list;
		axis->alloc = axis->alloc * 2 + 8;
	}
	memset(&list[axis->count], 0, sizeof(*list));
	list[axis->count].fit = -1;
	return &list[axis->count++];
}

/** Read one side of the size of a track. */
static enum size_kind read_side(struct grid_ctx *ctx, struct axis *axis,
		const char **text, float *value)
{
	struct css_amount amount;

	*value = 0;
	if (css_value_word(text, "auto"))
		return SIZE_AUTO;
	if (css_value_word(text, "min-content"))
		return SIZE_MIN_CONTENT;
	if (css_value_word(text, "max-content"))
		return SIZE_MAX_CONTENT;
	if (css_amount_read(text, ctx->grid->style, ctx->unit,
			max(axis->available, 0), &amount) == false) {
		*text += strlen(*text);
		return SIZE_AUTO;
	}
	*value = max(amount.value, 0);
	if (amount.percent)
		axis->percent = true;
	if (amount.percent && axis->available < 0)
		return SIZE_AUTO;
	return amount.kind == CSS_AMOUNT_FLEX ? SIZE_FLEX : SIZE_LENGTH;
}

/** Read the size of a track. */
static void read_track(struct grid_ctx *ctx, struct axis *axis,
		const char **text, struct track *t)
{
	struct css_amount amount;

	if (css_value_function(text, "minmax")) {
		t->min_kind = read_side(ctx, axis, text, &t->min);
		css_value_take(text, ',');
		t->max_kind = read_side(ctx, axis, text, &t->max);
		css_value_take(text, ')');
	} else if (css_value_function(text, "fit-content")) {
		t->min_kind = SIZE_AUTO;
		t->max_kind = SIZE_MAX_CONTENT;
		if (css_amount_read(text, ctx->grid->style, ctx->unit,
				max(axis->available, 0), &amount) &&
				(amount.percent == false ||
				axis->available >= 0))
			t->fit = max(amount.value, 0);
		if (amount.percent)
			axis->percent = true;
		css_value_take(text, ')');
	} else {
		t->max_kind = t->min_kind = read_side(ctx, axis, text,
				&t->max);
		t->min = t->max;
		if (t->min_kind == SIZE_FLEX) {
			t->min_kind = SIZE_AUTO;
			t->min = 0;
		}
	}
}

/** Read one list of names for a line. */
static bool read_name_list(struct grid_ctx *ctx, struct axis *axis,
		const char **text, int line)
{
	int length;

	if (css_value_take(text, '[') == false)
		return false;
	while (**text != ']' && **text != '\0') {
		length = strcspn(*text, " ]");
		if (line >= 0)
			add_name(ctx, axis, *text, length, "", line);
		*text += length;
		while (**text == ' ')
			(*text)++;
	}
	css_value_take(text, ']');
	return true;
}

/** Read the names of a line. */
static void read_names(struct grid_ctx *ctx, struct axis *axis,
		const char **text)
{
	while (read_name_list(ctx, axis, text, axis->count))
		;
}

/** Size of a track of an automatic repeat, which has a length. */
static float fixed_size(const struct track *t)
{
	if (t->max_kind == SIZE_LENGTH)
		return max(t->max, t->min_kind == SIZE_LENGTH ? t->min : 0);
	return t->min;
}

/**
 * Read a list of tracks.
 *
 * \param ctx     Grid layout context
 * \param axis    Axis to fill in
 * \param text    Value of grid-template-columns or grid-template-rows
 * \param times   How often an automatic repeat is repeated
 * \param inside  Updated to the number of tracks in it, 0 if there is none
 * \param size    Updated to the size of these tracks
 */
static void read_tracks(struct grid_ctx *ctx, struct axis *axis,
		const char *text, int times, int *inside, float *size)
{
	const char *body;
	bool automatic, fit;
	int count, i, first;
	struct track *t;

	axis->count = axis->name_count = 0;
	axis->fit_first = axis->fit_end = 0;
	*inside = 0;
	*size = 0;
	while (*text != '\0' && ctx->failed == false) {
		read_names(ctx, axis, &text);
		if (*text == '\0')
			break;
		if (css_value_function(&text, "repeat") == false) {
			t = add_track(ctx, axis);
			if (t != NULL)
				read_track(ctx, axis, &text, t);
			continue;
		}
		fit = css_value_word(&text, "auto-fit");
		automatic = fit || css_value_word(&text, "auto-fill");
		count = automatic ? times : strtol(text, (char **)&text, 10);
		css_value_take(&text, ',');
		body = text;
		first = axis->count;
		for (i = 0; i < max(count, 1) && ctx->failed == false; i++) {
			text = body;
			while (*text != ')' && *text != '\0') {
				read_names(ctx, axis, &text);
				if (*text == ')' || *text == '\0')
					break;
				t = add_track(ctx, axis);
				if (t == NULL)
					break;
				read_track(ctx, axis, &text, t);
			}
			if (automatic && i == 0) {
				*inside = axis->count - first;
				for (count = first; count < axis->count;
						count++)
					*size += fixed_size(
							&axis->track[count]);
				count = times;
			}
			if (axis->count >= LINE_LIMIT)
				break;
		}
		if (fit) {
			axis->fit_first = first;
			axis->fit_end = axis->count;
		}
		css_value_take(&text, ')');
	}
}

/** Read the tracks of an axis, and find how often a repeat is repeated. */
static void read_template(struct grid_ctx *ctx, struct axis *axis,
		const char *text, float least, float most)
{
	float space = axis->available >= 0 ? axis->available : most;
	float size, others = 0, each;
	int inside, times = 1, i;

	if (text == NULL)
		return;
	read_tracks(ctx, axis, text, 1, &inside, &size);
	if (inside == 0 || ctx->failed)
		return;
	for (i = 0; i < axis->count; i++)
		others += fixed_size(&axis->track[i]);
	others += (axis->count - 1) * axis->gap;
	each = max(size, 1) + inside * axis->gap;
	if (space >= 0)
		times = 1 + max(0, (int)floorf((space - others) / each +
				0.0001f));
	else if (least > others)
		times = 1 + (int)ceilf((least - others) / each - 0.0001f);
	if (times > 1)
		read_tracks(ctx, axis, text, min(times, LINE_LIMIT / inside),
				&inside, &size);
}

/** Read the names of areas, and add the lines around them. */
static void read_areas(struct grid_ctx *ctx, const char *text, int size[2])
{
	const char *p, *q;
	int row = 0, column, length, i, at, last;
	struct axis *columns = &ctx->axis[COLUMNS], *rows = &ctx->axis[ROWS];
	bool known;

	size[COLUMNS] = size[ROWS] = 0;
	for (p = text; p != NULL && (p = strchr(p, '"')) != NULL; row++) {
		p++;
		for (column = 0; *p != '"' && *p != '\0'; column = last) {
			length = strcspn(p, " \"");
			last = column;
			for (q = p; strncmp(q, p, length) == 0 &&
					strcspn(q, " \"") == (size_t)length;
					last++) {
				q += length;
				if (*q == ' ')
					q++;
			}
			known = *p == '.';
			for (i = 0; i < rows->name_count && !known; i++) {
				if (rows->name[i].suffix[0] == '\0' ||
						rows->name[i].length !=
						length ||
						memcmp(rows->name[i].name, p,
						length) != 0)
					continue;
				known = true;
				at = i + (rows->name[i].suffix[1] == 's');
				rows->name[at].line = row + 1;
			}
			if (known == false) {
				add_name(ctx, rows, p, length, "-start", row);
				add_name(ctx, rows, p, length, "-end",
						row + 1);
				add_name(ctx, columns, p, length, "-start",
						column);
				add_name(ctx, columns, p, length, "-end",
						last);
			}
			p = q;
		}
		size[COLUMNS] = column;
		p++;
	}
	size[ROWS] = row;
}

/** Read the size of a gap. */
static float read_gap(struct grid_ctx *ctx, int a, float available)
{
	const css_computed_style *style = ctx->grid->style;
	css_fixed value = 0;
	css_unit unit = CSS_UNIT_PX;
	bool set = a == COLUMNS ? css_computed_column_gap(style, &value,
			&unit) == CSS_COLUMN_GAP_SET :
			css_computed_row_gap(style, &value, &unit) ==
			CSS_ROW_GAP_SET;

	if (set == false)
		return 0;
	if (css_unit_has_percent(value, unit)) {
		ctx->axis[a].percent = true;
		return max(0.f, FIXTOFLT(css_unit_len2device_px_of(style,
				ctx->unit, value, unit,
				FLTTOFIX(max(0.f, available)))));
	}
	return FIXTOFLT(css_unit_len2device_px(style, ctx->unit, value, unit));
}

/** Read how free space is shared between tracks. */
static enum share read_share(const struct grid_ctx *ctx, int a)
{
	if (a == ROWS) {
		switch (css_computed_align_content(ctx->grid->style)) {
		case CSS_ALIGN_CONTENT_FLEX_END:
		case CSS_ALIGN_CONTENT_END:
		case CSS_ALIGN_CONTENT_LAST_BASELINE:
			return SHARE_END;
		case CSS_ALIGN_CONTENT_CENTER:
			return SHARE_CENTER;
		case CSS_ALIGN_CONTENT_SPACE_BETWEEN:
			return SHARE_BETWEEN;
		case CSS_ALIGN_CONTENT_SPACE_AROUND:
			return SHARE_AROUND;
		case CSS_ALIGN_CONTENT_SPACE_EVENLY:
			return SHARE_EVENLY;
		case CSS_ALIGN_CONTENT_STRETCH:
		case CSS_ALIGN_CONTENT_NORMAL:
			return SHARE_STRETCH;
		default:
			return SHARE_START;
		}
	}
	switch (css_computed_justify_content(ctx->grid->style)) {
	case CSS_JUSTIFY_CONTENT_FLEX_END:
	case CSS_JUSTIFY_CONTENT_END:
		return SHARE_END;
	case CSS_JUSTIFY_CONTENT_LEFT:
		return ctx->rtl ? SHARE_END : SHARE_START;
	case CSS_JUSTIFY_CONTENT_RIGHT:
		return ctx->rtl ? SHARE_START : SHARE_END;
	case CSS_JUSTIFY_CONTENT_CENTER:
		return SHARE_CENTER;
	case CSS_JUSTIFY_CONTENT_SPACE_BETWEEN:
		return SHARE_BETWEEN;
	case CSS_JUSTIFY_CONTENT_SPACE_AROUND:
		return SHARE_AROUND;
	case CSS_JUSTIFY_CONTENT_SPACE_EVENLY:
		return SHARE_EVENLY;
	case CSS_JUSTIFY_CONTENT_STRETCH:
	case CSS_JUSTIFY_CONTENT_NORMAL:
		return SHARE_STRETCH;
	default:
		return SHARE_START;
	}
}

/**
 * Get a length of a style as a length of the content box.
 *
 * \param ctx   Grid layout context
 * \param b     Box the length belongs to, with its padding and border
 * \param a     Axis of the length
 * \param set   Whether the style has the length
 * \param value Value from the style
 * \param unit  Unit from the style
 * \param base  What 100% stands for, or -1 if it is not known
 * \return the length, or -1 if there is none
 */
static int content_length(const struct grid_ctx *ctx, const struct box *b,
		int a, bool set, css_fixed value, css_unit unit, float base)
{
	enum box_side first = a == COLUMNS ? LEFT : TOP;
	enum box_side last = a == COLUMNS ? RIGHT : BOTTOM;
	int length;

	if (set == false || (css_unit_has_percent(value, unit) && base < 0))
		return -1;
	if (css_unit_has_percent(value, unit))
		length = FIXTOINT(css_unit_len2device_px_of(b->style,
				ctx->unit, value, unit, FLTTOFIX(base)));
	else
		length = FIXTOINT(css_unit_len2device_px(b->style, ctx->unit,
				value, unit));
	if (css_computed_box_sizing(b->style) == CSS_BOX_SIZING_BORDER_BOX)
		length -= b->padding[first] + b->border[first].width +
				b->padding[last] + b->border[last].width;
	else
		length -= layout_bar(b, first) + layout_bar(b, last);
	return max(length, 0);
}

/** Whether a limit of a width is a keyword with a known size. */
static bool is_width_word(const struct box *b, uint8_t type, float base)
{
	return type >= CSS_MIN_WIDTH_MIN_CONTENT &&
			(base >= 0 || type != CSS_MIN_WIDTH_STRETCH) &&
			b->max_width != UNKNOWN_MAX_WIDTH;
}

/** Get the size, the smallest and the largest size of a box, -1 for none. */
static void find_limits(const struct grid_ctx *ctx, const struct box *b, int a,
		float base, int *size, int *least, int *most)
{
	const css_computed_style *style = b->style;
	css_fixed value = 0;
	css_unit unit = CSS_UNIT_PX;
	uint8_t type;
	bool set;

	if (a == COLUMNS) {
		type = css_computed_width_px(style, ctx->unit, base < 0 ? -1 :
				(int)base, size);
		if (type == CSS_WIDTH_SET)
			*size = content_length(ctx, b, a, true, INTTOFIX(*size),
					CSS_UNIT_PX, base);
		else if (type != CSS_WIDTH_AUTO && (base >= 0 ||
				type != CSS_WIDTH_STRETCH) &&
				b->max_width != UNKNOWN_MAX_WIDTH)
			*size = layout_content_width(ctx->unit, b, type,
					base < 0 ? INT_MAX / 2 : (int)base);
		else
			*size = -1;
		type = ns_computed_min_width(style, &value, &unit);
		*least = is_width_word(b, type, base) ?
				layout_content_width(ctx->unit, b, type,
				base < 0 ? INT_MAX / 2 : (int)base) :
				content_length(ctx, b, a, type ==
				CSS_MIN_WIDTH_SET, value, unit, base);
		type = css_computed_max_width(style, &value, &unit);
		if (is_width_word(b, type, base)) {
			*most = layout_content_width(ctx->unit, b, type,
					base < 0 ? INT_MAX / 2 : (int)base);
			return;
		}
		set = type == CSS_MAX_WIDTH_SET;
	} else {
		type = css_computed_height(style, &value, &unit);
		*size = type == CSS_HEIGHT_STRETCH && base >= 0 ?
				layout_stretch_height(ctx->unit, b, 0, base) :
				content_length(ctx, b, a, type ==
				CSS_HEIGHT_SET, value, unit, base);
		set = ns_computed_min_height(style, &value, &unit) ==
				CSS_MIN_HEIGHT_SET;
		*least = content_length(ctx, b, a, set, value, unit, base);
		set = css_computed_max_height(style, &value, &unit) ==
				CSS_MAX_HEIGHT_SET;
	}
	*most = content_length(ctx, b, a, set, value, unit, base);
}

/** Keep a size between the smallest and the largest one. */
static int keep_between(int size, int least, int most)
{
	if (most >= 0 && size > most)
		size = most;
	return size < least ? least : size;
}

/** Find the width that the style of a box gives its content, or -1. */
static int definite_width(const css_unit_ctx *unit, const struct box *b)
{
	int width, base;

	while (b != NULL && (b->type == BOX_INLINE_CONTAINER ||
			lh__box_is_float_box(b)))
		b = b->parent;
	if (b == NULL || b->style == NULL || css_computed_width_px(b->style,
			unit, 0, &width) != CSS_WIDTH_SET)
		return -1;
	if (width == 0) {
		base = definite_width(unit, b->parent);
		if (base < 0)
			return -1;
		css_computed_width_px(b->style, unit, base, &width);
	}
	layout_handle_box_sizing(unit, b, 0, true, &width);
	return width;
}

/**
 * Find what the percentages of the size of a grid container are for.
 *
 * \return the size, or -1 if it is not known
 */
static float container_base(const struct grid_ctx *ctx, int a)
{
	const struct box *grid = ctx->grid;
	int height;

	if (a == COLUMNS)
		return definite_width(ctx->unit, grid->parent);
	height = layout_height_base(grid, grid->float_container, -1);
	return height == AUTO ? -1 : height;
}

/** Destroy a grid layout context. */
static void destroy(struct grid_ctx *ctx)
{
	int i;

	free(ctx->most[COLUMNS]);
	free(ctx->most[ROWS]);
	for (i = 0; i < 2; i++) {
		free(ctx->wish[i]);
		free(ctx->axis[i].track);
		free(ctx->axis[i].name);
		free(ctx->axis[i].start);
	}
	for (i = 0; i < ctx->cell_lines; i++)
		free(ctx->cell[i]);
	free(ctx->cell);
	free(ctx->item);
}

/** Get the text of grid-template-columns or grid-template-rows. */
static const char *template_of(const struct box *grid, int a)
{
	return text_of(a == COLUMNS ?
			css_computed_grid_template_columns(grid->style) :
			css_computed_grid_template_rows(grid->style));
}

/** Whether a grid item takes its tracks on an axis from the grid outside. */
static bool is_subgrid(const struct box *b, int a)
{
	const char *text;

	if (b->parent == NULL || lh__box_is_grid(b) == false)
		return false;
	text = template_of(b, a);
	return text != NULL && strncmp(text, "subgrid", 7) == 0 &&
			lh__box_is_grid(b->parent) &&
			lh__box_is_absolute(b) == false &&
			layout_contain_is_root(b) == false &&
			css_computed_container_type(b->style) == NULL;
}

/** Whether a grid item is a subgrid on any axis. */
static bool is_any_subgrid(const struct box *b)
{
	return is_subgrid(b, COLUMNS) || is_subgrid(b, ROWS);
}

/**
 * Read the names behind subgrid.
 *
 * \param ctx    Grid layout context, or NULL to count the lines only
 * \param axis   Axis to add the names to
 * \param text   Value of grid-template-columns or grid-template-rows
 * \param times  How often an automatic repeat is repeated
 * \param each   Updated to the number of lines in the automatic repeat
 * \return the number of lines
 */
static int read_subgrid(struct grid_ctx *ctx, struct axis *axis,
		const char *text, int times, int *each)
{
	const char *body;
	bool automatic;
	int line = 0, count, i, last = ctx == NULL ? -1 : axis->explicit;

	*each = 0;
	text += strlen("subgrid");
	while (*text == ' ')
		text++;
	while (*text != '\0') {
		if (read_name_list(ctx, axis, &text, line <= last ? line :
				-1)) {
			line++;
			continue;
		}
		if (css_value_function(&text, "repeat") == false)
			break;
		automatic = css_value_word(&text, "auto-fill");
		count = automatic ? times : strtol(text, (char **)&text, 10);
		count = min(count, LINE_LIMIT);
		css_value_take(&text, ',');
		body = text;
		for (i = 0; i < max(count, 1); i++) {
			text = body;
			while (read_name_list(ctx, axis, &text, i < count &&
					line <= last ? line : -1)) {
				if (i < count)
					line++;
				if (automatic && i == 0)
					(*each)++;
			}
		}
		css_value_take(&text, ')');
	}
	return line;
}

/** Find how many tracks a subgrid has if its style gives no lines. */
static int subgrid_span(const struct box *b, int a)
{
	int each;

	return max(read_subgrid(NULL, NULL, template_of(b, a), 0, &each) - 1,
			1);
}

/** Get the side of a box where the columns or the rows of a grid start. */
static enum box_side first_side(const struct grid_ctx *ctx, int a)
{
	return a == ROWS ? TOP : ctx->rtl ? RIGHT : LEFT;
}

/** Get the margin, border and padding at a side of a subgrid. */
static int side_edge(const struct box *b, enum box_side side)
{
	return lh__non_auto_margin(b, side) + b->border[side].width +
			b->padding[side];
}

/**
 * Give a subgrid the names of the lines of the grid outside.
 *
 * An area that is only partly in the subgrid ends at the edge of the subgrid.
 */
static void adopt_names(struct grid_ctx *ctx, struct axis *axis,
		const struct axis *from, int first)
{
	const struct line_name *n;
	int i, line, span = axis->count, other;

	for (i = 0; i < from->name_count && ctx->failed == false; i++) {
		n = &from->name[i];
		line = n->line - first;
		if (n->suffix[0] != '\0') {
			other = from->name[i + (n->suffix[1] == 's' ? 1 : -1)].
					line - first;
			if (min(line, other) >= span || max(line, other) <= 0)
				continue;
			line = max(0, min(line, span));
		}
		if (line < 0 || line > span)
			continue;
		if (axis->flipped)
			line = span - line;
		add_name(ctx, axis, n->name, n->length, n->suffix[0] == '\0' ?
				"" : axis->flipped == (n->suffix[1] == 's') ?
				"-end" : "-start", line);
	}
}

/** Give a subgrid the sizes and the places of the tracks outside. */
static void adopt_sizes(struct grid_ctx *ctx, int a,
		const struct grid_ctx *outer, const struct grid_item *item)
{
	struct axis *axis = &ctx->axis[a];
	const struct axis *from = &outer->axis[a];
	enum box_side side = first_side(outer, a);
	int span = item->span[a], first = item->start[a], i, j, edge[2];
	int before = side_edge(ctx->grid, side);
	int after = side_edge(ctx->grid, (side + 2) % 4);
	float half = (axis->gap - from->gap) / 2, start, end, size, low, high;

	area_edges(outer, item, a, edge);
	size = edge[1] - edge[0] - before - after;
	if (outer->most[a] != NULL && axis->flipped == false)
		ctx->most[a] = malloc(2 * span * sizeof(int));
	for (i = 0; i < span; i++) {
		low = i == 0 ? before : half;
		high = i == span - 1 ? after : half;
		start = from->start[first + i] + low - edge[0] - before;
		end = from->start[first + i] + from->track[first + i].base -
				high - edge[0] - before;
		j = axis->flipped ? span - 1 - i : i;
		axis->track[j].base = end - start;
		axis->start[j] = axis->flipped ? size - end : start;
		if (ctx->most[a] == NULL)
			continue;
		for (j = 0; j < 2; j++) {
			ctx->most[a][2 * i + j] = outer->most[a][2 * (first +
					i) + j];
			if (ctx->most[a][2 * i + j] != INT_MIN)
				ctx->most[a][2 * i + j] -= (int)(j == 0 ? low :
						high);
		}
	}
	axis->start[span] = size;
	axis->available = size;
	axis->placed = axis->given = true;
}

/** Give a subgrid the tracks of the grid outside. */
static void adopt_axis(struct grid_ctx *ctx, int a,
		const struct grid_ctx *outer, const struct grid_item *item)
{
	struct axis *axis = &ctx->axis[a];
	const struct axis *from = &outer->axis[a];
	const char *text = template_of(ctx->grid, a);
	int span = item->span[a], first = item->start[a], i, each, lines;
	css_fixed value = 0;
	css_unit unit = CSS_UNIT_PX;
	struct track *t;
	bool set = a == COLUMNS ? css_computed_column_gap(ctx->grid->style,
			&value, &unit) == CSS_COLUMN_GAP_SET :
			css_computed_row_gap(ctx->grid->style, &value, &unit)
			== CSS_ROW_GAP_SET;

	axis->sub = true;
	axis->flipped = a == COLUMNS && ctx->rtl != outer->rtl;
	if (set == false)
		axis->gap = from->gap;
	for (i = 0; i < span; i++) {
		t = add_track(ctx, axis);
		if (t == NULL)
			return;
		*t = from->track[first + (axis->flipped ? span - 1 - i : i)];
	}
	axis->start = calloc(span + 1, sizeof(float));
	if (axis->start == NULL) {
		ctx->failed = true;
		return;
	}
	axis->explicit = span;
	lines = read_subgrid(NULL, NULL, text, 0, &each);
	read_subgrid(ctx, axis, text, each == 0 ? 0 : max(0, (span + 1 -
			lines) / each), &each);
	axis->own_names = axis->name_count;
	adopt_names(ctx, axis, from, first - from->before);
	if (from->placed)
		adopt_sizes(ctx, a, outer, item);
}

/**
 * Find the grid around a subgrid.
 *
 * \param unit   Length conversion context
 * \param grid   Subgrid
 * \param store  Context to fill in if the grid outside is not laid out now,
 *               to be destroyed by the caller
 * \param item   Updated to the item of the subgrid
 * \return the context, or NULL
 */
static const struct grid_ctx *find_outer(const css_unit_ctx *unit,
		const struct box *grid, struct grid_ctx *store,
		const struct grid_item **item)
{
	const struct outer *outer;
	struct box *parent = grid->parent;
	const struct grid_tracks *kept = parent->tracks;
	bool known = kept != NULL && kept->start[0] != NULL;
	struct axis *axis;
	int a, i;

	for (outer = outers; outer != NULL; outer = outer->next) {
		if (outer->item->box == grid) {
			*item = outer->item;
			return outer->ctx;
		}
	}
	create(store, unit, parent, known ? parent->width : -1, known &&
			parent->height != AUTO ? parent->height : -1);
	if (store->failed == false)
		find_items(store);
	for (a = 0; a < 2 && known && store->failed == false; a++) {
		axis = &store->axis[a];
		if (kept->count[a] != axis->count || axis->given)
			continue;
		for (i = 0; i < axis->count; i++) {
			axis->start[i] = kept->start[a][i];
			axis->track[i].base = kept->size[a][i];
		}
		axis->placed = true;
	}
	for (i = 0; i < store->item_count && store->failed == false; i++) {
		*item = &store->item[i];
		if (store->item[i].box == grid)
			return store;
	}
	return NULL;
}

/**
 * Read the explicit grid. See 7.
 *
 * \param ctx      Grid layout context to fill in
 * \param unit     Length conversion context
 * \param grid     Grid container
 * \param width    Width for the columns, or -1
 * \param height   Height for the rows, or -1
 */
static void create(struct grid_ctx *ctx, const css_unit_ctx *unit,
		struct box *grid, float width, float height)
{
	const css_computed_style *style = grid->style;
	const char *flow = text_of(css_computed_grid_auto_flow(style));
	int size, a, areas[2], least, most;
	struct axis *axis;
	const char *text;
	int names, i;
	struct grid_ctx store;
	const struct grid_ctx *outer = NULL;
	const struct grid_item *item = NULL;

	memset(ctx, 0, sizeof(*ctx));
	memset(&store, 0, sizeof(store));
	ctx->unit = unit;
	ctx->grid = grid;
	ctx->rtl = css_computed_direction(style) == CSS_DIRECTION_RTL;
	ctx->by_column = flow != NULL && strstr(flow, "column") != NULL;
	ctx->dense = flow != NULL && strstr(flow, "dense") != NULL;
	if (is_any_subgrid(grid))
		outer = find_outer(unit, grid, &store, &item);
	for (a = 0; a < 2; a++) {
		axis = &ctx->axis[a];
		axis->available = a == COLUMNS ? width : height;
		axis->gap = read_gap(ctx, a, axis->available);
		axis->share = read_share(ctx, a);
		text = template_of(grid, a);
		if (outer != NULL && is_subgrid(grid, a)) {
			adopt_axis(ctx, a, outer, item);
			continue;
		}
		if (text != NULL && strncmp(text, "subgrid", 7) == 0)
			text = NULL;
		if (text == NULL || strstr(text, "auto-fi") == NULL) {
			read_template(ctx, axis, text, 0, -1);
			continue;
		}
		find_limits(ctx, grid, a, container_base(ctx, a), &size,
				&least, &most);
		if (a == COLUMNS && size >= 0)
			size = -1;
		if (a == COLUMNS && width < 0)
			least = max(least, layout_ratio_least(unit, grid));
		read_template(ctx, axis, text, least, size >= 0 ? size :
				most >= 0 ? max(most, least) : -1);
	}
	destroy(&store);
	names = ctx->axis[COLUMNS].name_count;
	a = ctx->axis[ROWS].name_count;
	read_areas(ctx, text_of(css_computed_grid_template_areas(style)),
			areas);
	for (i = names; i < ctx->axis[COLUMNS].name_count &&
			ctx->axis[COLUMNS].sub; i++)
		ctx->axis[COLUMNS].name[i].line = min(ctx->axis[COLUMNS].
				name[i].line, ctx->axis[COLUMNS].explicit);
	for (i = a; i < ctx->axis[ROWS].name_count && ctx->axis[ROWS].sub; i++)
		ctx->axis[ROWS].name[i].line = min(ctx->axis[ROWS].
				name[i].line, ctx->axis[ROWS].explicit);
	for (a = 0; a < 2; a++)
		if (ctx->axis[a].sub == false)
			ctx->axis[a].explicit = max(ctx->axis[a].count, areas[a]);
}

/** Read the line of a side of an item. */
static void read_line(lwc_string *value, struct line_spec *out)
{
	const char *text = text_of(value);
	char *end;

	out->kind = LINE_AUTO;
	out->number = 0;
	out->name = NULL;
	out->length = 0;
	if (text == NULL)
		return;
	out->kind = LINE_NUMBER;
	if (css_value_word(&text, "span"))
		out->kind = LINE_SPAN;
	if ((*text >= '0' && *text <= '9') || (*text == '-' &&
			text[1] >= '0' && text[1] <= '9')) {
		out->number = min(max(strtol(text, &end, 10), -LINE_LIMIT),
				LINE_LIMIT);
		text = end;
		while (*text == ' ')
			text++;
	}
	if (*text != '\0') {
		out->name = text;
		out->length = strlen(text);
	}
}

/** Whether a line has a name. */
static bool has_name(const struct line_name *n, const char *name, int length,
		const char *suffix)
{
	int own = strlen(n->suffix), other = strlen(suffix), i;
	char a, b;

	if (n->length + own != length + other)
		return false;
	for (i = 0; i < length + other; i++) {
		a = i < n->length ? n->name[i] : n->suffix[i - n->length];
		b = i < length ? name[i] : suffix[i - length];
		if (a != b)
			return false;
	}
	return true;
}

/** Whether a name belongs to a line. */
static bool line_has(const struct axis *axis, int line,
		const struct line_spec *spec)
{
	int i;

	for (i = 0; i < axis->name_count; i++)
		if (axis->name[i].line == line && has_name(&axis->name[i],
				spec->name, spec->length, ""))
			return true;
	return false;
}

/**
 * Find a line, counted from the first line of the explicit grid. See 8.3.
 *
 * \param axis  Axis of the line
 * \param spec  Line from the style, with a number or a name
 * \param end   Whether it is the end of the item
 */
static int find_line(const struct axis *axis, const struct line_spec *spec,
		bool end)
{
	int number = spec->number, i, line, found = INT_MAX;

	if (spec->name == NULL)
		return number > 0 ? number - 1 : axis->explicit + 1 + number;
	if (number == 0) {
		for (i = 0; i < axis->name_count; i++)
			if (has_name(&axis->name[i], spec->name, spec->length,
					end ? "-end" : "-start"))
				found = min(found, axis->name[i].line);
		if (found != INT_MAX)
			return found;
		number = 1;
	}
	if (number > 0) {
		for (line = 0; line <= axis->explicit; line++)
			if (line_has(axis, line, spec) && --number == 0)
				return line;
		return axis->explicit + number;
	}
	for (line = axis->explicit; line >= 0; line--)
		if (line_has(axis, line, spec) && ++number == 0)
			return line;
	return number;
}

/** Find the line at the other end of a span. */
static int find_span(const struct axis *axis, const struct line_spec *spec,
		int from, int step)
{
	int number = max(spec->number, 1), line = from;

	if (spec->kind != LINE_SPAN)
		return from + step;
	if (spec->name == NULL)
		return from + step * number;
	while (number > 0) {
		line += step;
		if (line < 0 || line > axis->explicit ||
				line_has(axis, line, spec))
			number--;
		if (line < 0 && step > 0)
			number++;
		if (line > axis->explicit && step < 0)
			number++;
	}
	return line;
}

/** Get the two lines of an item that its style gives for an axis. */
static void read_lines(const struct box *b, int a, struct line_spec spec[2])
{
	read_line(a == COLUMNS ? css_computed_grid_column_start(b->style) :
			css_computed_grid_row_start(b->style), &spec[0]);
	read_line(a == COLUMNS ? css_computed_grid_column_end(b->style) :
			css_computed_grid_row_end(b->style), &spec[1]);
}

/** Find the place an item has from its style on one axis. See 8.3.1. */
static void find_place(const struct grid_ctx *ctx, struct grid_item *item,
		int a)
{
	const struct axis *axis = &ctx->axis[a];
	struct line_spec spec[2];
	int start, end, i;

	read_lines(item->box, a, spec);
	if (is_subgrid(item->box, a) && (spec[0].kind == LINE_AUTO ||
			spec[1].kind == LINE_AUTO)) {
		i = spec[0].kind == LINE_AUTO ? 0 : 1;
		if (spec[1 - i].kind != LINE_SPAN) {
			spec[i].kind = LINE_SPAN;
			spec[i].number = subgrid_span(item->box, a);
		}
	}
	item->span[a] = 1;
	item->definite[a] = true;
	if (spec[0].kind != LINE_NUMBER && spec[1].kind != LINE_NUMBER) {
		item->definite[a] = false;
		if (spec[0].kind != LINE_SPAN)
			spec[0] = spec[1];
		if (spec[0].kind == LINE_SPAN && spec[0].name == NULL)
			item->span[a] = spec[0].number;
		return;
	}
	if (spec[0].kind == LINE_NUMBER) {
		start = find_line(axis, &spec[0], false);
		end = spec[1].kind == LINE_NUMBER ?
				find_line(axis, &spec[1], true) :
				find_span(axis, &spec[1], start, 1);
	} else {
		end = find_line(axis, &spec[1], true);
		start = find_span(axis, &spec[0], end, -1);
	}
	if (start == end)
		end = start + 1;
	item->start[a] = min(start, end);
	item->span[a] = abs(end - start);
}

/** Translate the alignment of an item. */
static enum place read_place(const struct grid_ctx *ctx, const struct box *b,
		int a)
{
	const css_computed_style *style = ctx->grid->style;
	uint8_t value = a == COLUMNS ? css_computed_justify_self(b->style) :
			css_computed_align_self(b->style);
	bool turned = layout_starts_last(b->style, a == COLUMNS) !=
			(a == COLUMNS && ctx->rtl);

	if (value == CSS_ALIGN_SELF_AUTO)
		value = a == COLUMNS ? css_computed_justify_items(style) :
				css_computed_align_items(style);
	switch (value) {
	case CSS_ALIGN_SELF_STRETCH:
		return PLACE_STRETCH;
	case CSS_ALIGN_SELF_NORMAL:
	case CSS_ALIGN_SELF_AUTO:
		return PLACE_NORMAL;
	case CSS_ALIGN_SELF_CENTER:
		return PLACE_CENTER;
	case CSS_ALIGN_SELF_FLEX_END:
	case CSS_ALIGN_SELF_END:
		return PLACE_END;
	case CSS_ALIGN_SELF_LAST_BASELINE:
		return PLACE_LAST_BASELINE;
	case CSS_ALIGN_SELF_BASELINE:
		return PLACE_BASELINE;
	case CSS_ALIGN_SELF_SELF_START:
		return turned ? PLACE_END : PLACE_START;
	case CSS_ALIGN_SELF_SELF_END:
		return turned ? PLACE_START : PLACE_END;
	case CSS_ALIGN_SELF_LEFT:
		return ctx->rtl && a == COLUMNS ? PLACE_END : PLACE_START;
	case CSS_ALIGN_SELF_RIGHT:
		return ctx->rtl == false && a == COLUMNS ? PLACE_END :
				PLACE_START;
	default:
		return PLACE_START;
	}
}

/** Whether a cell is used. Lines go across the flow. */
static bool is_used(const struct grid_ctx *ctx, int line, int at)
{
	return line < ctx->cell_lines && at < ctx->cell_width &&
			ctx->cell[line] != NULL &&
			(ctx->cell[line][at / 8] & 1 << at % 8) != 0;
}

/** Whether all cells an item needs are free. */
static bool is_free(const struct grid_ctx *ctx, int line, int at, int lines,
		int width)
{
	int i, j;

	for (i = 0; i < lines; i++)
		for (j = 0; j < width; j++)
			if (is_used(ctx, line + i, at + j))
				return false;
	return true;
}

/** Take the cells of an item. */
static void use_cells(struct grid_ctx *ctx, int line, int at, int lines,
		int width)
{
	unsigned char **list, *cells;
	int i, j, count, old = ctx->cell_width / 8;

	if (at + width > ctx->cell_width) {
		count = (at + width) / 4 + 1;
		for (i = 0; i < ctx->cell_lines; i++) {
			if (ctx->cell[i] == NULL)
				continue;
			cells = realloc(ctx->cell[i], count);
			if (cells == NULL) {
				ctx->failed = true;
				return;
			}
			memset(cells + old, 0, count - old);
			ctx->cell[i] = cells;
		}
		ctx->cell_width = count * 8;
	}
	if (line + lines > ctx->cell_lines) {
		count = (line + lines) * 2;
		list = realloc(ctx->cell, count * sizeof(*list));
		if (list == NULL) {
			ctx->failed = true;
			return;
		}
		memset(list + ctx->cell_lines, 0, (count - ctx->cell_lines) *
				sizeof(*list));
		ctx->cell = list;
		ctx->cell_lines = count;
	}
	for (i = line; i < line + lines; i++) {
		if (ctx->cell[i] == NULL)
			ctx->cell[i] = calloc(ctx->cell_width / 8, 1);
		if (ctx->cell[i] == NULL) {
			ctx->failed = true;
			return;
		}
		for (j = at; j < at + width; j++)
			ctx->cell[i][j / 8] |= 1 << j % 8;
	}
}

/** Keep an item of a subgrid in the tracks that it has. */
static void clamp_item(const struct axis *axis, struct grid_item *item, int a)
{
	int start = item->start[a], end = start + item->span[a];

	start = max(0, min(start, axis->count - 1));
	item->start[a] = start;
	item->span[a] = max(min(end, axis->count) - start, 1);
}

/** Give all items their cells. See 8.5. */
static void place_items(struct grid_ctx *ctx)
{
	int along = ctx->by_column ? ROWS : COLUMNS, across = 1 - along;
	int width, i, j, a, at, line = 0, next = 0, before[2] = { 0, 0 };
	struct grid_item *item;
	bool searches = false;

	for (i = 0; i < ctx->item_count; i++) {
		item = &ctx->item[i];
		for (a = 0; a < 2; a++) {
			find_place(ctx, item, a);
			if (ctx->axis[a].sub)
				clamp_item(&ctx->axis[a], item, a);
			searches = searches || item->definite[a] == false;
			if (item->definite[a])
				before[a] = max(before[a], -item->start[a]);
		}
	}
	width = before[along] + ctx->axis[along].explicit;
	for (i = 0; i < ctx->item_count; i++) {
		item = &ctx->item[i];
		for (a = 0; a < 2; a++)
			if (item->definite[a])
				item->start[a] += before[a];
		if (item->definite[along])
			width = max(width, item->start[along] +
					item->span[along]);
		if (searches && item->definite[along] &&
				item->definite[across])
			use_cells(ctx, item->start[across], item->start[along],
					item->span[across], item->span[along]);
	}
	for (i = 0; i < ctx->item_count && ctx->failed == false; i++) {
		item = &ctx->item[i];
		if (item->definite[along] || item->definite[across] == false)
			continue;
		at = 0;
		for (j = 0; j < i && ctx->dense == false; j++)
			if (ctx->item[j].definite[across] &&
					ctx->item[j].definite[along] == false &&
					ctx->item[j].start[across] ==
					item->start[across])
				at = max(at, ctx->item[j].start[along]);
		while (is_free(ctx, item->start[across], at,
				item->span[across], item->span[along]) == false)
			at++;
		item->start[along] = at;
		use_cells(ctx, item->start[across], at, item->span[across],
				item->span[along]);
		width = max(width, at + item->span[along]);
	}
	for (i = 0; i < ctx->item_count; i++)
		width = max(width, ctx->item[i].span[along]);
	width = max(width, 1);
	for (i = 0; i < ctx->item_count && ctx->failed == false; i++) {
		item = &ctx->item[i];
		if (item->definite[across])
			continue;
		if (ctx->dense)
			line = next = 0;
		if (item->definite[along]) {
			if (item->start[along] < next)
				line++;
			next = item->start[along];
			while (is_free(ctx, line, next, item->span[across],
					item->span[along]) == false)
				line++;
		} else {
			while (next + item->span[along] > width ||
					is_free(ctx, line, next,
					item->span[across],
					item->span[along]) == false) {
				if (++next + item->span[along] > width) {
					next = 0;
					line++;
				}
			}
		}
		item->start[across] = line;
		item->start[along] = next;
		use_cells(ctx, line, next, item->span[across],
				item->span[along]);
	}
	for (a = 0; a < 2; a++) {
		ctx->axis[a].before = before[a];
		for (i = 0; i < ctx->item_count && ctx->axis[a].sub; i++)
			clamp_item(&ctx->axis[a], &ctx->item[i], a);
	}
}

/** Add the tracks that the style does not list. See 7.6. */
static void add_implicit(struct grid_ctx *ctx, int a)
{
	const css_computed_style *style = ctx->grid->style;
	struct axis *axis = &ctx->axis[a], pattern = { 0 };
	const char *text = text_of(a == COLUMNS ?
			css_computed_grid_auto_columns(style) :
			css_computed_grid_auto_rows(style));
	int listed = axis->count, last = axis->before + axis->explicit, i, j;
	struct track *t, *old;

	pattern.available = axis->available;
	if (text == NULL)
		text = "auto";
	while (*text != '\0' && ctx->failed == false) {
		t = add_track(ctx, &pattern);
		if (t != NULL)
			read_track(ctx, &pattern, &text, t);
	}
	axis->percent = axis->percent || pattern.percent;
	for (i = 0; i < ctx->item_count; i++)
		last = max(last, ctx->item[i].start[a] + ctx->item[i].span[a]);
	old = axis->track;
	axis->track = NULL;
	axis->count = axis->alloc = 0;
	for (i = 0; i < last && ctx->failed == false; i++) {
		t = add_track(ctx, axis);
		if (t == NULL)
			break;
		j = i - axis->before;
		if (j >= 0 && j < listed)
			*t = old[j];
		else if (j < 0)
			*t = pattern.track[(pattern.count - (-j %
					pattern.count)) % pattern.count];
		else
			*t = pattern.track[(j - listed) % pattern.count];
	}
	for (i = axis->fit_first; i < axis->fit_end; i++) {
		for (j = 0; j < ctx->item_count; j++)
			if (ctx->item[j].start[a] <= i + axis->before &&
					ctx->item[j].start[a] +
					ctx->item[j].span[a] >
					i + axis->before)
				break;
		if (j == ctx->item_count && i + axis->before < axis->count) {
			t = &axis->track[i + axis->before];
			t->collapsed = true;
			t->min_kind = t->max_kind = SIZE_LENGTH;
			t->min = t->max = 0;
		}
	}
	free(old);
	free(pattern.track);
	free(axis->start);
	axis->start = calloc(axis->count + 1, sizeof(float));
	if (axis->start == NULL)
		ctx->failed = true;
}

/** Order items by their order property. */
static int compare_items(const void *a, const void *b)
{
	const struct grid_item *x = a, *y = b;

	if (x->order != y->order)
		return x->order < y->order ? -1 : 1;
	return x->wanted - y->wanted;
}

/** List the items and give them cells. */
static void find_items(struct grid_ctx *ctx)
{
	struct box *b;
	struct grid_item *item;
	bool ordered = false;
	int i;

	ctx->item = calloc(box_count_children(ctx->grid) + 1,
			sizeof(*ctx->item));
	if (ctx->item == NULL) {
		ctx->failed = true;
		return;
	}
	for (b = ctx->grid->children; b != NULL; b = b->next) {
		if (lh__box_is_absolute(b))
			continue;
		item = &ctx->item[ctx->item_count];
		item->box = b;
		item->wanted = ctx->item_count++;
		item->baseline[COLUMNS] = item->baseline[ROWS] = INT_MIN;
		item->shift[COLUMNS] = item->shift[ROWS] = 0;
		item->at_end[COLUMNS] = item->at_end[ROWS] = false;
		if (css_computed_order(b->style, &item->order) ==
				CSS_ORDER_SET && item->order != 0)
			ordered = true;
		else
			item->order = 0;
		item->place[COLUMNS] = read_place(ctx, b, COLUMNS);
		item->place[ROWS] = read_place(ctx, b, ROWS);
		if (is_subgrid(b, COLUMNS))
			item->place[COLUMNS] = PLACE_STRETCH;
		if (is_subgrid(b, ROWS))
			item->place[ROWS] = PLACE_STRETCH;
	}
	if (ordered)
		qsort(ctx->item, ctx->item_count, sizeof(*ctx->item),
				compare_items);
	for (i = 0; i < ctx->item_count; i++)
		ctx->item[i].wanted = -1;
	place_items(ctx);
	if (ctx->failed == false && ctx->axis[COLUMNS].sub == false)
		add_implicit(ctx, COLUMNS);
	if (ctx->failed == false && ctx->axis[ROWS].sub == false)
		add_implicit(ctx, ROWS);
}

/** Space of the gaps between the first and the last of some tracks. */
static float gaps(const struct axis *axis, int start, int span)
{
	int i, count = 0;

	for (i = start; i < start + span; i++)
		if (axis->track[i].collapsed == false)
			count++;
	return count > 1 ? (count - 1) * axis->gap : 0;
}

/** Whether a side of a track depends on the content. */
static bool by_content(enum size_kind kind)
{
	return kind == SIZE_AUTO || kind == SIZE_MIN_CONTENT ||
			kind == SIZE_MAX_CONTENT;
}

/** Steps to grow tracks for the items in them. See 12.5. */
enum step {
	STEP_LEAST,
	STEP_MIN_CONTENT,
	STEP_MAX_CONTENT,
	STEP_LIMIT_MIN,
	STEP_LIMIT_MAX
};

/** Whether a track grows in a step. */
static bool grows(const struct track *t, enum step step, enum constraint want)
{
	switch (step) {
	case STEP_LEAST:
		return by_content(t->min_kind);
	case STEP_MIN_CONTENT:
		return t->min_kind == SIZE_MIN_CONTENT ||
				t->min_kind == SIZE_MAX_CONTENT;
	case STEP_MAX_CONTENT:
		return t->min_kind == SIZE_MAX_CONTENT || (want ==
				WANT_MAX_CONTENT && t->min_kind == SIZE_AUTO);
	case STEP_LIMIT_MIN:
		return by_content(t->max_kind);
	default:
		return t->max_kind == SIZE_MAX_CONTENT ||
				t->max_kind == SIZE_AUTO;
	}
}

/** Share the space an item lacks between its tracks. See 12.5.1. */
static void share_space(struct axis *axis, const struct wish *item,
		enum step step, enum constraint want, bool flexible,
		float space)
{
	struct track *t, *first = &axis->track[item->start];
	struct track *end = first + item->span;
	bool limits = step >= STEP_LIMIT_MIN, beyond = false, chosen;
	float factors, part, room, given, most;
	int count;

	for (t = first; t < end; t++) {
		most = limits && t->limit != INFINITY ? t->limit : t->base;
		space -= most;
		t->extra = 0;
		t->frozen = grows(t, step, want) == false ||
				(flexible && t->max_kind != SIZE_FLEX);
	}
	while (space > 0.001f) {
		factors = 0;
		count = 0;
		for (t = first; t < end; t++) {
			if (t->frozen)
				continue;
			count++;
			factors += flexible ? t->max : 1;
		}
		if (count == 0) {
			if (beyond)
				break;
			beyond = true;
			chosen = false;
			for (t = first; t < end; t++)
				if (grows(t, step, want) && (flexible == false
						|| t->max_kind == SIZE_FLEX) &&
						(step == STEP_MAX_CONTENT ?
						grows(t, STEP_LIMIT_MAX, want) :
						by_content(t->max_kind)))
					chosen = true;
			for (t = first; t < end; t++)
				t->frozen = grows(t, step, want) == false ||
						(limits && t->fit >= 0) ||
						(flexible && t->max_kind !=
						SIZE_FLEX) || (chosen &&
						(step == STEP_MAX_CONTENT ?
						grows(t, STEP_LIMIT_MAX, want) :
						by_content(t->max_kind)) ==
						false);
			continue;
		}
		given = 0;
		for (t = first; t < end; t++) {
			if (t->frozen)
				continue;
			part = factors > 0 ? space * (flexible ? t->max : 1) /
					factors : space / count;
			most = t->limit;
			if (limits && (t->limit == INFINITY || t->endless))
				most = INFINITY;
			if (t->fit >= 0 && most > t->fit)
				most = max(t->fit, t->base);
			room = beyond ? INFINITY : most - t->extra -
					(limits && t->limit != INFINITY ?
					t->limit : t->base);
			if (part >= room) {
				part = max(room, 0);
				t->frozen = true;
			}
			t->extra += part;
			given += part;
		}
		space -= given;
	}
	for (t = first; t < end; t++)
		t->planned = max(t->planned, t->extra);
}

/** Whether an item is in a track with a flex factor. */
static bool is_flexible(const struct axis *axis, const struct wish *item)
{
	int i;

	for (i = 0; i < item->span; i++)
		if (axis->track[item->start + i].max_kind == SIZE_FLEX)
			return true;
	return false;
}

/**
 * Keep a contribution below the largest sizes of the tracks of an item.
 *
 * This is for tracks that are as small as their content if the size of the
 * grid depends on its content. See 12.5.
 */
static float limited(const struct axis *axis, const struct wish *item,
		float size)
{
	const struct track *t = &axis->track[item->start];
	float sum = gaps(axis, item->start, item->span);
	int i;

	for (i = 0; i < item->span; i++) {
		if (t[i].max_kind != SIZE_LENGTH || (t[i].min_kind !=
				SIZE_AUTO && t[i].min_kind != SIZE_LENGTH))
			return size;
		sum += t[i].max;
	}
	return max(min(size, sum), item->least);
}

/** Grow tracks for the items that are in a number of tracks. See 12.5. */
static void grow_for(struct grid_ctx *ctx, int a, int span, bool flexible,
		enum constraint want)
{
	struct axis *axis = &ctx->axis[a];
	const struct wish *item;
	struct track *t;
	enum step step;
	float size;
	int i;

	for (step = STEP_LEAST; step <= STEP_LIMIT_MAX; step++) {
		for (i = 0; i < axis->count; i++)
			axis->track[i].planned = 0;
		for (i = 0; i < ctx->wish_count[a]; i++) {
			item = &ctx->wish[a][i];
			if (is_flexible(axis, item) != flexible ||
					(flexible == false &&
					item->span != span))
				continue;
			size = step == STEP_LEAST && want == WANT_NONE ?
					item->least :
					step == STEP_MAX_CONTENT ||
					step == STEP_LIMIT_MAX ?
					item->max : item->min;
			if (want != WANT_NONE && step < STEP_LIMIT_MIN)
				size = limited(axis, item, size);
			share_space(axis, item, step, want, flexible,
					size - gaps(axis, item->start,
					item->span));
		}
		for (i = 0; i < axis->count; i++) {
			t = &axis->track[i];
			if (step < STEP_LIMIT_MIN) {
				t->base += t->planned;
			} else if (t->limit == INFINITY) {
				if (t->planned > 0 || (step ==
						STEP_LIMIT_MIN && grows(t,
						step, want) && t->base > 0)) {
					t->limit = t->base + t->planned;
					t->endless = step == STEP_LIMIT_MIN;
				}
			} else {
				t->limit += t->planned;
			}
			if (step == STEP_LIMIT_MAX)
				t->endless = false;
			if (t->limit < t->base)
				t->limit = t->base;
		}
	}
}

/** Find the size of one fr. See 12.7.1. */
static float find_fr(const struct axis *axis, int start, int span, float space)
{
	const struct track *t = &axis->track[start];
	float left, factors, fr, last = -1;
	int i;

	space -= gaps(axis, start, span);
	while (true) {
		left = space;
		factors = 0;
		for (i = 0; i < span; i++) {
			if (t[i].max_kind == SIZE_FLEX && (last < 0 ||
					last * t[i].max >= t[i].base))
				factors += t[i].max;
			else
				left -= t[i].base;
		}
		fr = max(left, 0) / max(factors, 1);
		for (i = 0; i < span; i++)
			if (t[i].max_kind == SIZE_FLEX && (last < 0 ||
					last * t[i].max >= t[i].base) &&
					fr * t[i].max < t[i].base)
				break;
		if (i == span)
			return fr;
		last = fr;
	}
}

/** Give equal parts of free space to tracks, up to their limits. */
static void maximise(struct axis *axis, float space)
{
	struct track *t;
	float part, given;
	int i, count;

	while (space > 0.001f) {
		count = 0;
		for (i = 0; i < axis->count; i++)
			if (axis->track[i].limit > axis->track[i].base)
				count++;
		if (count == 0)
			return;
		given = 0;
		for (i = 0; i < axis->count; i++) {
			t = &axis->track[i];
			if (t->limit <= t->base)
				continue;
			part = space / count;
			if (part >= t->limit - t->base) {
				part = t->limit - t->base;
				t->base = t->limit;
			} else {
				t->base += part;
			}
			given += part;
		}
		space -= given;
		if (given <= 0)
			return;
	}
}

/** Size of all tracks with their gaps. */
static float total(const struct axis *axis)
{
	float sum = gaps(axis, 0, axis->count);
	int i;

	for (i = 0; i < axis->count; i++)
		sum += axis->track[i].base;
	return sum;
}

/**
 * Find the sizes of the tracks of an axis. See 12.3.
 *
 * \param ctx   Grid layout context, with the wishes for the axis
 * \param a     Axis
 * \param want  Size to find if the space is not known
 */
static void size_tracks(struct grid_ctx *ctx, int a, enum constraint want)
{
	struct axis *axis = &ctx->axis[a];
	const struct wish *item;
	struct track *t;
	bool flexible = false;
	float fr = 0, space;
	int i, span, next, count;

	if (axis->given)
		return;
	for (i = 0; i < axis->count; i++) {
		t = &axis->track[i];
		t->base = t->min_kind == SIZE_LENGTH ? t->min : 0;
		t->limit = t->max_kind == SIZE_LENGTH ? max(t->max, t->base) :
				t->max_kind == SIZE_FLEX ? t->base : INFINITY;
		t->endless = false;
		flexible = flexible || t->max_kind == SIZE_FLEX;
	}
	for (span = 1; span != INT_MAX; span = next) {
		next = INT_MAX;
		grow_for(ctx, a, span, false, want);
		for (i = 0; i < ctx->wish_count[a]; i++)
			if (ctx->wish[a][i].span > span)
				next = min(next, ctx->wish[a][i].span);
	}
	if (flexible)
		grow_for(ctx, a, 0, true, want);
	for (i = 0; i < axis->count; i++) {
		t = &axis->track[i];
		if (t->limit == INFINITY)
			t->limit = t->base;
		if (axis->available < 0 && want != WANT_MIN_CONTENT)
			t->base = t->limit;
	}
	if (axis->available >= 0)
		maximise(axis, axis->available - total(axis));
	if (flexible && axis->available >= 0) {
		fr = find_fr(axis, 0, axis->count, axis->available);
	} else if (flexible && want != WANT_MIN_CONTENT) {
		for (i = 0; i < axis->count; i++) {
			t = &axis->track[i];
			if (t->max_kind == SIZE_FLEX)
				fr = max(fr, t->base / max(t->max, 1));
		}
		for (i = 0; i < ctx->wish_count[a]; i++) {
			item = &ctx->wish[a][i];
			if (is_flexible(axis, item))
				fr = max(fr, find_fr(axis, item->start,
						item->span, item->max));
		}
	}
	for (i = 0, count = 0; i < axis->count; i++) {
		t = &axis->track[i];
		if (t->max_kind == SIZE_FLEX)
			t->base = max(t->base, fr * t->max);
		if (t->max_kind == SIZE_AUTO)
			count++;
	}
	space = axis->available - total(axis);
	if (axis->available < 0 || axis->share != SHARE_STRETCH || space <= 0)
		return;
	for (i = 0; i < axis->count; i++)
		if (axis->track[i].max_kind == SIZE_AUTO)
			axis->track[i].base += space / count;
}

/** Find where the tracks of an axis start. See 10.5. */
static void place_tracks(struct axis *axis, bool safe)
{
	float space = axis->available < 0 ? 0 : axis->available - total(axis);
	float at = 0, between = 0;
	int i, count = 0;

	if (axis->given)
		return;
	axis->placed = true;
	for (i = 0; i < axis->count; i++)
		if (axis->track[i].collapsed == false)
			count++;
	switch (safe && space < 0 ? SHARE_START : axis->share) {
	case SHARE_END:
		at = space;
		break;
	case SHARE_CENTER:
		at = space / 2;
		break;
	case SHARE_BETWEEN:
		if (space > 0 && count > 1)
			between = space / (count - 1);
		break;
	case SHARE_AROUND:
		if (space > 0 && count > 0) {
			between = space / count;
			at = between / 2;
		}
		break;
	case SHARE_EVENLY:
		if (space > 0) {
			between = space / (count + 1);
			at = between;
		}
		break;
	default:
		break;
	}
	for (i = 0; i < axis->count; i++) {
		axis->start[i] = at;
		if (axis->track[i].collapsed) {
			axis->start[i] = i == 0 ? at : axis->start[i - 1] +
					axis->track[i - 1].base;
			continue;
		}
		at += axis->track[i].base;
		if (--count > 0)
			at += axis->gap + between;
	}
	axis->start[i] = at;
}

/** Whether a box shows a picture or a control with a size of its own. */
static bool is_replaced(const struct box *b)
{
	return lh__box_is_object(b) || (b->gadget != NULL &&
			(b->gadget->type == GADGET_CHECKBOX ||
			b->gadget->type == GADGET_RADIO));
}

/** Fill in the margins, paddings and borders of an item. */
static void find_edges(const struct grid_ctx *ctx, struct box *b, int width)
{
	layout_find_dimensions(ctx->unit, width, -1, b, b->style, NULL, NULL,
			NULL, NULL, NULL, NULL, b->margin, b->padding,
			b->border);
	b->padding[LEFT] += layout_bar(b, LEFT);
	b->padding[layout_bar_side(RIGHT)] += layout_bar(b, RIGHT);
	b->padding[layout_bar_side(BOTTOM)] += layout_bar(b, BOTTOM);
}

/**
 * Smallest space an item needs, without the size its style gives. See 6.6.
 *
 * \param ctx    Grid layout context
 * \param item   Item
 * \param a      Axis
 * \param edges  Margins, borders and paddings
 * \param size   Size from the style, or -1
 * \param least  Smallest size from the style
 */
static float find_least(const struct grid_ctx *ctx,
		const struct grid_item *item, int a, int edges, int size,
		int least)
{
	const struct axis *axis = &ctx->axis[a];
	const css_computed_style *style = item->box->style;
	const struct track *t = &axis->track[item->start[a]];
	bool automatic = false, flexible = false, fixed = true;
	float sum = 0;
	int i;

	if (size >= 0)
		return item->min[a];
	if (css_computed_min_is_auto(style, a == ROWS) == false ||
			lh__overflow_x(style) !=
			CSS_OVERFLOW_VISIBLE)
		return max(least, 0) + edges;
	for (i = 0; i < item->span[a]; i++) {
		automatic = automatic || t[i].min_kind == SIZE_AUTO;
		flexible = flexible || t[i].max_kind == SIZE_FLEX;
		fixed = fixed && t[i].max_kind == SIZE_LENGTH;
		sum += t[i].max;
	}
	if (automatic == false || (flexible && item->span[a] > 1))
		return edges;
	if (fixed)
		return min(item->min[a], max(sum + gaps(axis, item->start[a],
				item->span[a]), edges));
	return item->min[a];
}

/** Get the smallest or largest width that the content of an item gives. */
static int content_width(const struct grid_ctx *ctx, const struct box *b,
		uint8_t type)
{
	return layout_content_width(ctx->unit, b, type, INT_MAX / 2) -
			layout_bar(b, RIGHT) - layout_bar(b, LEFT);
}

/** Whether an item fills its area on an axis. */
static bool stretches(const struct grid_item *item, int a)
{
	const struct box *b = item->box;

	if (a == ROWS && layout_fits_height(b))
		return false;
	return (item->place[a] == PLACE_STRETCH ||
			(item->place[a] == PLACE_NORMAL &&
			is_replaced(b) == false && (a == COLUMNS ||
			css_computed_aspect_ratio(b->style) == NULL))) &&
			b->margin[a == COLUMNS ? LEFT : TOP] != AUTO &&
			b->margin[a == COLUMNS ? RIGHT : BOTTOM] != AUTO;
}

/** Get the height of the area of an item if its rows have fixed sizes, or -1. */
static float fixed_area(const struct grid_ctx *ctx,
		const struct grid_item *item)
{
	const struct axis *rows = &ctx->axis[ROWS];
	const struct track *t = &rows->track[item->start[ROWS]];
	float sum = gaps(rows, item->start[ROWS], item->span[ROWS]);
	int i;

	for (i = 0; i < item->span[ROWS]; i++) {
		if (t[i].min_kind != SIZE_LENGTH ||
				t[i].max_kind != SIZE_LENGTH)
			return -1;
		sum += max(t[i].min, t[i].max);
	}
	return sum;
}

/** Whether a grid has one row that takes all the height of the grid. */
static bool fills_height(const struct grid_ctx *ctx)
{
	const struct axis *rows = &ctx->axis[ROWS];

	return rows->count == 1 && rows->available >= 0 &&
			((rows->track[0].max_kind == SIZE_AUTO &&
			rows->share == SHARE_STRETCH) ||
			(rows->track[0].max_kind == SIZE_FLEX &&
			rows->track[0].max >= 1));
}

/** Get the height of the area of an item before its layout, or -1. */
static float early_area(const struct grid_ctx *ctx,
		const struct grid_item *item)
{
	if (ctx->axis[ROWS].given)
		return area_size(ctx, item, ROWS);
	return fills_height(ctx) ? ctx->axis[ROWS].available :
			fixed_area(ctx, item);
}

/** Find the height of an item from its style and its area, or -1. */
static void style_height(const struct grid_ctx *ctx,
		const struct grid_item *item, float area, int *height, int *low,
		int *high)
{
	find_limits(ctx, item->box, ROWS, area, height, low, high);
	if (*height < 0 && area >= 0 && stretches(item, ROWS))
		*height = max((int)area - lh__delta_outer_height(item->box), 0);
}

/** Find the width that the height of an item and aspect-ratio give, or -1. */
static int ratio_width(struct grid_ctx *ctx, const struct grid_item *item,
		float area)
{
	const struct box *b = item->box;
	int height, low, high, width;

	if (css_computed_aspect_ratio(b->style) == NULL)
		return -1;
	style_height(ctx, item, area, &height, &low, &high);
	if (height < 0)
		return -1;
	width = layout_ratio_size(b, true, keep_between(height, low, high));
	return width == AUTO ? -1 : width;
}

/**
 * Find how wide an item wants to be.
 *
 * \param ctx   Grid layout context
 * \param item  Item
 * \param area  Height of the area of the item, or -1
 */
static void find_width(struct grid_ctx *ctx, struct grid_item *item, float area)
{
	struct box *b = item->box;
	int size, least, most, edges, width, height, low, high;
	css_fixed value;
	css_unit unit;
	bool shrinks;

	find_edges(ctx, b, 0);
	edges = lh__delta_outer_width(b);
	find_limits(ctx, b, COLUMNS, -1, &size, &least, &most);
	if (size < 0)
		size = ratio_width(ctx, item, area);
	if (size >= 0) {
		size = keep_between(size, least, most);
		item->min[COLUMNS] = item->max[COLUMNS] = size + edges;
		if (layout_has_picture(b) && css_computed_max_width(b->style,
				&value, &unit) == CSS_MAX_WIDTH_SET &&
				css_unit_has_percent(value, unit))
			item->min[COLUMNS] = max(least, 0) + edges;
	} else if (layout_has_picture(b)) {
		style_height(ctx, item, area, &height, &low, &high);
		width = AUTO;
		if (height < 0)
			height = AUTO;
		layout_get_object_dimensions(ctx->unit, b, &width, &height,
				least, most, low, high);
		item->min[COLUMNS] = item->max[COLUMNS] = width + edges;
		shrinks = (css_computed_max_width(b->style, &value, &unit) ==
				CSS_MAX_WIDTH_SET &&
				css_unit_has_percent(value, unit)) ||
				css_computed_width_px(b->style, ctx->unit, 0,
				&width) == CSS_WIDTH_SET;
		if (shrinks)
			item->min[COLUMNS] = edges;
	} else {
		item->min[COLUMNS] = keep_between(content_width(ctx, b,
				CSS_WIDTH_MIN_CONTENT), least, most) + edges;
		item->max[COLUMNS] = keep_between(content_width(ctx, b,
				CSS_WIDTH_MAX_CONTENT), least, most) + edges;
	}
	item->min[COLUMNS] = max(item->min[COLUMNS], 0);
	item->max[COLUMNS] = max(item->max[COLUMNS], 0);
	item->least[COLUMNS] = max(find_least(ctx, item, COLUMNS, edges, size,
			least), 0);
}

/** Find how wide the items want to be. */
static void find_widths(struct grid_ctx *ctx)
{
	int i;

	for (i = 0; i < ctx->item_count; i++)
		find_width(ctx, &ctx->item[i], early_area(ctx, &ctx->item[i]));
}

/** Size of the area of an item. */
static float area_size(const struct grid_ctx *ctx,
		const struct grid_item *item, int a)
{
	const struct axis *axis = &ctx->axis[a];
	int last = item->start[a] + item->span[a] - 1;

	return max(axis->start[last] + axis->track[last].base -
			axis->start[item->start[a]], 0);
}

/**
 * Find the pixels where the area of an item starts and ends.
 *
 * Halves go to the right, also if the columns go to the left.
 */
static void area_edges(const struct grid_ctx *ctx,
		const struct grid_item *item, int a, int edge[2])
{
	float start = ctx->axis[a].start[item->start[a]];
	float end = start + area_size(ctx, item, a);
	int width = ctx->grid->width;

	if (a == COLUMNS && ctx->rtl) {
		edge[0] = width - (int)to_pixel(width - start);
		edge[1] = width - (int)to_pixel(width - end);
	} else {
		edge[0] = to_pixel(start);
		edge[1] = to_pixel(end);
	}
}

/** Lay out an item, which can be a subgrid. */
static bool lay_out(struct grid_ctx *ctx, struct grid_item *item, int width)
{
	struct outer outer = { ctx, item, outers };
	struct box *b = item->box;
	bool ok;

	if (is_any_subgrid(b)) {
		outers = &outer;
		if (b->known != NULL) {
			b->known->count = 0;
			b->known->current = -1;
		}
	}
	ok = layout_item(ctx->content, b, width, &item->wanted);
	outers = outer.next;
	return ok;
}

/**
 * Give an item its width.
 *
 * \param ctx     Grid layout context
 * \param item    Item
 * \param height  Updated to the height from the style, or -1
 * \param low     Updated to the smallest height
 * \param high    Updated to the largest height, or -1
 * \return the width of the area of the item
 */
static int set_width(struct grid_ctx *ctx, struct grid_item *item, int *height,
		int *low, int *high)
{
	struct box *b = item->box;
	int size, least, most, edges, edge[2], area;

	area_edges(ctx, item, COLUMNS, edge);
	area = edge[1] - edge[0];
	find_edges(ctx, b, area);
	edges = lh__delta_outer_width(b);
	find_limits(ctx, b, COLUMNS, area, &size, &least, &most);
	find_limits(ctx, b, ROWS, -1, height, low, high);
	if (size < 0 && item->place[COLUMNS] != PLACE_STRETCH)
		size = ratio_width(ctx, item, fixed_area(ctx, item));
	b->flags &= ~(SIZE_KNOWN | RATIO_HEIGHT);
	if (b->type == BOX_TABLE)
		b->flags |= WIDTH_KNOWN;
	b->height = *height < 0 ? AUTO : *height;
	if (is_subgrid(b, COLUMNS)) {
		b->width = max(area - edges, 0);
		return area;
	}
	if (size >= 0) {
		b->width = size;
	} else if (layout_has_picture(b)) {
		b->width = stretches(item, COLUMNS) ? max(area - edges, 0) :
				AUTO;
		style_height(ctx, item, fixed_area(ctx, item), &b->height,
				low, high);
		if (b->height < 0)
			b->height = AUTO;
		layout_get_object_dimensions(ctx->unit, b, &b->width,
				&b->height, least, most, *low, *high);
	} else if (stretches(item, COLUMNS)) {
		b->width = max(area - edges, 0);
	} else {
		b->width = min(max(content_width(ctx, b,
				CSS_WIDTH_MIN_CONTENT), area - edges),
				content_width(ctx, b, CSS_WIDTH_MAX_CONTENT));
	}
	b->width = max(keep_between(b->width, least, most), 0);
	return area;
}

/** Give an item its width, and lay it out to find its height. */
static bool find_height(struct grid_ctx *ctx, struct grid_item *item)
{
	struct box *b = item->box;
	int area, edges, height, low, high;

	area = set_width(ctx, item, &height, &low, &high);
	if (is_subgrid(b, ROWS))
		return true;
	if (lay_out(ctx, item, b->type == BOX_TABLE ? area : b->width) ==
			false)
		return false;
	if (b->height == AUTO)
		b->height = 0;
	b->height = keep_between(b->height, low, high);
	edges = lh__delta_outer_height(b);
	item->min[ROWS] = item->max[ROWS] = max(b->height + edges, 0);
	item->least[ROWS] = max(find_least(ctx, item, ROWS, edges, height,
			low), 0);
	return true;
}

/** Whether an item is aligned by its baseline on an axis. */
static bool on_baseline(const struct grid_item *item, int a)
{
	return item->place[a] == PLACE_BASELINE ||
			item->place[a] == PLACE_LAST_BASELINE;
}

/**
 * Whether the baseline of an item is aligned with those of other items.
 *
 * Automatic margins go first, and so does a height that depends on rows that
 * depend on the item.
 */
static bool has_baseline(const struct grid_ctx *ctx,
		const struct grid_item *item, int a)
{
	const struct box *b = item->box;
	css_fixed value = 0;
	css_unit unit = CSS_UNIT_PX;

	if (on_baseline(item, a) == false)
		return false;
	if (a == COLUMNS)
		return b->margin[LEFT] != AUTO && b->margin[RIGHT] != AUTO;
	if (b->margin[TOP] == AUTO || b->margin[BOTTOM] == AUTO)
		return false;
	return css_computed_height(b->style, &value, &unit) !=
			CSS_HEIGHT_SET ||
			css_unit_has_percent(value, unit) == false ||
			fixed_area(ctx, item) >= 0;
}

/** Make a list of baselines that are not known yet. */
static int *first_baselines(int count)
{
	int *list = malloc(count * sizeof(int));
	int i;

	for (i = 0; i < count && list != NULL; i++)
		list[i] = INT_MIN;
	return list;
}

/** Find the baselines of the items that are aligned with others on an axis. */
static void find_baselines(struct grid_ctx *ctx, int a)
{
	struct grid_item *item;
	int i, size;
	bool last;

	for (i = 0; i < ctx->item_count; i++) {
		item = &ctx->item[i];
		last = item->place[a] == PLACE_LAST_BASELINE;
		item->baseline[a] = INT_MIN;
		if (has_baseline(ctx, item, a) == false) {
			if (last)
				item->place[a] = PLACE_END;
			else if (item->place[a] == PLACE_BASELINE)
				item->place[a] = PLACE_START;
			continue;
		}
		item->baseline[a] = layout_shared_baseline(ctx->content,
				ctx->grid, item->box, a == ROWS, last,
				&item->at_end[a]);
		size = a == ROWS ? item->box->height +
				lh__delta_outer_height(item->box) :
				item->box->width +
				lh__delta_outer_width(item->box);
		if (item->at_end[a] != (a == COLUMNS && ctx->rtl))
			item->baseline[a] = size - item->baseline[a];
	}
}

/** Make room beside items whose baselines are aligned on an axis. */
static void align_baselines(struct grid_ctx *ctx, int a)
{
	struct wish *w;
	struct grid_item *item;
	int i, line, shift;
	int *most;

	if (ctx->axis[a].given == false) {
		free(ctx->most[a]);
		ctx->most[a] = NULL;
	}
	for (i = 0; i < ctx->wish_count[a]; i++) {
		w = &ctx->wish[a][i];
		if (w->baseline == INT_MIN)
			continue;
		if (ctx->most[a] == NULL)
			ctx->most[a] = first_baselines(2 * ctx->axis[a].count);
		if (ctx->most[a] == NULL) {
			ctx->failed = true;
			return;
		}
		line = w->start * 2 + (w->last ? w->span * 2 - 1 : 0);
		ctx->most[a][line] = max(ctx->most[a][line], w->baseline);
	}
	most = ctx->most[a];
	for (i = 0; i < ctx->wish_count[a]; i++) {
		w = &ctx->wish[a][i];
		if (w->baseline == INT_MIN)
			continue;
		line = w->start * 2 + (w->last ? w->span * 2 - 1 : 0);
		shift = most[line] - w->baseline;
		w->least += shift;
		w->min += shift;
		w->max += shift;
	}
	for (i = 0; i < ctx->item_count; i++) {
		item = &ctx->item[i];
		if (item->baseline[a] == INT_MIN)
			continue;
		line = item->start[a] * 2 + (item->at_end[a] ?
				item->span[a] * 2 - 1 : 0);
		item->shift[a] = most == NULL || most[line] == INT_MIN ? 0 :
				most[line] - item->baseline[a];
	}
}

/** Add a wish for the tracks of an axis. */
static struct wish *add_wish(struct grid_ctx *ctx, int a, int start, int span)
{
	struct wish *list = ctx->wish[a];
	int count = ctx->wish_count[a];

	if (count == ctx->wish_alloc[a]) {
		list = realloc(list, (count * 2 + ctx->item_count + 2) *
				sizeof(*list));
		if (list == NULL) {
			ctx->failed = true;
			return NULL;
		}
		ctx->wish[a] = list;
		ctx->wish_alloc[a] = count * 2 + ctx->item_count + 2;
	}
	ctx->wish_count[a]++;
	list += count;
	memset(list, 0, sizeof(*list));
	list->start = start;
	list->span = span;
	list->baseline = INT_MIN;
	return list;
}

/**
 * Add the wish of an item, with the space that subgrids have beside it.
 *
 * \param ctx    Grid layout context that gets the wish
 * \param a      Axis
 * \param item   Item, with its contributions
 * \param start  First track of the item in this context
 * \param extra  Space before and after the item
 */
static void add_item_wish(struct grid_ctx *ctx, int a,
		const struct grid_item *item, int start, const float extra[2])
{
	struct wish *w = add_wish(ctx, a, start, item->span[a]);
	float more = extra[0] + extra[1];

	if (w == NULL)
		return;
	w->least = max(item->least[a] + more, 0);
	w->min = max(item->min[a] + more, 0);
	w->max = max(item->max[a] + more, 0);
	if (item->baseline[a] == INT_MIN)
		return;
	w->last = item->at_end[a];
	w->baseline = item->baseline[a] + (int)extra[w->last ? 1 : 0];
}

/**
 * Align the baselines of lines that go down in the columns, and find the sizes
 * of the columns again.
 *
 * \return whether the sizes may be different
 */
static bool align_columns(struct grid_ctx *ctx, enum constraint want)
{
	bool found = false, given = ctx->axis[COLUMNS].given;
	int i;

	for (i = 0; i < ctx->item_count; i++)
		found = found || on_baseline(&ctx->item[i], COLUMNS);
	if (found == false || ctx->failed || ctx->content == NULL)
		return false;
	if (want != WANT_NONE)
		layout_forget_places(ctx->grid);
	if (given == false)
		place_tracks(&ctx->axis[COLUMNS], false);
	for (i = 0; i < ctx->item_count; i++)
		if (on_baseline(&ctx->item[i], COLUMNS) &&
				find_height(ctx, &ctx->item[i]) == false)
			return false;
	find_baselines(ctx, COLUMNS);
	if (given == false)
		list_wishes(ctx, COLUMNS);
	if (ctx->failed == false)
		align_baselines(ctx, COLUMNS);
	if (ctx->failed || given)
		return false;
	size_tracks(ctx, COLUMNS, want);
	return true;
}

/** Find the sizes and the places of the columns. */
static void size_columns(struct grid_ctx *ctx)
{
	if (ctx->axis[COLUMNS].given) {
		align_columns(ctx, WANT_NONE);
		return;
	}
	list_wishes(ctx, COLUMNS);
	if (ctx->failed)
		return;
	size_tracks(ctx, COLUMNS, WANT_NONE);
	place_tracks(&ctx->axis[COLUMNS], css_computed_align_overflow(
			ctx->grid->style, CSS_PROP_JUSTIFY_CONTENT) ==
			CSS_ALIGN_SAFE);
	if (align_columns(ctx, WANT_NONE))
		place_tracks(&ctx->axis[COLUMNS], css_computed_align_overflow(
				ctx->grid->style, CSS_PROP_JUSTIFY_CONTENT) ==
				CSS_ALIGN_SAFE);
}

/** Find the heights of all items for the widths of the columns. */
static bool find_heights(struct grid_ctx *ctx)
{
	int i;

	for (i = 0; i < ctx->item_count; i++)
		if (find_height(ctx, &ctx->item[i]) == false)
			return false;
	find_baselines(ctx, ROWS);
	return true;
}

/**
 * Add the wishes of the items of a subgrid.
 *
 * The first and the last item have the edges of the subgrid beside them, and
 * the other ones the difference between the gaps. The edges are there without
 * items too. See 9 in level 2.
 *
 * \param ctx      Grid layout context that gets the wishes
 * \param a        Axis
 * \param outer    Context of the grid around the subgrid
 * \param item     Item of the subgrid, for the rows it has its width
 * \param start    First track of the subgrid in ctx
 * \param extra    Space before and after the subgrid
 * \param flipped  Whether outer has the other direction than ctx
 */
static void add_subgrid(struct grid_ctx *ctx, int a,
		const struct grid_ctx *outer, const struct grid_item *item,
		int start, const float extra[2], bool flipped)
{
	struct outer link = { outer, item, outers };
	struct box *b = item->box;
	enum box_side side = first_side(outer, a);
	struct grid_ctx sub;
	const struct grid_item *c;
	struct wish *w;
	float edge[2], beside[2], half;
	int i, first, count = item->span[a];

	if (a == COLUMNS)
		find_edges(outer, b, 0);
	if (flipped)
		side = (side + 2) % 4;
	edge[0] = extra[0] + side_edge(b, side);
	edge[1] = extra[1] + side_edge(b, (side + 2) % 4);
	w = add_wish(ctx, a, start, 1);
	if (w != NULL)
		w->least = w->min = w->max = max(edge[0] + (count == 1 ?
				edge[1] : 0), 0);
	w = count == 1 ? NULL : add_wish(ctx, a, start + count - 1, 1);
	if (w != NULL)
		w->least = w->min = w->max = max(edge[1], 0);

	outers = &link;
	create(&sub, ctx->unit, b, a == ROWS ? b->width : -1, -1);
	sub.content = ctx->content;
	if (sub.failed == false)
		find_items(&sub);
	if (sub.failed == false)
		find_widths(&sub);
	if (sub.failed == false && a == ROWS) {
		size_columns(&sub);
		if (sub.failed == false && find_heights(&sub) == false)
			sub.failed = true;
	}
	half = (sub.axis[a].gap - ctx->axis[a].gap) / 2;
	flipped = flipped != sub.axis[a].flipped;
	for (i = 0; i < sub.item_count && sub.failed == false; i++) {
		c = &sub.item[i];
		first = flipped ? count - c->start[a] - c->span[a] :
				c->start[a];
		beside[0] = first == 0 ? edge[0] : half;
		beside[1] = first + c->span[a] == count ? edge[1] : half;
		if (is_subgrid(c->box, a))
			add_subgrid(ctx, a, &sub, c, start + first, beside,
					flipped);
		else
			add_item_wish(ctx, a, c, start + first, beside);
	}
	ctx->failed = ctx->failed || sub.failed;
	outers = link.next;
	destroy(&sub);
}

/** List what the items want from the tracks of an axis. */
static void list_wishes(struct grid_ctx *ctx, int a)
{
	static const float none[2] = { 0, 0 };
	const struct grid_item *item;
	int i;

	ctx->wish_count[a] = 0;
	for (i = 0; i < ctx->item_count && ctx->failed == false; i++) {
		item = &ctx->item[i];
		if (is_subgrid(item->box, a))
			add_subgrid(ctx, a, ctx, item, item->start[a], none,
					false);
		else
			add_item_wish(ctx, a, item, item->start[a], none);
	}
}

/**
 * Find the item that gives the grid its first or its last baseline.
 *
 * It is one whose baseline is aligned in the first or last row with items, or
 * else the first or last item of this row.
 */
static const struct box *baseline_item(const struct grid_ctx *ctx, bool last)
{
	const struct grid_item *item, *found = NULL;
	int i, row = last ? -1 : INT_MAX;

	for (i = 0; i < ctx->item_count; i++) {
		item = &ctx->item[i];
		row = last ? max(row, item->start[ROWS] + item->span[ROWS] -
				1) : min(row, item->start[ROWS]);
	}
	for (i = 0; i < ctx->item_count; i++) {
		item = &ctx->item[i];
		if (item->start[ROWS] > row ||
				item->start[ROWS] + item->span[ROWS] <= row)
			continue;
		if ((item->place[ROWS] == PLACE_BASELINE &&
				item->start[ROWS] == row) ||
				(item->place[ROWS] == PLACE_LAST_BASELINE &&
				item->start[ROWS] + item->span[ROWS] - 1 ==
				row))
			return item->box;
		if (found == NULL || (last ? item->start[COLUMNS] >=
				found->start[COLUMNS] : item->start[COLUMNS] <
				found->start[COLUMNS]))
			found = item;
	}
	return found == NULL ? NULL : found->box;
}

/**
 * Place an item on one axis, and return its offset in the area.
 *
 * \param item   the item
 * \param a      the axis
 * \param space  free space in the area
 * \param back   the offset is from the right side
 */
static float item_offset(const struct grid_item *item, int a, float space,
		bool back)
{
	struct box *b = item->box;
	enum box_side start = a == COLUMNS ? (back ? RIGHT : LEFT) : TOP;
	bool first = b->margin[start] == AUTO;
	bool last = b->margin[(start + 2) % 4] == AUTO;

	if (first || last)
		return space <= 0 || first == false ? 0 : last ? space / 2 :
				space;
	if (space < 0 && layout_place_is_safe(b, b->parent, a == COLUMNS))
		return 0;
	switch (item->place[a]) {
	case PLACE_CENTER:
		return space / 2;
	case PLACE_END:
		return space;
	case PLACE_BASELINE:
	case PLACE_LAST_BASELINE:
		return item->at_end[a] ? space - item->shift[a] :
				item->shift[a];
	default:
		return 0;
	}
}

/* exported function documented in html/layout_internal.h */
bool layout_has_percent(const struct box *b)
{
	const struct box *c;
	css_fixed value;
	css_unit unit;

	for (c = b->children; c != NULL; c = c->next) {
		if (c->type == BOX_INLINE_CONTAINER ||
				c->type == BOX_FLOAT_LEFT ||
				c->type == BOX_FLOAT_RIGHT) {
			if (layout_has_percent(c))
				return true;
			continue;
		}
		if (c->style == NULL || c->type == BOX_TEXT)
			continue;
		if ((css_computed_height(c->style, &value, &unit) ==
				CSS_HEIGHT_SET && css_unit_has_percent(value, unit)) ||
				(ns_computed_min_height(c->style, &value,
				&unit) == CSS_MIN_HEIGHT_SET &&
				css_unit_has_percent(value, unit)) ||
				(css_computed_max_height(c->style, &value,
				&unit) == CSS_MAX_HEIGHT_SET &&
				css_unit_has_percent(value, unit)) ||
				layout_height_stretches(c->style))
			return true;
	}
	return false;
}

/** Give a picture without a width of its own the width for its height. */
static void fit_picture(const struct grid_ctx *ctx,
		const struct grid_item *item, int area, int height)
{
	struct box *b = item->box;
	int width, least, most;

	find_limits(ctx, b, COLUMNS, area, &width, &least, &most);
	if (width >= 0)
		return;
	width = AUTO;
	layout_get_object_dimensions(ctx->unit, b, &width, &height, least,
			most, -1, -1);
	b->width = width;
}

/** Give an item its final height and its place. */
static bool place_item(struct grid_ctx *ctx, struct grid_item *item)
{
	struct box *b = item->box, *grid = ctx->grid;
	float start[2], end[2], x;
	int size, least, most, height = b->height, outer, a, edge[2];
	bool sub = is_subgrid(b, ROWS);

	for (a = 0; a < 2; a++) {
		area_edges(ctx, item, a, edge);
		start[a] = edge[0];
		end[a] = edge[1];
	}
	find_limits(ctx, b, ROWS, end[ROWS] - start[ROWS], &size, &least,
			&most);
	outer = lh__delta_outer_height(b);
	if (size >= 0)
		height = size;
	else if (stretches(item, ROWS))
		height = max(end[ROWS] - start[ROWS] - outer, 0);
	height = keep_between(height, least, most);
	if (sub)
		height = max(end[ROWS] - start[ROWS] - outer, 0);
	if (layout_has_picture(b) && height != b->height &&
			stretches(item, COLUMNS) == false)
		fit_picture(ctx, item, end[COLUMNS] - start[COLUMNS], height);
	if ((size >= 0 || stretches(item, ROWS)) &&
			(layout_has_percent(b) || b->type == BOX_TABLE))
		b->flags |= SIZE_KNOWN;
	if (sub)
		b->flags |= SIZE_KNOWN;
	if (height != b->height || (b->flags & SIZE_KNOWN) != 0) {
		b->height = height;
		if (layout_has_picture(b) == false && lay_out(ctx, item,
				b->width) == false)
			return false;
		b->height = height;
	}
	outer = lh__delta_outer_width(b) + b->width;
	x = start[COLUMNS] + floorf(item_offset(item, COLUMNS, end[COLUMNS] -
			start[COLUMNS] - outer, ctx->rtl));
	if (ctx->rtl)
		x = grid->width - x - outer;
	b->x = grid->padding[LEFT] + x + lh__non_auto_margin(b, LEFT) +
			b->border[LEFT].width;
	outer = lh__delta_outer_height(b) + b->height;
	b->y = grid->padding[TOP] + start[ROWS] + floorf(item_offset(item, ROWS,
			end[ROWS] - start[ROWS] - outer, false)) +
			lh__non_auto_margin(b, TOP) + b->border[TOP].width;
	return true;
}

/** Remember where the tracks are, for scripts and absolute boxes. */
static void keep_tracks(struct grid_ctx *ctx)
{
	struct grid_tracks *kept;
	struct axis *axis;
	size_t count = ctx->axis[0].count + ctx->axis[1].count;
	float *at;
	int a, i;

	talloc_free(ctx->grid->tracks);
	kept = talloc_size(ctx->grid, sizeof(*kept) + 2 * count *
			sizeof(float));
	ctx->grid->tracks = kept;
	if (kept == NULL)
		return;
	at = (float *)(kept + 1);
	for (a = 0; a < 2; a++) {
		axis = &ctx->axis[a];
		kept->count[a] = axis->count;
		kept->before[a] = axis->before;
		kept->start[a] = at;
		kept->size[a] = at + axis->count;
		for (i = 0; i < axis->count; i++) {
			kept->start[a][i] = axis->start[i];
			kept->size[a][i] = max(axis->track[i].base, 0);
		}
		at += 2 * axis->count;
	}
}

/** Find the heights of the rows. */
static void size_rows(struct grid_ctx *ctx, float height)
{
	struct grid_ctx again;
	struct axis *rows = &ctx->axis[ROWS];

	if (rows->percent && rows->available != height) {
		create(&again, ctx->unit, ctx->grid,
				ctx->axis[COLUMNS].available, height);
		again.item = ctx->item;
		again.item_count = ctx->item_count;
		again.axis[ROWS].before = rows->before;
		if (again.axis[ROWS].explicit == rows->explicit &&
				again.failed == false) {
			add_implicit(&again, ROWS);
			free(rows->track);
			free(rows->name);
			free(rows->start);
			*rows = again.axis[ROWS];
			memset(&again.axis[ROWS], 0, sizeof(*rows));
		}
		ctx->failed = ctx->failed || again.failed;
		again.item = NULL;
		destroy(&again);
	}
	if (rows->given)
		return;
	rows->available = height;
	if (ctx->failed == false)
		size_tracks(ctx, ROWS, WANT_NONE);
}

/** Add up the shares of the free space that the rows take. */
static float flexible_sum(const struct grid_ctx *ctx)
{
	const struct axis *rows = &ctx->axis[ROWS];
	float sum = 0;
	int i;

	for (i = 0; i < rows->count; i++)
		if (rows->track[i].max_kind == SIZE_FLEX)
			sum += rows->track[i].max;
	return sum;
}

/* exported function documented in html/layout_internal.h */
int layout_grid_fixed_height(const css_unit_ctx *unit, struct box *grid,
		const struct box *item, int height)
{
	const char *rows = template_of(grid, ROWS);
	const char *others = text_of(css_computed_grid_auto_rows(grid->style));
	struct grid_ctx ctx;
	float area = -1;
	int i;

	if (height == AUTO && (rows == NULL || strpbrk(rows, "0123456789") ==
			NULL) && (others == NULL || strpbrk(others, "0123456789") ==
			NULL))
		return AUTO;
	if (box_count_children(grid) > FIXED_ITEMS)
		return AUTO;
	create(&ctx, unit, grid, -1, height == AUTO ? -1 : height);
	if (ctx.failed == false)
		find_items(&ctx);
	for (i = 0; i < ctx.item_count && ctx.failed == false; i++)
		if (ctx.item[i].box == item)
			area = early_area(&ctx, &ctx.item[i]);
	destroy(&ctx);
	return area < 0 ? AUTO : (int)to_pixel(area);
}

/** Whether a width in a subgrid can depend on the heights of its rows. */
static bool has_ratio_item(const struct box *grid)
{
	const struct box *b;

	for (b = grid->children; b != NULL; b = b->next)
		if (css_computed_aspect_ratio(b->style) != NULL ||
				layout_has_picture(b) || b->height_limits)
			return true;
	return false;
}

/**
 * Find how wide the items want to be now that the rows have their heights.
 *
 * This is for items whose width depends on their height. See 12.1.
 *
 * \return whether the columns can have other sizes now
 */
static bool change_widths(struct grid_ctx *ctx)
{
	struct grid_item *item;
	int i, height, low, high;
	bool changed = false, content = false;
	float area, old[3];

	for (i = 0; i < ctx->axis[COLUMNS].count; i++)
		content = content || by_content(ctx->axis[COLUMNS].track[i].
				min_kind) || by_content(ctx->axis[COLUMNS].
				track[i].max_kind);
	for (i = 0; i < ctx->item_count && content; i++) {
		item = &ctx->item[i];
		if (is_subgrid(item->box, ROWS) && is_subgrid(item->box,
				COLUMNS)) {
			changed = changed || has_ratio_item(item->box);
			continue;
		}
		if (item->box->height_limits == false ||
				is_any_subgrid(item->box))
			continue;
		area = area_size(ctx, item, ROWS);
		style_height(ctx, item, area, &height, &low, &high);
		if (height < 0)
			continue;
		if (layout_has_picture(item->box) == false)
			layout_minmax_again(item->box, keep_between(height,
					low, high), ctx->content);
		old[0] = item->min[COLUMNS];
		old[1] = item->max[COLUMNS];
		old[2] = item->least[COLUMNS];
		find_width(ctx, item, area);
		changed = changed || old[0] != item->min[COLUMNS] ||
				old[1] != item->max[COLUMNS] ||
				old[2] != item->least[COLUMNS];
	}
	return changed;
}

/**
 * Find the sizes and the places of the rows and columns.
 *
 * \param ctx     Grid layout context, its items know how wide they want to be
 * \param height  Height of the grid, or AUTO, updated to the used height
 * \return true on success, false on memory exhaustion
 */
static bool size_grid(struct grid_ctx *ctx, int *height)
{
	struct box *grid = ctx->grid;
	int size, least, most;
	bool automatic = *height == AUTO;

	size_columns(ctx);
	if (ctx->failed || find_heights(ctx) == false)
		return false;
	if (ctx->axis[ROWS].given == false)
		list_wishes(ctx, ROWS);
	if (ctx->failed == false)
		align_baselines(ctx, ROWS);
	if (ctx->failed)
		return false;
	if (ctx->axis[ROWS].given) {
		if (automatic)
			*height = ctx->axis[ROWS].available;
		return true;
	}
	size_rows(ctx, automatic ? -1 : *height);
	if (automatic) {
		size = layout_contain_size(ctx->unit, grid, false,
				to_pixel(total(&ctx->axis[ROWS])));
		find_limits(ctx, grid, ROWS, container_base(ctx, ROWS),
				height, &least, &most);
		*height = keep_between(size, least, most);
		if (*height > size || ctx->axis[ROWS].percent ||
				(*height < size && flexible_sum(ctx) > 0) ||
				(flexible_sum(ctx) > 0 &&
				flexible_sum(ctx) < 1))
			size_rows(ctx, *height);
	}
	if (ctx->failed)
		return false;
	size = to_pixel(total(&ctx->axis[ROWS]));
	if ((grid->flags & RATIO_HEIGHT) != 0 && size > *height &&
			layout_ratio_grows(grid, false)) {
		find_limits(ctx, grid, ROWS, container_base(ctx, ROWS),
				height, &least, &most);
		*height = keep_between(size, least, most);
	}
	ctx->axis[ROWS].available = *height;
	place_tracks(&ctx->axis[ROWS], css_computed_align_overflow(grid->style,
			CSS_PROP_ALIGN_CONTENT) == CSS_ALIGN_SAFE);
	return true;
}

/* exported function documented in html/layout_internal.h */
int layout_grid_room(const css_unit_ctx *unit, struct box *grid,
		const struct box *item, int height)
{
	const struct axis *rows;
	const struct track *t;
	struct grid_ctx ctx;
	float room = -1;
	int i, j;

	if (box_count_children(grid) > FIXED_ITEMS)
		return AUTO;
	create(&ctx, unit, grid, -1, height == AUTO ? -1 : height);
	if (ctx.failed == false)
		find_items(&ctx);
	for (i = 0; i < ctx.item_count && ctx.failed == false; i++) {
		if (ctx.item[i].box != item)
			continue;
		rows = &ctx.axis[ROWS];
		t = &rows->track[ctx.item[i].start[ROWS]];
		room = gaps(rows, ctx.item[i].start[ROWS],
				ctx.item[i].span[ROWS]);
		for (j = 0; j < ctx.item[i].span[ROWS] && room >= 0; j++) {
			if (t[j].max_kind == SIZE_LENGTH)
				room += t[j].min_kind == SIZE_LENGTH ?
						max(t[j].min, t[j].max) :
						t[j].max;
			else
				room = height == AUTO ? -1 : room + height;
		}
	}
	destroy(&ctx);
	if (room < 0)
		return AUTO;
	return height == AUTO ? (int)roundf(room) :
			min((int)roundf(room), height);
}

/* exported function documented in html/layout_internal.h */
bool layout_grid(struct box *grid, html_content *content)
{
	struct grid_ctx ctx;
	int i, size, least, most, height = grid->height, used;
	bool success = false;
	struct outer link = { &ctx, NULL, NULL };
	struct box *b;

	for (b = grid->children; b != NULL; b = b->next) {
		if (lh__box_is_absolute(b)) {
			b->x = grid->padding[LEFT];
			b->y = grid->padding[TOP];
			b->flags &= ~FROM_RIGHT;
			b->from_bottom = false;
		}
	}
	if (height != AUTO) {
		ctx.unit = &content->unit_len_ctx;
		ctx.grid = grid;
		find_limits(&ctx, grid, ROWS, container_base(&ctx, ROWS),
				&size, &least, &most);
		height = keep_between(height, least, most);
	}
	create(&ctx, &content->unit_len_ctx, grid, grid->width,
			height == AUTO ? -1 : height);
	ctx.content = content;
	if (ctx.failed == false)
		find_items(&ctx);
	if (ctx.failed)
		goto cleanup;

	find_widths(&ctx);
	used = height;
	if (size_grid(&ctx, &used) == false)
		goto cleanup;
	if (change_widths(&ctx)) {
		used = height;
		if (size_grid(&ctx, &used) == false)
			goto cleanup;
	}
	grid->height = used;

	for (i = 0; i < ctx.item_count; i++)
		if (place_item(&ctx, &ctx.item[i]) == false)
			goto cleanup;
	link.next = outers;
	outers = &link;
	for (i = 0; i < ctx.item_count; i++) {
		link.item = &ctx.item[i];
		if (layout_item_place(content, ctx.item[i].box,
				ctx.item[i].wanted) == false)
			break;
	}
	outers = link.next;
	if (i < ctx.item_count)
		goto cleanup;
	keep_tracks(&ctx);
	layout_baseline_keep(grid, baseline_item(&ctx, false),
			baseline_item(&ctx, true));
	success = true;

cleanup:
	destroy(&ctx);
	return success;
}

/* exported function documented in html/layout_internal.h */
void layout_grid_minmax(struct box *grid, const html_content *content,
		int *min_width, int *max_width)
{
	struct grid_ctx ctx;
	struct box *b;
	int height = AUTO;

	for (b = grid->children; b != NULL; b = b->next)
		if (layout_has_picture(b) || css_computed_aspect_ratio(
				b->style) != NULL)
			break;
	if (b != NULL)
		height = layout_style_height(&content->unit_len_ctx, grid);
	create(&ctx, &content->unit_len_ctx, grid, -1, height == AUTO ? -1 :
			height);
	if (ctx.failed == false)
		find_items(&ctx);
	ctx.content = (html_content *)content;
	if (ctx.failed == false) {
		find_widths(&ctx);
		list_wishes(&ctx, COLUMNS);
	}
	if (ctx.failed == false) {
		size_tracks(&ctx, COLUMNS, WANT_MIN_CONTENT);
		align_columns(&ctx, WANT_MIN_CONTENT);
		*min_width = ceilf(total(&ctx.axis[COLUMNS]) - 0.001f);
		size_tracks(&ctx, COLUMNS, WANT_MAX_CONTENT);
		*max_width = max(ceilf(total(&ctx.axis[COLUMNS]) - 0.001f),
				*min_width);
	}
	destroy(&ctx);
}

/** Write the names of a line. */
static void dump_names(FILE *f, const struct axis *axis, int line)
{
	const char *before = " [";
	int i;

	for (i = 0; i < axis->name_count; i++) {
		if (axis->name[i].line != line ||
				axis->name[i].suffix[0] != '\0')
			continue;
		fprintf(f, "%s%.*s", before, axis->name[i].length,
				axis->name[i].name);
		before = " ";
	}
	if (before[1] == '\0')
		fputc(']', f);
}

/** Write the names that a subgrid gives its lines. */
static void dump_subgrid(FILE *f, const struct axis *axis)
{
	int line, i;
	const char *before;

	fprintf(f, " subgrid");
	for (line = 0; line <= axis->count; line++) {
		fprintf(f, " [");
		before = "";
		for (i = 0; i < axis->own_names; i++) {
			if (axis->name[i].line != line)
				continue;
			fprintf(f, "%s%.*s", before, axis->name[i].length,
					axis->name[i].name);
			before = " ";
		}
		fputc(']', f);
	}
	fputc(' ', f);
}

/* exported function documented in html/layout_internal.h */
void layout_grid_dump(FILE *f, struct box *grid, html_content *content)
{
	const struct grid_tracks *kept = grid->tracks;
	struct grid_ctx ctx;
	const struct axis *axis;
	int a, i, at;

	create(&ctx, &content->unit_len_ctx, grid, grid->mode == 0 ?
			grid->width : grid->height, grid->mode == 0 ?
			grid->height : grid->width);
	for (a = 0; a < 2; a++) {
		axis = &ctx.axis[a];
		fprintf(f, a == COLUMNS ? " grid-template-columns:" :
				" grid-template-rows:");
		if (axis->sub) {
			dump_subgrid(f, axis);
			continue;
		}
		if (kept->count[a] == 0)
			fprintf(f, " none");
		for (at = 0; at < kept->count[a]; at++) {
			i = at - kept->before[a];
			if (i >= 0 && i <= axis->explicit)
				dump_names(f, axis, i);
			fprintf(f, " %.6gpx", kept->size[a][at]);
		}
		if (at > 0 && at == kept->before[a] + axis->explicit)
			dump_names(f, axis, axis->explicit);
		fputc(' ', f);
	}
	destroy(&ctx);
}

/** Get the place of a line that a style gives, or a default. */
static float line_place(const struct grid_tracks *kept, int a, int line,
		bool end, float other)
{
	line += kept->before[a];
	if (line < 0 || line > kept->count[a])
		return other;
	if (line == 0 && end == false)
		return kept->count[a] == 0 ? 0 : kept->start[a][0];
	if (line == kept->count[a] || end)
		return line == 0 ? kept->count[a] == 0 ? 0 : kept->start[a][0] :
				kept->start[a][line - 1] +
				kept->size[a][line - 1];
	while (line > 0 && line < kept->count[a] - 1 &&
			kept->size[a][line] == 0 && kept->start[a][line] ==
			kept->start[a][line - 1] + kept->size[a][line - 1])
		line++;
	return kept->start[a][line];
}

/* exported function documented in html/layout_internal.h */
void layout_grid_area(struct box *grid, const struct box *b,
		html_content *content, struct rect *area)
{
	struct grid_ctx ctx;
	struct line_spec spec[2];
	const struct axis *axis;
	float side[2][2], left;
	int a, start, end, size[2] = { grid->width, grid->height };

	create(&ctx, &content->unit_len_ctx, grid, grid->width, grid->height);
	for (a = 0; a < 2; a++) {
		enum box_side first = a == COLUMNS ? LEFT : TOP;
		enum box_side last = a == COLUMNS ? RIGHT : BOTTOM;

		if (a == COLUMNS && ctx.rtl) {
			first = RIGHT;
			last = LEFT;
		}
		axis = &ctx.axis[a];
		side[a][0] = -grid->padding[first];
		side[a][1] = size[a] + grid->padding[last];
		read_lines(b, a, spec);
		if (grid->tracks == NULL)
			continue;
		start = end = INT_MIN;
		if (spec[0].kind == LINE_NUMBER)
			start = find_line(axis, &spec[0], false);
		if (spec[1].kind == LINE_NUMBER)
			end = find_line(axis, &spec[1], true);
		if (spec[1].kind == LINE_SPAN && start != INT_MIN)
			end = find_span(axis, &spec[1], start, 1);
		if (spec[0].kind == LINE_SPAN && end != INT_MIN)
			start = find_span(axis, &spec[0], end, -1);
		if (start != INT_MIN && end != INT_MIN && start >= end) {
			int swap = start;
			start = end;
			end = start == swap ? INT_MIN : swap;
		}
		if (start != INT_MIN)
			side[a][0] = line_place(grid->tracks, a, start, false,
					side[a][0]);
		if (end != INT_MIN)
			side[a][1] = line_place(grid->tracks, a, end, true,
					side[a][1]);
		if (side[a][1] < side[a][0])
			side[a][1] = side[a][0];
	}
	if (ctx.rtl) {
		left = grid->width - side[COLUMNS][1];
		side[COLUMNS][1] = grid->width - side[COLUMNS][0];
		side[COLUMNS][0] = left;
	}
	area->x0 = grid->padding[LEFT] + to_pixel(side[COLUMNS][0]);
	area->x1 = grid->padding[LEFT] + to_pixel(side[COLUMNS][1]);
	area->y0 = grid->padding[TOP] + to_pixel(side[ROWS][0]);
	area->y1 = grid->padding[TOP] + to_pixel(side[ROWS][1]);
	destroy(&ctx);
}

/* exported function documented in html/layout_internal.h */
float layout_grid_static(const struct box *grid, const struct box *b,
		bool across, int space)
{
	struct grid_ctx ctx = { .grid = (struct box *)grid };
	unsigned char frame = layout_frame;
	enum place place;

	ctx.rtl = css_computed_direction(grid->style) == CSS_DIRECTION_RTL;
	layout_frame = grid->mode;
	place = read_place(&ctx, b, across ? COLUMNS : ROWS);
	layout_frame = frame;
	if (place == PLACE_LAST_BASELINE)
		place = PLACE_END;
	if (ctx.rtl && across)
		place = place == PLACE_CENTER ? PLACE_CENTER :
				place == PLACE_END ? PLACE_START : PLACE_END;
	return place == PLACE_CENTER ? space / 2 : place == PLACE_END ||
			place == PLACE_LAST_BASELINE ? space : 0;
}
