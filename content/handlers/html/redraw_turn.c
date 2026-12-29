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
 * Implementation of the painting of vertical text.
 */

#include "utils/utils.h"
#include "netsurf/plot_style.h"

#include "html/redraw_turn.h"

/** Get where the plotters paint. */
static const struct html_turned *turned_of(const struct redraw_context *ctx)
{
	return ctx->priv;
}

/** Turn a rectangle to the place where it is seen. */
static struct rect turn_rect(const struct html_turned *t,
		const struct rect *r)
{
	struct rect right = { -r->y1, r->x0, -r->y0, r->x1 };
	struct rect left = { r->y0, -r->x1, r->y1, -r->x0 };

	return t->left ? left : right;
}

/** Turn a point. */
static void turn_point(const struct html_turned *t, int *x, int *y)
{
	int old = *x;

	*x = t->left ? *y : -*y;
	*y = t->left ? -old : old;
}

/** Set the clip rectangle. */
static nserror turned_clip(const struct redraw_context *ctx,
		const struct rect *clip)
{
	const struct html_turned *t = turned_of(ctx);
	struct rect r = turn_rect(t, clip);

	return t->to->plot->clip(t->to, &r);
}

/** Plot a disc. */
static nserror turned_disc(const struct redraw_context *ctx,
		const plot_style_t *style, int x, int y, int radius)
{
	const struct html_turned *t = turned_of(ctx);

	turn_point(t, &x, &y);
	return t->to->plot->disc(t->to, style, x, y, radius);
}

/** Plot a line. */
static nserror turned_line(const struct redraw_context *ctx,
		const plot_style_t *style, const struct rect *line)
{
	const struct html_turned *t = turned_of(ctx);
	struct rect r = *line;

	turn_point(t, &r.x0, &r.y0);
	turn_point(t, &r.x1, &r.y1);
	return t->to->plot->line(t->to, style, &r);
}

/** Plot a rectangle. */
static nserror turned_rectangle(const struct redraw_context *ctx,
		const plot_style_t *style, const struct rect *rectangle)
{
	const struct html_turned *t = turned_of(ctx);
	struct rect r = turn_rect(t, rectangle);

	return t->to->plot->rectangle(t->to, style, &r);
}

/** Plot text. */
static nserror turned_text(const struct redraw_context *ctx,
		const plot_font_style_t *style, int x, int y, const char *text,
		size_t length)
{
	const struct html_turned *t = turned_of(ctx);
	plot_font_style_t s = *style;

	if (s.turn == PLOT_FONT_FLAT)
		s.turn = t->left ? PLOT_FONT_LEFT : PLOT_FONT_RIGHT;
	s.turned = true;
	turn_point(t, &x, &y);
	return t->to->plot->text(t->to, &s, x, y, text, length);
}

/** Finish what was plotted. */
static nserror turned_flush(const struct redraw_context *ctx)
{
	const struct html_turned *t = turned_of(ctx);

	return t->to->plot->flush == NULL ? NSERROR_OK :
			t->to->plot->flush(t->to);
}

/** Plotters that turn their arguments */
static const struct plotter_table turned_plotters = {
	.clip = turned_clip,
	.disc = turned_disc,
	.line = turned_line,
	.rectangle = turned_rectangle,
	.text = turned_text,
	.flush = turned_flush,
	.option_knockout = false,
};

/* exported function documented in html/redraw_turn.h */
void html_turn_plotters(struct html_turned *t, unsigned char mode,
		const struct rect *clip, const struct redraw_context *ctx)
{
	struct html_turned back = { .left = mode !=
			CSS_WRITING_MODE_SIDEWAYS_LR };

	t->ctx = *ctx;
	t->ctx.plot = &turned_plotters;
	t->ctx.priv = t;
	t->to = ctx;
	t->left = back.left == false;
	t->clip = turn_rect(&back, clip);
}

/* exported function documented in html/redraw_turn.h */
void html_turn_place(unsigned char mode, int x, int y, int w, int h,
		struct html_line_place *out)
{
	struct html_line_place flat = { x, y, w, h };
	struct html_line_place right = { y, -(x + w), h, w };
	struct html_line_place left = { -(y + h), x, h, w };

	*out = mode == 0 ? flat : mode == CSS_WRITING_MODE_SIDEWAYS_LR ?
			left : right;
}
