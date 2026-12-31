/*
 * This file is part of NetSurf, http://www.netsurf-browser.org/
 *
 * NetSurf is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; version 2 of the License.
 */

/**
 * \file
 * Positioned boxes in the order they are painted.
 */

#include <limits.h>
#include <math.h>
#include <stdlib.h>
#include <dom/dom.h>

#include "utils/errors.h"
#include "utils/utils.h"
#include "netsurf/types.h"
#include "netsurf/content.h"
#include "netsurf/browser_window.h"
#include "css/utils.h"
#include "desktop/scrollbar.h"

#include "content/hlcache.h"
#include "html/private.h"
#include "html/box.h"
#include "html/box_inspect.h"
#include "html/redraw_group.h"
#include "html/redraw_layers.h"
#include "html/text_decoration.h"
#include "html/states.h"
#include "html/layers.h"
#include "html/layout_contain.h"
#include "html/transform.h"
#include "html/space.h"

/** Most inline layers inside each other in one line */
#define SPANS_MAX 8

/** The CSS position of a box. */
static enum css_position_e position_of(const struct box *box)
{
	if (box->style == NULL || box->type == BOX_TEXT ||
			box->type == BOX_INLINE_END)
		return CSS_POSITION_STATIC;
	return css_computed_position(box->style);
}

/** Whether a box stays at its place in the window. */
static bool is_fixed(const struct box *box)
{
	return position_of(box) == CSS_POSITION_FIXED &&
			html_transform_above(box) == NULL;
}

/** Whether a flex or grid item has a z-index, which then needs no position. */
static bool is_stacked_item(const struct box *box)
{
	int32_t z;

	return box->parent != NULL && box->style != NULL &&
			(box->parent->type == BOX_FLEX ||
			box->parent->type == BOX_INLINE_FLEX) &&
			css_computed_z_index(box->style, &z) ==
			CSS_Z_INDEX_SET;
}

/** Whether a box can be painted apart from its line or block. */
static bool can_be_layer(const struct box *box)
{
	if (html_box_holds_all(box) || is_stacked_item(box) ||
			html_box_is_group(box) ||
			(html_space_hides_back(box) && html_space_has(box)))
		return true;
	switch (box->type) {
	case BOX_BLOCK:
	case BOX_INLINE_BLOCK:
	case BOX_TABLE:
	case BOX_FLEX:
	case BOX_INLINE_FLEX:
		return box->parent != NULL &&
				position_of(box) != CSS_POSITION_STATIC;
	case BOX_TABLE_ROW_GROUP:
	case BOX_TABLE_ROW:
	case BOX_TABLE_CELL:
		return box->style != NULL &&
				(position_of(box) == CSS_POSITION_RELATIVE ||
				position_of(box) == CSS_POSITION_STICKY);
	default:
		return false;
	}
}

/** Add a layer to the list. */
static int add_layer(html_content *c, struct box *box, int parent)
{
	struct html_layer *list;
	int32_t z = 0;
	bool has_z;

	if ((c->layer_count & 31) == 0) {
		list = realloc(c->layers, (c->layer_count + 32) *
				sizeof(*list));
		if (list == NULL)
			return parent;
		c->layers = list;
	}
	list = &c->layers[c->layer_count];
	list->box = box;
	list->parent = parent;
	list->fixed = box->parent != NULL && is_fixed(box);
	has_z = box->parent != NULL && (position_of(box) !=
			CSS_POSITION_STATIC || is_stacked_item(box)) &&
			css_computed_z_index(box->style, &z) ==
			CSS_Z_INDEX_SET;
	list->context = box->parent == NULL || list->fixed || has_z ||
			position_of(box) == CSS_POSITION_FIXED ||
			position_of(box) == CSS_POSITION_STICKY ||
			html_box_holds_all(box) ||
			html_box_is_group(box) || html_space_has(box);
	list->z = has_z ? FIXTOINT(z) : 0;
	return c->layer_count++;
}

/** Add a layer that is above all others if its element is in the top layer. */
static int add_any_layer(html_content *c, struct box *box, int parent)
{
	int place = position_of(box) != CSS_POSITION_FIXED &&
			position_of(box) != CSS_POSITION_ABSOLUTE ? 0 : html_top_place(box->node);
	int layer = add_layer(c, box, place == 0 ? parent : 0);

	if (place != 0 && layer != 0) {
		c->layers[layer].z = 0x40000000 + place;
		c->layers[layer].context = true;
	}
	return layer;
}

/**
 * Hand floats over to the layers that they are in.
 *
 * The layout puts all floats of a block formatting context in the list of its
 * outer box. The painter and the search for a point need them in the layer.
 *
 * \param cont  box with floats, the layers below it are known
 */
static void move_floats(struct box *cont)
{
	struct box *f, *next, *b, *holder;
	struct box **end = &cont->float_children, **last;
	int x, y;

	for (f = cont->float_children; f != NULL; f = next) {
		next = f->next_float;
		for (holder = f->parent; holder != NULL && holder != cont &&
				(holder->flags & LAYER) == 0;
				holder = holder->parent)
			;
		if (holder == NULL || holder == cont) {
			*end = f;
			end = &f->next_float;
			continue;
		}
		x = y = 0;
		for (b = holder; b != cont && b != NULL; b = b->parent) {
			x += b->x;
			y += b->y;
		}
		f->x -= x;
		f->y -= y;
		f->float_container = holder;
		f->next_float = NULL;
		for (last = &holder->float_children; *last != NULL;
				last = &(*last)->next_float)
			;
		*last = f;
	}
	*end = NULL;
}

/** Whether a box cuts its content with round corners. */
static bool is_round_scroller(const struct box *b)
{
	return b->type != BOX_INLINE && b->parent != NULL &&
			(box_overflow_x(b) !=
			CSS_OVERFLOW_VISIBLE || box_overflow_y(b) != CSS_OVERFLOW_VISIBLE) &&
			html_paint_has_shape(b);
}

/** Get how far the shadows, the frame and the text of a box hang out of it. */
static int own_reach(const html_content *c, struct box *b)
{
	int shadow = html_paint_shadow_reach(c, b);
	int text = html_text_reach(c, b->style);

	return max(max(shadow, text), html_paint_frame_reach(c, b));
}

/* exported function documented in html/layers.h */
int html_box_reach(const struct box *b)
{
	return html_box_is_span(b) && b->parent != NULL ? b->parent->reach :
			b->reach;
}

/**
 * Look for positioned boxes below a box.
 *
 * A box is flat if there are none and nothing hangs out of the boxes in it. This
 * depends on styles only, so it needs no look again when the box was kept.
 *
 * \return how far shadows hang out of the boxes below it
 */
static int find_layers(html_content *c, struct box *parent, int context)
{
	int reach = 0;
	bool flat = parent->float_children == NULL;
	struct box *b, *end[SPANS_MAX];
	int layer, outer[SPANS_MAX], spans = 0;

	for (b = parent->children; b != NULL; b = b->next) {
		while (spans > 0 && b == end[spans - 1])
			context = outer[--spans];
		b->flags &= ~LAYER;
		if (b->style != NULL && (is_fixed(b) ||
				(html_paint_has_image(b) &&
				html_paint_is_fixed(b))))
			c->has_fixed = true;
		if (b->style != NULL && is_round_scroller(b))
			c->has_round_clip = true;
		if (b->style != NULL && (html_paint_has_image(b) ||
				is_round_scroller(b) ||
				html_space_hides_back(b) ||
				position_of(b) != CSS_POSITION_STATIC))
			flat = false;
		if (b->style != NULL)
			b->reach = own_reach(c, b);
		else
			b->reach = 0;
		layer = context;
		if (can_be_layer(b)) {
			flat = false;
			layer = add_any_layer(c, b, context);
			b->stick_x = b->stick_y = 0;
			if (position_of(b) == CSS_POSITION_STICKY)
				c->has_sticky = c->has_fixed = true;
			if (layer != context) {
				b->flags |= LAYER;
				if (c->layers[layer].context == false)
					layer = context;
			}
			if (layer != context && html_box_is_span(b) &&
					b->inline_end != NULL &&
					spans < SPANS_MAX) {
				end[spans] = b->inline_end;
				outer[spans++] = context;
				context = layer;
			}
		}
		if (layout_contain_hides(b)) {
			flat = false;
		} else if (b->flat == false || c->layers_stale ||
				b->float_children != NULL) {
			int inside = find_layers(c, b, layer);

			b->reach = max(b->reach, inside);
			flat = flat && b->flat;
		}
		reach = max(reach, b->reach);
	}
	if (parent->float_children != NULL)
		move_floats(parent);
	parent->flat = flat && reach == 0;
	return reach;
}

/* exported function documented in html/layers.h */
void html_layers_update(html_content *c)
{
	c->layer_count = 0;
	c->has_fixed = false;
	c->has_sticky = false;
	c->has_round_clip = false;
	if (c->layout == NULL)
		return;
	add_layer(c, c->layout, -1);
	if (c->layer_count == 1)
		c->layout->reach = find_layers(c, c->layout, 0);
	c->layers_stale = false;
	html_space_update(c);
}

/* exported function documented in html/layers.h */
void html_layers_free(html_content *c)
{
	free(c->layers);
	c->layers = NULL;
	c->layer_count = 0;
}

/* exported function documented in html/layers.h */
bool html_layers_have_fixed(struct hlcache_handle *h)
{
	html_content *c;

	if (h == NULL || content_get_type(h) != CONTENT_HTML)
		return false;
	c = (html_content *)hlcache_handle_get_content(h);
	return c != NULL && c->has_fixed;
}

/* exported function documented in html/layers.h */
bool html_early_scroll(struct hlcache_handle *h, int *x, int *y)
{
	html_content *c;

	if (h == NULL || content_get_type(h) != CONTENT_HTML)
		return false;
	c = (html_content *) hlcache_handle_get_content(h);
	*x = c->early_x;
	*y = c->early_y;
	return *x != 0 || *y != 0;
}

/** Get a length of a sticky box from the side of its scroll area. */
static bool sticky_length(const html_content *c, const struct box *box,
		enum box_side side, int size, int *length)
{
	css_fixed value = 0;
	css_unit unit = CSS_UNIT_PX;
	bool set;

	switch (side) {
	case TOP:
		set = css_computed_top(box->style, &value, &unit) ==
				CSS_TOP_SET;
		break;
	case RIGHT:
		set = css_computed_right(box->style, &value, &unit) ==
				CSS_RIGHT_SET;
		break;
	case BOTTOM:
		set = css_computed_bottom(box->style, &value, &unit) ==
				CSS_BOTTOM_SET;
		break;
	default:
		set = css_computed_left(box->style, &value, &unit) ==
				CSS_LEFT_SET;
		break;
	}
	if (set)
		*length = FIXTOINT(css_unit_len2device_px_of(box->style,
				&c->unit_len_ctx, value, unit,
				INTTOFIX(size)));
	return set;
}

/**
 * Find how far a box moves along one axis to stay in view.
 *
 * \param from,to        sides of the box
 * \param start,end      sides of the visible area, without the lengths
 * \param low,high       sides of what holds the box
 * \param before,after   distance to keep from the sides of the visible area
 * \param has_before     whether there is a distance before
 * \param has_after      whether there is a distance after
 */
static int sticky_shift(int from, int to, int start, int end, int low,
		int high, int before, int after, bool has_before,
		bool has_after)
{
	int shift = 0;

	if (has_after && to > end - after)
		shift = max(end - after - to, min(low - from, 0));
	if (has_before && from + shift < start + before)
		shift = min(start + before - from, max(high - to, 0));
	return shift;
}

/** Get a margin of a box, 0 for auto. */
static int margin_of(const struct box *box, enum box_side side)
{
	css_fixed value;
	css_unit unit;
	uint8_t type;

	switch (side) {
	case TOP:
		type = css_computed_margin_top(box->style, &value, &unit);
		break;
	case RIGHT:
		type = css_computed_margin_right(box->style, &value, &unit);
		break;
	case BOTTOM:
		type = css_computed_margin_bottom(box->style, &value, &unit);
		break;
	default:
		type = css_computed_margin_left(box->style, &value, &unit);
		break;
	}
	return type == CSS_MARGIN_AUTO ? 0 : box->margin[side];
}

/** Find the box whose content box holds a sticky box. */
static struct box *sticky_holder(struct box *box)
{
	struct box *b = box->parent;
	bool part = box->type == BOX_TABLE_CELL ||
			box->type == BOX_TABLE_ROW ||
			box->type == BOX_TABLE_ROW_GROUP;

	while (b->parent != NULL && (part ? b->type != BOX_TABLE :
			b->type == BOX_INLINE_CONTAINER ||
			b->type == BOX_INLINE || b->type == BOX_FLOAT_LEFT ||
			b->type == BOX_FLOAT_RIGHT))
		b = b->parent;
	return b;
}

/** Whether a box can scroll its content. */
static bool is_scroller(const struct box *box)
{
	uint8_t x, y;

	if (box->style == NULL || box->type == BOX_INLINE ||
			box->parent == NULL)
		return false;
	x = box_overflow_x(box);
	y = box_overflow_y(box);
	return (x != CSS_OVERFLOW_VISIBLE && x != CSS_OVERFLOW_CLIP) ||
			(y != CSS_OVERFLOW_VISIBLE && y != CSS_OVERFLOW_CLIP);
}

/** Set the distance of a sticky box from its place in the flow. */
static void stick(html_content *c, struct box *box)
{
	struct box *hold = sticky_holder(box), *b;
	struct rect view = { 0, 0, 0, 0 }, in;
	int x, y, side[4] = { 0, 0, 0, 0 }, i, back;
	bool set[4];

	box->stick_x = box->stick_y = 0;
	for (b = box->parent; b != NULL; b = b->parent)
		if (is_scroller(b) || is_fixed(b))
			break;
	if (b != NULL && is_scroller(b)) {
		box_coords(b, &x, &y);
		view.x0 = x + b->padding[LEFT];
		view.y0 = y + b->padding[TOP];
		view.x1 = view.x0 + b->width;
		view.y1 = view.y0 + b->height;
	} else {
		if (b == NULL && c->bw != NULL)
			browser_window_scroll_position(c->bw, &view.x0,
					&view.y0);
		view.x1 = view.x0 + FIXTOINT(c->unit_len_ctx.viewport_width);
		view.y1 = view.y0 + FIXTOINT(c->unit_len_ctx.viewport_height);
	}
	box_coords(hold, &x, &y);
	in.x0 = x + hold->padding[LEFT];
	in.y0 = y + hold->padding[TOP];
	in.x1 = in.x0 + hold->width;
	in.y1 = in.y0 + hold->height;
	if (hold == b) {
		if (b->scrolls_back != 0) {
			box_scroll_back(b, &i, &back);
			in.x0 -= i;
			in.y0 -= back;
		}
		in.x0 -= box_scroll_x(b);
		in.y0 -= box_scroll_y(b);
		in.x1 = max(in.x1, x + b->extent.x1 - b->padding[RIGHT]) -
				box_scroll_x(b);
		in.y1 = max(in.y1, y + b->extent.y1 - b->padding[BOTTOM]) -
				box_scroll_y(b);
	}
	for (i = 0; i < 4; i++)
		set[i] = sticky_length(c, box, i, i == TOP || i == BOTTOM ?
				view.y1 - view.y0 : view.x1 - view.x0,
				&side[i]);
	box_coords(box, &x, &y);
	x -= box->border[LEFT].width;
	y -= box->border[TOP].width;
	box->stick_x = sticky_shift(x, x + box->border[LEFT].width +
			box->padding[LEFT] + box->width +
			box->padding[RIGHT] + box->border[RIGHT].width,
			view.x0, view.x1, in.x0 + margin_of(box, LEFT),
			in.x1 - margin_of(box, RIGHT), side[LEFT],
			side[RIGHT], set[LEFT], set[RIGHT]);
	box->stick_y = sticky_shift(y, y + box->border[TOP].width +
			box->padding[TOP] + box->height +
			box->padding[BOTTOM] + box->border[BOTTOM].width,
			view.y0, view.y1, in.y0 + margin_of(box, TOP),
			in.y1 - margin_of(box, BOTTOM), side[TOP],
			side[BOTTOM], set[TOP], set[BOTTOM]);
}

/* exported function documented in html/layers.h */
void html_layers_stick(html_content *c)
{
	int i;

	if (c->has_sticky == false)
		return;
	for (i = 1; i < c->layer_count; i++)
		if (position_of(c->layers[i].box) == CSS_POSITION_STICKY)
			stick(c, c->layers[i].box);
}

/**
 * Cut a range to the inside of a box, without its scroll bars, if its overflow
 * is not visible.
 */
static void clip_to_box(const html_content *c, const struct box *box, int x,
		int y, struct rect *clip)
{
	int m[4];
	int bar = box_hides_bars(box) ? 0 : SCROLLBAR_WIDTH;

	box_clip_margin(&c->unit_len_ctx, box, m);
	if (box_overflow_x(box) != CSS_OVERFLOW_VISIBLE) {
		clip->x0 = max(clip->x0, x - m[LEFT]);
		clip->x1 = min(clip->x1, x + box->padding[LEFT] + box->width +
				box->padding[RIGHT] + m[RIGHT] - (box->scroll_y != NULL ?
				bar : 0));
	}
	if (box_overflow_y(box) != CSS_OVERFLOW_VISIBLE) {
		clip->y0 = max(clip->y0, y - m[TOP]);
		clip->y1 = min(clip->y1, y + box->padding[TOP] + box->height +
				box->padding[BOTTOM] + m[BOTTOM] - (box->scroll_x != NULL ?
				bar : 0));
	}
}

/** Get a side of the clip property in pixels. */
static int clip_side(const html_content *c, const struct box *box, bool is_auto,
		css_fixed length, css_unit unit, int size)
{
	return is_auto ? size : FIXTOINT(css_unit_len2device_px(box->style,
			&c->unit_len_ctx, length, unit));
}

/* exported function documented in html/layers.h */
bool html_box_clip(const html_content *c, const struct box *box, struct rect *r)
{
	css_computed_clip_rect clip;
	enum css_position_e pos;

	if (box->style == NULL || css_computed_clip(box->style, &clip) !=
			CSS_CLIP_RECT)
		return false;
	pos = position_of(box);
	if (pos != CSS_POSITION_ABSOLUTE && pos != CSS_POSITION_FIXED)
		return false;
	r->x0 = clip_side(c, box, clip.left_auto, clip.left, clip.lunit, 0);
	r->y0 = clip_side(c, box, clip.top_auto, clip.top, clip.tunit, 0);
	r->x1 = clip_side(c, box, clip.right_auto, clip.right, clip.runit,
			box->border[LEFT].width + box->padding[LEFT] +
			box->width + box->padding[RIGHT] +
			box->border[RIGHT].width);
	r->y1 = clip_side(c, box, clip.bottom_auto, clip.bottom, clip.bunit,
			box->border[TOP].width + box->padding[TOP] +
			box->height + box->padding[BOTTOM] +
			box->border[BOTTOM].width);
	return true;
}

/** Cut a range to what the clip property of a box shows. */
static void cut_to_clip(const html_content *c, const struct box *box, int x,
		int y, struct rect *clip)
{
	struct rect r;

	if (html_box_clip(c, box, &r) == false)
		return;
	x -= box->border[LEFT].width;
	y -= box->border[TOP].width;
	clip->x0 = max(clip->x0, x + r.x0);
	clip->y0 = max(clip->y0, y + r.y0);
	clip->x1 = min(clip->x1, x + r.x1);
	clip->y1 = min(clip->y1, y + r.y1);
}

/* exported function documented in html/layers.h */
int html_layer_parts(const struct html_layer *layer)
{
	struct rect clip;
	int x = 0, y = 0;

	return (layer->box->flags & TRANSFORMED) != 0 ? 1 :
			box_parts(layer->box, 0, &x, &y, &clip);
}

/* exported function documented in html/layers.h */
bool html_layer_place(const html_content *c, const struct html_layer *layer,
		int part, int *x, int *y, struct rect *clip)
{
	struct box *b = layer->box;
	enum css_position_e pos = position_of(b), next;
	int sx = 0, sy = 0, bx, by;
	struct rect column;

	if ((b->flags & TRANSFORMED) != 0 && b->transform->hidden)
		return false;
	box_coords(b, x, y);
	if ((b->flags & TRANSFORMED) == 0 &&
			box_parts(b, part, x, y, &column) > 1) {
		clip->x0 = max(clip->x0, column.x0);
		clip->y0 = max(clip->y0, column.y0);
		clip->x1 = min(clip->x1, column.x1);
		clip->y1 = min(clip->y1, column.y1);
	}
	if (html_space_root(b) != NULL) {
		b = html_space_root(b);
		pos = position_of(b);
	}
	for (b = html_box_above(b); b != NULL && b->parent != NULL;
			b = html_box_above(b)) {
		next = position_of(b);
		if (html_box_holds_all(b) == false) {
			if (pos == CSS_POSITION_FIXED)
				continue;
			if (pos == CSS_POSITION_ABSOLUTE &&
					next == CSS_POSITION_STATIC)
				continue;
		}
		if (b->style != NULL && b->type != BOX_INLINE) {
			box_coords(b, &bx, &by);
			clip_to_box(c, b, bx, by, clip);
			cut_to_clip(c, b, bx, by, clip);
		}
		if ((b->flags & TRANSFORMED) != 0 || (html_group_has_filter(b)
				&& html_box_is_group(b)))
			break;
		if (html_space_root(b) != NULL) {
			b = html_space_root(b);
			next = position_of(b);
		}
		pos = next;
	}
	for (b = layer->box; b != NULL; b = b->parent) {
		if (b != layer->box && (b->flags & TRANSFORMED) != 0)
			break;
		if (html_space_root(b) != NULL)
			b = html_space_root(b);
		if (is_fixed(b) == false)
			continue;
		browser_window_scroll_position(c->bw, &sx, &sy);
		*x += sx;
		*y += sy;
		if (b != layer->box) {
			clip->x0 += clip->x0 == INT_MIN ? 0 : sx;
			clip->y0 += clip->y0 == INT_MIN ? 0 : sy;
			clip->x1 += clip->x1 == INT_MAX ? 0 : sx;
			clip->y1 += clip->y1 == INT_MAX ? 0 : sy;
		}
		break;
	}
	if ((layer->box->flags & TRANSFORMED) == 0)
		cut_to_clip(c, layer->box, *x, *y, clip);
	return clip->x0 < clip->x1 && clip->y0 < clip->y1;
}

/* exported function documented in html/layers.h */
int html_layer_round_clips(const html_content *c,
		const struct html_layer *layer, struct box **list, int count)
{
	struct box *b = layer->box;
	enum css_position_e pos = position_of(b), next;
	int n = 0;

	if (c->has_round_clip == false)
		return 0;
	if (html_space_root(b) != NULL) {
		b = html_space_root(b);
		pos = position_of(b);
	}
	for (b = html_box_above(b); b != NULL && b->parent != NULL && n < count;
			b = html_box_above(b)) {
		next = position_of(b);
		if (html_box_holds_all(b) == false && (pos ==
				CSS_POSITION_FIXED || (pos ==
				CSS_POSITION_ABSOLUTE && next ==
				CSS_POSITION_STATIC)))
			continue;
		if (b->style != NULL && is_round_scroller(b))
			list[n++] = b;
		if ((b->flags & TRANSFORMED) != 0 || (html_group_has_filter(b)
				&& html_box_is_group(b)))
			break;
		pos = next;
	}
	return n;
}

static struct box *search(html_content *c, int context, int x, int y,
		int *box_x, int *box_y);

/** Whether a point is in what a box holds. */
static bool has_box_at(html_content *c, struct box *b, int bx, int by, int x,
		int y)
{
	bx -= box_scroll_x(b);
	by -= box_scroll_y(b);
	return box_at_point(&c->unit_len_ctx, b, x, y, &bx, &by) != NULL;
}

/** Whether a point is in a box or in what the box holds. */
static bool is_in(html_content *c, struct box *b, int bx, int by, int x, int y)
{
	return (box_takes_pointer(b) && x >= bx && y >= by && x < bx + b->padding[LEFT] + b->width +
			b->padding[RIGHT] && y < by + b->padding[TOP] +
			b->height + b->padding[BOTTOM]) ||
			has_box_at(c, b, bx, by, x, y);
}

/** Whether a clip path hides a pixel, from the place of the box. */
static bool is_clipped(const html_content *c, struct box *b, int x, int y)
{
	return html_group_hides(c, b, x + b->border[LEFT].width + .5f,
			y + b->border[TOP].width + .5f);
}

/**
 * Look for a box at a point in a layer with a matrix.
 *
 * The place of the box is set so that the distance from the box to the point
 * is the one before the matrix.
 */
static struct box *search_matrix(html_content *c, int layer, int x, int y,
		int *box_x, int *box_y)
{
	struct box *b = c->layers[layer].box, *found;
	struct rect clip = { INT_MIN, INT_MIN, INT_MAX, INT_MAX };
	int px, py, bx, by, ix, iy;
	double at_x, at_y;

	if (html_layer_place(c, &c->layers[layer], 0, &px, &py, &clip) ==
			false ||
			x < clip.x0 || x >= clip.x1 || y < clip.y0 ||
			y >= clip.y1)
		return NULL;
	at_x = x + 0.5 - px;
	at_y = y + 0.5 - py;
	if (html_matrix_find(b->transform->m, &at_x, &at_y) == false)
		return NULL;
	box_coords(b, &bx, &by);
	ix = bx + floor(at_x);
	iy = by + floor(at_y);
	if (is_clipped(c, b, ix - bx, iy - by))
		return NULL;
	found = search(c, layer, ix, iy, box_x, box_y);
	if (found == NULL) {
		b->flags |= SEARCH_ROOT;
		if (is_in(c, b, bx, by, ix, iy) == false) {
			b->flags &= ~SEARCH_ROOT;
			return NULL;
		}
		*box_x = bx;
		*box_y = by;
		found = b;
	}
	*box_x += x - ix;
	*box_y += y - iy;
	return found;
}

/** Look for the top layer of a context that has a box at a point. */
static struct box *search(html_content *c, int context, int x, int y,
		int *box_x, int *box_y)
{
	int below = INT_MAX, z, i, part, bx, by;
	struct html_layer *l;
	struct box *found, *b;
	struct rect clip;
	bool own = false;

	while (true) {
		z = INT_MIN;
		for (i = context + 1; i < c->layer_count; i++) {
			l = &c->layers[i];
			if (l->parent == context && l->z < below && l->z > z)
				z = l->z;
		}
		if (z < 0 && own == false && context != 0) {
			own = true;
			return NULL;
		}
		if (z == INT_MIN)
			return NULL;
		for (i = c->layer_count - 1; i > context; i--) {
			l = &c->layers[i];
			if (l->parent != context || l->z != z)
				continue;
			if ((l->box->flags & TRANSFORMED) != 0) {
				found = search_matrix(c, i, x, y, box_x, box_y);
				if (found != NULL)
					return found;
				continue;
			}
			clip.x0 = clip.y0 = INT_MIN;
			clip.x1 = clip.y1 = INT_MAX;
			if (l->box->style != NULL && css_computed_clip_path(
					l->box->style) != NULL && (
					html_layer_place(c, l, 0, &bx, &by, &clip)
					== false || is_clipped(c, l->box,
					x - bx, y - by)))
				continue;
			clip.x0 = clip.y0 = INT_MIN;
			clip.x1 = clip.y1 = INT_MAX;
			if (html_group_has_filter(l->box) && (html_layer_place(
					c, l, 0, &bx, &by, &clip) == false ||
					x < clip.x0 || x >= clip.x1 ||
					y < clip.y0 || y >= clip.y1))
				continue;
			if (l->context) {
				found = search(c, i, x, y, box_x, box_y);
				if (found != NULL)
					return found;
			}
			for (part = html_layer_parts(l) - 1; part >= 0;
					part--) {
				clip.x0 = clip.y0 = INT_MIN;
				clip.x1 = clip.y1 = INT_MAX;
				if (html_layer_place(c, l, part, &bx, &by,
						&clip) == false ||
						x < clip.x0 || x >= clip.x1 ||
						y < clip.y0 || y >= clip.y1)
					continue;
				*box_x = bx;
				*box_y = by;
				l->box->flags |= SEARCH_ROOT;
				b = l->box;
				if (is_in(c, b, bx, by, x, y))
					return b;
				l->box->flags &= ~SEARCH_ROOT;
			}
		}
		below = z;
	}
}

/** Test if something in a layer can be seen at a point. */
static bool is_seen(html_content *c, struct box *box, int x, int y,
		int box_x, int box_y)
{
	box_x -= box_scroll_x(box);
	box_y -= box_scroll_y(box);
	while (box != NULL && ((box->node == NULL && box->text == NULL) ||
			(box->style != NULL &&
			css_computed_visibility(box->style) ==
			CSS_VISIBILITY_HIDDEN)))
		box = box_at_point(&c->unit_len_ctx, box, x, y, &box_x,
				&box_y);
	return box != NULL;
}

/* exported function documented in html/layers.h */
struct box *html_layer_at_point(html_content *c, int x, int y,
		int *box_x, int *box_y)
{
	struct box *found = NULL, *hidden[64];
	int i, count = 0;

	html_layers_stick(c);
	for (i = 0; i < c->layer_count; i++)
		c->layers[i].box->flags &= ~SEARCH_ROOT;
	while (c->layer_count > 1) {
		found = search(c, 0, x, y, box_x, box_y);
		if (found == NULL || count == 64 || (found->flags & PASSED) != 0
				|| is_seen(c, found, x, y, *box_x, *box_y))
			break;
		found->flags &= ~SEARCH_ROOT;
		found->flags |= PASSED;
		hidden[count++] = found;
	}
	for (i = 0; i < count; i++)
		hidden[i]->flags &= ~PASSED;
	if (found != NULL) {
		*box_x -= box_scroll_x(found);
		*box_y -= box_scroll_y(found);
		return found;
	}
	*box_x = c->layout->margin[LEFT];
	*box_y = c->layout->margin[TOP];
	return c->layout;
}

/** Boxes found at a point. */
struct hits {
	struct box **box; /**< the boxes, the top one first */
	int count; /**< number of them */
	int size; /**< room for them */
};

/** Add a box that can be seen. */
static void add_hit(struct hits *h, struct box *b)
{
	if (h->count < h->size && b->type != BOX_TABLE_ROW &&
			b->type != BOX_TABLE_ROW_GROUP && (b->style == NULL ||
			css_computed_visibility(b->style) ==
			CSS_VISIBILITY_VISIBLE))
		h->box[h->count++] = b;
}

/** Whether a box is a float. */
static bool is_float(const struct box *b)
{
	return b->type == BOX_FLOAT_LEFT || b->type == BOX_FLOAT_RIGHT;
}

/** Whether a box is an item of a flex or grid container. */
static bool is_item(const struct box *b)
{
	return b->parent != NULL && (b->parent->type == BOX_FLEX ||
			b->parent->type == BOX_INLINE_FLEX);
}

/** Find the outer box in a root that is painted as a whole with a box. */
static struct box *whole_box(struct box *b, const struct box *root)
{
	struct box *whole = NULL;

	for (; b != NULL && b != root; b = b->parent)
		if (is_float(b) || b->type == BOX_INLINE_BLOCK ||
				b->type == BOX_INLINE_FLEX || is_item(b))
			whole = b;
	return whole;
}

/** Add boxes in the order of the tree as they are painted: the text is above
 * the floats, and those are above the blocks. */
static void add_painted(struct hits *h, struct box **list, int count,
		const struct box *root)
{
	struct box *whole;
	int step, kind, i, first;

	for (step = 0; step < 4; step++) {
		for (i = count - 1; i >= 0; i = first - 1) {
			first = i;
			whole = whole_box(list[i], root);
			while (whole != NULL && first > 0 &&
					whole_box(list[first - 1], root) ==
					whole)
				first--;
			if (list[i] == root)
				kind = 3;
			else if (whole != NULL)
				kind = is_item(whole) ? 2 :
						is_float(whole) ? 1 : 0;
			else
				kind = list[i]->type == BOX_TEXT ||
						list[i]->type == BOX_INLINE ||
						list[i]->type == BOX_BR ? 0 : 2;
			if (kind != step)
				continue;
			if (whole != NULL)
				add_painted(h, list + first, i - first + 1,
						whole);
			else
				add_hit(h, list[i]);
		}
	}
}

/** Add what a layer has at a point, without the box of the layer. */
static void add_flow(html_content *c, struct hits *h, struct box *b, int bx,
		int by, int x, int y)
{
	struct box *list[256];
	int count;

	b->flags |= SEARCH_ROOT;
	count = box_hits(&c->unit_len_ctx, b, x, y, bx - box_scroll_x(b),
			by - box_scroll_y(b), list, 256);
	b->flags &= ~SEARCH_ROOT;
	add_painted(h, list, count, b);
}

/** Add the box of a layer if it is at a point. */
static void add_own(struct hits *h, struct box *b, int bx, int by, int x,
		int y)
{
	if (x >= bx - b->border[LEFT].width && y >= by - b->border[TOP].width &&
			x < bx + b->padding[LEFT] + b->width +
			b->padding[RIGHT] + b->border[RIGHT].width &&
			y < by + b->padding[TOP] + b->height +
			b->padding[BOTTOM] + b->border[BOTTOM].width &&
			box_takes_pointer(b))
		add_hit(h, b);
}

/** Find the part of a layer that a point is in. */
static bool layer_at(html_content *c, int layer, int x, int y, int *bx,
		int *by)
{
	struct html_layer *l = &c->layers[layer];
	struct rect clip;
	int part;

	for (part = html_layer_parts(l) - 1; part >= 0; part--) {
		clip.x0 = clip.y0 = INT_MIN;
		clip.x1 = clip.y1 = INT_MAX;
		if (html_layer_place(c, l, part, bx, by, &clip) &&
				x >= clip.x0 && x < clip.x1 && y >= clip.y0 &&
				y < clip.y1)
			return true;
	}
	return false;
}

/**
 * Add everything that a context of layers has at a point.
 *
 * \param context  number of the layer, 0 for the page
 * \param b        box of the layer
 * \param bx,by    place of the box
 * \param in       whether the point is in the visible part of the layer
 */
static void add_context(html_content *c, struct hits *h, int context,
		struct box *b, int bx, int by, int x, int y, bool in)
{
	int below = INT_MAX, z, i, lx, ly, mx, my, ox, oy;
	struct html_layer *l;
	bool own = false, inside;
	double at_x, at_y;

	if (context != 0 && b->style != NULL && (is_clipped(c, b, x - bx,
			y - by) || (in == false && html_group_has_filter(b))))
		return;
	while (true) {
		z = INT_MIN;
		for (i = context + 1; i < c->layer_count; i++) {
			l = &c->layers[i];
			if (l->parent == context && l->z < below && l->z > z)
				z = l->z;
		}
		if (z < 0 && own == false) {
			own = true;
			if (in)
				add_flow(c, h, b, bx, by, x, y);
		}
		if (z == INT_MIN)
			break;
		for (i = c->layer_count - 1; i > context; i--) {
			l = &c->layers[i];
			if (l->parent != context || l->z != z)
				continue;
			if ((l->box->flags & TRANSFORMED) != 0) {
				if (layer_at(c, i, x, y, &lx, &ly) == false)
					continue;
				at_x = x + 0.5 - lx;
				at_y = y + 0.5 - ly;
				if (html_matrix_find(l->box->transform->m,
						&at_x, &at_y) == false)
					continue;
				mx = lx + floor(at_x);
				my = ly + floor(at_y);
				box_coords(l->box, &ox, &oy);
				add_context(c, h, i, l->box, ox, oy,
						mx + ox - lx, my + oy - ly,
						true);
				continue;
			}
			if (l->context) {
				inside = layer_at(c, i, x, y, &lx, &ly);
				add_context(c, h, i, l->box, lx, ly, x, y,
						inside);
			} else if (layer_at(c, i, x, y, &lx, &ly)) {
				add_flow(c, h, l->box, lx, ly, x, y);
				add_own(h, l->box, lx, ly, x, y);
			}
		}
		below = z;
	}
	if (in)
		add_own(h, b, bx, by, x, y);
}

/* exported function documented in html/layers.h */
int html_hits(html_content *c, int x, int y, struct box **out, int size)
{
	struct hits h = { out, 0, size };
	int i;

	html_layers_stick(c);
	for (i = 0; i < c->layer_count; i++)
		c->layers[i].box->flags &= ~SEARCH_ROOT;
	add_context(c, &h, 0, c->layout, c->layout->margin[LEFT],
			c->layout->margin[TOP], x, y, true);
	return h.count;
}
