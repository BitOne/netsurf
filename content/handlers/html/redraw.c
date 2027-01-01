/*
 * Copyright 2004-2008 James Bursa <bursa@users.sourceforge.net>
 * Copyright 2004-2007 John M Bell <jmb202@ecs.soton.ac.uk>
 * Copyright 2004-2007 Richard Wilson <info@tinct.net>
 * Copyright 2005-2006 Adrian Lees <adrianl@users.sourceforge.net>
 * Copyright 2006 Rob Kendrick <rjek@netsurf-browser.org>
 * Copyright 2008 Michael Drake <tlsa@netsurf-browser.org>
 * Copyright 2009 Paul Blokus <paul_pl@users.sourceforge.net>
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
 *
 * Redrawing CONTENT_HTML implementation.
 */

#include "utils/config.h"
#include <assert.h>
#include <stdbool.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <dom/dom.h>

#include "utils/log.h"
#include "utils/messages.h"
#include "utils/utils.h"
#include "utils/nsoption.h"
#include "utils/corestrings.h"
#include "netsurf/content.h"
#include "netsurf/browser_window.h"
#include "netsurf/plotters.h"
#include "netsurf/bitmap.h"
#include "netsurf/layout.h"
#include "content/content.h"
#include "content/content_protected.h"
#include "content/textsearch.h"
#include "css/utils.h"
#include "desktop/selection.h"
#include "desktop/print.h"
#include "desktop/scrollbar.h"
#include "desktop/browser_private.h"
#include "desktop/textarea.h"
#include "desktop/gui_internal.h"

#include "content/handlers/css/value.h"
#include "content/handlers/image/svg.h"
#include "content/hlcache.h"
#include "html/box.h"
#include "html/control.h"
#include "html/box_inspect.h"
#include "html/box_manipulate.h"
#include "html/font.h"
#include "html/form_internal.h"
#include "html/private.h"
#include "html/layout.h"
#include "html/layout_align.h"
#include "html/layout_text.h"
#include "html/text_decoration.h"
#include "html/text_overflow.h"
#include "html/layers.h"
#include "html/lazy_image.h"
#include "html/scroll_event.h"
#include "html/columns.h"
#include "html/picture.h"
#include "html/canvas.h"
#include "html/media.h"
#include "html/redraw_group.h"
#include "html/layout_contain.h"
#include "html/redraw_layers.h"
#include "html/transform.h"
#include "html/redraw_turn.h"
#include <limits.h>
#include <math.h>
#include "html/object.h"


bool html_redraw_debug = false;

/** Screen position of the top left corner of the visible part of the page. */
static int viewport_x, viewport_y;

/** Part of a block that is painted: CSS 2.1 appendix E. */
enum paint_phase {
	PAINT_BLOCKS,	/**< background and border of blocks */
	PAINT_FLOATS,	/**< floating boxes */
	PAINT_INLINES	/**< text, pictures and controls */
};

/** Phase that is painted now. */
static enum paint_phase phase = PAINT_INLINES;

/** Whether only text is painted, in black, to find where it is. */
static bool text_only;

/** Layer that has layers between its background and its content. */
static const struct html_layer *under_layer;

/** Box with columns whose content is painted for one column */
static const struct box *cut_box;

/** Part of the layer that is painted, see html_layer_parts() */
static int layer_part;

/** Position of the page during a redraw. */
static const struct content_redraw_data *page_data;

/** Area that can be painted and read during a redraw. */
static struct rect screen_area;

/** Layer before which the painting ends, -1 to paint all layers. */
static int stop_layer = -1;

/** How many times a page is painted to know what is below a layer. */
static int stop_depth;

/** Video that hides what is below it in the painted area, or NULL */
static const struct box *cover;

/** Area that is painted when a video hides what is below */
static struct rect cover_area;

/** The video that hides what is below was painted */
static bool cover_seen;

/** Number of effects that what is painted now goes through */
static int cover_depth;

/* exported function documented in html/redraw_layers.h */
void html_redraw_viewport(int *x, int *y)
{
	*x = viewport_x;
	*y = viewport_y;
}

/**
 * Determine if a box has a background that needs drawing
 *
 * \param box  Box to consider
 * \return True if box has a background, false otherwise.
 */
static bool html_redraw_box_has_background(struct box *box)
{
	if (html_paint_has_image(box))
		return true;

	if (box->style != NULL) {
		css_color colour;

		css_computed_background_color(box->style, &colour);

		if (nscss_color_is_transparent(colour) == false)
			return true;
	}

	return false;
}

/**
 * Find the background box for a box
 *
 * \param box  Box to find background box for
 * \return Pointer to background box, or NULL if there is none
 */
static struct box *html_redraw_find_bg_box(struct box *box)
{
	/* Thanks to backwards compatibility, CSS defines the following:
	 *
	 * + If the box is for the root element and it has a background,
	 *   use that (and then process the body box with no special case)
	 * + If the box is for the root element and it has no background,
	 *   then use the background (if any) from the body element as if
	 *   it were specified on the root. Then, when the box for the body
	 *   element is processed, ignore the background.
	 * + For any other box, just use its own styling.
	 */
	const struct box *root = box;

	if (box->parent == NULL) {
		/* Root box */
		if (html_redraw_box_has_background(box))
			return box;

		/* No background on root box: consider body box, if any */
		for (box = box->children; box != NULL && box->style == NULL;)
			box = box->children;
		if (box != NULL && html_redraw_box_has_background(box) &&
				layout_contain_any(box) == false &&
				layout_contain_any(root) == false)
			return box;
	} else if (box->parent != NULL && box->parent->parent == NULL) {
		/* Body box: only render background if root has its own */
		if (html_redraw_box_has_background(box) &&
				(html_redraw_box_has_background(box->parent) ||
				layout_contain_any(box) ||
				layout_contain_any(box->parent)))
			return box;
	} else {
		/* Any other box */
		if (html_redraw_box_has_background(box))
			return box;
	}

	return NULL;
}

/** Whether a page is in a frame of an element, which shows what is behind. */
static bool is_in_frame(const html_content *html)
{
	return html->bw != NULL && html->bw->parent != NULL &&
			html->bw->node != NULL;
}

/** Get the colour behind the whole page, NS_TRANSPARENT if there is none. */
static colour page_colour(const html_content *html)
{
	struct box *box = html->layout;
	css_color color = 0;

	if (box->style == NULL || css_computed_display_static(box->style) ==
			CSS_DISPLAY_NONE)
		return NS_TRANSPARENT;
	box = html_redraw_find_bg_box(box);
	if (box != NULL)
		css_computed_background_color(box->style, &color);
	return color >> 24 != 0xff ? NS_TRANSPARENT : nscss_color_to_ns(color);
}

/**
 * Draw text that goes from right to left, with a part of it highlighted.
 *
 * \param text    the text
 * \param length  its length in bytes
 * \param fstyle  its font, scaled
 * \param x       left edge of the text
 * \param y       top of the text
 * \param clip    area that may be drawn
 * \param height  height of the text
 * \param base    baseline of the text, from its top
 * \param from    start of the part, from the right edge
 * \param to      end of the part, from the right edge
 * \param ctx     redraw context
 */
static bool redraw_marked_rtl(const char *text, size_t length,
		const plot_font_style_t *fstyle, int x, int y,
		const struct rect *clip, int height, int base, int from,
		int to, const struct redraw_context *ctx)
{
	plot_style_t fill = *plot_style_fill_white;
	plot_font_style_t marked = *fstyle;
	struct rect r;
	int width = 0;

	if (ctx->plot->text(ctx, fstyle, x, y + base, text, length) !=
			NSERROR_OK)
		return false;
	guit->layout->width(fstyle, text, length, &width);
	r.x0 = max(x + width - to, clip->x0);
	r.x1 = min(x + width - from, clip->x1);
	r.y0 = max(y, clip->y0);
	r.y1 = min(y + height, clip->y1);
	if (r.x0 >= r.x1 || r.y0 >= r.y1)
		return true;
	fill.fill_colour = marked.background = fstyle->foreground;
	marked.foreground = colour_to_bw_furthest(fill.fill_colour);
	return ctx->plot->clip(ctx, &r) == NSERROR_OK &&
			ctx->plot->rectangle(ctx, &fill, &r) == NSERROR_OK &&
			ctx->plot->text(ctx, &marked, x, y + base, text,
			length) == NSERROR_OK &&
			ctx->plot->clip(ctx, clip) == NSERROR_OK;
}

/**
 * Redraw a short text string, complete with highlighting
 * (for selection/search)
 *
 * \param utf8_text pointer to UTF-8 text string
 * \param utf8_len  length of string, in bytes
 * \param offset    byte offset within textual representation
 * \param space     width of space that follows string (0 = no space)
 * \param fstyle    text style to use (pass text size unscaled)
 * \param x         x ordinate at which to plot text
 * \param y         y ordinate at which to plot text
 * \param clip      pointer to current clip rectangle
 * \param height    height of text string
 * \param scale     current display scale (1.0 = 100%)
 * \param excluded  exclude this text string from the selection
 * \param c         Content being redrawn.
 * \param sel       Selection context
 * \param search    Search context
 * \param ctx	    current redraw context
 * \return true iff successful and redraw should proceed
 */

static bool
text_redraw(const char *utf8_text,
	    size_t utf8_len,
	    size_t offset,
	    int space,
	    const plot_font_style_t *fstyle,
	    int x,
	    int y,
	    const struct rect *clip,
	    int height,
	    int baseline,
	    float scale,
	    bool excluded,
	    struct content *c,
	    const struct selection *sel,
	    const struct redraw_context *ctx)
{
	bool highlighted = false;
	plot_font_style_t plot_fstyle = *fstyle;
	nserror res;

	/* Need scaled text size to pass to plotters */
	plot_font_style_scale(&plot_fstyle, scale);

	/* is this box part of a selection? */
	if (!excluded && ctx->interactive == true) {
		unsigned len = utf8_len + (space ? 1 : 0);
		unsigned start_idx;
		unsigned end_idx;

		/* first try the browser window's current selection */
		if (selection_highlighted(sel,
					  offset,
					  offset + len,
					  &start_idx,
					  &end_idx)) {
			highlighted = true;
		}

		/* what about the current search operation, if any? */
		if (!highlighted &&
		    (c->textsearch.context != NULL) &&
		    content_textsearch_ishighlighted(c->textsearch.context,
						     offset,
						     offset + len,
						     &start_idx,
						     &end_idx)) {
			highlighted = true;
		}

		/* \todo make search terms visible within selected text */
		if (highlighted) {
			struct rect r;
			unsigned endtxt_idx = end_idx;
			bool clip_changed = false;
			bool text_visible = true;
			int startx, endx;
			plot_style_t pstyle_fill_hback = *plot_style_fill_white;
			plot_font_style_t fstyle_hback = plot_fstyle;

			if (end_idx > utf8_len) {
				/* adjust for trailing space, not present in
				 * utf8_text */
				assert(end_idx == utf8_len + 1);
				endtxt_idx = utf8_len;
			}

			res = guit->layout->width(fstyle,
						  utf8_text, start_idx,
						  &startx);
			if (res != NSERROR_OK) {
				startx = 0;
			}

			res = guit->layout->width(fstyle,
						  utf8_text, endtxt_idx,
						  &endx);
			if (res != NSERROR_OK) {
				endx = 0;
			}

			if ((fstyle->flags & FONTF_RTL) != 0)
				return redraw_marked_rtl(utf8_text, utf8_len,
						&plot_fstyle, x, y, clip,
						height * scale, baseline *
						scale, startx * scale,
						(endx + (end_idx > utf8_len ?
						space : 0)) * scale, ctx);

			/* is there a trailing space that should be highlighted
			 * as well? */
			if (end_idx > utf8_len) {
					endx += space;
			}

			if (scale != 1.0) {
				startx *= scale;
				endx *= scale;
			}

			/* draw any text preceding highlighted portion */
			if ((start_idx > 0) &&
			    (ctx->plot->text(ctx,
					     &plot_fstyle,
					     x,
					     y + (int)(baseline * scale),
					     utf8_text,
					     start_idx) != NSERROR_OK))
				return false;

			pstyle_fill_hback.fill_colour = fstyle->foreground;

			/* highlighted portion */
			r.x0 = x + startx;
			r.y0 = y;
			r.x1 = x + endx;
			r.y1 = y + height * scale;
			res = ctx->plot->rectangle(ctx, &pstyle_fill_hback, &r);
			if (res != NSERROR_OK) {
				return false;
			}

			if (start_idx > 0) {
				int px0 = max(x + startx, clip->x0);
				int px1 = min(x + endx, clip->x1);

				if (px0 < px1) {
					r.x0 = px0;
					r.y0 = clip->y0;
					r.x1 = px1;
					r.y1 = clip->y1;
					res = ctx->plot->clip(ctx, &r);
					if (res != NSERROR_OK) {
						return false;
					}

					clip_changed = true;
				} else {
					text_visible = false;
				}
			}

			fstyle_hback.background =
				pstyle_fill_hback.fill_colour;
			fstyle_hback.foreground = colour_to_bw_furthest(
				pstyle_fill_hback.fill_colour);

			if (text_visible &&
			    (ctx->plot->text(ctx,
					     &fstyle_hback,
					     x,
					     y + (int)(baseline * scale),
					     utf8_text,
					     endtxt_idx) != NSERROR_OK)) {
				return false;
			}

			/* draw any text succeeding highlighted portion */
			if (endtxt_idx < utf8_len) {
				int px0 = max(x + endx, clip->x0);
				if (px0 < clip->x1) {

					r.x0 = px0;
					r.y0 = clip->y0;
					r.x1 = clip->x1;
					r.y1 = clip->y1;
					res = ctx->plot->clip(ctx, &r);
					if (res != NSERROR_OK) {
						return false;
					}

					clip_changed = true;

					res = ctx->plot->text(ctx,
							      &plot_fstyle,
							      x,
							      y + (int)(baseline * scale),
							      utf8_text,
							      utf8_len);
					if (res != NSERROR_OK) {
						return false;
					}
				}
			}

			if (clip_changed &&
			    (ctx->plot->clip(ctx, clip) != NSERROR_OK)) {
				return false;
			}
		}
	}

	if (!highlighted) {
		res = ctx->plot->text(ctx,
				      &plot_fstyle,
				      x,
				      y + (int) (baseline * scale),
				      utf8_text,
				      utf8_len);
		if (res != NSERROR_OK) {
			return false;
		}
	}
	return true;
}


/**
 * Plot a file upload input.
 *
 * \param  x	     left coordinate
 * \param  y	     top coordinate
 * \param  width     dimensions of input
 * \param  height    dimensions of input
 * \param  box	     box of input
 * \param  scale     scale for redraw
 * \param  background_colour  current background colour
 * \param  unit_len_ctx   Length conversion context
 * \param  ctx	     current redraw context
 * \return true if successful, false otherwise
 */

static bool html_redraw_file(int x, int y, int width, int height,
		struct box *box, float scale, colour background_colour,
		const css_unit_ctx *unit_len_ctx,
		const struct redraw_context *ctx)
{
	int text_width;
	const char *text;
	size_t length;
	plot_font_style_t fstyle;
	nserror res;

	font_plot_style_from_css(unit_len_ctx, box->style, &fstyle);
	fstyle.background = background_colour;

	if (box->gadget->value) {
		text = box->gadget->value;
	} else {
		text = messages_get("Form_Drop");
	}
	length = strlen(text);

	res = guit->layout->width(&fstyle, text, length, &text_width);
	if (res != NSERROR_OK) {
		return false;
	}
	text_width *= scale;
	plot_font_style_scale(&fstyle, scale);
	if (width < text_width + 8) {
		x = x + width - text_width - 4;
	} else {
		x = x + 4;
	}

	res = ctx->plot->text(ctx, &fstyle, x, y + height * 0.75, text, length);
	if (res != NSERROR_OK) {
		return false;
	}
	return true;
}


/**
 * Plot background images.
 *
 * The reason for the presence of \a background is the backwards compatibility
 * mess that is backgrounds on &lt;body&gt;. The background will be drawn relative
 * to \a box, using the background information contained within \a background.
 *
 * \param  x	  coordinate of box
 * \param  y	  coordinate of box
 * \param  box	  box to draw background image of
 * \param  scale  scale for redraw
 * \param  clip   current clip rectangle
 * \param  background_colour  current background colour
 * \param  background  box containing background details (usually \a box)
 * \param  unit_len_ctx  Length conversion context
 * \param  ctx      current redraw context
 * \return true if successful, false otherwise
 */

static bool html_redraw_background(int x, int y, struct box *box, float scale,
		const struct rect *clip, colour *background_colour,
		struct box *background,
		const css_unit_ctx *unit_len_ctx,
		const struct redraw_context *ctx)
{
	bool repeat_x = false;
	bool repeat_y = false;
	bool plot_colour = true;
	bool plot_content;
	bool clip_to_children = false;
	struct box *clip_box = box;
	int ox = x, oy = y;
	int width, height;
	css_fixed hpos = 0, vpos = 0;
	css_unit hunit = CSS_UNIT_PX, vunit = CSS_UNIT_PX;
	struct box *parent;
	struct rect r = *clip;
	css_color bgcol;
	plot_style_t pstyle_fill_bg = {
		.fill_type = PLOT_OP_TYPE_SOLID,
		.fill_colour = *background_colour,
	};
	nserror res;

	if (ctx->background_images == false)
		return true;

	plot_content = (background->background != NULL);

	if (plot_content) {
		if (!box->parent) {
			/* Root element, special case:
			 * background origin calc. is based on margin box */
			x -= box->margin[LEFT] * scale;
			y -= box->margin[TOP] * scale;
			width = box->margin[LEFT] + box->padding[LEFT] +
					box->width + box->padding[RIGHT] +
					box->margin[RIGHT];
			height = box->margin[TOP] + box->padding[TOP] +
					box->height + box->padding[BOTTOM] +
					box->margin[BOTTOM];
		} else {
			width = box->padding[LEFT] + box->width +
					box->padding[RIGHT];
			height = box->padding[TOP] + box->height +
					box->padding[BOTTOM];
		}
		/* handle background-repeat */
		switch (css_computed_background_repeat(background->style)) {
		case CSS_BACKGROUND_REPEAT_REPEAT:
			repeat_x = repeat_y = true;
			/* optimisation: only plot the colour if
			 * bitmap is not opaque */
			plot_colour = !content_get_opaque(background->background);
			break;

		case CSS_BACKGROUND_REPEAT_REPEAT_X:
			repeat_x = true;
			break;

		case CSS_BACKGROUND_REPEAT_REPEAT_Y:
			repeat_y = true;
			break;

		case CSS_BACKGROUND_REPEAT_NO_REPEAT:
			break;

		default:
			break;
		}

		/* handle background-position */
		css_computed_background_position(background->style,
				&hpos, &hunit, &vpos, &vunit);
		if (css_unit_has_percent(hpos, hunit)) {
			x += lroundf((width - html_object_width(unit_len_ctx,
					background->background)) *
				scale * FIXTOFLT(hpos) / 100.);
		} else {
			x += (int) (FIXTOFLT(css_unit_len2device_px(
					background->style, unit_len_ctx,
					hpos, hunit)) * scale);
		}

		if (css_unit_has_percent(vpos, vunit)) {
			y += lroundf((height - html_object_height(unit_len_ctx,
					background->background)) *
				scale * FIXTOFLT(vpos) / 100.);
		} else {
			y += (int) (FIXTOFLT(css_unit_len2device_px(
					background->style, unit_len_ctx,
					vpos, vunit)) * scale);
		}
	}

	/* special case for table rows as their background needs
	 * to be clipped to all the cells */
	if (box->type == BOX_TABLE_ROW) {
		css_fixed h = 0, v = 0;
		css_unit hu = CSS_UNIT_PX, vu = CSS_UNIT_PX;

		for (parent = box->parent;
			((parent) && (parent->type != BOX_TABLE));
				parent = parent->parent);
		assert(parent && (parent->style));

		css_computed_border_spacing(parent->style, &h, &hu, &v, &vu);

		clip_to_children = (h > 0) || (v > 0);

		if (clip_to_children)
			clip_box = box->children;
	}

	for (; clip_box; clip_box = clip_box->next) {
		/* clip to child boxes if needed */
		if (clip_to_children) {
			assert(clip_box->type == BOX_TABLE_CELL);

			/* update clip.* to the child cell */
			r.x0 = ox + (clip_box->x * scale);
			r.y0 = oy + (clip_box->y * scale);
			r.x1 = r.x0 + (clip_box->padding[LEFT] +
					clip_box->width +
					clip_box->padding[RIGHT]) * scale;
			r.y1 = r.y0 + (clip_box->padding[TOP] +
					clip_box->height +
					clip_box->padding[BOTTOM]) * scale;

			if (r.x0 < clip->x0) r.x0 = clip->x0;
			if (r.y0 < clip->y0) r.y0 = clip->y0;
			if (r.x1 > clip->x1) r.x1 = clip->x1;
			if (r.y1 > clip->y1) r.y1 = clip->y1;

			css_computed_background_color(clip_box->style, &bgcol);

			/* <td> attributes override <tr> */
			/* if the background content is opaque there
			 * is no need to plot underneath it.
			 */
			if ((r.x0 >= r.x1) ||
			    (r.y0 >= r.y1) ||
			    (nscss_color_is_transparent(bgcol) == false) ||
			    ((clip_box->background != NULL) &&
			     content_get_opaque(clip_box->background)))
				continue;
		}

		/* plot the background colour */
		css_computed_background_color(background->style, &bgcol);

		if (nscss_color_is_transparent(bgcol) == false) {
			pstyle_fill_bg.fill_colour = nscss_color_to_ns(bgcol);
			pstyle_fill_bg.fill_clear = 255 - (bgcol >> 24);
			*background_colour = html_paint_mix(bgcol,
					*background_colour);
			if (plot_colour) {
				res = ctx->plot->rectangle(ctx, &pstyle_fill_bg, &r);
				if (res != NSERROR_OK) {
					return false;
				}
			}
		}
		/* and plot the image */
		if (plot_content) {
			width = html_object_width(unit_len_ctx,
					background->background);
			height = html_object_height(unit_len_ctx,
					background->background);

			/* ensure clip area only as large as required */
			if (!repeat_x) {
				if (r.x0 < x)
					r.x0 = x;
				if (r.x1 > x + width * scale)
					r.x1 = x + width * scale;
			}
			if (!repeat_y) {
				if (r.y0 < y)
					r.y0 = y;
				if (r.y1 > y + height * scale)
					r.y1 = y + height * scale;
			}
			/* valid clipping rectangles only */
			if ((r.x0 < r.x1) && (r.y0 < r.y1)) {
				struct content_redraw_data bg_data;

				res = ctx->plot->clip(ctx, &r);
				if (res != NSERROR_OK) {
					return false;
				}

				bg_data.x = x;
				bg_data.y = y;
				bg_data.width = ceilf(width * scale);
				bg_data.height = ceilf(height * scale);
				bg_data.background_colour = *background_colour;
				bg_data.scale = scale;
				bg_data.repeat_x = repeat_x;
				bg_data.repeat_y = repeat_y;

				/* We just continue if redraw fails */
				content_redraw(background->background,
						&bg_data, &r, ctx);
			}
		}

		/* only <tr> rows being clipped to child boxes loop */
		if (!clip_to_children)
			return true;
	}
	return true;
}


/**
 * Plot an inline's background and/or background image.
 *
 * \param  x	  coordinate of box
 * \param  y	  coordinate of box
 * \param  box	  BOX_INLINE which created the background
 * \param  scale  scale for redraw
 * \param  clip	  coordinates of clip rectangle
 * \param  b	  coordinates of border edge rectangle
 * \param  first  true if this is the first rectangle associated with the inline
 * \param  last   true if this is the last rectangle associated with the inline
 * \param  background_colour  updated to current background colour if plotted
 * \param  unit_len_ctx  Length conversion context
 * \param  ctx      current redraw context
 * \return true if successful, false otherwise
 */

static bool html_redraw_inline_background(int x, int y, struct box *box,
		float scale, const struct rect *clip, struct rect b,
		bool first, bool last, colour *background_colour,
		const css_unit_ctx *unit_len_ctx,
		const struct redraw_context *ctx)
{
	struct rect r = *clip;
	bool repeat_x = false;
	bool repeat_y = false;
	bool plot_colour = true;
	bool plot_content;
	css_fixed hpos = 0, vpos = 0;
	css_unit hunit = CSS_UNIT_PX, vunit = CSS_UNIT_PX;
	css_color bgcol;
	plot_style_t pstyle_fill_bg = {
		.fill_type = PLOT_OP_TYPE_SOLID,
		.fill_colour = *background_colour,
	};
	nserror res;

	plot_content = (box->background != NULL);

	if (html_redraw_printing && nsoption_bool(remove_backgrounds))
		return true;

	if (plot_content) {
		/* handle background-repeat */
		switch (css_computed_background_repeat(box->style)) {
		case CSS_BACKGROUND_REPEAT_REPEAT:
			repeat_x = repeat_y = true;
			/* optimisation: only plot the colour if
			 * bitmap is not opaque
			 */
			plot_colour = !content_get_opaque(box->background);
			break;

		case CSS_BACKGROUND_REPEAT_REPEAT_X:
			repeat_x = true;
			break;

		case CSS_BACKGROUND_REPEAT_REPEAT_Y:
			repeat_y = true;
			break;

		case CSS_BACKGROUND_REPEAT_NO_REPEAT:
			break;

		default:
			break;
		}

		/* handle background-position */
		css_computed_background_position(box->style,
				&hpos, &hunit, &vpos, &vunit);
		if (css_unit_has_percent(hpos, hunit)) {
			x += (b.x1 - b.x0 -
					html_object_width(unit_len_ctx,
						box->background) *
					scale) * FIXTOFLT(hpos) / 100.;

			if (!repeat_x && ((hpos < 2 && !first) ||
					(hpos > 98 && !last))){
				plot_content = false;
			}
		} else {
			x += (int) (FIXTOFLT(css_unit_len2device_px(
					box->style, unit_len_ctx,
					hpos, hunit)) * scale);
		}

		if (css_unit_has_percent(vpos, vunit)) {
			y += (b.y1 - b.y0 -
					html_object_height(unit_len_ctx,
						box->background) *
					scale) * FIXTOFLT(vpos) / 100.;
		} else {
			y += (int) (FIXTOFLT(css_unit_len2device_px(
					box->style, unit_len_ctx,
					vpos, vunit)) * scale);
		}
	}

	/* plot the background colour */
	css_computed_background_color(box->style, &bgcol);

	if (nscss_color_is_transparent(bgcol) == false) {
		pstyle_fill_bg.fill_colour = nscss_color_to_ns(bgcol);
		pstyle_fill_bg.fill_clear = 255 - (bgcol >> 24);
		*background_colour = html_paint_mix(bgcol,
				*background_colour);

		if (plot_colour) {
			res = ctx->plot->rectangle(ctx, &pstyle_fill_bg, &r);
			if (res != NSERROR_OK) {
				return false;
			}
		}
	}
	/* and plot the image */
	if (plot_content) {
		int width = html_object_width(unit_len_ctx, box->background);
		int height = html_object_height(unit_len_ctx, box->background);

		if (!repeat_x) {
			if (r.x0 < x)
				r.x0 = x;
			if (r.x1 > x + width * scale)
				r.x1 = x + width * scale;
		}
		if (!repeat_y) {
			if (r.y0 < y)
				r.y0 = y;
			if (r.y1 > y + height * scale)
				r.y1 = y + height * scale;
		}
		/* valid clipping rectangles only */
		if ((r.x0 < r.x1) && (r.y0 < r.y1)) {
			struct content_redraw_data bg_data;

			res = ctx->plot->clip(ctx, &r);
			if (res != NSERROR_OK) {
				return false;
			}

			bg_data.x = x;
			bg_data.y = y;
			bg_data.width = ceilf(width * scale);
			bg_data.height = ceilf(height * scale);
			bg_data.background_colour = *background_colour;
			bg_data.scale = scale;
			bg_data.repeat_x = repeat_x;
			bg_data.repeat_y = repeat_y;

			/* We just continue if redraw fails */
			content_redraw(box->background, &bg_data, &r, ctx);
		}
	}

	return true;
}


/** The place where the line that is drawn is cut, box is NULL if it is not. */
static struct text_cut line_cut;

/**
 * Draw the shadows of a text. Blur is not implemented, a blurred shadow is
 * drawn sharp and lighter.
 */
static bool redraw_shadow(const html_content *html, struct box *box,
		int x, int y, const struct rect *clip, float scale,
		const plot_font_style_t *fstyle,
		const struct redraw_context *ctx)
{
	plot_font_style_t shadow = *fstyle;
	css_color colour = 0;
	int h, v, blur, alpha, count = 0;

	while (html_get_text_shadow(html, box->style, count, &h, &v, &blur,
			&colour))
		count++;
	while (count-- > 0) {
		html_get_text_shadow(html, box->style, count, &h, &v, &blur,
				&colour);
		if (blur >= MAX_BLUR || colour >> 24 == 0)
			continue;
		alpha = (colour >> 24) * (MAX_BLUR - blur) / MAX_BLUR;
		shadow.foreground = nscss_color_to_ns(colour);
		if (alpha < 0xff)
			shadow.foreground = mix_colour(shadow.foreground,
					fstyle->background, alpha);
		if (text_redraw(box->text, line_cut.box == box ?
				line_cut.length : box->length, box->byte_offset,
				box->space, &shadow, x + (int) (h * scale),
				y + (int) (v * scale), clip, box->height,
				layout_baseline(&html->unit_len_ctx,
				box->style, box->height), scale, true,
				(struct content *)html, html->sel, ctx) ==
				false)
			return false;
	}
	return true;
}

static bool html_redraw_text_box(const html_content *html, struct box *box,
		int x, int y, const struct rect *clip, float scale,
		colour current_background_color,
		const struct redraw_context *ctx);

/** Redraw the vertical text of a box. */
static bool redraw_vertical_text(const html_content *html, struct box *box,
		int x, int y, const struct rect *clip, float scale,
		colour background, const struct redraw_context *ctx)
{
	struct box flat = *box;
	struct html_line_place place;
	struct html_turned t;

	html_turn_place(box->mode, x, y, box->width * scale,
			box->height * scale, &place);
	html_turn_plotters(&t, box->mode, clip, ctx);
	flat.mode = 0;
	flat.width = box->height;
	flat.height = box->width;
	if (line_cut.box != box)
		return html_redraw_text_box(html, &flat, place.x, place.y,
				&t.clip, scale, background, &t.ctx);
	line_cut.box = &flat;
	if (html_redraw_text_box(html, &flat, place.x, place.y, &t.clip,
			scale, background, &t.ctx) == false)
		return false;
	line_cut.box = box;
	return true;
}

/**
 * Redraw the text content of a box, possibly partially highlighted
 * because the text has been selected, or matches a search operation.
 *
 * \param html The html content to redraw text within.
 * \param  box      box with text content
 * \param  x        x co-ord of box
 * \param  y        y co-ord of box
 * \param  clip     current clip rectangle
 * \param  scale    current scale setting (1.0 = 100%)
 * \param  current_background_color
 * \param  ctx	    current redraw context
 * \return true iff successful and redraw should proceed
 */

static bool html_redraw_text_box(const html_content *html, struct box *box,
		int x, int y, const struct rect *clip, float scale,
		colour current_background_color,
		const struct redraw_context *ctx)
{
	bool excluded = (box->object != NULL);
	plot_font_style_t fstyle;
	css_color text_colour;
	css_fixed opacity = INTTOFIX(1);
	lwc_string *fill;
	bool cut = line_cut.box == box;
	size_t length = cut ? line_cut.length : box->length;

	if (layout_is_tab(box) || length == 0)
		return true;
	if (box->mode != 0)
		return redraw_vertical_text(html, box, x, y, clip, scale,
				current_background_color, ctx);
	font_plot_style_from_box(&html->unit_len_ctx, box, &fstyle);
	fstyle.background = current_background_color;

	if (text_only == false && !redraw_shadow(html, box, x, y, clip, scale,
			&fstyle, ctx))
		return false;

	css_computed_color(box->style, &text_colour);
	fill = css_computed_text_fill_color(box->style);
	if (fill != NULL && lwc_string_data(fill)[0] == '#') {
		text_colour = strtoul(lwc_string_data(fill) + 1, NULL, 16);
		fstyle.foreground = nscss_color_to_ns(text_colour);
	}
	if (text_only) {
		text_colour = 0xff000000;
		fstyle.foreground = 0;
		fstyle.background = 0xffffff;
	}
	if (box->parent != NULL && box->parent->parent != NULL &&
			box->style != box->parent->parent->style &&
			css_computed_opacity(box->style, &opacity) ==
			CSS_OPACITY_SET && opacity < INTTOFIX(1))
		text_colour = (text_colour & 0xffffff) | (css_color)
				((text_colour >> 24) * FIXTOFLT(max(opacity,
				0))) << 24;
	if (text_colour >> 24 == 0)
		return true;
	if (text_colour >> 24 != 0xff)
		fstyle.foreground = mix_colour(fstyle.foreground,
				current_background_color, (text_colour >> 24));

	if (text_only == false && css_computed_text_emphasis_style(
			box->style) != NULL && html_draw_emphasis(html, box,
			&fstyle, length, x, y, scale, ctx) == false)
		return false;

	if (box->hyphen && cut == false) {
		size_t count;
		const char *hyphen = layout_hyphen(box, &count);
		plot_font_style_t sign = fstyle;
		int width = 0;

		html->font_func->width(&fstyle, hyphen, count, &width);
		plot_font_style_scale(&sign, scale);
		if (ctx->plot->text(ctx, &sign, x + (int) ((box->width -
				width) * scale), y + (int) (layout_baseline(
				&html->unit_len_ctx, box->style, box->height) *
				scale), hyphen, count) != NSERROR_OK)
			return false;
	}

	if (cut && (fstyle.flags & FONTF_RTL) != 0)
		x += line_cut.shift * scale;
	if (!text_redraw(box->text,
			 length,
			 box->byte_offset,
			 box->space,
			 &fstyle,
			 x, y,
			 clip,
			 box->height,
			 layout_baseline(&html->unit_len_ctx, box->style,
					box->height),
			 scale,
			 excluded,
			 (struct content *)html,
			 html->sel,
			 ctx))
		return false;

	return true;
}

bool html_redraw_box(const html_content *html, struct box *box,
		int x_parent, int y_parent,
		const struct rect *clip, float scale,
		colour current_background_color,
		const struct redraw_context *ctx);

/** Tell if a box is made invisible by an opacity of zero. */
static bool is_clear(const struct box *box)
{
	css_fixed opacity = INTTOFIX(1);

	return box->style != NULL && css_computed_opacity(box->style,
			&opacity) == CSS_OPACITY_SET && opacity == 0;
}

/** Whether a box is part of a line of text. */
static bool is_inline(const struct box *box)
{
	return box->type == BOX_TEXT || box->type == BOX_INLINE ||
			box->type == BOX_INLINE_END || box->type == BOX_BR ||
			box->type == BOX_INLINE_CONTAINER;
}

/** Draw the text that tells what to write in an empty text field. */
static void redraw_placeholder(const html_content *html, struct box *box,
		int x, int y, float scale, const struct rect *clip,
		colour background, const struct redraw_context *ctx)
{
	const css_computed_style *style = box->style;
	plot_font_style_t fstyle;
	css_fixed opacity = FLTTOFIX(0.54);
	css_color over = 0;
	dom_string *text = NULL;
	char *plain;
	float part;

	if (box->node == NULL || textarea_get_text(box->gadget->data.text.ta,
			NULL, 0) > 1 || dom_element_get_attribute(box->node,
			corestring_dom_placeholder, &text) != DOM_NO_ERR ||
			text == NULL)
		return;
	plain = box->gadget->hint;
	if (plain == NULL || strlen(plain) != dom_string_byte_length(text) ||
			memcmp(plain, dom_string_data(text),
			dom_string_byte_length(text)) != 0) {
		free(plain);
		plain = box->gadget->hint = strndup(dom_string_data(text),
				dom_string_byte_length(text));
	}
	dom_string_unref(text);
	if (box->styles != NULL && box->styles->styles[
			CSS_PSEUDO_ELEMENT_PLACEHOLDER] != NULL) {
		style = box->styles->styles[CSS_PSEUDO_ELEMENT_PLACEHOLDER];
		css_computed_opacity(style, &opacity);
	}
	if (plain == NULL || style == NULL || opacity <= 0)
		return;
	font_plot_style_from_css(&html->unit_len_ctx, style, &fstyle);
	fstyle.background = background;
	css_computed_color(style, &over);
	if (nscss_color_is_transparent(over) || css_computed_visibility(style) !=
			CSS_VISIBILITY_VISIBLE)
		return;
	part = min(FIXTOFLT(opacity), 1.f);
	over = (over & 0xffffff) | (uint32_t)((over >> 24) * part) << 24;
	fstyle.foreground = html_paint_mix(over, background);
	textarea_redraw_hint(box->gadget->data.text.ta, plain, &fstyle, x, y,
			scale, clip, ctx);
}

static bool redraw_phase(const html_content *html, struct box *box,
		int x_parent, int y_parent, const struct rect *clip,
		float scale, colour current_background_color,
		const struct redraw_context *ctx);

static bool redraw_layers(const html_content *html, int context, bool below,
		const struct rect *clip, const struct redraw_context *ctx);

/** Get the order of an item. */
static int32_t order_of(const struct box *box)
{
	int32_t order = 0;

	if (box->style == NULL ||
			css_computed_order(box->style, &order) != CSS_ORDER_SET)
		return 0;
	return order;
}

/** Draw the items of a flex or grid container, each one as a whole. */
static bool redraw_multicol(const html_content *html, struct box *box,
		int x_parent, int y_parent, const struct rect *clip,
		float scale, colour current_background_color,
		const struct redraw_context *ctx);

static bool redraw_items(const html_content *html, struct box *box,
		int x, int y, const struct rect *clip, float scale,
		colour current_background_color,
		const struct redraw_context *ctx)
{
	struct box *c;
	int32_t order, next = INT32_MAX;

	for (c = box->children; c; c = c->next)
		next = min(next, order_of(c));
	do {
		order = next;
		next = INT32_MAX;
		for (c = box->children; c; c = c->next) {
			if (order_of(c) > order)
				next = min(next, order_of(c));
			if (order_of(c) != order || (c->flags & LAYER) ||
					is_clear(c))
				continue;
			if (!html_redraw_box(html, c, x, y, clip, scale,
					current_background_color, ctx))
				return false;
		}
	} while (next != INT32_MAX);
	return true;
}

/**
 * Draw the various children of a box that belong to the current phase.
 *
 * \param  html	     html content
 * \param  box	     box to draw children of
 * \param  x_parent  coordinate of parent box
 * \param  y_parent  coordinate of parent box
 * \param  clip      clip rectangle
 * \param  scale     scale for redraw
 * \param  current_background_color  background colour under this box
 * \param  ctx	     current redraw context
 * \return true if successful, false otherwise
 */
static bool html_redraw_box_children(const html_content *html, struct box *box,
		int x_parent, int y_parent,
		const struct rect *clip, float scale,
		colour current_background_color,
		const struct redraw_context *ctx)
{
	struct box *c;
	const struct html_layer *under = under_layer;
	const struct text_cut before = line_cut;
	int x = x_parent + box->x - box_scroll_x(box);
	int y = y_parent + box->y - box_scroll_y(box);
	bool cuts, hidden = false;

	if (phase == PAINT_BLOCKS && under != NULL && under->box == box) {
		under_layer = NULL;
		if (!redraw_layers(html, under - html->layers, true, clip, ctx))
			return false;
		phase = PAINT_BLOCKS;
		if (ctx->plot->clip(ctx, clip) != NSERROR_OK)
			return false;
	}

	if (box->multicol != NULL && cut_box != box)
		return redraw_multicol(html, box, x_parent, y_parent, clip,
				scale, current_background_color, ctx);

	if (phase == PAINT_FLOATS) {
		for (c = box->float_children; c; c = c->next_float) {
			if (!html_redraw_box(html, c, x, y, clip, scale,
					current_background_color, ctx))
				return false;
			phase = PAINT_FLOATS;
		}
	}

	if (box->type == BOX_FLEX || box->type == BOX_INLINE_FLEX)
		return phase != PAINT_INLINES || redraw_items(html, box, x, y,
				clip, scale, current_background_color, ctx);

	line_cut.box = NULL;
	cuts = phase == PAINT_INLINES && html_can_cut_lines(box);
	for (c = box->children; c; c = c->next) {
		bool ok;

		if (cuts && (c->prev == NULL || (c->flags & NEW_LINE))) {
			hidden = false;
			if (html_find_cut(html, c, &line_cut) == false)
				line_cut.box = NULL;
		}
		if (c->type == BOX_FLOAT_LEFT || c->type == BOX_FLOAT_RIGHT ||
				(c->flags & LAYER) || c->holder != NULL) {
			if ((c->flags & LAYER) && html_box_is_span(c) &&
					c->inline_end != NULL)
				c = c->inline_end;
			continue;
		}
		if (hidden && (c->type != BOX_INLINE_END &&
				layout_leaves_line(c) == false))
			continue;
		if (cuts && c == line_cut.box) {
			if (html_draw_cut(html, &line_cut, x, y, scale,
					current_background_color, ctx) ==
					false)
				return false;
			hidden = true;
			if (line_cut.length == 0 && c->type == BOX_TEXT)
				continue;
			if (c->type != BOX_TEXT && line_cut.whole == false)
				continue;
		}
		if ((is_inline(c) && phase != PAINT_INLINES) || is_clear(c))
			continue;
		if (is_inline(c) || (c->type != BOX_INLINE_BLOCK &&
				c->type != BOX_INLINE_FLEX))
			ok = redraw_phase(html, c, x, y, clip, scale,
					current_background_color, ctx);
		else if (phase == PAINT_INLINES)
			ok = html_redraw_box(html, c, x, y, clip, scale,
					current_background_color, ctx);
		else
			continue;
		if (ok == false)
			return false;
	}

	line_cut = before;
	return true;
}

/**
 * Draw the lines between the columns of a run.
 *
 * \param x,y  place of the box with the columns
 */
static bool redraw_rules(const html_content *html, const struct box *box,
		int run, int x, int y, const struct rect *clip, float scale,
		const struct redraw_context *ctx)
{
	const struct box_columns *c = box->multicol;
	struct box line = { 0 };
	css_fixed width = 0;
	css_unit unit = CSS_UNIT_PX;
	struct rect area;
	enum box_side side = c->frame == 0 ? LEFT : TOP;
	int i;

	line.type = BOX_BLOCK;
	line.style = box->style;
	line.border[side].style = css_computed_column_rule_style(box->style);
	if (line.border[side].style <= CSS_BORDER_STYLE_HIDDEN)
		return true;
	css_computed_column_rule_width(box->style, &width, &unit);
	css_computed_column_rule_color(box->style, &line.border[side].c);
	line.border[side].width = FIXTOINT(css_unit_len2device_px(box->style,
			&html->unit_len_ctx, width, unit));
	if (line.border[side].width <= 0)
		return true;
	for (i = 1; i < c->runs[run].count; i++) {
		columns_rule(c, run, i, line.border[side].width, &area);
		line.x = x + (side == LEFT ? area.x1 : area.x0);
		line.y = y + (side == LEFT ? area.y0 : area.y1);
		line.width = side == LEFT ? 0 : area.x1 - area.x0;
		line.height = side == LEFT ? area.y1 - area.y0 : 0;
		if (html_redraw_borders(&line, 0, 0, line.width * scale,
				line.height * scale,
				clip, scale, ctx) == false)
			return false;
	}
	return true;
}

/** Draw the content of a box with columns, one column after the other. */
static bool redraw_multicol(const html_content *html, struct box *box,
		int x_parent, int y_parent, const struct rect *clip,
		float scale, colour back, const struct redraw_context *ctx)
{
	const struct box_columns *c = box->multicol;
	const struct box *before = cut_box;
	enum paint_phase own = phase;
	int x = x_parent + box->x - box_scroll_x(box);
	int y = y_parent + box->y - box_scroll_y(box);
	int run, i, dx, dy;
	struct rect area;
	struct box *b;
	bool ok = true;

	for (run = 0; ok && run < c->run_count; run++) {
		if (own == PAINT_BLOCKS && text_only == false)
			ok = redraw_rules(html, box, run, x, y, clip, scale,
					ctx);
		cut_box = box;
		for (i = 0; ok && i < c->runs[run].count; i++) {
			columns_area(c, run, i, &area);
			area.x0 = max(clip->x0, (int) ((x + area.x0) * scale));
			area.y0 = max(clip->y0, (int) ((y + area.y0) * scale));
			area.x1 = min(clip->x1, (int) ((x + area.x1) * scale));
			area.y1 = min(clip->y1, (int) ((y + area.y1) * scale));
			if (area.x0 >= area.x1 || area.y0 >= area.y1)
				continue;
			columns_shift(c, run, i, &dx, &dy);
			phase = own;
			ok = ctx->plot->clip(ctx, &area) == NSERROR_OK &&
					html_redraw_box_children(html, box,
					x_parent + dx, y_parent + dy, &area,
					scale, back, ctx);
		}
		cut_box = before;
		phase = own;
		if (ok)
			ok = ctx->plot->clip(ctx, clip) == NSERROR_OK;
		b = c->runs[run].spanner;
		if (ok && b != NULL && (b->flags & LAYER) == 0)
			ok = redraw_phase(html, b, x, y, clip, scale, back,
					ctx);
	}
	phase = own;
	return ok;
}

/* exported function documented in html/redraw.h */
bool html_redraw_box(const html_content *html, struct box *box,
		int x_parent, int y_parent,
		const struct rect *clip, const float scale,
		colour current_background_color,
		const struct redraw_context *ctx)
{
	enum paint_phase before = phase;
	bool ok = true;
	int p;

	if (is_clear(box))
		return true;

	for (p = is_inline(box) ? PAINT_INLINES : PAINT_BLOCKS;
			ok && p <= PAINT_INLINES; p++) {
		phase = p;
		ok = redraw_phase(html, box, x_parent, y_parent, clip, scale,
				current_background_color, ctx);
	}
	phase = before;
	return ok;
}

/** A layer that is painted as a group. */
struct group_layer {
	const html_content *html;
	int index;
	const struct redraw_context *ctx;
	bool cut;	/**< cut it where the boxes around it are cut */
	int x;		/**< place of the box before its matrix */
	int y;
};

/**
 * Scale a length so that it ends where the next one begins.
 *
 * \param from    place where it begins, not scaled
 * \param length  the length, not scaled
 */
static inline int scale_span(int from, int length, float scale)
{
	return (int) ((from + length) * scale) - (int) (from * scale);
}

/** Set the place of a box for the painter. */
static void start_paint(struct html_paint *p, const html_content *html,
		struct box *box, int x_parent, int y_parent, float scale,
		const struct redraw_context *ctx)
{
	int i, x = (x_parent + box->x) * scale, y = (y_parent + box->y) * scale;
	int height = box->height, top = y_parent + box->y;

	if (box->type == BOX_TABLE) {
		top += box->caption[0];
		y = top * scale;
		height -= box->caption[0] + box->caption[1];
	}
	memset(p, 0, sizeof(*p));
	p->c = html;
	p->box = box;
	p->scale = scale;
	p->ctx = ctx;
	p->first = p->last = true;
	for (i = 0; i < 4; i++) {
		p->border[i] = html_scaled_border(box, i, scale);
		p->padding[i] = box->padding[i] * scale;
	}
	p->edge.x0 = x - p->border[LEFT];
	p->edge.y0 = y - p->border[TOP];
	p->edge.x1 = x + scale_span(x_parent + box->x, box->padding[LEFT] +
			box->width + box->padding[RIGHT], scale) +
			p->border[RIGHT];
	p->edge.y1 = y + scale_span(top, box->padding[TOP] + height +
			box->padding[BOTTOM], scale) + p->border[BOTTOM];
}

/** Make an area hold another one. */
static void join(struct rect *r, const struct rect *with)
{
	r->x0 = min(r->x0, with->x0);
	r->y0 = min(r->y0, with->y0);
	r->x1 = max(r->x1, with->x1);
	r->y1 = max(r->y1, with->y1);
}

/**
 * Find the area of a box with all it holds, from the place of the box.
 *
 * \param b     the box
 * \param edge  gets the area of all parts of an inline box, or NULL
 */
static struct rect whole_area(const struct box *b, struct rect *edge)
{
	struct rect all = { b->descendant_x0, b->descendant_y0,
			b->descendant_x1, b->descendant_y1 }, r;
	const struct box *i;
	int top = 0;

	if (html_box_is_span(b) == false)
		return all;
	for (i = b; i != NULL; i = i->next) {
		if (i->type == BOX_FLOAT_LEFT || i->type == BOX_FLOAT_RIGHT)
			continue;
		r.x0 = i->x - i->border[LEFT].width - b->x;
		r.x1 = i->x + i->padding[LEFT] + i->width + i->padding[RIGHT] +
				i->border[RIGHT].width - b->x;
		if (i == b || (i->flags & NEW_LINE))
			top = i->y - b->y - (i == b ? 0 : b->padding[TOP]) -
					b->border[TOP].width;
		r.y0 = top;
		r.y1 = top + b->border[TOP].width + b->padding[TOP] +
				b->height + b->padding[BOTTOM] +
				b->border[BOTTOM].width;
		if (edge != NULL && i == b)
			*edge = r;
		else if (edge != NULL)
			join(edge, &r);
		join(&all, &r);
		r.x0 = i->x - b->x + i->descendant_x0;
		r.y0 = i->y - b->y + i->descendant_y0;
		r.x1 = i->x - b->x + i->descendant_x1;
		r.y1 = i->y - b->y + i->descendant_y1;
		join(&all, &r);
		if (i == b->inline_end || b->inline_end == NULL)
			break;
	}
	return all;
}

/** Draw an inline box and the boxes after it that are its content. */
static bool redraw_span(const html_content *html, struct box *box,
		int x_parent, int y_parent, const struct rect *clip,
		float scale, colour current_background_color,
		const struct redraw_context *ctx)
{
	struct box *b;
	bool ok = true;

	for (b = box; b != NULL && ok; b = b->next) {
		if (b != box && (b->flags & LAYER)) {
			if (html_box_is_span(b) && b->inline_end != NULL)
				b = b->inline_end;
			continue;
		}
		if (b->type != BOX_FLOAT_LEFT && b->type != BOX_FLOAT_RIGHT)
			ok = html_redraw_box(html, b, x_parent, y_parent, clip,
					scale, current_background_color, ctx);
		if (b == box->inline_end || box->inline_end == NULL)
			break;
	}
	return ok;
}

/** Make an area larger on all sides. */
static void grow(struct rect *r, int by)
{
	r->x0 -= by;
	r->y0 -= by;
	r->x1 += by;
	r->y1 += by;
}

/** Cut an area to another one, and tell if something is left. */
static bool cut_to(struct rect *r, const struct rect *by)
{
	r->x0 = max(r->x0, by->x0);
	r->y0 = max(r->y0, by->y0);
	r->x1 = min(r->x1, by->x1);
	r->y1 = min(r->y1, by->y1);
	return r->x0 < r->x1 && r->y0 < r->y1;
}

/** Cut an area of the screen to an area of the page with open sides. */
static bool cut_to_page(struct rect *r, const struct rect *by)
{
	float scale = page_data->scale;

	if (by->x0 != INT_MIN)
		r->x0 = max(r->x0, (int)((page_data->x + by->x0) * scale));
	if (by->y0 != INT_MIN)
		r->y0 = max(r->y0, (int)((page_data->y + by->y0) * scale));
	if (by->x1 != INT_MAX)
		r->x1 = min(r->x1, (int)((page_data->x + by->x1) * scale));
	if (by->y1 != INT_MAX)
		r->y1 = min(r->y1, (int)((page_data->y + by->y1) * scale));
	return r->x0 < r->x1 && r->y0 < r->y1;
}

/** Set the place of a layer for the painter, and get the area of all of it. */
static struct rect start_layer(struct html_paint *p, const html_content *html,
		struct box *b, int x, int y, const struct redraw_context *ctx)
{
	float scale = page_data->scale;
	struct rect line = { 0, 0, 0, 0 }, all = whole_area(b, &line);

	start_paint(p, html, b, x - b->x, y - b->y, scale, ctx);
	if (html_box_is_span(b)) {
		p->edge.x0 = (x + line.x0) * scale;
		p->edge.y0 = (y + line.y0) * scale;
		p->edge.x1 = (x + line.x1) * scale;
		p->edge.y1 = (y + line.y1) * scale;
	}
	return all;
}

/** Draw the content of a layer that has a matrix, before the matrix. */
static bool redraw_content(void *pw, const struct rect *clip)
{
	const struct group_layer *t = pw;
	const struct html_layer *layer = &t->html->layers[t->index];
	const struct html_layer *under = under_layer;
	enum paint_phase before = phase;
	bool ok;

	under_layer = layer;
	ok = (html_box_is_span(layer->box) ? redraw_span : html_redraw_box)(
			t->html, layer->box,
			page_data->x + t->x - layer->box->x,
			page_data->y + t->y - layer->box->y, clip,
			page_data->scale, page_colour(t->html) ==
			NS_TRANSPARENT ? 0xffffff : page_colour(t->html),
			t->ctx) && redraw_layers(t->html, t->index, false,
			clip, t->ctx);
	under_layer = under;
	phase = before;
	return ok;
}

/** Draw a layer that has a matrix with its filters, before the matrix. */
static bool redraw_untransformed(const struct redraw_context *ctx,
		const struct rect *clip, void *pw)
{
	struct group_layer t = *(const struct group_layer *) pw;
	struct box *b = t.html->layers[t.index].box;
	struct rect before = screen_area;
	struct html_paint place;
	struct html_group group = { &place, NULL, *clip, *clip, 1, true,
			false, NULL };
	bool ok;

	t.ctx = ctx;
	screen_area = *clip;
	if (html_group_has_filter(b)) {
		start_layer(&place, t.html, b, page_data->x + t.x,
				page_data->y + t.y, ctx);
		ok = html_group_paint(&group, redraw_content, &t);
	} else {
		ok = redraw_content(&t, clip);
	}
	screen_area = before;
	return ok;
}

/**
 * Find the place of a layer that has a matrix.
 *
 * \param t    the layer, updated with the place before the matrix
 * \param x,y  place of the box in the page
 * \param m    updated with the matrix for the screen
 */
static void find_screen_matrix(struct group_layer *t, int x, int y,
		double m[9])
{
	const struct box *b = t->html->layers[t->index].box;
	const double *from = b->transform->m;
	double scale = page_data->scale, left, top, to_x, to_y;

	box_coords((struct box *)b, &t->x, &t->y);
	left = scale * (page_data->x + t->x);
	top = scale * (page_data->y + t->y);
	to_x = scale * (page_data->x + x);
	to_y = scale * (page_data->y + y);
	m[6] = from[6] / scale;
	m[7] = from[7] / scale;
	m[8] = from[8] - m[6] * left - m[7] * top;
	m[0] = from[0] + to_x * m[6];
	m[1] = from[1] + to_y * m[6];
	m[2] = from[2] + to_x * m[7];
	m[3] = from[3] + to_y * m[7];
	m[4] = scale * from[4] + to_x * from[8] - m[0] * left - m[2] * top;
	m[5] = scale * from[5] + to_y * from[8] - m[1] * left - m[3] * top;
}

/**
 * Draw a layer that has a matrix.
 *
 * \param x,y   place of the box in the page
 * \param clip  visible part
 */
static bool redraw_matrix(const html_content *html, int index, int x, int y,
		const struct rect *clip, const struct redraw_context *ctx)
{
	struct group_layer t = { .html = html, .index = index };
	struct box *b = html->layers[index].box;
	double m[9], scale = page_data->scale, left, top;
	struct html_paint place;
	struct rect area;
	int reach;

	find_screen_matrix(&t, x, y, m);
	left = scale * (page_data->x + t.x);
	top = scale * (page_data->y + t.y);
	area.x0 = left + b->descendant_x0 * scale;
	area.y0 = top + b->descendant_y0 * scale;
	area.x1 = left + b->descendant_x1 * scale + 1;
	area.y1 = top + b->descendant_y1 * scale + 1;
	if (html_group_has_filter(b) == false)
		return html_paint_matrix(ctx, m, clip, &area,
				redraw_untransformed, &t);
	start_paint(&place, html, b, 0, 0, scale, ctx);
	reach = html_group_reach(&place);
	grow(&area, reach);
	return html_paint_matrix_apart(ctx, m, clip, &area, reach,
			redraw_untransformed, &t);
}

/** Draw one layer with the layers it holds, without its opacity. */
static bool redraw_layer_group(const html_content *html, int index,
		const struct rect *clip, const struct redraw_context *ctx,
		bool cut)
{
	const struct html_layer *layer = &html->layers[index];
	float scale = page_data->scale;
	struct rect r = { INT_MIN, INT_MIN, INT_MAX, INT_MAX }, area = *clip;
	int x, y;
	bool ok = true;

	if (html_layer_place(html, layer, layer_part,
			&x, &y, &r) || cut == false) {
		if (cut && cut_to_page(&area, &r) == false)
			area.x1 = area.x0;
		if ((layer->box->flags & TRANSFORMED) != 0)
			return area.x0 >= area.x1 || area.y0 >= area.y1 ||
					redraw_matrix(html, index, x, y, &area,
					ctx);
		under_layer = layer->context ? layer : NULL;
		if (area.x0 < area.x1 && area.y0 < area.y1)
			ok = (html_box_is_span(layer->box) ? redraw_span :
					html_redraw_box)(html, layer->box,
					page_data->x + x - layer->box->x,
					page_data->y + y - layer->box->y,
					&area, scale, page_colour(html) ==
					NS_TRANSPARENT ? 0xffffff :
					page_colour(html), ctx);
		under_layer = NULL;
	}
	if (ok && layer->context && (layer->box->flags & TRANSFORMED) == 0 &&
			layer_part == html_layer_parts(layer) - 1)
		ok = redraw_layers(html, index, false, clip, ctx);
	return ok;
}

/** Paint a layer that is a group. */
static bool redraw_group(void *pw, const struct rect *area)
{
	const struct group_layer *g = pw;
	enum paint_phase before = phase;
	bool ok = redraw_layer_group(g->html, g->index, area, g->ctx, g->cut);

	phase = before;
	return ok;
}

/** Paint a layer that is a group up to the layer where the painting ends. */
static bool redraw_until_stop(void *pw, const struct rect *area)
{
	redraw_group(pw, area);
	return true;
}

/** Paint the page from its background on. */
static bool redraw_page(void *pw, const struct rect *area)
{
	const struct group_layer *g = pw;
	const html_content *html = g->html;
	colour back = page_colour(html);
	plot_style_t fill = {
		.fill_type = PLOT_OP_TYPE_SOLID,
		.fill_colour = back != NS_TRANSPARENT ? back :
				page_data->background_colour
	};

	under_layer = html->layers;
	return g->ctx->plot->clip(g->ctx, area) == NSERROR_OK &&
			g->ctx->plot->rectangle(g->ctx, &fill, area) ==
			NSERROR_OK && html_redraw_box(html, html->layout,
			page_data->x, page_data->y, area, page_data->scale,
			fill.fill_colour, g->ctx) && redraw_layers(html, 0,
			false, area, g->ctx);
}

static bool redraw_root(void *pw, const struct rect *area);

/** Paint the page without the colour below it up to the last layer to paint. */
static bool redraw_root_until_stop(void *pw, const struct rect *area)
{
	redraw_root(pw, area);
	return true;
}

/**
 * Paint what is below a layer again and read it.
 *
 * \param root  context to paint up to the layer, 0 for the page, less than 0
 *              for the page without the colour below it
 */
static bool paint_until(const html_content *html, int index, int root,
		const struct rect *edge, const struct redraw_context *ctx,
		struct picture *out)
{
	struct group_layer g = { .html = html, .ctx = ctx, .index = root };
	const struct html_layer *under = under_layer;
	const struct text_cut cut = line_cut;
	enum paint_phase before = phase;
	int stop = stop_layer;
	struct bitmap *kept = html_group_keep(ctx, edge);
	bool ok;

	if (kept == NULL)
		return false;
	stop_layer = index;
	stop_depth++;
	cover_depth++;
	if (root != 0) {
		ok = html_group_alone(ctx, edge, root < 0 ?
				redraw_root_until_stop : redraw_until_stop, &g,
				out);
	} else {
		redraw_page(&g, edge);
		ok = html_group_read(ctx, edge, out);
	}
	cover_depth--;
	stop_depth--;
	stop_layer = stop;
	under_layer = under;
	line_cut = cut;
	phase = before;
	html_paint_restore(ctx, kept, edge, false);
	return ok;
}

/** Whether the background of the context of a layer fills an area. */
static bool is_filled(const html_content *html, int root,
		const struct rect *area)
{
	const struct html_layer *layer = &html->layers[root];
	struct rect r = { INT_MIN, INT_MIN, INT_MAX, INT_MAX };
	struct box *b = layer->box;
	float scale = page_data->scale;
	css_color own = 0;
	int x, y;

	if (b->style == NULL || html_paint_has_shape(b) ||
			html_box_is_span(b) ||
			html_layer_place(html, layer, 0, &x, &y, &r) == false)
		return false;
	css_computed_background_color(b->style, &own);
	x += page_data->x;
	y += page_data->y;
	return own >> 24 == 255 && area->x0 >= x * scale &&
			area->y0 >= y * scale && area->x1 <= (x +
			b->padding[LEFT] + b->width + b->padding[RIGHT]) *
			scale && area->y1 <= (y + b->padding[TOP] + b->height +
			b->padding[BOTTOM]) * scale;
}

/**
 * Read what a layer is blended with, if it is not all that is on the screen.
 *
 * A layer is only blended with what its context has painted. That is painted
 * again when it may have holes.
 */
static bool read_context(const html_content *html, int index,
		const struct rect *area, const struct redraw_context *ctx,
		struct picture *out)
{
	const char *mode = html_group_blend_mode(html->layers[index].box);
	int root = html->layers[index].parent;

	if (mode == NULL || stop_depth >= 3 || (root <= 0 ? page_colour(html)
			!= NS_TRANSPARENT : (html->layers[root].box->flags &
			TRANSFORMED) != 0 || is_filled(html, root, area)))
		return false;
	if (root <= 0)
		root = -1;
	return paint_until(html, index, root, area, ctx, out);
}

/**
 * Get a picture of what is below a layer.
 *
 * The screen has it, but not when a part of the layer is outside of the area
 * that is painted now, or when the layer is in a group with an effect: then
 * all that is below it is painted again, up to the layer.
 *
 * \param edge  area of the layer, cut to what can be read
 * \param clip  area that is painted now
 */
static bool read_below(const html_content *html, int index, struct rect *edge,
		const struct rect *clip, const struct redraw_context *ctx,
		struct picture *out)
{
	int root = html->layers[index].parent;
	struct rect seen = *edge;
	bool mapped = false;

	for (; root > 0; root = html->layers[root].parent) {
		const struct box *b = html->layers[root].box;

		mapped = mapped || (b->flags & TRANSFORMED) != 0;
		if (html_box_opacity(b) < 1 || html_group_is_backdrop_root(b))
			break;
	}
	cut_to(&seen, clip);
	if (mapped || stop_depth >= 2 || (root <= 0 && memcmp(&seen, edge,
			sizeof(seen)) == 0)) {
		*edge = seen;
		return seen.x0 < seen.x1 && seen.y0 < seen.y1 &&
				html_group_read(ctx, edge, out);
	}
	if (paint_until(html, index, root, edge, ctx, out))
		return true;
	*edge = seen;
	return seen.x0 < seen.x1 && seen.y0 < seen.y1 &&
			html_group_read(ctx, edge, out);
}

/** Most round boxes that cut one layer */
#define ROUND_CLIPS_MAX 4
/** Most pixels for a layer with what is outside of the screen */
#define PIXELS_MAX 3500000

/** Layer with filters that needs what is outside of the screen. */
struct apart_layer {
	struct group_layer content;
	struct rect all;	/**< Area of the layer with its filters */
	int reach;
};

/** Paint a layer that needs what is outside of the screen. */
static bool redraw_apart(void *pw, const struct rect *area)
{
	static const double same[9] = { 1, 0, 0, 1, 0, 0, 0, 0, 1 };
	struct apart_layer *a = pw;

	return html_paint_matrix_apart(a->content.ctx, same, area, &a->all,
			a->reach, redraw_untransformed, &a->content);
}

/** Whether a layer is hidden below the video that covers the painted area. */
static bool is_covered(const struct box *layer)
{
	const struct box *b;

	if (cover == NULL || cover_seen)
		return false;
	for (b = cover; b != NULL; b = b->parent)
		if (b == layer)
			return false;
	return true;
}

/** Note that a picture of a video was painted at a place inside of a clip. */
static void note_cover(const struct box *box, const struct rect *clip,
		const struct content_redraw_data *place)
{
	if (box == cover && cover_depth == 0 &&
			clip->x0 <= cover_area.x0 && clip->y0 <= cover_area.y0 &&
			clip->x1 >= cover_area.x1 && clip->y1 >= cover_area.y1 &&
			place->x <= cover_area.x0 && place->y <= cover_area.y0 &&
			place->x + place->width >= cover_area.x1 &&
			place->y + place->height >= cover_area.y1)
		cover_seen = true;
}

/** Whether a box and all that it holds have a hidden visibility. */
static bool is_hidden(const struct box *b)
{
	if (b->style != NULL && css_computed_visibility(b->style) ==
			CSS_VISIBILITY_VISIBLE)
		return false;
	for (b = b->children; b != NULL; b = b->next)
		if (is_hidden(b) == false)
			return false;
	return true;
}

/** Paint a layer and the layers it holds, with the effects of its box. */
static bool redraw_whole_layer(const html_content *html, int index,
		const struct rect *clip, const struct redraw_context *ctx)
{
	const struct html_layer *layer = &html->layers[index];
	struct box *b = layer->box;
	struct group_layer content = { .html = html, .index = index,
			.ctx = ctx, .cut = true };
	float opacity = html_box_opacity(b), scale = page_data->scale;
	struct rect r = { INT_MIN, INT_MIN, INT_MAX, INT_MAX }, edge;
	struct rect all;
	struct apart_layer apart;
	struct html_paint place;
	struct html_group group = { &place, NULL, *clip, *clip, opacity,
			true, true, NULL, NULL };
	struct rect *seen = &group.seen;
	struct picture below = { 0, 0, NULL }, behind = { 0, 0, NULL };
	double m[9], side[4];
	int x, y, reach = 0;
	bool ok, filter;

	if (index == stop_layer)
		return false;
	if (opacity <= 0 || is_covered(b) || is_hidden(b))
		return true;
	if (html_box_is_group(b) == false)
		return redraw_layer_group(html, index, clip, ctx, true);

	if (html_layer_place(html, layer, layer_part, &x, &y, &r) == false)
		return redraw_layer_group(html, index, clip, ctx, true);
	filter = html_group_has_filter(b);
	if ((b->flags & TRANSFORMED) != 0) {
		find_screen_matrix(&content, x, y, m);
		x = content.x;
		y = content.y;
		group.matrix = m;
		group.filters = false;
	}
	apart.content = content;
	apart.content.x = x;
	apart.content.y = y;
	x += page_data->x;
	y += page_data->y;
	all = start_layer(&place, html, b, x, y, ctx);
	if ((filter || html_group_has_backdrop(b)) && cut_to_page(seen, &r) ==
			false)
		return true;
	if (group.matrix == NULL) {
		reach = html_group_reach(&place);
		edge.x0 = (x + all.x0) * scale;
		edge.y0 = (y + all.y0) * scale;
		edge.x1 = (x + all.x1) * scale + 1;
		edge.y1 = (y + all.y1) * scale + 1;
		grow(&edge, reach + html_box_reach(b) * scale);
		if (cut_to(seen, &edge) == false)
			return true;
	} else {
		side[0] = (x + all.x0) * scale;
		side[1] = (y + all.y0) * scale;
		side[2] = (x + all.x1) * scale + 1;
		side[3] = (y + all.y1) * scale + 1;
		html_matrix_bounds(m, side);
		edge.x0 = floor(max(side[0], -1e6));
		edge.y0 = floor(max(side[1], -1e6));
		edge.x1 = ceil(min(side[2], 1e6));
		edge.y1 = ceil(min(side[3], 1e6));
		grow(&edge, 2 + (html_box_reach(b) + html_group_reach(
				&place)) * scale * max(hypot(m[0], m[1]),
				hypot(m[2], m[3])));
		if (cut_to(seen, &edge) == false)
			return true;
	}
	if (group.matrix == NULL) {
		if (filter) {
			content.cut = false;
			grow(&group.seen, reach);
			group.area = group.seen;
			cut_to(&group.area, &edge);
			grow(&group.seen, -reach);
			apart.all = edge;
			apart.reach = reach;
			edge = group.area;
			cut_to(&group.area, &screen_area);
			if (memcmp(&edge, &group.area, sizeof(edge)) != 0) {
				group.filters = false;
				group.area = *seen;
				while (apart.reach > 0 && (min(apart.all.x1,
						seen->x1 + apart.reach) -
						max(apart.all.x0, seen->x0 -
						apart.reach)) * (double) (min(
						apart.all.y1, seen->y1 +
						apart.reach) - max(
						apart.all.y0, seen->y0 -
						apart.reach)) > PIXELS_MAX)
					apart.reach /= 2;
			}
			if (cut_to(seen, &group.area) == false)
				return true;
		}
	}
	if (filter == false || group.matrix != NULL)
		group.area = *seen;
	if (html_group_has_backdrop(b)) {
		side[0] = place.edge.x0;
		side[1] = place.edge.y0;
		side[2] = place.edge.x1;
		side[3] = place.edge.y1;
		if (group.matrix != NULL)
			html_matrix_bounds(m, side);
		edge.x0 = floor(side[0]);
		edge.y0 = floor(side[1]);
		edge.x1 = ceil(side[2]);
		edge.y1 = ceil(side[3]);
		if (cut_to(&edge, &screen_area) && read_below(html, index,
				&edge, clip, ctx, &below)) {
			if (filter || group.matrix != NULL ||
					html_group_paint_backdrop(&group,
					&edge, &below) == false) {
				html_group_filter_backdrop(&group, &edge,
						&below);
				if (below.dot != NULL)
					group.below = &below;
			}
		}
	}
	if (read_context(html, index, &group.area, ctx, &behind) &&
			behind.dot != NULL)
		group.behind = &behind;
	cover_depth++;
	if (filter && group.matrix == NULL && group.filters == false)
		ok = html_group_paint(&group, redraw_apart, &apart);
	else
		ok = html_group_paint(&group, redraw_group, &content);
	cover_depth--;
	free(below.dot);
	free(behind.dot);
	return ok;
}

/** Paint a part of a layer, cut by the round corners of the boxes around it. */
static bool redraw_layer_part(const html_content *html, int index,
		const struct rect *clip, const struct redraw_context *ctx)
{
	struct box *box[ROUND_CLIPS_MAX];
	int count = index == stop_layer ? 0 : html_layer_round_clips(html,
			&html->layers[index], box, ROUND_CLIPS_MAX);
	struct html_paint place[ROUND_CLIPS_MAX];
	struct html_corners corners[ROUND_CLIPS_MAX];
	bool cut[ROUND_CLIPS_MAX], ok;
	int i, x, y;

	if (count == 0)
		return redraw_whole_layer(html, index, clip, ctx);
	for (i = count - 1; i >= 0; i--) {
		box_coords(box[i], &x, &y);
		start_paint(&place[i], html, box[i], page_data->x + x -
				box[i]->x, page_data->y + y - box[i]->y,
				page_data->scale, ctx);
		cut[i] = html_paint_start_clip(&place[i], clip, &corners[i]);
		cover_depth += cut[i];
	}
	ok = redraw_whole_layer(html, index, clip, ctx);
	for (i = 0; i < count; i++)
		cover_depth -= cut[i];
	for (i = 0; i < count; i++)
		ok = (cut[i] == false || html_paint_end_clip(&place[i],
				&corners[i])) && ok;
	return ok;
}

/** Paint a layer and the layers it holds, in all columns that it is in. */
static bool redraw_layer(const html_content *html, int index,
		const struct rect *clip, const struct redraw_context *ctx)
{
	int count = html_layer_parts(&html->layers[index]), i;
	int before = layer_part;
	bool ok = true;

	for (i = 0; ok && i < count; i++) {
		layer_part = i;
		ok = redraw_layer_part(html, index, clip, ctx);
	}
	layer_part = before;
	return ok;
}

/** Draw the layers of a context that are below or above its content. */
static bool redraw_layers(const html_content *html, int context, bool below,
		const struct rect *clip, const struct redraw_context *ctx)
{
	int z = below ? INT_MIN : -1, next, i;

	while (true) {
		next = INT_MAX;
		for (i = context + 1; i < html->layer_count; i++) {
			if (html->layers[i].parent == context &&
					html->layers[i].z > z &&
					html->layers[i].z < next)
				next = html->layers[i].z;
		}
		if (next == INT_MAX || (below && next >= 0))
			return true;
		z = next;
		for (i = context + 1; i < html->layer_count; i++) {
			if (html->layers[i].parent == context &&
					html->layers[i].z == z &&
					!redraw_layer(html, i, clip, ctx))
				return false;
		}
	}
}

/** Whether a box shows something else than its child boxes. */
static bool box_has_own_content(const struct box *box,
		dom_html_element_type tag)
{
	return box->object != NULL || box->iframe != NULL ||
			box->control != HTML_CONTROL_NONE ||
			box->text != NULL || (box->flags & REPLACE_DIM &&
			tag == DOM_HTML_ELEMENT_TYPE_CANVAS) ||
			(box->gadget != NULL &&
			(box->gadget->type == GADGET_CHECKBOX ||
			box->gadget->type == GADGET_RADIO ||
			box->gadget->type == GADGET_FILE ||
			box->gadget->type == GADGET_TEXTAREA ||
			box->gadget->type == GADGET_PASSWORD ||
			box->gadget->type == GADGET_TEXTBOX));
}

/**
 * Read one part of object-position.
 *
 * \param html   content with the box
 * \param box    box with the picture
 * \param text   value, updated to what follows
 * \param space  space that is left over
 * \return distance from the left or the top
 */
static float place_object(const html_content *html, const struct box *box,
		const char **text, float space)
{
	bool far = css_value_word(text, "right") ||
			css_value_word(text, "bottom");
	struct css_amount at;

	if (css_amount_read(text, box->style, &html->unit_len_ctx, space,
			&at) == false)
		return 0;
	return far ? space - at.value : at.value;
}

/**
 * Place a picture in its box as object-fit and object-position tell.
 *
 * \param html    content with the box
 * \param box     box with the picture
 * \param canvas  bitmap of a canvas, or NULL for the object of the box
 * \param scale   scale
 * \param data    place, updated
 */
static void fit_object(const html_content *html, const struct box *box,
		struct bitmap *canvas, float scale, struct content_redraw_data *data)
{
	lwc_string *value = css_computed_object_fit(box->style);
	const char *fit = value == NULL ? "fill" : lwc_string_data(value);
	const char *place;
	float w, h, ratio, k, own_w, own_h;

	value = css_computed_object_position(box->style);
	if (data->height <= 0 || (strcmp(fit, "fill") == 0 && value == NULL))
		return;
	if (strcmp(fit, "fill") == 0) {
		place = lwc_string_data(value);
		data->x += lround(place_object(html, box, &place, 0) * scale);
		data->y += lround(place_object(html, box, &place, 0) * scale);
		return;
	}
	if (canvas != NULL) {
		own_w = guit->bitmap->get_width(canvas);
		own_h = guit->bitmap->get_height(canvas);
		ratio = own_h > 0 ? own_w / own_h : 1;
	} else if (html_paint_own_size(html, box->object, &own_w, &own_h,
			&ratio) == false) {
		return;
	}
	own_w *= scale;
	own_h *= scale;
	if (own_w <= 0 || own_h <= 0) {
		own_h = data->height;
		own_w = own_h * ratio;
		if (own_w > data->width) {
			own_w = data->width;
			own_h = own_w / ratio;
		}
	}
	k = strcmp(fit, "cover") == 0 ? max(data->width / own_w,
			data->height / own_h) : min(data->width / own_w,
			data->height / own_h);
	if (strcmp(fit, "none") == 0 || (strcmp(fit, "scale-down") == 0 &&
			k > 1))
		k = 1;
	w = own_w * k;
	h = own_h * k;
	place = value == NULL ? "50% 50%" : lwc_string_data(value);
	data->x += lround(place_object(html, box, &place, (data->width - w) /
			scale) * scale);
	data->y += lround(place_object(html, box, &place, (data->height - h) /
			scale) * scale);
	data->width = max(1, lroundf(w));
	data->height = max(1, lroundf(h));
	if (canvas == NULL)
		svg_set_size(hlcache_handle_get_content(box->object), data->width,
			data->height);
}

/** Whether the content of a box is cut at its edges. */
static bool clips_content(const struct box *box)
{
	return box->part_hidden || (box->object != NULL && (box->style ==
			NULL || content_get_type(box->object) ==
			CONTENT_HTML)) || (box_overflow_x(box) !=
			CSS_OVERFLOW_VISIBLE && box->parent != NULL);
}

/** A background that is only seen where there is text or a border. */
struct text_background {
	const html_content *html;
	struct html_paint *paint;
	struct box *source;	/**< box with the style */
	struct box *first;	/**< first box with the text */
	const struct box *end;	/**< box after the last one */
	int x;			/**< place of what holds the first box */
	int y;
	colour *back;
};

/** Paint a background that is only seen in the text or the border. */
static bool redraw_text_background(void *pw, const struct rect *area)
{
	struct text_background *t = pw;

	return html_paint_background(t->paint, t->source, area, t->back);
}

/** Paint the text or the border over a background in black. */
static bool redraw_text_mask(void *pw, const struct rect *area)
{
	struct text_background *t = pw;
	const struct redraw_context *ctx = t->paint->ctx;
	enum paint_phase before = phase;
	const struct html_layer *under = under_layer;
	struct box *b;
	bool ok = true;

	if (html_paint_is_in_border(t->source))
		ok = html_paint_border_shape(t->paint, area);
	if (html_paint_is_in_text(t->source) == false)
		return ok;
	text_only = true;
	under_layer = NULL;
	for (b = t->first; b != NULL && b != t->end && ok; b = b->next)
		ok = html_redraw_box(t->html, b, t->x, t->y, area,
				t->paint->scale, 0xffffff, ctx);
	text_only = false;
	under_layer = under;
	phase = before;
	return ok;
}

/**
 * Draw the background of a box.
 *
 * \param html    content
 * \param paint   place of the box
 * \param source  box with the style of the background
 * \param x       place of what holds the box, not scaled
 * \param y       place of what holds the box, not scaled
 * \param clip    area that may be drawn
 * \param back    updated with the background colour
 * \return false if drawing failed
 */
static bool redraw_background(const html_content *html,
		struct html_paint *paint, struct box *source, int x, int y,
		const struct rect *clip, colour *back)
{
	struct box *box = paint->box;
	struct text_background t = { html, paint, source, box->children, NULL,
			x + box->x - box_scroll_x(box),
			y + box->y - box_scroll_y(box), back };
	colour old = *back;
	bool ok;

	if (html_paint_is_in_text(source) == false &&
			html_paint_is_in_border(source) == false)
		return html_paint_background(paint, source, clip, back);
	if (box->type == BOX_INLINE) {
		t.first = box->next;
		t.end = box->inline_end;
		t.x = x;
		t.y = y;
	}
	ok = html_group_in_text(paint->ctx, clip, redraw_text_background,
			redraw_text_mask, &t);
	*back = old;
	return ok;
}

/** Set the sides of a part of an inline element, see box_line_extent(). */
static void find_line_part(const struct box *box, const struct box *from,
		int x, float scale, const struct rect *clip, struct rect *b,
		struct rect *p)
{
	int x0, x1;

	box_line_extent(box, from, &x0, &x1);
	b->x0 = (x + x0) * scale;
	b->x1 = (x + x1) * scale;
	p->x0 = max(b->x0, clip->x0);
	p->x1 = min(b->x1, clip->x1);
}

/**
 * Draw background and borders of the part of an inline box on one line.
 *
 * \param html   content
 * \param box    first box of the inline
 * \param line   place of what holds the box, not scaled
 * \param x      left edge for the background
 * \param y      top edge for the background
 * \param b      border edge of the part
 * \param p      part of b that is visible
 * \param r      area for drawing
 * \param clip   area for the shadow
 * \param scale  scale
 * \param first  whether this is the first part
 * \param last   whether this is the last part
 * \param back   updated with the background colour
 * \param ctx    redraw context
 * \return false if drawing failed
 */
static bool redraw_inline_part(const html_content *html, struct box *box,
		const int line[2], int x, int y, struct rect b, const struct rect *p,
		const struct rect *r, const struct rect *clip, float scale,
		bool first, bool last, colour *back,
		const struct redraw_context *ctx)
{
	const struct plotter_table *plot = ctx->plot;
	bool shape = html_paint_has_shape(box);
	bool layers = html_paint_has_layers(box);
	enum box_side start = html_line_start(box->mode);
	enum box_side end = html_line_end(box->mode);
	struct html_paint paint;
	struct rect part[3];
	bool ok = true;
	int i;

	if (shape || layers) {
		start_paint(&paint, html, box, 0, 0, scale, ctx);
		paint.edge = b;
		paint.first = first;
		paint.last = last;
		if (first == false)
			paint.border[start] = paint.padding[start] = 0;
		if (last == false)
			paint.border[end] = paint.padding[end] = 0;
	}
	if (shape && !html_paint_begin(&paint, clip, true))
		return false;
	if (layers && p->x0 < p->x1 && p->y0 < p->y1)
		ok = redraw_background(html, &paint, box, line[0], line[1], p,
				back);
	else if (layers == false)
		ok = plot->clip(ctx, r) == NSERROR_OK &&
				html_redraw_inline_background(x, y, box,
				scale, p, b, first, last, back,
				&html->unit_len_ctx, ctx);
	if (shape)
		ok = html_paint_inner_shadow(&paint, r) && ok;
	if (shape && paint.framed) {
		ok = html_paint_end(&paint, r) && ok;
		ok = html_paint_border_picture(&paint, r) && ok;
	} else if (shape && paint.rounded) {
		html_paint_border_parts(&paint, r, part);
		for (i = 0; i < 3; i++)
			if (part[i].x0 < part[i].x1)
				ok = plot->clip(ctx, &part[i]) == NSERROR_OK &&
						html_redraw_inline_borders(box,
						b, &part[i], scale, first,
						last, ctx) && ok;
		ok = html_paint_end(&paint, r) && ok;
	} else {
		ok = plot->clip(ctx, r) == NSERROR_OK &&
				html_redraw_inline_borders(box, b, r, scale,
				first, last, ctx) && ok;
	}
	return plot->clip(ctx, r) == NSERROR_OK && ok;
}

/** Get a part of a rectangle, whose corners may be in any order. */
static struct rect common_part(const struct rect *a, const struct rect *b)
{
	struct rect r = { max(a->x0, b->x0), max(a->y0, b->y0),
			min(a->x1, b->x1), min(a->y1, b->y1) };

	return r;
}

/**
 * Draw the backgrounds and borders of an inline box with vertical text.
 *
 * \param html   content
 * \param box    first box of the inline
 * \param x      place of what holds the box, not scaled
 * \param y      its other place
 * \param r      area for drawing
 * \param clip   area for the shadow
 * \param scale  scale
 * \param back   updated with the background colour
 * \param ctx    redraw context
 * \return false if drawing failed
 */
static bool redraw_vertical_inline(const html_content *html, struct box *box,
		int x, int y, const struct rect *r, const struct rect *clip,
		float scale, colour *back, const struct redraw_context *ctx)
{
	const int line[2] = { x, y };
	bool first = true, up = box->mode == CSS_WRITING_MODE_SIDEWAYS_LR;
	struct rect b = { 0, 0, 0, 0 }, p;
	struct box *ib;
	int top = 0, bottom = 0, from, to;

	for (ib = box; ib != NULL; ib = ib->next) {
		if (ib->type == BOX_FLOAT_LEFT || ib->type == BOX_FLOAT_RIGHT)
			continue;
		if (ib == box || (ib->flags & NEW_LINE)) {
			if (ib != box) {
				p = common_part(&b, r);
				if (redraw_inline_part(html, box, line, b.x0,
						b.y0, b, &p, r, clip, scale,
						first, false, back, ctx) ==
						false)
					return false;
				first = false;
			}
			from = x + ib->x - (ib != box ? box->padding[LEFT] :
					0);
			b.x0 = (from - box->border[LEFT].width) * scale;
			b.x1 = (from + box->padding[LEFT] + box->width +
					box->padding[RIGHT] +
					box->border[RIGHT].width) * scale;
			top = INT_MAX;
			bottom = INT_MIN;
		}
		from = y + ib->y - ib->border[TOP].width;
		to = y + ib->y + ib->padding[TOP] + ib->height +
				ib->padding[BOTTOM] + ib->border[BOTTOM].width;
		if (up) {
			bottom = max(bottom, to);
			top = from;
		} else {
			top = min(top, from);
			bottom = to;
		}
		b.y0 = top * scale;
		b.y1 = bottom * scale;
		if (ib == box->inline_end)
			break;
	}
	p = common_part(&b, r);
	return redraw_inline_part(html, box, line, b.x0, b.y0, b, &p, r, clip,
			scale, first, true, back, ctx);
}

/** Draw the background of a box for columns behind one cell. */
static bool redraw_column(const html_content *html, struct box *box, int x,
		int y, const struct rect *cell, const struct rect *clip,
		float scale, colour back, const struct redraw_context *ctx)
{
	struct rect r = {
		.x0 = max(clip->x0, (int) (cell->x0 * scale)),
		.y0 = max(clip->y0, (int) (cell->y0 * scale)),
		.x1 = min(clip->x1, (int) (cell->x1 * scale)),
		.y1 = min(clip->y1, (int) (cell->y1 * scale))
	};
	struct html_paint own;

	if (r.x0 >= r.x1 || r.y0 >= r.y1)
		return true;
	if (html_paint_has_layers(box) == false)
		return html_redraw_background((x + box->x) * scale,
				(y + box->y) * scale, box, scale, &r, &back,
				box, &html->unit_len_ctx, ctx);
	start_paint(&own, html, box, x, y, scale, ctx);
	return ctx->background_images == false || redraw_background(html,
			&own, box, x, y, &r, &back);
}

/**
 * Draw the backgrounds of the columns of a table, in all cells.
 *
 * \param html   content of the table
 * \param table  table with elements for columns
 * \param x      place of the table
 * \param y      place of the table
 * \param clip   area to draw
 * \param scale  scale for the redraw
 * \param back   colour behind the table
 * \param ctx    current redraw context
 */
static bool redraw_columns(const html_content *html, struct box *table,
		int x, int y, const struct rect *clip, float scale, colour back,
		const struct redraw_context *ctx)
{
	struct box *box, *group, *row, *cell;
	enum css_display_e display = CSS_DISPLAY_TABLE_COLUMN_GROUP;
	css_color colour;
	struct rect r;
	int pass;

	for (pass = 0; pass < 2; pass++, display = CSS_DISPLAY_TABLE_COLUMN)
	for (box = table->contents; box != NULL; box = box->next) {
		if (css_computed_display_static(box->style) != display ||
				css_computed_visibility(box->style) !=
				CSS_VISIBILITY_VISIBLE)
			continue;
		css_computed_background_color(box->style, &colour);
		if (nscss_color_is_transparent(colour) && box->background ==
				NULL && html_paint_has_layers(box) == false)
			continue;
		for (group = table->children; group != NULL; group =
				group->next)
		for (row = group->children; row != NULL; row = row->next)
		for (cell = row->children; cell != NULL; cell = cell->next) {
			if (group->is_caption ||
					cell->start_column < box->start_column ||
					cell->start_column >=
					box->start_column + box->columns)
				continue;
			r.x0 = x + group->x + row->x + cell->x -
					cell->border[LEFT].width;
			r.y0 = y + group->y + row->y + cell->y -
					cell->border[TOP].width;
			r.x1 = r.x0 + cell->border[LEFT].width +
					cell->padding[LEFT] + cell->width +
					cell->padding[RIGHT] +
					cell->border[RIGHT].width;
			r.y1 = r.y0 + cell->border[TOP].width +
					cell->padding[TOP] + cell->height +
					cell->padding[BOTTOM] +
					cell->border[BOTTOM].width;
			if (redraw_column(html, box, x, y, &r, clip, scale,
					back, ctx) == false)
				return false;
		}
	}
	return ctx->plot->clip(ctx, clip) == NSERROR_OK;
}

/** Draw a box and its children, without the shape of the box. */
static bool draw_phase(const html_content *html, struct box *box,
		int x_parent, int y_parent,
		const struct rect *clip, const float scale,
		colour current_background_color,
		const struct redraw_context *ctx, struct html_paint *paint)
{
	const struct plotter_table *plot = ctx->plot;
	int x, y;
	int width, height;
	int padding_left, padding_top, padding_width, padding_height;
	int border_left, border_top, border_right, border_bottom;
	struct rect r;
	struct rect rect;
	int x_scrolled, y_scrolled;
	struct box *bg_box = NULL;
	bool framed;
	bool paint_box = text_only == false && (phase == PAINT_BLOCKS ||
			is_inline(box));
	css_color back = 0;
	struct rect css_rect;
	int edge[4] = { 0 };
	enum css_overflow_e overflow_x = CSS_OVERFLOW_VISIBLE;
	enum css_overflow_e overflow_y = CSS_OVERFLOW_VISIBLE;
	dom_exception exc;
	dom_html_element_type tag_type;


	if (html_redraw_printing && (box->flags & PRINTED))
		return true;

	if (box->style != NULL) {
		overflow_x = box_overflow_x(box);
		overflow_y = box_overflow_y(box);
		if (box->part_hidden)
			overflow_x = overflow_y = CSS_OVERFLOW_HIDDEN;
		box_clip_margin(&html->unit_len_ctx, box, edge);
	}

	/* avoid trivial FP maths */
	if (scale == 1.0) {
		x = x_parent + box->x;
		y = y_parent + box->y;
		width = box->width;
		height = box->height;
		padding_left = box->padding[LEFT];
		padding_top = box->padding[TOP];
		padding_width = padding_left + box->width + box->padding[RIGHT];
		padding_height = padding_top + box->height +
				box->padding[BOTTOM];
		border_left = box->border[LEFT].width;
		border_top = box->border[TOP].width;
		border_right = box->border[RIGHT].width;
		border_bottom = box->border[BOTTOM].width;
	} else {
		x = (x_parent + box->x) * scale;
		y = (y_parent + box->y) * scale;
		width = scale_span(x_parent + box->x + box->padding[LEFT],
				box->width, scale);
		height = scale_span(y_parent + box->y + box->padding[TOP],
				box->height, scale);
		padding_left = scale_span(x_parent + box->x,
				box->padding[LEFT], scale);
		padding_top = scale_span(y_parent + box->y,
				box->padding[TOP], scale);
		padding_width = scale_span(x_parent + box->x,
				box->padding[LEFT] + box->width +
				box->padding[RIGHT], scale);
		padding_height = scale_span(y_parent + box->y,
				box->padding[TOP] + box->height +
				box->padding[BOTTOM], scale);
		border_left = html_scaled_border(box, LEFT, scale);
		border_top = html_scaled_border(box, TOP, scale);
		border_right = html_scaled_border(box, RIGHT, scale);
		border_bottom = html_scaled_border(box, BOTTOM, scale);
	}

	/* calculate rectangle covering this box and descendants */
	if (box->style && overflow_x != CSS_OVERFLOW_VISIBLE &&
			box->parent != NULL) {
		/* box contents clipped to box size */
		r.x0 = x - max(border_left, edge[LEFT] * scale);
		r.x1 = x + padding_width + max(border_right, edge[RIGHT] *
				scale);
	} else {
		/* box contents can hang out of the box; use descendant box */
		if (scale == 1.0) {
			r.x0 = x + box->descendant_x0;
			r.x1 = x + box->descendant_x1 + 1;
		} else {
			r.x0 = x + box->descendant_x0 * scale - 1;
			r.x1 = x + box->descendant_x1 * scale + 2;
		}
		if (!box->parent) {
			/* root element */
			int margin_left, margin_right;
			if (scale == 1.0) {
				margin_left = box->margin[LEFT];
				margin_right = box->margin[RIGHT];
			} else {
				margin_left = box->margin[LEFT] * scale;
				margin_right = box->margin[RIGHT] * scale;
			}
			r.x0 = x - border_left - margin_left < r.x0 ?
					x - border_left - margin_left : r.x0;
			r.x1 = x + padding_width + border_right +
					margin_right > r.x1 ?
					x + padding_width + border_right +
					margin_right : r.x1;
		}
	}

	/* calculate rectangle covering this box and descendants */
	if (box->style && overflow_y != CSS_OVERFLOW_VISIBLE &&
			box->parent != NULL) {
		/* box contents clipped to box size */
		r.y0 = y - max(border_top, edge[TOP] * scale);
		r.y1 = y + padding_height + max(border_bottom, edge[BOTTOM] *
				scale);
	} else {
		/* box contents can hang out of the box; use descendant box */
		if (scale == 1.0) {
			r.y0 = y + box->descendant_y0;
			r.y1 = y + box->descendant_y1 + 1;
		} else {
			r.y0 = y + box->descendant_y0 * scale - 1;
			r.y1 = y + box->descendant_y1 * scale + 2;
		}
		if (!box->parent) {
			/* the root element covers the whole page */
			r = *clip;
		}
	}

	if (box->type == BOX_TABLE) {
		y += box->caption[0] * scale;
		height -= (box->caption[0] + box->caption[1]) * scale;
		padding_height -= (box->caption[0] + box->caption[1]) * scale;
	}

	if (box->reach != 0 && (box->style == NULL ||
			clips_content(box) == false || paint != NULL)) {
		r.x0 -= box->reach * scale;
		r.y0 -= box->reach * scale;
		r.x1 += box->reach * scale;
		r.y1 += box->reach * scale;
	}

	/* return if the rectangle is completely outside the clip rectangle */
	if (clip->y1 < r.y0 || r.y1 < clip->y0 ||
			clip->x1 < r.x0 || r.x1 < clip->x0)
		return true;

	/*if the rectangle is under the page bottom but it can fit in a page,
	don't print it now*/
	if (html_redraw_printing) {
		if (r.y1 > html_redraw_printing_border) {
			if (r.y1 - r.y0 <= html_redraw_printing_border &&
					(box->type == BOX_TEXT ||
					box->type == BOX_TABLE_CELL
					|| box->object || box->gadget)) {
				/*remember the highest of all points from the
				not printed elements*/
				if (r.y0 < html_redraw_printing_top_cropped)
					html_redraw_printing_top_cropped = r.y0;
				return true;
			}
		}
		else box->flags |= PRINTED; /*it won't be printed anymore*/
	}

	/* if visibility is hidden render children only */
	if (box->style && css_computed_visibility(box->style) !=
			CSS_VISIBILITY_VISIBLE) {
		if ((ctx->plot->group_start) &&
		    (ctx->plot->group_start(ctx, "hidden box") != NSERROR_OK))
			return false;
		if (layout_contain_hides(box) == false &&
				!html_redraw_box_children(html, box, x_parent, y_parent,
				&r, scale, current_background_color, ctx))
			return false;
		return ((!ctx->plot->group_end) || (ctx->plot->group_end(ctx) == NSERROR_OK));
	}

	if ((ctx->plot->group_start) &&
	    (ctx->plot->group_start(ctx,"vis box") != NSERROR_OK)) {
		return false;
	}

	if (((box->flags & LAYER) == 0 || (box->flags & TRANSFORMED) != 0) &&
			html_box_clip(html, box, &css_rect)) {
		/* We have an absolutly positioned box with a clip rect */
		r.x0 = x - border_left + css_rect.x0 * scale;
		r.y0 = y - border_top + css_rect.y0 * scale;
		r.x1 = x - border_left + css_rect.x1 * scale;
		r.y1 = y - border_top + css_rect.y1 * scale;

		/* find intersection of clip rectangle and box */
		if (r.x0 < clip->x0) r.x0 = clip->x0;
		if (r.y0 < clip->y0) r.y0 = clip->y0;
		if (clip->x1 < r.x1) r.x1 = clip->x1;
		if (clip->y1 < r.y1) r.y1 = clip->y1;
		/* Nothing to do for invalid rectangles */
		if (r.x0 >= r.x1 || r.y0 >= r.y1)
			/* not an error */
			return ((!ctx->plot->group_end) ||
				(ctx->plot->group_end(ctx) == NSERROR_OK));
		/* clip to it */
		if (ctx->plot->clip(ctx, &r) != NSERROR_OK)
			return false;

	} else if (box->type == BOX_BLOCK || box->type == BOX_INLINE_BLOCK ||
			box->type == BOX_TABLE_CELL || box->object) {
		/* find intersection of clip rectangle and box */
		if (r.x0 < clip->x0) r.x0 = clip->x0;
		if (r.y0 < clip->y0) r.y0 = clip->y0;
		if (clip->x1 < r.x1) r.x1 = clip->x1;
		if (clip->y1 < r.y1) r.y1 = clip->y1;
		/* no point trying to draw 0-width/height boxes */
		if (r.x0 == r.x1 || r.y0 == r.y1)
			/* not an error */
			return ((!ctx->plot->group_end) ||
				(ctx->plot->group_end(ctx) == NSERROR_OK));
		/* clip to it */
		if (ctx->plot->clip(ctx, &r) != NSERROR_OK)
			return false;
	} else {
		/* clip box is fine, clip to it */
		r = *clip;
		if (ctx->plot->clip(ctx, &r) != NSERROR_OK)
			return false;
	}

	/* background colour and image for block level content and replaced
	 * inlines */

	bg_box = html_redraw_find_bg_box(box);
	if (paint_box == false && bg_box != NULL &&
			css_computed_background_color(bg_box->style,
			&back) != CSS_BACKGROUND_COLOR_CURRENT_COLOR &&
			nscss_color_is_transparent(back) == false)
		current_background_color = html_paint_mix(back,
				current_background_color);

	/* bg_box == NULL implies that this box should not have
	* its background rendered. Otherwise filter out linebreaks,
	* optimize away non-differing inlines, only plot background
	* for BOX_TEXT it's in an inline */
	framed = paint_box && html_control_has_frame(box);
	if (framed) {
		if (html_control_draw_frame(box, &(struct rect) {
				x - border_left, y - border_top,
				x + padding_width + border_right,
				y + padding_height + border_bottom }, scale,
				ctx) == false)
			return false;
		css_computed_background_color(box->style,
				&current_background_color);
		current_background_color = nscss_color_to_ns(
				current_background_color);
	} else if (paint_box && bg_box && bg_box->type != BOX_BR &&
			bg_box->type != BOX_TEXT &&
			bg_box->type != BOX_INLINE_END &&
			(bg_box->type != BOX_INLINE || bg_box->object ||
			bg_box->flags & IFRAME || box->flags & REPLACE_DIM ||
			(bg_box->gadget != NULL &&
			(bg_box->gadget->type == GADGET_TEXTAREA ||
			bg_box->gadget->type == GADGET_TEXTBOX ||
			bg_box->gadget->type == GADGET_PASSWORD)))) {
		/* find intersection of clip box and border edge */
		struct rect p;
		p.x0 = x - border_left < r.x0 ? r.x0 : x - border_left;
		p.y0 = y - border_top < r.y0 ? r.y0 : y - border_top;
		p.x1 = x + padding_width + border_right < r.x1 ?
				x + padding_width + border_right : r.x1;
		p.y1 = y + padding_height + border_bottom < r.y1 ?
				y + padding_height + border_bottom : r.y1;
		if (!box->parent) {
			/* the background of the page */
			p = r;
		}
		/* valid clipping rectangles only */
		if ((p.x0 < p.x1) && (p.y0 < p.y1)) {
			/* plot background */
			if (html_paint_has_layers(bg_box) && box->type !=
					BOX_TABLE_ROW) {
				struct html_paint own;

				start_paint(&own, html, box, x_parent,
						y_parent, scale, ctx);
				if (ctx->background_images &&
						!redraw_background(html,
						paint != NULL ? paint : &own,
						bg_box, x_parent, y_parent, &p,
						&current_background_color))
					return false;
			} else if (!html_redraw_background(x, y, box, scale,
					&p, &current_background_color, bg_box,
					&html->unit_len_ctx, ctx)) {
				return false;
			}
			/* restore previous graphics window */
			if (ctx->plot->clip(ctx, &r) != NSERROR_OK)
				return false;
		}
	}
	if (paint_box && box->type == BOX_TABLE && box->contents != NULL &&
			!redraw_columns(html, box, x_parent + box->x,
			y_parent + box->y, &r, scale,
			current_background_color, ctx))
		return false;

	if (paint != NULL && paint_box && box->type != BOX_INLINE) {
		if (!html_paint_inner_shadow(paint, &r) ||
				ctx->plot->clip(ctx, &r) != NSERROR_OK)
			return false;
	}

	/* borders for block level content and replaced inlines */
	if (paint_box && framed == false && box->style &&
	    (paint == NULL || paint->framed == false) &&
	    box->type != BOX_TEXT &&
	    box->type != BOX_INLINE_END &&
	    (box->type != BOX_INLINE || box->object ||
	     box->flags & IFRAME || box->flags & REPLACE_DIM ||
	     (box->gadget != NULL &&
	      (box->gadget->type == GADGET_TEXTAREA ||
	       box->gadget->type == GADGET_TEXTBOX ||
	       box->gadget->type == GADGET_PASSWORD))) &&
	    (border_top || border_right || border_bottom || border_left)) {
		if (paint != NULL && paint->rounded) {
			struct rect part[3];
			int i;

			html_paint_border_parts(paint, &r, part);
			for (i = 0; i < 3; i++) {
				if (part[i].x0 >= part[i].x1)
					continue;
				if (ctx->plot->clip(ctx, &part[i]) !=
						NSERROR_OK ||
						!html_redraw_borders(box,
						x_parent, y_parent,
						padding_width, padding_height,
						&part[i], scale, ctx))
					return false;
			}
		} else if (!html_redraw_borders(box, x_parent, y_parent,
				padding_width, padding_height, &r,
				scale, ctx)) {
			return false;
		}
	}
	if (paint != NULL && paint_box && clips_content(box) == false)
		if (!html_paint_end(paint, &r) ||
				ctx->plot->clip(ctx, &r) != NSERROR_OK)
			return false;
	if (paint != NULL && paint_box && paint->framed && framed == false)
		if (!html_paint_border_picture(paint, &r) ||
				ctx->plot->clip(ctx, &r) != NSERROR_OK)
			return false;

	if (box->mode != 0 && text_only == false && box->style != NULL &&
			box->type == BOX_INLINE && box->inline_end != NULL) {
		if (redraw_vertical_inline(html, box, x_parent, y_parent, &r,
				clip, scale, &current_background_color, ctx) ==
				false)
			return false;
	/* backgrounds and borders for non-replaced inlines */
	} else if (text_only == false && box->style && box->type == BOX_INLINE &&
			box->inline_end &&
			(html_redraw_box_has_background(box) ||
			html_paint_has_shape(box) || border_top || border_right ||
			border_bottom || border_left)) {
		/* inline backgrounds and borders span other boxes and may
		 * wrap onto separate lines */
		struct box *ib;
		struct rect b; /* border edge rectangle */
		struct rect p; /* clipped rect */
		bool first = true;
		int ib_x;
		int ib_y = y;
		int ib_p_width;
		int ib_b_left, ib_b_right;
		const int line[2] = { x_parent, y_parent };
		const bool mixed = box->parent != NULL && box->parent->bidi;
		const bool rtl = mixed && css_computed_direction(box->style) ==
				CSS_DIRECTION_RTL;

		b.x0 = x - border_left;
		b.x1 = x + padding_width + border_right;
		b.y0 = y - border_top;
		b.y1 = y + padding_height + border_bottom;

		p.x0 = b.x0 < r.x0 ? r.x0 : b.x0;
		p.x1 = b.x1 < r.x1 ? b.x1 : r.x1;
		p.y0 = b.y0 < r.y0 ? r.y0 : b.y0;
		p.y1 = b.y1 < r.y1 ? b.y1 : r.y1;
		if (mixed)
			find_line_part(box, box, x_parent, scale, &r, &b, &p);
		for (ib = box; ib; ib = ib->next) {
			/* to get extents of rectangle(s) associated with
			 * inline, cycle though all boxes in inline, skipping
			 * over floats */
			if (ib->type == BOX_FLOAT_LEFT ||
					ib->type == BOX_FLOAT_RIGHT)
				continue;
			if (scale == 1.0) {
				ib_x = x_parent + ib->x;
				ib_y = y_parent + ib->y;
				ib_p_width = ib->padding[LEFT] + ib->width +
						ib->padding[RIGHT];
				ib_b_left = ib->border[LEFT].width;
				ib_b_right = ib->border[RIGHT].width;
			} else {
				ib_x = (x_parent + ib->x) * scale;
				ib_y = (y_parent + ib->y) * scale;
				ib_p_width = scale_span(x_parent + ib->x,
						ib->padding[LEFT] + ib->width +
						ib->padding[RIGHT], scale);
				ib_b_left = html_scaled_border(ib, LEFT,
						scale);
				ib_b_right = html_scaled_border(ib, RIGHT,
						scale);
			}

			if ((ib->flags & NEW_LINE) && ib != box) {
				/* inline element has wrapped, plot background
				 * and borders */
				if (!redraw_inline_part(html, box, line, x, y, b,
						&p, &r, clip, scale, first &&
						rtl == false, first && rtl,
						&current_background_color,
						ctx))
					return false;
				/* reset coords */
				b.x0 = ib_x - ib_b_left;
				b.y0 = ib_y - border_top - padding_top;
				b.y1 = ib_y + padding_height - padding_top +
						border_bottom;

				p.x0 = b.x0 < r.x0 ? r.x0 : b.x0;
				p.y0 = b.y0 < r.y0 ? r.y0 : b.y0;
				p.y1 = b.y1 < r.y1 ? b.y1 : r.y1;

				first = false;
				if (mixed)
					find_line_part(box, ib, x_parent,
							scale, &r, &b, &p);
			}

			/* increase width for current box */
			if (mixed == false)
				b.x1 = ib_x + ib_p_width + ib_b_right;
			p.x1 = b.x1 < r.x1 ? b.x1 : r.x1;

			if (ib == box->inline_end)
				/* reached end of BOX_INLINE span */
				break;
		}
		/* plot background and borders for last rectangle of
		 * the inline */
		if (!redraw_inline_part(html, box, line, x, ib_y, b, &p, &r,
				clip, scale, first || rtl, first || rtl == false,
				&current_background_color,
				ctx))
			return false;

	}

	/* Debug outlines */
	if (html_redraw_debug) {
		int margin_left, margin_right;
		int margin_top, margin_bottom;
		if (scale == 1.0) {
			/* avoid trivial fp maths */
			margin_left = box->margin[LEFT];
			margin_top = box->margin[TOP];
			margin_right = box->margin[RIGHT];
			margin_bottom = box->margin[BOTTOM];
		} else {
			margin_left = box->margin[LEFT] * scale;
			margin_top = box->margin[TOP] * scale;
			margin_right = box->margin[RIGHT] * scale;
			margin_bottom = box->margin[BOTTOM] * scale;
		}
		/* Content edge -- blue */
		rect.x0 = x + padding_left;
		rect.y0 = y + padding_top;
		rect.x1 = x + padding_left + width;
		rect.y1 = y + padding_top + height;
		if (ctx->plot->rectangle(ctx, plot_style_content_edge, &rect) != NSERROR_OK)
			return false;

		/* Padding edge -- red */
		rect.x0 = x;
		rect.y0 = y;
		rect.x1 = x + padding_width;
		rect.y1 = y + padding_height;
		if (ctx->plot->rectangle(ctx, plot_style_padding_edge, &rect) != NSERROR_OK)
			return false;

		/* Margin edge -- yellow */
		rect.x0 = x - border_left - margin_left;
		rect.y0 = y - border_top - margin_top;
		rect.x1 = x + padding_width + border_right + margin_right;
		rect.y1 = y + padding_height + border_bottom + margin_bottom;
		if (ctx->plot->rectangle(ctx, plot_style_margin_edge, &rect) != NSERROR_OK)
			return false;
	}

	/* list marker */
	if (text_only == false && phase == PAINT_INLINES && box->list_marker) {
		if (!html_redraw_box(html, box->list_marker,
				x_parent + box->x -
				box_scroll_x(box),
				y_parent + box->y -
				box_scroll_y(box),
				clip, scale, current_background_color, ctx))
			return false;
	}

	/* clip to the padding edge for objects, or boxes with overflow hidden
	 * or scroll, unless it's the root element */
	if (box->parent != NULL) {
		bool need_clip = false;
		if ((box->object && content_get_type(box->object) ==
				CONTENT_HTML) || box->flags & IFRAME ||
				(overflow_x != CSS_OVERFLOW_VISIBLE &&
				 overflow_y != CSS_OVERFLOW_VISIBLE)) {
			r.x0 = x - edge[LEFT] * scale;
			r.y0 = y - edge[TOP] * scale;
			r.x1 = x + padding_width + edge[RIGHT] * scale;
			r.y1 = y + padding_height + edge[BOTTOM] * scale;
			if (r.x0 < clip->x0) r.x0 = clip->x0;
			if (r.y0 < clip->y0) r.y0 = clip->y0;
			if (clip->x1 < r.x1) r.x1 = clip->x1;
			if (clip->y1 < r.y1) r.y1 = clip->y1;
			if (r.x1 <= r.x0 || r.y1 <= r.y0) {
				return (!ctx->plot->group_end ||
					(ctx->plot->group_end(ctx) == NSERROR_OK));
			}
			need_clip = true;

		} else if (overflow_x != CSS_OVERFLOW_VISIBLE) {
			r.x0 = x - edge[LEFT] * scale;
			r.y0 = clip->y0;
			r.x1 = x + padding_width + edge[RIGHT] * scale;
			r.y1 = clip->y1;
			if (r.x0 < clip->x0) r.x0 = clip->x0;
			if (clip->x1 < r.x1) r.x1 = clip->x1;
			if (r.x1 <= r.x0) {
				return (!ctx->plot->group_end ||
					(ctx->plot->group_end(ctx) == NSERROR_OK));
			}
			need_clip = true;

		} else if (overflow_y != CSS_OVERFLOW_VISIBLE) {
			r.x0 = clip->x0;
			r.y0 = y - edge[TOP] * scale;
			r.x1 = clip->x1;
			r.y1 = y + padding_height + edge[BOTTOM] * scale;
			if (r.y0 < clip->y0) r.y0 = clip->y0;
			if (clip->y1 < r.y1) r.y1 = clip->y1;
			if (r.y1 <= r.y0) {
				return (!ctx->plot->group_end ||
					(ctx->plot->group_end(ctx) == NSERROR_OK));
			}
			need_clip = true;
		}

		if (need_clip &&
		    (box->type == BOX_BLOCK ||
		     box->type == BOX_INLINE_BLOCK ||
		     box->type == BOX_TABLE_CELL || box->object)) {
			if (ctx->plot->clip(ctx, &r) != NSERROR_OK)
				return false;
		}
	}

	/* text decoration */
	if (text_only == false && phase == PAINT_INLINES &&
	    box->type != BOX_TEXT && box->type != BOX_INLINE_END &&
	    box->style &&
	    css_computed_text_decoration(box->style) !=	CSS_TEXT_DECORATION_NONE) {
		if (!html_draw_decoration(html, box, x_parent, y_parent,
				&r, scale, false, ctx))
			return false;
	}

	if (box->node != NULL) {
		exc = dom_html_element_get_tag_type(box->node, &tag_type);
		if (exc != DOM_NO_ERR) {
			tag_type = DOM_HTML_ELEMENT_TYPE__UNKNOWN;
		}
	} else {
		tag_type = DOM_HTML_ELEMENT_TYPE__UNKNOWN;
	}

	if ((phase != PAINT_INLINES || (text_only && box->text == NULL)) &&
			box_has_own_content(box, tag_type)) {
		if (ctx->plot->clip(ctx, clip) != NSERROR_OK)
			return false;
		return ((!plot->group_end) ||
				(ctx->plot->group_end(ctx) == NSERROR_OK));
	}

	if (box->object && width != 0 && height != 0) {
		struct content_redraw_data obj_data;

		x_scrolled = x - box_scroll_x(box) * scale;
		y_scrolled = y - box_scroll_y(box) * scale;

		obj_data.x = x_scrolled + padding_left;
		obj_data.y = y_scrolled + padding_top;
		obj_data.width = width;
		obj_data.height = height;
		if (content_get_type(box->object) == CONTENT_IMAGE)
			fit_object(html, box, NULL, scale, &obj_data);
		obj_data.background_colour = current_background_color;
		obj_data.scale = scale;
		obj_data.repeat_x = false;
		obj_data.repeat_y = false;

		if (content_get_type(box->object) == CONTENT_HTML) {
			obj_data.x /= scale;
			obj_data.y /= scale;
		}

		if (!content_redraw(box->object, &obj_data, &r, ctx)) {
			/* Show image fail */
			/* Unicode (U+FFFC) 'OBJECT REPLACEMENT CHARACTER' */
			const char *obj = "\xef\xbf\xbc";
			int obj_width;
			int obj_x = x + padding_left;
			nserror res;

			rect.x0 = x + padding_left;
			rect.y0 = y + padding_top;
			rect.x1 = x + padding_left + width - 1;
			rect.y1 = y + padding_top + height - 1;
			res = ctx->plot->rectangle(ctx, plot_style_broken_object, &rect);
			if (res != NSERROR_OK) {
				return false;
			}

			res = guit->layout->width(plot_fstyle_broken_object,
						  obj,
						  sizeof(obj) - 1,
						  &obj_width);
			if (res != NSERROR_OK) {
				obj_x += 1;
			} else {
				obj_x += width / 2 - obj_width / 2;
			}

			if (ctx->plot->text(ctx,
					    plot_fstyle_broken_object,
					    obj_x, y + padding_top + (int)(height * 0.75),
					    obj, sizeof(obj) - 1) != NSERROR_OK)
				return false;
		}
	} else if ((tag_type == DOM_HTML_ELEMENT_TYPE_CANVAS ||
			html_media_bitmap(box->node) != NULL) &&
		   box->node != NULL &&
		   box->flags & REPLACE_DIM) {
		/* Canvas or video to draw */
		bool canvas = tag_type == DOM_HTML_ELEMENT_TYPE_CANVAS;
		struct bitmap *bitmap = layout_contain_hides(box) ? NULL :
				canvas ? html_canvas_bitmap(box->node) :
				html_media_bitmap(box->node);

		struct content_redraw_data place = {
			.x = x + padding_left, .y = y + padding_top,
			.width = width, .height = height
		};

		if (bitmap != NULL)
			fit_object(html, box, bitmap, scale, &place);
		if (bitmap != NULL && canvas == false)
			html_media_place(box->node, &(struct rect) { place.x,
					place.y, place.x + place.width,
					place.y + place.height });
		if (bitmap != NULL && ctx->plot->bitmap(ctx, bitmap, place.x, place.y,
				      place.width, place.height,
				      current_background_color,
				      BITMAPF_NONE) != NSERROR_OK)
			return false;
		if (bitmap != NULL && canvas == false)
			note_cover(box, &r, &place);
	} else if (box->iframe) {
		/* Offset is passed to browser window redraw unscaled */
		browser_window_redraw(box->iframe,
				x + padding_left,
				y + padding_top, &r, ctx);

	} else if (box->control != HTML_CONTROL_NONE || (box->gadget &&
			(box->gadget->type == GADGET_CHECKBOX ||
			box->gadget->type == GADGET_RADIO))) {
		if (!html_control_draw(box, &(struct rect) { x + padding_left,
				y + padding_top, x + padding_left + width,
				y + padding_top + height }, ctx))
			return false;

	} else if (box->gadget && box->gadget->type == GADGET_FILE) {
		if (!html_redraw_file(x + padding_left, y + padding_top,
				width, height, box, scale,
				current_background_color, &html->unit_len_ctx, ctx))
			return false;

	} else if (box->gadget &&
			(box->gadget->type == GADGET_TEXTAREA ||
			box->gadget->type == GADGET_PASSWORD ||
			box->gadget->type == GADGET_TEXTBOX)) {
		textarea_redraw(box->gadget->data.text.ta, x, y,
				current_background_color, scale, &r, ctx);
		redraw_placeholder(html, box, x, y, scale, &r,
				current_background_color, ctx);

	} else if (box->text) {
		if (!html_redraw_text_box(html, box, x, y, &r, scale,
				current_background_color, ctx))
			return false;

	} else {
		if (layout_contain_hides(box) == false &&
				!html_redraw_box_children(html, box, x_parent, y_parent, &r,
				scale, current_background_color, ctx))
			return false;
		if (phase == PAINT_INLINES && box->gadget != NULL &&
				box->gadget->type == GADGET_SELECT &&
				!html_control_draw(box, &(struct rect) {
				x + padding_left, y + padding_top,
				x + padding_left + width,
				y + padding_top + height }, ctx))
			return false;
	}

	if (text_only == false && phase == PAINT_INLINES &&
			box->type != BOX_TEXT && box->type != BOX_INLINE &&
			box->style && css_computed_text_decoration(box->style)
			!= CSS_TEXT_DECORATION_NONE && html_draw_decoration(
			html, box->type == BOX_INLINE_END ? box->inline_end :
			box, x_parent, y_parent, &r, scale, true, ctx) ==
			false)
		return false;

	if (box->type == BOX_BLOCK || box->type == BOX_INLINE_BLOCK ||
			box->type == BOX_TABLE_CELL || box->type == BOX_INLINE)
		if (ctx->plot->clip(ctx, clip) != NSERROR_OK)
			return false;

	/* scrollbars */
	if (text_only == false && phase == PAINT_INLINES &&
	    ((box->style && box->type != BOX_BR && box->type != BOX_TEXT &&
	      box->type != BOX_TABLE && box->type != BOX_INLINE &&
	      (box->gadget == NULL || box->gadget->type != GADGET_TEXTAREA) &&
	      (overflow_x == CSS_OVERFLOW_SCROLL ||
	       overflow_x == CSS_OVERFLOW_AUTO ||
	       overflow_y == CSS_OVERFLOW_SCROLL ||
	       overflow_y == CSS_OVERFLOW_AUTO)) ||
	     (box->object && content_get_type(box->object) ==
	      CONTENT_HTML)) && box->parent != NULL) {
		nserror res;
		bool has_x_scroll = (overflow_x == CSS_OVERFLOW_SCROLL);
		bool has_y_scroll = (overflow_y == CSS_OVERFLOW_SCROLL);

		has_x_scroll |= (overflow_x == CSS_OVERFLOW_AUTO) &&
				box_hscrollbar_present(box);
		has_y_scroll |= (overflow_y == CSS_OVERFLOW_AUTO) &&
				box_vscrollbar_present(box);

		res = box_handle_scrollbars((struct content *)html,
					    box, has_x_scroll, has_y_scroll);
		if (res != NSERROR_OK) {
			NSLOG(netsurf, INFO, "%s", messages_get_errorcode(res));
			return false;
		}

		if (box->scroll_x != NULL && box_hides_bars(box) == false)
			scrollbar_redraw(box->scroll_x,
					x_parent + box->x,
					y_parent + box->y + box->padding[TOP] +
					box->height + box->padding[BOTTOM] -
					SCROLLBAR_WIDTH, clip, scale, ctx);
		if (box->scroll_y != NULL && box_hides_bars(box) == false)
			scrollbar_redraw(box->scroll_y,
					x_parent + box->x + box->padding[LEFT] +
					box->width + box->padding[RIGHT] -
					SCROLLBAR_WIDTH,
					y_parent + box->y, clip, scale, ctx);
	}

	if (box->type == BOX_BLOCK || box->type == BOX_INLINE_BLOCK ||
	    box->type == BOX_TABLE_CELL || box->type == BOX_INLINE) {
		if (ctx->plot->clip(ctx, clip) != NSERROR_OK)
			return false;
	}

	return ((!plot->group_end) || (ctx->plot->group_end(ctx) == NSERROR_OK));
}

/** Draw a box and its children, with its shape. */
static bool redraw_shape(const html_content *html, struct box *box,
		int x_parent, int y_parent,
		const struct rect *clip, const float scale,
		colour current_background_color,
		const struct redraw_context *ctx)
{
	struct html_paint paint;
	bool own = phase == PAINT_BLOCKS || is_inline(box);
	bool ok;

	if (text_only || box->style == NULL || box->type == BOX_TEXT ||
			box->type == BOX_BR || box->type == BOX_INLINE_END ||
			(box->type == BOX_INLINE && box->object == NULL &&
			(box->flags & (IFRAME | REPLACE_DIM)) == 0) ||
			html_paint_has_shape(box) == false ||
			(own == false && clips_content(box) == false) ||
			css_computed_visibility(box->style) ==
			CSS_VISIBILITY_HIDDEN)
		return draw_phase(html, box, x_parent, y_parent, clip, scale,
				current_background_color, ctx, NULL);

	start_paint(&paint, html, box, x_parent, y_parent, scale, ctx);
	paint.again = own == false;
	ok = html_paint_begin(&paint, clip, own) &&
			ctx->plot->clip(ctx, clip) == NSERROR_OK &&
			draw_phase(html, box, x_parent, y_parent, clip, scale,
			current_background_color, ctx, &paint);
	return html_paint_end(&paint, clip) &&
			ctx->plot->clip(ctx, clip) == NSERROR_OK && ok;
}

/** Draw the outline of a box, for an inline box one for each line. */
static bool redraw_outline(const html_content *html, struct box *box,
		int x_parent, int y_parent, const struct rect *clip,
		float scale, const struct redraw_context *ctx)
{
	struct html_paint p;
	struct rect line = { 0 }, part;
	const struct box *b;
	bool any = false, ok = true;

	if (box->type == BOX_INLINE_END)
		box = box->inline_end;
	start_paint(&p, html, box, x_parent, y_parent, scale, ctx);
	if (html_box_is_span(box) == false)
		return html_paint_outline(&p, clip);
	for (b = box; b != NULL && ok; b = b->next) {
		int top = box->mode == 0 ? box->border[TOP].width +
				(b == box ? 0 : box->padding[TOP]) :
				b->border[TOP].width;
		int bottom = box->mode == 0 ? box->border[BOTTOM].width +
				box->height + box->padding[BOTTOM] +
				(b == box ? box->padding[TOP] : 0) :
				b->padding[TOP] + b->height +
				b->padding[BOTTOM] + b->border[BOTTOM].width;

		if (b->type == BOX_FLOAT_LEFT || b->type == BOX_FLOAT_RIGHT)
			continue;
		part.x0 = (x_parent + b->x - b->border[LEFT].width) * scale;
		part.y0 = (y_parent + b->y - top) * scale;
		part.x1 = (x_parent + b->x + b->padding[LEFT] + b->width +
				b->padding[RIGHT] + b->border[RIGHT].width) *
				scale;
		part.y1 = (y_parent + b->y + bottom) * scale;
		if (any && (b->flags & NEW_LINE)) {
			p.edge = line;
			ok = html_paint_outline(&p, clip);
			any = false;
		}
		if (any)
			join(&line, &part);
		else
			line = part;
		any = true;
		if (b == box->inline_end)
			break;
	}
	p.edge = line;
	return ok && html_paint_outline(&p, clip);
}

/** Draw the part of a box and its children that belongs to the phase. */
static bool redraw_phase(const html_content *html, struct box *box,
		int x_parent, int y_parent,
		const struct rect *clip, const float scale,
		colour current_background_color,
		const struct redraw_context *ctx)
{
	if (redraw_shape(html, box, x_parent, y_parent, clip, scale,
			current_background_color, ctx) == false)
		return false;
	if (phase != PAINT_INLINES || text_only || box->style == NULL ||
			html_paint_has_outline(box) == false ||
			box->type == BOX_TEXT || box->type == BOX_BR ||
			(html_box_is_span(box) && box->inline_end != NULL) ||
			(box->type == BOX_INLINE_END &&
			box->inline_end == NULL) ||
			css_computed_visibility(box->style) !=
			CSS_VISIBILITY_VISIBLE)
		return true;
	return redraw_outline(html, box, x_parent, y_parent, clip, scale,
			ctx) && ctx->plot->clip(ctx, clip) == NSERROR_OK;
}

/**
 * Find the area that can be painted and read.
 *
 * \param clip  area that is painted, which is always inside
 * \param top   the page is not in another one
 */
static void set_screen_area(const html_content *html, float scale,
		const struct rect *clip, bool top)
{
	struct rect r = { viewport_x, viewport_y, viewport_x + (int)
			(FIXTOFLT(html->unit_len_ctx.viewport_width) * scale),
			viewport_y + (int) (FIXTOFLT(
			html->unit_len_ctx.viewport_height) * scale) };

	if (top == false && cut_to(&r, &screen_area) == false)
		r = *clip;
	screen_area.x0 = min(r.x0, clip->x0);
	screen_area.y0 = min(r.y0, clip->y0);
	screen_area.x1 = max(r.x1, clip->x1);
	screen_area.y1 = max(r.y1, clip->y1);
}

/** Whether the root element has an effect for the whole page. */
static bool has_root_effect(const struct box *box)
{
	css_fixed opacity = INTTOFIX(1);

	return box->style != NULL && (html_group_has_filter(box) ||
			(css_computed_opacity(box->style, &opacity) ==
			CSS_OPACITY_SET && opacity < INTTOFIX(1)) ||
			css_computed_clip_path(box->style) != NULL ||
			css_computed_mask_image(box->style) != NULL ||
			css_computed_mix_blend_mode(box->style) != NULL);
}

/** Paint all of a page without the colour below it. */
static bool redraw_root(void *pw, const struct rect *area)
{
	const struct group_layer *g = pw;
	const html_content *html = g->html;
	colour back = page_colour(html);
	plot_style_t fill = { .fill_type = PLOT_OP_TYPE_SOLID,
			.fill_colour = back };

	under_layer = html->layers;
	return g->ctx->plot->clip(g->ctx, area) == NSERROR_OK &&
			(back == NS_TRANSPARENT || g->ctx->plot->rectangle(
			g->ctx, &fill, area) == NSERROR_OK) &&
			html_redraw_box(html, html->layout, page_data->x,
			page_data->y, area, page_data->scale, back ==
			NS_TRANSPARENT ? page_data->background_colour : back,
			g->ctx) && redraw_layers(html, 0, false, area, g->ctx);
}

/** Paint a page whose root element has an effect. */
static bool redraw_root_group(const html_content *html,
		const struct rect *clip, const struct redraw_context *ctx)
{
	struct group_layer content = { .html = html, .ctx = ctx };
	struct html_paint place;
	struct html_group group = { &place, NULL, *clip, *clip, 1, true, true,
			NULL };
	css_fixed opacity = INTTOFIX(1);

	if (css_computed_opacity(html->layout->style, &opacity) ==
			CSS_OPACITY_SET)
		group.opacity = FIXTOFLT(opacity);
	start_paint(&place, html, html->layout, page_data->x, page_data->y,
			page_data->scale, ctx);
	grow(&group.area, html_group_reach(&place));
	cut_to(&group.area, &screen_area);
	return html_group_paint(&group, redraw_root, &content);
}

/** Paint a page and its layers. */
static bool redraw_all(const html_content *html,
		const struct content_redraw_data *data, const struct rect *clip,
		colour back, const struct redraw_context *ctx)
{
	struct box *box = html->layout;
	bool result = true;

	page_data = data;
	under_layer = html->layers;
	if (box->style == NULL || css_computed_display_static(box->style) ==
			CSS_DISPLAY_NONE)
		return true;
	if (has_root_effect(box)) {
		cover_depth++;
		result = redraw_root_group(html, clip, ctx);
		cover_depth--;
		return result;
	}
	result = html_redraw_box(html, box, data->x, data->y, clip,
			data->scale, back, ctx);
	page_data = data;
	return redraw_layers(html, 0, false, clip, ctx) && result;
}

/**
 * Draw a CONTENT_HTML using the current set of plotters (plot).
 *
 * \param  c	 content of type CONTENT_HTML
 * \param  data	 redraw data for this content redraw
 * \param  clip	 current clip region
 * \param  ctx	 current redraw context
 * \return true if successful, false otherwise
 *
 * x, y, clip_[xy][01] are in target coordinates.
 */

bool html_redraw(struct content *c, struct content_redraw_data *data,
		const struct rect *clip, const struct redraw_context *ctx)
{
	html_content *html = (html_content *) c;
	struct box *box;
	bool result = true;
	bool select, select_only;
	plot_style_t pstyle_fill_bg = {
		.fill_type = PLOT_OP_TYPE_SOLID,
		.fill_colour = data->background_colour,
	};

	int old_x = viewport_x, old_y = viewport_y;
	int old_stop = stop_layer;
	struct rect old_area = screen_area;
	const struct content_redraw_data *old_data = page_data;
	const struct html_layer *old_under = under_layer;
	const struct box *old_cover = cover;
	struct rect old_cover_area = cover_area;
	bool old_seen = cover_seen;
	int old_depth = cover_depth;
	enum paint_phase old_phase = phase;
	int scroll_x, scroll_y;
	colour background;

	box = html->layout;
	assert(box);

	html_layers_stick(html);
	html_lazy_images_look(html);
	html_scroll_look(html);
	browser_window_scroll_position(html->bw, &scroll_x, &scroll_y);
	viewport_x = data->x + scroll_x * data->scale;
	viewport_y = data->y + scroll_y * data->scale;
	stop_layer = -1;
	set_screen_area(html, data->scale, clip, old_data == NULL);

	/* The select menu needs special treating because, when opened, it
	 * reaches beyond its layout box.
	 */
	select = false;
	select_only = false;
	if (ctx->interactive && html->visible_select_menu != NULL) {
		struct form_control *control = html->visible_select_menu;
		select = true;
		/* check if the redraw rectangle is completely inside of the
		   select menu */
		select_only = form_clip_inside_select_menu(control,
				data->scale, clip);
	}

	if (!select_only) {
		/* clear to background colour */
		result = (ctx->plot->clip(ctx, clip) == NSERROR_OK);

		background = has_root_effect(box) ? NS_TRANSPARENT :
				page_colour(html);
		if (background != NS_TRANSPARENT)
			pstyle_fill_bg.fill_colour = background;

		if ((html->page == NULL && is_in_frame(html) == false) ||
				background != NS_TRANSPARENT)
			result &= (ctx->plot->rectangle(ctx, &pstyle_fill_bg,
					clip) == NSERROR_OK);

		cover = html_media_cover(clip);
		cover_area = *clip;
		cover_seen = false;
		cover_depth = 0;
		result &= redraw_all(html, data, clip,
				pstyle_fill_bg.fill_colour, ctx);
		if (cover != NULL && cover_seen == false) {
			html_media_show_below(cover->node);
			cover = NULL;
			result &= ctx->plot->clip(ctx, clip) == NSERROR_OK &&
					ctx->plot->rectangle(ctx,
					&pstyle_fill_bg, clip) == NSERROR_OK &&
					redraw_all(html, data, clip,
					pstyle_fill_bg.fill_colour, ctx);
		}
		cover = old_cover;
		cover_area = old_cover_area;
		cover_seen = old_seen;
		cover_depth = old_depth;
		page_data = old_data;
	}

	if (select) {
		int menu_x, menu_y;
		box = html->visible_select_menu->box;
		box_coords(box, &menu_x, &menu_y);

		menu_x -= box->border[LEFT].width;
		menu_y += box->height + box->border[BOTTOM].width +
				box->padding[BOTTOM] + box->padding[TOP];
		result &= form_redraw_select_menu(html->visible_select_menu,
				data->x + menu_x, data->y + menu_y,
				data->scale, clip, ctx);
	}

	stop_layer = old_stop;
	screen_area = old_area;
	under_layer = old_under;
	phase = old_phase;
	viewport_x = old_x;
	viewport_y = old_y;
	return result;

}
