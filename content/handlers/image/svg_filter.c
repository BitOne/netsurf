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
 * Filter elements of SVG, applied to pictures.
 *
 * Each primitive makes a picture of the same size as the source. Its colours
 * are changed to linear ones and back only when another primitive needs that.
 */

#include <math.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#include <svgtiny.h>

#include "utils/utils.h"
#include "utils/errors.h"
#include "netsurf/types.h"
#include "css/hints.h"
#include "html/picture.h"
#include "image/svg_filter.h"

/** Result of a primitive */
struct result {
	struct picture p;
	bool linear;		/**< Its colours are linear */
	bool secret;		/**< A displacement may not use its colours */
	struct rect part;	/**< Pixels that can have a colour */
	float exact[4];		/**< x, y, width and height of the part */
};

/** Filter that is applied */
struct work {
	const struct svgtiny_filter *f;
	const struct svg_filter_place *place;
	struct result graphic, alpha, nothing;
	struct result *result;	/**< One for each primitive */
	float region[4];	/**< x, y, width and height in the picture */
};

/** Turn a colour of the screen into light. */
static float to_linear(float v)
{
	return v <= 0.04045f ? v / 12.92f : powf((v + 0.055f) / 1.055f, 2.4f);
}

/** Turn light into a colour of the screen. */
static float to_screen(float v)
{
	return v <= 0.0031308f ? v * 12.92f : 1.055f * powf(v, 1 / 2.4f) -
			0.055f;
}

/** Change the kind of the colours of one pixel. */
static struct dot change_dot(struct dot d, bool linear)
{
	float (*change)(float) = linear ? to_linear : to_screen;

	if (d.a <= 0 || (d.r <= 0 && d.g <= 0 && d.b <= 0))
		return d;
	d.r = change(min(d.r / d.a, 1.f)) * d.a;
	d.g = change(min(d.g / d.a, 1.f)) * d.a;
	d.b = change(min(d.b / d.a, 1.f)) * d.a;
	return d;
}

/** Change the kind of the colours of a result. */
static void change_colours(struct result *r, bool linear)
{
	struct dot from = { 0, 0, 0, 0 }, to = from;
	int i;

	if (r->linear == linear || r->p.dot == NULL)
		return;
	r->linear = linear;
	for (i = 0; i < r->p.w * r->p.h; i++) {
		if (memcmp(&r->p.dot[i], &from, sizeof(from)) != 0) {
			from = r->p.dot[i];
			to = change_dot(from, linear);
		}
		r->p.dot[i] = to;
	}
}

/** Get the number of a length in pixels, or another one if it is not set. */
static float length_of(const struct svg_filter_place *place,
		const struct svgtiny_filter_length *l, int axis, bool in_box,
		float usual)
{
	float whole = in_box ? place->box[2 + axis] : place->viewport[axis];

	if (l->kind == svgtiny_LENGTH_UNSET)
		return usual;
	return (l->kind == svgtiny_LENGTH_PART ? l->v * whole : l->v) *
			(axis == 0 ? place->sx : place->sy);
}

/** Get a place of the user space or the box in the picture. */
static float place_of(const struct svg_filter_place *place,
		const struct svgtiny_filter_length *l, int axis, bool in_box,
		float usual)
{
	float start = in_box ? place->box[axis] : 0;

	if (l->kind == svgtiny_LENGTH_UNSET)
		return usual;
	return length_of(place, l, axis, in_box, 0) + (axis == 0 ?
			start * place->sx + place->tx :
			start * place->sy + place->ty);
}

/** Find the region of a filter as place and size. */
static void find_region(const struct svgtiny_filter *f,
		const struct svg_filter_place *place, float out[4])
{
	float usual;
	int i;

	for (i = 0; i < 2; i++) {
		usual = f->region_in_box ? place->box[2 + i] :
				place->viewport[i];
		usual *= i == 0 ? place->sx : place->sy;
		out[i] = place_of(place, &f->region[i], i, f->region_in_box,
				(f->region_in_box ? place->box[i] : 0) *
				(i == 0 ? place->sx : place->sy) + (i == 0 ?
				place->tx : place->ty) - usual / 10);
		out[2 + i] = length_of(place, &f->region[2 + i], i,
				f->region_in_box, usual * 1.2f);
	}
}

/* exported function documented in image/svg_filter.h */
void svg_filter_region(const struct svgtiny_filter *f,
		const struct svg_filter_place *place, float out[4])
{
	find_region(f, place, out);
	out[2] += out[0];
	out[3] += out[1];
}

/** Get the pixels of a rectangle that are in a picture. */
static struct rect pixels_of(const float r[4], const struct picture *p)
{
	struct rect out;

	out.x0 = max(0.f, min(floorf(r[0] + 0.01f), (float) p->w));
	out.y0 = max(0.f, min(floorf(r[1] + 0.01f), (float) p->h));
	out.x1 = max(0.f, min(ceilf(r[0] + r[2] - 0.01f), (float) p->w));
	out.y1 = max(0.f, min(ceilf(r[1] + r[3] - 0.01f), (float) p->h));
	out.x1 = max(out.x0, out.x1);
	out.y1 = max(out.y0, out.y1);
	return out;
}

/** Get an input with the kind of colours that is needed. */
static struct result *input_of(struct work *w, int in, bool linear)
{
	struct result *r = in >= 0 ? &w->result[in] :
			in == svgtiny_IN_GRAPHIC ? &w->graphic :
			in == svgtiny_IN_ALPHA ? &w->alpha : &w->nothing;
	int i;

	if (r->p.dot == NULL) {
		r->p = w->graphic.p;
		r->p.dot = calloc((size_t) r->p.w * r->p.h, sizeof(*r->p.dot));
		if (r->p.dot != NULL && in == svgtiny_IN_ALPHA)
			for (i = 0; i < r->p.w * r->p.h; i++)
				r->p.dot[i].a = w->graphic.p.dot[i].a;
		r->part = w->graphic.part;
		memcpy(r->exact, w->graphic.exact, sizeof(r->exact));
	}
	if (r->p.dot != NULL)
		change_colours(r, linear);
	return r;
}

/** Make a colour fit for a picture. */
static struct dot fit(float r, float g, float b, float a)
{
	struct dot d;

	d.a = max(0.f, min(a, 1.f));
	d.r = max(0.f, min(r, d.a));
	d.g = max(0.f, min(g, d.a));
	d.b = max(0.f, min(b, d.a));
	return d;
}

/** Find the part of the picture that a primitive changes. */
static void find_part(struct work *w, const struct svgtiny_primitive *p,
		struct result *out)
{
	bool in_box = w->f->primitives_in_box;
	int in[2] = { p->in, p->in2 };
	float box[4], *r = out->exact;
	const float *x;
	int i, k, count = p->type == svgtiny_FE_MERGE ? (int) p->merge_count :
			p->in2 == svgtiny_IN_NOTHING ? 1 : 2;

	memcpy(box, w->region, sizeof(box));
	if (p->type == svgtiny_FE_FLOOD || p->type == svgtiny_FE_IMAGE ||
			p->type == svgtiny_FE_TILE ||
			p->type == svgtiny_FE_TURBULENCE)
		count = 0;
	for (i = 0; i < count; i++) {
		k = p->type == svgtiny_FE_MERGE ? p->merge[i] : in[i];
		if (k < 0) {
			memcpy(box, w->region, sizeof(box));
			break;
		}
		x = w->result[k].exact;
		if (i == 0) {
			memcpy(box, x, sizeof(box));
			continue;
		}
		box[2] = max(box[0] + box[2], x[0] + x[2]);
		box[3] = max(box[1] + box[3], x[1] + x[3]);
		box[0] = min(box[0], x[0]);
		box[1] = min(box[1], x[1]);
		box[2] -= box[0];
		box[3] -= box[1];
	}
	for (i = 0; i < 2; i++) {
		r[i] = place_of(w->place, &p->part[i], i, in_box, box[i]);
		r[2 + i] = length_of(w->place, &p->part[2 + i], i, in_box,
				box[2 + i]);
	}
	for (i = 0; i < 2; i++) {
		float end = min(r[i] + r[2 + i], w->region[i] +
				w->region[2 + i]);

		if (p->type == svgtiny_FE_IMAGE)
			break;
		r[i] = max(r[i], w->region[i]);
		r[2 + i] = max(0.f, end - r[i]);
	}
	out->part = pixels_of(r, &out->p);
}

/** Remove what is outside of an area. */
static void cut_to(struct picture *p, const struct rect *r)
{
	struct dot *row = p->dot;
	int y;

	for (y = 0; y < p->h; y++, row += p->w) {
		if (y < r->y0 || y >= r->y1 || r->x0 >= r->x1) {
			memset(row, 0, p->w * sizeof(*row));
			continue;
		}
		memset(row, 0, r->x0 * sizeof(*row));
		memset(row + r->x1, 0, (p->w - r->x1) * sizeof(*row));
	}
}

/** Fill a picture with a colour. */
static void fill(struct picture *p, struct dot d)
{
	int i;

	for (i = 0; i < p->w * p->h; i++)
		p->dot[i] = d;
}

/** Get the colour of a primitive. */
static struct dot own_colour(const struct svgtiny_primitive *p)
{
	struct dot d = { svgtiny_RED(p->colour) / 255.f * p->opacity,
			svgtiny_GREEN(p->colour) / 255.f * p->opacity,
			svgtiny_BLUE(p->colour) / 255.f * p->opacity,
			p->opacity };

	return p->linear ? change_dot(d, true) : d;
}

/** Blend a picture with one below it. */
static void do_blend(const char *mode, const struct picture *below,
		struct picture *out)
{
	bool normal = mode[0] == '\0' || strcmp(mode, "normal") == 0;
	int i, k;

	for (i = 0; i < out->w * out->h; i++) {
		struct dot s = out->dot[i], b = below->dot[i];
		float above[3] = { s.r, s.g, s.b }, under[3] = { b.r, b.g,
				b.b }, v[3];

		for (k = 0; k < 3; k++)
			v[k] = above[k] + under[k] * (1 - s.a);
		if (normal == false && s.a > 0 && b.a > 0) {
			for (k = 0; k < 3; k++) {
				v[k] -= above[k] * b.a;
				above[k] /= s.a;
				under[k] /= b.a;
			}
			picture_blend(mode, under, above);
			for (k = 0; k < 3; k++)
				v[k] += above[k] * s.a * b.a;
		}
		out->dot[i] = fit(v[0], v[1], v[2], s.a + b.a * (1 - s.a));
	}
}

/** Change the colours with a matrix of 20 numbers. */
static void do_matrix(const struct svgtiny_primitive *p, struct picture *out)
{
	float m[20] = { 1, 0, 0, 0, 0, 0, 1, 0, 0, 0, 0, 0, 1, 0, 0, 0, 0, 0,
			1, 0 }, hues[9], v;
	int i, k;

	if (strcmp(p->mode, "luminanceToAlpha") == 0) {
		memset(m, 0, sizeof(m));
		m[15] = 0.2126f;
		m[16] = 0.7152f;
		m[17] = 0.0722f;
	} else if (strcmp(p->mode, "saturate") == 0 ||
			strcmp(p->mode, "hueRotate") == 0) {
		bool turn = p->mode[0] == 'h';

		if (p->value_count > 1)
			return;
		v = p->value_count == 0 ? (turn ? 0 : 1) : p->values[0];
		if (turn) {
			picture_hue_matrix(v * (float) M_PI / 180, hues);
		} else {
			const float grey[3] = { 0.213f, 0.715f, 0.072f };

			for (i = 0; i < 9; i++)
				hues[i] = grey[i % 3] * (1 - v) + (i % 4 ==
						0 ? v : 0);
		}
		for (i = 0; i < 9; i++)
			m[i / 3 * 5 + i % 3] = hues[i];
	} else if (p->value_count == 20) {
		memcpy(m, p->values, sizeof(m));
	} else {
		return;
	}
	for (i = 0; i < out->w * out->h; i++) {
		struct dot d = out->dot[i];
		float in[4] = { 0, 0, 0, d.a }, to[4];

		if (d.a > 0) {
			in[0] = d.r / d.a;
			in[1] = d.g / d.a;
			in[2] = d.b / d.a;
		}
		for (k = 0; k < 4; k++) {
			v = m[k * 5] * in[0] + m[k * 5 + 1] * in[1] +
					m[k * 5 + 2] * in[2] + m[k * 5 + 3] *
					in[3] + m[k * 5 + 4];
			to[k] = max(0.f, min(v, 1.f));
		}
		out->dot[i] = fit(to[0] * to[3], to[1] * to[3], to[2] * to[3],
				to[3]);
	}
}

/** Use the function for one part of the colours. */
static float transfer(const struct svgtiny_transfer *t, float v)
{
	int n = t->count, k;

	switch (t->type) {
	case 't':
		if (n == 0)
			return v;
		if (n == 1 || v >= 1)
			return max(0.f, min(t->table[n - 1], 1.f));
		k = v * (n - 1);
		v = t->table[k] + (v * (n - 1) - k) * (t->table[k + 1] -
				t->table[k]);
		break;
	case 'd':
		if (n == 0)
			return v;
		k = min((int) (v * n), n - 1);
		v = t->table[k];
		break;
	case 'l':
		v = t->slope * v + t->intercept;
		break;
	case 'g':
		v = t->amplitude * powf(v, t->exponent) + t->offset;
		break;
	default:
		break;
	}
	return max(0.f, min(v, 1.f));
}

/** Use the functions for the parts of the colours. */
static void do_transfer(const struct svgtiny_primitive *p,
		struct picture *out)
{
	int i;

	for (i = 0; i < out->w * out->h; i++) {
		struct dot d = out->dot[i];
		float k = d.a > 0 ? 1 / d.a : 0, a;

		a = transfer(&p->transfer[3], d.a);
		if (a <= 0) {
			out->dot[i] = (struct dot) { 0, 0, 0, 0 };
			continue;
		}
		out->dot[i] = fit(transfer(&p->transfer[0], d.r * k) * a,
				transfer(&p->transfer[1], d.g * k) * a,
				transfer(&p->transfer[2], d.b * k) * a, a);
	}
}

/** Put two pictures together. */
static void do_composite(const struct svgtiny_primitive *p,
		const struct picture *other, struct picture *out)
{
	const float *k = p->v;
	char mode = p->mode[0] == '\0' ? 'o' : p->mode[0];
	int i;

	for (i = 0; i < out->w * out->h; i++) {
		struct dot s = out->dot[i], b = other->dot[i];
		float fs, fb;

		if (mode == 'a') {
			out->dot[i] = fit(
				k[0] * s.r * b.r + k[1] * s.r + k[2] * b.r +
				k[3],
				k[0] * s.g * b.g + k[1] * s.g + k[2] * b.g +
				k[3],
				k[0] * s.b * b.b + k[1] * s.b + k[2] * b.b +
				k[3],
				k[0] * s.a * b.a + k[1] * s.a + k[2] * b.a +
				k[3]);
			continue;
		}
		fs = 1;
		fb = 1 - s.a;
		if (mode == 'i') {
			fs = b.a;
			fb = 0;
		} else if (mode == 'x') {
			fs = 1 - b.a;
		} else if (mode == 'l') {
			fb = 1;
		} else if (mode == 'o' && p->mode[1] == 'u') {
			fs = 1 - b.a;
			fb = 0;
		} else if (strcmp(p->mode, "atop") == 0) {
			fs = b.a;
		}
		out->dot[i] = fit(s.r * fs + b.r * fb, s.g * fs + b.g * fb,
				s.b * fs + b.b * fb, s.a * fs + b.a * fb);
	}
}

/** Get a pixel, with a rule for places outside of an area. */
static struct dot dot_at(const struct picture *p, const struct rect *r, int x,
		int y, char edge)
{
	struct dot none = { 0, 0, 0, 0 };

	if (x < r->x0 || y < r->y0 || x >= r->x1 || y >= r->y1) {
		if (edge == 'n' || r->x0 >= r->x1 || r->y0 >= r->y1)
			return none;
		if (edge == 'w') {
			int w = r->x1 - r->x0, h = r->y1 - r->y0;

			x = r->x0 + ((x - r->x0) % w + w) % w;
			y = r->y0 + ((y - r->y0) % h + h) % h;
		} else {
			x = max(r->x0, min(x, r->x1 - 1));
			y = max(r->y0, min(y, r->y1 - 1));
		}
	}
	return p->dot[y * p->w + x];
}

/** Mix each pixel with those around it. */
static void do_convolve(const struct svgtiny_primitive *p,
		const struct result *in, struct result *out)
{
	const struct rect *r = &out->part;
	char edge = p->mode[0] == '\0' ? 'd' : p->mode[0];
	int x, y, i, k;

	for (y = r->y0; y < r->y1 && p->n[0] > 0; y++) {
		for (x = r->x0; x < r->x1; x++) {
			struct dot sum = { 0, 0, 0, 0 }, own;
			float a, bias = p->v[1], part = 1 / p->v[0];

			own = in->p.dot[y * in->p.w + x];
			for (i = 0; i < p->n[1]; i++) {
				for (k = 0; k < p->n[0]; k++) {
					struct dot d = dot_at(&in->p, &in->part,
							x - p->n[2] + k, y -
							p->n[3] + i, edge);
					float m = p->values[(p->n[1] - i - 1) *
							p->n[0] + p->n[0] - k -
							1];

					if (p->keep_alpha && d.a > 0)
						m /= d.a;
					sum.r += d.r * m;
					sum.g += d.g * m;
					sum.b += d.b * m;
					sum.a += d.a * m;
				}
			}
			if (p->keep_alpha) {
				a = own.a;
				sum = fit(sum.r * part + bias, sum.g * part +
						bias, sum.b * part + bias, 1);
				out->p.dot[y * out->p.w + x] = (struct dot) {
						sum.r * a, sum.g * a,
						sum.b * a, a };
				continue;
			}
			a = max(0.f, min(sum.a * part + bias, 1.f));
			out->p.dot[y * out->p.w + x] = fit(sum.r * part +
					bias * a, sum.g * part + bias * a,
					sum.b * part + bias * a, a);
		}
	}
	if (p->n[0] <= 0)
		memset(out->p.dot, 0, sizeof(*out->p.dot) * out->p.w *
				out->p.h);
}

/** Get the direction that a surface made of the alpha looks to. */
static void find_normal(const struct result *in, int x, int y, float height,
		float n[3])
{
	const struct rect *r = &in->part;
	const struct dot *d = in->p.dot;
	int w = in->p.w, i;
	int left = x > r->x0 ? x - 1 : x, right = x + 1 < r->x1 ? x + 1 : x;
	int up = y > r->y0 ? y - 1 : y, down = y + 1 < r->y1 ? y + 1 : y;
	float dx = 0, dy = 0, wx = 0, wy = 0, part, length;

	for (i = -1; i <= 1; i++) {
		part = i == 0 ? 2 : 1;
		if (y + i >= r->y0 && y + i < r->y1) {
			dx += part * (d[(y + i) * w + right].a -
					d[(y + i) * w + left].a);
			wx += part;
		}
		if (x + i >= r->x0 && x + i < r->x1) {
			dy += part * (d[down * w + x + i].a -
					d[up * w + x + i].a);
			wy += part;
		}
	}
	if (right > left)
		n[0] = -height * dx / wx * (right - left == 2 ? 1 : 2);
	else
		n[0] = 0;
	if (down > up)
		n[1] = -height * dy / wy * (down - up == 2 ? 1 : 2);
	else
		n[1] = 0;
	length = sqrtf(n[0] * n[0] + n[1] * n[1] + 1);
	n[0] /= length;
	n[1] /= length;
	n[2] = 1 / length;
}

/** Make the length of a direction 1. */
static void make_unit(float v[3])
{
	float length = sqrtf(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
	int i;

	for (i = 0; i < 3 && length > 0; i++)
		v[i] /= length;
}

/** Get a place of a light in the picture. */
static void light_place(const struct work *w, const float *v, float out[3])
{
	const struct svg_filter_place *at = w->place;
	bool in_box = w->f->primitives_in_box;
	float x = v[0], y = v[1], z = v[2];

	if (in_box) {
		x = at->box[0] + x * at->box[2];
		y = at->box[1] + y * at->box[3];
		z *= sqrtf((at->box[2] * at->box[2] + at->box[3] *
				at->box[3]) / 2);
	}
	out[0] = x * at->sx + at->tx;
	out[1] = y * at->sy + at->ty;
	out[2] = z * (at->sx + at->sy) / 2;
}

/** Light the surface that the alpha of a picture makes. */
static void do_light(const struct work *w, const struct svgtiny_primitive *p,
		const struct result *in, struct result *out)
{
	const struct rect *r = &out->part;
	bool shine = p->type == svgtiny_FE_SPECULAR_LIGHTING;
	struct dot colour = own_colour(p);
	float scale = (w->place->sx + w->place->sy) / 2;
	float height = p->v[0] * scale, from[3] = { 0, 0, 0 }, to[3];
	float l[3] = { 0, 0, 0 }, s[3] = { 0, 0, 0 }, n[3], k, part, cone = -1;
	const float *v = p->v + 4;
	int x, y, i;

	if (p->v[3] == 'd') {
		l[0] = cosf(v[0] * (float) M_PI / 180) *
				cosf(v[1] * (float) M_PI / 180);
		l[1] = sinf(v[0] * (float) M_PI / 180) *
				cosf(v[1] * (float) M_PI / 180);
		l[2] = sinf(v[1] * (float) M_PI / 180);
	} else {
		light_place(w, v, from);
	}
	if (p->v[3] == 's') {
		light_place(w, v + 3, to);
		for (i = 0; i < 3; i++)
			s[i] = to[i] - from[i];
		make_unit(s);
		if (isfinite(v[7]))
			cone = cosf(min(fabsf(v[7]), 90.f) * (float) M_PI /
					180);
	}
	if (p->v[3] == 0 || p->v[1] < 0) {
		fill(&out->p, (struct dot) { 0, 0, 0, shine ? 0 : 1 });
		return;
	}
	for (y = r->y0; y < r->y1; y++) {
		for (x = r->x0; x < r->x1; x++) {
			float a = in->p.dot[y * in->p.w + x].a;

			find_normal(in, x, y, height, n);
			if (p->v[3] != 'd') {
				l[0] = from[0] - x - 0.5f;
				l[1] = from[1] - y - 0.5f;
				l[2] = from[2] - height * a;
				make_unit(l);
			}
			part = 1;
			if (p->v[3] == 's') {
				k = -(l[0] * s[0] + l[1] * s[1] + l[2] * s[2]);
				part = k <= 0 || k < cone ? 0 :
						powf(k, max(v[6], 0.f));
			}
			if (shine) {
				float h[3] = { l[0], l[1], l[2] + 1 };

				make_unit(h);
				k = n[0] * h[0] + n[1] * h[1] + n[2] * h[2];
				k = k <= 0 ? 0 : p->v[1] * powf(k, p->v[2]);
			} else {
				k = p->v[1] * max(0.f, n[0] * l[0] + n[1] *
						l[1] + n[2] * l[2]);
			}
			k *= part;
			a = !shine ? 1 : min(1.f, k * max(colour.r,
					max(colour.g, colour.b)));
			out->p.dot[y * out->p.w + x] = fit(colour.r * k,
					colour.g * k, colour.b * k, a);
		}
	}
}

/** Get a part of a colour, not multiplied by the opacity. */
static float channel(const struct dot *d, int which)
{
	float v = which == 0 ? d->r : which == 1 ? d->g : d->b;

	return which == 3 ? d->a : d->a > 0 ? v / d->a : 0;
}

/** Move pixels by distances that are in another picture. */
static void do_displace(const struct work *w,
		const struct svgtiny_primitive *p, const struct result *in,
		const struct picture *map, struct result *out)
{
	const struct rect *r = &out->part;
	float kx = p->v[0] * w->place->sx, ky = p->v[0] * w->place->sy;
	int x, y;

	if (w->f->primitives_in_box) {
		kx *= w->place->box[2];
		ky *= w->place->box[3];
	}
	for (y = r->y0; y < r->y1; y++) {
		for (x = r->x0; x < r->x1; x++) {
			const struct dot *d = &map->dot[y * map->w + x];
			float dx = kx * (channel(d, p->n[0]) - 0.5f);
			float dy = ky * (channel(d, p->n[1]) - 0.5f);

			if (d->a <= 0)
				dx = dy = 0;
			out->p.dot[y * out->p.w + x] = dot_at(&in->p,
					&in->part, floorf(x + 0.5f + dx),
					floorf(y + 0.5f + dy), 'n');
		}
	}
}

/** Take the largest or huesest values in a line of pixels. */
static void spread_line(struct dot *line, int step, int count, int radius,
		bool largest, struct dot *copy)
{
	static const struct dot clear = { 0, 0, 0, 0 };
	int i, k, part;

	for (i = 0; i < count; i++)
		copy[i] = line[i * step];
	for (i = 0; i < count; i++) {
		float v[4];

		for (k = max(-1, i - radius); k <= min(count, i + radius);
				k++) {
			const float *d = (const float *) (k < 0 || k == count ?
					&clear : &copy[k]);

			for (part = 0; part < 4; part++)
				if (k == max(-1, i - radius) || (largest ?
						d[part] > v[part] :
						d[part] < v[part]))
					v[part] = d[part];
		}
		line[i * step] = (struct dot) { v[0], v[1], v[2], v[3] };
	}
}

/** Make shapes thicker or thinner. */
static void do_spread(const struct work *w, const struct svgtiny_primitive *p,
		struct picture *out)
{
	float kx = w->place->sx, ky = w->place->sy;
	bool largest = strcmp(p->mode, "dilate") == 0;
	struct dot *copy;
	int i, rx, ry;

	if (w->f->primitives_in_box) {
		kx *= w->place->box[2];
		ky *= w->place->box[3];
	}
	if (p->v[0] < 0 || p->v[1] < 0 || (p->v[0] == 0 && p->v[1] == 0))
		return;
	rx = min(p->v[0] * kx, 1000.f);
	ry = min(p->v[1] * ky, 1000.f);
	copy = malloc(sizeof(*copy) * max(out->w, out->h));
	for (i = 0; i < out->h && copy != NULL && rx > 0; i++)
		spread_line(out->dot + i * out->w, 1, out->w, rx, largest,
				copy);
	for (i = 0; i < out->w && copy != NULL && ry > 0; i++)
		spread_line(out->dot + i, out->w, out->h, ry, largest, copy);
	free(copy);
}

/** Repeat a part of a picture. */
static void do_tile(const struct result *in, struct result *out)
{
	const struct rect *r = &out->part;
	int w = lroundf(in->exact[2]), h = lroundf(in->exact[3]), x, y;
	int left = lroundf(in->exact[0]), top = lroundf(in->exact[1]);

	for (y = r->y0; y < r->y1 && w > 0 && h > 0; y++) {
		for (x = r->x0; x < r->x1; x++) {
			int px = left + ((x - left) % w + w) % w;
			int py = top + ((y - top) % h + h) % h;

			if (px >= 0 && py >= 0 && px < in->p.w && py < in->p.h)
				out->p.dot[y * out->p.w + x] = in->p.dot[py *
						in->p.w + px];
		}
	}
}

/** Numbers for the noise */
struct noise {
	int place[514];
	float gradient[4][514][2];
};

/** Get the next number of the generator of the specification. */
static long next_random(long seed)
{
	long v = 16807 * (seed % 127773) - 2836 * (seed / 127773);

	return v <= 0 ? v + 2147483647 : v;
}

/** Fill the tables for the noise, as the specification does it. */
static void start_noise(struct noise *n, long seed)
{
	int i, j, k, c;
	float s;

	if (seed <= 0)
		seed = -(seed % 2147483646) + 1;
	if (seed > 2147483646)
		seed = 2147483646;
	for (k = 0; k < 4; k++) {
		for (i = 0; i < 256; i++) {
			n->place[i] = i;
			for (j = 0; j < 2; j++) {
				seed = next_random(seed);
				n->gradient[k][i][j] = (float) ((seed % 512) -
						256) / 256;
			}
			s = hypotf(n->gradient[k][i][0], n->gradient[k][i][1]);
			n->gradient[k][i][0] /= s;
			n->gradient[k][i][1] /= s;
		}
	}
	for (i = 255; i > 0; i--) {
		k = n->place[i];
		seed = next_random(seed);
		j = seed % 256;
		n->place[i] = n->place[j];
		n->place[j] = k;
	}
	for (i = 0; i < 258; i++) {
		n->place[256 + i] = n->place[i];
		for (k = 0; k < 4; k++)
			for (c = 0; c < 2; c++)
				n->gradient[k][256 + i][c] =
						n->gradient[k][i][c];
	}
}

/** Where the noise repeats */
struct stitch {
	int width, height, wrap_x, wrap_y;
};

/** Get the noise at a place. */
static float noise_at(const struct noise *n, int part, float x, float y,
		const struct stitch *stitch)
{
	float t = x + 4096, rx0, rx1, ry0, ry1, sx, sy, a, b, u, v;
	int bx0 = (int) t, bx1 = bx0 + 1, by0, by1, i, j;
	const float (*g)[2] = n->gradient[part];

	rx0 = t - (int) t;
	rx1 = rx0 - 1;
	t = y + 4096;
	by0 = (int) t;
	by1 = by0 + 1;
	ry0 = t - (int) t;
	ry1 = ry0 - 1;
	if (stitch != NULL) {
		if (bx0 >= stitch->wrap_x)
			bx0 -= stitch->width;
		if (bx1 >= stitch->wrap_x)
			bx1 -= stitch->width;
		if (by0 >= stitch->wrap_y)
			by0 -= stitch->height;
		if (by1 >= stitch->wrap_y)
			by1 -= stitch->height;
	}
	bx0 &= 255;
	bx1 &= 255;
	by0 &= 255;
	by1 &= 255;
	i = n->place[bx0];
	j = n->place[bx1];
	sx = rx0 * rx0 * (3 - 2 * rx0);
	sy = ry0 * ry0 * (3 - 2 * ry0);
	u = rx0 * g[n->place[i + by0]][0] + ry0 * g[n->place[i + by0]][1];
	v = rx1 * g[n->place[j + by0]][0] + ry0 * g[n->place[j + by0]][1];
	a = u + sx * (v - u);
	u = rx0 * g[n->place[i + by1]][0] + ry1 * g[n->place[i + by1]][1];
	v = rx1 * g[n->place[j + by1]][0] + ry1 * g[n->place[j + by1]][1];
	b = u + sx * (v - u);
	return a + sy * (b - a);
}

/** Change a frequency so that whole waves fit in a length. */
static float fit_waves(float frequency, float length)
{
	float low, high;

	if (frequency == 0 || length <= 0)
		return frequency;
	low = floorf(length * frequency) / length;
	high = ceilf(length * frequency) / length;
	return low > 0 && frequency / low < high / frequency ? low : high;
}

/** Fill a picture with noise. */
static void do_noise(const struct work *w, const struct svgtiny_primitive *p,
		struct result *out)
{
	const struct svg_filter_place *at = w->place;
	const struct rect *r = &out->part;
	bool sum = strcmp(p->mode, "fractalNoise") == 0;
	int octaves = max(0.f, min(p->v[2], 9.f)), x, y, i, k;
	float fx = p->v[0], fy = p->v[1], c[4], ratio, vx, vy, v;
	struct stitch first = { 0, 0, 0, 0 }, s;
	struct noise *n = malloc(sizeof(*n));
	float left = (out->exact[0] - at->tx) / at->sx;
	float top = (out->exact[1] - at->ty) / at->sy;

	if (n == NULL)
		return;
	if (fx < 0 || fy < 0)
		fx = fy = 0;
	start_noise(n, max(-2e9f, min(p->v[3], 2e9f)));
	if (p->v[4] != 0) {
		fx = fit_waves(fx, out->exact[2] / at->sx);
		fy = fit_waves(fy, out->exact[3] / at->sy);
		first.width = lroundf(out->exact[2] / at->sx * fx);
		first.wrap_x = left * fx + 4096 + first.width;
		first.height = lroundf(out->exact[3] / at->sy * fy);
		first.wrap_y = top * fy + 4096 + first.height;
	}
	for (y = r->y0; y < r->y1; y++) {
		for (x = r->x0; x < r->x1; x++) {
			for (i = 0; i < 4; i++) {
				vx = (x + 0.5f - at->tx) / at->sx * fx;
				vy = (y + 0.5f - at->ty) / at->sy * fy;
				s = first;
				c[i] = 0;
				ratio = 1;
				for (k = 0; k < octaves; k++) {
					v = noise_at(n, i, vx, vy, p->v[4] !=
							0 ? &s : NULL);
					c[i] += (sum ? v : fabsf(v)) / ratio;
					vx *= 2;
					vy *= 2;
					ratio *= 2;
					s.width *= 2;
					s.wrap_x = 2 * s.wrap_x - 4096;
					s.height *= 2;
					s.wrap_y = 2 * s.wrap_y - 4096;
				}
				if (sum)
					c[i] = (c[i] + 1) / 2;
				c[i] = max(0.f, min(c[i], 1.f));
			}
			out->p.dot[y * out->p.w + x] = (struct dot) {
					c[0] * c[3], c[1] * c[3],
					c[2] * c[3], c[3] };
		}
	}
	free(n);
}

/** Copy a picture to another place. */
static void move_picture(const struct picture *in, int dx, int dy,
		struct picture *out)
{
	int y, from = max(0, -dx), count = in->w - abs(dx);

	for (y = max(0, dy); y < min(in->h, in->h + dy) && count > 0; y++)
		memcpy(out->dot + (size_t) y * out->w + max(0, dx), in->dot +
				(size_t) (y - dy) * in->w + from, count *
				sizeof(*in->dot));
}

/** Copy the pixels of an input. */
static void copy_input(struct result *out, const struct result *in)
{
	memcpy(out->p.dot, in->p.dot, sizeof(*in->p.dot) * in->p.w * in->p.h);
}

/** Get how a blur sees what is outside of its input. */
static enum picture_edge edge_of(const char *mode)
{
	return strcmp(mode, "duplicate") == 0 ? PICTURE_DUPLICATE :
			strcmp(mode, "wrap") == 0 ? PICTURE_WRAP :
			PICTURE_CLEAR;
}

/** Work out one primitive. */
static bool do_primitive(struct work *w, const struct svgtiny_primitive *p,
		struct result *out)
{
	const struct svg_filter_place *at = w->place;
	struct result *in = NULL, *in2 = NULL;
	float kx = at->sx, ky = at->sy, x, y;
	unsigned int i;

	out->p = w->graphic.p;
	out->linear = p->linear;
	out->secret = p->current;
	out->p.dot = calloc((size_t) out->p.w * out->p.h, sizeof(*out->p.dot));
	if (out->p.dot == NULL)
		return false;
	find_part(w, p, out);
	if (w->f->primitives_in_box) {
		kx *= at->box[2];
		ky *= at->box[3];
	}
	if (p->type != svgtiny_FE_FLOOD && p->type != svgtiny_FE_IMAGE &&
			p->type != svgtiny_FE_TURBULENCE &&
			p->type != svgtiny_FE_MERGE) {
		in = input_of(w, p->in, p->linear);
		if (in->p.dot == NULL)
			return false;
		out->secret |= in->secret;
	}
	if (p->type == svgtiny_FE_BLEND || p->type == svgtiny_FE_COMPOSITE ||
			p->type == svgtiny_FE_DISPLACEMENT_MAP) {
		in2 = input_of(w, p->in2, p->linear);
		if (in2->p.dot == NULL)
			return false;
		out->secret |= in2->secret;
		in = input_of(w, p->in, p->linear);
	}
	switch (p->type) {
	case svgtiny_FE_BLEND:
		copy_input(out, in);
		do_blend(p->mode, &in2->p, &out->p);
		break;
	case svgtiny_FE_COLOR_MATRIX:
		copy_input(out, in);
		do_matrix(p, &out->p);
		break;
	case svgtiny_FE_COMPONENT_TRANSFER:
		copy_input(out, in);
		do_transfer(p, &out->p);
		break;
	case svgtiny_FE_COMPOSITE:
		copy_input(out, in);
		do_composite(p, &in2->p, &out->p);
		break;
	case svgtiny_FE_CONVOLVE_MATRIX:
		do_convolve(p, in, out);
		break;
	case svgtiny_FE_DIFFUSE_LIGHTING:
	case svgtiny_FE_SPECULAR_LIGHTING:
		do_light(w, p, in, out);
		break;
	case svgtiny_FE_DISPLACEMENT_MAP:
		if (in2->secret)
			copy_input(out, in);
		else
			do_displace(w, p, in, &in2->p, out);
		break;
	case svgtiny_FE_DROP_SHADOW:
		copy_input(out, in);
		picture_shadow(&out->p, own_colour(p), p->v[0] * kx,
				p->v[1] * ky, max(p->v[2] * kx, 0.f),
				max(p->v[3] * ky, 0.f));
		break;
	case svgtiny_FE_FLOOD:
		fill(&out->p, own_colour(p));
		break;
	case svgtiny_FE_GAUSSIAN_BLUR:
		copy_input(out, in);
		if (p->v[0] >= 0 && p->v[1] >= 0)
			picture_blur(&out->p, p->v[0] * kx, p->v[1] * ky,
					edge_of(p->mode));
		break;
	case svgtiny_FE_IMAGE:
		out->linear = false;
		if (at->image != NULL)
			at->image(at, p, out->exact, &out->part, &out->p);
		break;
	case svgtiny_FE_MERGE:
		for (i = 0; i < p->merge_count; i++) {
			struct picture below = out->p;

			in = input_of(w, p->merge[i], p->linear);
			if (in->p.dot == NULL)
				return false;
			out->secret |= in->secret;
			below.dot = malloc(sizeof(*below.dot) * below.w *
					below.h);
			if (below.dot == NULL)
				return false;
			memcpy(below.dot, out->p.dot, sizeof(*below.dot) *
					below.w * below.h);
			copy_input(out, in);
			picture_put_above(&out->p, &below);
			free(below.dot);
		}
		break;
	case svgtiny_FE_MORPHOLOGY:
		copy_input(out, in);
		do_spread(w, p, &out->p);
		break;
	case svgtiny_FE_OFFSET:
		x = roundf(p->v[0] * kx);
		y = roundf(p->v[1] * ky);
		if (fabsf(x) < 1e6f && fabsf(y) < 1e6f)
			move_picture(&in->p, x, y, &out->p);
		break;
	case svgtiny_FE_TILE:
		do_tile(in, out);
		break;
	case svgtiny_FE_TURBULENCE:
		do_noise(w, p, out);
		break;
	}
	cut_to(&out->p, &out->part);
	return true;
}

/* exported function documented in image/svg_filter.h */
void svg_filter_apply(const struct svgtiny_filter *f,
		struct svg_filter_place *place, struct picture *p)
{
	struct work w = { .f = f, .place = place };
	struct rect region;
	unsigned int i;
	bool ok;

	if (f->count == 0 || p->w <= 0 || p->h <= 0) {
		memset(p->dot, 0, sizeof(*p->dot) * p->w * p->h);
		return;
	}
	place->in_box = f->primitives_in_box;
	find_region(f, place, w.region);
	region = pixels_of(w.region, p);
	w.graphic.p = *p;
	w.graphic.part = region;
	w.graphic.secret = w.alpha.secret = place->secret;
	memcpy(w.graphic.exact, w.region, sizeof(w.region));
	cut_to(p, &region);
	w.result = calloc(f->count, sizeof(*w.result));
	ok = w.result != NULL;
	for (i = 0; i < f->count && ok; i++)
		ok = do_primitive(&w, &f->primitive[i], &w.result[i]);
	if (ok) {
		change_colours(&w.result[f->count - 1], false);
		memcpy(p->dot, w.result[f->count - 1].p.dot, sizeof(*p->dot) *
				p->w * p->h);
		cut_to(p, &region);
	} else {
		change_colours(&w.graphic, false);
	}
	if (ok)
		place->secret = w.result[f->count - 1].secret;
	for (i = 0; w.result != NULL && i < f->count; i++)
		free(w.result[i].p.dot);
	free(w.result);
	free(w.alpha.p.dot);
	free(w.nothing.p.dot);
}

/* exported function documented in image/svg_filter.h */
float svg_filter_reach(const struct svgtiny_filter *f,
		const struct svg_filter_place *place)
{
	const struct svgtiny_primitive *p;
	float reach = 0, kx = place->sx, ky = place->sy, part[4];
	unsigned int i;

	find_region(f, place, part);

	if (f->primitives_in_box) {
		kx *= place->box[2];
		ky *= place->box[3];
	}
	for (i = 0; i < f->count; i++) {
		p = &f->primitive[i];
		switch (p->type) {
		case svgtiny_FE_OFFSET:
		case svgtiny_FE_MORPHOLOGY:
			reach += max(fabsf(p->v[0] * kx), fabsf(p->v[1] * ky));
			break;
		case svgtiny_FE_GAUSSIAN_BLUR:
			reach += 3 * max(p->v[0] * kx, p->v[1] * ky);
			break;
		case svgtiny_FE_DROP_SHADOW:
			reach += max(fabsf(p->v[0] * kx), fabsf(p->v[1] * ky)) +
					3 * max(p->v[2] * kx, p->v[3] * ky);
			break;
		case svgtiny_FE_DISPLACEMENT_MAP:
			reach += fabsf(p->v[0]) * max(kx, ky) / 2;
			break;
		case svgtiny_FE_CONVOLVE_MATRIX:
			reach += max(p->n[0], p->n[1]);
			break;
		case svgtiny_FE_TILE:
			reach += max(part[2], part[3]);
			break;
		default:
			break;
		}
	}
	return reach;
}

/** Read a number of a filter function with its unit. */
static float read_number(const struct svgtiny_filtering *f, const char **s,
		float usual)
{
	static const struct {
		const char *name;
		float k;
	} units[] = { { "%", 0.01f }, { "deg", M_PI / 180 },
			{ "grad", M_PI / 200 }, { "turn", 2 * M_PI },
			{ "em", 0 }, { "rem", 0 }, { "ex", 0 },
			{ "in", 96 }, { "cm", 96 / 2.54f },
			{ "mm", 96 / 25.4f }, { "pt", 96 / 72.f },
			{ "pc", 16 } };
	size_t i, length;
	char *end;
	float v;

	*s += strspn(*s, " \t\r\n,");
	v = strtof(*s, &end);
	if (end == *s)
		return usual;
	length = strcspn(end, " ),\t\r\n");
	for (i = 0; i < sizeof(units) / sizeof(*units); i++)
		if (strlen(units[i].name) == length && strncmp(end,
				units[i].name, length) == 0)
			v *= units[i].k > 0 ? units[i].k : units[i].name[1] ==
					'x' ? f->font_size / 2 : f->font_size;
	*s = end + length;
	return v;
}

/** Read the shadow of a filter function and draw it. */
static float do_shadow(const struct svgtiny_filtering *f,
		const struct svg_filter_place *at, const char *s,
		struct picture *p)
{
	uint32_t colour = 0xff000000 | svgtiny_RED(f->colour) << 16 |
			svgtiny_GREEN(f->colour) << 8 |
			svgtiny_BLUE(f->colour);
	float v[3];
	char text[64];
	size_t length;
	int i, n = 0;

	while (*s != '\0' && *s != ')') {
		s += strspn(s, " \t\r\n");
		if (strchr("0123456789.-+", *s) != NULL && *s != '\0') {
			v[min(n, 2)] = read_number(f, &s, 0);
			n++;
			continue;
		}
		length = strcspn(s, " \t\r\n()");
		if (s[length] == '(')
			length += strcspn(s + length, ")") + 1;
		if (length > 0 && length < sizeof(text)) {
			memcpy(text, s, length);
			text[length] = '\0';
			nscss_parse_colour(text, &colour);
		}
		s += min(length, strlen(s));
		if (length == 0)
			break;
	}
	for (i = n; i < 3; i++)
		v[i] = 0;
	if (p != NULL)
		picture_shadow(p, picture_colour(colour), v[0] * at->sx,
				v[1] * at->sy, v[2] * at->sx, v[2] * at->sy);
	return max(fabsf(v[0] * at->sx), fabsf(v[1] * at->sy)) + 3 * v[2] *
			max(at->sx, at->sy);
}

/* exported function documented in image/svg_filter.h */
float svg_filter_group(const struct svgtiny_filtering *f,
		struct svg_filter_place *place, struct picture *p)
{
	const char *s = f->text, *name;
	unsigned int url = 0;
	float reach = 0, v;
	bool usual_zero;

	while (*(s += strspn(s, " \t\r\n")) != '\0') {
		name = s;
		s += strcspn(s, "(");
		if (*s == '\0')
			break;
		s++;
		if (strncmp(name, "url", 3) == 0) {
			if (url < f->count && f->filter[url] != NULL) {
				reach += svg_filter_reach(f->filter[url],
						place);
				if (p != NULL)
					svg_filter_apply(f->filter[url], place,
							p);
			}
			url++;
			if (*s == '"')
				s += strcspn(s + 1, "\"") + 1;
		} else if (strncmp(name, "drop", 4) == 0) {
			reach += do_shadow(f, place, s, p);
			if (strchr("0123456789", *s) != NULL || strncasecmp(s,
					"current", 7) == 0)
				place->secret = true;
			while (*s != '\0' && *s != ')') {
				s += strcspn(s, "()");
				if (*s == '(')
					s += strcspn(s, ")") + 1;
			}
		} else if (strncmp(name, "blur", 4) == 0) {
			v = max(read_number(f, &s, 0), 0.f);
			reach += 3 * v * max(place->sx, place->sy);
			if (p != NULL)
				picture_blur(p, v * place->sx, v * place->sy,
						PICTURE_CLEAR);
		} else {
			usual_zero = strncmp(name, "hue", 3) == 0;
			v = read_number(f, &s, usual_zero ? 0 : 1);
			if (strncmp(name, "invert", 6) == 0 || strncmp(name,
					"opacity", 7) == 0 || strncmp(name,
					"grayscale", 9) == 0 || strncmp(name,
					"sepia", 5) == 0)
				v = min(v, 1.f);
			if (p != NULL)
				picture_function(p, name, usual_zero ? v :
						max(v, 0.f));
		}
		s += strcspn(s, ")");
		if (*s == ')')
			s++;
	}
	return reach;
}
