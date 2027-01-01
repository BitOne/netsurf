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
 * Effects on a box and all that is in it.
 *
 * The group is painted on the screen. What was below is kept before, and is
 * put back where the group is not seen. A filter or a blend mode needs the
 * group alone: it is painted once on black and once on white, and the
 * difference gives how opaque each pixel is.
 */

#include <math.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include <svgtiny.h>

#include "utils/errors.h"
#include "utils/utils.h"
#include "netsurf/bitmap.h"
#include "netsurf/plotters.h"
#include "content/handlers/css/utils.h"
#include "content/handlers/css/value.h"
#include "desktop/gui_internal.h"
#include "html/html.h"
#include "html/private.h"
#include "html/box.h"
#include "html/layout_internal.h"
#include "html/filter.h"
#include "html/filter_cache.h"
#include "html/picture.h"
#include "html/redraw_group.h"
#include "html/pixel_rows.h"
#include "html/redraw_layers.h"
#include "html/transform.h"

/** Properties that make a root for the filters of what is below */
#define WILL_BE_GROUP " opacity filter backdrop-filter clip-path mask " \
		"mask-image mix-blend-mode"

/** Lines that are looked at in each row of pixels */
#define STEPS 4

/** Shape made of straight lines */
struct shape {
	bool evenodd;
	int count, room;
	float *x, *y;
};

/** Free a shape. */
static void free_shape(struct shape *s)
{
	if (s != NULL) {
		free(s->x);
		free(s->y);
	}
	free(s);
}

/** Get the text of a property, NULL when it has its usual value. */
static const char *text_of(lwc_string *value)
{
	return value == NULL ? NULL : lwc_string_data(value);
}

/** Get the filters of a box, or NULL. */
static const char *filter_of(const struct box *box)
{
	return box->style == NULL ? NULL :
			text_of(css_computed_filter(box->style));
}

/* exported function documented in html/redraw_group.h */
bool html_group_has_effect(const struct box *box)
{
	return box->style != NULL && (filter_of(box) != NULL ||
			css_computed_backdrop_filter(box->style) != NULL ||
			css_computed_clip_path(box->style) != NULL ||
			css_computed_mask_image(box->style) != NULL ||
			css_computed_mix_blend_mode(box->style) != NULL ||
			css_computed_isolation(box->style) != NULL ||
			css_will_change(box->style, WILL_BE_GROUP " z-index "
			"isolation position view-transition-name "));
}

/* exported function documented in html/redraw_group.h */
bool html_group_has_backdrop(const struct box *box)
{
	return box->style != NULL &&
			css_computed_backdrop_filter(box->style) != NULL;
}

/* exported function documented in html/redraw_group.h */
bool html_group_has_filter(const struct box *box)
{
	return filter_of(box) != NULL;
}

/* exported function documented in html/redraw_group.h */
bool html_group_is_backdrop_root(const struct box *box)
{
	return box->style != NULL && (filter_of(box) != NULL ||
			css_computed_backdrop_filter(box->style) != NULL ||
			css_computed_clip_path(box->style) != NULL ||
			css_computed_mask_image(box->style) != NULL ||
			css_computed_mix_blend_mode(box->style) != NULL ||
			css_will_change(box->style, WILL_BE_GROUP " "));
}

/** Read a length or a percentage of something in pixels. */
static float length_of(const struct html_paint *p, const char **s, float whole)
{
	struct css_amount amount;

	if (css_amount_read(s, p->box->style, &p->c->unit_len_ctx,
			whole / p->scale, &amount) == false)
		return 0;
	return amount.value * p->scale;
}

/** Add a corner to a shape. */
static void add_point(struct shape *s, float x, float y)
{
	float *more;

	if (s->count == s->room) {
		more = realloc(s->x, (s->room * 2 + 64) * sizeof(float));
		if (more == NULL)
			return;
		s->x = more;
		more = realloc(s->y, (s->room * 2 + 64) * sizeof(float));
		if (more == NULL)
			return;
		s->y = more;
		s->room = s->room * 2 + 64;
	}
	s->x[s->count] = x;
	s->y[s->count++] = y;
}

/** Add a part of an ellipse to a shape, from and to are quarter turns. */
static void add_arc(struct shape *s, float x, float y, float rx, float ry,
		int from, int to)
{
	int i, steps = (to - from) *
			min(32, 4 + (int) sqrtf(max(rx, ry)));

	for (i = 0; i <= steps; i++) {
		float a = (from + (to - from) * (float) i / steps) *
				(float) M_PI / 2;

		add_point(s, x + rx * cosf(a), y + ry * sinf(a));
	}
}

static void reference_box(const struct html_paint *p, const char *t, float *x,
		float *y, float *w, float *h);

/** Read the radii of a rounded inset. */
static void read_radii(const struct html_paint *p, const char *t, float w,
		float h, float radius[4][2])
{
	const char *start = t;
	float k = 1, sum, whole[2], x, y;
	int axis, i;

	reference_box(p, t, &x, &y, &whole[0], &whole[1]);
	for (axis = 0; axis < 2; axis++) {
		int count = 0;

		if (axis == 1 && css_value_take(&t, '/') == false)
			t = start;
		while (count < 4 && *t != '\0' && *t != ')' && *t != '/')
			radius[count++][axis] = length_of(p, &t,
					whole[axis]);
		for (; count < 4; count++)
			radius[count][axis] = count == 0 ? 0 :
					radius[count == 3 ? 1 : 0][axis];
	}
	for (i = 0; i < 4; i++) {
		axis = i & 1;
		sum = radius[i][axis] + radius[(i + 1) & 3][axis];
		if (sum > 0)
			k = min(k, (axis == 0 ? w : h) / sum);
	}
	for (i = 0; i < 4; i++) {
		radius[i][0] *= k;
		radius[i][1] *= k;
	}
}

/** Read the radius of a circle or an ellipse. */
static float read_radius(const struct html_paint *p, const char **t,
		float whole, float a, float b, float c, float d)
{
	if (css_value_word(t, "closest-side"))
		return min(min(fabsf(a), fabsf(b)), min(fabsf(c), fabsf(d)));
	if (css_value_word(t, "farthest-side"))
		return max(max(fabsf(a), fabsf(b)), max(fabsf(c), fabsf(d)));
	return length_of(p, t, whole);
}

/**
 * Get the right margin of a box.
 *
 * Layout makes the margin of a block larger to fill the line, that does not
 * count here.
 */
static float right_margin(const struct html_paint *p)
{
	const struct box *b = p->box;
	css_fixed length = 0;
	css_unit unit = CSS_UNIT_PX;

	if (css_computed_margin_right(b->style, &length, &unit) ==
			CSS_MARGIN_SET && unit != CSS_UNIT_PCT)
		return FIXTOFLT(css_unit_len2device_px(b->style,
				&p->c->unit_len_ctx, length, unit)) * p->scale;
	return b->margin[RIGHT] == AUTO ? 0 : b->margin[RIGHT] * p->scale;
}

/** Get the box that a clip-path refers to. */
static void reference_box(const struct html_paint *p, const char *t, float *x,
		float *y, float *w, float *h)
{
	const struct box *b = p->box;
	bool content = strstr(t, "content-box") != NULL ||
			strstr(t, "fill-box") != NULL;
	bool padding = strstr(t, "padding-box") != NULL || content;
	bool margin = strstr(t, "margin-box") != NULL;
	float side[4];
	int i;

	for (i = 0; i < 4; i++) {
		side[i] = padding ? p->border[i] : 0;
		if (content)
			side[i] += p->padding[i];
		if (margin && i == RIGHT)
			side[i] -= right_margin(p);
		else if (margin && b->margin[i] != AUTO)
			side[i] -= b->margin[i] * p->scale;
	}
	*x = p->edge.x0 + side[LEFT];
	*y = p->edge.y0 + side[TOP];
	*w = max(0.f, p->edge.x1 - side[RIGHT] - *x);
	*h = max(0.f, p->edge.y1 - side[BOTTOM] - *y);
}

/**
 * Add the lines of a path to a shape.
 *
 * After each part the line goes back to the start of the first part. It goes
 * there and away from there along the same way, so this hides nothing.
 */
static void add_path(struct shape *s, const float *p, unsigned int n,
		float scale, float left, float top)
{
	float first[2] = { 0, 0 }, now[2] = { 0, 0 }, t, k;
	unsigned int i = 0;
	int step;

	while (i < n) {
		int kind = p[i++];

		if (kind == svgtiny_PATH_CLOSE) {
			add_point(s, first[0], first[1]);
			memcpy(now, first, sizeof(now));
			continue;
		}
		if (kind == svgtiny_PATH_BEZIER) {
			float far = hypotf(p[i] * scale + left - now[0],
					p[i + 1] * scale + top - now[1]) +
					hypotf(p[i + 2] - p[i], p[i + 3] -
					p[i + 1]) * scale + hypotf(p[i + 4] -
					p[i + 2], p[i + 5] - p[i + 3]) * scale;
			int lines = 2 + (int) min(60.f, sqrtf(far) * 1.5f);

			for (step = 1; step < lines; step++) {
				float v[2];
				int a;

				t = (float) step / lines;
				k = 1 - t;
				for (a = 0; a < 2; a++)
					v[a] = k * k * k * now[a] + (3 * k *
						k * t * p[i + a] + 3 * k * t *
						t * p[i + 2 + a] + t * t * t *
						p[i + 4 + a]) * scale + (1 - k
						* k * k) * (a == 0 ? left :
						top);
				add_point(s, v[0], v[1]);
			}
			i += 4;
		}
		now[0] = p[i] * scale + left;
		now[1] = p[i + 1] * scale + top;
		i += 2;
		if (kind == svgtiny_PATH_MOVE) {
			if (s->count > 0) {
				add_point(s, first[0], first[1]);
				add_point(s, s->x[0], s->y[0]);
			}
			memcpy(first, now, sizeof(first));
		}
		add_point(s, now[0], now[1]);
	}
	if (s->count > 0) {
		add_point(s, first[0], first[1]);
		add_point(s, s->x[0], s->y[0]);
	}
}

/** Read a clip-path that is a path into a shape on the screen. */
static void read_path(const struct html_paint *p, struct shape *s, float x,
		float y, float w, float h)
{
	float box[4] = { 0, 0, w / p->scale, h / p->scale };
	char *text = css_value_plain(css_computed_clip_path(p->box->style),
			p->box->style, &p->c->unit_len_ctx);
	unsigned int n;
	float *path;
	int even_odd;

	if (text == NULL)
		return;
	path = svgtiny_shape_path(text, box, &n, &even_odd);
	s->evenodd = even_odd;
	if (path != NULL)
		add_path(s, path, n, p->scale, x, y);
	free(path);
	free(text);
}

/** Read one of the boxes of a box with its round corners into a shape. */
static void read_box(const struct html_paint *p, struct shape *s, float x,
		float y, float w, float h)
{
	struct html_paint own = *p;
	float (*r)[2] = own.outer.radius;
	float left = x - p->edge.x0, top = y - p->edge.y0;
	float right = p->edge.x1 - x - w, bottom = p->edge.y1 - y - h;
	int i;

	html_paint_find_radii(&own);
	for (i = 0; i < 4; i++) {
		if (r[i][0] <= 0 || r[i][1] <= 0) {
			r[i][0] = r[i][1] = 0;
			continue;
		}
		r[i][0] = max(0.f, r[i][0] - (i == 0 || i == 3 ? left :
				right));
		r[i][1] = max(0.f, r[i][1] - (i < 2 ? top : bottom));
	}
	add_arc(s, x + r[0][0], y + r[0][1], r[0][0], r[0][1], 2, 3);
	add_arc(s, x + w - r[1][0], y + r[1][1], r[1][0], r[1][1], 3, 4);
	add_arc(s, x + w - r[2][0], y + h - r[2][1], r[2][0], r[2][1], 0, 1);
	add_arc(s, x + r[3][0], y + h - r[3][1], r[3][0], r[3][1], 1, 2);
}

/** Read a clip-path into a shape on the screen. */
static void read_shape(const struct html_paint *p, const char *t,
		struct shape *s)
{
	float x, y, w, h, v[4], cx, cy;
	int i;

	s->count = 0;
	s->evenodd = false;
	reference_box(p, t, &x, &y, &w, &h);
	if (css_value_function(&t, "inset")) {
		float r[4][2] = { { 0 } };

		for (i = 0; i < 4; i++)
			v[i] = length_of(p, &t, i & 1 ? w : h);
		x += v[3];
		y += v[0];
		w -= v[1] + v[3];
		h -= v[0] + v[2];
		if (w <= 0 || h <= 0)
			return;
		if (css_value_word(&t, "round"))
			read_radii(p, t, w, h, r);
		add_arc(s, x + r[0][0], y + r[0][1], r[0][0], r[0][1], 2, 3);
		add_arc(s, x + w - r[1][0], y + r[1][1], r[1][0], r[1][1], 3,
				4);
		add_arc(s, x + w - r[2][0], y + h - r[2][1], r[2][0], r[2][1],
				0, 1);
		add_arc(s, x + r[3][0], y + h - r[3][1], r[3][0], r[3][1], 1,
				2);
	} else if (css_value_function(&t, "circle") ||
			css_value_function(&t, "ellipse")) {
		const char *radii = t;
		bool circle = false;

		length_of(p, &t, 0);
		css_value_word(&t, "closest-side");
		css_value_word(&t, "farthest-side");
		circle = strncmp(radii - strlen("circle("), "circle(", 7) == 0;
		if (circle == false) {
			length_of(p, &t, 0);
			css_value_word(&t, "closest-side");
			css_value_word(&t, "farthest-side");
		}
		css_value_word(&t, "at");
		cx = length_of(p, &t, w);
		cy = length_of(p, &t, h);
		if (circle) {
			v[0] = v[1] = read_radius(p, &radii, sqrtf((w * w +
					h * h) / 2), cx, w - cx, cy, h - cy);
		} else {
			v[0] = read_radius(p, &radii, w, cx, w - cx, cx,
					w - cx);
			v[1] = read_radius(p, &radii, h, cy, h - cy, cy,
					h - cy);
		}
		if (v[0] > 0 && v[1] > 0)
			add_arc(s, x + cx, y + cy, v[0], v[1], 0, 4);
	} else if (css_value_function(&t, "polygon")) {
		s->evenodd = css_value_word(&t, "evenodd");
		css_value_word(&t, "nonzero");
		while (css_value_take(&t, ',')) {
			v[0] = length_of(p, &t, w);
			v[1] = length_of(p, &t, h);
			add_point(s, x + v[0], y + v[1]);
		}
	} else if (strncmp(t, "path(", 5) == 0 || strncmp(t, "shape(", 6) ==
			0) {
		read_path(p, s, x, y, w, h);
	} else {
		read_box(p, s, x, y, w, h);
	}
}

/** Move the corners of a shape with a matrix. */
static void map_shape(struct shape *s, const double *m)
{
	int i;

	for (i = 0; m != NULL && i < s->count; i++) {
		float x = s->x[i], y = s->y[i];
		double w = fmax(m[6] * x + m[7] * y + m[8], 1e-3);

		s->x[i] = (m[0] * x + m[2] * y + m[4]) / w;
		s->y[i] = (m[1] * x + m[3] * y + m[5]) / w;
	}
}

/** Read the border edge of a box with its round corners into a shape. */
static void read_edge(const struct html_paint *p, struct shape *s)
{
	const struct rect *e = &p->edge;

	s->count = 0;
	s->evenodd = false;
	read_box(p, s, e->x0, e->y0, e->x1 - e->x0, e->y1 - e->y0);
}

/** Add how much a part of a line covers the pixels of a row. */
static void add_span(float *row, int w, float x0, float x1)
{
	int i, last;

	x0 = max(x0, 0.f);
	x1 = min(x1, (float) w);
	if (x0 >= x1)
		return;
	i = x0;
	last = x1;
	if (i == last) {
		row[i] += (x1 - x0) / STEPS;
		return;
	}
	row[i] += (i + 1 - x0) / STEPS;
	for (i++; i < last; i++)
		row[i] += 1.f / STEPS;
	if (last < w)
		row[last] += (x1 - last) / STEPS;
}

/** Keep only the part of the cover that is inside a shape. */
static void cover_shape(const struct shape *s, const struct rect *area,
		float *cover)
{
	int w = area->x1 - area->x0, h = area->y1 - area->y0;
	float *row = malloc((w + s->count + 1) * sizeof(*row));
	float *cross = row + w;
	signed char *turn = malloc(s->count + 1);
	int y, step, i, j, x;

	for (y = 0; row != NULL && turn != NULL && y < h; y++, cover += w) {
		memset(row, 0, w * sizeof(*row));
		for (step = 0; step < STEPS; step++) {
			float at = area->y0 + y + (step + .5f) / STEPS;
			int count = 0, inside = 0;

			for (i = 0; i < s->count; i++) {
				int k = (i + 1) % s->count;
				float y0 = s->y[i], y1 = s->y[k], c;

				if ((y0 <= at) == (y1 <= at))
					continue;
				c = s->x[i] + (at - y0) / (y1 - y0) *
						(s->x[k] - s->x[i]) - area->x0;
				for (j = count++; j > 0 && cross[j - 1] > c;
						j--) {
					cross[j] = cross[j - 1];
					turn[j] = turn[j - 1];
				}
				cross[j] = c;
				turn[j] = y1 > y0 ? 1 : -1;
			}
			for (i = 0; i + 1 < count; i++) {
				inside = s->evenodd ? !inside :
						inside + turn[i];
				if (inside != 0)
					add_span(row, w, cross[i],
							cross[i + 1]);
			}
		}
		for (x = 0; x < w; x++)
			cover[x] *= min(row[x], 1.f);
	}
	free(turn);
	free(row);
}

/** Fill an area with a colour. */
static bool fill(const struct redraw_context *ctx, const struct rect *area,
		colour c)
{
	plot_style_t style = {
		.fill_type = PLOT_OP_TYPE_SOLID,
		.fill_colour = c
	};

	return ctx->plot->clip(ctx, area) == NSERROR_OK &&
			ctx->plot->rectangle(ctx, &style, area) == NSERROR_OK;
}

/** Get the pixels of a bitmap made by html_paint_keep(). */
static uint32_t *pixels(struct bitmap *b, int *stride)
{
	*stride = guit->bitmap->get_rowstride(b) / 4;
	return (uint32_t *) (void *) guit->bitmap->get_buffer(b);
}

/* exported function documented in html/redraw_group.h */
struct bitmap *html_group_keep(const struct redraw_context *ctx,
		const struct rect *area)
{
	struct bitmap *b = html_paint_keep(ctx, area);
	uint32_t *row;
	int y, stride;

	if (b == NULL)
		return NULL;
	row = pixels(b, &stride);
	for (y = area->y0; y < area->y1; y++, row += stride)
		pixel_row_opaque(row, area->x1 - area->x0);
	return b;
}

/** Get a table of the parts of 255. */
static const float *byte_parts(void)
{
	static float part[256];
	int i;

	if (part[255] == 0)
		for (i = 0; i < 256; i++)
			part[i] = i / 255.f;
	return part;
}

/** Paint something alone on black and on white. */
static bool paint_twice(const struct redraw_context *ctx,
		const struct rect *area, html_group_painter paint, void *pw,
		struct bitmap **black, struct bitmap **white)
{
	bool ok = fill(ctx, area, 0) && paint(pw, area);

	*black = ok ? html_paint_keep(ctx, area) : NULL;
	ok = *black != NULL && fill(ctx, area, 0xffffff) && paint(pw, area);
	*white = ok ? html_paint_keep(ctx, area) : NULL;
	if (*white == NULL && *black != NULL)
		guit->bitmap->destroy(*black);
	return *white != NULL;
}

/** Find what was painted from how it looks on black and on white. */
static bool find_dots(struct bitmap *black, struct bitmap *white,
		const struct rect *area, struct picture *out)
{
	const float *part = byte_parts();
	float red, green, blue, cover;
	int x, y, gap, sb, sw;
	uint32_t *b = pixels(black, &sb), *w = pixels(white, &sw);
	struct dot *d;

	out->w = area->x1 - area->x0;
	out->h = area->y1 - area->y0;
	out->dot = d = malloc(sizeof(*out->dot) * out->w * out->h);
	if (d == NULL)
		return false;
	for (y = 0; y < out->h; y++, b += sb, w += sw) {
		for (x = 0; x < out->w; x++, d++) {
			gap = (w[x] >> 8 & 255) - (int) (b[x] >> 8 & 255);
			cover = 1 - part[max(gap, 0)];
			red = part[b[x] & 255];
			green = part[b[x] >> 8 & 255];
			blue = part[b[x] >> 16 & 255];
			d->a = cover;
			d->r = min(red, cover);
			d->g = min(green, cover);
			d->b = min(blue, cover);
		}
	}
	return true;
}

/* exported function documented in html/redraw_group.h */
bool html_group_alone(const struct redraw_context *ctx,
		const struct rect *area, html_group_painter paint, void *pw,
		struct picture *out)
{
	struct bitmap *black, *white;
	bool ok;

	out->dot = NULL;
	if (paint_twice(ctx, area, paint, pw, &black, &white) == false)
		return false;
	ok = find_dots(black, white, area, out);
	guit->bitmap->destroy(black);
	guit->bitmap->destroy(white);
	return ok;
}

/* exported function documented in html/redraw_group.h */
bool html_group_read(const struct redraw_context *ctx, const struct rect *area,
		struct picture *out)
{
	struct bitmap *b = html_paint_keep(ctx, area);
	struct dot *d;
	const float *part = byte_parts();
	uint32_t *row;
	int x, y, stride;

	if (b == NULL)
		return false;
	out->w = area->x1 - area->x0;
	out->h = area->y1 - area->y0;
	out->dot = d = malloc(sizeof(*d) * out->w * out->h);
	row = pixels(b, &stride);
	for (y = 0; d != NULL && y < out->h; y++, row += stride) {
		for (x = 0; x < out->w; x++, d++) {
			d->r = part[row[x] & 255];
			d->g = part[row[x] >> 8 & 255];
			d->b = part[row[x] >> 16 & 255];
			d->a = 1;
		}
	}
	guit->bitmap->destroy(b);
	return out->dot != NULL;
}

/**
 * Apply filters to a picture.
 *
 * \param p        place of the box
 * \param s        filters
 * \param area     place of the picture on the screen
 * \param out      picture to change
 * \param mirrors  what is outside of the picture is a mirror of it
 */
static void apply_filters(const struct html_paint *p, const char *s,
		const struct rect *area, struct picture *out, bool mirrors)
{
	bool secret = false;

	while (*s != '\0') {
		const char *name = s;
		css_color colour = 0;
		float dx, dy, v;

		if (strncmp(s, "url(", 4) == 0) {
			html_filter_apply(p, s, area, &secret, out);
			s = html_filter_skip(s);
			continue;
		}
		s += strcspn(s, "(");
		if (*s == '(')
			s++;
		if (strncmp(name, "drop", 4) == 0) {
			if (*s == '#')
				colour = strtoul(s + 1, NULL, 16);
			else
				css_computed_color(p->box->style, &colour);
			secret |= *s != '#';
			s += strcspn(s, " ");
			s += strspn(s, " ");
			dx = length_of(p, &s, 0);
			dy = length_of(p, &s, 0);
			v = max(length_of(p, &s, 0), 0.f);
			picture_shadow(out, picture_colour(colour), dx, dy, v,
					v);
		} else if (strncmp(name, "blur", 4) == 0) {
			v = css_filter_amount(name, &s, p->box->style,
					&p->c->unit_len_ctx) * p->scale;
			picture_blur(out, v, v, mirrors ? PICTURE_MIRROR :
					PICTURE_CLEAR);
		} else {
			picture_function(out, name, css_filter_amount(name, &s,
					p->box->style, &p->c->unit_len_ctx));
		}
		s += strcspn(s, ")");
		if (*s == ')')
			s++;
		s += strspn(s, " ");
	}
}

/**
 * Paint a group alone with its filters.
 *
 * \param own  gets pixels that the caller frees, or NULL
 * \return the result, or NULL
 */
static const struct picture *paint_filtered(const struct html_paint *p,
		const char *filter, const struct rect *area,
		html_group_painter paint, void *pw, struct picture *own)
{
	struct filter_source s = { p->c, filter, p->scale,
			area->x1 - area->x0, area->y1 - area->y0, NULL, NULL };
	bool keeps = filter_cache_allows(filter);
	const struct picture *out;

	if (paint_twice(p->ctx, area, paint, pw, &s.black, &s.white) == false)
		return NULL;
	out = keeps ? filter_cache_find(&s) : NULL;
	if (out == NULL && find_dots(s.black, s.white, area, own)) {
		apply_filters(p, filter, area, own, false);
		out = keeps ? filter_cache_add(&s, own) : NULL;
		if (out != NULL) {
			own->dot = NULL;
			return out;
		}
		out = own;
	}
	guit->bitmap->destroy(s.black);
	guit->bitmap->destroy(s.white);
	return out;
}

/* exported function documented in html/redraw_group.h */
int html_group_reach(const struct html_paint *p)
{
	const char *s = filter_of(p->box);
	float reach = 0;

	while (s != NULL && *s != '\0') {
		const char *name = s;

		if (strncmp(s, "url(", 4) == 0) {
			reach += html_filter_reach(p, s);
			s = html_filter_skip(s);
			continue;
		}
		s += strcspn(s, "(");
		if (*s == '(')
			s++;
		if (strncmp(name, "blur", 4) == 0) {
			reach += 3 * length_of(p, &s, 0);
		} else if (strncmp(name, "drop", 4) == 0) {
			float dx, dy;

			s += strcspn(s, " ");
			s += strspn(s, " ");
			dx = fabsf(length_of(p, &s, 0));
			dy = fabsf(length_of(p, &s, 0));
			reach += max(dx, dy) + 3 * length_of(p, &s, 0);
		}
		s += strcspn(s, ")");
		if (*s == ')')
			s++;
		s += strspn(s, " ");
	}
	return ceilf(min(reach, 1000));
}

/**
 * Blend a pixel with that of a context that is painted alone.
 *
 * \param d     pixel of the group
 * \param k     how much of it is seen
 * \param e     pixel of the context
 * \param mode  blend mode
 * \param b     colour on the screen, gets the result
 */
static void blend_apart(const struct dot *d, float k, const struct dot *e,
		const char *mode, float b[3])
{
	bool plus = strcmp(mode, "plus-lighter") == 0;
	float a = d->a * k, s[3] = { d->r, d->g, d->b };
	float c[3] = { e->r, e->g, e->b }, all = min(1.f, a + e->a);
	int i;

	for (i = 0; plus && i < 3; i++)
		b[i] = (e->a >= 1 ? 0 : (b[i] - c[i]) * (1 - all) /
				(1 - e->a)) + min(1.f, c[i] + s[i] * k);
	if (plus)
		return;
	for (i = 0; i < 3; i++) {
		s[i] /= d->a;
		if (e->a > 0)
			c[i] /= e->a;
	}
	picture_blend(mode, c, s);
	for (i = 0; i < 3; i++)
		b[i] = b[i] * (1 - a) + a * e->a * s[i] + k * (1 - e->a) *
				(i == 0 ? d->r : i == 1 ? d->g : d->b);
}

/** Put a picture over what was kept, without a blend mode. */
static void put_plain(const struct html_group *g, const struct picture *p,
		const float *cover, uint32_t *row, int stride)
{
	const dot_vector half = { .5f, .5f, .5f, .5f };
	int x, y;

	for (y = g->seen.y0 - g->area.y0; y < g->seen.y1 - g->area.y0; y++) {
		for (x = g->seen.x0 - g->area.x0; x < g->seen.x1 -
				g->area.x0; x++) {
			const struct dot *d = &p->dot[y * p->w + x];
			float k = cover == NULL ? 1 : cover[y * p->w + x];
			uint32_t *to = &row[y * stride + x], out = 0xff000000;
			float a = 1 - d->a * k;
			dot_vector v;
			int i;

			if (a >= 1)
				continue;
			v = (dot_vector) { *to & 255, *to >> 8 & 255,
					*to >> 16 & 255, 0 } * a +
					dot_load(d) * (k * 255) + half;
			for (i = 0; i < 3; i++)
				out |= (uint32_t) min(max((int) v[i], 0), 255)
						<< (8 * i);
			*to = out;
		}
	}
}

/** Put a picture over what was kept. */
static void put_over(const struct html_group *g, const struct picture *p,
		const float *cover, const char *mode, uint32_t *row,
		int stride)
{
	bool plus = mode != NULL && strcmp(mode, "plus-lighter") == 0;
	int x, y, i;

	if (mode == NULL) {
		put_plain(g, p, cover, row, stride);
		return;
	}
	for (y = g->seen.y0 - g->area.y0; y < g->seen.y1 - g->area.y0; y++) {
		for (x = g->seen.x0 - g->area.x0; x < g->seen.x1 -
				g->area.x0; x++) {
			const struct dot *d = &p->dot[y * p->w + x];
			float k = cover == NULL ? 1 : cover[y * p->w + x];
			float a = d->a * k, b[3], s[3] = { d->r, d->g, d->b };
			uint32_t *to = &row[y * stride + x], out = 0xff000000;

			if (a <= 0)
				continue;
			for (i = 0; i < 3; i++)
				b[i] = (*to >> (8 * i) & 255) / 255.f;
			if (mode != NULL && g->behind != NULL) {
				blend_apart(d, k, &g->behind->dot[y * p->w +
						x], mode, b);
				for (i = 0; i < 3; i++)
					out |= (uint32_t) (min(max(b[i], 0.f),
							1.f) * 255 + .5f) <<
							(8 * i);
				*to = out;
				continue;
			}
			if (mode != NULL && plus == false) {
				for (i = 0; i < 3; i++)
					s[i] /= d->a;
				picture_blend(mode, b, s);
				for (i = 0; i < 3; i++)
					s[i] *= d->a;
			}
			for (i = 0; i < 3; i++) {
				float v = b[i] * (plus ? 1 : 1 - a) + s[i] * k;

				out |= (uint32_t) (min(max(v, 0.f), 1.f) *
						255 + .5f) << (8 * i);
			}
			*to = out;
		}
	}
}

/** Put back what was kept where a group is not seen. */
static void put_back(const float *cover, int w, int h, uint32_t *row,
		int stride)
{
	int x, y;

	for (y = 0; y < h; y++, row += stride)
		for (x = 0; x < w; x++, cover++)
			row[x] = (row[x] & 0xffffff) | (uint32_t) ((1 -
					min(*cover, 1.f)) * 255 + .5f) << 24;
}

/**
 * Mix a group with what was there before it, with exact numbers.
 *
 * \param cover   how much of each pixel of the group is seen
 * \param row     pixels from before the group, get the result
 * \param stride  pixels from one row to the next
 * \param from    pixels with the group
 * \param size    pixels from one row of those to the next
 */
static void mix_back(const float *cover, int w, int h, uint32_t *row,
		int stride, const uint32_t *from, int size)
{
	int x, y, i, k = 0, a, b;
	float last = 0;
	uint32_t out;

	for (y = 0; y < h; y++, row += stride, from += size) {
		for (x = 0; x < w; x++, cover++) {
			if (row[x] == from[x])
				continue;
			if (*cover != last) {
				last = *cover;
				k = min(last, 1.f) * 65536 + .5f;
			}
			if (k == 65536)
				row[x] = from[x] | 0xff000000;
			if (k <= 0 || k == 65536)
				continue;
			out = 0xff000000;
			for (i = 0; i < 24; i += 8) {
				a = from[x] >> i & 255;
				b = row[x] >> i & 255;
				out |= (uint32_t) (b + (((a - b) * k + 32768)
						>> 16)) << i;
			}
			row[x] = out;
		}
	}
}

/** Draw what was kept with the changed picture of what is below a box. */
static bool put_below(const struct html_group *g, struct bitmap *before)
{
	struct bitmap *b;
	uint32_t *from, *to;
	int y, sf, st;

	if (html_paint_restore(g->place->ctx, before, &g->area, true) == false)
		return false;
	b = html_group_keep(g->place->ctx, &g->area);
	if (b == NULL)
		return false;
	from = pixels(before, &sf);
	to = pixels(b, &st);
	for (y = 0; y < g->area.y1 - g->area.y0; y++)
		memcpy(to + y * st, from + y * sf, (g->area.x1 - g->area.x0) *
				sizeof(*to));
	put_over(g, g->below, NULL, NULL, to, st);
	return html_paint_restore(g->place->ctx, b, &g->area, false);
}

/** Paint the mask of a box. */
static bool paint_mask(void *pw, const struct rect *area)
{
	return html_paint_mask(pw, area);
}

/** Paint the mask of a box through a matrix. */
static bool paint_mapped_mask(const struct redraw_context *ctx,
		const struct rect *clip, void *pw)
{
	struct html_paint own = *(struct html_paint *) pw;

	own.ctx = ctx;
	return html_paint_mask(&own, clip);
}

/** Paint the mask of a group that has a matrix. */
static bool paint_turned_mask(void *pw, const struct rect *area)
{
	const struct html_group *g = pw;
	struct html_paint own = *g->place;

	return html_paint_matrix(g->place->ctx, g->matrix, area,
			&g->place->edge, paint_mapped_mask, &own);
}

/** Paint what the clip path of a box lets through. */
static bool paint_clip(void *pw, const struct rect *area)
{
	const struct html_paint *p = pw;

	return html_reference_draw(p, text_of(css_computed_clip_path(
			p->box->style)), "clip-path", area);
}

/** Paint the clip path of a box through a matrix. */
static bool paint_mapped_clip(const struct redraw_context *ctx,
		const struct rect *clip, void *pw)
{
	struct html_paint own = *(struct html_paint *) pw;

	own.ctx = ctx;
	return paint_clip(&own, clip);
}

/** Paint the clip path of a group that has a matrix. */
static bool paint_turned_clip(void *pw, const struct rect *area)
{
	const struct html_group *g = pw;
	struct html_paint own = *g->place;

	return html_paint_matrix(g->place->ctx, g->matrix, area,
			&g->place->edge, paint_mapped_clip, &own);
}

/** Hide parts of a group with a clip path that is an element. */
static void cover_reference(const struct html_group *g, const char *clip,
		float *cover)
{
	struct html_paint own = *g->place;
	struct picture picture;
	int i;

	if (html_reference_found(g->place, clip) == false ||
			html_group_alone(own.ctx, &g->area, g->matrix == NULL ?
			paint_clip : paint_turned_clip, g->matrix == NULL ?
			(void *) &own : (void *) g, &picture) == false)
		return;
	for (i = 0; i < picture.w * picture.h; i++)
		cover[i] *= picture.dot[i].a;
	free(picture.dot);
}

/** Find a word of a list that starts again when it ends. */
static const char *word_at(lwc_string *list, int i, const char *usual)
{
	const char *start, *s;

	if (list == NULL)
		return usual;
	for (s = start = lwc_string_data(list); i > 0; i--) {
		s = strchr(s, ',');
		s = s == NULL ? start : s + 1 + strspn(s + 1, " ");
	}
	return s;
}

/** Put a layer of a mask over the layers below it. */
static void add_mask_layer(float *cover, const struct picture *layer,
		const char *operation, bool light)
{
	int i, count = layer->w * layer->h;

	for (i = 0; i < count; i++) {
		const struct dot *d = &layer->dot[i];
		float b = cover[i], s = light ? .2125f * d->r + .7154f * d->g +
				.0721f * d->b : d->a;

		switch (operation[0]) {
		case 's':
			cover[i] = s * (1 - b);
			break;
		case 'i':
			cover[i] = s * b;
			break;
		case 'e':
			cover[i] = s * (1 - b) + b * (1 - s);
			break;
		default:
			cover[i] = s + b * (1 - s);
			break;
		}
	}
}

/** Hide parts of a group with its mask. */
static void cover_mask(const struct html_group *g, float *cover)
{
	const css_computed_style *style = g->place->box->style;
	lwc_string *modes = css_computed_mask_mode(style);
	lwc_string *operations = css_computed_mask_composite(style);
	struct html_paint own = *g->place;
	struct html_group turned = *g;
	bool simple = modes == NULL && operations == NULL;
	int i, k, layers = 1, w = g->area.x1 - g->area.x0;
	int count = w * (g->area.y1 - g->area.y0);
	struct picture picture;
	float *mask = simple ? NULL : calloc(count, sizeof(*mask));

	turned.place = &own;
	if (mask != NULL)
		layers = html_paint_mask_count(&own);
	for (i = layers; i > 0; i--) {
		own.layer = mask == NULL ? 0 : i;
		own.mask_mode = word_at(modes, i - 1, NULL);
		if (html_group_alone(own.ctx, &g->area, g->matrix == NULL ?
				paint_mask : paint_turned_mask,
				g->matrix == NULL ? (void *) &own :
				(void *) &turned, &picture) == false)
			break;
		if (mask == NULL) {
			for (k = 0; k < count; k++)
				cover[k] *= picture.dot[k].a;
		} else {
			add_mask_layer(mask, &picture, i == layers ? "add" :
					word_at(operations, i - 1, "add"),
					own.mask_mode != NULL &&
					own.mask_mode[0] == 'l' &&
					html_paint_mask_is_element(&own, i) ==
					false);
		}
		free(picture.dot);
	}
	for (k = 0; k < count && mask != NULL; k++)
		cover[k] *= mask[k];
	free(mask);
}

/** Find how much of each pixel of a group is seen. */
static float *find_cover(const struct html_group *g)
{
	const struct html_paint *p = g->place;
	const char *clip = text_of(css_computed_clip_path(p->box->style));
	bool mask = css_computed_mask_image(p->box->style) != NULL &&
			html_paint_has_mask(p);
	int i, count = (g->area.x1 - g->area.x0) * (g->area.y1 - g->area.y0);
	struct shape *shape;
	float *cover;

	if (clip == NULL && mask == false && g->opacity >= 1)
		return NULL;
	cover = malloc(count * sizeof(*cover));
	for (i = 0; cover != NULL && i < count; i++)
		cover[i] = g->opacity;
	if (cover != NULL && clip != NULL && strncmp(clip, "url(", 4) == 0) {
		cover_reference(g, clip, cover);
	} else if (cover != NULL && clip != NULL) {
		shape = calloc(1, sizeof(*shape));
		if (shape != NULL) {
			read_shape(p, clip, shape);
			map_shape(shape, g->matrix);
			cover_shape(shape, &g->area, cover);
		}
		free_shape(shape);
	}
	if (cover != NULL && mask)
		cover_mask(g, cover);
	return cover;
}

/* exported function documented in html/redraw_group.h */
void html_group_filter_backdrop(const struct html_group *g,
		const struct rect *edge, struct picture *below)
{
	const char *filter = text_of(css_computed_backdrop_filter(
			g->place->box->style));
	struct picture out = { g->area.x1 - g->area.x0,
			g->area.y1 - g->area.y0, NULL };
	struct shape *shape = calloc(1, sizeof(*shape));
	float *cover = malloc(sizeof(*cover) * out.w * out.h);
	struct html_paint own = *g->place;
	int x, y, i;

	if (g->matrix != NULL)
		own.scale *= sqrt(fabs(g->matrix[0] * g->matrix[3] -
				g->matrix[1] * g->matrix[2]));
	out.dot = calloc((size_t) out.w * out.h, sizeof(*out.dot));
	if (shape != NULL && cover != NULL && out.dot != NULL) {
		apply_filters(&own, filter, edge, below, true);
		for (i = 0; i < out.w * out.h; i++)
			cover[i] = 1;
		read_edge(g->place, shape);
		map_shape(shape, g->matrix);
		cover_shape(shape, &g->area, cover);
		for (y = max(edge->y0, g->area.y0); y < min(edge->y1,
				g->area.y1); y++) {
			for (x = max(edge->x0, g->area.x0); x < min(edge->x1,
					g->area.x1); x++) {
				struct dot d = below->dot[(y - edge->y0) *
						below->w + x - edge->x0];
				float k;

				i = (y - g->area.y0) * out.w + x - g->area.x0;
				k = cover[i];
				out.dot[i] = (struct dot) { d.r * k, d.g * k,
						d.b * k, d.a * k };
			}
		}
	}
	free_shape(shape);
	free(cover);
	free(below->dot);
	*below = out;
}

/* exported function documented in html/redraw_group.h */
bool html_group_paint_backdrop(const struct html_group *g,
		const struct rect *edge, struct picture *below)
{
	const css_computed_style *style = g->place->box->style;
	struct html_group part = *g;
	struct bitmap *before;
	uint32_t *row;
	int stride;

	if (filter_of(g->place->box) != NULL || g->opacity < 1 ||
			css_computed_clip_path(style) != NULL ||
			css_computed_mask_image(style) != NULL ||
			text_of(css_computed_mix_blend_mode(style)) != NULL)
		return false;
	part.area.x0 = max(g->area.x0, edge->x0);
	part.area.y0 = max(g->area.y0, edge->y0);
	part.area.x1 = min(g->area.x1, edge->x1);
	part.area.y1 = min(g->area.y1, edge->y1);
	part.seen = part.area;
	if (part.area.x0 >= part.area.x1 || part.area.y0 >= part.area.y1)
		return true;
	before = html_group_keep(g->place->ctx, &part.area);
	if (before == NULL)
		return false;
	html_group_filter_backdrop(&part, edge, below);
	if (below->dot != NULL) {
		row = pixels(before, &stride);
		put_over(&part, below, NULL, NULL, row, stride);
	}
	html_paint_restore(g->place->ctx, before, &part.area, false);
	return true;
}

/** Whether a box has only a colour and no content, border or shadow. */
static bool is_plain(const struct html_paint *p)
{
	const struct box *b = p->box;

	return b->type == BOX_BLOCK && css_computed_visibility(b->style) ==
			CSS_VISIBILITY_VISIBLE && b->children == NULL && b->text ==
			NULL && b->object == NULL && b->background == NULL &&
			b->gadget == NULL && b->iframe == NULL &&
			b->list_marker == NULL && b->control == 0 &&
			b->scroll_x == NULL && b->scroll_y == NULL &&
			b->reach == 0 && (b->flags & (REPLACE_DIM |
			IS_REPLACED)) == 0 && p->border[0] == 0 &&
			p->border[1] == 0 && p->border[2] == 0 &&
			p->border[3] == 0 && html_paint_has_layers(b) ==
			false && html_paint_has_shape(b) == false;
}

/** Paint a box that has only a colour with its opacity. */
static bool paint_plain(const struct html_group *g, html_group_painter paint,
		void *pw)
{
	const struct html_paint *p = g->place;
	struct rect r = { max(p->edge.x0, g->area.x0), max(p->edge.y0,
			g->area.y0), min(p->edge.x1, g->area.x1),
			min(p->edge.y1, g->area.y1) };
	uint32_t mix[3][256], *row;
	struct bitmap *below;
	css_color colour;
	float alpha;
	int x, y, i, k, stride;

	css_computed_background_color(p->box->style, &colour);
	alpha = (colour >> 24) * g->opacity / 255;
	if (alpha <= 0 || r.x0 >= r.x1 || r.y0 >= r.y1)
		return true;
	below = html_group_keep(p->ctx, &r);
	if (below == NULL)
		return paint(pw, &g->area);
	for (k = 0; k < 3; k++)
		for (i = 0; i < 256; i++)
			mix[k][i] = (uint32_t) (i * (1 - alpha) + (colour >>
					(16 - 8 * k) & 255) * alpha + .5f) <<
					(8 * k);
	row = pixels(below, &stride);
	for (y = r.y0; y < r.y1; y++, row += stride)
		for (x = 0; x < r.x1 - r.x0; x++)
			row[x] = 0xff000000 | mix[0][row[x] & 255] |
					mix[1][row[x] >> 8 & 255] |
					mix[2][row[x] >> 16 & 255];
	return html_paint_restore(p->ctx, below, &r, false);
}

/** Paint a group that has nothing but an opacity. */
static bool paint_light(const struct html_group *g, html_group_painter paint,
		void *pw)
{
	const struct html_paint *p = g->place;
	const struct rect *area = &g->area;
	struct bitmap *before, *after;
	uint32_t *row, *from;
	int y, stride, size;
	int part = max(0.f, min(g->opacity * 32768 + .5f, 32767.f));
	bool ok;

	before = html_group_keep(p->ctx, area);
	if (before == NULL)
		return paint(pw, area);
	ok = paint(pw, area);
	after = html_paint_keep(p->ctx, area);
	if (after != NULL) {
		row = pixels(before, &stride);
		from = pixels(after, &size);
		for (y = area->y0; y < area->y1; y++, row += stride, from +=
				size)
			pixel_row_mix(row, from, area->x1 - area->x0, part);
		guit->bitmap->destroy(after);
	}
	return html_paint_restore(p->ctx, before, area, false) && ok;
}

/* exported function documented in html/redraw_group.h */
bool html_group_paint(const struct html_group *g, html_group_painter paint,
		void *pw)
{
	const struct html_paint *p = g->place;
	const struct rect *area = &g->area;
	const css_computed_style *style = p->box->style;
	const char *filter = g->filters ? filter_of(p->box) : NULL;
	const char *mode = g->others ? text_of(css_computed_mix_blend_mode(
			style)) : NULL;
	struct bitmap *before, *after;
	struct picture picture = { 0, 0, NULL };
	const struct picture *shown = NULL;
	float *cover;
	uint32_t *row, *from;
	int stride, size;
	bool ok = true, plain;

	if (filter == NULL && (g->others == false || (mode == NULL &&
			g->opacity >= 1 && g->below == NULL &&
			css_computed_clip_path(style) == NULL &&
			css_computed_mask_image(style) == NULL)))
		return paint(pw, area);
	if (filter == NULL && mode == NULL && g->below == NULL &&
			g->matrix == NULL && css_computed_clip_path(style) ==
			NULL && css_computed_mask_image(style) == NULL &&
			is_plain(p))
		return paint_plain(g, paint, pw);
	if (filter == NULL && mode == NULL && g->below == NULL && g->others &&
			css_computed_clip_path(style) == NULL &&
			css_computed_mask_image(style) == NULL)
		return paint_light(g, paint, pw);
	before = html_group_keep(p->ctx, area);
	if (before == NULL)
		return paint(pw, area);
	row = pixels(before, &stride);
	cover = g->others ? find_cover(g) : NULL;
	plain = g->below == NULL || mode != NULL;
	if (filter != NULL && plain)
		shown = paint_filtered(p, filter, area, paint, pw, &picture);
	else if ((filter != NULL || mode != NULL) && html_group_alone(p->ctx,
			area, paint, pw, &picture))
		shown = &picture;
	if (shown != NULL) {
		if (plain == false)
			picture_put_above(&picture, g->below);
		if (filter != NULL && plain == false)
			apply_filters(p, filter, area, &picture, false);
		if (g->below != NULL && mode != NULL)
			put_over(g, g->below, cover, NULL, row, stride);
		put_over(g, shown, cover, mode, row, stride);
		free(picture.dot);
		free(cover);
		return html_paint_restore(p->ctx, before, area, false);
	}
	if (g->below != NULL && cover != NULL) {
		ok = put_below(g, before);
	} else if (g->below != NULL) {
		put_over(g, g->below, NULL, NULL, row, stride);
		ok = html_paint_restore(p->ctx, before, area, true);
	} else if (css_computed_mask_image(style) != NULL || filter != NULL ||
			mode != NULL || css_computed_clip_path(style) !=
			NULL) {
		ok = html_paint_restore(p->ctx, before, area, true);
	}
	ok = paint(pw, area) && ok;
	if (cover == NULL) {
		guit->bitmap->destroy(before);
		return ok;
	}
	after = html_paint_keep(p->ctx, area);
	if (after == NULL) {
		put_back(cover, area->x1 - area->x0, area->y1 - area->y0, row,
				stride);
	} else {
		from = pixels(after, &size);
		mix_back(cover, area->x1 - area->x0, area->y1 - area->y0, row,
				stride, from, size);
		guit->bitmap->destroy(after);
	}
	free(cover);
	return html_paint_restore(p->ctx, before, area, false) && ok;
}

/* exported function documented in html/redraw_group.h */
bool html_group_in_text(const struct redraw_context *ctx,
		const struct rect *area, html_group_painter paint,
		html_group_painter text, void *pw)
{
	struct bitmap *before = html_group_keep(ctx, area), *back = NULL;
	struct bitmap *mask = NULL;
	uint32_t *b, *m, *c;
	int sb, sm, sc, x, y;
	bool ok;

	if (before == NULL)
		return true;
	ok = paint(pw, area);
	if (ok)
		back = html_paint_keep(ctx, area);
	ok = back != NULL && fill(ctx, area, 0xffffff) && text(pw, area);
	if (ok)
		mask = html_paint_keep(ctx, area);
	if (mask != NULL) {
		b = pixels(before, &sb);
		m = pixels(mask, &sm);
		c = pixels(back, &sc);
		for (y = area->y0; y < area->y1; y++, b += sb, m += sm,
				c += sc) {
			for (x = 0; x < area->x1 - area->x0; x++) {
				uint32_t k = 255 - (m[x] >> 8 & 255), i;
				uint32_t out = 0xff000000;

				for (i = 0; i < 24; i += 8)
					out |= ((c[x] >> i & 255) * k +
							(b[x] >> i & 255) *
							(255 - k) + 127) /
							255 << i;
				b[x] = out;
			}
		}
		guit->bitmap->destroy(mask);
	}
	if (back != NULL)
		guit->bitmap->destroy(back);
	return html_paint_restore(ctx, before, area, false);
}

/** Tell if a shape has a point inside. */
static bool has_point(const struct shape *s, float x, float y)
{
	int i, k, turns = 0;

	for (i = 0; i < s->count; i++) {
		k = (i + 1) % s->count;
		if ((s->y[i] <= y) == (s->y[k] <= y) || s->x[i] + (y -
				s->y[i]) / (s->y[k] - s->y[i]) * (s->x[k] -
				s->x[i]) <= x)
			continue;
		turns += s->evenodd || s->y[k] > s->y[i] ? 1 : -1;
	}
	return s->evenodd ? (turns & 1) != 0 : turns != 0;
}

/* exported function documented in html/redraw_group.h */
bool html_group_in_path(const float *path, unsigned int length, bool even_odd,
		float x, float y)
{
	struct shape *s = calloc(1, sizeof(*s));
	bool inside;

	if (s == NULL)
		return true;
	s->evenodd = even_odd;
	add_path(s, path, length, 1, 0, 0);
	inside = has_point(s, x, y);
	free_shape(s);
	return inside;
}

/* exported function documented in html/redraw_group.h */
bool html_group_hides(const html_content *c, struct box *box, float x, float y)
{
	struct html_paint p = { .c = c, .box = box, .scale = 1 };
	const char *clip;
	struct shape *s;
	bool inside;
	int i;

	if (box->style == NULL || css_computed_clip_path(box->style) == NULL ||
			html_box_is_span(box))
		return false;
	clip = lwc_string_data(css_computed_clip_path(box->style));
	for (i = 0; i < 4; i++) {
		p.border[i] = box->border[i].width;
		p.padding[i] = box->padding[i];
	}
	p.edge.x1 = p.border[LEFT] + p.padding[LEFT] + box->width +
			p.padding[RIGHT] + p.border[RIGHT];
	p.edge.y1 = p.border[TOP] + p.padding[TOP] + box->height +
			p.padding[BOTTOM] + p.border[BOTTOM];
	if (strncmp(clip, "url(", 4) == 0)
		return html_reference_hides(&p, clip, x, y);
	s = calloc(1, sizeof(*s));
	if (s == NULL)
		return false;
	read_shape(&p, clip, s);
	inside = has_point(s, x, y);
	free_shape(s);
	return inside == false;
}

/* exported function documented in html/redraw_group.h */
void html_group_blend(struct picture *top, const struct picture *below,
		const char *mode)
{
	size_t n = strcspn(mode, ", ");
	float s[3], b[3];
	char name[20];
	int i, k;

	if (n >= sizeof(name))
		n = 0;
	memcpy(name, mode, n);
	name[n] = '\0';
	for (i = 0; i < top->w * top->h && n > 0 && strcmp(name, "normal") !=
			0; i++) {
		struct dot *t = &top->dot[i];
		const struct dot *d = &below->dot[i];

		if (t->a <= 0 || d->a <= 0)
			continue;
		s[0] = t->r / t->a;
		s[1] = t->g / t->a;
		s[2] = t->b / t->a;
		b[0] = d->r / d->a;
		b[1] = d->g / d->a;
		b[2] = d->b / d->a;
		picture_blend(name, b, s);
		for (k = 0; k < 3; k++)
			s[k] *= t->a * d->a;
		t->r = t->r * (1 - d->a) + s[0];
		t->g = t->g * (1 - d->a) + s[1];
		t->b = t->b * (1 - d->a) + s[2];
	}
	picture_put_above(top, below);
}

/* exported function documented in html/redraw_group.h */
bool html_group_show(const struct redraw_context *ctx, const struct rect *area,
		const struct picture *p)
{
	struct html_group g = { .area = *area, .seen = *area };
	struct bitmap *b = html_group_keep(ctx, area);
	uint32_t *row;
	int stride;

	if (b == NULL)
		return false;
	row = pixels(b, &stride);
	put_over(&g, p, NULL, NULL, row, stride);
	return html_paint_restore(ctx, b, area, false);
}

/* exported function documented in html/redraw_group.h */
const char *html_group_blend_mode(const struct box *box)
{
	return box->style == NULL ? NULL : text_of(
			css_computed_mix_blend_mode(box->style));
}
