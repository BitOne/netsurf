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
 * Drawing of backgrounds with sizes, gradients and layers, of rounded corners
 * and of shadows.
 */

#ifndef NETSURF_HTML_REDRAW_LAYERS_H
#define NETSURF_HTML_REDRAW_LAYERS_H

#include <stdbool.h>
#include <stdint.h>
#include "netsurf/types.h"

struct bitmap;
struct box;
struct hlcache_handle;
struct html_content;
struct redraw_context;

/** Round corners of a rectangle, from the top left corner clockwise */
struct html_corners {
	struct rect edge;
	float radius[4][2];
	struct rect area[4];		/**< parts of the corners in saved */
	struct bitmap *saved[4];	/**< what was below the corners */
};

/** The place of a box while it is drawn */
struct html_paint {
	const struct html_content *c;
	struct box *box;
	struct rect edge;	/**< border edge on the screen */
	int border[4];		/**< widths of the border on the screen */
	int padding[4];		/**< padding on the screen */
	float scale;
	const struct redraw_context *ctx;
	bool first;		/**< has the left end of an inline box */
	bool last;		/**< has the right end of an inline box */
	bool again;		/**< the border was drawn before */
	bool rounded;		/**< at least one corner is round */
	bool framed;		/**< a picture is drawn in place of the border */
	bool mask;		/**< the mask is drawn, not the background */
	int layer;		/**< number of the only layer drawn, from 1 */
	/** Word of mask-mode for this layer, or NULL */
	const char *mask_mode;
	struct html_corners outer;	/**< corners of the border edge */
	struct rect corner[4];	/**< area of each corner, border included */
};

/** Mix a colour of a style with the colour below it. */
colour html_paint_mix(uint32_t over, colour below);

/** Whether a style has a picture or gradient in its background. */
bool html_paint_has_image(const struct box *box);

/** Whether the background of a box needs html_paint_background(). */
bool html_paint_has_layers(const struct box *box);

/** Whether a layer of the background of a box stays still in the window. */
bool html_paint_is_fixed(const struct box *box);

/** Get how far the shadows of a box reach out of it, in pixels. */
int html_paint_shadow_reach(const struct html_content *c, struct box *box);

/** Get how far the outline and the picture of the border reach out of a box. */
int html_paint_frame_reach(const struct html_content *c, struct box *box);

/** Whether a box has an outline. It must have a style. */
bool html_paint_has_outline(const struct box *box);

/**
 * Draw the outline of a box or of a line of an inline box.
 *
 * \param p     place of the box; all members up to last are set
 * \param clip  area that may be drawn
 * \return false if drawing failed
 */
bool html_paint_outline(struct html_paint *p, const struct rect *clip);

/** Draw the picture of a border, if framed is set. */
bool html_paint_border_picture(const struct html_paint *p,
		const struct rect *clip);

/** Whether a box has a shadow, round corners or a picture as border. */
bool html_paint_has_shape(const struct box *box);

/** Find the radii of the corners of the border edge. */
void html_paint_find_radii(struct html_paint *p);

/** Start to fetch the pictures of the background layers of a box. */
bool html_paint_fetch(struct html_content *c, struct box *box);

/** Get the place of the visible part of the page on the screen. */
void html_redraw_viewport(int *x, int *y);

/**
 * Start to draw a box: keep what is below its corners.
 *
 * \param p       gets the state; all members up to last are set
 * \param clip    area that may be drawn
 * \param shadow  whether to draw the shadow too
 * \return false if drawing failed
 */
bool html_paint_begin(struct html_paint *p, const struct rect *clip,
		bool shadow);

/**
 * Draw the background of a box.
 *
 * \param p       state
 * \param source  box with the style of the background
 * \param clip    area that may be drawn
 * \param colour  updated with the colour of the background
 * \return false if drawing failed
 */
bool html_paint_background(struct html_paint *p, struct box *source,
		const struct rect *clip, colour *colour);

/** Draw the shadow inside a box, above its background. */
bool html_paint_inner_shadow(struct html_paint *p, const struct rect *clip);

/**
 * Get the areas for the straight parts of the border of a rounded box.
 *
 * \param p     state
 * \param clip  area that may be drawn
 * \param part  gets three areas, which can be empty
 */
void html_paint_border_parts(const struct html_paint *p,
		const struct rect *clip, struct rect part[3]);

/**
 * Keep what is on the screen, before a group is painted over it.
 *
 * \param ctx   redraw context
 * \param area  area of the group
 * \return the picture, or NULL if it can not be kept
 */
struct bitmap *html_paint_keep(const struct redraw_context *ctx,
		const struct rect *area);

/**
 * Draw a picture from html_paint_keep() in its old place.
 *
 * \param ctx     redraw context
 * \param before  the picture
 * \param area    area of the picture
 * \param again   whether it is needed again, it is freed if not
 * \return false if drawing failed
 */
bool html_paint_restore(const struct redraw_context *ctx,
		struct bitmap *before, const struct rect *area, bool again);

/**
 * Start to draw what is cut by the round corners of the padding box of a box.
 *
 * \param p     place of the box
 * \param clip  area that is drawn
 * \param c     gets what html_paint_end_clip() needs
 * \return false if the box has no round corners there
 */
bool html_paint_start_clip(struct html_paint *p, const struct rect *clip,
		struct html_corners *c);

/** Put back what is outside of the round corners. */
bool html_paint_end_clip(const struct html_paint *p, struct html_corners *c);

/** Whether a mask of a box can be drawn. */
bool html_paint_has_mask(const struct html_paint *p);

/** Get the number of layers of the mask of a box. */
int html_paint_mask_count(const struct html_paint *p);

/** Draw the pictures of the mask of a box. */
bool html_paint_mask(struct html_paint *p, const struct rect *clip);

/** Whether the background of a box is only seen where it has text. */
bool html_paint_is_in_text(const struct box *box);

/** Whether the background of a box is only seen where its border is. */
bool html_paint_is_in_border(const struct box *box);

/** Draw the border of a box in black. */
bool html_paint_border_shape(const struct html_paint *p,
		const struct rect *clip);

/**
 * Get the own size of a picture in pixels.
 *
 * \param c       page
 * \param h       picture
 * \param w       gets the width, 0 if it has none
 * \param height  gets the height, 0 if it has none
 * \param ratio   gets the width for a height of 1, 0 or less if there is none
 * \return whether there is a ratio
 */
bool html_paint_own_size(const struct html_content *c,
		struct hlcache_handle *h, float *w, float *height,
		float *ratio);

/** Draw the corners of the border and put back what is outside of them. */
bool html_paint_end(struct html_paint *p, const struct rect *clip);

/** Tell if a layer of the mask of a box is a mask element, from 1. */
bool html_paint_mask_is_element(const struct html_paint *p, int layer);

#endif
