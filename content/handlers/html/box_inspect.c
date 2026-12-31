/*
 * Copyright 2008 Michael Drake <tlsa@netsurf-browser.org>
 * Copyright 2020 Vincent Sanders <vince@netsurf-browser.org>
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
 * implementation of box tree inspection.
 */

#include <math.h>
#include <string.h>
#include <stdio.h>
#include <dom/dom.h>

#include "utils/utils.h"
#include "utils/nsurl.h"
#include "utils/errors.h"
#include "netsurf/types.h"
#include "netsurf/content.h"
#include "netsurf/mouse.h"
#include "css/utils.h"
#include "css/value.h"
#include "css/dump.h"
#include "desktop/scrollbar.h"

#include "content/hlcache.h"
#include "html/private.h"
#include "html/box.h"
#include "html/box_inspect.h"
#include "html/layout_text.h"
#include "html/layers.h"
#include "html/layout_contain.h"
#include "html/layout_internal.h"
#include "html/columns.h"
#include "html/transform.h"

/** Whether a node is a body element. */
static bool is_body_node(dom_node *node)
{
	dom_html_element_type type = DOM_HTML_ELEMENT_TYPE__UNKNOWN;
	dom_node_type kind;

	return dom_node_get_node_type(node, &kind) == DOM_NO_ERR &&
			kind == DOM_ELEMENT_NODE &&
			dom_html_element_get_tag_type(node, &type) ==
			DOM_NO_ERR && type == DOM_HTML_ELEMENT_TYPE_BODY;
}

/** Whether a box is of the first body element of a document. */
static bool is_body(const struct box *box)
{
	dom_node *node, *before;
	bool first;

	if (box->node == NULL || is_body_node(box->node) == false)
		return false;
	node = dom_node_ref(box->node);
	do {
		if (dom_node_get_previous_sibling(node, &before) != DOM_NO_ERR)
			before = NULL;
		dom_node_unref(node);
		node = before;
	} while (node != NULL && is_body_node(node) == false);
	first = node == NULL;
	if (node != NULL)
		dom_node_unref(node);
	return first;
}

/* exported interface documented in html/box_inspect.h */
bool box_overflow_moves_up(const struct box *box)
{
	const struct box *root = box->parent;

	return root != NULL && root->style != NULL && (root->parent == NULL ||
			root->parent->parent == NULL) &&
			(box->type == BOX_BLOCK || box->type == BOX_FLEX ||
			box->type == BOX_TABLE) &&
			layout_contain_any(box) == false &&
			layout_contain_any(root) == false &&
			css_computed_overflow_x(root->style) ==
			CSS_OVERFLOW_VISIBLE &&
			css_computed_overflow_y(root->style) ==
			CSS_OVERFLOW_VISIBLE && is_body(box);
}

/** Whether a box is text or an inline element, which never cut anything. */
static bool is_plain_inline(const struct box *box)
{
	return box->object == NULL && (box->type == BOX_TEXT ||
			box->type == BOX_BR || box->type == BOX_INLINE_END ||
			(box->type == BOX_INLINE && (box->flags & (IFRAME |
			REPLACE_DIM)) == 0));
}

/* exported interface documented in html/box_inspect.h */
bool box_clip_margin(const css_unit_ctx *ctx, const struct box *box, int m[4])
{
	bool clips_x = box_overflow_x(box) == CSS_OVERFLOW_CLIP;
	bool clips_y = box_overflow_y(box) == CSS_OVERFLOW_CLIP;
	lwc_string *value = css_computed_overflow_clip_margin(box->style);
	struct css_amount v = { 0 };
	const char *text;
	bool content, border;
	int i;

	m[TOP] = m[RIGHT] = m[BOTTOM] = m[LEFT] = 0;
	if (value == NULL || (clips_x == false && clips_y == false))
		return false;
	text = lwc_string_data(value);
	content = css_value_word(&text, "content-box");
	border = content == false && css_value_word(&text, "border-box");
	css_amount_read(&text, box->style, ctx, 0, &v);
	for (i = 0; i < 4; i++)
		if (i == TOP || i == BOTTOM ? clips_y : clips_x)
			m[i] = lround(v.value) + (border ?
					box->border[i].width : content ?
					-box->padding[i] : 0);
	return true;
}

/* exported interface documented in html/box_inspect.h */
uint8_t box_overflow_x(const struct box *box)
{
	uint8_t overflow = css_computed_overflow_x(box->style);

	if (is_plain_inline(box))
		return CSS_OVERFLOW_VISIBLE;
	if (overflow != CSS_OVERFLOW_VISIBLE && box->object != NULL &&
			content_get_type(box->object) != CONTENT_HTML)
		return CSS_OVERFLOW_CLIP;
	return overflow != CSS_OVERFLOW_VISIBLE && (box->parent == NULL ||
			box_overflow_moves_up(box)) ?
			(uint8_t) CSS_OVERFLOW_VISIBLE : overflow;
}

/* exported interface documented in html/box_inspect.h */
uint8_t box_overflow_y(const struct box *box)
{
	uint8_t overflow = css_computed_overflow_y(box->style);

	if (is_plain_inline(box))
		return CSS_OVERFLOW_VISIBLE;
	if (overflow != CSS_OVERFLOW_VISIBLE && box->object != NULL &&
			content_get_type(box->object) != CONTENT_HTML)
		return CSS_OVERFLOW_CLIP;
	return overflow != CSS_OVERFLOW_VISIBLE && (box->parent == NULL ||
			box_overflow_moves_up(box)) ?
			(uint8_t) CSS_OVERFLOW_VISIBLE : overflow;
}

/** Whether a kind of overflow does not let the user scroll. */
static bool stops_user(uint8_t overflow)
{
	return overflow == CSS_OVERFLOW_HIDDEN || overflow == CSS_OVERFLOW_CLIP;
}

/* exported interface documented in html/layers.h */
void html_window_is_still(struct hlcache_handle *h, bool *x, bool *y)
{
	const html_content *c;
	const struct box *box;

	*x = *y = false;
	if (h == NULL || content_get_type(h) != CONTENT_HTML)
		return;
	c = (const html_content *) hlcache_handle_get_content(h);
	if (c == NULL || c->layout == NULL || c->layout->style == NULL)
		return;
	for (box = c->layout->children; box != NULL; box = box->next)
		if (box->style != NULL && box_overflow_moves_up(box))
			break;
	if (box == NULL)
		box = c->layout;
	*x = stops_user(css_computed_overflow_x(box->style));
	*y = stops_user(css_computed_overflow_y(box->style));
}

/**
 * Direction to move in a box-tree walk
 */
enum box_walk_dir {
		   BOX_WALK_CHILDREN,
		   BOX_WALK_PARENT,
		   BOX_WALK_NEXT_SIBLING,
		   BOX_WALK_FLOAT_CHILDREN,
		   BOX_WALK_NEXT_FLOAT_SIBLING,
		   BOX_WALK_FLOAT_CONTAINER
};

#define box_is_float(box) (box->type == BOX_FLOAT_LEFT ||	\
			   box->type == BOX_FLOAT_RIGHT)

/**
 * Determine if a point lies within a box.
 *
 * \param[in]  unit_len_ctx     CSS length conversion context to use.
 * \param[in]  box         Box to consider
 * \param[in]  x           Coordinate relative to box
 * \param[in]  y           Coordinate relative to box
 * \param[out] physically  If function returning true, physically is set true
 *                         iff point is within the box's physical dimensions and
 *                         false if the point is not within the box's physical
 *                         dimensions but is in the area defined by the box's
 *                         descendants.  If function returns false, physically
 *                         is undefined.
 * \return  true if the point is within the box or a descendant box
 *
 * This is a helper function for box_at_point().
 */
static bool
box_contains_point(const css_unit_ctx *unit_len_ctx,
		   const struct box *box,
		   int x,
		   int y,
		   bool *physically)
{
	css_computed_clip_rect css_rect;
	int m[4];

	if (box->style != NULL &&
	    css_computed_position(box->style) == CSS_POSITION_ABSOLUTE &&
	    css_computed_clip(box->style, &css_rect) == CSS_CLIP_RECT) {
		/* We have an absolutly positioned box with a clip rect */
		struct rect r = {
				 .x0 = box->border[LEFT].width,
				 .y0 = box->border[TOP].width,
				 .x1 = box->padding[LEFT] + box->width +
				 box->border[RIGHT].width +
				 box->padding[RIGHT],
				 .y1 = box->padding[TOP] + box->height +
				 box->border[BOTTOM].width +
				 box->padding[BOTTOM]
		};
		if (x >= r.x0 && x < r.x1 && y >= r.y0 && y < r.y1) {
			*physically = true;
		} else {
			*physically = false;
		}

		/* Adjust rect to css clip region */
		if (css_rect.left_auto == false) {
			r.x0 += FIXTOINT(css_unit_len2device_px(
						box->style,
						unit_len_ctx,
						css_rect.left,
						css_rect.lunit));
		}
		if (css_rect.top_auto == false) {
			r.y0 += FIXTOINT(css_unit_len2device_px(
						box->style,
						unit_len_ctx,
						css_rect.top,
						css_rect.tunit));
		}
		if (css_rect.right_auto == false) {
			r.x1 = box->border[LEFT].width +
				FIXTOINT(css_unit_len2device_px(
						box->style,
						unit_len_ctx,
						css_rect.right,
						css_rect.runit));
		}
		if (css_rect.bottom_auto == false) {
			r.y1 = box->border[TOP].width +
				FIXTOINT(css_unit_len2device_px(
						box->style,
						unit_len_ctx,
						css_rect.bottom,
						css_rect.bunit));
		}

		/* Test if point is in clipped box */
		if (x >= r.x0 && x < r.x1 && y >= r.y0 && y < r.y1) {
			/* inside clip area */
			return true;
		}

		/* Not inside clip area */
		return false;
	}
	if (x >= -box->border[LEFT].width &&
	    x < box->padding[LEFT] + box->width +
	    box->padding[RIGHT] + box->border[RIGHT].width &&
	    y >= -box->border[TOP].width &&
	    y < box->padding[TOP] + box->height +
	    box->padding[BOTTOM] + box->border[BOTTOM].width) {
		*physically = true;
		return true;
	}
	if (box->style != NULL && box_clip_margin(unit_len_ctx, box, m) &&
			(box_overflow_x(box) != CSS_OVERFLOW_CLIP ||
			(x >= -m[LEFT] && x < box->padding[LEFT] + box->width +
			box->padding[RIGHT] + m[RIGHT])) &&
			(box_overflow_y(box) != CSS_OVERFLOW_CLIP ||
			(y >= -m[TOP] && y < box->padding[TOP] + box->height +
			box->padding[BOTTOM] + m[BOTTOM]))) {
		*physically = false;
		return true;
	}
	if (box->list_marker != NULL && x >= box->list_marker->x &&
			x < box->list_marker->x + box->list_marker->width &&
			y >= box->list_marker->y &&
			y < box->list_marker->y + box->list_marker->height) {
		*physically = true;
		return true;
	}
	if ((box->style && box_overflow_x(box) ==
	     CSS_OVERFLOW_VISIBLE) || !box->style) {
		if (box->descendant_x0 <= x &&
		    x < box->descendant_x1) {
			*physically = false;
			return true;
		}
	}
	if ((box->style && box_overflow_y(box) ==
	     CSS_OVERFLOW_VISIBLE) || !box->style) {
		if (box->descendant_y0 <= y &&
		    y < box->descendant_y1) {
			*physically = false;
			return true;
		}
	}
	return false;
}


/** Get the box that the place of a box is relative to, or NULL. */
static struct box *holder_of(const struct box *box)
{
	if (box->holder != NULL)
		return box->holder;
	return box_is_float(box) && box->float_container != NULL ?
			box->float_container : box->parent;
}

/**
 * Go from what holds a box into the box or back.
 *
 * In a box with columns this is in the column of the last search.
 */
static void move_into(const struct box *b, int *x, int *y, int sign)
{
	const struct box *hold = holder_of(b);

	*x += sign * b->x;
	*y += sign * b->y;
	if (hold != NULL && hold->multicol != NULL && b->holder == NULL) {
		*x += sign * hold->multicol->find_x;
		*y += sign * hold->multicol->find_y;
	}
}

/**
 * Move from box to next box in given direction, adjusting for box coord change
 *
 * \param b box to move from from
 * \param dir direction to move in
 * \param x box's global x-coord, updated to position of next box
 * \param y box's global y-coord, updated to position of next box
 *
 * If no box can be found in given direction, NULL is returned.
 */
static inline struct box *
box_move_xy(struct box *b, enum box_walk_dir dir, int *x, int *y)
{
	struct box *rb = NULL;

	switch (dir) {
	case BOX_WALK_CHILDREN:
		b = b->children;
		if (b == NULL)
			break;
		move_into(b, x, y, 1);
		if (!box_is_float(b)) {
			rb = b;
			break;
		}
		fallthrough;

	case BOX_WALK_NEXT_SIBLING:
		do {
			move_into(b, x, y, -1);
			b = b->next;
			if (b == NULL)
				break;
			move_into(b, x, y, 1);
		} while (box_is_float(b));
		rb = b;
		break;

	case BOX_WALK_PARENT:
		move_into(b, x, y, -1);
		rb = b->parent;
		if (rb != NULL) {
			*x += box_scroll_x(rb);
			*y += box_scroll_y(rb);
		}
		break;

	case BOX_WALK_FLOAT_CHILDREN:
		b = b->float_children;
		if (b == NULL)
			break;
		move_into(b, x, y, 1);
		rb = b;
		break;

	case BOX_WALK_NEXT_FLOAT_SIBLING:
		move_into(b, x, y, -1);
		b = b->next_float;
		if (b == NULL)
			break;
		move_into(b, x, y, 1);
		rb = b;
		break;

	case BOX_WALK_FLOAT_CONTAINER:
		move_into(b, x, y, -1);
		rb = b->float_container;
		break;

	default:
		assert(0 && "Bad box walk type.");
	}

	return rb;
}


/**
 * Itterator for walking to next box in interaction order
 *
 * \param b	box to find next box from
 * \param x	box's global x-coord, updated to position of next box
 * \param y	box's global y-coord, updated to position of next box
 * \param skip_children	whether to skip box's children
 *
 * This walks to a boxes float children before its children.  When walking
 * children, floating boxes are skipped.
 */
static inline struct box *
box_next_xy(struct box *b, int *x, int *y, bool skip_children)
{
	struct box *n;
	int tx, ty;

	assert(b != NULL);

	if (skip_children) {
		/* Caller is not interested in any kind of children */
		goto skip_children;
	}

	tx = *x; ty = *y;
	n = box_move_xy(b, BOX_WALK_FLOAT_CHILDREN, &tx, &ty);
	if (n) {
		/* Next node is float child */
		*x = tx;
		*y = ty;
		return n;
	}
 done_float_children:

	tx = *x; ty = *y;
	n = box_move_xy(b, BOX_WALK_CHILDREN, &tx, &ty);
	if (n) {
		/* Next node is child */
		*x = tx;
		*y = ty;
		return n;
	}
	*x += box_scroll_x(b);
	*y += box_scroll_y(b);

 skip_children:
	if (b->flags & SEARCH_ROOT)
		return NULL;
	tx = *x; ty = *y;
	n = box_move_xy(b, BOX_WALK_NEXT_FLOAT_SIBLING, &tx, &ty);
	if (n) {
		/* Go to next float sibling */
		*x = tx;
		*y = ty;
		return n;
	}

	if (box_is_float(b)) {
		/* Done floats, but the float container may have children,
		 * or siblings, or ansestors with siblings.  Change to
		 * float container and move past handling its float children.
		 */
		b = box_move_xy(b, BOX_WALK_FLOAT_CONTAINER, x, y);
		goto done_float_children;
	}

	/* Go to next sibling, or nearest ancestor with next sibling. */
	while (b) {
		while (!b->next && b->parent) {
			b = box_move_xy(b, BOX_WALK_PARENT, x, y);
			if (b->flags & SEARCH_ROOT)
				return NULL;
			if (box_is_float(b)) {
				/* Go on to next float, if there is one */
				goto skip_children;
			}
		}
		if (!b->next) {
			/* No more boxes */
			return NULL;
		}

		tx = *x; ty = *y;
		n = box_move_xy(b, BOX_WALK_NEXT_SIBLING, &tx, &ty);
		if (n) {
			/* Go to non-float (ancestor) sibling */
			*x = tx;
			*y = ty;
			return n;

		} else if (b->parent) {
			b = box_move_xy(b, BOX_WALK_PARENT, x, y);
			if (b->flags & SEARCH_ROOT)
				return NULL;
			if (box_is_float(b)) {
				/* Go on to next float, if there is one */
				goto skip_children;
			}

		} else {
			/* No more boxes */
			return NULL;
		}
	}

	assert(b != NULL);
	return NULL;
}


/**
 * Check whether box is nearer mouse coordinates than current nearest box
 *
 * \param  box      box to test
 * \param  bx	    position of box, in global document coordinates
 * \param  by	    position of box, in global document coordinates
 * \param  x	    mouse point, in global document coordinates
 * \param  y	    mouse point, in global document coordinates
 * \param  dir      direction in which to search (-1 = above-left,
 *						  +1 = below-right)
 * \param  nearest  nearest text box found, or NULL if none
 *		    updated if box is nearer than existing nearest
 * \param  tx	    position of text_box, in global document coordinates
 *		    updated if box is nearer than existing nearest
 * \param  ty	    position of text_box, in global document coordinates
 *		    updated if box is nearer than existing nearest
 * \param  nr_xd    distance to nearest text box found
 *		    updated if box is nearer than existing nearest
 * \param  nr_yd    distance to nearest text box found
 *		    updated if box is nearer than existing nearest
 * \return true if mouse point is inside box
 */
static bool
box_nearer_text_box(struct box *box,
		    int bx, int by,
		    int x, int y,
		    int dir,
		    struct box **nearest,
		    int *tx, int *ty,
		    int *nr_xd, int *nr_yd)
{
	int w = box->padding[LEFT] + box->width + box->padding[RIGHT];
	int h = box->padding[TOP] + box->height + box->padding[BOTTOM];
	int y1 = by + h;
	int x1 = bx + w;
	int yd = INT_MAX;
	int xd = INT_MAX;

	if (x >= bx && x1 > x && y >= by && y1 > y) {
		*nearest = box;
		*tx = bx;
		*ty = by;
		return true;
	}

	if (box->parent->list_marker != box) {
		if (dir < 0) {
			/* consider only those children (partly) above-left */
			if (by <= y && bx < x) {
				yd = y <= y1 ? 0 : y - y1;
				xd = x <= x1 ? 0 : x - x1;
			}
		} else {
			/* consider only those children (partly) below-right */
			if (y1 > y && x1 > x) {
				yd = y > by ? 0 : by - y;
				xd = x > bx ? 0 : bx - x;
			}
		}

		/* give y displacement precedence over x */
		if (yd < *nr_yd || (yd == *nr_yd && xd <= *nr_xd)) {
			*nr_yd = yd;
			*nr_xd = xd;
			*nearest = box;
			*tx = bx;
			*ty = by;
		}
	}
	return false;
}


/**
 * Pick the text box child of 'box' that is closest to and above-left
 * (dir -ve) or below-right (dir +ve) of the point 'x,y'
 *
 * \param  box      parent box
 * \param  bx	    position of box, in global document coordinates
 * \param  by	    position of box, in global document coordinates
 * \param  fx	    position of float parent, in global document coordinates
 * \param  fy	    position of float parent, in global document coordinates
 * \param  x	    mouse point, in global document coordinates
 * \param  y	    mouse point, in global document coordinates
 * \param  dir      direction in which to search (-1 = above-left,
 *						  +1 = below-right)
 * \param  nearest  nearest text box found, or NULL if none
 *		    updated if a descendant of box is nearer than old nearest
 * \param  tx	    position of nearest, in global document coordinates
 *		    updated if a descendant of box is nearer than old nearest
 * \param  ty	    position of nearest, in global document coordinates
 *		    updated if a descendant of box is nearer than old nearest
 * \param  nr_xd    distance to nearest text box found
 *		    updated if a descendant of box is nearer than old nearest
 * \param  nr_yd    distance to nearest text box found
 *		    updated if a descendant of box is nearer than old nearest
 * \return true if mouse point is inside text_box
 */
static bool
box_nearest_text_box(struct box *box,
		     int bx, int by,
		     int fx, int fy,
		     int x, int y,
		     int dir,
		     struct box **nearest,
		     int *tx, int *ty,
		     int *nr_xd, int *nr_yd)
{
	struct box *child = box->children;
	int c_bx, c_by;
	int c_fx, c_fy;
	bool in_box = false;

	if (*nearest == NULL) {
		*nr_xd = INT_MAX / 2; /* displacement of 'nearest so far' */
		*nr_yd = INT_MAX / 2;
	}
	if (box->type == BOX_INLINE_CONTAINER) {
		int bw = box->padding[LEFT] + box->width + box->padding[RIGHT];
		int bh = box->padding[TOP] + box->height + box->padding[BOTTOM];
		int b_y1 = by + bh;
		int b_x1 = bx + bw;
		if (x >= bx && b_x1 > x && y >= by && b_y1 > y) {
			in_box = true;
		}
	}

	while (child) {
		if (child->type == BOX_FLOAT_LEFT ||
		    child->type == BOX_FLOAT_RIGHT) {
			c_bx = fx + child->x -
				box_scroll_x(child);
			c_by = fy + child->y -
				box_scroll_y(child);
		} else {
			c_bx = bx + child->x -
				box_scroll_x(child);
			c_by = by + child->y -
				box_scroll_y(child);
		}
		if (child->float_children) {
			c_fx = c_bx;
			c_fy = c_by;
		} else {
			c_fx = fx;
			c_fy = fy;
		}
		if (in_box && child->text && !child->object) {
			if (box_nearer_text_box(child,
						c_bx, c_by, x, y, dir, nearest,
						tx, ty, nr_xd, nr_yd))
				return true;
		} else {
			if (child->list_marker) {
				if (box_nearer_text_box(
						child->list_marker,
						c_bx + child->list_marker->x,
						c_by + child->list_marker->y,
						x, y, dir, nearest,
						tx, ty, nr_xd, nr_yd))
					return true;
			}
			if (box_nearest_text_box(child, c_bx, c_by,
						 c_fx, c_fy,
						 x, y, dir, nearest, tx, ty,
						 nr_xd, nr_yd))
				return true;
		}
		child = child->next;
	}

	return false;
}


/** Get the position property of a box. */
static enum css_position_e position_of(const struct box *box)
{
	return box->style == NULL ? CSS_POSITION_STATIC :
			css_computed_position(box->style);
}

/** Whether the scrolling of a box above moves a box. */
static bool moves_with(const struct box *box, const struct box *scroller)
{
	enum css_position_e pos = position_of(box);
	const struct box *b;
	bool holds;

	for (b = html_box_above(box); b != NULL; b = html_box_above(b)) {
		holds = html_box_holds_all(b) ||
				(pos != CSS_POSITION_FIXED &&
				(pos != CSS_POSITION_ABSOLUTE ||
				position_of(b) != CSS_POSITION_STATIC));
		if (b == scroller)
			return holds;
		if (holds)
			pos = position_of(b);
	}
	return false;
}

/*
 * Exported function documented in html/box.h
 *
 * A float has no container before its first layout, its parent stands in.
 */
void box_coords(struct box *box, int *x, int *y)
{
	const struct box *start = box;
	struct rect area;
	int sx, sy, run, column;
	bool held;

	*x = box->x + box->stick_x;
	*y = box->y + box->stick_y;
	while (box->parent) {
		held = box->holder == NULL;
		box = holder_of(box);
		if (held && box->multicol != NULL) {
			area.x0 = *x;
			area.y0 = *y;
			area.x1 = *x + start->padding[LEFT] + start->width +
					start->padding[RIGHT];
			area.y1 = *y + start->padding[TOP] + start->height +
					start->padding[BOTTOM];
			column = columns_find(box->multicol, &area, false,
					&run);
			columns_shift(box->multicol, run, column, &sx, &sy);
			*x += sx;
			*y += sy;
		}
		*x += box->x + box->stick_x;
		*y += box->y + box->stick_y;
		sx = box_scroll_x(box);
		sy = box_scroll_y(box);
		if ((sx != 0 || sy != 0) && moves_with(start, box)) {
			*x -= sx;
			*y -= sy;
		}
	}
}


/* Exported function documented in html/box_inspect.h */
int box_parts(struct box *box, int part, int *x, int *y, struct rect *clip)
{
	const struct box *b = box, *hold = NULL;
	const struct box_columns *c;
	struct rect area = { 0, 0, 0, 0 }, inner;
	int run, column, last_run, last, count = 0, dx, dy, i, k;
	int own_x, own_y, x0, y0;

	for (b = box; b->parent != NULL; b = hold) {
		area.x0 += b->x;
		area.y0 += b->y;
		hold = holder_of(b);
		if (b->holder == NULL && hold->multicol != NULL)
			break;
	}
	if (hold == NULL || b->parent == NULL)
		return 1;
	c = hold->multicol;
	area.x1 = area.x0 + box->padding[LEFT] + box->width +
			box->padding[RIGHT];
	area.y1 = area.y0 + box->padding[TOP] + box->height +
			box->padding[BOTTOM];
	inner = area;
	area.x0 -= box->border[LEFT].width;
	area.y0 -= box->border[TOP].width;
	area.x1 += box->border[RIGHT].width;
	area.y1 += box->border[BOTTOM].width;
	column = columns_find(c, &area, false, &run);
	last = columns_find(c, &area, true, &last_run);
	if (run > last_run || (run == last_run && column >= last))
		return 1;
	k = columns_find(c, &inner, false, &i);
	columns_shift(c, i, k, &own_x, &own_y);
	for (i = run; i <= last_run; i++)
		for (k = i == run ? column : 0; k < c->runs[i].count &&
				(i < last_run || k <= last); k++) {
			if (count++ != part)
				continue;
			columns_shift(c, i, k, &dx, &dy);
			*x += dx - own_x;
			*y += dy - own_y;
			columns_area(c, i, k, clip);
			box_coords((struct box *) hold, &x0, &y0);
			clip->x0 += x0 - box_scroll_x(hold);
			clip->x1 += x0 - box_scroll_x(hold);
			clip->y0 += y0 - box_scroll_y(hold);
			clip->y1 += y0 - box_scroll_y(hold);
		}
	return count;
}

/* Exported function documented in html/box.h */
void box_bounds(struct box *box, struct rect *r)
{
	int width, height;

	box_coords(box, &r->x0, &r->y0);

	width = box->padding[LEFT] + box->width + box->padding[RIGHT];
	height = box->padding[TOP] + box->height + box->padding[BOTTOM];

	r->x1 = r->x0 + width;
	r->y1 = r->y0 + height;
}


/* Exported function documented in html/box.h */
bool box_takes_pointer(const struct box *box)
{
	lwc_string *value;

	if ((box->flags & PASSED) != 0)
		return false;
	while (box != NULL && box->style == NULL)
		box = box->parent;
	if (box == NULL)
		return true;
	value = css_computed_pointer_events(box->style);
	return value == NULL || strcmp(lwc_string_data(value), "none") != 0;
}


/* Exported function documented in html/box.h */
struct dom_node *box_element(const struct box *box)
{
	dom_node_type type = DOM_TEXT_NODE;
	int depth = 0;

	if (box->type == BOX_TEXT && box->node == NULL) {
		for (box = box->prev; box != NULL; box = box->prev) {
			if (box->type == BOX_INLINE_END)
				depth++;
			else if (box->type == BOX_INLINE &&
					box->inline_end != NULL && depth-- == 0)
				break;
		}
	}
	if (box == NULL || box->node == NULL ||
			dom_node_get_node_type(box->node, &type) !=
			DOM_NO_ERR || type != DOM_ELEMENT_NODE)
		return NULL;
	return box->node;
}


/* Exported function documented in html/box.h */
struct box *
box_at_point(const css_unit_ctx *unit_len_ctx,
	     struct box *box,
	     const int x, const int y,
	     int *box_x, int *box_y)
{
	bool skip_children;
	bool physically;

	assert(box);

	skip_children = false;
	while (true) {
		if (skip_children == false && box->multicol != NULL)
			columns_search(box->multicol, x - *box_x, y - *box_y);
		box = box_next_xy(box, box_x, box_y, skip_children);
		if (box == NULL)
			break;
		if (box->flags & LAYER) {
			skip_children = true;
			continue;
		}
		if (box_contains_point(unit_len_ctx, box, x - *box_x, y - *box_y,
				       &physically)) {
			skip_children = layout_contain_hides(box) &&
					(physically == false ||
					box_takes_pointer(box) == false);
			if (skip_children)
				continue;
			*box_x -= box_scroll_x(box);
			*box_y -= box_scroll_y(box);

			if (physically && box_takes_pointer(box))
				return box;
		} else {
			skip_children = true;
		}
	}

	return NULL;
}


/** Get the parts of an inline box with vertical text. */
static int vertical_parts(const struct box *box, double (*out)[4], int size)
{
	const struct box *b;
	int count = 0, from, to, top = 0, bottom = 0;

	for (b = box; b != NULL; b = b->next) {
		if (b->type == BOX_FLOAT_LEFT || b->type == BOX_FLOAT_RIGHT)
			continue;
		from = b->y - b->border[TOP].width - box->y;
		to = b->y + b->padding[TOP] + b->height + b->padding[BOTTOM] +
				b->border[BOTTOM].width - box->y;
		if (b == box || (b->flags & NEW_LINE)) {
			if (count == size)
				break;
			top = from;
			bottom = to;
			out[count][0] = (b == box ? 0 : b->x - box->x -
					box->padding[LEFT]) -
					box->border[LEFT].width;
			out[count][2] = box->border[LEFT].width +
					box->padding[LEFT] + box->width +
					box->padding[RIGHT] +
					box->border[RIGHT].width;
			count++;
		}
		top = min(top, from);
		bottom = max(bottom, to);
		out[count - 1][1] = top;
		out[count - 1][3] = bottom - top;
		if (b == box->inline_end)
			break;
	}
	return count;
}

/* Exported function documented in html/box_inspect.h */
void box_inline_bounds(const struct box *box, int out[4])
{
	double part[64][4];
	int i, count = vertical_parts(box, part, 64);
	double x0 = part[0][0], y0 = part[0][1];
	double x1 = x0 + part[0][2], y1 = y0 + part[0][3];

	for (i = 1; i < count; i++) {
		x0 = min(x0, part[i][0]);
		y0 = min(y0, part[i][1]);
		x1 = max(x1, part[i][0] + part[i][2]);
		y1 = max(y1, part[i][1] + part[i][3]);
	}
	out[0] = x0;
	out[1] = y0;
	out[2] = x1 - x0;
	out[3] = y1 - y0;
}

/* Exported function documented in html/box_inspect.h */
void box_line_extent(const struct box *box, const struct box *from, int *x0,
		int *x1)
{
	const struct box *b;
	int left, right;

	*x0 = INT_MAX;
	*x1 = INT_MIN;
	for (b = from; b != NULL && (b == from || (b->flags & NEW_LINE) == 0);
			b = b->next) {
		if (lh__box_is_float_box(b) == false &&
				layout_leaves_line(b) == false &&
				(b->type != BOX_TEXT || b->length > 0)) {
			left = b->x;
			right = b->x + b->width;
			if (b->type != BOX_TEXT && b->type != BOX_INLINE_END) {
				left -= b->border[LEFT].width;
				right += b->padding[LEFT];
			}
			if (b->type != BOX_TEXT)
				right += b->padding[RIGHT] +
						b->border[RIGHT].width;
			if (b->type == BOX_INLINE && b->inline_end != NULL)
				right = b->x + b->padding[LEFT];
			*x0 = min(*x0, left);
			*x1 = max(*x1, right);
		}
		if (b == box->inline_end)
			break;
	}
	if (*x0 > *x1)
		*x0 = *x1 = from->x;
}

/** List the parts of an inline element, like box_line_parts(). */
static int mixed_line_parts(const struct box *box, double (*out)[4], int size)
{
	const struct box *b;
	int count = 0, x0, x1;

	for (b = box; b != NULL && count < size; b = b->next) {
		if (b == box || (b->flags & NEW_LINE) != 0) {
			box_line_extent(box, b, &x0, &x1);
			out[count][0] = x0 - box->x;
			out[count][1] = b == box ? -box->border[TOP].width :
					b->y - box->y - box->border[TOP].width;
			out[count][2] = x1 - x0;
			out[count][3] = box->height + box->padding[TOP] +
					box->padding[BOTTOM] +
					box->border[TOP].width +
					box->border[BOTTOM].width;
			count++;
		}
		if (b == box->inline_end)
			break;
	}
	return count;
}

/* Exported function documented in html/box_inspect.h */
int box_line_parts(const struct box *box, double (*out)[4], int size)
{
	const struct box *b, *end = box->inline_end;
	int count = 0, right = 0, from = box->x - box->border[LEFT].width;

	if (box->mode != 0)
		return vertical_parts(box, out, size);
	if (box->parent != NULL && box->parent->bidi)
		return mixed_line_parts(box, out, size);
	for (b = box->next; b != NULL && count < size; b = b->next) {
		if (count > 0 && b->flags & NEW_LINE)
			from = -1;
		if (b == end || b->type == BOX_TEXT ||
				b->type == BOX_INLINE_BLOCK ||
				b->type == BOX_INLINE_FLEX) {
			if (from < 0 || count == 0) {
				if (from < 0)
					from = b->x;
				out[count][0] = from - box->x;
				out[count][1] = b->y - box->y -
						box->border[TOP].width;
				out[count][3] = box->height +
						box->padding[TOP] +
						box->padding[BOTTOM] +
						box->border[TOP].width +
						box->border[BOTTOM].width;
				count++;
			}
			right = b->x + b->width;
			if (b == end)
				right += b->padding[RIGHT] +
						b->border[RIGHT].width;
			out[count - 1][2] = right - from;
		}
		if (b == end)
			break;
	}
	return count;
}

/** Whether a point is on a line of an inline box. */
static bool is_on_line(struct box *box, int x, int y)
{
	double part[64][4];
	int i, count = box_line_parts(box, part, 64);

	for (i = 0; i < count; i++)
		if (x >= part[i][0] && x < part[i][0] + part[i][2] &&
				y >= part[i][1] &&
				y < part[i][1] + part[i][3])
			return true;
	return false;
}

/* Exported function documented in html/box_inspect.h */
int box_hits(const css_unit_ctx *unit_len_ctx, struct box *box, int x, int y,
		int box_x, int box_y, struct box **out, int size)
{
	bool skip = false, physically;
	int count = 0;

	if (layout_contain_hides(box))
		return 0;
	while (count < size) {
		if (skip == false && box->multicol != NULL)
			columns_search(box->multicol, x - box_x, y - box_y);
		box = box_next_xy(box, &box_x, &box_y, skip);
		if (box == NULL)
			break;
		skip = true;
		if ((box->flags & LAYER) != 0)
			continue;
		if (box->type == BOX_INLINE && box->inline_end != NULL) {
			skip = false;
			if (is_on_line(box, x - box_x, y - box_y) &&
					box_takes_pointer(box))
				out[count++] = box;
		} else if (box_contains_point(unit_len_ctx, box, x - box_x,
				y - box_y, &physically)) {
			skip = layout_contain_hides(box);
			if (skip == false) {
				box_x -= box_scroll_x(box);
				box_y -= box_scroll_y(box);
			}
			if (physically && box_takes_pointer(box))
				out[count++] = box;
		}
	}
	return count;
}


/* Exported function documented in html/box.h */
struct box *box_find_by_id(struct box *box, lwc_string *id)
{
	struct box *a, *b;
	bool m;

	if (box->id != NULL &&
	    lwc_string_isequal(id, box->id, &m) == lwc_error_ok &&
	    m == true) {
		return box;
	}

	for (a = box->children; a; a = a->next) {
		if ((b = box_find_by_id(a, id)) != NULL) {
			return b;
		}
	}

	return NULL;
}


/* Exported function documented in html/box.h */
bool box_visible(struct box *box)
{
	/* visibility: hidden */
	if (box->style &&
	    css_computed_visibility(box->style) == CSS_VISIBILITY_HIDDEN) {
		return false;
	}

	return true;
}


/* Exported function documented in html/box.h */
void box_dump(FILE *stream, struct box *box, unsigned int depth, bool style)
{
	unsigned int i;
	struct box *c, *prev;

	for (i = 0; i != depth; i++) {
		fprintf(stream, "  ");
	}

	fprintf(stream, "%p ", box);
	fprintf(stream, "x%i y%i w%i h%i ",
		box->x, box->y, box->width, box->height);
	if (box->max_width != UNKNOWN_MAX_WIDTH) {
		fprintf(stream, "min%i max%i ", box->min_width, box->max_width);
	}
	fprintf(stream, "desc(%i %i %i %i) ",
		box->descendant_x0, box->descendant_y0,
		box->descendant_x1, box->descendant_y1);

	fprintf(stream, "m(%i %i %i %i) ",
		box->margin[TOP], box->margin[LEFT],
		box->margin[BOTTOM], box->margin[RIGHT]);

	switch (box->type) {
	case BOX_BLOCK:
		fprintf(stream, "BLOCK ");
		break;

	case BOX_INLINE_CONTAINER:
		fprintf(stream, "INLINE_CONTAINER ");
		break;

	case BOX_INLINE:
		fprintf(stream, "INLINE ");
		break;

	case BOX_INLINE_END:
		fprintf(stream, "INLINE_END ");
		break;

	case BOX_INLINE_BLOCK:
		fprintf(stream, "INLINE_BLOCK ");
		break;

	case BOX_TABLE:
		fprintf(stream, "TABLE [columns %i] ", box->columns);
		break;

	case BOX_TABLE_ROW:
		fprintf(stream, "TABLE_ROW ");
		break;

	case BOX_TABLE_CELL:
		fprintf(stream, "TABLE_CELL [columns %i, start %i, rows %i] ",
			box->columns,
			box->start_column,
			box->rows);
		break;

	case BOX_TABLE_ROW_GROUP:
		fprintf(stream, "TABLE_ROW_GROUP ");
		break;

	case BOX_FLOAT_LEFT:
		fprintf(stream, "FLOAT_LEFT ");
		break;

	case BOX_FLOAT_RIGHT:
		fprintf(stream, "FLOAT_RIGHT ");
		break;

	case BOX_BR:
		fprintf(stream, "BR ");
		break;

	case BOX_TEXT:
		fprintf(stream, "TEXT ");
		break;

	case BOX_FLEX:
		fprintf(stream, "FLEX ");
		break;

	case BOX_INLINE_FLEX:
		fprintf(stream, "INLINE_FLEX ");
		break;

	default:
		fprintf(stream, "Unknown box type ");
	}

	if (box->text)
		fprintf(stream, "%li '%.*s' ", (unsigned long) box->byte_offset,
			(int) box->length, box->text);
	if (box->space)
		fprintf(stream, "space ");
	if (box->object) {
		fprintf(stream, "(object '%s') ",
			nsurl_access(hlcache_handle_get_url(box->object)));
	}
	if (box->iframe) {
		fprintf(stream, "(iframe) ");
	}
	if (box->gadget)
		fprintf(stream, "(gadget) ");
	if (style && box->style) {
		const css_unit_ctx none = { .device_dpi = F_96 };

		nscss_dump_computed_style(stream, box->style, &none);
	}
	if (box->href)
		fprintf(stream, " -> '%s'", nsurl_access(box->href));
	if (box->target)
		fprintf(stream, " |%s|", box->target);
	if (box->title)
		fprintf(stream, " [%s]", box->title);
	if (box->id)
		fprintf(stream, " ID:%s", lwc_string_data(box->id));
	if (box->type == BOX_INLINE || box->type == BOX_INLINE_END)
		fprintf(stream, " inline_end %p", box->inline_end);
	if (box->float_children)
		fprintf(stream, " float_children %p", box->float_children);
	if (box->next_float)
		fprintf(stream, " next_float %p", box->next_float);
	if (box->float_container)
		fprintf(stream, " float_container %p", box->float_container);
	if (box->col) {
		fprintf(stream, " (columns");
		for (i = 0; i != box->columns; i++) {
			fprintf(stream, " (%s %s %i %i %i)",
				((const char *[]) {
					"UNKNOWN",
					"FIXED",
					"AUTO",
					"PERCENT",
					"RELATIVE"
						})
				[box->col[i].type],
				((const char *[]) {
					"normal",
					"merged"})
				[box->col[i].merged],
				box->col[i].width,
				box->col[i].min, box->col[i].max);
		}
		fprintf(stream, ")");
	}
	if (box->node != NULL) {
		dom_string *name;
		if (dom_node_get_node_name(box->node, &name) == DOM_NO_ERR) {
			fprintf(stream, " <%s>", dom_string_data(name));
			dom_string_unref(name);
		}
	}
	fprintf(stream, "\n");

	if (box->list_marker) {
		for (i = 0; i != depth; i++)
			fprintf(stream, "  ");
		fprintf(stream, "list_marker:\n");
		box_dump(stream, box->list_marker, depth + 1, style);
	}

	for (c = box->children; c && c->next; c = c->next)
		;
	if (box->last != c)
		fprintf(stream, "warning: box->last %p (should be %p) "
			"(box %p)\n", box->last, c, box);
	for (prev = 0, c = box->children; c; prev = c, c = c->next) {
		if (c->parent != box)
			fprintf(stream, "warning: box->parent %p (should be "
				"%p) (box on next line)\n",
				c->parent, box);
		if (c->prev != prev)
			fprintf(stream, "warning: box->prev %p (should be "
				"%p) (box on next line)\n",
				c->prev, prev);
		box_dump(stream, c, depth + 1, style);
	}
}


/* exported interface documented in html/box_inspect.h */
void box_scroll_back(const struct box *box, int *x, int *y)
{
	*x = *y = 0;
	if (box->scrolls_back == false)
		return;
	if (css_computed_overflow_x(box->style) != CSS_OVERFLOW_VISIBLE)
		*x = max(0, -box->extent.x0);
	if (css_computed_overflow_y(box->style) != CSS_OVERFLOW_VISIBLE)
		*y = max(0, -box->extent.y0);
}


/* exported interface documented in html/box_inspect.h */
int box_scroll_x(const struct box *box)
{
	int x, y;

	if (box->scroll_x == NULL)
		return box->shift_x;
	box_scroll_back(box, &x, &y);
	return scrollbar_get_offset(box->scroll_x) - x;
}


/* exported interface documented in html/box_inspect.h */
int box_scroll_y(const struct box *box)
{
	int x, y;

	if (box->scroll_y == NULL)
		return box->shift_y;
	box_scroll_back(box, &x, &y);
	return scrollbar_get_offset(box->scroll_y) - y;
}


/* exported interface documented in html/box_inspect.h */
bool box_hides_bars(const struct box *box)
{
	lwc_string *width = box->style == NULL ? NULL :
			css_computed_scrollbar_width(box->style);

	return width != NULL && strcmp(lwc_string_data(width), "none") == 0;
}


/* exported interface documented in html/box_inspect.h */
int box_bar_width(const struct box *box)
{
	bool has_bar;

	if (box->style == NULL || box->type == BOX_INLINE ||
			box->type == BOX_TEXT || box_hides_bars(box))
		return 0;
	has_bar = box_overflow_y(box) == CSS_OVERFLOW_SCROLL ||
			(box->flags & HAS_BAR_Y) != 0;
	return max(layout_bar(box, RIGHT), has_bar ? SCROLLBAR_WIDTH : 0) +
			layout_bar(box, LEFT);
}


/* exported interface documented in html/box_inspect.h */
int box_bar_height(const struct box *box)
{
	return box->style != NULL && box->type != BOX_INLINE &&
			box->type != BOX_TEXT &&
			(box_overflow_x(box) ==
			CSS_OVERFLOW_SCROLL ||
			(box->flags & HAS_BAR_X) != 0) &&
			box_hides_bars(box) == false ? SCROLLBAR_WIDTH : 0;
}


/* exported interface documented in html/box_inspect.h */
void box_scroll_limit(const struct box *box, int *x, int *y)
{
	*x = *y = 0;
	if (box->style == NULL || box->parent == NULL)
		return;
	if (box_overflow_x(box) != CSS_OVERFLOW_VISIBLE &&
			box_overflow_x(box) != CSS_OVERFLOW_CLIP)
		*x = max(0, box->extent.x1 - box->padding[LEFT] -
				box->width - box->padding[RIGHT]);
	if (box_overflow_y(box) != CSS_OVERFLOW_VISIBLE &&
			box_overflow_y(box) != CSS_OVERFLOW_CLIP)
		*y = max(0, box->extent.y1 - box->padding[TOP] -
				box->height - box->padding[BOTTOM]);
}


/* exported interface documented in html/box_inspect.h */
bool box_set_scroll(struct box *box, int x, int y)
{
	int most_x, most_y, old_x = box->shift_x, old_y = box->shift_y;
	int back_x, back_y;

	box_scroll_limit(box, &most_x, &most_y);
	box_scroll_back(box, &back_x, &back_y);
	if (box->scroll_x != NULL)
		scrollbar_set(box->scroll_x, x + back_x, false);
	else
		box->shift_x = max(-back_x, min(x, most_x));
	if (box->scroll_y != NULL)
		scrollbar_set(box->scroll_y, y + back_y, false);
	else
		box->shift_y = max(-back_y, min(y, most_y));
	return box->shift_x != old_x || box->shift_y != old_y;
}


/* exported interface documented in html/box.h */
bool box_vscrollbar_present(const struct box * const box)
{
	int x, y;

	if (box->scrolls_back) {
		box_scroll_back(box, &x, &y);
		if (y > 0)
			return true;
	}
	return box->padding[TOP] +
		box->height +
		box->padding[BOTTOM] < box->extent.y1;
}


/* exported interface documented in html/box.h */
bool box_hscrollbar_present(const struct box * const box)
{
	int x, y;

	if (box->scrolls_back) {
		box_scroll_back(box, &x, &y);
		if (x > 0)
			return true;
	}
	return box->padding[LEFT] +
		box->width +
		box->padding[RIGHT] < box->extent.x1;
}


/* Exported function documented in html/box.h */
struct box *
box_pick_text_box(struct html_content *html,
		  int x, int y,
		  int dir,
		  int *dx, int *dy)
{
	struct box *text_box = NULL;
	struct box *box;
	int nr_xd, nr_yd;
	int bx, by;
	int fx, fy;
	int tx, ty;

	if (html == NULL)
		return NULL;

	box = html->layout;
	bx = box->margin[LEFT];
	by = box->margin[TOP];
	fx = bx;
	fy = by;

	if (!box_nearest_text_box(box, bx, by, fx, fy, x, y,
				  dir, &text_box, &tx, &ty, &nr_xd, &nr_yd)) {
		if (text_box && text_box->text && !text_box->object) {
			int w = (text_box->padding[LEFT] +
				 text_box->width +
				 text_box->padding[RIGHT]);
			int h = (text_box->padding[TOP] +
				 text_box->height +
				 text_box->padding[BOTTOM]);
			int x1, y1;

			y1 = ty + h;
			x1 = tx + w;

			/* ensure point lies within the text box */
			if (x < tx) x = tx;
			if (y < ty) y = ty;
			if (y > y1) y = y1;
			if (x > x1) x = x1;
		}
	}

	/* return coordinates relative to box */
	*dx = x - tx;
	*dy = y - ty;

	return text_box;
}
