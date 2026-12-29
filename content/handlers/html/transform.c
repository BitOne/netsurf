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
 * CSS transforms of boxes: matrices.
 */

#include <math.h>
#include <string.h>

#include "utils/talloc.h"
#include "utils/utils.h"
#include "netsurf/types.h"
#include "css/value.h"
#include "html/box.h"
#include "html/box_inspect.h"
#include "html/redraw_group.h"
#include "html/layout_contain.h"
#include "html/space.h"
#include "html/states.h"
#include "html/transform.h"

/** What a transform depends on */
struct source {
	const css_computed_style *style;
	const css_unit_ctx *ctx;
	double width;
	double height;
};

/** Get the text of a value, or NULL for the initial value. */
static const char *text_of(lwc_string *s)
{
	return s == NULL ? NULL : lwc_string_data(s);
}

/* exported function documented in html/transform.h */
bool html_style_has_transform(const css_computed_style *style)
{
	return css_computed_transform(style) != NULL ||
			css_computed_translate(style) != NULL ||
			css_computed_scale(style) != NULL ||
			css_computed_rotate(style) != NULL;
}

/* exported function documented in html/transform.h */
bool html_box_is_span(const struct box *box)
{
	return box->type == BOX_INLINE && box->object == NULL &&
			(box->flags & (REPLACE_DIM | IFRAME)) == 0;
}

/** Whether a box can be painted as a group. */
static bool can_be_group(const struct box *box)
{
	if (box->style == NULL || box->parent == NULL)
		return false;
	switch (box->type) {
	case BOX_BLOCK:
	case BOX_INLINE_BLOCK:
	case BOX_TABLE:
	case BOX_TABLE_ROW_GROUP:
	case BOX_TABLE_ROW:
	case BOX_TABLE_CELL:
	case BOX_FLEX:
	case BOX_INLINE_FLEX:
		return true;
	case BOX_INLINE:
		return html_box_is_span(box) == false ||
				box->inline_end == NULL ||
				box->inline_end->parent == box->parent;
	default:
		return false;
	}
}

/* exported function documented in html/transform.h */
float html_box_opacity(const struct box *box)
{
	css_fixed opacity = INTTOFIX(1);

	if (box->style == NULL || css_computed_opacity(box->style, &opacity) !=
			CSS_OPACITY_SET || opacity >= INTTOFIX(1) ||
			can_be_group(box) == false)
		return 1;
	return opacity <= 0 ? 0 : FIXTOFLT(opacity);
}

/* exported function documented in html/transform.h */
bool html_box_has_transform(const struct box *box)
{
	return can_be_group(box) && ((html_style_has_transform(box->style) &&
			html_box_is_span(box) == false) ||
			html_group_has_filter(box) ||
			html_group_has_backdrop(box) ||
			css_will_change(box->style, " transform translate "
			"rotate scale perspective filter backdrop-filter "));
}

/* exported function documented in html/transform.h */
bool html_box_holds_all(const struct box *box)
{
	return can_be_group(box) && (html_box_has_transform(box) ||
			css_computed_perspective(box->style) != NULL ||
			css_computed_transform_style(box->style) != NULL ||
			layout_contain_is_root(box));
}

/* exported function documented in html/transform.h */
struct box *html_box_above(const struct box *box)
{
	return box->style != NULL && html_top_place(box->node) != 0 &&
			css_computed_position(box->style) ==
			CSS_POSITION_FIXED ? NULL : box->parent;
}

/* exported function documented in html/transform.h */
struct box *html_transform_above(const struct box *box)
{
	struct box *b;

	for (b = html_box_above(box); b != NULL; b = html_box_above(b))
		if (html_box_holds_all(b))
			return b;
	return NULL;
}

/* exported function documented in html/transform.h */
struct box *html_matrix_above(const struct box *box)
{
	struct box *b;

	b = html_space_root(box);
	for (b = html_box_above(b != NULL ? b : box); b != NULL;
			b = html_box_above(b))
		if ((b->flags & TRANSFORMED) != 0)
			return b;
	return NULL;
}

/* exported function documented in html/transform.h */
void html_matrix_identity(double m[16])
{
	int i;

	for (i = 0; i < 16; i++)
		m[i] = i % 5 == 0;
}

/* exported function documented in html/transform.h */
void html_matrix_multiply(double m[16], const double by[16])
{
	double out[16];
	int row, column, i;

	for (column = 0; column < 4; column++) {
		for (row = 0; row < 4; row++) {
			out[column * 4 + row] = 0;
			for (i = 0; i < 4; i++)
				out[column * 4 + row] += m[i * 4 + row] *
						by[column * 4 + i];
		}
	}
	memcpy(m, out, sizeof(out));
}

/** Add a move to a matrix. */
static void move(double m[16], double x, double y, double z)
{
	double by[16];

	html_matrix_identity(by);
	by[12] = x;
	by[13] = y;
	by[14] = z;
	html_matrix_multiply(m, by);
}

/** Add a change of size to a matrix. */
static void resize(double m[16], double x, double y, double z)
{
	double by[16];

	html_matrix_identity(by);
	by[0] = x;
	by[5] = y;
	by[10] = z;
	html_matrix_multiply(m, by);
}

/** Add a turn around an axis to a matrix. */
static void turn(double m[16], double x, double y, double z, double angle)
{
	double by[16], length = sqrt(x * x + y * y + z * z);
	double s = sin(angle), c = cos(angle), t;

	if (length == 0)
		return;
	if (fabs(s) < 1e-9) {
		s = 0;
		c = c > 0 ? 1 : -1;
	} else if (fabs(c) < 1e-9) {
		c = 0;
		s = s > 0 ? 1 : -1;
	}
	t = 1 - c;
	x /= length;
	y /= length;
	z /= length;
	html_matrix_identity(by);
	by[0] = t * x * x + c;
	by[1] = t * x * y + s * z;
	by[2] = t * x * z - s * y;
	by[4] = t * x * y - s * z;
	by[5] = t * y * y + c;
	by[6] = t * y * z + s * x;
	by[8] = t * x * z + s * y;
	by[9] = t * y * z - s * x;
	by[10] = t * z * z + c;
	html_matrix_multiply(m, by);
}

/** Add a skew to a matrix. */
static void skew(double m[16], double x, double y)
{
	double by[16];

	html_matrix_identity(by);
	by[4] = tan(x);
	by[1] = tan(y);
	html_matrix_multiply(m, by);
}

/** Read a number. Percentages are of the width, then of the height. */
static double read_next(const char **text, const struct source *from,
		int index, bool factor, double other)
{
	struct css_amount amount;
	double base = factor ? 1 : index == 0 ? from->width : from->height;

	if (css_amount_read(text, from->style, from->ctx, base, &amount) ==
			false)
		return other;
	css_value_take(text, ',');
	return amount.value;
}

/** Add one function of transform to a matrix. */
static bool add_function(double m[16], const char **text,
		const struct source *from)
{
	double by[16], v[4];
	int i;

	if (css_value_function(text, "matrix")) {
		html_matrix_identity(by);
		for (i = 0; i < 6; i++)
			by[i < 4 ? i / 2 * 4 + i % 2 : 8 + i] = read_next(text,
					from, 0, true, 0);
		html_matrix_multiply(m, by);
	} else if (css_value_function(text, "matrix3d")) {
		for (i = 0; i < 16; i++)
			by[i] = read_next(text, from, 0, true, 0);
		html_matrix_multiply(m, by);
	} else if (css_value_function(text, "translate") ||
			css_value_function(text, "translate3d")) {
		for (i = 0; i < 3; i++)
			v[i] = read_next(text, from, i, false, 0);
		move(m, v[0], v[1], v[2]);
	} else if (css_value_function(text, "translateX")) {
		move(m, read_next(text, from, 0, false, 0), 0, 0);
	} else if (css_value_function(text, "translateY")) {
		move(m, 0, read_next(text, from, 1, false, 0), 0);
	} else if (css_value_function(text, "translateZ")) {
		move(m, 0, 0, read_next(text, from, 1, false, 0));
	} else if (css_value_function(text, "scale")) {
		v[0] = read_next(text, from, 0, true, 1);
		v[1] = read_next(text, from, 0, true, v[0]);
		resize(m, v[0], v[1], 1);
	} else if (css_value_function(text, "scale3d")) {
		for (i = 0; i < 3; i++)
			v[i] = read_next(text, from, 0, true, 1);
		resize(m, v[0], v[1], v[2]);
	} else if (css_value_function(text, "scaleX")) {
		resize(m, read_next(text, from, 0, true, 1), 1, 1);
	} else if (css_value_function(text, "scaleY")) {
		resize(m, 1, read_next(text, from, 0, true, 1), 1);
	} else if (css_value_function(text, "scaleZ")) {
		resize(m, 1, 1, read_next(text, from, 0, true, 1));
	} else if (css_value_function(text, "rotate") ||
			css_value_function(text, "rotateZ")) {
		turn(m, 0, 0, 1, read_next(text, from, 0, true, 0));
	} else if (css_value_function(text, "rotateX")) {
		turn(m, 1, 0, 0, read_next(text, from, 0, true, 0));
	} else if (css_value_function(text, "rotateY")) {
		turn(m, 0, 1, 0, read_next(text, from, 0, true, 0));
	} else if (css_value_function(text, "rotate3d")) {
		for (i = 0; i < 4; i++)
			v[i] = read_next(text, from, 0, true, 0);
		turn(m, v[0], v[1], v[2], v[3]);
	} else if (css_value_function(text, "skew")) {
		v[0] = read_next(text, from, 0, true, 0);
		v[1] = read_next(text, from, 0, true, 0);
		skew(m, v[0], v[1]);
	} else if (css_value_function(text, "skewX")) {
		skew(m, read_next(text, from, 0, true, 0), 0);
	} else if (css_value_function(text, "skewY")) {
		skew(m, 0, read_next(text, from, 0, true, 0));
	} else if (css_value_function(text, "perspective")) {
		if (css_value_word(text, "none") == false) {
			html_matrix_identity(by);
			by[11] = -1 / fmax(read_next(text, from, 0, false, 1),
					1);
			html_matrix_multiply(m, by);
		}
	} else {
		return false;
	}
	return css_value_take(text, ')');
}

/** Read a point that has a side and a distance from it in both directions. */
static bool read_offsets(const struct source *from, const char *text,
		double origin[3])
{
	double v[2], size;
	const char *before;
	bool far;
	int i;

	for (i = 0; i < 2; i++) {
		far = css_value_word(&text, i == 0 ? "right" : "bottom");
		if (far == false && css_value_word(&text, i == 0 ? "left" :
				"top") == false)
			return false;
		before = text;
		v[i] = read_next(&text, from, i, false, 0);
		if (text == before || (i == 0 && *text == '\0'))
			return false;
		size = i == 0 ? from->width : from->height;
		v[i] = far ? size - v[i] : v[i];
	}
	origin[0] = v[0];
	origin[1] = v[1];
	return true;
}

/** Read a point in a box, the middle if there is no text. */
static void read_point(const struct source *from, const char *text,
		double origin[3])
{
	int i;

	origin[0] = from->width / 2;
	origin[1] = from->height / 2;
	origin[2] = 0;
	if (text != NULL && read_offsets(from, text, origin))
		return;
	for (i = 0; text != NULL && *text != '\0' && i < 3; i++) {
		if (css_value_word(&text, "left") ||
				css_value_word(&text, "top"))
			origin[i] = 0;
		else if (css_value_word(&text, "right"))
			origin[i] = from->width;
		else if (css_value_word(&text, "bottom"))
			origin[i] = from->height;
		else if (css_value_word(&text, "center") == false)
			origin[i] = read_next(&text, from, i, false,
					origin[i]);
	}
}

/** Read the point that a transform leaves where it is. */
static void read_origin(const struct source *from, double origin[3])
{
	read_point(from, text_of(css_computed_transform_origin(from->style)),
			origin);
}

/** Add the functions of the transform property to a matrix. */
static void add_functions(double m[16], const struct source *from)
{
	const char *text = text_of(css_computed_transform(from->style));

	while (text != NULL && *text != '\0')
		if (add_function(m, &text, from) == false)
			break;
}

/** Add the rotate property to a matrix. */
static void add_rotate(double m[16], const struct source *from)
{
	const char *text = text_of(css_computed_rotate(from->style));
	double v[4] = { 0, 0, 0, 0 };
	int count = 0;

	if (text == NULL)
		return;
	if (css_value_word(&text, "x"))
		v[0] = 1;
	else if (css_value_word(&text, "y"))
		v[1] = 1;
	else
		v[2] = 1;
	if (v[2] == 0) {
		v[3] = read_next(&text, from, 0, true, 0);
	} else {
		while (*text != '\0' && count < 4)
			v[count++] = read_next(&text, from, 0, true, 0);
		if (count == 1) {
			v[3] = v[0];
			v[0] = 0;
			v[2] = 1;
		}
	}
	turn(m, v[0], v[1], v[2], v[3]);
}

/** Add all properties that transform to a matrix. */
static void add_all(double m[16], const struct source *from)
{
	const char *text;
	double v[3];
	int i;

	text = text_of(css_computed_translate(from->style));
	if (text != NULL) {
		for (i = 0; i < 3; i++)
			v[i] = read_next(&text, from, i, false, 0);
		move(m, v[0], v[1], v[2]);
	}
	add_rotate(m, from);
	text = text_of(css_computed_scale(from->style));
	if (text != NULL) {
		v[0] = read_next(&text, from, 0, true, 1);
		v[1] = read_next(&text, from, 0, true, v[0]);
		v[2] = read_next(&text, from, 0, true, 1);
		resize(m, v[0], v[1], v[2]);
	}
	add_functions(m, from);
}

/** Find the whole transform of a style, from the corner of the border box. */
static void find_matrix(double m[16], const struct source *from)
{
	double origin[3];

	html_matrix_identity(m);
	read_origin(from, origin);
	move(m, origin[0], origin[1], origin[2]);
	add_all(m, from);
	move(m, -origin[0], -origin[1], -origin[2]);
}

/** Tell if the transform of a box is relative to its content box. */
static bool uses_content_box(const css_computed_style *style)
{
	lwc_string *value = css_computed_transform_box(style);

	return value != NULL && (strcmp(lwc_string_data(value),
			"content-box") == 0 || strcmp(lwc_string_data(value),
			"fill-box") == 0);
}

/* exported function documented in html/transform.h */
void html_transform_svg(const css_computed_style *style,
		const css_unit_ctx *ctx, double m[10], double origin[4])
{
	struct source from = { style, ctx, 0, 0 };
	double all[16], o[3];
	int i;

	for (i = 0; i < 3; i++) {
		from.width = i == 1;
		from.height = i == 2;
		html_matrix_identity(all);
		add_all(all, &from);
		if (i == 0) {
			m[0] = all[0];
			m[1] = all[1];
			m[2] = all[4];
			m[3] = all[5];
			m[4] = all[12];
			m[5] = all[13];
		} else {
			m[5 + i] = all[12] - m[4];
			m[7 + i] = all[13] - m[5];
		}
		read_origin(&from, o);
		if (i == 0) {
			origin[0] = o[0];
			origin[2] = o[1];
		} else {
			origin[i * 2 - 1] = o[i - 1] - origin[i * 2 - 2];
		}
	}
	if (css_computed_transform_origin(style) == NULL)
		memset(origin, 0, 4 * sizeof(*origin));
}

/** Whether a number is as good as another one. */
static bool near(double a, double b)
{
	return fabs(a - b) < 1e-5;
}

/** Get the size of the border box of a box. */
static void read_size(struct source *from, const struct box *box)
{
	from->width = box->border[LEFT].width + box->padding[LEFT] +
			box->width + box->padding[RIGHT] +
			box->border[RIGHT].width;
	from->height = box->border[TOP].width + box->padding[TOP] +
			box->height + box->padding[BOTTOM] +
			box->border[BOTTOM].width;
}

/* exported function documented in html/transform.h */
void html_transform_perspective(const struct box *box, const css_unit_ctx *ctx,
		double m[16])
{
	struct source from = { box->style, ctx, 0, 0 };
	const char *text = text_of(css_computed_perspective(box->style));
	double by[16], origin[3];

	html_matrix_identity(m);
	if (text == NULL || css_value_word(&text, "none"))
		return;
	read_size(&from, box);
	read_point(&from, text_of(css_computed_perspective_origin(
			box->style)), origin);
	origin[0] -= box->border[LEFT].width;
	origin[1] -= box->border[TOP].width;
	html_matrix_identity(by);
	by[11] = -1 / fmax(read_next(&text, &from, 0, false, 1), 1);
	move(m, origin[0], origin[1], 0);
	html_matrix_multiply(m, by);
	move(m, -origin[0], -origin[1], 0);
}

/** Tell if a matrix only moves points in the plane of a box. */
static bool only_moves(const double m[16])
{
	int i;

	for (i = 0; i < 12; i++)
		if (near(m[i], i % 5 == 0) == false)
			return false;
	return near(m[14], 0) && near(m[15], 1);
}

/* exported function documented in html/transform.h */
void html_transform_box(struct box *box, const css_unit_ctx *ctx)
{
	struct source from = { box->style, ctx, 0, 0 };
	struct box_transform *t = box->transform;
	double m[16], left = box->border[LEFT].width;
	double top = box->border[TOP].width;

	box->flags &= ~TRANSFORMED;
	if (can_be_group(box) == false || html_box_is_span(box) ||
			html_style_has_transform(box->style) == false) {
		if (t != NULL) {
			t->x = t->y = 0;
			html_matrix_identity(t->full);
		}
		return;
	}
	if (t == NULL)
		t = box->transform = talloc_zero(box, struct box_transform);
	if (t == NULL)
		return;
	if (uses_content_box(box->style)) {
		left = -box->padding[LEFT];
		top = -box->padding[TOP];
		from.width = box->width;
		from.height = box->height;
	} else {
		read_size(&from, box);
	}
	find_matrix(m, &from);
	html_matrix_identity(t->full);
	move(t->full, -left, -top, 0);
	html_matrix_multiply(t->full, m);
	move(t->full, left, top, 0);
	t->x = t->y = 0;
	if (only_moves(t->full)) {
		t->x = floor(t->full[12] + 0.5);
		t->y = floor(t->full[13] + 0.5);
		box->x += t->x;
		box->y += t->y;
		html_matrix_identity(t->full);
	} else {
		box->flags |= TRANSFORMED;
	}
}

/** Most corners of an area after a matrix */
#define CORNERS_MAX 32
/** Least distance from the viewer that is seen */
#define NEAREST 1e-4

/** Points of an area. */
struct corners {
	int count;
	double x[CORNERS_MAX];
	double y[CORNERS_MAX];
};

/** Move the corners of an area with a matrix, without what can not be seen. */
static void move_corners(struct corners *c, const double m[9])
{
	struct corners out = { 0, { 0 }, { 0 } };
	double x, y, w, px, py, pw, part;
	int i, j;

	for (i = 0; i < c->count && out.count < CORNERS_MAX - 1; i++) {
		j = (i + 1) % c->count;
		x = m[0] * c->x[i] + m[2] * c->y[i] + m[4];
		y = m[1] * c->x[i] + m[3] * c->y[i] + m[5];
		w = m[6] * c->x[i] + m[7] * c->y[i] + m[8];
		if (w >= NEAREST) {
			out.x[out.count] = x / w;
			out.y[out.count++] = y / w;
		}
		if (m[6] == 0 && m[7] == 0)
			continue;
		px = m[0] * c->x[j] + m[2] * c->y[j] + m[4];
		py = m[1] * c->x[j] + m[3] * c->y[j] + m[5];
		pw = m[6] * c->x[j] + m[7] * c->y[j] + m[8];
		if ((w >= NEAREST) == (pw >= NEAREST))
			continue;
		part = (NEAREST - w) / (pw - w);
		out.x[out.count] = (x + part * (px - x)) / NEAREST;
		out.y[out.count++] = (y + part * (py - y)) / NEAREST;
	}
	*c = out;
}

/** Make an area from its sides. */
static void set_corners(struct corners *c, const double side[4])
{
	int i;

	c->count = 4;
	for (i = 0; i < 4; i++) {
		c->x[i] = side[i == 0 || i == 3 ? 0 : 2];
		c->y[i] = side[i < 2 ? 1 : 3];
	}
}

/** Get the sides of an area. */
static void get_sides(const struct corners *c, double side[4])
{
	int i;

	side[0] = side[1] = c->count == 0 ? 0 : INFINITY;
	side[2] = side[3] = c->count == 0 ? 0 : -INFINITY;
	for (i = 0; i < c->count; i++) {
		side[0] = fmin(side[0], c->x[i]);
		side[1] = fmin(side[1], c->y[i]);
		side[2] = fmax(side[2], c->x[i]);
		side[3] = fmax(side[3], c->y[i]);
	}
}

/* exported function documented in html/transform.h */
void html_matrix_bounds(const double m[9], double side[4])
{
	struct corners c;

	set_corners(&c, side);
	move_corners(&c, m);
	get_sides(&c, side);
}

/* exported function documented in html/transform.h */
bool html_matrix_invert(const double m[9], double out[9])
{
	double d = m[0] * m[3] - m[1] * m[2];
	int i;

	if (m[6] == 0 && m[7] == 0 && m[8] == 1) {
		if (fabs(d) < 1e-9)
			return false;
		out[0] = m[3] / d;
		out[1] = -m[1] / d;
		out[2] = -m[2] / d;
		out[3] = m[0] / d;
		out[4] = -(out[0] * m[4] + out[2] * m[5]);
		out[5] = -(out[1] * m[4] + out[3] * m[5]);
		out[6] = out[7] = 0;
		out[8] = 1;
		return true;
	}
	out[0] = m[3] * m[8] - m[5] * m[7];
	out[2] = m[4] * m[7] - m[2] * m[8];
	out[4] = m[2] * m[5] - m[4] * m[3];
	out[1] = m[5] * m[6] - m[1] * m[8];
	out[3] = m[0] * m[8] - m[4] * m[6];
	out[5] = m[4] * m[1] - m[0] * m[5];
	out[6] = m[1] * m[7] - m[3] * m[6];
	out[7] = m[2] * m[6] - m[0] * m[7];
	out[8] = d;
	d = m[0] * out[0] + m[2] * out[1] + m[4] * out[6];
	if (fabs(d) < 1e-9)
		return false;
	for (i = 0; i < 9; i++)
		out[i] /= d;
	return true;
}

/* exported function documented in html/transform.h */
bool html_matrix_find(const double m[9], double *x, double *y)
{
	double back[9], px = *x, py = *y, w;

	if (html_matrix_invert(m, back) == false)
		return false;
	w = back[6] * px + back[7] * py + back[8];
	if (w <= 0)
		return false;
	*x = (back[0] * px + back[2] * py + back[4]) / w;
	*y = (back[1] * px + back[3] * py + back[5]) / w;
	return true;
}

/* exported function documented in html/transform.h */
void html_transform_bounds(const struct box *box, double side[4])
{
	const struct box *b;
	struct corners c;
	int x, y, i;

	set_corners(&c, side);
	for (b = box; b != NULL; b = b->parent) {
		if ((b->flags & TRANSFORMED) != 0) {
			box_coords((struct box *) b, &x, &y);
			for (i = 0; i < c.count; i++) {
				c.x[i] -= x;
				c.y[i] -= y;
			}
			move_corners(&c, b->transform->m);
			for (i = 0; i < c.count; i++) {
				c.x[i] += x;
				c.y[i] += y;
			}
		}
		if (html_space_root(b) != NULL)
			b = html_space_root(b);
	}
	get_sides(&c, side);
}

/* exported function documented in html/transform.h */
void html_transform_rect(const struct box *box, struct rect *r)
{
	double side[4] = { r->x0, r->y0, r->x1, r->y1 };

	if ((box->flags & TRANSFORMED) == 0 && html_matrix_above(box) == NULL)
		return;
	html_transform_bounds(box, side);
	r->x0 = floor(side[0]) - 1;
	r->y0 = floor(side[1]) - 1;
	r->x1 = ceil(side[2]) + 1;
	r->y1 = ceil(side[3]) + 1;
}

/** Write a number without noise in its last digits. */
static void dump_number(FILE *f, double v, const char *after)
{
	fprintf(f, "%.6g%s", fabs(v) < 1e-6 ? 0 : v, after);
}

/* exported function documented in html/transform.h */
void html_transform_dump(FILE *f, const css_computed_style *style,
		const css_unit_ctx *ctx, int width, int height)
{
	struct source from = { style, ctx, width, height };
	double m[16], origin[3];
	bool flat;
	int i;

	read_origin(&from, origin);
	fprintf(f, " transform-origin: ");
	for (i = 0; i < 2 || (i == 2 && origin[2] != 0); i++)
		dump_number(f, origin[i], "px ");
	read_point(&from, text_of(css_computed_perspective_origin(style)),
			origin);
	fprintf(f, " perspective-origin: ");
	for (i = 0; i < 2; i++)
		dump_number(f, origin[i], "px ");
	if (css_computed_transform(style) == NULL)
		return;
	html_matrix_identity(m);
	add_functions(m, &from);
	flat = near(m[2], 0) && near(m[3], 0) && near(m[6], 0) &&
			near(m[7], 0) && near(m[8], 0) && near(m[9], 0) &&
			near(m[10], 1) && near(m[11], 0) && near(m[14], 0) &&
			near(m[15], 1);
	fprintf(f, flat ? " transform: matrix(" : " transform: matrix3d(");
	for (i = 0; i < 16; i++)
		if (flat == false || i < 2 || i == 4 || i == 5 || i == 12 ||
				i == 13)
			dump_number(f, near(m[i], 0) ? 0 : m[i], i == (flat ? 13 : 15) ? ") " :
					", ");
}

/* exported function documented in html/transform.h */
bool html_box_is_group(const struct box *box)
{
	return html_box_opacity(box) < 1 || (can_be_group(box) &&
			html_group_has_effect(box));
}
