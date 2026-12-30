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
 * Changes of pictures with exact colours.
 */

#include <math.h>
#include <stdbool.h>
#include <stdlib.h>
#include <string.h>

#include "utils/utils.h"
#include "html/picture.h"

/* exported function documented in html/picture.h */
struct dot picture_colour(uint32_t colour)
{
	float a = (colour >> 24) / 255.f;

	return (struct dot) { (colour >> 16 & 255) / 255.f * a,
			(colour >> 8 & 255) / 255.f * a,
			(colour & 255) / 255.f * a, a };
}

/** Get the pixel that is seen at a place outside of a line, -1 for none. */
static int outside(int i, int count, enum picture_edge edge)
{
	switch (edge) {
	case PICTURE_DUPLICATE:
		return i < 0 ? 0 : i >= count ? count - 1 : i;
	case PICTURE_WRAP:
		i %= count;
		return i < 0 ? i + count : i;
	case PICTURE_MIRROR:
		i %= 2 * count;
		if (i < 0)
			i += 2 * count;
		return i < count ? i : 2 * count - 1 - i;
	default:
		return i < 0 || i >= count ? -1 : i;
	}
}

/** Blur of which a picture can be made smaller first */
#define SHRINK_BLUR 8
/** How many times smaller it gets */
#define SHRINK 4

/**
 * Blur a line of pixels with a box.
 *
 * \param from   the line
 * \param to     gets the result
 * \param count  number of pixels
 * \param size   width of the box
 * \param shift  how much the box is moved
 * \param edge   what is outside of the line
 */
static void blur_line(const dot_vector *from, dot_vector *to, int count,
		int size, int shift, enum picture_edge edge)
{
	int i, k, before = size / 2 - shift, after = size - 1 - before;
	dot_vector sum = { 0, 0, 0, 0 };
	float part = 1.f / size;

	for (i = edge == PICTURE_CLEAR ? 0 : -before; i < after; i++) {
		k = i >= 0 && i < count ? i : outside(i, count, edge);
		if (k >= 0)
			sum += from[k];
	}
	for (i = 0; i < count; i++) {
		k = i + after < count ? i + after :
				outside(i + after, count, edge);
		if (k >= 0)
			sum += from[k];
		to[i] = sum * part;
		k = i >= before ? i - before : outside(i - before, count,
				edge);
		if (k >= 0)
			sum -= from[k];
	}
}

/** Blur a picture in one direction. Three boxes are nearly the right curve. */
static void blur_lines(struct picture *p, float sigma, bool down,
		enum picture_edge edge, dot_vector *copy)
{
	int size = floorf(min(sigma, 4000.f) * 3 * sqrtf(2 * (float) M_PI) /
			4 + .5f);
	int i, k, lines = down ? p->w : p->h, count = down ? p->h : p->w;
	int step = down ? p->w : 1;
	bool even = (size & 1) == 0;
	dot_vector *other = copy + count;

	if (size < 2)
		return;
	for (i = 0; i < lines; i++) {
		struct dot *line = p->dot + (down ? i : i * p->w);

		for (k = 0; k < count; k++)
			copy[k] = dot_load(&line[k * step]);
		blur_line(copy, other, count, size, 0, edge);
		blur_line(other, copy, count, size, even ? 1 : 0, edge);
		blur_line(copy, other, count, even ? size + 1 : size, 0, edge);
		for (k = 0; k < count; k++)
			line[k * step] = (struct dot) { other[k][0],
					other[k][1], other[k][2], other[k][3] };
	}
}

/** Blur a picture at its own size. */
static void blur_whole(struct picture *p, float x, float y,
		enum picture_edge edge)
{
	dot_vector *copy = malloc(2 * sizeof(*copy) * max(p->w, p->h));

	if (copy != NULL) {
		blur_lines(p, x, false, edge, copy);
		blur_lines(p, y, true, edge, copy);
	}
	free(copy);
}

/** Make a picture smaller, each pixel is the mean of a square. */
static bool shrink(const struct picture *p, enum picture_edge edge,
		struct picture *out)
{
	int x, y, i, k;

	out->w = (p->w + SHRINK - 1) / SHRINK;
	out->h = (p->h + SHRINK - 1) / SHRINK;
	out->dot = malloc(sizeof(*out->dot) * out->w * out->h);
	if (out->dot == NULL)
		return false;
	for (y = 0; y < out->h; y++) {
		int rows = min(SHRINK, p->h - y * SHRINK);

		for (x = 0; x < out->w; x++) {
			int columns = min(SHRINK, p->w - x * SHRINK);
			dot_vector sum = { 0, 0, 0, 0 };

			for (i = 0; i < rows; i++)
				for (k = 0; k < columns; k++)
					sum += dot_load(&p->dot[(y * SHRINK +
							i) * p->w + x *
							SHRINK + k]);
			sum *= 1.f / (edge == PICTURE_CLEAR ?
					SHRINK * SHRINK : rows * columns);
			out->dot[y * out->w + x] = (struct dot) { sum[0],
					sum[1], sum[2], sum[3] };
		}
	}
	return true;
}

/** Fill a picture from one that was made smaller. */
static void enlarge(const struct picture *from, struct picture *p)
{
	int x, y;

	for (y = 0; y < p->h; y++) {
		float v = max((y + .5f) / SHRINK - .5f, 0.f);
		int top = v, low = min(top + 1, from->h - 1);
		const struct dot *a = from->dot + top * from->w;
		const struct dot *b = from->dot + low * from->w;

		v -= top;
		for (x = 0; x < p->w; x++) {
			float u = max((x + .5f) / SHRINK - .5f, 0.f);
			int left = u, right = min(left + 1, from->w - 1);
			dot_vector out;

			u -= left;
			out = (dot_load(&a[left]) * (1 - u) +
					dot_load(&a[right]) * u) * (1 - v) +
					(dot_load(&b[left]) * (1 - u) +
					dot_load(&b[right]) * u) * v;
			p->dot[y * p->w + x] = (struct dot) { out[0], out[1],
					out[2], out[3] };
		}
	}
}

/* exported function documented in html/picture.h */
void picture_blur(struct picture *p, float x, float y, enum picture_edge edge)
{
	struct picture little;

	if (x >= SHRINK_BLUR && y >= SHRINK_BLUR && edge != PICTURE_WRAP &&
			p->w >= SHRINK && p->h >= SHRINK &&
			shrink(p, edge, &little)) {
		blur_whole(&little, x / SHRINK, y / SHRINK, edge);
		enlarge(&little, p);
		free(little.dot);
		return;
	}
	blur_whole(p, x, y, edge);
}

/* exported function documented in html/picture.h */
void picture_put_above(struct picture *top, const struct picture *below)
{
	int i;

	for (i = 0; i < top->w * top->h; i++) {
		float k = 1 - top->dot[i].a;

		top->dot[i].r += below->dot[i].r * k;
		top->dot[i].g += below->dot[i].g * k;
		top->dot[i].b += below->dot[i].b * k;
		top->dot[i].a += below->dot[i].a * k;
	}
}

/* exported function documented in html/picture.h */
void picture_shadow(struct picture *p, struct dot colour, float dx, float dy,
		float x, float y)
{
	int right = lroundf(max(min(dx, 1e6f), -1e6f));
	int down = lroundf(max(min(dy, 1e6f), -1e6f)), i, k;
	struct picture s = { p->w, p->h, NULL };

	s.dot = calloc((size_t) p->w * p->h, sizeof(*s.dot));
	if (s.dot == NULL)
		return;
	for (i = max(0, down); i < min(p->h, p->h + down); i++) {
		for (k = max(0, right); k < min(p->w, p->w + right); k++) {
			float a = p->dot[(i - down) * p->w + k - right].a;

			s.dot[i * p->w + k] = (struct dot) { colour.r * a,
					colour.g * a, colour.b * a,
					colour.a * a };
		}
	}
	picture_blur(&s, x, y, PICTURE_CLEAR);
	picture_put_above(p, &s);
	free(s.dot);
}

/** Mix the colours of a picture with a matrix, and add a part of its alpha. */
static void change_colours(struct picture *p, const float m[9], float plus)
{
	int i;

	for (i = 0; i < p->w * p->h; i++) {
		struct dot *d = &p->dot[i], o = *d;

		d->r = m[0] * o.r + m[1] * o.g + m[2] * o.b + plus * o.a;
		d->g = m[3] * o.r + m[4] * o.g + m[5] * o.b + plus * o.a;
		d->b = m[6] * o.r + m[7] * o.g + m[8] * o.b + plus * o.a;
		d->r = min(max(d->r, 0.f), d->a);
		d->g = min(max(d->g, 0.f), d->a);
		d->b = min(max(d->b, 0.f), d->a);
	}
}

/** Set a matrix that is a mix of the colour itself and another matrix. */
static void mix_matrix(float m[9], const float other[9], float k)
{
	int i;

	for (i = 0; i < 9; i++)
		m[i] = (i % 4 == 0 ? 1 - k : 0) + k * other[i];
}

/* exported function documented in html/picture.h */
void picture_hue_matrix(float angle, float m[9])
{
	float c = cosf(angle), n = sinf(angle);
	const float turn[9] = {
		.213f + c * .787f - n * .213f, .715f - c * .715f - n * .715f,
		.072f - c * .072f + n * .928f, .213f - c * .213f + n * .143f,
		.715f + c * .285f + n * .140f, .072f - c * .072f - n * .283f,
		.213f - c * .213f - n * .787f, .715f - c * .715f + n * .715f,
		.072f + c * .928f + n * .072f
	};

	memcpy(m, turn, sizeof(turn));
}

/* exported function documented in html/picture.h */
void picture_function(struct picture *p, const char *name, float v)
{
	static const float grey[9] = { .2126f, .7152f, .0722f, .2126f, .7152f,
			.0722f, .2126f, .7152f, .0722f };
	static const float brown[9] = { .393f, .769f, .189f, .349f, .686f,
			.168f, .272f, .534f, .131f };
	static const float same[9] = { 1, 0, 0, 0, 1, 0, 0, 0, 1 };
	float m[9], plus = 0;
	int i;

	if (strncmp(name, "opacity", 7) == 0) {
		for (i = 0; i < p->w * p->h; i++) {
			p->dot[i].r *= v;
			p->dot[i].g *= v;
			p->dot[i].b *= v;
			p->dot[i].a *= v;
		}
		return;
	}
	memcpy(m, same, sizeof(m));
	if (strncmp(name, "brightness", 10) == 0) {
		m[0] = m[4] = m[8] = v;
	} else if (strncmp(name, "contrast", 8) == 0) {
		m[0] = m[4] = m[8] = v;
		plus = .5f - v / 2;
	} else if (strncmp(name, "invert", 6) == 0) {
		m[0] = m[4] = m[8] = 1 - 2 * v;
		plus = v;
	} else if (strncmp(name, "grayscale", 9) == 0) {
		mix_matrix(m, grey, v);
	} else if (strncmp(name, "sepia", 5) == 0) {
		mix_matrix(m, brown, v);
	} else if (strncmp(name, "saturate", 8) == 0) {
		mix_matrix(m, grey, 1 - v);
	} else if (strncmp(name, "hue-rotate", 10) == 0) {
		picture_hue_matrix(v, m);
	} else {
		return;
	}
	change_colours(p, m, plus);
}

/** Get how light a colour is. */
static float light(const float c[3])
{
	return .3f * c[0] + .59f * c[1] + .11f * c[2];
}

/** Give a colour the lightness of another one. */
static void set_light(float c[3], float l)
{
	float d = l - light(c), low, high;
	int i;

	for (i = 0; i < 3; i++)
		c[i] += d;
	low = min(c[0], min(c[1], c[2]));
	high = max(c[0], max(c[1], c[2]));
	for (i = 0; i < 3; i++) {
		if (low < 0)
			c[i] = l + (c[i] - l) * l / (l - low);
		if (high > 1)
			c[i] = l + (c[i] - l) * (1 - l) / (high - l);
	}
}

/** Give a colour a saturation. */
static void set_saturation(float c[3], const float from[3])
{
	float s = max(from[0], max(from[1], from[2])) -
			min(from[0], min(from[1], from[2]));
	float low = min(c[0], min(c[1], c[2]));
	float high = max(c[0], max(c[1], c[2]));
	int i;

	for (i = 0; i < 3; i++)
		c[i] = high > low ? (c[i] - low) * s / (high - low) : 0;
}

/** Blend one part of two colours: b is below, s is above. */
static float blend_part(const char *mode, float b, float s)
{
	switch (mode[0]) {
	case 'm':
		return b * s;
	case 's':
		if (mode[1] == 'c')
			return b + s - b * s;
		if (s <= .5f)
			return b - (1 - 2 * s) * b * (1 - b);
		return b + (2 * s - 1) * ((b <= .25f ? ((16 * b - 12) * b +
				4) * b : sqrtf(b)) - b);
	case 'o':
		return b <= .5f ? 2 * b * s : 1 - 2 * (1 - b) * (1 - s);
	case 'h':
		return s <= .5f ? 2 * b * s : 1 - 2 * (1 - b) * (1 - s);
	case 'd':
		if (mode[1] == 'a')
			return min(b, s);
		return fabsf(b - s);
	case 'l':
		return max(b, s);
	case 'e':
		return b + s - 2 * b * s;
	case 'c':
		if (mode[6] == 'd')
			return b == 0 ? 0 : s >= 1 ? 1 : min(1.f, b / (1 - s));
		return b >= 1 ? 1 : s <= 0 ? 0 : 1 - min(1.f, (1 - b) / s);
	default:
		return s;
	}
}

/* exported function documented in html/picture.h */
void picture_blend(const char *mode, const float b[3], float s[3])
{
	float c[3];
	int i;

	if (strcmp(mode, "hue") == 0) {
		set_saturation(s, b);
		set_light(s, light(b));
	} else if (strcmp(mode, "saturation") == 0) {
		memcpy(c, b, sizeof(c));
		set_saturation(c, s);
		set_light(c, light(b));
		memcpy(s, c, sizeof(c));
	} else if (strcmp(mode, "color") == 0) {
		set_light(s, light(b));
	} else if (strcmp(mode, "luminosity") == 0) {
		memcpy(c, b, sizeof(c));
		set_light(c, light(s));
		memcpy(s, c, sizeof(c));
	} else {
		for (i = 0; i < 3; i++)
			s[i] = blend_part(mode, b[i], s[i]);
	}
}

