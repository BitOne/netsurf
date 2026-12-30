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
 * Implementation of the drawing of smooth paths.
 *
 * Curves become short lines. Each row of pixels is cut in four thin rows. The
 * lines that cross a thin row give the spans that are inside the shape, and
 * the ends of the spans count for the part of the pixel they cover.
 *
 * The outline of a stroke is made in the space of the path, so that a matrix
 * that is not the same in all directions changes the pen too.
 */

#include <math.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <libnsfb.h>
#include <libnsfb_plot.h>

#include "utils/errors.h"
#include "utils/utils.h"
#include "netsurf/plotters.h"
#include "framebuffer/path.h"

/** Number of thin rows in a row of pixels */
#define THIN 4

/** Largest place on the surface that is used */
#define FAR 1e7f

/** Most dashes in a path, more are drawn as a full line */
#define DASHES_MAX 20000

/** Line that goes down, with its direction in the path */
struct edge {
	float x0, y0, x1, y1;
	int turn;
};

/** Growing list of lines */
struct edges {
	struct edge *edge;
	size_t count, size;
	bool failed;
};

/** Places where the thin rows of a row cross a line */
struct cross {
	float x[THIN];
	uint32_t rows;		/**< Bit for each thin row that crosses it */
	int turn;
};

#ifdef NETSURF_FASM
/* functions of rows.asm in libnsfb, they do the same as the C code below */
void nsfb_row_cross(const struct edge *edge, const uint32_t *active,
		int count, float y, float left, struct cross *out);
void nsfb_row_add(float *cover, int count);
void nsfb_row_alpha(uint32_t *row, const float *cover, int count,
		uint32_t colour, int alpha);
#else
/**
 * Find where lines cross the thin rows of a row of pixels.
 *
 * \param out  set for each line, places outside of a line are on its extension
 */
static void nsfb_row_cross(const struct edge *edge, const uint32_t *active,
		int count, float y, float left, struct cross *out)
{
	const struct edge *l;
	float line;
	int i, t;

	for (i = 0; i < count; i++, out++) {
		l = &edge[active[i]];
		out->rows = 0;
		out->turn = l->turn;
		for (t = 0; t < THIN; t++) {
			line = y + (t + .5f) / THIN;
			if (line >= l->y0 && line < l->y1)
				out->rows |= 1 << t;
			out->x[t] = l->x0 + (l->x1 - l->x0) * (line - l->y0) /
					(l->y1 - l->y0) - left;
		}
	}
}

/** Add one to the cover of pixels. */
static void nsfb_row_add(float *cover, int count)
{
	int i;

	for (i = 0; i < count; i++)
		cover[i] += 1;
}

/** Make pixels of one colour from their cover. */
static void nsfb_row_alpha(uint32_t *row, const float *cover, int count,
		uint32_t colour, int alpha)
{
	float part;
	int x;

	for (x = 0; x < count; x++) {
		part = cover[x] / THIN;
		row[x] = colour | (uint32_t) ((part < 1.f ? part : 1.f) *
				alpha + .5f) << 24;
	}
}
#endif

/** Place where a thin row crosses a line */
struct crossing {
	float x;
	uint32_t line;
};

/** Point on the surface or in a path */
struct point {
	float x, y;
};

/** Points of the part of a path that is read */
struct line {
	struct point *p;
	int count, size;
};

/** Where and how strokes are drawn */
struct pen {
	struct edges *edges;
	const float *m;		/**< Matrix to the surface */
	float w;		/**< Half of the width */
	float scale;		/**< Pixels in one unit of the path */
	float miter;		/**< Longest corner in widths */
	const plot_style_t *style;
	struct line dash;	/**< Points of the dash that is made */
	struct line first;	/**< First dash of a closed line */
};

/** Shape of which the rows are found from top to bottom */
struct scan {
	struct edges *e;
	struct cross *cross;
	struct crossing *at;
	uint32_t *active;	/**< Lines in the row, about from the left */
	uint32_t *order;	/**< Place in active of lines from the left */
	uint32_t *first;	/**< First line that starts in a row, plus one */
	uint32_t *after;	/**< Next line that starts in the same row */
	int top, row, rows;	/**< First row, next row and number of rows */
	size_t count;
	bool even_odd;
};

/** Where the pixels go */
struct target {
	nsfb_t *nsfb;		/**< Surface, or NULL */
	const struct rect *area; /**< Without a surface */
	bitmap_row row;		/**< Without a surface */
	void *pw;
};

/** Paint that is ready for the pixels of the surface */
struct source {
	const struct plot_paint *paint;	/**< NULL for one colour */
	uint32_t colour;
	int alpha;
	double back[6];		/**< Matrix from the surface to the paint */
	float line[3];		/**< Place in a linear gradient of a pixel */
	unsigned int last;	/**< Stop that was used last */
};

/** Keep a place inside the range that is used. */
static float bounded(float v)
{
	return v > FAR ? FAR : v < -FAR ? -FAR : v;
}

/** Apply a matrix to a point. */
static struct point apply(const float m[6], struct point p)
{
	return (struct point) { m[0] * p.x + m[2] * p.y + m[4],
			m[1] * p.x + m[3] * p.y + m[5] };
}

/** Multiply two matrices, the second one is applied first. */
static void multiply(const float a[6], const float b[6], float out[6])
{
	out[0] = a[0] * b[0] + a[2] * b[1];
	out[1] = a[1] * b[0] + a[3] * b[1];
	out[2] = a[0] * b[2] + a[2] * b[3];
	out[3] = a[1] * b[2] + a[3] * b[3];
	out[4] = a[0] * b[4] + a[2] * b[5] + a[4];
	out[5] = a[1] * b[4] + a[3] * b[5] + a[5];
}

/** Add a line to a shape. */
static void add_line(struct edges *e, struct point a, struct point b)
{
	struct edge *line;

	if (a.y == b.y || !isfinite(a.x + a.y + b.x + b.y))
		return;
	if (e->count == e->size) {
		size_t size = e->size == 0 ? 256 : e->size * 2;

		line = realloc(e->edge, size * sizeof(*line));
		if (line == NULL) {
			e->failed = true;
			return;
		}
		e->edge = line;
		e->size = size;
	}
	a.x = bounded(a.x);
	a.y = bounded(a.y);
	b.x = bounded(b.x);
	b.y = bounded(b.y);
	line = &e->edge[e->count++];
	if (a.y < b.y)
		*line = (struct edge) { a.x, a.y, b.x, b.y, 1 };
	else
		*line = (struct edge) { b.x, b.y, a.x, a.y, -1 };
}

/** Add a closed shape of up to 32 points that always turns the same way. */
static void add_shape(const struct pen *pen, const struct point *from, int n)
{
	struct point p[32];
	float area = 0;
	int i;

	for (i = 0; i < n; i++)
		p[i] = apply(pen->m, from[i]);
	for (i = 0; i < n; i++)
		area += p[i].x * p[(i + 1) % n].y - p[(i + 1) % n].x * p[i].y;
	for (i = 0; i < n; i++)
		if (area > 0)
			add_line(pen->edges, p[i], p[(i + 1) % n]);
		else
			add_line(pen->edges, p[(i + 1) % n], p[i]);
}

/** Add one straight piece of a stroke. */
static void add_piece(const struct pen *pen, struct point a, struct point b)
{
	float dx = b.x - a.x, dy = b.y - a.y, l = hypotf(dx, dy);
	struct point p[4];

	if (l == 0)
		return;
	dx *= pen->w / l;
	dy *= pen->w / l;
	p[0] = (struct point) { a.x - dy, a.y + dx };
	p[1] = (struct point) { b.x - dy, b.y + dx };
	p[2] = (struct point) { b.x + dy, b.y - dx };
	p[3] = (struct point) { a.x + dy, a.y - dx };
	add_shape(pen, p, 4);
}

/** Add a disc for a round join or end. */
static void add_disc(const struct pen *pen, struct point c)
{
	int i, n = 8 + (int) min(24.f, pen->w * pen->scale * 2);
	struct point p[32];

	for (i = 0; i < n; i++) {
		float a = i * 2 * (float) M_PI / n;

		p[i].x = c.x + pen->w * cosf(a);
		p[i].y = c.y + pen->w * sinf(a);
	}
	add_shape(pen, p, n);
}

/** Add the join between two pieces of a stroke. */
static void add_join(const struct pen *pen, struct point a, struct point b,
		struct point c)
{
	float ax = b.x - a.x, ay = b.y - a.y, bx = c.x - b.x, by = c.y - b.y;
	float al = hypotf(ax, ay), bl = hypotf(bx, by), cross, k, side;
	struct point p[4];

	if (al == 0 || bl == 0)
		return;
	ax /= al;
	ay /= al;
	bx /= bl;
	by /= bl;
	k = 1 + ax * bx + ay * by;
	if (pen->style->stroke_round_join && k < 1.9f) {
		add_disc(pen, b);
		return;
	}
	cross = ax * by - ay * bx;
	if (fabsf(cross) < 1e-4f)
		return;
	side = cross > 0 ? -pen->w : pen->w;
	p[0] = b;
	p[1] = (struct point) { b.x - ay * side, b.y + ax * side };
	p[3] = (struct point) { b.x - by * side, b.y + bx * side };
	if (k * pen->miter * pen->miter < 2 ||
			(pen->style->stroke_bevel_join && k < 1.9f)) {
		p[2] = p[3];
		add_shape(pen, p, 3);
		return;
	}
	p[2] = (struct point) { b.x + side * (-ay - by) / k,
			b.y + side * (ax + bx) / k };
	add_shape(pen, p, 4);
}

/** Add the stroke of a line through points. */
static void add_stroke(const struct pen *pen, const struct point *p, int n,
		bool closed)
{
	int i;

	if (n == 1 && pen->style->stroke_round_end)
		add_disc(pen, p[0]);
	if (n == 1 && pen->style->stroke_square_end)
		add_piece(pen, (struct point) { p[0].x - pen->w, p[0].y },
				(struct point) { p[0].x + pen->w, p[0].y });
	for (i = 0; i + 1 < n; i++)
		add_piece(pen, p[i], p[i + 1]);
	for (i = 1; i + 1 < n; i++)
		add_join(pen, p[i - 1], p[i], p[i + 1]);
	if (closed && n > 2) {
		bool same = p[0].x == p[n - 1].x && p[0].y == p[n - 1].y;

		if (same) {
			add_join(pen, p[n - 2], p[0], p[1]);
		} else {
			add_piece(pen, p[n - 1], p[0]);
			add_join(pen, p[n - 2], p[n - 1], p[0]);
			add_join(pen, p[n - 1], p[0], p[1]);
		}
	} else if (n > 1 && pen->style->stroke_round_end) {
		add_disc(pen, p[0]);
		add_disc(pen, p[n - 1]);
	} else if (n > 1 && pen->style->stroke_square_end) {
		for (i = 0; i < 2; i++) {
			struct point a = i == 0 ? p[0] : p[n - 1];
			struct point b = i == 0 ? p[1] : p[n - 2];
			float l = hypotf(a.x - b.x, a.y - b.y);

			if (l > 0) {
				b.x = a.x + (a.x - b.x) * pen->w / l;
				b.y = a.y + (a.y - b.y) * pen->w / l;
				add_piece(pen, a, b);
			}
		}
	}
}

/** Add a point to a line. */
static bool add_point(struct line *l, struct point p)
{
	if (l->count > 0 && l->p[l->count - 1].x == p.x &&
			l->p[l->count - 1].y == p.y)
		return true;
	if (l->count == l->size) {
		int size = l->size == 0 ? 64 : l->size * 2;
		struct point *more = realloc(l->p, size * sizeof(*more));

		if (more == NULL)
			return false;
		l->p = more;
		l->size = size;
	}
	l->p[l->count++] = p;
	return true;
}

/** Get the length of all dashes and gaps, 0 if there are none. */
static float dash_length(const plot_style_t *style)
{
	float sum = 0;
	unsigned int i;

	for (i = 0; i < style->dash_count; i++) {
		if (!(style->dash[i] >= 0))
			return 0;
		sum += style->dash[i];
	}
	return isfinite(sum) ? sum : 0;
}

/** Add the dash that was made, or keep it to join it with the last one. */
static void end_dash(struct pen *pen, bool keep)
{
	int i;

	if (keep == false) {
		add_stroke(pen, pen->dash.p, pen->dash.count, false);
		return;
	}
	for (i = 0; i < pen->dash.count; i++)
		add_point(&pen->first, pen->dash.p[i]);
}

/**
 * Add the stroke of a line through points with dashes.
 *
 * \return false if the line has to be drawn without dashes
 */
static bool add_dashes(struct pen *pen, const struct point *p, int n,
		bool closed)
{
	const plot_style_t *style = pen->style;
	float sum = dash_length(style), total = 0, left, at;
	unsigned int which = 0, count = style->dash_count;
	bool on = true, keep;
	int i, pieces = closed && n > 2 ? n : n - 1;

	for (i = 0; i < pieces; i++)
		total += hypotf(p[(i + 1) % n].x - p[i].x,
				p[(i + 1) % n].y - p[i].y);
	if (sum <= 0 || n < 2 || !isfinite(total) ||
			total / sum * count > DASHES_MAX)
		return false;
	at = fmodf(style->dash_start, sum * (count % 2 + 1));
	if (!isfinite(at))
		at = 0;
	if (at < 0)
		at += sum * (count % 2 + 1);
	while (at >= style->dash[which] && at > 0) {
		at -= style->dash[which];
		which = (which + 1) % count;
		on = !on;
	}
	left = style->dash[which] - at;
	pen->dash.count = pen->first.count = 0;
	keep = on && pieces == n;
	if (on)
		add_point(&pen->dash, p[0]);
	for (i = 0; i < pieces; i++) {
		struct point a = p[i], b = p[(i + 1) % n];
		float l = hypotf(b.x - a.x, b.y - a.y), done = 0;

		while (l - done > left) {
			struct point c;

			done += left;
			c.x = a.x + (b.x - a.x) * done / l;
			c.y = a.y + (b.y - a.y) * done / l;
			if (on) {
				add_point(&pen->dash, c);
				end_dash(pen, keep);
				keep = false;
			}
			on = !on;
			pen->dash.count = 0;
			if (on)
				add_point(&pen->dash, c);
			which = (which + 1) % count;
			left = style->dash[which];
			if (left == 0 && l > 0 && on) {
				struct point d = { c.x + (b.x - a.x) / l *
						1e-3f, c.y + (b.y - a.y) / l *
						1e-3f };

				add_point(&pen->dash, d);
			}
		}
		left -= l - done;
		if (on)
			add_point(&pen->dash, b);
	}
	if (on && keep) {
		add_stroke(pen, p, n, true);
		return true;
	}
	for (i = 0; i < pen->first.count && on; i++)
		add_point(&pen->dash, pen->first.p[i]);
	if (on ? pen->dash.count > 1 : pen->first.count > 0)
		add_stroke(pen, on ? pen->dash.p : pen->first.p, on ?
				pen->dash.count : pen->first.count, false);
	return true;
}

/** Add a span to the cover of the pixels in a row. */
static void add_span(float *cover, float a, float b, int w)
{
	int first, last;

	a = max(a, 0.f);
	b = min(b, (float) w);
	if (!(a < b))
		return;
	first = a;
	last = b;
	if (first == last) {
		cover[first] += b - a;
		return;
	}
	cover[first] += first + 1 - a;
	nsfb_row_add(cover + first + 1, last - first - 1);
	if (last < w)
		cover[last] += b - last;
}

/**
 * Prepare to find the rows of a shape.
 *
 * \param s     updated, free it with end_scan
 * \param e     lines of the shape
 * \param area  made smaller if parts of it are outside of the shape
 * \return false without memory
 */
static bool start_scan(struct scan *s, struct edges *e, bool even_odd,
		nsfb_bbox_t *area)
{
	float top = INFINITY, bottom = -INFINITY;
	float left = INFINITY, right = -INFINITY;
	size_t i;

	*s = (struct scan) { .e = e, .even_odd = even_odd };
	if (e->count == 0) {
		area->x1 = area->x0;
		return e->failed == false;
	}
	for (i = 0; i < e->count; i++) {
		top = min(top, e->edge[i].y0);
		bottom = max(bottom, e->edge[i].y1);
		left = min(left, min(e->edge[i].x0, e->edge[i].x1));
		right = max(right, max(e->edge[i].x0, e->edge[i].x1));
	}
	if (top >= area->y1 || bottom <= area->y0 || left >= area->x1 ||
			right <= area->x0) {
		area->x1 = area->x0;
		return true;
	}
	area->x0 = max((float) area->x0, floorf(left));
	area->x1 = min((float) area->x1, ceilf(right));
	area->y0 = max((float) area->y0, floorf(top));
	area->y1 = min((float) area->y1, ceilf(bottom));
	s->top = s->row = area->y0;
	s->rows = max(area->y1 - area->y0, 0);
	s->cross = malloc(e->count * sizeof(*s->cross));
	s->at = malloc(e->count * sizeof(*s->at));
	s->active = malloc(e->count * sizeof(*s->active));
	s->order = malloc(e->count * sizeof(*s->order));
	s->after = malloc(e->count * sizeof(*s->after));
	s->first = calloc(s->rows + 1, sizeof(*s->first));
	if (s->at == NULL || s->order == NULL || s->cross == NULL || s->active == NULL || s->after == NULL ||
			s->first == NULL)
		return false;
	for (i = e->count; i-- > 0; ) {
		const struct edge *l = &e->edge[i];
		int row = 0;

		if (l->y1 <= s->top || l->y0 >= area->y1)
			continue;
		if (l->y0 > s->top)
			row = (int) floorf(l->y0) - s->top;
		s->after[i] = s->first[row];
		s->first[row] = i + 1;
	}
	return true;
}

/** Free what start_scan took. */
static void end_scan(struct scan *s)
{
	free(s->at);
	free(s->order);
	free(s->cross);
	free(s->active);
	free(s->after);
	free(s->first);
}

/**
 * Find how much of each pixel of a row is in a shape. Rows are asked for from
 * top to bottom.
 *
 * \param cover  increased by up to THIN
 * \return whether any pixel is in the shape
 */
static bool scan_row(struct scan *s, int y, int left, int w, float *cover)
{
	const struct edge *edge = s->e->edge;
	const struct cross *cross = s->cross;
	struct crossing *at = s->at;
	uint32_t *order = s->order;
	bool any = false;
	size_t i, k, n;
	float start = 0;
	int thin, turn;

	for (; s->row <= y && s->row - s->top < s->rows; s->row++)
		for (i = s->first[s->row - s->top]; i != 0; i = s->after[i - 1])
			s->active[s->count++] = i - 1;
	for (i = n = 0; i < s->count; i++)
		if (edge[s->active[i]].y1 > y)
			s->active[n++] = s->active[i];
	s->count = n;
	nsfb_row_cross(edge, s->active, n, y, left, s->cross);
	for (i = 0; i < n; i++)
		order[i] = i;
	for (thin = 0; thin < THIN; thin++) {
		size_t others = 0, found = 0;

		for (i = 0; i < n; i++) {
			struct crossing v = { 0, order[i] };

			if ((cross[v.line].rows >> thin & 1) == 0) {
				order[others++] = v.line;
				continue;
			}
			v.x = cross[v.line].x[thin];
			for (k = found++; k > 0 && at[k - 1].x > v.x; k--)
				at[k] = at[k - 1];
			at[k] = v;
		}
		memmove(order + found, order, others * sizeof(*order));
		for (i = turn = 0; i < found; i++) {
			bool before = s->even_odd ? turn & 1 : turn != 0;
			bool inside;

			order[i] = at[i].line;
			turn += cross[at[i].line].turn;
			inside = s->even_odd ? turn & 1 : turn != 0;
			if (inside && before == false) {
				start = at[i].x;
			} else if (before && inside == false) {
				add_span(cover, start, at[i].x, w);
				any = true;
			}
		}
	}
	for (i = 0; i < n; i++)
		order[i] = s->active[order[i]];
	s->order = s->active;
	s->active = order;
	return any;
}

/**
 * Prepare a paint.
 *
 * \param s      updated
 * \param paint  the paint, or NULL for a colour
 * \param m      matrix from the path to the surface
 * \return false if the paint can not be seen
 */
static bool start_source(struct source *s, const struct plot_paint *paint,
		colour c, int alpha, const float m[6])
{
	const float *p;
	double d, dx, dy, all[6];

	*s = (struct source) { .paint = paint, .colour = c & 0xffffff,
			.alpha = alpha };
	if (paint == NULL)
		return true;
	p = paint->matrix;
	all[0] = (double) m[0] * p[0] + (double) m[2] * p[1];
	all[1] = (double) m[1] * p[0] + (double) m[3] * p[1];
	all[2] = (double) m[0] * p[2] + (double) m[2] * p[3];
	all[3] = (double) m[1] * p[2] + (double) m[3] * p[3];
	all[4] = (double) m[0] * p[4] + (double) m[2] * p[5] + m[4];
	all[5] = (double) m[1] * p[4] + (double) m[3] * p[5] + m[5];
	d = all[0] * all[3] - all[1] * all[2];
	if (!isfinite(d) || fabs(d) < 1e-18)
		return false;
	s->back[0] = all[3] / d;
	s->back[1] = -all[1] / d;
	s->back[2] = -all[2] / d;
	s->back[3] = all[0] / d;
	s->back[4] = -(s->back[0] * all[4] + s->back[2] * all[5]);
	s->back[5] = -(s->back[1] * all[4] + s->back[3] * all[5]);
	if (paint->type == PLOT_PAINT_CONIC)
		return paint->stop_count > 0;
	if (paint->type == PLOT_PAINT_TILE)
		return paint->pixels != NULL && paint->columns > 0 &&
				paint->rows > 0 && paint->width > 0 &&
				paint->height > 0;
	if (paint->stop_count == 0)
		return false;
	if (paint->type == PLOT_PAINT_LINEAR) {
		dx = paint->x2 - paint->x1;
		dy = paint->y2 - paint->y1;
		d = dx * dx + dy * dy;
		if (!(d > 0))
			return false;
		s->line[0] = (s->back[0] * dx + s->back[1] * dy) / d;
		s->line[1] = (s->back[2] * dx + s->back[3] * dy) / d;
		s->line[2] = ((s->back[4] - paint->x1) * dx +
				(s->back[5] - paint->y1) * dy) / d;
	}
	return true;
}

/** Get the colour at a place of a gradient. */
static uint32_t stop_colour(struct source *s, float t)
{
	const struct plot_paint *p = s->paint;
	const struct plot_stop *a, *b;
	float part[4], k;
	unsigned int i = s->last;
	int c;

	if (p->spread != PLOT_SPREAD_PAD && isfinite(t)) {
		k = floorf(t);
		if (p->spread == PLOT_SPREAD_REFLECT &&
				fmodf(fabsf(k), 2) == 1)
			t = 1 - (t - k);
		else
			t -= k;
	}
	while (i > 0 && t < p->stop[i].offset)
		i--;
	while (i + 1 < p->stop_count && t >= p->stop[i + 1].offset)
		i++;
	s->last = i;
	a = &p->stop[i];
	b = i + 1 < p->stop_count ? a + 1 : a;
	k = b->offset > a->offset && t > a->offset ?
			(t - a->offset) / (b->offset - a->offset) : 0;
	for (c = 0; c < 4; c++)
		part[c] = a->part[c] + (b->part[c] - a->part[c]) * k;
	return (uint32_t) (part[0] + .5f) | (uint32_t) (part[1] + .5f) << 8 |
			(uint32_t) (part[2] + .5f) << 16 |
			(uint32_t) (part[3] + .5f) << 24;
}

/** Get the place of a point in a gradient between circles, NAN for none. */
static float radial_place(const struct plot_paint *p, double x, double y)
{
	double cx = p->x1 - p->x2, cy = p->y1 - p->y2;
	double px = x - p->x2, py = y - p->y2, dr = p->r - p->focus_r;
	double a = cx * cx + cy * cy - dr * dr;
	double b = px * cx + py * cy + p->focus_r * dr;
	double c = px * px + py * py - (double) p->focus_r * p->focus_r;
	double d, t;

	if (fabs(a) < 1e-9) {
		t = b == 0 ? NAN : c / (2 * b);
		return p->focus_r + t * dr < 0 ? NAN : t;
	}
	d = b * b - a * c;
	if (d < 0)
		return NAN;
	d = sqrt(d);
	t = max((b + d) / a, (b - d) / a);
	if (p->focus_r + t * dr < 0)
		t = min((b + d) / a, (b - d) / a);
	return p->focus_r + t * dr < 0 ? NAN : t;
}

/**
 * Get the pixel of a tile for a place in it.
 *
 * \param at     place, 0 is the start and 1 the end of the tile
 * \param size   number of pixels
 * \param edge   what is outside of the tile
 * \param sharp  give a whole pixel
 */
static double place_in_tile(double at, int size, enum plot_edge edge,
		bool sharp)
{
	if (edge == PLOT_EDGE_REPEAT)
		at -= floor(at);
	at = at * size - 0.5;
	if (sharp)
		at = floor(at + 0.5 + 1e-6);
	return edge == PLOT_EDGE_REPEAT ? at : min(max(at, 0.), size - 1.);
}

/** Get the colour between the four closest pixels of a tile. */
static uint32_t tile_colour(const struct plot_paint *p, double x, double y)
{
	double u = x / p->width, v = y / p->height;
	int left, top, i, c;
	float fx, fy, part[4] = { 0, 0, 0, 0 };

	if ((p->edge_x == PLOT_EDGE_NONE && !(u >= 0 && u < 1)) ||
			(p->edge_y == PLOT_EDGE_NONE && !(v >= 0 && v < 1)))
		return 0;
	u = place_in_tile(u, p->columns, p->edge_x, p->sharp);
	v = place_in_tile(v, p->rows, p->edge_y, p->sharp);
	left = floor(u + 1e-3);
	top = floor(v + 1e-3);
	fx = u - left < 2e-3 ? 0 : u - left;
	fy = v - top < 2e-3 ? 0 : v - top;
	left = (left + p->columns) % p->columns;
	top = (top + p->rows) % p->rows;
	if (fx == 0 && fy == 0)
		return p->pixels[top * p->columns + left];
	for (i = 0; i < 4; i++) {
		uint32_t pixel = p->pixels[(top + i / 2) % p->rows *
				p->columns + (left + i % 2) % p->columns];
		float k = (i % 2 ? fx : 1 - fx) * (i / 2 ? fy : 1 - fy) *
				(pixel >> 24);

		for (c = 0; c < 3; c++)
			part[c] += k * (pixel >> c * 8 & 255);
		part[3] += k;
	}
	if (part[3] <= 0)
		return 0;
	return (uint32_t) (part[0] / part[3] + .5f) |
			(uint32_t) (part[1] / part[3] + .5f) << 8 |
			(uint32_t) (part[2] / part[3] + .5f) << 16 |
			(uint32_t) (part[3] + .5f) << 24;
}

/** Make the pixels of a row from how much of them is covered. */
static void paint_row(struct source *s, const float *cover, uint32_t *row,
		int left, int y, int w)
{
	const double *m = s->back;
	double px, py = y + 0.5;
	uint32_t c = s->colour | 0xff000000;
	float t;
	int x;

	if (s->paint == NULL) {
		nsfb_row_alpha(row, cover, w, s->colour, s->alpha);
		return;
	}
	for (x = 0; x < w; x++) {
		if (cover[x] <= 0) {
			row[x] = 0;
			continue;
		}
		px = left + x + 0.5;
		if (s->paint->type == PLOT_PAINT_LINEAR) {
			c = stop_colour(s, s->line[0] * px + s->line[1] * py +
					s->line[2]);
		} else if (s->paint->type == PLOT_PAINT_RADIAL) {
			t = radial_place(s->paint,
					m[0] * px + m[2] * py + m[4],
					m[1] * px + m[3] * py + m[5]);
			c = isnan(t) ? 0 : stop_colour(s, t);
		} else if (s->paint->type == PLOT_PAINT_CONIC) {
			t = atan2(m[1] * px + m[3] * py + m[5] - s->paint->y1,
					m[0] * px + m[2] * py + m[4] -
					s->paint->x1) - s->paint->r;
			t /= 2 * M_PI;
			c = stop_colour(s, t - floorf(t));
		} else {
			c = tile_colour(s->paint,
					m[0] * px + m[2] * py + m[4],
					m[1] * px + m[3] * py + m[5]);
		}
		row[x] = (c & 0xffffff) | (uint32_t) (min(cover[x] / THIN,
				1.f) * s->alpha * (c >> 24) / 255 + .5f) << 24;
	}
}

/** Shapes that hide what is outside of them */
struct clips {
	struct edges *edges;	/**< Lines of each shape */
	struct scan *scan;
	const plot_style_t *style;
	unsigned int count;
};

/** Leave only what is in the clipping shapes in a row of cover. */
static bool clip_row(struct clips *clips, int y, int left, int w,
		float *cover, float *own)
{
	unsigned int i;
	bool any = false;
	float *sum = own + w;
	int x;

	for (i = 0; i < clips->count; i++) {
		if (clips->style->clip[i].joined == false)
			memset(sum, 0, w * sizeof(*sum));
		memset(own, 0, w * sizeof(*own));
		if (clips->scan[i].cross != NULL &&
				scan_row(&clips->scan[i], y, left, w, own))
			for (x = 0; x < w; x++)
				sum[x] = max(sum[x], min(own[x],
						(float) THIN));
		if (i + 1 < clips->count && clips->style->clip[i + 1].joined)
			continue;
		any = false;
		for (x = 0; x < w; x++) {
			cover[x] = cover[x] * sum[x] / THIN;
			any |= cover[x] > 0;
		}
		if (any == false)
			return false;
	}
	return true;
}

/** Fill a shape. */
static bool fill(const struct target *target, struct edges *e, struct source *source,
		bool even_odd, struct clips *clips)
{
	nsfb_bbox_t clip, loc, unused;
	struct scan scan;
	uint32_t *row = NULL;
	float *cover = NULL;
	unsigned int i;
	bool ok;
	int y, w;

	if (target->nsfb != NULL) {
		nsfb_plot_get_clip(target->nsfb, &clip);
	} else {
		clip.x0 = target->area->x0;
		clip.y0 = target->area->y0;
		clip.x1 = target->area->x1;
		clip.y1 = target->area->y1;
	}
	ok = start_scan(&scan, e, even_odd, &clip);
	w = clip.x1 - clip.x0;
	if (ok == false || w <= 0 || clip.y0 >= clip.y1)
		goto cleanup;
	cover = malloc(w * 3 * sizeof(*cover));
	row = malloc(w * sizeof(*row));
	ok = cover != NULL && row != NULL;
	for (i = 0; i < clips->count && ok; i++) {
		unused = clip;
		ok = start_scan(&clips->scan[i], &clips->edges[i],
				clips->style->clip[i].even_odd, &unused);
	}
	for (y = clip.y0; y < clip.y1 && ok; y++) {
		memset(cover, 0, w * sizeof(*cover));
		if (scan_row(&scan, y, clip.x0, w, cover) == false)
			continue;
		if (clips->count > 0 && clip_row(clips, y, clip.x0, w, cover,
				cover + w) == false)
			continue;
		paint_row(source, cover, row, clip.x0, y, w);
		if (target->nsfb == NULL) {
			target->row(target->pw, clip.x0, y, w, row);
			continue;
		}
		loc.x0 = clip.x0;
		loc.y0 = y;
		loc.x1 = clip.x1;
		loc.y1 = y + 1;
		nsfb_plot_bitmap(target->nsfb, &loc, row, w, 1, w, true);
	}
	for (i = 0; i < clips->count; i++) {
		end_scan(&clips->scan[i]);
		clips->scan[i] = (struct scan) { 0 };
	}

cleanup:
	end_scan(&scan);
	free(cover);
	free(row);
	return ok;
}

/** Add the finished line to the shapes for fill and stroke. */
static void end_line(const struct line *l, bool closed, const float m[6],
		struct edges *inside, struct pen *pen)
{
	struct point first, a, b;
	int i;

	if (inside != NULL && l->count > 2) {
		first = a = apply(m, l->p[0]);
		for (i = 1; i < l->count; i++) {
			b = apply(m, l->p[i]);
			add_line(inside, a, b);
			a = b;
		}
		add_line(inside, a, first);
	}
	if (pen != NULL && l->count > (pen->style->stroke_no_dots ? 1 : 0) &&
			(pen->style->dash_count == 0 ||
			add_dashes(pen, l->p, l->count, closed) == false))
		add_stroke(pen, l->p, l->count, closed);
}

/**
 * Cut a path in lines.
 *
 * \param p       commands of the path and their coordinates
 * \param n       number of elements in p
 * \param m       matrix to the surface
 * \param inside  gets the lines around the shape, or NULL
 * \param pen     pen for the stroke, or NULL
 * \return false without memory
 */
static bool read_path(const float *p, unsigned int n, const float m[6],
		struct edges *inside, struct pen *pen)
{
	float scale = sqrtf(max(m[0] * m[0] + m[1] * m[1],
			m[2] * m[2] + m[3] * m[3]));
	struct point v[4] = { { 0, 0 } };
	struct line l = { 0 };
	bool ok = true, ended = true;
	unsigned int i, k;

	for (i = 0; i < n && ok; ) {
		int op = p[i++], points = op == PLOTTER_PATH_BEZIER ? 3 :
				op == PLOTTER_PATH_CLOSE ? 0 : 1;

		if (i + points * 2 > n)
			break;
		for (k = 0; k < (unsigned int) points; k++, i += 2) {
			v[k + 1].x = p[i];
			v[k + 1].y = p[i + 1];
		}
		if (op == PLOTTER_PATH_MOVE) {
			if (ended == false)
				end_line(&l, false, m, inside, pen);
			ended = false;
			l.count = 0;
			ok = add_point(&l, v[1]);
		} else if (op == PLOTTER_PATH_CLOSE) {
			if (ended == false)
				end_line(&l, true, m, inside, pen);
			ended = true;
			l.count = min(l.count, 1);
			if (l.count > 0)
				v[0] = l.p[0];
			continue;
		} else if (op == PLOTTER_PATH_LINE) {
			ended = false;
			ok = add_point(&l, v[1]);
		} else {
			float far = hypotf(v[1].x - v[0].x, v[1].y - v[0].y) +
					hypotf(v[2].x - v[1].x,
					v[2].y - v[1].y) + hypotf(v[3].x -
					v[2].x, v[3].y - v[2].y);
			int steps = 2 + (int) min(60.f, sqrtf(far * scale) *
					1.5f);

			ended = false;
			for (k = 1; k <= (unsigned int) steps && ok; k++) {
				float s = (float) k / steps, r = 1 - s;
				float a = r * r * r, b = 3 * r * r * s;
				float c = 3 * r * s * s, d = s * s * s;

				ok = add_point(&l, (struct point) {
						a * v[0].x + b * v[1].x +
						c * v[2].x + d * v[3].x,
						a * v[0].y + b * v[1].y +
						c * v[2].y + d * v[3].y });
			}
		}
		v[0] = v[points];
	}
	if (ended == false)
		end_line(&l, false, m, inside, pen);
	free(l.p);
	return ok;
}

/** Read the shapes that clip a path. */
static bool start_clips(struct clips *clips, const plot_style_t *style,
		const float m[6])
{
	unsigned int i;
	float all[6];
	bool ok;

	*clips = (struct clips) { .style = style, .count = style->clip_count };
	if (clips->count == 0)
		return true;
	clips->edges = calloc(clips->count, sizeof(*clips->edges));
	clips->scan = calloc(clips->count, sizeof(*clips->scan));
	ok = clips->edges != NULL && clips->scan != NULL;
	for (i = 0; i < clips->count && ok; i++) {
		multiply(m, style->clip[i].matrix, all);
		ok = read_path(style->clip[i].path, style->clip[i].length, all,
				&clips->edges[i], NULL) &&
				clips->edges[i].failed == false;
	}
	return ok;
}

/** Free the shapes that clip a path. */
static void end_clips(struct clips *clips)
{
	unsigned int i;

	for (i = 0; i < clips->count && clips->edges != NULL; i++)
		free(clips->edges[i].edge);
	free(clips->edges);
	free(clips->scan);
}

/** Draw a path on a target. */
static bool draw(const struct target *target, const plot_style_t *style,
		const float *p, unsigned int n, const float t[6])
{
	float scale = sqrtf(fabsf(t[0] * t[3] - t[1] * t[2]));
	bool filled = style->fill_type != PLOT_OP_TYPE_NONE;
	bool stroked = style->stroke_type != PLOT_OP_TYPE_NONE && scale > 0;
	struct edges inside = { 0 }, outline = { 0 };
	struct pen pen = { .edges = &outline, .m = t, .style = style,
			.scale = scale,
			.w = (style->stroke_size > 0 ? style->stroke_size :
			plot_style_fixed_to_float(style->stroke_width)) / 2,
			.miter = style->stroke_miter > 0 ?
			style->stroke_miter : 4 };
	struct source source;
	struct clips clips;
	bool ok;

	if (!isfinite(t[0] + t[1] + t[2] + t[3] + t[4] + t[5]))
		return true;
	if (stroked && pen.w * scale < .25f)
		pen.w = .25f / scale;
	ok = start_clips(&clips, style, t) && read_path(p, n, t,
			filled ? &inside : NULL, stroked ? &pen : NULL) &&
			inside.failed == false && outline.failed == false;
	if (ok && filled && start_source(&source, style->fill_paint,
			style->fill_colour, 255 - style->fill_clear, t))
		ok = fill(target, &inside, &source, style->fill_even_odd,
				&clips);
	if (ok && stroked && start_source(&source, style->stroke_paint,
			style->stroke_colour, 255 - style->stroke_clear, t))
		ok = fill(target, &outline, &source, false, &clips);
	end_clips(&clips);
	free(pen.dash.p);
	free(pen.first.p);
	free(inside.edge);
	free(outline.edge);
	return ok;
}

/* exported function documented in framebuffer/path.h */
bool fb_path_draw(nsfb_t *nsfb, const plot_style_t *style,
		const float *p, unsigned int n, const float t[6])
{
	const struct target target = { .nsfb = nsfb };

	return draw(&target, style, p, n, t);
}

/* exported function documented in framebuffer/path.h */
bool fb_path_rows(const plot_style_t *style, const float *p, unsigned int n,
		const float t[6], const struct rect *area, bitmap_row row,
		void *pw)
{
	const struct target target = { .area = area, .row = row, .pw = pw };

	return draw(&target, style, p, n, t);
}
