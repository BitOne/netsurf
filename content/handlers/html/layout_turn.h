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
 * Layout of vertical text.
 *
 * The layout of a block with vertical text is that of horizontal text that is
 * turned. Before the layout the styles and the places of the boxes are turned
 * to the frame of the block. There the lines go from left to right and the
 * blocks from the top to the bottom. After the layout they are turned back.
 * Outside of the layout of a flow all boxes are in the frame of the window.
 *
 * A frame is a value of writing-mode, or 0 for horizontal text.
 */

#ifndef NETSURF_HTML_LAYOUT_TURN_H
#define NETSURF_HTML_LAYOUT_TURN_H

#include <stdbool.h>
#include "html/box.h"

struct html_content;
struct rect;

/** The frame that the boxes are in now. */
extern unsigned char layout_frame;

/** What a box had before it was turned. */
struct layout_turned {
	unsigned char frame; /**< frame to go back to */
	struct box *parent;
	struct box *float_container;
	int room; /**< see layout_turn_set_room() */
	struct box stand; /**< stands for the parent */
};

/** Whether the content of a box needs another frame than the box. */
static inline bool layout_is_turned(const struct box *box)
{
	return box->mode != layout_frame;
}

/** Whether lines in one frame go across those in another one. */
bool layout_frames_cross(unsigned char a, unsigned char b);

/** Whether the lines in a box go across the lines around it. */
static inline bool layout_is_across(const struct box *box)
{
	return box->mode != layout_frame &&
			layout_frames_cross(box->mode, layout_frame);
}

/** Get the frame of a style. */
unsigned char layout_style_frame(const css_computed_style *style);

/** Note that a page uses a style, for the case that it has vertical text. */
void layout_note_style(struct html_content *content,
		const css_computed_style *style);

/** Give all boxes of a page their frames. Returns the page before it. */
struct html_content *layout_turn_start(struct html_content *content);

/**
 * Free what the layout of a page needed.
 *
 * \param content  page whose layout goes on, or NULL
 */
void layout_turn_end(struct html_content *content);

/**
 * Turn a box and what is in it to another frame.
 *
 * The box keeps its place. It gets a stand-in for its parent.
 *
 * \param box    box to turn
 * \param frame  the new frame
 * \param sizes  whether the size of its containing block is known
 * \param old    filled with what layout_turn_back() needs
 */
void layout_turn(struct box *box, unsigned char frame, bool sizes,
		struct layout_turned *old);

/** Turn a box back to the frame it was in. */
void layout_turn_back(struct box *box, const struct layout_turned *old);

/** Turn a copy of a box to the current frame, without its content. */
void layout_turn_copy(struct box *copy, const struct box *box,
		unsigned char from);

/**
 * Turn an absolute box and its place in its containing block.
 *
 * \param box     absolute box
 * \param block   containing block, in the old frame
 * \param to      the new frame, it becomes the current one
 * \param placed  whether the box has its place, not only its static place
 */
void layout_turn_absolute(struct box *box, const struct box *block,
		unsigned char to, bool placed);

/**
 * Lay out a box whose content needs another frame.
 *
 * \param box              block, table or flex container
 * \param viewport_height  height of the window, or -1
 * \param content          content of the box
 * \return true on success, false on memory exhaustion
 */
bool layout_turned_box(struct box *box, int viewport_height,
		struct html_content *content);

/** Find the width that a box needs whose lines go across those around it. */
int layout_turned_extent(struct box *box, struct html_content *content);

/** Get the height that the lines of such a box can have. */
int layout_turned_room(struct box *box, bool sizes);

/** Set the room for the lines of the next box, or AUTO. */
void layout_turn_set_room(int room);

/**
 * Whether an axis of a style starts at the right or at the bottom.
 *
 * \param style  style with a writing mode and a direction
 * \param wide   whether to look at the horizontal axis of the current frame
 */
bool layout_starts_last(const css_computed_style *style, bool wide);

/**
 * Whether the bottom of the current frame is a side of the window.
 *
 * \param right  look for the right side, not the left one
 */
bool layout_faces_down(bool right);

/**
 * Turn an area in a box between a frame and the window.
 *
 * \param box    the box, as it is on the window
 * \param frame  the frame
 * \param back   from the frame to the window, or else the other way
 * \param area   the area from the edge of the padding, updated
 */
void layout_turn_area(const struct box *box, unsigned char frame, bool back,
		struct rect *area);

/** Find the smallest and largest width of a box again. */
void layout_turn_measure(struct box *box, struct html_content *content);

/**
 * Note that the boxes in a box are not at their final places, because it was
 * laid out only to measure it.
 */
void layout_forget_places(struct box *box);

/** Get the side of the current frame that is a side of another one. */
enum box_side layout_side_of(unsigned char frame, enum box_side side);

/** Get the side that a scroll bar at the right or at the bottom is on. */
enum box_side layout_bar_side(int which);

#endif
