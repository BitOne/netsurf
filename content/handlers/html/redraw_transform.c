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
 * CSS transforms of boxes: painting.
 *
 * A matrix that only moves and scales is used on the arguments of the plotters.
 * For all others the box is painted to a bitmap, and the page gets the points
 * of this bitmap at their new places.
 */

#include <limits.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "utils/errors.h"
#include "utils/utils.h"
#include "netsurf/bitmap.h"
#include "netsurf/plotters.h"
#include "netsurf/types.h"
#include "desktop/gui_internal.h"
#include "html/transform.h"

/** Largest side of a bitmap */
#define SIDE_LIMIT 4096

/** Where the plotters below paint. */
struct mapped {
	const struct redraw_context *to;
	double sx; /**< size of a pixel */
	double sy;
	double x; /**< place of the point 0, 0 */
	double y;
	struct rect clip; /**< visible part of the context */
};

/** What to paint to a bitmap. */
struct job {
	html_paint paint;
	void *pw;
	const struct redraw_context *from;
	const double *m;
	struct rect size;
	struct rect clip;
	colour back;
	bool ok;
};

/** Round to the next whole number. */
static int whole(double v)
{
	return v < INT_MIN / 2 ? INT_MIN / 2 : v > INT_MAX / 2 ? INT_MAX / 2 :
			(int)floor(v + 0.5);
}

/** Get where the plotters paint. */
static const struct mapped *mapped_of(const struct redraw_context *ctx)
{
	return ctx->priv;
}

/** Map a horizontal place. */
static int map_x(const struct mapped *to, int x)
{
	return whole(x * to->sx + to->x);
}

/** Map a vertical place. */
static int map_y(const struct mapped *to, int y)
{
	return whole(y * to->sy + to->y);
}

/** Map a rectangle. */
static struct rect map_rect(const struct mapped *to, const struct rect *r)
{
	struct rect out = { map_x(to, r->x0), map_y(to, r->y0),
			map_x(to, r->x1), map_y(to, r->y1) };

	return out;
}

/** Map the width of a line. */
static plot_style_t map_style(const struct mapped *to, const plot_style_t *s)
{
	plot_style_t out = *s;

	out.stroke_width = s->stroke_width * (to->sx + to->sy) / 2;
	return out;
}

/** Set the clip rectangle. */
static nserror mapped_clip(const struct redraw_context *ctx,
		const struct rect *clip)
{
	const struct mapped *to = mapped_of(ctx);
	struct rect r = map_rect(to, clip);

	r.x0 = max(r.x0, to->clip.x0);
	r.y0 = max(r.y0, to->clip.y0);
	r.x1 = max(min(r.x1, to->clip.x1), r.x0);
	r.y1 = max(min(r.y1, to->clip.y1), r.y0);
	return to->to->plot->clip(to->to, &r);
}

/** Plot an arc. */
static nserror mapped_arc(const struct redraw_context *ctx,
		const plot_style_t *style, int x, int y, int radius,
		int angle1, int angle2)
{
	const struct mapped *to = mapped_of(ctx);
	plot_style_t s = map_style(to, style);

	return to->to->plot->arc(to->to, &s, map_x(to, x), map_y(to, y),
			whole(radius * (to->sx + to->sy) / 2), angle1, angle2);
}

/** Plot a disc. */
static nserror mapped_disc(const struct redraw_context *ctx,
		const plot_style_t *style, int x, int y, int radius)
{
	const struct mapped *to = mapped_of(ctx);
	plot_style_t s = map_style(to, style);

	return to->to->plot->disc(to->to, &s, map_x(to, x), map_y(to, y),
			whole(radius * (to->sx + to->sy) / 2));
}

/** Plot a line. */
static nserror mapped_line(const struct redraw_context *ctx,
		const plot_style_t *style, const struct rect *line)
{
	const struct mapped *to = mapped_of(ctx);
	plot_style_t s = map_style(to, style);
	struct rect r = map_rect(to, line);

	return to->to->plot->line(to->to, &s, &r);
}

/** Plot a rectangle. */
static nserror mapped_rectangle(const struct redraw_context *ctx,
		const plot_style_t *style, const struct rect *rectangle)
{
	const struct mapped *to = mapped_of(ctx);
	plot_style_t s = map_style(to, style);
	struct rect r = map_rect(to, rectangle);

	if (r.x0 == r.x1 || r.y0 == r.y1)
		return NSERROR_OK;
	return to->to->plot->rectangle(to->to, &s, &r);
}

/** Plot a polygon. */
static nserror mapped_polygon(const struct redraw_context *ctx,
		const plot_style_t *style, const int *p, unsigned int n)
{
	const struct mapped *to = mapped_of(ctx);
	plot_style_t s = map_style(to, style);
	int *points = malloc(2 * n * sizeof(*points) + 1);
	nserror error;
	unsigned int i;

	if (points == NULL)
		return NSERROR_NOMEM;
	for (i = 0; i < n; i++) {
		points[2 * i] = map_x(to, p[2 * i]);
		points[2 * i + 1] = map_y(to, p[2 * i + 1]);
	}
	error = to->to->plot->polygon(to->to, &s, points, n);
	free(points);
	return error;
}

/** Plot a path. */
static nserror mapped_path(const struct redraw_context *ctx,
		const plot_style_t *style, const float *p, unsigned int n,
		const float transform[6])
{
	const struct mapped *to = mapped_of(ctx);
	float m[6];
	int i;

	for (i = 0; i < 6; i++)
		m[i] = transform[i] * (i % 2 == 0 ? to->sx : to->sy);
	m[4] += to->x;
	m[5] += to->y;
	return to->to->plot->path(to->to, style, p, n, m);
}

/** Plot a bitmap. */
static nserror mapped_bitmap(const struct redraw_context *ctx,
		struct bitmap *bitmap, int x, int y, int width, int height,
		colour bg, bitmap_flags_t flags)
{
	const struct mapped *to = mapped_of(ctx);
	int left = map_x(to, x), top = map_y(to, y);
	int across = map_x(to, x + width) - left;
	int down = map_y(to, y + height) - top;

	if (across <= 0 || down <= 0)
		return NSERROR_OK;
	return to->to->plot->bitmap(to->to, bitmap, left, top, across, down,
			bg, flags);
}

/** Plot text. */
static nserror mapped_text(const struct redraw_context *ctx,
		const plot_font_style_t *style, int x, int y, const char *text,
		size_t length)
{
	const struct mapped *to = mapped_of(ctx);
	plot_font_style_t s = *style;

	s.size = style->size * to->sy;
	s.letter_spacing *= to->sx;
	s.word_spacing *= to->sx;
	s.stretch *= to->sx;
	s.zoom *= to->sx;
	if (s.size <= 0)
		return NSERROR_OK;
	return to->to->plot->text(to->to, &s, map_x(to, x), map_y(to, y), text,
			length);
}

/** Finish what was plotted. */
static nserror mapped_flush(const struct redraw_context *ctx)
{
	const struct mapped *to = mapped_of(ctx);

	return to->to->plot->flush == NULL ? NSERROR_OK :
			to->to->plot->flush(to->to);
}

/** Read pixels. Those outside of the visible part are black. */
static nserror mapped_read(const struct redraw_context *ctx,
		const struct rect *area, uint32_t *pixels, int stride)
{
	const struct mapped *to = mapped_of(ctx);
	struct rect r = map_rect(to, area);
	uint32_t *data, *row, *line;
	nserror error;
	int x, y, from_x, from_y, width, columns = area->x1 - area->x0;
	int *from;

	if (to->to->plot->read == NULL)
		return NSERROR_NOT_IMPLEMENTED;
	r.x0 = max(r.x0, to->clip.x0);
	r.y0 = max(r.y0, to->clip.y0);
	r.x1 = min(max(r.x1, r.x0 + 1), to->clip.x1);
	r.y1 = min(max(r.y1, r.y0 + 1), to->clip.y1);
	if (r.x0 >= r.x1 || r.y0 >= r.y1)
		return NSERROR_BAD_PARAMETER;
	if (to->sx == 1 && to->sy == 1 && r.x1 - r.x0 == columns &&
			r.y1 - r.y0 == area->y1 - area->y0)
		return to->to->plot->read(to->to, &r, pixels, stride);
	width = r.x1 - r.x0;
	if (columns <= 0)
		return NSERROR_OK;
	data = malloc((size_t)width * (r.y1 - r.y0) * sizeof(*data));
	from = malloc((size_t)columns * sizeof(*from));
	if (data == NULL || from == NULL) {
		free(data);
		free(from);
		return NSERROR_NOMEM;
	}
	for (x = 0; x < columns; x++) {
		from_x = floor((area->x0 + x + 0.5) * to->sx + to->x);
		from[x] = max(r.x0, min(from_x, r.x1 - 1)) - r.x0;
	}
	error = to->to->plot->read(to->to, &r, data, width);
	for (y = area->y0; y < area->y1 && error == NSERROR_OK; y++) {
		from_y = floor((y + 0.5) * to->sy + to->y);
		from_y = max(r.y0, min(from_y, r.y1 - 1)) - r.y0;
		row = pixels + (size_t)(y - area->y0) * stride;
		line = data + (size_t)from_y * width;
		for (x = 0; x < columns; x++)
			row[x] = line[from[x]];
	}
	free(data);
	free(from);
	return error;
}

/** Plotters that move and scale their arguments */
static const struct plotter_table mapped_plotters = {
	.clip = mapped_clip,
	.arc = mapped_arc,
	.disc = mapped_disc,
	.line = mapped_line,
	.rectangle = mapped_rectangle,
	.polygon = mapped_polygon,
	.path = mapped_path,
	.bitmap = mapped_bitmap,
	.text = mapped_text,
	.flush = mapped_flush,
	.read = mapped_read,
	.option_knockout = false,
};

/** Paint with plotters that move and scale. */
static bool paint_mapped(const struct redraw_context *ctx, double sx,
		double sy, double x, double y, const struct rect *clip,
		html_paint paint, void *pw)
{
	struct mapped to = { ctx, sx, sy, x, y, *clip };
	struct redraw_context inner = *ctx;
	struct rect r;

	if (sx <= 0 || sy <= 0 || clip->x0 >= clip->x1 || clip->y0 >= clip->y1)
		return true;
	r.x0 = whole(floor((clip->x0 - x) / sx) - 1);
	r.y0 = whole(floor((clip->y0 - y) / sy) - 1);
	r.x1 = whole(ceil((clip->x1 - x) / sx) + 1);
	r.y1 = whole(ceil((clip->y1 - y) / sy) + 1);
	inner.plot = &mapped_plotters;
	inner.priv = &to;
	if (inner.plot->clip(&inner, &r) != NSERROR_OK)
		return false;
	return paint(&inner, &r, pw);
}

/** Paint a job on a plain colour. */
static void paint_job(const struct redraw_context *ctx, void *pw)
{
	struct job *job = pw;
	struct redraw_context inner = *ctx;
	plot_style_t fill = { .fill_type = PLOT_OP_TYPE_SOLID,
			.stroke_type = PLOT_OP_TYPE_NONE,
			.fill_colour = job->back };

	inner.interactive = job->from->interactive;
	inner.background_images = job->from->background_images;
	job->ok = inner.plot->clip(&inner, &job->size) == NSERROR_OK &&
			inner.plot->rectangle(&inner, &fill, &job->size) ==
			NSERROR_OK && paint_mapped(&inner, job->m[0],
			job->m[3], job->m[4], job->m[5], &job->size,
			job->paint, job->pw);
}

/** Get the whole number below a number that is small enough for an integer. */
static int below(double v)
{
	int i = v;

	return i - (i > v);
}

/** Get the place of a pixel in a bitmap, or NULL for one outside. */
static const unsigned char *pixel(const unsigned char *data, size_t stride,
		const struct rect *size, int x, int y)
{
	return x < 0 || y < 0 || x >= size->x1 || y >= size->y1 ? NULL :
			data + y * stride + x * 4;
}

/**
 * Get the colour at a place between pixels.
 *
 * \param black  picture on black
 * \param white  the same picture on white
 * \param out    colour, times how much it covers, and how much it covers
 */
static void sample(const unsigned char *black, const unsigned char *white,
		size_t stride, const struct rect *size, double x, double y,
		float out[4])
{
	int left, top, i, c, cover;
	const unsigned char *b, *w;
	float fx, fy, part;

	x -= 0.5;
	y -= 0.5;
	memset(out, 0, 4 * sizeof(*out));
	if (!(x > -2 && y > -2 && x < size->x1 + 1 && y < size->y1 + 1))
		return;
	left = below(x + 1e-4);
	top = below(y + 1e-4);
	fx = x - left < 2e-4 ? 0 : x - left;
	fy = y - top < 2e-4 ? 0 : y - top;
	for (i = 0; i < 4; i++) {
		part = (i & 1 ? fx : 1 - fx) * (i & 2 ? fy : 1 - fy);
		b = pixel(black, stride, size, left + (i & 1), top + i / 2);
		w = pixel(white, stride, size, left + (i & 1), top + i / 2);
		if (part == 0 || b == NULL)
			continue;
		cover = 255;
		for (c = 0; c < 3; c++) {
			cover = min(cover, 255 - (w[c] - b[c]));
			out[c] += part * b[c];
		}
		out[3] += part * min(cover, 255);
	}
}

/** Whether a matrix only moves by whole pixels. */
static bool is_whole_move(const double m[9])
{
	return m[0] == 1 && m[1] == 0 && m[2] == 0 && m[3] == 1 &&
			m[6] == 0 && m[7] == 0 && m[8] == 1 &&
			fabs(m[4]) < 1e6 && fabs(m[5]) < 1e6 &&
			m[4] == floor(m[4]) && m[5] == floor(m[5]);
}

/** Fill a bitmap with the points of a picture that is only moved. */
static void move_points(unsigned char *data, size_t stride,
		const struct rect *to, int dx, int dy,
		const unsigned char *black, const unsigned char *white,
		size_t from_stride, const struct rect *size)
{
	const unsigned char *b, *w;
	unsigned char *p;
	int x, y, i, cover;

	for (y = to->y0; y < to->y1; y++) {
		p = data + (y - to->y0) * stride;
		for (x = to->x0; x < to->x1; x++, p += 4) {
			b = pixel(black, from_stride, size, x + dx, y + dy);
			if (b == NULL) {
				memset(p, 0, 4);
				continue;
			}
			w = white + (b - black);
			cover = 255 - max(0, max(w[0] - b[0], max(w[1] - b[1],
					w[2] - b[2])));
			for (i = 0; i < 3; i++)
				p[i] = cover == 255 ? b[i] : cover == 0 ? 0 :
						min(255, (b[i] * 510 + cover) /
						(2 * cover));
			p[3] = cover;
		}
	}
}

/** Fill a bitmap with the points of a picture. */
static void turn_points(unsigned char *data, size_t stride,
		const struct rect *to, const double back[9],
		const unsigned char *black, const unsigned char *white,
		size_t from_stride, const struct rect *size)
{
	int x, y, i;
	unsigned char *p;
	double px, py, w;
	float v[4];

	for (y = to->y0; y < to->y1; y++) {
		p = data + (y - to->y0) * stride;
		for (x = to->x0; x < to->x1; x++, p += 4) {
			px = x + 0.5;
			py = y + 0.5;
			w = back[6] * px + back[7] * py + back[8];
			if (w <= 0) {
				memset(p, 0, 4);
				continue;
			}
			sample(black, white, from_stride, size, (back[0] * px +
					back[2] * py + back[4]) / w, (back[1] *
					px + back[3] * py + back[5]) / w, v);
			for (i = 0; i < 3; i++)
				p[i] = v[3] <= 0 ? 0 : min(255, v[i] * 255 /
						v[3] + 0.5f);
			p[3] = min(255, v[3] + 0.5f);
		}
	}
}

/** Find how large the pixels of the picture for a matrix are. */
static void find_scale(const double m[9], const double side[4], double *sx,
		double *sy)
{
	double x, y, w, px, py;
	int i;

	*sx = hypot(m[0], m[1]);
	*sy = hypot(m[2], m[3]);
	if (m[6] == 0 && m[7] == 0)
		return;
	*sx = *sy = 0.05;
	for (i = 0; i < 4; i++) {
		x = side[i & 2];
		y = side[1 + (i & 1) * 2];
		w = fmax(m[6] * x + m[7] * y + m[8], 0.25);
		px = (m[0] * x + m[2] * y + m[4]) / w;
		py = (m[1] * x + m[3] * y + m[5]) / w;
		*sx = fmax(*sx, hypot(m[0] - px * m[6], m[1] - py * m[6]) / w);
		*sy = fmax(*sy, hypot(m[2] - px * m[7], m[3] - py * m[7]) / w);
	}
	*sx = fmin(*sx, SIDE_LIMIT / 2 / fmax(side[2] - side[0], 1));
	*sy = fmin(*sy, SIDE_LIMIT / 2 / fmax(side[3] - side[1], 1));
}

/** Paint through a matrix with a bitmap. */
static bool paint_turned(const struct redraw_context *ctx, const double m[9],
		const struct rect *to, const struct rect *area, int reach,
		html_paint paint, void *pw)
{
	double sx, sy, all[4];
	double back[9], side[4] = { to->x0, to->y0, to->x1, to->y1 };
	double place[6] = { 0, 0, 0, 0, 0, 0 };
	struct job job = { .paint = paint, .pw = pw, .from = ctx, .m = place };
	void *black = NULL, *white = NULL, *out = NULL;
	struct rect r;
	bool ok = false;

	if (html_matrix_invert(m, back) == false)
		return true;
	html_matrix_bounds(back, side);
	all[0] = max(side[0] - reach, area->x0);
	all[1] = max(side[1] - reach, area->y0);
	all[2] = min(side[2] + reach, area->x1);
	all[3] = min(side[3] + reach, area->y1);
	find_scale(m, all, &sx, &sy);
	place[0] = sx;
	place[3] = sy;
	r.x0 = floor(max(side[0] - reach, area->x0) * sx) - 1;
	r.y0 = floor(max(side[1] - reach, area->y0) * sy) - 1;
	r.x1 = ceil(min(side[2] + reach, area->x1) * sx) + 1;
	r.y1 = ceil(min(side[3] + reach, area->y1) * sy) + 1;
	if (r.x0 >= r.x1 || r.y0 >= r.y1 || r.x1 - r.x0 > SIDE_LIMIT ||
			r.y1 - r.y0 > SIDE_LIMIT ||
			guit->bitmap->paint == NULL)
		return true;
	place[4] = -r.x0;
	place[5] = -r.y0;
	job.size.x1 = r.x1 - r.x0;
	job.size.y1 = r.y1 - r.y0;
	back[0] = back[0] * sx - r.x0 * back[6];
	back[2] = back[2] * sx - r.x0 * back[7];
	back[4] = back[4] * sx - r.x0 * back[8];
	back[1] = back[1] * sy - r.y0 * back[6];
	back[3] = back[3] * sy - r.y0 * back[7];
	back[5] = back[5] * sy - r.y0 * back[8];
	black = guit->bitmap->create(job.size.x1, job.size.y1, BITMAP_NONE);
	white = guit->bitmap->create(job.size.x1, job.size.y1, BITMAP_NONE);
	out = guit->bitmap->create(to->x1 - to->x0, to->y1 - to->y0,
			BITMAP_CLEAR);
	if (black == NULL || white == NULL || out == NULL)
		goto cleanup;
	guit->bitmap->paint(black, paint_job, &job);
	job.back = 0xffffff;
	if (job.ok)
		guit->bitmap->paint(white, paint_job, &job);
	if (job.ok == false)
		goto cleanup;
	if (is_whole_move(back))
		move_points(guit->bitmap->get_buffer(out),
				guit->bitmap->get_rowstride(out), to, back[4],
				back[5], guit->bitmap->get_buffer(black),
				guit->bitmap->get_buffer(white),
				guit->bitmap->get_rowstride(black), &job.size);
	else
		turn_points(guit->bitmap->get_buffer(out),
				guit->bitmap->get_rowstride(out), to, back,
				guit->bitmap->get_buffer(black),
				guit->bitmap->get_buffer(white),
				guit->bitmap->get_rowstride(black), &job.size);
	guit->bitmap->set_opaque(out, false);
	guit->bitmap->modified(out);
	ok = ctx->plot->clip(ctx, to) == NSERROR_OK && ctx->plot->bitmap(ctx,
			out, to->x0, to->y0, to->x1 - to->x0, to->y1 - to->y0,
			0xffffff, BITMAPF_NONE) == NSERROR_OK;
	if (ctx->plot->flush != NULL)
		ctx->plot->flush(ctx);

cleanup:
	if (black != NULL)
		guit->bitmap->destroy(black);
	if (white != NULL)
		guit->bitmap->destroy(white);
	if (out != NULL)
		guit->bitmap->destroy(out);
	return ok;
}

/** Get the visible part of an area after a matrix. */
static bool visible_part(const double m[9], const struct rect *clip,
		const struct rect *area, struct rect *to)
{
	double side[4] = { area->x0, area->y0, area->x1, area->y1 };

	html_matrix_bounds(m, side);
	to->x0 = max(clip->x0, whole(floor(side[0])));
	to->y0 = max(clip->y0, whole(floor(side[1])));
	to->x1 = min(clip->x1, whole(ceil(side[2])));
	to->y1 = min(clip->y1, whole(ceil(side[3])));
	return to->x0 < to->x1 && to->y0 < to->y1;
}

/* exported function documented in html/transform.h */
bool html_paint_matrix_apart(const struct redraw_context *ctx,
		const double m[9], const struct rect *clip,
		const struct rect *area, int reach, html_paint paint, void *pw)
{
	struct rect to;

	return visible_part(m, clip, area, &to) == false ||
			paint_turned(ctx, m, &to, area, reach, paint, pw);
}

/* exported function documented in html/transform.h */
bool html_paint_matrix(const struct redraw_context *ctx, const double m[9],
		const struct rect *clip, const struct rect *area,
		html_paint paint, void *pw)
{
	struct rect to;

	if (visible_part(m, clip, area, &to) == false)
		return true;
	if (m[6] == 0 && m[7] == 0 && fabs(m[1]) < 1e-6 &&
			fabs(m[2]) < 1e-6 && m[0] >= 0 && m[3] >= 0)
		return paint_mapped(ctx, m[0], m[3], m[4], m[5], &to, paint,
				pw);
	return paint_turned(ctx, m, &to, area, 0, paint, pw);
}
