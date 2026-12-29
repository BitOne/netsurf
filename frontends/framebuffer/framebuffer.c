/*
 * Copyright 2008 Vincent Sanders <vince@simtec.co.uk>
 *
 * Framebuffer interface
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

#include <stdio.h>
#include <stdbool.h>
#include <stdlib.h>
#include <string.h>

#include <libnsfb.h>
#include <libnsfb_plot.h>
#include <libnsfb_event.h>
#include <libnsfb_cursor.h>

#include "utils/utils.h"
#include "utils/log.h"
#include "utils/utf8.h"
#include "utils/linebreak.h"
#include "netsurf/browser_window.h"
#include "netsurf/plotters.h"
#include "netsurf/bitmap.h"

#include "framebuffer/gui.h"
#include "framebuffer/fbtk.h"
#include "framebuffer/framebuffer.h"
#include "framebuffer/path.h"
#include "framebuffer/font.h"
#include "framebuffer/bitmap.h"

/* netsurf framebuffer library handle */
static nsfb_t *nsfb;


/**
 * \brief Sets a clip rectangle for subsequent plot operations.
 *
 * \param ctx The current redraw context.
 * \param clip The rectangle to limit all subsequent plot
 *              operations within.
 * \return NSERROR_OK on success else error code.
 */
static nserror
framebuffer_plot_clip(const struct redraw_context *ctx, const struct rect *clip)
{
	nsfb_bbox_t nsfb_clip;
	nsfb_clip.x0 = clip->x0;
	nsfb_clip.y0 = clip->y0;
	nsfb_clip.x1 = clip->x1;
	nsfb_clip.y1 = clip->y1;

	if (!nsfb_plot_set_clip(nsfb, &nsfb_clip)) {
		return NSERROR_INVALID;
	}
	return NSERROR_OK;
}


/**
 * Plots an arc
 *
 * plot an arc segment around (x,y), anticlockwise from angle1
 *  to angle2. Angles are measured anticlockwise from
 *  horizontal, in degrees.
 *
 * \param ctx The current redraw context.
 * \param style Style controlling the arc plot.
 * \param x The x coordinate of the arc.
 * \param y The y coordinate of the arc.
 * \param radius The radius of the arc.
 * \param angle1 The start angle of the arc.
 * \param angle2 The finish angle of the arc.
 * \return NSERROR_OK on success else error code.
 */
static nserror
framebuffer_plot_arc(const struct redraw_context *ctx,
	       const plot_style_t *style,
	       int x, int y, int radius, int angle1, int angle2)
{
	if (!nsfb_plot_arc(nsfb, x, y, radius, angle1, angle2, style->fill_colour)) {
		return NSERROR_INVALID;
	}
	return NSERROR_OK;
}


/**
 * Plots a circle
 *
 * Plot a circle centered on (x,y), which is optionally filled.
 *
 * \param ctx The current redraw context.
 * \param style Style controlling the circle plot.
 * \param x x coordinate of circle centre.
 * \param y y coordinate of circle centre.
 * \param radius circle radius.
 * \return NSERROR_OK on success else error code.
 */
static nserror
framebuffer_plot_disc(const struct redraw_context *ctx,
		const plot_style_t *style,
		int x, int y, int radius)
{
	nsfb_bbox_t ellipse;
	ellipse.x0 = x - radius;
	ellipse.y0 = y - radius;
	ellipse.x1 = x + radius;
	ellipse.y1 = y + radius;

	if (style->fill_type != PLOT_OP_TYPE_NONE) {
		nsfb_plot_ellipse_fill(nsfb, &ellipse, style->fill_colour);
	}

	if (style->stroke_type != PLOT_OP_TYPE_NONE) {
		nsfb_plot_ellipse(nsfb, &ellipse, style->stroke_colour);
	}
	return NSERROR_OK;
}


/**
 * Plots a line
 *
 * plot a line from (x0,y0) to (x1,y1). Coordinates are at
 *  centre of line width/thickness.
 *
 * \param ctx The current redraw context.
 * \param style Style controlling the line plot.
 * \param line A rectangle defining the line to be drawn
 * \return NSERROR_OK on success else error code.
 */
static nserror
framebuffer_plot_line(const struct redraw_context *ctx,
		const plot_style_t *style,
		const struct rect *line)
{
	nsfb_bbox_t rect;
	nsfb_plot_pen_t pen;

	rect.x0 = line->x0;
	rect.y0 = line->y0;
	rect.x1 = line->x1;
	rect.y1 = line->y1;

	if (style->stroke_type != PLOT_OP_TYPE_NONE) {

		if (style->stroke_type == PLOT_OP_TYPE_DOT) {
			pen.stroke_type = NFSB_PLOT_OPTYPE_PATTERN;
			pen.stroke_pattern = 0xAAAAAAAA;
		} else if (style->stroke_type == PLOT_OP_TYPE_DASH) {
			pen.stroke_type = NFSB_PLOT_OPTYPE_PATTERN;
			pen.stroke_pattern = 0xF0F0F0F0;
		} else {
			pen.stroke_type = NFSB_PLOT_OPTYPE_SOLID;
		}

		pen.stroke_colour = style->stroke_colour;
		pen.stroke_width = plot_style_fixed_to_int(style->stroke_width);
		nsfb_plot_line(nsfb, &rect, &pen);
	}

	return NSERROR_OK;
}


/** Mix a colour with what is in a rectangle. */
static void blend_rectangle(const nsfb_bbox_t *rect, const plot_style_t *style)
{
	static uint32_t row[64];
	nsfb_bbox_t clip, loc;
	uint32_t value = (style->fill_colour & 0xffffff) |
			(uint32_t) (255 - style->fill_clear) << 24;
	int i, x, y;

	nsfb_plot_get_clip(nsfb, &clip);
	clip.x0 = max(clip.x0, rect->x0);
	clip.y0 = max(clip.y0, rect->y0);
	clip.x1 = min(clip.x1, rect->x1);
	clip.y1 = min(clip.y1, rect->y1);
	for (i = 0; i < 64; i++)
		row[i] = value;
	for (y = clip.y0; y < clip.y1; y++) {
		for (x = clip.x0; x < clip.x1; x += 64) {
			loc.x0 = x;
			loc.y0 = y;
			loc.x1 = min(x + 64, clip.x1);
			loc.y1 = y + 1;
			nsfb_plot_bitmap(nsfb, &loc, row, loc.x1 - x, 1, 64,
					true);
		}
	}
}

/**
 * Plots a rectangle.
 *
 * The rectangle can be filled an outline or both controlled
 *  by the plot style The line can be solid, dotted or
 *  dashed. Top left corner at (x0,y0) and rectangle has given
 *  width and height.
 *
 * \param ctx The current redraw context.
 * \param style Style controlling the rectangle plot.
 * \param nsrect A rectangle defining the line to be drawn
 * \return NSERROR_OK on success else error code.
 */
static nserror
framebuffer_plot_rectangle(const struct redraw_context *ctx,
		     const plot_style_t *style,
		     const struct rect *nsrect)
{
	nsfb_bbox_t rect;
	bool dotted = false;
	bool dashed = false;

	rect.x0 = nsrect->x0;
	rect.y0 = nsrect->y0;
	rect.x1 = nsrect->x1;
	rect.y1 = nsrect->y1;

	if (style->fill_type != PLOT_OP_TYPE_NONE && style->fill_clear != 0) {
		blend_rectangle(&rect, style);
	} else if (style->fill_type != PLOT_OP_TYPE_NONE) {
		nsfb_plot_rectangle_fill(nsfb, &rect, style->fill_colour);
	}

	if (style->stroke_type != PLOT_OP_TYPE_NONE) {
		if (style->stroke_type == PLOT_OP_TYPE_DOT) {
			dotted = true;
		}

		if (style->stroke_type == PLOT_OP_TYPE_DASH) {
			dashed = true;
		}

		nsfb_plot_rectangle(nsfb, &rect,
				plot_style_fixed_to_int(style->stroke_width),
				style->stroke_colour, dotted, dashed);
	}
	return NSERROR_OK;
}


/**
 * Plot a polygon
 *
 * Plots a filled polygon with straight lines between
 * points. The lines around the edge of the ploygon are not
 * plotted. The polygon is filled with the non-zero winding
 * rule.
 *
 * \param ctx The current redraw context.
 * \param style Style controlling the polygon plot.
 * \param p verticies of polygon
 * \param n number of verticies.
 * \return NSERROR_OK on success else error code.
 */
static nserror
framebuffer_plot_polygon(const struct redraw_context *ctx,
		   const plot_style_t *style,
		   const int *p,
		   unsigned int n)
{
	if (style->fill_clear != 0) {
		static const float same[6] = { 1, 0, 0, 1, 0, 0 };
		plot_style_t fill = *style;
		float path[3 * 32];
		unsigned int i;

		if (n > 32)
			return NSERROR_INVALID;
		for (i = 0; i < n; i++) {
			path[i * 3] = i == 0 ? PLOTTER_PATH_MOVE :
					PLOTTER_PATH_LINE;
			path[i * 3 + 1] = p[i * 2];
			path[i * 3 + 2] = p[i * 2 + 1];
		}
		fill.stroke_type = PLOT_OP_TYPE_NONE;
		return fb_path_draw(nsfb, &fill, path, n * 3, same) ?
				NSERROR_OK : NSERROR_NOMEM;
	}
	if (!nsfb_plot_polygon(nsfb, p, n, style->fill_colour)) {
		return NSERROR_INVALID;
	}
	return NSERROR_OK;
}


/**
 * Plots a path.
 *
 * Path plot consisting of cubic Bezier curves. Line and fill colour is
 *  controlled by the plot style.
 *
 * \param ctx The current redraw context.
 * \param pstyle Style controlling the path plot.
 * \param p elements of path
 * \param n nunber of elements on path
 * \param transform A transform to apply to the path.
 * \return NSERROR_OK on success else error code.
 */
static nserror
framebuffer_plot_path(const struct redraw_context *ctx,
		const plot_style_t *pstyle,
		const float *p,
		unsigned int n,
		const float transform[6])
{
	return fb_path_draw(nsfb, pstyle, p, n, transform) ? NSERROR_OK :
			NSERROR_NOMEM;
}


/**
 * Plot a bitmap
 *
 * Tiled plot of a bitmap image. (x,y) gives the top left
 * coordinate of an explicitly placed tile. From this tile the
 * image can repeat in all four directions -- up, down, left
 * and right -- to the extents given by the current clip
 * rectangle.
 *
 * The bitmap_flags say whether to tile in the x and y
 * directions. If not tiling in x or y directions, the single
 * image is plotted. The width and height give the dimensions
 * the image is to be scaled to.
 *
 * \param ctx The current redraw context.
 * \param bitmap The bitmap to plot
 * \param x The x coordinate to plot the bitmap
 * \param y The y coordiante to plot the bitmap
 * \param width The width of area to plot the bitmap into
 * \param height The height of area to plot the bitmap into
 * \param bg the background colour to alpha blend into
 * \param flags the flags controlling the type of plot operation
 * \return NSERROR_OK on success else error code.
 */
static nserror
framebuffer_plot_bitmap(const struct redraw_context *ctx,
		  struct bitmap *bitmap,
		  int x, int y,
		  int width,
		  int height,
		  colour bg,
		  bitmap_flags_t flags)
{
	nsfb_bbox_t loc;
	nsfb_bbox_t clipbox;
	bool repeat_x = (flags & BITMAPF_REPEAT_X);
	bool repeat_y = (flags & BITMAPF_REPEAT_Y);
	int bmwidth;
	int bmheight;
	int bmstride;
	enum nsfb_format_e bmformat;
	unsigned char *bmptr;
	nsfb_t *bm = (nsfb_t *)bitmap;

	/* x and y define coordinate of top left of of the initial explicitly
	 * placed tile. The width and height are the image scaling and the
	 * bounding box defines the extent of the repeat (which may go in all
	 * four directions from the initial tile).
	 */

	if (!(repeat_x || repeat_y)) {
		/* Not repeating at all, so just plot it */
		loc.x0 = x;
		loc.y0 = y;
		loc.x1 = loc.x0 + width;
		loc.y1 = loc.y0 + height;

		if (!nsfb_plot_copy(bm, NULL, nsfb, &loc)) {
			return NSERROR_INVALID;
		}
		return NSERROR_OK;
	}

	nsfb_plot_get_clip(nsfb, &clipbox);
	nsfb_get_geometry(bm, &bmwidth, &bmheight, &bmformat);
	nsfb_get_buffer(bm, &bmptr, &bmstride);

	/* Optimise tiled plots of 1x1 bitmaps by replacing with a flat fill
	 * of the area.  Can only be done when image is fully opaque. */
	if ((bmwidth == 1) && (bmheight == 1)) {
		if ((*(nsfb_colour_t *)bmptr >> 24) == 0xff) {
			if (!nsfb_plot_rectangle_fill(nsfb, &clipbox,
						      *(nsfb_colour_t *)bmptr)) {
				return NSERROR_INVALID;
			}
			return NSERROR_OK;
		}
	}

	/* Optimise tiled plots of bitmaps scaled to 1x1 by replacing with
	 * a flat fill of the area.  Can only be done when image is fully
	 * opaque. */
	if ((width == 1) && (height == 1)) {
		if (framebuffer_bitmap_get_opaque(bm)) {
			/** TODO: Currently using top left pixel. Maybe centre
			 *        pixel or average value would be better. */
			if (!nsfb_plot_rectangle_fill(nsfb, &clipbox,
						      *(nsfb_colour_t *)bmptr)) {
				return NSERROR_INVALID;
			}
			return NSERROR_OK;
		}
	}

	/* get left most tile position */
	if (repeat_x) {
		for (; x > clipbox.x0; x -= width);
	}

	/* get top most tile position */
	if (repeat_y) {
		for (; y > clipbox.y0; y -= height);
	}

	/* set up top left tile location */
	loc.x0 = x;
	loc.y0 = y;
	loc.x1 = loc.x0 + width;
	loc.y1 = loc.y0 + height;

	/* plot tiling across and down to extents */
	nsfb_plot_bitmap_tiles(nsfb, &loc,
			repeat_x ? ((clipbox.x1 - x) + width  - 1) / width  : 1,
			repeat_y ? ((clipbox.y1 - y) + height - 1) / height : 1,
			(nsfb_colour_t *)bmptr, bmwidth, bmheight,
			bmstride * 8 / 32, bmformat == NSFB_FMT_ABGR8888);

	return NSERROR_OK;
}


#ifdef FB_USE_FREETYPE
/** Paint a glyph that has its own colours. */
static void draw_picture(const FT_Bitmap *from, const nsfb_bbox_t *loc)
{
	nsfb_colour_t *pixels = malloc(from->width * from->rows *
			sizeof(*pixels)), *to = pixels;
	const uint8_t *p;
	unsigned int i, j, a;

	if (pixels == NULL)
		return;
	for (j = 0; j < from->rows; j++) {
		p = from->buffer + (int) j * from->pitch;
		for (i = 0; i < from->width; i++, p += 4) {
			a = p[3];
			*to++ = a == 0 ? 0 : a << 24 |
					min(p[0] * 255u / a, 255u) << 16 |
					min(p[1] * 255u / a, 255u) << 8 |
					min(p[2] * 255u / a, 255u);
		}
	}
	nsfb_plot_bitmap(nsfb, loc, pixels, from->width, from->rows,
			from->width, true);
	free(pixels);
}

/** Paint one glyph in the colour of a style. */
static void draw_glyph(void *pw, FT_BitmapGlyph glyph, int x, int y,
		bool thick)
{
	const struct plot_font_style *fstyle = pw;
	nsfb_bbox_t loc;

	loc.x0 = x + glyph->left;
	loc.y0 = y - glyph->top;
	loc.x1 = loc.x0 + glyph->bitmap.width;
	loc.y1 = loc.y0 + glyph->bitmap.rows;
	if (glyph->bitmap.pixel_mode == FT_PIXEL_MODE_BGRA) {
		if (loc.x1 > loc.x0 && loc.y1 > loc.y0)
			draw_picture(&glyph->bitmap, &loc);
		return;
	}
	if (glyph->bitmap.pixel_mode == FT_PIXEL_MODE_MONO) {
		nsfb_plot_glyph1(nsfb, &loc, glyph->bitmap.buffer,
				glyph->bitmap.pitch, fstyle->foreground);
		return;
	}
	nsfb_plot_glyph8(nsfb, &loc, glyph->bitmap.buffer,
			glyph->bitmap.pitch, fstyle->foreground);
	if (thick) {
		loc.x0++;
		loc.x1++;
		nsfb_plot_glyph8(nsfb, &loc, glyph->bitmap.buffer,
				glyph->bitmap.pitch, fstyle->foreground);
	}
}

/** Where vertical text is painted. */
struct turned_text {
	const struct plot_font_style *fstyle;
	int x; /**< start of the text */
	int y;
	bool left; /**< turned to the left */
};

/** Paint one glyph that is turned by 90 degrees. */
static void draw_turned_glyph(void *pw, FT_BitmapGlyph glyph, int x, int y,
		bool thick)
{
	const struct turned_text *t = pw;
	const FT_Bitmap *from = &glyph->bitmap;
	int width = from->width, rows = from->rows, i, j;
	int along = x + glyph->left, down = y - glyph->top;
	uint8_t *data, *row, value;
	nsfb_bbox_t loc;

	if (width == 0 || rows == 0)
		return;
	data = malloc(width * rows);
	if (data == NULL)
		return;
	for (j = 0; j < rows; j++) {
		row = from->buffer + j * from->pitch;
		for (i = 0; i < width; i++) {
			value = from->pixel_mode == FT_PIXEL_MODE_BGRA ?
					row[i * 4 + 3] :
					from->pixel_mode != FT_PIXEL_MODE_MONO ?
					row[i] : (row[i >> 3] << (i & 7) &
					0x80) != 0 ? 0xff : 0;
			if (t->left)
				data[(width - 1 - i) * rows + j] = value;
			else
				data[i * rows + rows - 1 - j] = value;
		}
	}
	loc.x0 = t->left ? t->x + down : t->x - down - rows;
	loc.y0 = t->left ? t->y - along - width : t->y + along;
	loc.x1 = loc.x0 + rows;
	loc.y1 = loc.y0 + width;
	nsfb_plot_glyph8(nsfb, &loc, data, rows, t->fstyle->foreground);
	if (thick) {
		loc.y0 += t->left ? -1 : 1;
		loc.y1 += t->left ? -1 : 1;
		nsfb_plot_glyph8(nsfb, &loc, data, rows,
				t->fstyle->foreground);
	}
	free(data);
}

/**
 * Get a piece of vertical text whose letters all stand in the same way.
 *
 * \param fstyle   style of the text
 * \param text     the text
 * \param length   its length
 * \param upright  updated to whether they stand upright
 * \return the length of the piece
 */
static size_t turned_piece(const struct plot_font_style *fstyle,
		const char *text, size_t length, bool *upright)
{
	size_t at = 0, next;
	uint32_t c;
	bool up;

	if (fstyle->turn == PLOT_FONT_UPRIGHT) {
		*upright = true;
		return linebreak_cluster(text, length, 0);
	}
	*upright = false;
	if (fstyle->turn != PLOT_FONT_MIXED)
		return length;
	while (at < length) {
		c = utf8_to_ucs4(text + at, length - at);
		next = c < 0x1100 ? utf8_next(text, length, at) :
				linebreak_cluster(text, length, at);
		up = c >= 0x1100 && linebreak_is_wide(c) &&
				(c < 0x3008 || c > 0x301f || c == 0x3012 ||
				c == 0x3013) && c != 0x30fc;
		if (up) {
			*upright = at == 0;
			return at == 0 ? next : at;
		}
		at = next;
	}
	return length;
}

/** Paint vertical text. */
static nserror plot_turned_text(const struct plot_font_style *fstyle, int x,
		int y, const char *text, size_t length)
{
	struct turned_text t = { fstyle, x, y,
			fstyle->turn == PLOT_FONT_LEFT };
	struct plot_font_style flat = *fstyle;
	int along = 0, next, ascent = 0, descent = 0, line, width;
	size_t at, count;
	bool upright;

	flat.turn = PLOT_FONT_FLAT;
	flat.letter_spacing = flat.word_spacing = flat.stretch = 0;
	fb_font_metrics(fstyle, &ascent, &descent, &line);
	for (at = 0; at < length; at += count, along = next) {
		count = turned_piece(fstyle, text + at, length - at,
				&upright);
		if (at + count < length)
			fb_font_width(fstyle, text, at + count, &next);
		if (upright == false) {
			fb_font_draw(fstyle, along, 0, text + at, count,
					draw_turned_glyph, &t);
			continue;
		}
		fb_font_width(&flat, text + at, count, &width);
		line = fstyle->turn == PLOT_FONT_UPRIGHT ? ascent + descent :
				width;
		fb_font_draw(&flat, x + (ascent - descent - width) / 2,
				y + along + (line + ascent - descent) / 2,
				text + at, count, draw_glyph, &flat);
	}
	return NSERROR_OK;
}

/**
 * Text plotting.
 *
 * \param ctx The current redraw context.
 * \param fstyle plot style for this text
 * \param x x coordinate
 * \param y y coordinate
 * \param text UTF-8 string to plot
 * \param length length of string, in bytes
 * \return NSERROR_OK on success else error code.
 */
static nserror
framebuffer_plot_text(const struct redraw_context *ctx,
		const struct plot_font_style *fstyle,
		int x,
		int y,
		const char *text,
		size_t length)
{
	if (fstyle->turned)
		return plot_turned_text(fstyle, x, y, text, length);
	fb_font_draw(fstyle, x, y, text, length, draw_glyph, (void *) fstyle);
	return NSERROR_OK;
}

#else

/**
 * Text plotting.
 *
 * \param ctx The current redraw context.
 * \param fstyle plot style for this text
 * \param x x coordinate
 * \param y y coordinate
 * \param text UTF-8 string to plot
 * \param length length of string, in bytes
 * \return NSERROR_OK on success else error code.
 */
static nserror
framebuffer_plot_text(const struct redraw_context *ctx,
		const struct plot_font_style *fstyle,
		int x,
		int y,
		const char *text,
		size_t length)
{
    enum fb_font_style style = fb_get_font_style(fstyle);
    int size = fb_get_font_size(fstyle);
    const uint8_t *chrp;
    size_t nxtchr = 0;
    nsfb_bbox_t loc;
    uint32_t ucs4;
    int p = FB_FONT_PITCH * size;
    int w = FB_FONT_WIDTH * size;
    int h = FB_FONT_HEIGHT * size;

    y -= ((h * 3) / 4);
    /* the coord is the bottom-left of the pixels offset by 1 to make
     * it work since fb coords are the top-left of pixels */
    y += 1;

    while (nxtchr < length) {
	ucs4 = utf8_to_ucs4(text + nxtchr, length - nxtchr);
	nxtchr = utf8_next(text, length, nxtchr);

	if (!codepoint_displayable(ucs4))
		continue;

	loc.x0 = x;
	loc.y0 = y;
	loc.x1 = loc.x0 + w;
	loc.y1 = loc.y0 + h;

	chrp = fb_get_glyph(ucs4, style, size);
	nsfb_plot_glyph1(nsfb, &loc, chrp, p, fstyle->foreground);

	x += w;

    }

    return NSERROR_OK;
}
#endif


/** Read pixels that are on the screen. */
static nserror framebuffer_plot_read(const struct redraw_context *ctx,
		const struct rect *area, uint32_t *pixels, int stride)
{
	nsfb_bbox_t screen, row;
	int y;

	nsfb_get_geometry(nsfb, &screen.x1, &screen.y1, NULL);
	if (area->x0 < 0 || area->y0 < 0 || area->x1 > screen.x1 ||
			area->y1 > screen.y1)
		return NSERROR_BAD_PARAMETER;
	nsfb_plot_get_clip(nsfb, &screen);
	nsfb_plot_set_clip(nsfb, NULL);
	for (y = area->y0; y < area->y1; y++) {
		row.x0 = area->x0;
		row.y0 = y;
		row.x1 = area->x1;
		row.y1 = y + 1;
		nsfb_plot_readrect(nsfb, &row, pixels + (y - area->y0) *
				stride);
	}
	nsfb_plot_set_clip(nsfb, &screen);
	return NSERROR_OK;
}

/** framebuffer plot operation table */
const struct plotter_table fb_plotters = {
	.clip = framebuffer_plot_clip,
	.arc = framebuffer_plot_arc,
	.disc = framebuffer_plot_disc,
	.line = framebuffer_plot_line,
	.rectangle = framebuffer_plot_rectangle,
	.polygon = framebuffer_plot_polygon,
	.path = framebuffer_plot_path,
	.bitmap = framebuffer_plot_bitmap,
	.text = framebuffer_plot_text,
	.read = framebuffer_plot_read,
	.option_knockout = true,
};


static bool framebuffer_format_from_bpp(int bpp, enum nsfb_format_e *fmt)
{
	switch (bpp) {
	case 32:
		*fmt = NSFB_FMT_XRGB8888;
		break;

	case 24:
		*fmt = NSFB_FMT_RGB888;
		break;

	case 16:
		*fmt = NSFB_FMT_RGB565;
		break;

	case 8:
		*fmt = NSFB_FMT_I8;
		break;

	case 4:
		*fmt = NSFB_FMT_I4;
		break;

	case 1:
		*fmt = NSFB_FMT_I1;
		break;

	default:
		NSLOG(netsurf, INFO, "Bad bits per pixel (%d)\n", bpp);
		return false;
	}

	return true;
}



nsfb_t *
framebuffer_initialise(const char *fename, int width, int height, int bpp)
{
    enum nsfb_type_e fbtype;
    enum nsfb_format_e fbfmt;

    /* bpp is a proxy for the framebuffer format */
    if (framebuffer_format_from_bpp(bpp, &fbfmt) == false) {
	return NULL;
    }

    fbtype = nsfb_type_from_name(fename);
    if (fbtype == NSFB_SURFACE_NONE) {
	NSLOG(netsurf, INFO,
              "The %s surface is not available from libnsfb\n", fename);
	return NULL;
    }

    nsfb = nsfb_new(fbtype);
    if (nsfb == NULL) {
	NSLOG(netsurf, INFO, "Unable to create %s fb surface\n", fename);
	return NULL;
    }

    if (nsfb_set_geometry(nsfb, width, height, fbfmt) == -1) {
	NSLOG(netsurf, INFO, "Unable to set surface geometry\n");
	nsfb_free(nsfb);
	return NULL;
    }

    nsfb_cursor_init(nsfb);

    if (nsfb_init(nsfb) == -1) {
	NSLOG(netsurf, INFO, "Unable to initialise nsfb surface\n");
	nsfb_free(nsfb);
	return NULL;
    }

    return nsfb;

}

bool
framebuffer_resize(nsfb_t *nsfb, int width, int height, int bpp)
{
    enum nsfb_format_e fbfmt;

    /* bpp is a proxy for the framebuffer format */
    if (framebuffer_format_from_bpp(bpp, &fbfmt) == false) {
	return false;
    }

    if (nsfb_set_geometry(nsfb, width, height, fbfmt) == -1) {
	NSLOG(netsurf, INFO, "Unable to change surface geometry\n");
	return false;
    }

    return true;

}

void
framebuffer_finalise(void)
{
    nsfb_free(nsfb);
}

bool
framebuffer_set_cursor(struct fbtk_bitmap *bm)
{
    return nsfb_cursor_set(nsfb, (nsfb_colour_t *)bm->pixdata, bm->width, bm->height, bm->width, bm->hot_x, bm->hot_y);
}

nsfb_t *framebuffer_set_surface(nsfb_t *new_nsfb)
{
	nsfb_t *old_nsfb;
	old_nsfb = nsfb;
	nsfb = new_nsfb;
	return old_nsfb;
}
