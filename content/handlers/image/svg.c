/*
 * Copyright 2007-2008 James Bursa <bursa@users.sourceforge.net>
 *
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
 * implementation of content for image/svg using libsvgtiny.
 */

#include <assert.h>
#include <limits.h>
#include <math.h>
#include <string.h>
#include <stdlib.h>

#include <svgtiny.h>

#include "utils/messages.h"
#include "utils/utils.h"
#include "utils/nsurl.h"
#include "netsurf/plotters.h"
#include "netsurf/bitmap.h"
#include "netsurf/content.h"
#include "netsurf/layout.h"
#include "content/content_protected.h"
#include "content/content_factory.h"
#include "desktop/gui_internal.h"

#include "html/picture.h"
#include "image/svg.h"
#include "image/svg_filter.h"

/** Number of pictures that are remembered */
#define KNOWN_DIAGRAMS 64

/** A picture that was read for one size, shared by equal contents */
struct known_diagram {
	struct svgtiny_diagram *diagram;
	uint8_t *source;	/**< Copy of the text of the picture */
	size_t source_size;
	uint32_t hash;		/**< Hash of the text */
	int width, height;	/**< Size it was read for */
	bool fit;		/**< Whether the size was filled */
	unsigned int users;	/**< Contents that show it */
	unsigned int time;	/**< When it was last asked for */
};

static struct known_diagram known_diagrams[KNOWN_DIAGRAMS];

typedef struct svg_content {
	struct content base;

	struct svgtiny_diagram *diagram;
	struct known_diagram *known; /**< Owner of the diagram or NULL */

	int current_width;
	int current_height;
	bool fit;	/**< The diagram fills the size it was read for */
	int natural_width;	/**< Size for which the own size was found */
	int natural_height;
} svg_content;



/** Let go of the picture that a content shows. */
static void svg_release(svg_content *svg)
{
	if (svg->known != NULL)
		svg->known->users--;
	else if (svg->diagram != NULL)
		svgtiny_free(svg->diagram);
	svg->known = NULL;
	svg->diagram = NULL;
}

/**
 * Read a picture for a size, or take it from the known ones.
 *
 * \param svg     The content, its diagram is replaced
 * \param source  Text of the picture
 * \param size    Length of the text
 * \param width   Width to read it for
 * \param height  Height to read it for
 */
static void svg_read(svg_content *svg, const uint8_t *source, size_t size,
		int width, int height)
{
	static unsigned int now;
	struct known_diagram *k, *old = NULL;
	struct svgtiny_diagram *diagram;
	uint32_t hash = 2166136261u;
	uint8_t *copy;
	size_t i;

	for (i = 0; i < size; i++)
		hash = (hash ^ source[i]) * 16777619;
	now++;

	for (k = known_diagrams; k != known_diagrams + KNOWN_DIAGRAMS; k++) {
		if (k->diagram != NULL && k->hash == hash &&
				k->source_size == size && k->width == width &&
				k->height == height && k->fit == svg->fit &&
				memcmp(k->source, source, size) == 0) {
			k->users++;
			k->time = now;
			svg_release(svg);
			svg->known = k;
			svg->diagram = k->diagram;
			return;
		}
		if (k->users == 0 && (old == NULL || k->time < old->time))
			old = k;
	}

	diagram = svgtiny_create();
	if (diagram == NULL)
		return;
	diagram->fit = svg->fit;
	svgtiny_parse(diagram, (const char *) source, size,
			nsurl_access(content_get_url(&svg->base)),
			width, height);
	svg_release(svg);
	svg->diagram = diagram;

	copy = old != NULL && size <= 65536 ? malloc(size + 1) : NULL;
	if (copy == NULL)
		return;
	memcpy(copy, source, size);
	if (old->diagram != NULL)
		svgtiny_free(old->diagram);
	free(old->source);
	*old = (struct known_diagram) {
		.diagram = diagram, .source = copy, .source_size = size,
		.hash = hash, .width = width, .height = height, .users = 1,
		.fit = svg->fit,
		.time = now
	};
	svg->known = old;
}

static nserror svg_create_svg_data(svg_content *c)
{
	c->diagram = svgtiny_create();
	if (c->diagram == NULL)
		goto no_memory;

	c->current_width = INT_MAX;
	c->current_height = INT_MAX;
	c->natural_width = INT_MAX;

	return NSERROR_OK;

no_memory:
	content_broadcast_error(&c->base, NSERROR_NOMEM, NULL);
	return NSERROR_NOMEM;
}


/**
 * Create a CONTENT_SVG.
 */

static nserror svg_create(const content_handler *handler,
		lwc_string *imime_type, const struct http_parameter *params,
		struct llcache_handle *llcache, const char *fallback_charset,
		bool quirks, struct content **c)
{
	svg_content *svg;
	nserror error;

	svg = calloc(1, sizeof(svg_content));
	if (svg == NULL)
		return NSERROR_NOMEM;

	error = content__init(&svg->base, handler, imime_type, params,
			llcache, fallback_charset, quirks);
	if (error != NSERROR_OK) {
		free(svg);
		return error;
	}

	error = svg_create_svg_data(svg);
	if (error != NSERROR_OK) {
		free(svg);
		return error;
	}

	*c = (struct content *) svg;

	return NSERROR_OK;
}



/**
 * Convert a CONTENT_SVG for display.
 */

static bool svg_convert(struct content *c)
{
	/*c->title = malloc(100);
	if (c->title)
		snprintf(c->title, 100, messages_get("svgTitle"),
				width, height, c->source_size);*/
	//c->size += ?;
	content_set_ready(c);
	content_set_done(c);
	/* Done: update status bar */
	content_set_status(c, "");

	return true;
}

/**
 * Set the shape of a picture, and the side of its size that is not given.
 */
static void svg_set_shape(svg_content *svg)
{
	const struct svgtiny_diagram *d = svg->diagram;
	struct content *c = &svg->base;
	bool wide = d->own_width >= 0, high = d->own_height >= 0;

	c->ratio = d->ratio > 0 ? d->ratio : -1;
	c->shape = wide || high ? 0 : c->ratio;
	if (wide && high == false)
		c->height = c->ratio > 0 ? d->own_width / c->ratio + 0.5f :
				150;
	else if (high && wide == false)
		c->width = c->ratio > 0 ? d->own_height * c->ratio + 0.5f :
				300;
}

/**
 * Reformat a CONTENT_SVG.
 */

static void svg_reformat(struct content *c, int width, int height)
{
	svg_content *svg = (svg_content *) c;
	const uint8_t *source_data;
	size_t source_size;

	assert(svg->diagram);

	/* Avoid reformats to same width/height as we already reformatted to */
	if (width == svg->natural_width && height == svg->natural_height)
		return;
	source_data = content__get_source_data(c, &source_size);
	svg->fit = false;
	svg_read(svg, source_data, source_size, width, height);

	svg->current_width = svg->natural_width = width;
	svg->current_height = svg->natural_height = height;
	c->width = svg->diagram->width;
	c->height = svg->diagram->height;
	svg_set_shape(svg);
}


/** Read a picture for a size that it has to fill. */
static void svg_fit(svg_content *svg, int width, int height)
{
	const uint8_t *source;
	size_t size;

	if (svg->fit && width == svg->current_width &&
			height == svg->current_height)
		return;
	source = content__get_source_data(&svg->base, &size);
	svg->fit = true;
	svg_read(svg, source, size, width, height);
	svg->current_width = width;
	svg->current_height = height;
}

/** Largest side of a picture for a group or a pattern */
#define SIDE_MAX 4096
/** Largest side of the tile of a pattern in pixels */
#define TILE_MAX 1024
/** Most groups and patterns inside each other */
#define DEPTH_MAX 16
/** Points of a font in one pixel */
#define POINTS 0.75f

/** Shapes that are drawn on a bitmap */
struct svg_job {
	struct svgtiny_diagram *diagram;
	unsigned int first, count;	/**< Which of its shapes */
	const float *m;			/**< Matrix to the bitmap */
	int width, height;		/**< Size of the bitmap */
	colour back;			/**< Colour below the shapes */
	unsigned int depth;
	bool ok;
};

static bool svg_draw_shapes(const struct redraw_context *ctx,
		struct svgtiny_diagram *d, unsigned int first,
		unsigned int count, const float m[6], const struct rect *clip,
		unsigned int depth);

/** Turn a colour into one of the plotters. */
static colour svg_colour(svgtiny_colour c)
{
	return svgtiny_RED(c) | svgtiny_GREEN(c) << 8 | svgtiny_BLUE(c) << 16;
}

/** Multiply two matrices, the second one is applied first. */
static void svg_multiply(const float a[6], const float b[6], float out[6])
{
	out[0] = a[0] * b[0] + a[2] * b[1];
	out[1] = a[1] * b[0] + a[3] * b[1];
	out[2] = a[0] * b[2] + a[2] * b[3];
	out[3] = a[1] * b[2] + a[3] * b[3];
	out[4] = a[0] * b[4] + a[2] * b[5] + a[4];
	out[5] = a[1] * b[4] + a[3] * b[5] + a[5];
}

/** Get the matrix for the way back, false if there is none. */
static bool svg_invert(const float m[6], float out[6])
{
	double d = (double) m[0] * m[3] - (double) m[1] * m[2];

	if (!isfinite(d) || fabs(d) < 1e-25)
		return false;
	out[0] = m[3] / d;
	out[1] = -m[1] / d;
	out[2] = -m[2] / d;
	out[3] = m[0] / d;
	out[4] = ((double) m[2] * m[5] - (double) m[3] * m[4]) / d;
	out[5] = ((double) m[1] * m[4] - (double) m[0] * m[5]) / d;
	return true;
}

/** Draw shapes on a bitmap over one colour. */
static void svg_paint_job(const struct redraw_context *ctx, void *pw)
{
	struct svg_job *job = pw;
	struct rect all = { 0, 0, job->width, job->height };
	plot_style_t style = { .fill_type = PLOT_OP_TYPE_SOLID,
			.fill_colour = job->back };

	job->ok = ctx->plot->clip(ctx, &all) == NSERROR_OK &&
			ctx->plot->rectangle(ctx, &style, &all) ==
			NSERROR_OK && svg_draw_shapes(ctx, job->diagram,
			job->first, job->count, job->m, &all, job->depth);
}

/**
 * Draw shapes to pixels with an opacity.
 *
 * The shapes are drawn on black and on white, the difference is what can be
 * seen through them.
 *
 * \param job  the shapes, the size and the matrix
 * \return pixels with red in the lowest byte, for the caller to free, or NULL
 */
static uint32_t *svg_draw_apart(struct svg_job *job)
{
	int w = job->width, h = job->height, x, y;
	void *black, *white;
	uint32_t *out = NULL;

	if (guit->bitmap->paint == NULL)
		return NULL;
	black = guit->bitmap->create(w, h, BITMAP_NONE);
	white = guit->bitmap->create(w, h, BITMAP_NONE);
	if (black != NULL && white != NULL) {
		job->back = 0;
		guit->bitmap->paint(black, svg_paint_job, job);
		job->back = 0xffffff;
		if (job->ok)
			guit->bitmap->paint(white, svg_paint_job, job);
		if (job->ok)
			out = malloc((size_t) w * h * sizeof(*out));
	}
	for (y = 0; y < h && out != NULL; y++) {
		const uint8_t *a = guit->bitmap->get_buffer(black) +
				y * guit->bitmap->get_rowstride(black);
		const uint8_t *b = guit->bitmap->get_buffer(white) +
				y * guit->bitmap->get_rowstride(white);

		for (x = 0; x < w; x++, a += 4, b += 4) {
			int see = min(255, 255 - b[1] + a[1]);
			uint32_t pixel = 0;

			if (see > 0)
				pixel = min(255, (a[0] * 255 + see / 2) / see) |
						min(255, (a[1] * 255 + see /
						2) / see) << 8 | min(255,
						(a[2] * 255 + see / 2) /
						see) << 16 | (uint32_t) see <<
						24;
			out[(size_t) y * w + x] = pixel;
		}
	}
	if (black != NULL)
		guit->bitmap->destroy(black);
	if (white != NULL)
		guit->bitmap->destroy(white);
	return out;
}

/** Add the place of a shape to a box, with all control points. */
static void svg_add_area(const struct svgtiny_shape *shape, const float m[6],
		float box[4])
{
	float all[6], x, y, px, py, far = 0;
	unsigned int i, k;

	if (shape->path == NULL && shape->text == NULL && shape->filtering ==
			NULL)
		return;
	if (shape->path == NULL) {
		box[0] = box[1] = -INFINITY;
		box[2] = box[3] = INFINITY;
		return;
	}
	svg_multiply(m, shape->matrix, all);
	if (shape->stroke != svgtiny_TRANSPARENT ||
			shape->stroke_paint != svgtiny_NONE)
		far = shape->stroke_width * hypotf(hypotf(all[0], all[1]),
				hypotf(all[2], all[3])) * max(1,
				shape->miter_limit) / 2;
	for (i = 0; i < shape->path_length; ) {
		int op = shape->path[i++];

		k = op == svgtiny_PATH_BEZIER ? 3 :
				op == svgtiny_PATH_CLOSE ? 0 : 1;
		for (; k > 0 && i + 1 < shape->path_length; k--, i += 2) {
			px = shape->path[i];
			py = shape->path[i + 1];
			x = all[0] * px + all[2] * py + all[4];
			y = all[1] * px + all[3] * py + all[5];
			box[0] = min(box[0], x - far);
			box[1] = min(box[1], y - far);
			box[2] = max(box[2], x + far);
			box[3] = max(box[3], y + far);
		}
	}
}

/** Hide parts of a group with its mask. */
static bool svg_apply_mask(const struct svgtiny_shape *group,
		struct svg_job *job, uint32_t *pixels)
{
	struct svg_job over = *job;
	size_t i, count = (size_t) job->width * job->height;
	uint32_t *mask, v;

	over.diagram = group->mask;
	over.first = 0;
	over.count = group->mask->shape_count;
	mask = svg_draw_apart(&over);
	if (mask == NULL)
		return false;
	for (i = 0; i < count; i++) {
		v = mask[i] >> 24;
		if (group->mask_alpha == 0)
			v = v * (((mask[i] & 255) * 13926 + (mask[i] >> 8 &
					255) * 46884 + (mask[i] >> 16 & 255) *
					4726) >> 8) / (255 * 256);
		v = (pixels[i] >> 24) * v / 255;
		pixels[i] = (pixels[i] & 0xffffff) | v << 24;
	}
	free(mask);
	return true;
}

/** Make a picture with exact colours from pixels, which are freed. */
static bool svg_to_picture(uint32_t *pixels, int w, int h,
		struct picture *out)
{
	size_t i, count = (size_t) w * h;

	out->w = w;
	out->h = h;
	out->dot = pixels == NULL ? NULL : malloc(count * sizeof(*out->dot));
	for (i = 0; i < count && out->dot != NULL; i++) {
		uint32_t v = pixels[i];
		float a = (v >> 24) / 255.f, k = a / 255;

		out->dot[i] = (struct dot) { (v & 255) * k, (v >> 8 & 255) * k,
				(v >> 16 & 255) * k, a };
	}
	free(pixels);
	return out->dot != NULL;
}

/* exported function documented in image/svg.h */
void svg_draw_filter_image(const struct svg_filter_place *at,
		const struct svgtiny_primitive *p, const float part[4],
		const struct rect *cut, struct picture *out)
{
	float m[6] = { at->sx, 0, 0, at->sy, at->tx, at->ty };
	struct svg_job job = { .diagram = p->drawing, .m = m, .depth = 2,
			.width = out->w, .height = out->h };
	struct picture drawn;

	if (p->drawing == NULL)
		return;
	if (at->in_box) {
		m[4] += at->box[0] * at->sx;
		m[5] += at->box[1] * at->sy;
	}
	if (p->part[0].kind != svgtiny_LENGTH_UNSET)
		m[4] = part[0];
	if (p->part[1].kind != svgtiny_LENGTH_UNSET)
		m[5] = part[1];
	job.count = p->drawing->shape_count;
	if (svg_to_picture(svg_draw_apart(&job), out->w, out->h, &drawn)) {
		free(out->dot);
		out->dot = drawn.dot;
	}
}

/** Get a pixel between the pixels of a picture, without its opacity. */
static uint32_t svg_dot_between(const struct picture *p, float x, float y,
		float opacity)
{
	float sum[4] = { 0, 0, 0, 0 }, fx, fy, k;
	int px = floorf(x), py = floorf(y), i, c;

	fx = x - px;
	fy = y - py;
	for (i = 0; i < 4; i++) {
		int ix = px + (i & 1), iy = py + (i >> 1);
		const float *d;

		k = ((i & 1) ? fx : 1 - fx) * ((i >> 1) ? fy : 1 - fy);
		if (ix < 0 || iy < 0 || ix >= p->w || iy >= p->h || k <= 0)
			continue;
		d = &p->dot[(size_t) iy * p->w + ix].r;
		for (c = 0; c < 4; c++)
			sum[c] += d[c] * k;
	}
	if (sum[3] <= 0)
		return 0;
	k = 255 / sum[3];
	return (uint32_t) (min(sum[0] * k, 255.f) + 0.5f) |
			(uint32_t) (min(sum[1] * k, 255.f) + 0.5f) << 8 |
			(uint32_t) (min(sum[2] * k, 255.f) + 0.5f) << 16 |
			(uint32_t) (min(sum[3], 1.f) * opacity * 255 + 0.5f) <<
			24;
}

/** Put a picture on a surface through a matrix. */
static bool svg_put_picture(const struct redraw_context *ctx,
		const struct picture *p, const float m[6],
		const struct rect *area, float opacity)
{
	int w = area->x1 - area->x0, h = area->y1 - area->y0, x, y;
	float k = 1 / (m[0] * m[3] - m[1] * m[2]);
	void *b = guit->bitmap->create(w, h, BITMAP_CLEAR);
	bool ok;

	if (b == NULL)
		return true;
	for (y = 0; y < h; y++) {
		uint32_t *row = (uint32_t *) (void *) (guit->bitmap->
				get_buffer(b) + y *
				guit->bitmap->get_rowstride(b));

		for (x = 0; x < w; x++) {
			float dx = x + area->x0 + 0.5f - m[4];
			float dy = y + area->y0 + 0.5f - m[5];

			row[x] = svg_dot_between(p, (m[3] * dx - m[2] * dy) *
					k - 0.5f, (m[0] * dy - m[1] * dx) * k -
					0.5f, opacity);
		}
	}
	guit->bitmap->set_opaque(b, false);
	guit->bitmap->modified(b);
	ok = ctx->plot->bitmap(ctx, b, area->x0, area->y0, w, h, 0xffffff,
			BITMAPF_NONE) == NSERROR_OK;
	if (ctx->plot->flush != NULL)
		ctx->plot->flush(ctx);
	guit->bitmap->destroy(b);
	return ok;
}

/** Find the area that a rectangle has after a matrix. */
static void svg_map_box(const float m[6], const float in[4], float out[4])
{
	int i;

	out[0] = out[1] = INFINITY;
	out[2] = out[3] = -INFINITY;
	for (i = 0; i < 4; i++) {
		float x = in[i & 1 ? 2 : 0], y = in[i & 2 ? 3 : 1];
		float px = m[0] * x + m[2] * y + m[4];
		float py = m[1] * x + m[3] * y + m[5];

		out[0] = min(out[0], px);
		out[1] = min(out[1], py);
		out[2] = max(out[2], px);
		out[3] = max(out[3], py);
	}
}

/**
 * Find the pixels that filters work on.
 *
 * \param group  first shape of the group
 * \param place  where the filters are used, the pixels start at 0, 0
 * \param m      matrix from the drawing to these pixels
 * \param back   matrix from the surface to these pixels
 * \param clip   part of the surface that is needed
 * \param area   gets the area
 * \return false if there is nothing to draw
 */
static bool svg_filter_area(const struct svgtiny_shape *group,
		struct svg_filter_place *place, const float m[6],
		const float back[6], const struct rect *clip,
		struct rect *area)
{
	const struct svgtiny_filtering *f = group->filtering;
	float reach = svg_filter_group(f, place, NULL) + 2, seen[4], one[4];
	float box[4] = { INFINITY, INFINITY, -INFINITY, -INFINITY };
	float edge[4] = { clip->x0, clip->y0, clip->x1, clip->y1 };
	unsigned int i;

	for (i = 0; i < group->group; i++)
		svg_add_area(group + 1 + i, m, box);
	box[0] -= reach;
	box[1] -= reach;
	box[2] += reach;
	box[3] += reach;
	for (i = 0; i < f->count; i++) {
		if (f->filter[i] == NULL)
			continue;
		svg_filter_region(f->filter[i], place, one);
		box[0] = min(box[0], one[0]);
		box[1] = min(box[1], one[1]);
		box[2] = max(box[2], one[2]);
		box[3] = max(box[3], one[3]);
	}
	svg_map_box(back, edge, seen);
	box[0] = max(box[0], seen[0] - reach);
	box[1] = max(box[1], seen[1] - reach);
	box[2] = min(box[2], seen[2] + reach);
	box[3] = min(box[3], seen[3] + reach);
	if (!(box[0] < box[2] && box[1] < box[3]))
		return false;
	area->x0 = floorf(box[0]);
	area->y0 = floorf(box[1]);
	area->x1 = min(ceilf(box[2]), area->x0 + (float) SIDE_MAX);
	area->y1 = min(ceilf(box[3]), area->y0 + (float) SIDE_MAX);
	return true;
}

/** Hide parts of a picture with the mask of its group. */
static void svg_mask_picture(const struct svgtiny_shape *group,
		struct svg_job *job, struct picture *p)
{
	size_t i, count = (size_t) p->w * p->h;
	uint32_t *cover = malloc(count * sizeof(*cover));

	for (i = 0; cover != NULL && i < count; i++)
		cover[i] = 0xff000000;
	if (cover != NULL && svg_apply_mask(group, job, cover)) {
		for (i = 0; i < count; i++) {
			float k = (cover[i] >> 24) / 255.f;

			p->dot[i].r *= k;
			p->dot[i].g *= k;
			p->dot[i].b *= k;
			p->dot[i].a *= k;
		}
	}
	free(cover);
}

/** Draw a group of shapes that has filters. */
static bool svg_draw_filtered(const struct redraw_context *ctx,
		struct svgtiny_diagram *d, unsigned int which, const float m[6],
		const struct rect *clip, unsigned int depth)
{
	const struct svgtiny_shape *group = &d->shape[which];
	const struct svgtiny_filtering *f = group->filtering;
	struct svg_filter_place place = { .image = svg_draw_filter_image };
	float all[6], back[6], from[6], to[6], own[6], u[6], box[4], out[4];
	struct svg_job job = { .diagram = d, .first = which + 1,
			.count = group->group, .m = own, .depth = depth + 1 };
	struct picture p;
	struct rect area, seen;
	bool ok;

	svg_multiply(m, f->matrix, all);
	place.sx = hypotf(all[0], all[1]);
	place.sy = hypotf(all[2], all[3]);
	if (svg_invert(all, u) == false)
		return true;
	memcpy(place.box, f->box, sizeof(place.box));
	memcpy(place.viewport, f->viewport, sizeof(place.viewport));
	if (all[1] == 0 && all[2] == 0 && all[0] > 0 && all[3] > 0) {
		place.tx = all[4];
		place.ty = all[5];
	}
	back[0] = place.sx;
	back[1] = back[2] = 0;
	back[3] = place.sy;
	back[4] = place.tx;
	back[5] = place.ty;
	svg_multiply(back, u, from);
	if (place.tx != 0 || place.ty != 0 || (all[4] == 0 && all[5] == 0 &&
			all[1] == 0 && all[2] == 0 && all[0] > 0)) {
		memset(from, 0, sizeof(from));
		from[0] = from[3] = 1;
	}
	svg_multiply(from, m, own);
	if (svg_filter_area(group, &place, own, from, clip, &area) == false)
		return true;
	job.width = area.x1 - area.x0;
	job.height = area.y1 - area.y0;
	own[4] -= area.x0;
	own[5] -= area.y0;
	from[4] -= area.x0;
	from[5] -= area.y0;
	place.tx -= area.x0;
	place.ty -= area.y0;
	if (svg_to_picture(svg_draw_apart(&job), job.width, job.height, &p) ==
			false)
		return true;
	svg_filter_group(f, &place, &p);
	if (group->mask != NULL)
		svg_mask_picture(group, &job, &p);
	svg_invert(from, to);
	box[0] = box[1] = 0;
	box[2] = job.width;
	box[3] = job.height;
	svg_map_box(to, box, out);
	seen.x0 = max((float) clip->x0, floorf(out[0]));
	seen.y0 = max((float) clip->y0, floorf(out[1]));
	seen.x1 = min((float) clip->x1, ceilf(out[2]));
	seen.y1 = min((float) clip->y1, ceilf(out[3]));
	ok = seen.x0 >= seen.x1 || seen.y0 >= seen.y1 || svg_put_picture(ctx,
			&p, to, &seen, group->group_opacity);
	free(p.dot);
	return ok;
}

/**
 * Blend a group with the shapes that are drawn before it.
 *
 * The colours are changed so that the group can then be put over the rest.
 *
 * \param first   first shape of what the group is in
 * \param group   the group with its size and matrix
 * \param pixels  pixels of the group with its opacity
 */
static void svg_blend_group(struct svgtiny_diagram *d, unsigned int first,
		const struct svg_job *group, const char *mode,
		uint32_t *pixels)
{
	struct svg_job job = *group;
	size_t i, count = (size_t) job.width * job.height;
	uint32_t *below;
	bool plus = strcmp(mode, "plus-lighter") == 0;

	job.first = first;
	job.count = group->first - 1 - first;
	if (job.count == 0)
		return;
	below = svg_draw_apart(&job);
	for (i = 0; below != NULL && i < count; i++) {
		float a = (pixels[i] >> 24) / 255.f, s[3], b[3], c, all;
		float under = (below[i] >> 24) / 255.f, now = a;
		int k;

		if (a <= 0 || under <= 0)
			continue;
		for (k = 0; k < 3; k++) {
			s[k] = (pixels[i] >> 8 * k & 255) / 255.f;
			b[k] = (below[i] >> 8 * k & 255) / 255.f;
		}
		if (plus) {
			all = min(1.f, a + under);
			now = under >= 1 ? 1 : 1 - (1 - all) / (1 - under);
			for (k = 0; k < 3; k++) {
				c = min(1.f, s[k] * a + b[k] * under);
				s[k] = (c - b[k] * under * (1 - now)) / now;
			}
		} else {
			float own[3] = { s[0], s[1], s[2] };

			picture_blend(mode, b, s);
			for (k = 0; k < 3; k++)
				s[k] = own[k] * (1 - under) + s[k] * under;
		}
		pixels[i] = (uint32_t) (now * 255 + .5f) << 24;
		for (k = 0; k < 3; k++)
			pixels[i] |= (uint32_t) (max(0.f, min(1.f, s[k])) *
					255 + .5f) << 8 * k;
	}
	free(below);
}

/** Draw a group of shapes as one picture. */
static bool svg_draw_group(const struct redraw_context *ctx,
		struct svgtiny_diagram *d, unsigned int first,
		unsigned int which, const float m[6],
		const struct rect *clip, unsigned int depth)
{
	const struct svgtiny_shape *group = &d->shape[which];
	float box[4] = { INFINITY, INFINITY, -INFINITY, -INFINITY }, moved[6];
	struct svg_job job = { .diagram = d, .first = which + 1,
			.count = group->group, .m = moved, .depth = depth + 1 };
	float opacity = group->group_opacity;
	uint32_t *pixels;
	void *out;
	int x0, y0, x, y;
	bool ok;

	for (x = 0; x < (int) group->group; x++)
		svg_add_area(group + 1 + x, m, box);
	if (!(box[0] < clip->x1 && box[1] < clip->y1 && box[2] > clip->x0 &&
			box[3] > clip->y0))
		return true;
	x0 = max((float) clip->x0, floorf(box[0]) - 1);
	y0 = max((float) clip->y0, floorf(box[1]) - 1);
	job.width = min((float) clip->x1, ceilf(box[2]) + 1) - x0;
	job.height = min((float) clip->y1, ceilf(box[3]) + 1) - y0;
	if (job.width <= 0 || job.height <= 0 || job.width > SIDE_MAX ||
			job.height > SIDE_MAX)
		return true;
	memcpy(moved, m, sizeof(moved));
	moved[4] -= x0;
	moved[5] -= y0;
	pixels = svg_draw_apart(&job);
	if (pixels == NULL)
		return true;
	if (group->mask != NULL && svg_apply_mask(group, &job, pixels) ==
			false) {
		free(pixels);
		return true;
	}
	for (x = 0; x < job.width * job.height && group->blend[0] != '\0'; x++)
		pixels[x] = (pixels[x] & 0xffffff) | (uint32_t) ((pixels[x] >>
				24) * opacity + 0.5f) << 24;
	if (group->blend[0] != '\0') {
		opacity = 1;
		svg_blend_group(d, first, &job, group->blend, pixels);
	}
	out = guit->bitmap->create(job.width, job.height, BITMAP_CLEAR);
	ok = out != NULL;
	for (y = 0; y < job.height && ok; y++) {
		uint32_t *row = (uint32_t *) (void *) (guit->bitmap->
				get_buffer(out) + y *
				guit->bitmap->get_rowstride(out));

		for (x = 0; x < job.width; x++) {
			uint32_t v = pixels[(size_t) y * job.width + x];

			row[x] = (v & 0xffffff) | (uint32_t) ((v >> 24) *
					opacity + 0.5f) << 24;
		}
	}
	free(pixels);
	if (ok == false)
		return true;
	guit->bitmap->set_opaque(out, false);
	guit->bitmap->modified(out);
	ok = ctx->plot->bitmap(ctx, out, x0, y0, job.width, job.height,
			0xffffff, BITMAPF_NONE) == NSERROR_OK;
	if (ctx->plot->flush != NULL)
		ctx->plot->flush(ctx);
	guit->bitmap->destroy(out);
	return ok;
}

/** Draw the tile of a pattern in the size that is needed. */
static bool svg_make_tile(struct svgtiny_paint *paint, const float m[6],
		unsigned int depth)
{
	float all[6], to[6] = { 1, 0, 0, 1, 0, 0 };
	struct svg_job job = { .diagram = paint->tile, .m = to,
			.count = paint->tile->shape_count, .depth = depth + 1 };

	svg_multiply(m, paint->matrix, all);
	job.width = max(1, min((float) TILE_MAX, roundf(paint->width *
			hypotf(all[0], all[1]))));
	job.height = max(1, min((float) TILE_MAX, roundf(paint->height *
			hypotf(all[2], all[3]))));
	if (paint->pixels != NULL && paint->columns == job.width &&
			paint->rows == job.height)
		return true;
	to[0] = job.width / paint->width;
	to[3] = job.height / paint->height;
	free(paint->pixels);
	paint->pixels = svg_draw_apart(&job);
	paint->columns = job.width;
	paint->rows = job.height;
	return paint->pixels != NULL;
}

/**
 * Prepare a paint for the plotter.
 *
 * \param d      drawing with the paint
 * \param which  place of the paint
 * \param m      matrix from the path to the surface
 * \param depth  how many groups and patterns this is in
 * \param out    updated, its stops have to be freed
 * \return false if it can not be used
 */
static bool svg_paint(struct svgtiny_diagram *d, int which, const float m[6],
		unsigned int depth, struct plot_paint *out)
{
	struct svgtiny_paint *paint = &d->paint[which];
	struct plot_stop *stop;
	unsigned int i;

	memset(out, 0, sizeof(*out));
	memcpy(out->matrix, paint->matrix, sizeof(out->matrix));
	if (paint->type == svgtiny_PAINT_PATTERN) {
		if (depth >= DEPTH_MAX || svg_make_tile(paint, m, depth) ==
				false)
			return false;
		out->type = PLOT_PAINT_TILE;
		out->pixels = paint->pixels;
		out->columns = paint->columns;
		out->rows = paint->rows;
		out->width = paint->width;
		out->height = paint->height;
		return true;
	}
	stop = malloc(paint->stop_count * sizeof(*stop));
	if (stop == NULL)
		return false;
	for (i = 0; i < paint->stop_count; i++) {
		svgtiny_colour c = paint->stop[i].color;

		stop[i].offset = paint->stop[i].offset;
		stop[i].part[0] = svgtiny_RED(c);
		stop[i].part[1] = svgtiny_GREEN(c);
		stop[i].part[2] = svgtiny_BLUE(c);
		stop[i].part[3] = paint->stop[i].opacity * 255;
	}
	out->type = paint->type == svgtiny_PAINT_LINEAR ? PLOT_PAINT_LINEAR :
			PLOT_PAINT_RADIAL;
	out->x1 = paint->x1;
	out->y1 = paint->y1;
	out->x2 = paint->x2;
	out->y2 = paint->y2;
	out->r = paint->r;
	out->focus_r = paint->focus_r;
	out->spread = paint->spread == 1 ? PLOT_SPREAD_REFLECT :
			paint->spread == 2 ? PLOT_SPREAD_REPEAT :
			PLOT_SPREAD_PAD;
	out->stop = stop;
	out->stop_count = paint->stop_count;
	return true;
}

/**
 * Collect the shapes that clip a shape.
 *
 * \param d      the drawing
 * \param shape  shape with a clip
 * \param count  updated with their number
 * \return the list for the caller to free, NULL if nothing is left of the
 *         shape
 */
static struct plot_clip *svg_clips(const struct svgtiny_diagram *d,
		const struct svgtiny_shape *shape, unsigned int *count)
{
	const struct svgtiny_clip *clip;
	struct plot_clip *list;
	unsigned int n = 0, i;
	float back[6];
	int which;

	for (which = shape->clip; which != svgtiny_NONE; which = clip->outer) {
		clip = &d->clip[which];
		if (clip->part_count == 0)
			return NULL;
		n += clip->part_count;
	}
	if (svg_invert(shape->matrix, back) == false)
		return NULL;
	list = calloc(n, sizeof(*list));
	*count = n;
	n = 0;
	for (which = shape->clip; which != svgtiny_NONE && list != NULL;
			which = clip->outer) {
		clip = &d->clip[which];
		for (i = 0; i < clip->part_count; i++, n++) {
			list[n].path = clip->part[i].path;
			list[n].length = clip->part[i].path_length;
			list[n].even_odd = clip->part[i].even_odd != 0;
			list[n].joined = i > 0;
			memcpy(list[n].matrix, back, sizeof(back));
		}
	}
	return list;
}

/** Draw a path. */
static bool svg_draw_path(const struct redraw_context *ctx,
		struct svgtiny_diagram *d, const struct svgtiny_shape *shape,
		const float m[6], unsigned int depth)
{
	plot_style_t style = { 0 };
	struct plot_paint fill = { 0 }, stroke = { 0 };
	struct plot_clip *clip = NULL;
	float all[6];
	bool ok = true;

	svg_multiply(m, shape->matrix, all);
	style.fill_type = style.stroke_type = PLOT_OP_TYPE_NONE;
	if (shape->fill != svgtiny_TRANSPARENT) {
		style.fill_type = PLOT_OP_TYPE_SOLID;
		style.fill_colour = svg_colour(shape->fill);
	}
	if (shape->stroke != svgtiny_TRANSPARENT) {
		style.stroke_type = PLOT_OP_TYPE_SOLID;
		style.stroke_colour = svg_colour(shape->stroke);
	}
	if (shape->fill_paint != svgtiny_NONE && svg_paint(d,
			shape->fill_paint, all, depth, &fill)) {
		style.fill_type = PLOT_OP_TYPE_SOLID;
		style.fill_paint = &fill;
	}
	if (shape->stroke_paint != svgtiny_NONE && svg_paint(d,
			shape->stroke_paint, all, depth, &stroke)) {
		style.stroke_type = PLOT_OP_TYPE_SOLID;
		style.stroke_paint = &stroke;
	}
	if (!(shape->stroke_width > 0))
		style.stroke_type = PLOT_OP_TYPE_NONE;
	style.stroke_width = min(shape->stroke_width, 1e6f) * PLOT_STYLE_SCALE;
	style.stroke_size = shape->stroke_width;
	style.stroke_clear = 255 - (int) (255 * shape->stroke_opacity + 0.5f);
	style.fill_clear = 255 - (int) (255 * shape->fill_opacity + 0.5f);
	style.fill_even_odd = shape->even_odd;
	style.stroke_round_end = shape->round_end;
	style.stroke_square_end = shape->square_end;
	style.stroke_round_join = shape->round_join;
	style.stroke_bevel_join = shape->bevel_join;
	style.stroke_miter = shape->miter_limit;
	style.dash = shape->dash;
	style.dash_count = shape->dash_count;
	style.dash_start = shape->dash_start;
	if (shape->clip != svgtiny_NONE) {
		clip = svg_clips(d, shape, &style.clip_count);
		style.clip = clip;
	}
	if ((style.fill_type != PLOT_OP_TYPE_NONE ||
			style.stroke_type != PLOT_OP_TYPE_NONE) &&
			(shape->clip == svgtiny_NONE || clip != NULL))
		ok = ctx->plot->path(ctx, &style, shape->path,
				shape->path_length, all) == NSERROR_OK;
	free(clip);
	free((void *) fill.stop);
	free((void *) stroke.stop);
	return ok;
}

/** Set the font of a text. */
static void svg_font(const struct svgtiny_shape *shape, float scale,
		plot_font_style_t *font)
{
	*font = *plot_style_font;
	font->background = 0xffffff;
	font->foreground = svg_colour(shape->fill);
	font->size = min(shape->text_size * scale * POINTS, 2000.f) *
			PLOT_STYLE_SCALE;
	font->weight = shape->text_bold ? 700 : 400;
	font->flags = shape->text_italic ? FONTF_ITALIC : FONTF_NONE;
	font->family = shape->text_family == svgtiny_SERIF ?
			PLOT_FONT_FAMILY_SERIF : shape->text_family ==
			svgtiny_MONOSPACE ? PLOT_FONT_FAMILY_MONOSPACE :
			PLOT_FONT_FAMILY_SANS_SERIF;
}

/**
 * Draw a text and the texts that follow it.
 *
 * \param shape  the first text
 * \param count  number of texts
 */
static bool svg_draw_text(const struct redraw_context *ctx,
		const struct svgtiny_shape *shape, unsigned int count,
		const float m[6])
{
	float scale = sqrtf(fabsf(m[0] * m[3] - m[1] * m[2])), all = 0;
	float x = m[0] * shape->text_x + m[2] * shape->text_y + m[4];
	float y = m[1] * shape->text_x + m[3] * shape->text_y + m[5];
	plot_font_style_t font = { 0 };
	unsigned int i;
	int width;

	for (i = 0; i < count && shape->text_anchor != 0; i++) {
		svg_font(&shape[i], scale, &font);
		width = 0;
		guit->layout->width(&font, shape[i].text,
				strlen(shape[i].text), &width);
		all += width + (i > 0 ? shape[i].text_x * scale : 0);
	}
	x -= shape->text_anchor == 1 ? all / 2 : all;
	for (i = 0; i < count; i++) {
		svg_font(&shape[i], scale, &font);
		if (i > 0) {
			x += shape[i].text_x * scale;
			y += shape[i].text_y * scale;
		}
		if (font.size > 0 && shape[i].fill != svgtiny_TRANSPARENT &&
				shape[i].fill_opacity > 0 && fabsf(x) < 1e6f &&
				fabsf(y) < 1e6f && ctx->plot->text(ctx, &font,
				roundf(x), roundf(y), shape[i].text,
				strlen(shape[i].text)) != NSERROR_OK)
			return false;
		width = 0;
		if (i + 1 < count)
			guit->layout->width(&font, shape[i].text,
					strlen(shape[i].text), &width);
		x += width;
	}
	return true;
}

/**
 * Draw shapes of a drawing.
 *
 * \param ctx    context to draw with
 * \param d      the drawing
 * \param first  first shape
 * \param count  number of shapes
 * \param m      matrix from the drawing to the surface
 * \param clip   part of the surface that is needed
 * \param depth  how many groups and patterns this is in
 * \return false after a failure of the plotter
 */
static bool svg_draw_shapes(const struct redraw_context *ctx,
		struct svgtiny_diagram *d, unsigned int first,
		unsigned int count, const float m[6], const struct rect *clip,
		unsigned int depth)
{
	const struct svgtiny_shape *shape;
	unsigned int i, n, end = first + count;
	bool ok = true;

	for (i = first; i < end && ok; i += n) {
		shape = &d->shape[i];
		n = 1;
		if (shape->path != NULL) {
			ok = svg_draw_path(ctx, d, shape, m, depth);
		} else if (shape->text != NULL) {
			while (i + n < end && shape[n].text != NULL &&
					shape[n].text_follows)
				n++;
			ok = svg_draw_text(ctx, shape, n, m);
		} else if (shape->filtering != NULL) {
			n = shape->group + 1;
			if (depth < DEPTH_MAX)
				ok = svg_draw_filtered(ctx, d, i, m, clip,
						depth);
		} else if (shape->group > 0) {
			n = shape->group + 1;
			if (depth < DEPTH_MAX)
				ok = svg_draw_group(ctx, d, first, i, m, clip,
						depth);
		}
	}
	return ok;
}

/* exported function documented in image/svg.h */
bool svg_draw_diagram(const struct redraw_context *ctx,
		struct svgtiny_diagram *d, const float m[6],
		const struct rect *clip)
{
	return svg_draw_shapes(ctx, d, 0, d->shape_count, m, clip, 0);
}

/**
 * Redraw a CONTENT_SVG.
 */

static bool
svg_redraw_internal(svg_content *svg,
		    int x,
		    int y,
		    int width,
		    int height,
		    const struct rect *clip,
		    const struct redraw_context *ctx,
		    float scale,
		    colour background_colour)
{
	struct svgtiny_diagram *diagram = svg->diagram;
	float transform[6];

	assert(diagram);
	if (diagram->width <= 0 || diagram->height <= 0)
		return true;

	transform[0] = (float) width / (float) diagram->width;
	transform[1] = 0;
	transform[2] = 0;
	transform[3] = (float) height / (float) diagram->height;
	transform[4] = x;
	transform[5] = y;
	return svg_draw_shapes(ctx, diagram, 0, diagram->shape_count,
			transform, clip, 0);
}


static bool
svg_redraw_tiled_internal(svg_content *svg,
			  struct content_redraw_data *data,
			  const struct rect *clip,
			  const struct redraw_context *ctx)
{
	/* Tiled redraw required.  SVG repeats to extents of clip
	 * rectangle, in x, y or both directions */
	int x, y, x0, y0, x1, y1;

	x = x0 = data->x;
	y = y0 = data->y;

	/* Find the redraw boundaries to loop within */
	if (data->repeat_x) {
		for (; x0 > clip->x0; x0 -= data->width);
		x1 = clip->x1;
	} else {
		x1 = x + 1;
	}
	if (data->repeat_y) {
		for (; y0 > clip->y0; y0 -= data->height);
		y1 = clip->y1;
	} else {
		y1 = y + 1;
	}

	/* Repeatedly plot the SVG across the area */
	for (y = y0; y < y1; y += data->height) {
		for (x = x0; x < x1; x += data->width) {
			struct rect r = *clip;

			r.x0 = max(r.x0, x);
			r.y0 = max(r.y0, y);
			r.x1 = min(r.x1, x + data->width);
			r.y1 = min(r.y1, y + data->height);
			if (r.x0 >= r.x1 || r.y0 >= r.y1)
				continue;
			if (ctx->plot->clip(ctx, &r) != NSERROR_OK)
				return false;
			if (!svg_redraw_internal(svg, x, y,
						 data->width, data->height,
						 &r, ctx, data->scale,
						 data->background_colour)) {
				return false;
			}
		}
	}

	return true;
}


/**
 * Redraw a CONTENT_SVG.
 */
static bool
svg_redraw(struct content *c,
	   struct content_redraw_data *data,
	   const struct rect *clip,
	   const struct redraw_context *ctx)
{
	svg_content *svg = (svg_content *)c;

	if ((data->width <= 0) && (data->height <= 0)) {
		/* No point trying to plot SVG if it does not occupy a valid
		 * area */
		return true;
	}

	svg_fit(svg, data->width, data->height);

	if ((data->repeat_x == false) && (data->repeat_y == false)) {
		/* Simple case: SVG is not tiled */
		return svg_redraw_internal(svg, data->x, data->y,
				data->width, data->height,
				clip, ctx, data->scale,
				data->background_colour);
	}

	return svg_redraw_tiled_internal(svg, data, clip, ctx);
}


/* exported function documented in image/svg.h */
bool svg_own_size(struct content *c, float *width, float *height,
		float *ratio)
{
	svg_content *svg = (svg_content *) c;

	if (c->handler->redraw != svg_redraw)
		return false;
	if (svg->current_width == INT_MAX)
		svg_fit(svg, 300, 150);
	*width = max(svg->diagram->own_width, 0);
	*height = max(svg->diagram->own_height, 0);
	*ratio = svg->diagram->ratio;
	return true;
}

/* exported function documented in image/svg.h */
void svg_set_size(struct content *c, int width, int height)
{
	if (c->handler->redraw == svg_redraw)
		svg_fit((svg_content *) c, width, height);
}


/**
 * Destroy a CONTENT_SVG and free all resources it owns.
 */

static void svg_destroy(struct content *c)
{
	svg_content *svg = (svg_content *) c;

	svg_release(svg);
}


static nserror svg_clone(const struct content *old, struct content **newc)
{
	svg_content *svg;
	nserror error;

	svg = calloc(1, sizeof(svg_content));
	if (svg == NULL)
		return NSERROR_NOMEM;

	error = content__clone(old, &svg->base);
	if (error != NSERROR_OK) {
		content_destroy(&svg->base);
		return error;
	}

	/* Simply replay create/convert */
	error = svg_create_svg_data(svg);
	if (error != NSERROR_OK) {
		content_destroy(&svg->base);
		return error;
	}

	if (old->status == CONTENT_STATUS_READY ||
			old->status == CONTENT_STATUS_DONE) {
		if (svg_convert(&svg->base) == false) {
			content_destroy(&svg->base);
			return NSERROR_CLONE_FAILED;
		}
	}

	*newc = (struct content *) svg;

	return NSERROR_OK;
}

static content_type svg_content_type(void)
{
	return CONTENT_IMAGE;
}

static const content_handler svg_content_handler = {
	.create = svg_create,
	.data_complete = svg_convert,
	.reformat = svg_reformat,
	.destroy = svg_destroy,
	.redraw = svg_redraw,
	.clone = svg_clone,
	.type = svg_content_type,
	.no_share = true
};

static const char *svg_types[] = {
	"image/svg",
	"image/svg+xml"
};


CONTENT_FACTORY_REGISTER_TYPES(svg, svg_types, svg_content_handler);
