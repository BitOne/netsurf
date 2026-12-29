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
 * Boxes in space: perspective, and boxes that share one space.
 *
 * The children of a box with transform-style: preserve-3d are in the same space
 * as the box. Each of them gets one matrix from itself to what is around the
 * outer box of the space. In the list of layers they become neighbours of the
 * outer box, and the one that is furthest away comes first.
 */

#include <limits.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "utils/talloc.h"
#include "utils/utils.h"
#include <dom/dom.h>
#include <dom/core/script.h>

#include "html/html.h"
#include "html/private.h"
#include "html/box.h"
#include "html/box_inspect.h"
#include "html/box_construct.h"
#include "html/layers.h"
#include "html/layout_contain.h"
#include "html/redraw_group.h"
#include "html/space.h"
#include "html/transform.h"

/** Most boxes of one space that are compared with each other */
#define COMPARED_MAX 64
/** Most corners of a cut area */
#define CORNERS_MAX 16

/** A box in a space, for finding the order. */
struct plane {
	int layer;		/**< number of the layer */
	double m[9];		/**< from the box to the page */
	double back[9];		/**< from the page to the box */
	double depth[4];	/**< depth before the division, of x, y, 1 */
	double x[4], y[4];	/**< corners in the page */
	bool flat;		/**< it has an area that can be seen */
};

/** What is needed to change the list of layers. */
struct plan {
	html_content *c;
	int *up;	/**< for each layer the one before it in space, or -1 */
	int *list;	/**< layers of the space that is looked at */
	int count;
};

/** Whether a property has a value. */
static bool is_value(lwc_string *s, const char *value)
{
	return s != NULL && strcmp(lwc_string_data(s), value) == 0;
}

/* exported function documented in html/space.h */
struct box *html_space_parent(const struct box *box)
{
	struct box *p = box->parent;
	dom_node *above;

	while (p != NULL && (p->node == NULL || p->style == NULL))
		p = p->parent;
	if (p == NULL || box->node == NULL)
		return p;
	above = dom_script_shown_parent(box->node);
	while (above != NULL && above != p->node && box_for_node(above) == NULL)
		above = dom_script_shown_parent(above);
	return above == p->node ? p : NULL;
}

/* exported function documented in html/space.h */
bool html_space_is_kept(const struct box *box)
{
	return box->style != NULL && is_value(css_computed_transform_style(
			box->style), "preserve-3d") &&
			html_box_holds_all(box) &&
			html_box_is_span(box) == false &&
			html_box_is_group(box) == false &&
			box_overflow_x(box) ==
			CSS_OVERFLOW_VISIBLE &&
			box_overflow_y(box) ==
			CSS_OVERFLOW_VISIBLE &&
			(css_computed_containment(box->style) &
			CSS_CONTAINS_PAINT) == 0;
}

/* exported function documented in html/space.h */
bool html_space_hides_back(const struct box *box)
{
	return box->style != NULL && is_value(css_computed_backface_visibility(
			box->style), "hidden");
}

/* exported function documented in html/space.h */
bool html_space_has(const struct box *box)
{
	const struct box *p;

	for (p = box->parent; p != NULL && (p->node == NULL ||
			p->style == NULL); p = p->parent)
		;
	return p != NULL && css_computed_transform_style(p->style) != NULL &&
			html_space_is_kept(p) && html_space_parent(box) == p;
}

/* exported function documented in html/space.h */
struct box *html_space_root(const struct box *box)
{
	return box->transform == NULL ? NULL : box->transform->root;
}

/** Put a move before a matrix and the opposite one after it. */
static void shift_matrix(double m[16], double x, double y)
{
	double by[16] = { 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, -x, -y, 0, 1 };
	double out[16] = { 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, x, y, 0, 1 };

	html_matrix_multiply(out, m);
	html_matrix_multiply(out, by);
	memcpy(m, out, sizeof(out));
}

/** Get the matrix of a box with the perspective of the box that holds it. */
static void own_matrix(const struct box *box, const struct box *parent,
		const css_unit_ctx *ctx, double m[16])
{
	double out[16];
	int x, y, px, py;

	memcpy(m, box->transform->full, 16 * sizeof(*m));
	if (parent == NULL || css_computed_perspective(parent->style) == NULL)
		return;
	box_coords((struct box *) box, &x, &y);
	box_coords((struct box *) parent, &px, &py);
	html_transform_perspective(parent, ctx, out);
	shift_matrix(out, px - x, py - y);
	html_matrix_multiply(out, m);
	memcpy(m, out, sizeof(out));
}

/** Make a matrix for points in a plane from one for points in space. */
static bool flatten(const double from[16], double m[9])
{
	static const int index[9] = { 0, 1, 4, 5, 12, 13, 3, 7, 15 };
	int i;

	for (i = 0; i < 9; i++)
		m[i] = from[index[i]];
	if (fabs(m[6]) > 1e-12 || fabs(m[7]) > 1e-12)
		return true;
	if (m[8] <= 1e-9)
		return false;
	for (i = 0; i < 6; i++)
		m[i] /= m[8];
	m[6] = m[7] = 0;
	m[8] = 1;
	return true;
}

/** Whether a matrix changes nothing. */
static bool is_same(const double m[9])
{
	static const double same[9] = { 1, 0, 0, 1, 0, 0, 0, 0, 1 };
	int i;

	for (i = 0; i < 9; i++)
		if (fabs(m[i] - same[i]) > 1e-5)
			return false;
	return true;
}

/** Get the determinant of a matrix, 0 if it makes everything flat. */
static double volume_of(const double m[16])
{
	double a = m[0] * m[5] - m[1] * m[4], b = m[0] * m[6] - m[2] * m[4];
	double c = m[0] * m[7] - m[3] * m[4], d = m[1] * m[6] - m[2] * m[5];
	double e = m[1] * m[7] - m[3] * m[5], f = m[2] * m[7] - m[3] * m[6];
	double g = m[8] * m[13] - m[9] * m[12], h = m[8] * m[14] -
			m[10] * m[12];
	double i = m[8] * m[15] - m[11] * m[12], j = m[9] * m[14] -
			m[10] * m[13];
	double k = m[9] * m[15] - m[11] * m[13], l = m[10] * m[15] -
			m[11] * m[14];

	return a * l - b * k + c * j + d * i - e * h + f * g;
}

/** Whether the back of a box is seen, if its space is not turned around. */
static bool is_turned(const double m[9])
{
	return m[0] * (m[3] * m[8] - m[7] * m[5]) - m[2] * (m[1] * m[8] -
			m[6] * m[5]) + m[4] * (m[1] * m[7] - m[6] * m[3]) <
			-1e-9;
}

/* exported function documented in html/space.h */
void html_space_reach(const struct box *box, const css_unit_ctx *ctx,
		double side[4])
{
	double full[16], m[9];

	if (box->transform == NULL)
		return;
	own_matrix(box, html_space_parent(box), ctx, full);
	if (flatten(full, m) && is_same(m) == false)
		html_matrix_bounds(m, side);
}

/** Find the matrix of the box of a layer, and the space that it is in. */
static void find_matrix(html_content *c, struct box *b)
{
	struct box *p = html_space_parent(b);
	bool inside = p != NULL && html_space_is_kept(p);
	bool hides = html_space_hides_back(b);
	struct box_transform *t = b->transform;
	double out[16], volume;
	int x, y, px, py;

	if (t == NULL && inside == false && hides == false &&
			html_space_is_kept(b) == false)
		return;
	if (t == NULL) {
		t = b->transform = talloc_zero(b, struct box_transform);
		if (t == NULL)
			return;
		html_matrix_identity(t->full);
	}
	own_matrix(b, p, &c->unit_len_ctx, t->space);
	t->root = NULL;
	if (inside && p->transform != NULL) {
		c->has_space = true;
		t->root = p->transform->root != NULL ? p->transform->root : p;
		box_coords(b, &x, &y);
		box_coords(p, &px, &py);
		memcpy(out, p->transform->space, sizeof(out));
		shift_matrix(out, px - x, py - y);
		html_matrix_multiply(out, t->space);
		memcpy(t->space, out, sizeof(out));
	}
	volume = volume_of(t->space);
	t->hidden = flatten(t->space, t->m) == false || volume == 0 ||
			(hides && is_turned(t->m) == (volume > 0));
	if (t->hidden || is_same(t->m) == false)
		b->flags |= TRANSFORMED;
	else
		b->flags &= ~TRANSFORMED;
}

/** Cut an area to one side of a line. */
static int cut_corners(double *x, double *y, int count, double ax, double ay,
		double bx, double by, double turn)
{
	double ox[CORNERS_MAX], oy[CORNERS_MAX], from, to, part;
	int i, j, n = 0;

	for (i = 0; i < count && n < CORNERS_MAX - 1; i++) {
		j = (i + 1) % count;
		from = turn * ((bx - ax) * (y[i] - ay) - (by - ay) *
				(x[i] - ax));
		to = turn * ((bx - ax) * (y[j] - ay) - (by - ay) *
				(x[j] - ax));
		if (from >= 0) {
			ox[n] = x[i];
			oy[n++] = y[i];
		}
		if ((from >= 0) != (to >= 0)) {
			part = from / (from - to);
			ox[n] = x[i] + part * (x[j] - x[i]);
			oy[n++] = y[i] + part * (y[j] - y[i]);
		}
	}
	memcpy(x, ox, n * sizeof(*x));
	memcpy(y, oy, n * sizeof(*y));
	return n;
}

/** Get the area of a shape, less than 0 if it goes round the other way. */
static double area_of(const double *x, const double *y, int count)
{
	double sum = 0;
	int i, j;

	for (i = 0; i < count; i++) {
		j = (i + 1) % count;
		sum += x[i] * y[j] - x[j] * y[i];
	}
	return sum / 2;
}

/** Get how near a plane is at a place in the page. */
static double nearness(const struct plane *p, double x, double y)
{
	double in[3], v[3];
	int i;

	for (i = 0; i < 3; i++) {
		static const int at[3][3] = { { 0, 2, 4 }, { 1, 3, 5 },
				{ 6, 7, 8 } };

		in[i] = p->back[at[i][0]] * x + p->back[at[i][1]] * y +
				p->back[at[i][2]];
	}
	for (i = 0; i < 2; i++)
		v[i] = in[i] / in[2];
	return (p->depth[0] * v[0] + p->depth[1] * v[1] + p->depth[2]) *
			in[2];
}

/** Whether a plane is behind another one where both are. */
static bool is_behind(const struct plane *a, const struct plane *b)
{
	double x[CORNERS_MAX], y[CORNERS_MAX], cx = 0, cy = 0, turn;
	int i, n = 4;

	if (a->flat == false || b->flat == false)
		return false;
	memcpy(x, a->x, sizeof(a->x));
	memcpy(y, a->y, sizeof(a->y));
	turn = area_of(b->x, b->y, 4) < 0 ? -1 : 1;
	for (i = 0; i < 4 && n > 0; i++)
		n = cut_corners(x, y, n, b->x[i], b->y[i], b->x[(i + 1) % 4],
				b->y[(i + 1) % 4], turn);
	if (n < 3 || fabs(area_of(x, y, n)) < 1e-3)
		return false;
	for (i = 0; i < n; i++) {
		cx += x[i] / n;
		cy += y[i] / n;
	}
	return nearness(a, cx, cy) < nearness(b, cx, cy) - 1e-6;
}

/** Get what is needed to compare a layer with others. */
static void read_plane(const html_content *c, int layer, struct plane *p)
{
	struct box *b = c->layers[layer].box;
	const double *s = b->transform->space;
	double x, y, w, left = -b->border[LEFT].width;
	double top = -b->border[TOP].width;
	int bx, by, i;

	p->layer = layer;
	box_coords(b, &bx, &by);
	memcpy(p->m, b->transform->m, sizeof(p->m));
	p->m[0] += bx * p->m[6];
	p->m[2] += bx * p->m[7];
	p->m[4] += bx * p->m[8];
	p->m[1] += by * p->m[6];
	p->m[3] += by * p->m[7];
	p->m[5] += by * p->m[8];
	w = p->m[6] == 0 && p->m[7] == 0 ? s[15] : 1;
	p->depth[0] = s[2] / w;
	p->depth[1] = s[6] / w;
	p->depth[2] = s[14] / w;
	p->flat = b->transform->hidden == false && html_matrix_invert(p->m,
			p->back);
	for (i = 0; i < 4; i++) {
		x = i == 0 || i == 3 ? left : b->padding[LEFT] + b->width +
				b->padding[RIGHT] + b->border[RIGHT].width;
		y = i < 2 ? top : b->padding[TOP] + b->height +
				b->padding[BOTTOM] + b->border[BOTTOM].width;
		w = p->m[6] * x + p->m[7] * y + p->m[8];
		if (w <= 1e-3)
			w = 1e-3;
		p->x[i] = (p->m[0] * x + p->m[2] * y + p->m[4]) / w;
		p->y[i] = (p->m[1] * x + p->m[3] * y + p->m[5]) / w;
	}
	if (p->flat && fabs(area_of(p->x, p->y, 4)) < 1e-3)
		p->flat = false;
}

/** Put the layers of a space in order, those far away first. */
static void sort_planes(struct plan *plan)
{
	struct plane *list = malloc(plan->count * sizeof(*list)), first;
	int i, j, k;

	for (i = 0; list != NULL && i < plan->count; i++)
		read_plane(plan->c, plan->list[i], &list[i]);
	for (i = 0; list != NULL && i < plan->count; i++) {
		for (j = i; j < plan->count; j++) {
			for (k = i; k < plan->count; k++)
				if (k != j && is_behind(&list[k], &list[j]))
					break;
			if (k == plan->count)
				break;
		}
		if (j < plan->count) {
			first = list[j];
			memmove(list + i + 1, list + i, (j - i) *
					sizeof(*list));
			list[i] = first;
		}
		plan->list[i] = list[i].layer;
	}
	free(list);
}

/** Add a layer and those in its space, in the order without depth. */
static void gather(struct plan *plan, int layer)
{
	const html_content *c = plan->c;
	int z = INT_MIN, next, i;
	bool own = false;

	while (true) {
		next = INT_MAX;
		for (i = layer + 1; i < c->layer_count; i++)
			if (plan->up[i] == layer && c->layers[i].z >= z)
				next = min(next, c->layers[i].z);
		if (own == false && next >= 0) {
			own = true;
			plan->list[plan->count++] = layer;
		}
		if (next == INT_MAX)
			return;
		for (i = layer + 1; i < c->layer_count; i++)
			if (plan->up[i] == layer && c->layers[i].z == next)
				gather(plan, i);
		z = next + 1;
	}
}

/** Find for each layer the one of the box before it in space. */
static void find_links(const html_content *c, int *up)
{
	struct box *p;
	int i, j;

	for (i = 0; i < c->layer_count; i++) {
		up[i] = -1;
		if (html_space_root(c->layers[i].box) == NULL)
			continue;
		p = html_space_parent(c->layers[i].box);
		for (j = i - 1; j > 0 && up[i] < 0; j--)
			if (c->layers[j].box == p)
				up[i] = j;
	}
}

/** Change the list of layers so that spaces are painted by depth. */
static void change_order(html_content *c)
{
	int count = c->layer_count, i, j, n = 0, root;
	struct html_layer *out = malloc(((count + 31) & ~31) * sizeof(*out));
	int *all = malloc(4 * count * sizeof(*all));
	int *place = all + count, *from = all + 2 * count;
	struct plan plan = { c, all, all + 3 * count, 0 };

	if (out == NULL || all == NULL)
		goto cleanup;
	find_links(c, plan.up);
	for (i = 0; i < count; i++)
		place[i] = -1;
	for (i = 0; i < count; i++) {
		if (place[i] >= 0)
			continue;
		plan.count = 0;
		gather(&plan, i);
		if (plan.count > 1 && plan.count <= COMPARED_MAX)
			sort_planes(&plan);
		for (j = 0; j < plan.count; j++) {
			place[plan.list[j]] = n;
			from[n++] = plan.list[j];
		}
	}
	for (i = 0; i < n; i++) {
		out[i] = c->layers[from[i]];
		for (root = from[i]; plan.up[root] >= 0; )
			root = plan.up[root];
		out[i].z = c->layers[root].z;
		out[i].parent = c->layers[root].parent;
		if (out[i].parent >= 0)
			out[i].parent = place[out[i].parent];
	}
	free(c->layers);
	c->layers = out;
	out = NULL;

cleanup:
	free(out);
	free(all);
}

/* exported function documented in html/space.h */
void html_space_update(html_content *c)
{
	int i;

	c->has_space = false;
	for (i = 1; i < c->layer_count; i++)
		find_matrix(c, c->layers[i].box);
	if (c->has_space)
		change_order(c);
}
