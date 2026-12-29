/*
 * Copyright 2026 The NetSurf Browser Project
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
 * Boxes with several columns.
 *
 * The content of such a box is laid out as one strip that is as wide as one
 * column. The boxes keep their places in the strip. The strip is cut into
 * columns when a place is looked for or when the boxes are painted. Boxes with
 * "column-span: all" cut the strip into runs, each run has its own columns.
 */

#ifndef NETSURF_HTML_COLUMNS_H
#define NETSURF_HTML_COLUMNS_H

#include <stdbool.h>

#include "netsurf/types.h"

struct box;
struct html_content;

/** A part of the strip that is shown in one row of columns. */
struct column_run {
	int start;		/**< Where it starts in the strip */
	int end;		/**< Where it ends in the strip */
	int y;			/**< Place of the columns in the box */
	int height;		/**< Height of a column */
	int count;		/**< Number of columns with content */
	struct box *spanner;	/**< Box below the columns, or NULL */
};

/** The columns of a box. */
struct box_columns {
	int width;		/**< Width of a column */
	int gap;		/**< Space between two columns */
	int count;		/**< Number of columns that fit in the box */
	int space;		/**< Width of the box */
	int left;		/**< Where the first column starts */
	bool from_right;	/**< The first column is at the right */
	int run_count;		/**< Number of runs */
	struct column_run *runs;	/**< The runs */
	int find_x, find_y;	/**< How a search moved the content */
	const struct box *box;	/**< The box with the columns */
	unsigned char frame;	/**< Frame of the sizes, see layout_turn.h */
};

/** Tell if a box has its content in columns. */
bool columns_wanted(const struct box *box);

/** Tell if a box in a strip goes across all columns. */
bool columns_is_spanner(const struct box *box);

/**
 * Find the column of a side of an area in the strip.
 *
 * \param c     The columns
 * \param area  Area in the strip, as it is on the window
 * \param end   The last side of the area, or else the first one
 * \param run   Updated to the number of the run
 * \return number of the column in the run
 */
int columns_find(const struct box_columns *c, const struct rect *area,
		bool end, int *run);

/**
 * Get the place of the line before a column, from the edge of the padding.
 *
 * \param c       The columns
 * \param run     Number of the run
 * \param column  Number of the column, 1 or more
 * \param width   Width of the line
 * \param line    Updated to the place
 */
void columns_rule(const struct box_columns *c, int run, int column, int width,
		struct rect *line);

/**
 * Get how far the content of a column is from its place in the strip.
 *
 * \param c       The columns
 * \param run     Number of the run
 * \param column  Number of the column in the run
 * \param dx      Updated to the distance to the right
 * \param dy      Updated to the distance down
 */
void columns_shift(const struct box_columns *c, int run, int column, int *dx,
		int *dy);

/**
 * Get the part of a box that a column shows, from the edge of the padding.
 *
 * It reaches to the middle of the gaps, the outer sides are open.
 */
void columns_area(const struct box_columns *c, int run, int column,
		struct rect *area);

/** Get how far a search for a point must move the content. */
void columns_search(struct box_columns *c, int x, int y);

/** Get the narrowest and the widest size of a box with columns. */
void columns_minmax(const struct html_content *content, const struct box *box,
		int *min, int *max);

/**
 * Lay out a box with columns.
 *
 * \param block            The box, its width is known
 * \param viewport_height  Height of the window
 * \param content          Content of the box
 * \param used             Updated to the height that the content needs
 * \return false if memory ran out
 */
bool columns_layout(struct box *block, int viewport_height,
		struct html_content *content, int *used);

/** Get the smallest area around the columns that a part of the strip is in. */
void columns_cover(const struct box_columns *c, const struct rect *strip,
		struct rect *area);

/** What the layout of a strip has to know about the breaks. */
struct column_breaks;

/** Tell if the content of a box is being laid out as a strip. */
bool columns_is_strip(const struct html_content *content,
		const struct box *box);

/** Whether a place in the strip is at the top of a column. */
bool columns_at_start(struct html_content *content, int y);

/** Note that the content goes down to a place in the strip. */
void columns_reach(struct html_content *content, int y);

/**
 * Get how far a box has to move down so that no break cuts what is in it.
 *
 * \param content  content of the box
 * \param box      the box, it was laid out
 * \param y        top of its border in the strip
 * \param before   height above it that stays with it
 * \param after    height below it that stays with it
 */
int columns_gap(struct html_content *content, const struct box *box, int y,
		int before, int after);

/** Get how far a box must move down for a break that is asked for. */
int columns_forced_gap(struct html_content *content, int y);

/** Tell if a box asks for a break before or after it. */
bool columns_wants_break(const struct box *box, bool after);

/** Get a margin without the part that comes after a break. */
int columns_margin(struct html_content *content, int y, int margin);

/** End a run, with a box that goes across all columns or NULL. */
bool columns_end_run(struct html_content *content, int y, struct box *spanner);

/**
 * Move the lines of an inline container so that no break cuts them.
 *
 * \param content    content of the box
 * \param container  the inline container, its lines are laid out
 * \param y          its top in the strip
 * \param before     height above it that stays with its first line
 * \param after      height below it that stays with its last line
 * \return how far the container itself has to move down
 */
int columns_break_lines(struct html_content *content, struct box *container,
		int y, int before, int after);

/** Put the lines of an inline container back to where they were. */
void columns_join_lines(struct box *container);

/** Start a box that must stay in one piece. */
void columns_keep(struct html_content *content, struct box *box, int y);

/**
 * End a box that was given to columns_keep().
 *
 * \param content  content of the box
 * \param box      the box
 * \param y        its bottom in the strip
 * \param before   height above it that stays with it
 * \param after    height below it that stays with it
 * \return how far the box has to move down
 */
int columns_kept(struct html_content *content, struct box *box, int y,
		int before, int after);

#endif
