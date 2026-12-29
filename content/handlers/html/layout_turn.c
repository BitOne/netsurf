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
 * Implementation of the layout of vertical text.
 */

#include <assert.h>
#include <limits.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <dom/dom.h>
#include <dom/core/script.h>

#include "utils/log.h"
#include "utils/utils.h"
#include "content/content_protected.h"
#include "css/utils.h"
#include "desktop/scrollbar.h"

#include "html/html.h"
#include "html/private.h"
#include "html/box.h"
#include "html/form_internal.h"
#include "html/layout.h"
#include "html/layout_internal.h"
#include "html/layout_contain.h"
#include "html/layout_table.h"
#include "html/layout_turn.h"

/** Number of lists of turned styles, a power of two */
#define TURNED_LISTS 256

/** A style that was turned from the frame of the window. */
struct turned_style {
	css_computed_style *own;
	css_computed_style *turned;
	unsigned char frame;
	struct turned_style *next_own;
	struct turned_style *next_turned;
};

/** How the sides of boxes move from one frame to another. */
struct turn {
	unsigned char to;
	unsigned char from[4]; /**< old side of each new side */
	bool across; /**< whether the axes are swapped */
};

unsigned char layout_frame = 0;

/** Lists by the style of the window, and by the turned one */
static struct turned_style **turned_styles;
/** Room for the lines of the next box, or AUTO */
static int turned_room = AUTO;
/** Page that is laid out */
static html_content *turned_content;

/** Get the physical side of each side of a frame. */
static const unsigned char *frame_sides(unsigned char frame)
{
	static unsigned char sides[CSS_WRITING_MODE_SIDEWAYS_LR + 1][4];
	int i;

	if (sides[0][1] == 0)
		for (i = 0; i <= CSS_WRITING_MODE_SIDEWAYS_LR; i++)
			css_writing_mode_sides(i, false, sides[i]);
	return sides[frame];
}

/** Find out how to go from one frame to another. */
static void find_turn(unsigned char frame, unsigned char to, struct turn *turn)
{
	const unsigned char *old = frame_sides(frame), *new = frame_sides(to);
	int i, j;

	turn->to = to;
	for (i = 0; i < 4; i++)
		for (j = 0; j < 4; j++)
			if (old[j] == new[i])
				turn->from[i] = j;
	turn->across = (turn->from[0] & 1) != 0;
}

/* exported function documented in html/layout_turn.h */
bool layout_frames_cross(unsigned char a, unsigned char b)
{
	return (a == 0) != (b == 0);
}

/* exported function documented in html/layout_turn.h */
unsigned char layout_style_frame(const css_computed_style *style)
{
	uint8_t mode = css_computed_writing_mode(style);

	return mode == CSS_WRITING_MODE_HORIZONTAL_TB ? 0 : mode;
}

/* exported function documented in html/layout_turn.h */
void layout_note_style(html_content *content, const css_computed_style *style)
{
	if (style != NULL && layout_style_frame(style) != 0)
		content->has_vertical = true;
}

/** Get the list of a style. */
static size_t list_of(const css_computed_style *style)
{
	return ((uintptr_t) style >> 4 ^ (uintptr_t) style >> 13) &
			(TURNED_LISTS - 1);
}

/**
 * Get the style of a box in another frame.
 *
 * \param style  style in the current frame
 * \param to     the other frame
 */
static css_computed_style *turn_style(css_computed_style *style,
		unsigned char to)
{
	struct turned_style *s, **own, **turned;
	struct turn turn;

	if (style == NULL)
		return NULL;
	if (turned_styles == NULL) {
		turned_styles = calloc(2 * TURNED_LISTS,
				sizeof(*turned_styles));
		if (turned_styles == NULL)
			abort();
	}
	if (layout_frame != 0) {
		for (s = turned_styles[TURNED_LISTS + list_of(style)];
				s != NULL && s->turned != style;
				s = s->next_turned)
			;
		if (s != NULL)
			style = s->own;
	}
	if (to == 0)
		return style;
	own = &turned_styles[list_of(style)];
	for (s = *own; s != NULL; s = s->next_own)
		if (s->own == style && s->frame == to)
			return s->turned;
	s = malloc(sizeof(*s));
	find_turn(0, to, &turn);
	if (s == NULL || css_computed_style_turn(style, turn.from,
			&s->turned) != CSS_OK)
		abort();
	s->own = style;
	s->frame = to;
	s->next_own = *own;
	*own = s;
	turned = &turned_styles[TURNED_LISTS + list_of(s->turned)];
	s->next_turned = *turned;
	*turned = s;
	return s->turned;
}

/** Size of a box with its padding on one axis, before its place is known. */
static int outer_size(const struct box *box, bool wide)
{
	int size = wide ? box->width : box->height;

	if (size == AUTO || size == UNKNOWN_WIDTH)
		size = 0;
	return size + box->padding[wide ? LEFT : TOP] +
			box->padding[wide ? RIGHT : BOTTOM];
}

/**
 * Turn the place of a box around.
 *
 * \param turn    how the sides move
 * \param x       place in the parent, updated
 * \param y       the same from the top
 * \param width   width of the box with its padding
 * \param height  its height
 * \param wide    width of the parent with its padding
 * \param high    its height
 */
static void turn_place(const struct turn *turn, int *x, int *y, int width,
		int height, int wide, int high)
{
	unsigned int side[4] = { *y, (unsigned int) wide - *x - width,
			(unsigned int) high - *y - height, *x };

	*x = side[turn->from[LEFT]];
	*y = side[turn->from[TOP]];
}

/**
 * Turn the corner of a box that its static place is for.
 *
 * \param turn   how the sides move
 * \param box    absolute box
 * \param point  the static place is a point, or else it is always the first
 *               corner
 */
static void turn_corner(const struct turn *turn, struct box *box, bool point)
{
	bool last[2] = { box->from_bottom, (box->flags & FROM_RIGHT) != 0 };
	int left = turn->from[LEFT], top = turn->from[TOP];

	box->flags &= ~FROM_RIGHT;
	box->from_bottom = false;
	if (point == false)
		return;
	if (last[left & 1] != (left == RIGHT || left == BOTTOM))
		box->flags |= FROM_RIGHT;
	box->from_bottom = last[top & 1] != (top == RIGHT || top == BOTTOM);
}

/** Turn the sides of a box, but not its place. */
static void turn_sides(const struct turn *turn, struct box *box)
{
	int margin[4], padding[4], i, size;
	struct box_border border[4];
	box_flags bars = 0;

	memcpy(margin, box->margin, sizeof(margin));
	memcpy(padding, box->padding, sizeof(padding));
	memcpy(border, box->border, sizeof(border));
	for (i = 0; i < 4; i++) {
		box->margin[i] = margin[turn->from[i]];
		box->padding[i] = padding[turn->from[i]];
		box->border[i] = border[turn->from[i]];
	}
	if (turn->across == false)
		return;
	if (box->width != UNKNOWN_WIDTH) {
		size = box->width;
		box->width = box->height;
		box->height = size;
	}
	if ((box->flags & NATURAL_SIZE) != 0) {
		size = box->natural[0];
		box->natural[0] = box->natural[1];
		box->natural[1] = size;
	}
	if ((box->flags & HAS_BAR_X) != 0)
		bars |= HAS_BAR_Y;
	if ((box->flags & HAS_BAR_Y) != 0)
		bars |= HAS_BAR_X;
	box->flags = (box->flags & ~(HAS_BAR_X | HAS_BAR_Y)) | bars;
}

/** Whether a box has text to edit, which is always horizontal. */
static bool has_edited_text(const struct box *box)
{
	return box->gadget != NULL && (box->gadget->type == GADGET_TEXTAREA ||
			box->gadget->type == GADGET_PASSWORD ||
			box->gadget->type == GADGET_TEXTBOX);
}

/** Whether a box is out of the flow, so that its place may be a static one. */
static bool is_placed_later(const struct box *box)
{
	return box->style != NULL && box->type != BOX_TEXT &&
			box->type != BOX_INLINE_END && lh__box_is_absolute(box);
}

/**
 * Get the size that counts for the static place of an absolute box.
 *
 * A flex container places a box of a known size. Other places are points.
 */
static int static_size(const struct box *box, bool wide)
{
	const struct box *parent = box->parent;

	if (parent == NULL || parent->style == NULL ||
			lh__box_is_flex_container(parent) == false ||
			lh__box_is_grid(parent) ||
			box->width == UNKNOWN_WIDTH || box->height == AUTO)
		return 0;
	return outer_size(box, wide) + (wide ? lh__non_auto_margin(box, LEFT) +
			lh__non_auto_margin(box, RIGHT) +
			box->border[LEFT].width + box->border[RIGHT].width :
			lh__non_auto_margin(box, TOP) +
			lh__non_auto_margin(box, BOTTOM) +
			box->border[TOP].width + box->border[BOTTOM].width);
}

/**
 * Turn the boxes in a list with what is in them.
 *
 * \param turn        how the sides move
 * \param box         first box
 * \param wide        width of the parent with its padding
 * \param high        its height
 * \param float_wide  width of the box that floats are placed in
 * \param float_high  its height
 */
static void turn_boxes(const struct turn *turn, struct box *box, int wide,
		int high, int float_wide, int float_high)
{
	int width, height;
	bool floats;

	for (; box != NULL; box = box->next) {
		width = outer_size(box, true);
		height = outer_size(box, false);
		floats = box->float_children != NULL || box->multicol != NULL;
		turn_boxes(turn, box->children, width, height,
				floats ? width : float_wide,
				floats ? height : float_high);
		if (box->list_marker != NULL)
			turn_boxes(turn, box->list_marker, width, height,
					width, height);
		if (box->type == BOX_TABLE)
			turn_boxes(turn, box->contents, width, height, width,
					height);
		if (is_placed_later(box)) {
			width = static_size(box, true);
			height = static_size(box, false);
			turn_place(turn, &box->x, &box->y, width, height, wide,
					high);
			turn_corner(turn, box, width == 0 && height == 0);
		} else if (lh__box_is_float_box(box)) {
			turn_place(turn, &box->x, &box->y, width, height,
					float_wide, float_high);
		} else {
			turn_place(turn, &box->x, &box->y, width, height,
					wide, high);
		}
		turn_sides(turn, box);
		box->style = turn_style(box->style, turn->to);
		box->space_style = turn_style((css_computed_style *)
				box->space_style, turn->to);
	}
}

/** Turn what is in a box, and the box without its place. */
static void turn_inside(const struct turn *turn, struct box *box)
{
	int x = box->x, y = box->y;
	bool from_bottom = box->from_bottom;
	box_flags from_right = box->flags & FROM_RIGHT;
	struct box *next = box->next;

	box->next = NULL;
	turn_boxes(turn, box, 0, 0, 0, 0);
	box->next = next;
	box->x = x;
	box->y = y;
	box->from_bottom = from_bottom;
	box->flags = (box->flags & ~FROM_RIGHT) | from_right;
}

/* exported function documented in html/layout_turn.h */
void layout_turn_copy(struct box *copy, const struct box *box,
		unsigned char from)
{
	unsigned char frame = layout_frame;
	struct turn turn;

	*copy = *box;
	if (from == frame)
		return;
	find_turn(from, frame, &turn);
	turn_sides(&turn, copy);
	layout_frame = from;
	copy->style = turn_style(box->style, frame);
	layout_frame = frame;
}

/** Find the box that the sizes of another one depend on. */
static struct box *container_of(struct box *box)
{
	struct box *b = box->parent;

	if (box->float_container != NULL && (b == NULL ||
			lh__box_is_float_box(b) == false))
		b = box->float_container;

	while (b != NULL && (b->type == BOX_INLINE_CONTAINER ||
			lh__box_is_float_box(b)))
		b = b->parent;
	return b;
}

/* exported function documented in html/layout_turn.h */
void layout_turn(struct box *box, unsigned char frame, bool sizes,
		struct layout_turned *old)
{
	struct box *block = container_of(box);
	struct turn turn;

	old->frame = layout_frame;
	old->parent = box->parent;
	old->float_container = box->float_container;
	old->room = turned_room;
	turned_room = AUTO;
	find_turn(layout_frame, frame, &turn);
	turn_inside(&turn, box);
	layout_frame = frame;
	if (block == NULL)
		return;
	layout_turn_copy(&old->stand, block, old->frame);
	old->stand.type = BOX_BLOCK;
	old->stand.parent = old->stand.float_container = NULL;
	old->stand.children = old->stand.last = NULL;
	old->stand.next = old->stand.prev = NULL;
	old->stand.flags &= ~(SIZE_KNOWN | RATIO_HEIGHT);
	if (sizes == false)
		old->stand.height = AUTO;
	else if (turn.across && old->stand.height != AUTO &&
			old->stand.height != UNKNOWN_WIDTH)
		old->stand.flags |= SIZE_KNOWN;
	else if (turn.across == false)
		old->stand.flags |= block->flags & (SIZE_KNOWN | RATIO_HEIGHT);
	box->parent = &old->stand;
	box->float_container = NULL;
}

/* exported function documented in html/layout_turn.h */
void layout_turn_back(struct box *box, const struct layout_turned *old)
{
	struct turn turn;

	find_turn(layout_frame, old->frame, &turn);
	turn_inside(&turn, box);
	layout_frame = old->frame;
	turned_room = old->room;
	box->parent = old->parent;
	box->float_container = old->float_container;
}

/* exported function documented in html/layout_turn.h */
void layout_turn_absolute(struct box *box, const struct box *block,
		unsigned char to, bool placed)
{
	int wide = outer_size(block, true), high = outer_size(block, false);
	int width = placed ? outer_size(box, true) : static_size(box, true);
	int height = placed ? outer_size(box, false) : static_size(box, false);
	int x = box->x, y = box->y;
	struct turn turn;

	find_turn(layout_frame, to, &turn);
	turn_inside(&turn, box);
	turn_place(&turn, &x, &y, width, height, wide, high);
	turn_corner(&turn, box, placed || (width == 0 && height == 0));
	box->x = x;
	box->y = y;
	layout_frame = to;
}

/** Give a list of boxes their frames. Returns whether a width depends on it. */
static bool set_frames(struct box *box, unsigned char around)
{
	bool changed = false, inner;
	unsigned char frame;

	for (; box != NULL; box = box->next) {
		frame = around;
		switch (box->type) {
		case BOX_TEXT:
		case BOX_INLINE_END:
		case BOX_BR:
		case BOX_TABLE_ROW:
		case BOX_TABLE_ROW_GROUP:
			break;
		default:
			if (box->style == NULL || lh__box_is_object(box) ||
					(box->type == BOX_INLINE &&
					box->gadget == NULL) || (box->flags &
					(NATURAL_SIZE | IS_REPLACED)) != 0)
				break;
			frame = layout_style_frame(box->style);
			break;
		}
		if (has_edited_text(box))
			frame = 0;
		box->mode = frame;
		inner = set_frames(box->children, frame);
		if (box->list_marker != NULL)
			set_frames(box->list_marker, frame);
		if (inner || layout_frames_cross(frame, around)) {
			box->max_width = UNKNOWN_MAX_WIDTH;
			changed = true;
		}
	}
	return changed;
}

/* exported function documented in html/layout_turn.h */
html_content *layout_turn_start(html_content *content)
{
	html_content *before = turned_content;
	struct box *doc = content->layout, *b;
	unsigned char frame;

	turned_content = content;
	layout_frame = 0;
	turned_room = AUTO;
	if (content->has_vertical == false)
		return before;
	frame = layout_style_frame(doc->style);
	for (b = doc->children; b != NULL; b = b->next) {
		if (b->node != NULL && b->style != NULL && strcasecmp(
				dom_string_data(dom_script_name(b->node)),
				"body") == 0 &&
				layout_contain_any(doc) == false &&
				layout_contain_any(b) == false)
			frame = layout_style_frame(b->style);
	}
	if (set_frames(doc->children, frame) || doc->mode != frame)
		doc->max_width = UNKNOWN_MAX_WIDTH;
	doc->mode = frame;
	return before;
}

/* exported function documented in html/layout_turn.h */
void layout_turn_end(html_content *content)
{
	struct turned_style *s, *next;
	int i;

	turned_content = content;
	if (turned_styles == NULL)
		return;
	for (i = 0; i < TURNED_LISTS; i++) {
		for (s = turned_styles[i]; s != NULL; s = next) {
			next = s->next_own;
			css_computed_style_destroy(s->turned);
			free(s);
		}
	}
	free(turned_styles);
	turned_styles = NULL;
}

/* exported function documented in html/layout_turn.h */
void layout_turn_set_room(int room)
{
	turned_room = room;
}

/* exported function documented in html/layout_turn.h */
int layout_turned_room(struct box *box, bool sizes)
{
	const css_unit_ctx *unit = &turned_content->unit_len_ctx;
	struct box *block = container_of(box), *b;
	int height, window = layout_frame == 0 ?
			turned_content->layout_height :
			turned_content->layout_width;

	if (turned_room != AUTO)
		return turned_room;
	if (block == NULL)
		return window;
	if (box->parent == block && lh__box_is_grid(block))
		height = layout_grid_room(unit, block, box,
				layout_style_height(unit, block));
	else
		height = layout_style_base(unit, box);
	if (height != AUTO)
		return height;
	if (sizes && block->height != AUTO && (block->flags & (SIZE_KNOWN |
			RATIO_HEIGHT)) != 0)
		return block->height;
	for (b = block; b != NULL; b = b->parent) {
		if (b->style == NULL || lh__overflow_y(b->style) ==
				CSS_OVERFLOW_VISIBLE)
			continue;
		height = layout_style_height(unit, b);
		if (height == AUTO)
			height = layout_height_limit(unit, b, b->style, true, 0,
					AUTO);
		if (height >= 0)
			return min(height, window);
	}
	return window;
}

/** What the outer frame says about the length of the lines of a box. */
struct line_limits {
	int room;
	int type; /**< a value of height */
	int low; /**< smallest length, or -1 */
	int high; /**< largest length, or -1 */
};

/** Find the limits of the lines of a box, in the outer frame. */
static void find_limits(struct box *box, bool sizes, struct line_limits *limits)
{
	const css_unit_ctx *unit = &turned_content->unit_len_ctx;
	css_fixed value = 0;
	css_unit length = CSS_UNIT_PX;
	int base, bar = layout_bar(box, BOTTOM);

	limits->room = layout_turned_room(box, sizes);
	limits->type = css_computed_height(box->style, &value, &length);
	base = layout_style_base(unit, box);
	limits->low = layout_height_limit(unit, box, box->style, false, 0,
			base);
	limits->high = layout_height_limit(unit, box, box->style, true, 0,
			base);
	if (limits->low > 0)
		limits->low = max(limits->low - bar, 0);
	if (limits->high > 0)
		limits->high = max(limits->high - bar, 0);
}

/** Find how long the lines of a turned box are, if its style leaves it open. */
static int find_length(const struct box *box, const struct line_limits *limits)
{
	int room = max(limits->room - lh__delta_outer_width(box), 0), ratio;
	int bar = box->type == BOX_TABLE ? 0 : layout_bar(box, RIGHT);
	int least = max(box->natural[0] - bar, 0);
	int most = max(box->natural[1] - bar, 0);

	switch (limits->type) {
	case CSS_HEIGHT_MIN_CONTENT:
		return least;
	case CSS_HEIGHT_MAX_CONTENT:
		return most;
	case CSS_HEIGHT_STRETCH:
		return room;
	default:
		break;
	}
	ratio = box->height == AUTO ? AUTO : layout_ratio_size(box, true,
			box->height);
	if (ratio != AUTO)
		return layout_ratio_grows(box, true) ? max(ratio, least) :
				ratio;
	return min(max(least, room), most);
}

/** Bring the length of lines between its limits. */
static int limit_length(int length, const struct line_limits *limits)
{
	if (limits->high >= 0)
		length = min(length, limits->high);
	return max(length, limits->low);
}

/** Lay out a box that is in its own frame. */
static bool lay_out(struct box *box, int width, int viewport_height,
		html_content *content)
{
	switch (box->type) {
	case BOX_TABLE:
		return layout_table(box, width, content);
	case BOX_FLEX:
	case BOX_INLINE_FLEX:
		return layout_flex(box, width, content);
	default:
		return layout_block_context(box, viewport_height, content);
	}
}

/* exported function documented in html/layout_turn.h */
void layout_turn_measure(struct box *box, html_content *content)
{
	box->max_width = UNKNOWN_MAX_WIDTH;
	box->flags |= NEED_MIN;
	if (box->type == BOX_TABLE)
		layout_minmax_table(box, content->font_func, content);
	else
		layout_minmax_block(box, content->font_func, content);
}

/**
 * Whether the size of a box across its lines is that of its content.
 *
 * \param box  box with vertical lines in horizontal ones or the reverse, in
 *             the outer frame
 */
static bool is_open(const struct box *box)
{
	css_fixed value;
	css_unit unit;

	return box->type != BOX_TABLE && box->parent != NULL &&
			has_edited_text(box) == false &&
			lh__box_is_flex_container(box->parent) == false &&
			lh__box_is_absolute(box) == false &&
			(box->flags & SIZE_KNOWN) == 0 &&
			css_computed_width(box->style, &value, &unit) ==
			CSS_WIDTH_AUTO;
}

/* exported function documented in html/layout_turn.h */
bool layout_turned_box(struct box *box, int viewport_height,
		html_content *content)
{
	bool across = layout_is_across(box), ok;
	int least = box->min_width, most = box->max_width, room;
	int natural[2] = { box->natural[0], box->natural[1] };
	box_flags kept = box->flags & (NEED_MIN | SIZE_KNOWN | WIDTH_KNOWN |
			RATIO_HEIGHT | HAS_HEIGHT | MAKE_HEIGHT);
	struct line_limits limits;
	struct layout_turned old;
	int margin[4], padding[4], extent = AUTO;

	if (across) {
		if (is_open(box))
			extent = box->width;
		find_limits(box, true, &limits);
		if (box->height == AUTO && box->type == BOX_BLOCK &&
				layout_is_in_flow(box))
			box->padding[layout_bar_side(BOTTOM)] +=
					layout_bar(box, BOTTOM);
	}
	memcpy(margin, box->margin, sizeof(margin));
	memcpy(padding, box->padding, sizeof(padding));
	layout_turn(box, box->mode, true, &old);
	if (across) {
		layout_turn_measure(box, content);
		room = limits.room;
		box->flags &= ~(SIZE_KNOWN | WIDTH_KNOWN | RATIO_HEIGHT);
		if (box->type == BOX_TABLE) {
			if ((kept & SIZE_KNOWN) != 0)
				box->flags |= WIDTH_KNOWN;
			if ((kept & WIDTH_KNOWN) != 0)
				box->flags |= SIZE_KNOWN;
			if ((kept & SIZE_KNOWN) != 0)
				room = box->width;
		} else {
			if (box->width == AUTO)
				box->width = find_length(box, &limits);
			if ((kept & SIZE_KNOWN) == 0)
				box->width = max(limit_length(box->width,
						&limits), 0);
			room = box->width;
			if (box->type != BOX_BLOCK || (old.parent != NULL &&
					(lh__box_is_flex_container(old.parent)
					|| lh__box_is_absolute(box))))
				box->flags |= SIZE_KNOWN;
		}
		if (extent != AUTO)
			box->height = AUTO;
		if (extent != AUTO && box->type == BOX_BLOCK &&
				layout_is_in_flow(box))
			box->padding[layout_bar_side(BOTTOM)] -=
					layout_bar(box, BOTTOM);
		viewport_height = -1;
	} else {
		room = box->type == BOX_TABLE && old.stand.width !=
				UNKNOWN_WIDTH && (kept & WIDTH_KNOWN) == 0 ?
				old.stand.width : box->width;
	}
	ok = lay_out(box, room, viewport_height, content);
	if (ok && extent != AUTO)
		box->height = extent;
	if (ok && box->height == AUTO)
		box->height = 0;
	if (ok)
		layout_lists(content, box);
	layout_turn_back(box, &old);
	if (box->type != BOX_TABLE)
		memcpy(box->margin, margin, sizeof(margin));
	if (extent != AUTO)
		memcpy(box->padding, padding, sizeof(padding));
	if (across) {
		box->min_width = least;
		box->max_width = most;
		box->natural[0] = natural[0];
		box->natural[1] = natural[1];
		box->flags = (box->flags & ~(NEED_MIN | SIZE_KNOWN |
				WIDTH_KNOWN | RATIO_HEIGHT | HAS_HEIGHT |
				MAKE_HEIGHT)) | kept;
	}
	return ok;
}

/* exported function documented in html/layout_turn.h */
void layout_turn_area(const struct box *box, unsigned char frame, bool back,
		struct rect *area)
{
	int wide = outer_size(box, true), high = outer_size(box, false);
	int width = area->x1 - area->x0, height = area->y1 - area->y0;
	bool across = layout_frames_cross(frame, 0);
	struct turn turn;

	find_turn(back ? frame : 0, back ? 0 : frame, &turn);
	turn_place(&turn, &area->x0, &area->y0, width, height,
			back && across ? high : wide,
			back && across ? wide : high);
	area->x1 = area->x0 + (across ? height : width);
	area->y1 = area->y0 + (across ? width : height);
}

/* exported function documented in html/layout_turn.h */
void layout_forget_places(struct box *box)
{
	for (; box != NULL; box = box->parent)
		if (box->known != NULL)
			box->known->current = -1;
}

/* exported function documented in html/layout_turn.h */
int layout_turned_extent(struct box *box, html_content *content)
{
	const css_unit_ctx *unit = &content->unit_len_ctx;
	int length, extent, width = box->width, height = box->height, none;
	int margin[4], padding[4];
	struct box_border border[4];
	box_flags kept = box->flags;
	struct line_limits limits;
	struct layout_turned old;

	memcpy(margin, box->margin, sizeof(margin));
	memcpy(padding, box->padding, sizeof(padding));
	memcpy(border, box->border, sizeof(border));
	find_limits(box, false, &limits);
	length = turned_room != AUTO && limits.type == CSS_HEIGHT_AUTO ? AUTO :
			layout_style_height(unit, box);
	layout_turn(box, box->mode, false, &old);
	layout_turn_measure(box, content);
	box->flags &= ~(SIZE_KNOWN | WIDTH_KNOWN | RATIO_HEIGHT);
	layout_find_dimensions(unit, limits.room, -1, box, box->style, NULL,
			NULL, NULL, NULL, NULL, NULL, box->margin, box->padding,
			box->border);
	none = -1;
	extent = AUTO;
	layout_take_bars(box, &length, &extent, &none, &none, &none, &none);
	box->height = AUTO;
	box->width = length != AUTO ? length : find_length(box, &limits);
	box->width = max(limit_length(box->width, &limits), 0);
	if (box->type == BOX_TABLE)
		lay_out(box, limits.room, -1, content);
	else
		lay_out(box, box->width, -1, content);
	extent = max(box->height, 0);
	if (box->type == BOX_TABLE)
		extent += box->border[TOP].width + box->border[BOTTOM].width +
				box->padding[TOP] + box->padding[BOTTOM];
	layout_turn_back(box, &old);
	layout_forget_places(box);
	box->flags = kept;
	box->max_width = UNKNOWN_MAX_WIDTH;
	box->width = width;
	box->height = height;
	memcpy(box->margin, margin, sizeof(margin));
	memcpy(box->padding, padding, sizeof(padding));
	memcpy(box->border, border, sizeof(border));
	return extent;
}

/* exported function documented in html/layout_turn.h */
bool layout_starts_last(const css_computed_style *style, bool wide)
{
	const unsigned char *frame = frame_sides(layout_frame);
	unsigned char side[4];

	css_writing_mode_sides(css_computed_writing_mode(style),
			css_computed_direction(style) == CSS_DIRECTION_RTL,
			side);
	return side[TOP] == frame[wide ? RIGHT : BOTTOM] ||
			side[LEFT] == frame[wide ? RIGHT : BOTTOM];
}

/* exported function documented in html/layout_turn.h */
bool layout_faces_down(bool right)
{
	unsigned char side = frame_sides(layout_frame)[BOTTOM];

	return side == (right ? RIGHT : LEFT);
}

/* exported function documented in html/layout_turn.h */
enum box_side layout_side_of(unsigned char frame, enum box_side side)
{
	const unsigned char *sides = frame_sides(layout_frame);
	enum box_side i = TOP;

	while (sides[i] != frame_sides(frame)[side])
		i++;
	return i;
}

/* exported function documented in html/layout_turn.h */
enum box_side layout_bar_side(int which)
{
	enum box_side other = which == RIGHT ? LEFT : TOP;
	unsigned char side;

	if (layout_frame == 0)
		return which;
	side = frame_sides(layout_frame)[which];
	return side == RIGHT || side == BOTTOM ? (enum box_side) which : other;
}
