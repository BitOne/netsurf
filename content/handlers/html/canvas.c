/*
 * This file is part of NetSurf, http://www.netsurf-browser.org/
 *
 * NetSurf is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; version 2 of the License.
 */

/**
 * \file
 * Pictures that scripts draw in canvas elements.
 */

#include <math.h>
#include <stdlib.h>
#include <string.h>
#include <zlib.h>
#include <dom/dom.h>

#include "utils/corestrings.h"
#include "utils/errors.h"
#include "utils/utils.h"
#include "netsurf/bitmap.h"
#include "netsurf/content.h"
#include "netsurf/misc.h"
#include "netsurf/plotters.h"
#include "netsurf/types.h"
#include "desktop/gui_internal.h"

#include "html/box.h"
#include "html/box_construct.h"
#include "html/box_inspect.h"
#include "html/canvas.h"
#include "html/loose_image.h"
#include "html/picture.h"
#include "html/private.h"
#include "html/redraw_group.h"

/** Most pixels in a canvas */
#define PIXELS_MAX (32 * 1024 * 1024)

/** Largest side of a canvas */
#define SIDE_MAX 32767

/** The canvas of an element */
struct canvas {
	struct bitmap *bitmap;
	int w, h;
	struct dom_node *node;
	bool planned;	/**< it will be painted again */
};

/** A layer that is drawn before it goes to the canvas */
struct layer {
	struct rect area;
	int w;
	uint32_t *p;
};

/** Where the rows of a path go when they are painted at once */
struct direct {
	uint32_t *p;
	int stride;
	enum canvas_operator op;
};

/** Names of the blend modes in the order of the operators */
static const char *const blend_modes[] = {
	"multiply", "screen", "overlay", "darken", "lighten", "color-dodge",
	"color-burn", "hard-light", "soft-light", "difference", "exclusion",
	"hue", "saturation", "color", "luminosity"
};

/** Get the pixels of a bitmap and the length of its rows. */
static uint32_t *pixels_of(struct bitmap *bitmap, int *stride)
{
	*stride = guit->bitmap->get_rowstride(bitmap) / 4;
	return (uint32_t *) (void *) guit->bitmap->get_buffer(bitmap);
}

/** Get the canvas of an element, or NULL. */
static struct canvas *canvas_of(dom_node *n)
{
	void *found = NULL;

	if (n == NULL || dom_node_get_user_data(n,
			corestring_dom___ns_key_canvas_node_data, &found) !=
			DOM_NO_ERR)
		return NULL;
	return found;
}

/** Paint a canvas on its page. */
static void show(void *pw)
{
	struct canvas *canvas = pw;
	struct box *box = box_for_node(canvas->node);
	void *c = NULL;
	dom_document *document = NULL;

	canvas->planned = false;
	if (box == NULL || dom_node_get_owner_document(canvas->node,
			&document) != DOM_NO_ERR || document == NULL)
		return;
	if (dom_node_get_user_data(document,
			corestring_dom___ns_key_html_content_data, &c) ==
			DOM_NO_ERR && c != NULL &&
			((html_content *) c)->had_initial_layout)
		html__redraw_a_box(c, box);
	dom_node_unref(document);
}

/** Note that a canvas has changed. */
static void changed(struct canvas *canvas)
{
	guit->bitmap->modified(canvas->bitmap);
	if (canvas->planned == false && box_for_node(canvas->node) != NULL)
		canvas->planned = guit->misc->schedule(0, show, canvas) ==
				NSERROR_OK;
}

/** Free a canvas with its element. */
static void on_node(dom_node_operation operation, dom_string *key, void *data,
		struct dom_node *src, struct dom_node *dst)
{
	struct canvas *canvas = data;

	if (operation != DOM_NODE_DELETED || canvas == NULL)
		return;
	guit->misc->schedule(-1, show, canvas);
	guit->bitmap->destroy(canvas->bitmap);
	free(canvas);
}

/* exported function documented in html/canvas.h */
bool html_canvas_create(dom_node *n, int w, int h)
{
	struct canvas *canvas = canvas_of(n);
	struct bitmap *bitmap;
	void *old = NULL;

	w = max(w, 1);
	h = max(h, 1);
	if (w > SIDE_MAX || h > SIDE_MAX || w > PIXELS_MAX / h)
		w = h = 1;
	if (canvas != NULL && canvas->w == w && canvas->h == h) {
		int stride;
		uint32_t *p = pixels_of(canvas->bitmap, &stride);

		memset(p, 0, (size_t) stride * h * sizeof(*p));
		changed(canvas);
		return true;
	}
	bitmap = guit->bitmap->create(w, h, BITMAP_CLEAR);
	if (bitmap == NULL)
		return false;
	memset(guit->bitmap->get_buffer(bitmap), 0,
			guit->bitmap->get_rowstride(bitmap) * h);
	if (canvas == NULL) {
		canvas = calloc(1, sizeof(*canvas));
		if (canvas == NULL || dom_node_set_user_data(n,
				corestring_dom___ns_key_canvas_node_data,
				canvas, on_node, &old) != DOM_NO_ERR) {
			free(canvas);
			guit->bitmap->destroy(bitmap);
			return false;
		}
		canvas->node = n;
	} else {
		guit->bitmap->destroy(canvas->bitmap);
	}
	canvas->bitmap = bitmap;
	canvas->w = w;
	canvas->h = h;
	changed(canvas);
	return true;
}

/* exported function documented in html/canvas.h */
struct bitmap *html_canvas_bitmap(dom_node *n)
{
	struct canvas *canvas = canvas_of(n);

	return canvas == NULL ? NULL : canvas->bitmap;
}

/** Make a pixel of parts that are multiplied by the opacity, 0 to 1. */
static uint32_t make_pixel(float r, float g, float b, float a)
{
	float k;

	if (!(a > 0.5f / 255))
		return 0;
	k = 255 / a;
	return (uint32_t) (min(max(r * k, 0.f), 255.f) + .5f) |
			(uint32_t) (min(max(g * k, 0.f), 255.f) + .5f) << 8 |
			(uint32_t) (min(max(b * k, 0.f), 255.f) + .5f) << 16 |
			(uint32_t) (min(a, 1.f) * 255 + .5f) << 24;
}

/** Put a pixel above another one. */
static inline uint32_t over(uint32_t s, uint32_t d)
{
	uint32_t a = s >> 24, b = d >> 24, all, k, out = 0;
	int i;

	if (a == 255 || b == 0)
		return a == 0 ? d : s;
	if (a == 0)
		return d;
	if (b == 255) {
		for (i = 0; i < 24; i += 8) {
			k = (s >> i & 255) * a + (d >> i & 255) * (255 - a) +
					127;
			out |= k / 255 << i;
		}
		return out | 0xff000000;
	}
	all = a * 255 + b * (255 - a);
	for (i = 0; i < 24; i += 8) {
		k = (s >> i & 255) * a * 255 + (d >> i & 255) * b * (255 - a);
		out |= (k + all / 2) / all << i;
	}
	return out | (all + 127) / 255 << 24;
}

/** Combine a new pixel with the one that is there. */
static uint32_t combine(enum canvas_operator op, uint32_t s, uint32_t d)
{
	float fs, fd, a = (s >> 24) / 255.f, b = (d >> 24) / 255.f;
	float x[3], y[3], mixed[3];
	int i;

	for (i = 0; i < 3; i++) {
		x[i] = (s >> i * 8 & 255) / 255.f;
		y[i] = (d >> i * 8 & 255) / 255.f;
	}
	switch (op) {
	case CANVAS_CLEAR:
		return 0;
	case CANVAS_SOURCE_OVER:
		return over(s, d);
	case CANVAS_DESTINATION_OVER:
		return over(d, s);
	case CANVAS_COPY:
		return s;
	case CANVAS_SOURCE_IN:
		return make_pixel(x[0] * a * b, x[1] * a * b, x[2] * a * b,
				a * b);
	case CANVAS_DESTINATION_IN:
		return make_pixel(y[0] * a * b, y[1] * a * b, y[2] * a * b,
				a * b);
	case CANVAS_SOURCE_OUT:
		fs = 1 - b;
		fd = 0;
		break;
	case CANVAS_DESTINATION_OUT:
		fs = 0;
		fd = 1 - a;
		break;
	case CANVAS_SOURCE_ATOP:
		fs = b;
		fd = 1 - a;
		break;
	case CANVAS_DESTINATION_ATOP:
		fs = 1 - b;
		fd = a;
		break;
	case CANVAS_XOR:
		fs = 1 - b;
		fd = 1 - a;
		break;
	case CANVAS_LIGHTER:
		return make_pixel(min(x[0] * a + y[0] * b, 1.f),
				min(x[1] * a + y[1] * b, 1.f),
				min(x[2] * a + y[2] * b, 1.f), min(a + b, 1.f));
	default:
		if (a == 0)
			return d;
		memcpy(mixed, x, sizeof(mixed));
		if (b > 0)
			picture_blend(blend_modes[op - CANVAS_BLEND], y,
					mixed);
		for (i = 0; i < 3; i++)
			x[i] = (1 - b) * x[i] + b * mixed[i];
		fs = 1;
		fd = 1 - a;
		break;
	}
	fs *= a;
	fd *= b;
	return make_pixel(x[0] * fs + y[0] * fd, x[1] * fs + y[1] * fd,
			x[2] * fs + y[2] * fd, fs + fd);
}

/** Whether empty new pixels change what is there. */
static bool reaches_all(enum canvas_operator op)
{
	return op == CANVAS_SOURCE_IN || op == CANVAS_SOURCE_OUT ||
			op == CANVAS_DESTINATION_IN ||
			op == CANVAS_DESTINATION_ATOP || op == CANVAS_COPY ||
			op == CANVAS_CLEAR;
}

/** Put a row of new pixels on the canvas. */
static void put_row(uint32_t *d, const uint32_t *s, int w,
		enum canvas_operator op)
{
	int i;

	if (op == CANVAS_SOURCE_OVER) {
		for (i = 0; i < w; i++)
			d[i] = over(s[i], d[i]);
		return;
	}
	for (i = 0; i < w; i++)
		if (s[i] >> 24 != 0)
			d[i] = combine(op, s[i], d[i]);
}

/** Paint a row of a path on the canvas. */
static void on_row(void *pw, int x, int y, int w, const uint32_t *p)
{
	const struct direct *to = pw;

	put_row(to->p + (size_t) y * to->stride + x, p, w, to->op);
}

/** Paint a row of a path on a layer that was empty. */
static void on_layer_row(void *pw, int x, int y, int w, const uint32_t *p)
{
	const struct layer *to = pw;

	memcpy(to->p + (size_t) (y - to->area.y0) * to->w + x - to->area.x0,
			p, w * sizeof(*p));
}

/** Make an empty layer. */
static bool start_layer(struct layer *l, const struct rect *area)
{
	l->area = *area;
	l->w = max(area->x1 - area->x0, 0);
	l->p = calloc((size_t) l->w * max(area->y1 - area->y0, 0) + 1,
			sizeof(*l->p));
	return l->p != NULL;
}

/** Get the whole numbers of a path that is an upright rectangle. */
static bool read_rect(const struct canvas_path *path, const double m[6],
		struct rect *out)
{
	const float *p = path->p;
	double x[5], y[5];
	int i, count = 0;
	unsigned int at = 0;

	if (path->n < 12 || path->n > 17)
		return false;
	while (at < path->n) {
		int command = p[at++];

		if (command == PLOTTER_PATH_CLOSE)
			break;
		if (command == PLOTTER_PATH_BEZIER || count == 5 ||
				(command == PLOTTER_PATH_MOVE) != (count == 0)
				|| at + 2 > path->n)
			return false;
		x[count] = m[0] * p[at] + m[2] * p[at + 1] + m[4];
		y[count] = m[1] * p[at] + m[3] * p[at + 1] + m[5];
		if (fabs(x[count] - round(x[count])) > 1e-4 ||
				fabs(y[count] - round(y[count])) > 1e-4 ||
				fabs(x[count]) > 1e6 || fabs(y[count]) > 1e6)
			return false;
		x[count] = round(x[count]);
		y[count] = round(y[count]);
		count++;
		at += 2;
	}
	if (at < path->n && p[at] == PLOTTER_PATH_MOVE)
		at += 3;
	if (at < path->n || count < 4 || (count == 5 && (x[4] != x[0] ||
			y[4] != y[0])))
		return false;
	for (i = 0; i < 4; i++)
		if ((x[i] != x[(i + 1) % 4]) == (y[i] != y[(i + 1) % 4]))
			return false;
	if (x[0] == x[2] || y[0] == y[2])
		return false;
	out->x0 = min(x[0], x[2]);
	out->x1 = max(x[0], x[2]);
	out->y0 = min(y[0], y[2]);
	out->y1 = max(y[0], y[2]);
	return true;
}

/** Make an area smaller. */
static void cut(struct rect *a, const struct rect *b)
{
	a->x0 = max(a->x0, b->x0);
	a->y0 = max(a->y0, b->y0);
	a->x1 = min(a->x1, b->x1);
	a->y1 = min(a->y1, b->y1);
}

/** Find an area that has all of a drawing in it. */
static struct rect find_reach(const struct canvas_draw *d)
{
	double left = INFINITY, top = INFINITY, right = -INFINITY;
	double bottom = -INFINITY, x, y, more = 2;
	const double *m = d->matrix;
	const float *p = d->path.p;
	unsigned int i, k;

	for (i = 0; i < d->path.n; ) {
		int command = p[i++];
		unsigned int points = command == PLOTTER_PATH_CLOSE ? 0 :
				command == PLOTTER_PATH_BEZIER ? 3 : 1;

		for (k = 0; k < points && i + 1 < d->path.n; k++, i += 2) {
			x = m[0] * p[i] + m[2] * p[i + 1] + m[4];
			y = m[1] * p[i] + m[3] * p[i + 1] + m[5];
			left = min(left, x);
			right = max(right, x);
			top = min(top, y);
			bottom = max(bottom, y);
		}
	}
	if (d->stroke)
		more += d->line_width * max(d->join == 0 ? d->miter : 1, 1.5) *
				max(hypot(m[0], m[1]), hypot(m[2], m[3]));
	return (struct rect) { max(left - more, -1e6), max(top - more, -1e6),
			min(right + more, 1e6), min(bottom + more, 1e6) };
}

/** Invert a matrix. */
static bool invert(const double m[6], float out[6])
{
	double d = m[0] * m[3] - m[1] * m[2];

	if (!isfinite(d) || fabs(d) < 1e-18)
		return false;
	out[0] = m[3] / d;
	out[1] = -m[1] / d;
	out[2] = -m[2] / d;
	out[3] = m[0] / d;
	out[4] = (m[2] * m[5] - m[3] * m[4]) / d;
	out[5] = (m[1] * m[4] - m[0] * m[5]) / d;
	return true;
}

/** Fill in the style of a path. */
static void make_style(const struct canvas_draw *d, plot_style_t *style)
{
	int clear = 255 - (int) lround((d->colour >> 24) * d->alpha);

	memset(style, 0, sizeof(*style));
	if (d->paint != NULL)
		clear = 255 - (int) lround(255 * d->alpha);
	if (d->stroke == false) {
		style->fill_type = PLOT_OP_TYPE_SOLID;
		style->fill_colour = d->colour & 0xffffff;
		style->fill_clear = clear;
		style->fill_even_odd = d->path.even_odd;
		style->fill_paint = d->paint;
		return;
	}
	style->stroke_type = PLOT_OP_TYPE_SOLID;
	style->stroke_colour = d->colour & 0xffffff;
	style->stroke_clear = clear;
	style->stroke_paint = d->paint;
	style->stroke_size = d->line_width;
	style->stroke_miter = d->miter;
	style->stroke_round_end = d->cap == 1;
	style->stroke_square_end = d->cap == 2;
	style->stroke_round_join = d->join == 1;
	style->stroke_bevel_join = d->join == 2;
	style->stroke_no_dots = true;
	style->dash = d->dash;
	style->dash_count = d->dash_count;
	style->dash_start = d->dash_start;
}

/** Find the pixels of a path, moved by a distance. */
static bool find_rows(const struct canvas_draw *d, const plot_style_t *style,
		double x, double y, const struct rect *area, bitmap_row row,
		void *pw)
{
	float m[6];
	int i;

	for (i = 0; i < 6; i++)
		m[i] = d->matrix[i];
	m[4] += x;
	m[5] += y;
	if (area->x0 >= area->x1 || area->y0 >= area->y1)
		return true;
	return guit->bitmap->path(style, d->path.p, d->path.n, m, area, row,
			pw);
}

/** Find how much of each pixel is inside of the clipping shapes. */
static bool find_mask(const plot_style_t *clipped, struct layer *mask)
{
	const struct rect *a = &mask->area;
	const float p[] = { PLOTTER_PATH_MOVE, a->x0, a->y0,
			PLOTTER_PATH_LINE, a->x1, a->y0, PLOTTER_PATH_LINE,
			a->x1, a->y1, PLOTTER_PATH_LINE, a->x0, a->y1,
			PLOTTER_PATH_CLOSE };
	static const float usual[6] = { 1, 0, 0, 1, 0, 0 };
	plot_style_t style = { .fill_type = PLOT_OP_TYPE_SOLID,
			.clip = clipped->clip,
			.clip_count = clipped->clip_count };

	return guit->bitmap->path(&style, p, sizeof(p) / sizeof(p[0]), usual,
			a, on_layer_row, mask);
}

/** Combine a layer with the canvas, in the parts that a mask shows. */
static void put_layer(uint32_t *p, int stride, const struct layer *l,
		const struct layer *mask, enum canvas_operator op)
{
	int x, y;
	uint32_t *d, now;
	const uint32_t *s, *m;
	float k, a, b;

	for (y = l->area.y0; y < l->area.y1; y++) {
		d = p + (size_t) y * stride + l->area.x0;
		s = l->p + (size_t) (y - l->area.y0) * l->w;
		m = mask == NULL ? NULL : mask->p + (size_t) (y -
				l->area.y0) * l->w;
		for (x = 0; x < l->w; x++) {
			if (m != NULL && m[x] >> 24 == 0)
				continue;
			now = combine(op, s[x], d[x]);
			if (m != NULL && m[x] >> 24 != 255) {
				k = (m[x] >> 24) / 255.f;
				a = (now >> 24) / 255.f * k;
				b = (d[x] >> 24) / 255.f * (1 - k);
				now = make_pixel((now & 255) / 255.f * a +
						(d[x] & 255) / 255.f * b,
						(now >> 8 & 255) / 255.f * a +
						(d[x] >> 8 & 255) / 255.f * b,
						(now >> 16 & 255) / 255.f * a +
						(d[x] >> 16 & 255) / 255.f * b,
						a + b);
			}
			d[x] = now;
		}
	}
}

/** Turn a layer into the shadow of what was drawn on it. */
static bool blur_shadow(const struct layer *from, float deviation,
		uint32_t colour, struct layer *to)
{
	struct picture picture = { from->w, from->area.y1 - from->area.y0,
			NULL };
	size_t i, count = (size_t) picture.w * picture.h;
	const struct dot *dot;
	int x, y;

	if (deviation > 0) {
		picture.dot = calloc(count + 1, sizeof(*picture.dot));
		if (picture.dot == NULL)
			return false;
		for (i = 0; i < count; i++)
			picture.dot[i].a = (from->p[i] >> 24) / 255.f;
		picture_blur(&picture, deviation, deviation, PICTURE_CLEAR);
	}
	for (y = to->area.y0; y < to->area.y1; y++) {
		for (x = to->area.x0; x < to->area.x1; x++) {
			uint32_t *out = to->p + (size_t) (y - to->area.y0) *
					to->w + x - to->area.x0;

			i = (size_t) (y - from->area.y0) * from->w + x -
					from->area.x0;
			dot = picture.dot + i;
			*out = (colour & 0xffffff) | (uint32_t) ((colour >>
					24) * (deviation > 0 ? dot->a :
					(from->p[i] >> 24) / 255.f) + .5f) <<
					24;
		}
	}
	free(picture.dot);
	return true;
}

/** Draw the shadow of a drawing. */
static bool draw_shadow(const struct canvas_draw *d, plot_style_t *style,
		uint32_t *p, int stride, const struct rect *area,
		const struct layer *mask)
{
	struct layer from = { .p = NULL }, to = { .p = NULL };
	struct rect wide = *area, reach = find_reach(d);
	float deviation = d->shadow_blur / 2;
	int more = ceilf(deviation * 3) + 1;
	unsigned int count = style->clip_count;
	bool ok;

	reach.x0 += floor(d->shadow_x) - more;
	reach.x1 += ceil(d->shadow_x) + more;
	reach.y0 += floor(d->shadow_y) - more;
	reach.y1 += ceil(d->shadow_y) + more;
	if (reaches_all(d->op) == false)
		cut(&wide, &reach);
	if (wide.x0 >= wide.x1 || wide.y0 >= wide.y1)
		return true;
	ok = start_layer(&to, &wide);
	wide.x0 -= more;
	wide.y0 -= more;
	wide.x1 += more;
	wide.y1 += more;
	style->clip_count = 0;
	ok = ok && start_layer(&from, &wide) && find_rows(d, style,
			d->shadow_x, d->shadow_y, &wide, on_layer_row,
			&from) && blur_shadow(&from, deviation, d->shadow,
			&to);
	style->clip_count = count;
	if (ok && mask != NULL) {
		struct layer own = { .p = NULL };

		ok = start_layer(&own, &to.area) && find_mask(style, &own);
		if (ok)
			put_layer(p, stride, &to, &own, d->op);
		free(own.p);
	} else if (ok) {
		put_layer(p, stride, &to, NULL, d->op);
	}
	free(from.p);
	free(to.p);
	return ok;
}

/** Fill a rectangle with one colour. */
static void fill_rect(uint32_t *p, int stride, const struct rect *area,
		uint32_t colour, enum canvas_operator op)
{
	int x, y;
	uint32_t *row;

	for (y = area->y0; y < area->y1; y++) {
		row = p + (size_t) y * stride;
		if (op == CANVAS_SOURCE_OVER && colour >> 24 == 255) {
			for (x = area->x0; x < area->x1; x++)
				row[x] = colour;
		} else if (op == CANVAS_SOURCE_OVER) {
			for (x = area->x0; x < area->x1; x++)
				row[x] = over(colour, row[x]);
		} else if (op != CANVAS_DESTINATION_OUT || colour >> 24 !=
				255) {
			for (x = area->x0; x < area->x1; x++)
				row[x] = combine(op, colour, row[x]);
		} else if (area->x1 > area->x0) {
			memset(row + area->x0, 0, (area->x1 - area->x0) *
					sizeof(*row));
		}
	}
}

/** Whether a drawing only copies the pixels of a picture. */
static bool is_copy(const struct canvas_draw *d, int *x, int *y)
{
	const struct plot_paint *t = d->paint;
	const double *m = d->matrix;
	double left, top;

	if (t == NULL || t->type != PLOT_PAINT_TILE || t->edge_x !=
			PLOT_EDGE_STRETCH || t->edge_y != PLOT_EDGE_STRETCH ||
			t->matrix[1] != 0 || t->matrix[2] != 0 || m[1] != 0 ||
			m[2] != 0)
		return false;
	if (fabs(m[0] * t->matrix[0] * t->width - t->columns) > 1e-3 ||
			fabs(m[3] * t->matrix[3] * t->height - t->rows) > 1e-3)
		return false;
	left = m[0] * t->matrix[4] + m[4];
	top = m[3] * t->matrix[5] + m[5];
	*x = lround(left);
	*y = lround(top);
	return fabs(left - *x) < 1e-3 && fabs(top - *y) < 1e-3;
}

/** Copy the pixels of a picture to an area. */
static void copy_picture(uint32_t *p, int stride, const struct rect *area,
		const struct canvas_draw *d, int left, int top)
{
	const struct plot_paint *t = d->paint;
	uint32_t alpha = lround(d->alpha * 255), s;
	const uint32_t *from;
	uint32_t *row;
	int x, y;

	for (y = area->y0; y < area->y1; y++) {
		row = p + (size_t) y * stride;
		from = t->pixels + (size_t) min(max(y - top, 0), t->rows - 1) *
				t->columns - left;
		for (x = area->x0; x < area->x1; x++) {
			s = from[x];
			if (alpha != 255)
				s = (s & 0xffffff) | ((s >> 24) * alpha + 127) /
						255 << 24;
			if (d->op == CANVAS_SOURCE_OVER)
				row[x] = over(s, row[x]);
			else if (s >> 24 != 0)
				row[x] = combine(d->op, s, row[x]);
		}
	}
}

/** Draw without a shadow. */
static bool draw_shape(const struct canvas_draw *d, const plot_style_t *style,
		uint32_t *p, int stride, const struct rect *area,
		const struct layer *mask)
{
	struct direct direct = { p, stride, d->op };
	struct layer layer = { .p = NULL };
	struct rect shape;
	int x, y;
	bool ok;

	if (reaches_all(d->op)) {
		plot_style_t open = *style;

		open.clip_count = 0;
		ok = start_layer(&layer, area) && find_rows(d, &open, 0, 0,
				area, on_layer_row, &layer);
		if (ok)
			put_layer(p, stride, &layer, mask, d->op);
		free(layer.p);
		return ok;
	}
	if (d->stroke == false && style->clip_count == 0 && (d->paint == NULL ||
			is_copy(d, &x, &y)) && read_rect(&d->path, d->matrix,
			&shape)) {
		cut(&shape, area);
		if (d->paint == NULL)
			fill_rect(p, stride, &shape, (d->colour & 0xffffff) |
					(uint32_t) (255 - style->fill_clear)
					<< 24, d->op);
		else if (shape.x0 >= x && shape.x1 <= x + d->paint->columns)
			copy_picture(p, stride, &shape, d, x, y);
		else
			return find_rows(d, style, 0, 0, area, on_row,
					&direct);
		return true;
	}
	return find_rows(d, style, 0, 0, area, on_row, &direct);
}

/* exported function documented in html/canvas.h */
bool html_canvas_draw(dom_node *n, const struct canvas_draw *d)
{
	static const double usual[6] = { 1, 0, 0, 1, 0, 0 };
	struct canvas *canvas = canvas_of(n);
	struct plot_clip *clip = NULL;
	struct layer mask = { .p = NULL };
	struct rect area, one;
	plot_style_t style;
	unsigned int i;
	float back[6];
	uint32_t *p;
	bool ok = true;
	int stride;

	if (canvas == NULL || guit->bitmap->path == NULL ||
			invert(d->matrix, back) == false)
		return true;
	p = pixels_of(canvas->bitmap, &stride);
	area = (struct rect) { 0, 0, canvas->w, canvas->h };
	make_style(d, &style);
	if (d->clip_count > 0) {
		clip = calloc(d->clip_count, sizeof(*clip));
		if (clip == NULL)
			return false;
	}
	for (i = 0; i < d->clip_count; i++) {
		if (read_rect(&d->clip[i], usual, &one)) {
			cut(&area, &one);
			continue;
		}
		clip[style.clip_count].path = d->clip[i].p;
		clip[style.clip_count].length = d->clip[i].n;
		clip[style.clip_count].even_odd = d->clip[i].even_odd;
		memcpy(clip[style.clip_count].matrix, back, sizeof(back));
		style.clip_count++;
	}
	style.clip = clip;
	if (area.x0 >= area.x1 || area.y0 >= area.y1) {
		free(clip);
		return true;
	}
	if (style.clip_count > 0 && (reaches_all(d->op) || d->shadow >> 24 !=
			0)) {
		static const float same[6] = { 1, 0, 0, 1, 0, 0 };

		for (i = 0; i < style.clip_count; i++)
			memcpy(clip[i].matrix, same, sizeof(same));
		ok = start_layer(&mask, &area) && find_mask(&style, &mask);
	}
	if (ok && d->shadow >> 24 != 0 && (d->shadow_blur > 0 ||
			d->shadow_x != 0 || d->shadow_y != 0))
		ok = draw_shadow(d, &style, p, stride, &area, mask.p == NULL ?
				NULL : &mask);
	for (i = 0; i < style.clip_count; i++)
		memcpy(clip[i].matrix, back, sizeof(back));
	if (ok)
		ok = draw_shape(d, &style, p, stride, &area, mask.p == NULL ?
				NULL : &mask);
	free(mask.p);
	free(clip);
	changed(canvas);
	return ok;
}

/** Note that a point is in a path. */
static void on_hit(void *pw, int x, int y, int w, const uint32_t *p)
{
	*(bool *) pw = p[0] >> 24 > 20;
}

/* exported function documented in html/canvas.h */
bool html_canvas_hit(const struct canvas_draw *d, double x, double y)
{
	struct canvas_draw big = *d;
	const struct rect area = { 0, 0, 1, 1 };
	plot_style_t style;
	bool hit = false;
	int i;

	big.colour = 0xff000000;
	big.alpha = 1;
	big.paint = NULL;
	for (i = 0; i < 6; i++)
		big.matrix[i] = (d->matrix[i] - (i == 4 ? x : i == 5 ? y :
				0)) * 256;
	make_style(&big, &style);
	if (guit->bitmap->path != NULL)
		find_rows(&big, &style, 0.5, 0.5, &area, on_hit, &hit);
	return hit;
}

/* exported function documented in html/canvas.h */
int html_canvas_source(dom_node *n, struct canvas_pixels *out)
{
	struct canvas *canvas = canvas_of(n);

	memset(out, 0, sizeof(*out));
	if (canvas == NULL)
		return html_loose_image_pixels(n, out);
	out->p = pixels_of(canvas->bitmap, &out->stride);
	out->w = canvas->w;
	out->h = canvas->h;
	return 1;
}

/* exported function documented in html/canvas.h */
void html_canvas_get(dom_node *n, int x, int y, int w, int h, uint32_t *out)
{
	struct canvas *canvas = canvas_of(n);
	int stride, row, left, right;
	uint32_t *p;

	memset(out, 0, (size_t) w * h * sizeof(*out));
	if (canvas == NULL)
		return;
	p = pixels_of(canvas->bitmap, &stride);
	left = max(-(int64_t) x, 0);
	right = min((int64_t) canvas->w - x, w);
	for (row = 0; row < h && left < right; row++) {
		if ((int64_t) y + row < 0 || (int64_t) y + row >= canvas->h)
			continue;
		memcpy(out + (size_t) row * w + left, p + (size_t) (y + row) *
				stride + x + left, (right - left) *
				sizeof(*out));
	}
}

/* exported function documented in html/canvas.h */
void html_canvas_put(dom_node *n, const uint32_t *from, int from_stride, int x,
		int y, int w, int h)
{
	struct canvas *canvas = canvas_of(n);
	int stride, row, left, right;
	uint32_t *p;

	if (canvas == NULL)
		return;
	p = pixels_of(canvas->bitmap, &stride);
	left = max(-(int64_t) x, 0);
	right = min((int64_t) canvas->w - x, w);
	for (row = 0; row < h && left < right; row++) {
		if ((int64_t) y + row < 0 || (int64_t) y + row >= canvas->h)
			continue;
		memcpy(p + (size_t) (y + row) * stride + x + left, from +
				(size_t) row * from_stride + left,
				(right - left) * sizeof(*p));
	}
	changed(canvas);
}

/** Write a number with the highest byte first. */
static void put_number(unsigned char *to, uint32_t v)
{
	to[0] = v >> 24;
	to[1] = v >> 16;
	to[2] = v >> 8;
	to[3] = v;
}

/** Write a part of a PNG file. Returns its end. */
static unsigned char *put_chunk(unsigned char *to, const char *type,
		const void *data, size_t size)
{
	put_number(to, size);
	memcpy(to + 4, type, 4);
	if (size > 0 && data != to + 8)
		memcpy(to + 8, data, size);
	put_number(to + 8 + size, crc32(0, to + 4, size + 4));
	return to + 12 + size;
}

/* exported function documented in html/canvas.h */
unsigned char *html_canvas_png(dom_node *n, size_t *size)
{
	static const unsigned char start[8] = { 137, 'P', 'N', 'G', 13, 10, 26,
			10 };
	struct canvas *canvas = canvas_of(n);
	unsigned char head[13] = { 0 }, *raw, *out, *end;
	int y, stride;
	uLongf length;
	size_t whole;
	uint32_t *p;

	if (canvas == NULL)
		return NULL;
	p = pixels_of(canvas->bitmap, &stride);
	whole = ((size_t) canvas->w * 4 + 1) * canvas->h;
	length = compressBound(whole);
	raw = malloc(whole);
	out = malloc(length + 100);
	if (raw == NULL || out == NULL) {
		free(raw);
		free(out);
		return NULL;
	}
	for (y = 0; y < canvas->h; y++) {
		unsigned char *row = raw + ((size_t) canvas->w * 4 + 1) * y;

		row[0] = 0;
		memcpy(row + 1, p + (size_t) y * stride, canvas->w * 4);
	}
	put_number(head, canvas->w);
	put_number(head + 4, canvas->h);
	head[8] = 8;
	head[9] = 6;
	memcpy(out, start, 8);
	end = put_chunk(out + 8, "IHDR", head, sizeof(head));
	if (compress2(end + 8, &length, raw, whole, 3) != Z_OK) {
		free(raw);
		free(out);
		return NULL;
	}
	end = put_chunk(end, "IDAT", end + 8, length);
	end = put_chunk(end, "IEND", NULL, 0);
	free(raw);
	*size = end - out;
	return out;
}
