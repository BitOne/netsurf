/*
 * Copyright 2020 Vincent Sanders <vince@netsurf-browser.org>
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
 * HTML Box tree inspection interface.
 */

#ifndef NETSURF_HTML_BOX_INSPECT_H
#define NETSURF_HTML_BOX_INSPECT_H

/**
 * Find the parts of a box that goes over more than one column.
 *
 * \param box   the box
 * \param part  number of the part to get the place of
 * \param x     place of the box from box_coords(), updated for the part
 * \param y     the same from the top
 * \param clip  updated to the area of the column, if there are more parts
 * \return the number of parts, 1 for a box that is not cut
 */
int box_parts(struct box *box, int part, int *x, int *y, struct rect *clip);

/**
 * Find the absolute coordinates of a box.
 *
 * \param  box  the box to calculate coordinates of
 * \param  x    updated to x coordinate
 * \param  y    updated to y coordinate
 */
void box_coords(struct box *box, int *x, int *y);


/**
 * Find the bounds of a box.
 *
 * \param  box  the box to calculate bounds of
 * \param  r    receives bounds
 */
void box_bounds(struct box *box, struct rect *r);


/** Whether a box can be found with the pointer, from pointer-events. */
bool box_takes_pointer(const struct box *box);


/**
 * Find the boxes at a point.
 *
 * \param  unit_len_ctx  CSS length conversion context for document.
 * \param  box      box to search children of
 * \param  x        point to find, in global document coordinates
 * \param  y        point to find, in global document coordinates
 * \param  box_x    position of box, in global document coordinates, updated
 *                  to position of returned box, if any
 * \param  box_y    position of box, in global document coordinates, updated
 *                  to position of returned box, if any
 * \return  box at given point, or 0 if none found
 *
 * To find all the boxes in the hierarchy at a certain point, use code like
 * this:
 * \code
 *	struct box *box = top_of_document_to_search;
 *	int box_x = 0, box_y = 0;
 *
 *	while ((box = box_at_point(unit_len_ctx, box, x, y, &box_x, &box_y))) {
 *		// process box
 *	}
 * \endcode
 */
struct box *box_at_point(const css_unit_ctx *unit_len_ctx, struct box *box, const int x, const int y, int *box_x, int *box_y);


/**
 * Find a box based upon its id attribute.
 *
 * \param  box  box tree to search
 * \param  id   id to look for
 * \return  the box or 0 if not found
 */
struct box *box_find_by_id(struct box *box, lwc_string *id);


/**
 * Determine if a box is visible when the tree is rendered.
 *
 * \param  box  box to check
 * \return  true iff the box is rendered
 */
bool box_visible(struct box *box);


/**
 * Print a box tree to a file.
 */
void box_dump(FILE *stream, struct box *box, unsigned int depth, bool style);


/** Get how far the content of a box is scrolled to the right. */
int box_scroll_x(const struct box *box);

/**
 * Get how far the content of a box sticks out on the side where it starts,
 * to the left and up. This is where a scroll bar has its first place.
 */
void box_scroll_back(const struct box *box, int *x, int *y);

/** Get how far the content of a box is scrolled down. */
int box_scroll_y(const struct box *box);

/** Tell if the scroll bars of a box are hidden. It can still be scrolled. */
bool box_hides_bars(const struct box *box);

/** Get the width of the vertical scroll bar of a box. */
int box_bar_width(const struct box *box);

/** Get the height of the horizontal scroll bar of a box. */
int box_bar_height(const struct box *box);

/**
 * Get how far the content of a box can be scrolled.
 *
 * \param box  scrolling box
 * \param x    updated to the largest horizontal offset
 * \param y    updated to the largest vertical offset
 */
void box_scroll_limit(const struct box *box, int *x, int *y);

/**
 * Scroll the content of a box. Offsets that are too large are cut.
 *
 * \param box  box, with or without scrollbars
 * \param x    horizontal offset
 * \param y    vertical offset
 * \return whether a box without scrollbars has to be drawn again
 */
bool box_set_scroll(struct box *box, int x, int y);

/**
 * Determine if a box has a vertical scrollbar.
 *
 * \param  box  scrolling box
 * \return the box has a vertical scrollbar
 */
bool box_vscrollbar_present(const struct box *box);


/**
 * Determine if a box has a horizontal scrollbar.
 *
 * \param  box  scrolling box
 * \return the box has a horizontal scrollbar
 */
bool box_hscrollbar_present(const struct box *box);


/**
 * Peform pick text on browser window contents to locate the box under
 * the mouse pointer, or nearest in the given direction if the pointer is
 * not over a text box.
 *
 * \param html	an HTML content
 * \param x	coordinate of mouse
 * \param y	coordinate of mouse
 * \param dir	direction to search (-1 = above-left, +1 = below-right)
 * \param dx	receives x ordinate of mouse relative to text box
 * \param dy	receives y ordinate of mouse relative to text box
 */
struct box *box_pick_text_box(struct html_content *html, int x, int y, int dir, int *dx, int *dy);


/**
 * Check if layout box is a first child.
 *
 * \param[in] b  Box to check.
 * \return true iff box is first child.
 */
static inline bool box_is_first_child(struct box *b)
{
	return (b->parent == NULL || b == b->parent->children);
}

static inline unsigned box_count_children(const struct box *b)
{
	const struct box *c = b->children;
	unsigned count = 0;

	while (c != NULL) {
		count++;
		c = c->next;
	}

	return count;
}

/**
 * Get the element that a box belongs to.
 *
 * This is its own element, or the inline element around a text.
 *
 * \param box  A box
 * \return the element, not referenced, or NULL if there is none
 */
struct dom_node *box_element(const struct box *box);

/**
 * Find how wide an inline element is on a line with text from right to left.
 *
 * \param box   first box of the element
 * \param from  first box of the element on that line
 * \param x0    updated with the left border edge
 * \param x1    updated with the right border edge
 */
void box_line_extent(const struct box *box, const struct box *from, int *x0,
		int *x1);

/** Get the areas of the lines of an inline box, from its first box. */
int box_line_parts(const struct box *box, double (*out)[4], int size);

/**
 * Get the area of all lines of an inline box with vertical text.
 *
 * \param box  first box of the inline box
 * \param out  filled with place and size, from the padding edge of the box
 */
void box_inline_bounds(const struct box *box, int out[4]);

/**
 * Find the boxes in a box that are at a point, in the order of the tree.
 *
 * The box must have the flag SEARCH_ROOT. Boxes with a layer are left out.
 *
 * \param box_x,box_y  place of the box
 * \return number of boxes found
 */
int box_hits(const css_unit_ctx *unit_len_ctx, struct box *box, int x, int y,
		int box_x, int box_y, struct box **out, int size);

/** Whether the overflow of a box belongs to the window, see CSS Overflow 3.3. */
bool box_overflow_moves_up(const struct box *box);

/**
 * Find out how far out of its padding edge a box with overflow: clip shows its
 * content.
 *
 * \param ctx  unit conversion context
 * \param box  box with a style
 * \param m    updated to the four distances, which can be negative
 * \return false if there are none
 */
bool box_clip_margin(const css_unit_ctx *ctx, const struct box *box, int m[4]);

/** Get the horizontal overflow that a box has itself. It needs a style. */
uint8_t box_overflow_x(const struct box *box);

/** Get the vertical overflow that a box has itself. It needs a style. */
uint8_t box_overflow_y(const struct box *box);

#endif
