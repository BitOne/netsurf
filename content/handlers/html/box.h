/*
 * Copyright 2005 James Bursa <bursa@users.sourceforge.net>
 * Copyright 2003 Phil Mellor <monkeyson@users.sourceforge.net>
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
 * Box interface.
 *
 */

#ifndef NETSURF_HTML_BOX_H
#define NETSURF_HTML_BOX_H

#include <limits.h>
#include <stdbool.h>
#include <libcss/libcss.h>

#include "netsurf/types.h"

#include "content/handlers/css/utils.h"

struct content;
struct box;
struct browser_window;
struct html_content;
struct nsurl;
struct dom_node;
struct dom_string;

#define UNKNOWN_WIDTH INT_MAX
#define UNKNOWN_MAX_WIDTH INT_MAX


typedef void (*box_construct_complete_cb)(struct html_content *c, bool success);


/**
 * Type of a struct box.
 */
typedef enum {
	BOX_BLOCK,
	BOX_INLINE_CONTAINER,
	BOX_INLINE,
	BOX_TABLE,
	BOX_TABLE_ROW,
	BOX_TABLE_CELL,
	BOX_TABLE_ROW_GROUP,
	BOX_FLOAT_LEFT,
	BOX_FLOAT_RIGHT,
	BOX_INLINE_BLOCK,
	BOX_BR,
	BOX_TEXT,
	BOX_INLINE_END,
	BOX_NONE,
	BOX_FLEX,
	BOX_INLINE_FLEX,
} box_type;


/**
 * Flags for a struct box.
 */
typedef enum {
	NEW_LINE    = 1 << 0,	/* first inline on a new line */
	STYLE_OWNED = 1 << 1,	/* style is owned by this box */
	PRINTED     = 1 << 2,	/* box has already been printed */
	PRE_STRIP   = 1 << 3,	/* PRE tag needing leading newline stripped */
	CLONE       = 1 << 4,	/* continuation of previous box from wrapping */
	MEASURED    = 1 << 5,	/* text box width has been measured */
	HAS_HEIGHT  = 1 << 6,	/* box has height (perhaps due to children) */
	MAKE_HEIGHT = 1 << 7,	/* box causes its own height */
	NEED_MIN    = 1 << 8,	/* minimum width is required for layout */
	REPLACE_DIM = 1 << 9,	/* replaced element has given dimensions */
	IFRAME      = 1 << 10,	/* box contains an iframe */
	CONVERT_CHILDREN = 1 << 11,  /* wanted children converting */
	IS_REPLACED = 1 << 12,	/* box is a replaced element */
	LAYER       = 1 << 13,	/* box is painted as a layer */
	SEARCH_ROOT = 1 << 14,	/* a search for a point stays in this box */
	CONTAINED   = 1 << 18,	/* the layout of the content is on its own */
	NOT_CONTAINED = 1 << 17, /* it depends on boxes further out */
	TRANSFORMED = 1 << 20,	/* the box is painted through a matrix */
	HAS_BAR_X   = 1 << 21,	/* automatic scroll bar at the bottom */
	HAS_BAR_Y   = 1 << 22,	/* automatic scroll bar at the right */
	NATURAL_SIZE = 1 << 23,	/* box.natural is the size of its picture */
	WIDTH_KNOWN = 1 << 24,	/* a flex container gives a table its width */
	RATIO_HEIGHT = 1 << 25,	/* the height comes from aspect-ratio */
	BLOCK_IN_LINE = 1 << 26, /* block out of the flow, with text before */
	FROM_RIGHT  = 1 << 27,	/* box.x is the static place of the right edge */
	CUT_LINE    = 1 << 28,	/* last text of the last line of a line-clamp */
	SIZE_KNOWN  = 1 << 19,	/* a grid gives the box its height */
	FLEX_ITEM   = 1 << 16,	/* parent of the element is a flex container */
	FIRST_LETTER = 1 << 29,	/* made by html_first_letter() */
	INSIDE_MARKER = 1 << 30, /* text of a marker with a place in the line */
	PASSED      = 1u << 31,	/* a search for a point looks through it */
	PART_DIM    = 1 << 15	/* only one dimension of a replaced element
				   is given, REPLACE_DIM goes when it loads */
} box_flags;


/**
 * Parts of a ruby element
 */
enum box_ruby {
	RUBY_NONE,
	RUBY_PAIR,	/**< Text with the annotation above it */
	RUBY_NOTE	/**< The annotation, first child of a pair */
};

/**
 * Languages that change how a text is shown
 */
enum text_language {
	TEXT_OTHER, TEXT_JAPANESE, TEXT_CHINESE, TEXT_KOREAN, TEXT_TURKISH,
	TEXT_DUTCH, TEXT_GREEK, TEXT_LITHUANIAN, TEXT_GERMAN
};


/**
 * Sides of a box
 */
enum box_side { TOP, RIGHT, BOTTOM, LEFT };


/**
 * Container for box border details
 */
struct box_border {
	enum css_border_style_e style;	/**< border-style */
	css_color c;			/**< border-color value */
	int width;			/**< border-width (pixels) */
};


/**
 * Table column data.
 */
struct column {
	/**
	 * Type of column.
	 */
	enum {
	      COLUMN_WIDTH_UNKNOWN,
	      COLUMN_WIDTH_FIXED,
	      COLUMN_WIDTH_AUTO,
	      COLUMN_WIDTH_PERCENT,
	      COLUMN_WIDTH_RELATIVE
	} type;

	/**
	 * Preferred width of column. Pixels for FIXED, percentage for
	 *  PERCENT, relative units for RELATIVE, unused for AUTO.
	 */
	int width;

	/**
	 * Minimum width of content.
	 */
	int min;

	/**
	 * Maximum width of content.
	 */
	int max;

	/** Width in percent of the table, or 0 */
	float percent;

	/** Place of the column from the first one */
	int x;

	/** A style sets the width in pixels */
	bool fixed;

	/** A cell starts in the column */
	bool used;

	/** An element makes the column */
	bool element;

	/** The column has no width and no space, as no cell starts in it */
	bool merged;

	/** visibility: collapse */
	bool hidden;
};


/**
 * Linked list of object element parameters.
 */
struct object_param {
	char *name;
	char *value;
	char *type;
	char *valuetype;
	struct object_param *next;
};


/**
 * Parameters for object element and similar elements.
 */
struct object_params {
	struct nsurl *data;
	char *type;
	char *codetype;
	struct nsurl *codebase;
	struct nsurl *classid;
	struct object_param *params;
};


/**
 * Node in box tree. All dimensions are in pixels.
 */
struct box {
	/**
	 * Type of box.
	 */
	box_type type;

	/**
	 * Box flags
	 */
	box_flags flags;

	/**
	 * DOM node that generated this box or NULL
	 */
	struct dom_node *node;

	/**
	 * DOM text that a BOX_TEXT or a BOX_BR shows a part of, or NULL. No
	 * reference is held.
	 */
	struct dom_node *text_node;

	/**
	 * Number of the build of the box tree that made or kept this box.
	 */
	unsigned int build;

	/**
	 * Computed styles for elements and their pseudo elements.
	 *  NULL on non-element boxes.
	 */
	css_select_results *styles;

	/**
	 * Style for this box. 0 for INLINE_CONTAINER and
	 *  FLOAT_*. Pointer into a box's 'styles' select results,
	 *  except for implied boxes, where it is a pointer to an
	 *  owned computed style.
	 */
	css_computed_style *style;

	/**
	 *  value of id attribute (or name for anchors)
	 */
	lwc_string *id;


	/**
	 * Next sibling box, or NULL.
	 */
	struct box *next;

	/**
	 * Previous sibling box, or NULL.
	 */
	struct box *prev;

	/**
	 * First child box, or NULL.
	 */
	struct box *children;

	/**
	 * Last child box, or NULL.
	 */
	struct box *last;

	/**
	 * Parent box, or NULL.
	 */
	struct box *parent;

	/**
	 * INLINE_END box corresponding to this INLINE box, or INLINE
	 * box corresponding to this INLINE_END box.
	 */
	struct box *inline_end;


	/**
	 * First float child box, or NULL. Float boxes are in the tree
	 * twice, in this list for the block box which defines the
	 * area for floats, and also in the standard tree given by
	 * children, next, prev, etc.
	 */
	struct box *float_children;

	/**
	 * Next sibling float box.
	 */
	struct box *next_float;

	/**
	 * If box is a float, points to box's containing block
	 */
	struct box *float_container;

	/**
	 * Level below which subsequent floats must be cleared.  This
	 * is used only for boxes with float_children
	 */
	int clear_level;

	/**
	 * Level below which floats have been placed.
	 */
	int cached_place_below_level;


	/**
	 * Rows and columns if this is a grid that was laid out, or NULL.
	 */
	struct grid_tracks *tracks;

	/**
	 * Transform of the box, or NULL if it never had one.
	 */
	struct box_transform *transform;

	/**
	 * Layouts that were found for the content of this box, or NULL.
	 */
	struct known_layouts *known;

	/** Part of a ruby element that this box is. */
	enum box_ruby ruby;

	/** Whether this is a row group that holds a caption. */
	bool is_caption;

	/** Whether y is the static place of the bottom edge. */
	bool from_bottom;

	/** The content of the box can be scrolled to the left or up. */
	bool scrolls_back;

	/**
	 * Writing mode of the content, or 0 for horizontal text. See
	 * layout_turn.h.
	 */
	unsigned char mode;

	/** Whether this is a cell of a hidden row or column, it is clipped. */
	bool part_hidden;

	/**
	 * Whether a flex container found the height of this item from its
	 * content, so that it is no base for percentages.
	 */
	bool height_free;

	/** Picture that is drawn for this control, see html/control.h. */
	unsigned char control;

	/**
	 * Whether min_width and max_width, here or further in, depend on a
	 * height further out.
	 */
	bool height_limits;

	/**
	 * Columns that the content is in, or NULL.
	 */
	struct box_columns *multicol;

	/**
	 * Lines that were moved for a break between columns, or NULL.
	 */
	struct column_gaps *gaps;

	/**
	 * Box that the place of this box is relative to instead of its parent,
	 * or NULL. For boxes that are not in the columns around their parent.
	 */
	struct box *holder;

	/**
	 * Coordinate of left padding edge relative to parent box, or
	 * relative to ancestor that contains this box in
	 * float_children for FLOAT_.
	 */
	int x;
	/**
	 * Coordinate of top padding edge, relative as for x.
	 */
	int y;

	/**
	 * Width of content box (excluding padding etc.).
	 */
	int width;
	/**
	 * Height of content box (excluding padding etc.).
	 */
	int height;

	/* These four variables determine the maximum extent of a box's
	 * descendants. They are relative to the x,y coordinates of the box.
	 *
	 * Their use depends on the overflow CSS property:
	 *
	 * Overflow:	Usage:
	 * visible	The content of the box is displayed within these
	 *		dimensions.
	 * hidden	These are ignored. Content is plotted within the box
	 *		dimensions.
	 * scroll	These are used to determine the extent of the
	 *		scrollable area.
	 * auto		As "scroll".
	 */
	int descendant_x0;  /**< left edge of descendants */
	int descendant_y0;  /**< top edge of descendants */
	int descendant_x1;  /**< right edge of descendants */
	int descendant_y1;  /**< bottom edge of descendants */

	/**
	 * What can be scrolled into view: the padding box and the boxes that
	 * hang out of it, relative to the x,y coordinates of the box. It has
	 * no room for letters above their line, the descendant edges have.
	 */
	struct rect extent;

	/** End of the content of a block with its last margin, from the edge
	 * of the padding where the blocks start. */
	int flow_end;

	/**
	 * Margin: TOP, RIGHT, BOTTOM, LEFT.
	 */
	int margin[4];

	/**
	 * Padding: TOP, RIGHT, BOTTOM, LEFT.
	 */
	int padding[4];

	/**
	 * Border: TOP, RIGHT, BOTTOM, LEFT.
	 */
	struct box_border border[4];

	/**
	 * Horizontal scroll.
	 */
	struct scrollbar *scroll_x;

	/**
	 * Vertical scroll.
	 */
	struct scrollbar *scroll_y;

	/**
	 * How far a script moved the content of a box that has no scrollbar.
	 */
	int shift_x, shift_y;

	/**
	 * How far a box with sticky position is from its place in the flow,
	 * set by html_layers_stick().
	 */
	int stick_x, stick_y;

	/**
	 * How far shadows and texts of this box and of the boxes in it can
	 * hang out of them, set by html_layers_update().
	 */
	int reach;

	/**
	 * Whether html_layers_update() has nothing to do for the boxes in this
	 * one. It stays so while the box is kept.
	 */
	bool flat;

	/**
	 * Width of box taking all line breaks (including margins
	 * etc). Must be non-negative.
	 */
	int min_width;

	/**
	 * Width that would be taken with no line breaks. Must be
	 * non-negative.
	 */
	int max_width;


	/**
	 * Text, or NULL if none. Unterminated.
	 */
	char *text;

	/**
	 * Length of text.
	 */
	size_t length;

	/**
	 * Width of space after current text (depends on font and size).
	 */
	int space;

	/**
	 * Style of the text that the space is in, or NULL for the style of the
	 * box.
	 */
	const css_computed_style *space_style;

	/**
	 * Width that is added to each space of the text to fill the line, as
	 * fixed point number.
	 */
	int stretch;

	/**
	 * Language of the text, an enum text_language.
	 */
	unsigned char language;

	/** Level of the direction of the text, even is from left to right. */
	unsigned char level;

	/** Level of the space after the text. */
	unsigned char space_level;

	/** Level of the paragraph that the box is in. */
	unsigned char para;

	/** For INLINE_CONTAINER: the boxes have levels. */
	bool bidi;

	/** The space after the text is seen at its left. */
	bool space_left;

	/** The line ends with a hyphen after the text. */
	bool hyphen;

	/** The width of the text depends on the end of the line. */
	bool fitted;

	/**
	 * Byte offset within a textual representation of this content.
	 */
	size_t byte_offset;


	/**
	 * Link, or NULL.
	 */
	struct nsurl *href;

	/**
	 * Link target, or NULL.
	 */
	const char *target;

	/**
	 * Title, or NULL.
	 */
	const char *title;


	/**
	 * Number of columns for TABLE / TABLE_CELL.
	 */
	unsigned int columns;

	/**
	 * Number of rows for TABLE only. For INLINE_CONTAINER, baseline of
	 * its first line, from its top, if baseline is not INT_MIN.
	 */
	unsigned int rows;

	/**
	 * Start column for TABLE_CELL. For INLINE_CONTAINER, how far floats
	 * move the first line to the right.
	 */
	unsigned int start_column;

	/**
	 * Array of table column data for TABLE only.
	 */
	struct column *col;

	/**
	 * Baseline of the last line of an inline container, from its top.
	 * INT_MIN when there is no line.
	 */
	int baseline;

	/**
	 * List marker box if this is a list-item, or NULL.
	 */
	struct box *list_marker;

	/**
	 * Texts of the element that depend on its place, or NULL.
	 */
	struct box_generated *generated;

	/**
	 * Elements inside this box that have no box themselves because of
	 * display: contents. They keep the styles of their children.
	 */
	struct box *contents;

	/**
	 * Pixels of the picture for each CSS pixel, from the srcset attribute.
	 * 0 is the same as 1.
	 */
	float density;

	/**
	 * Width and height of a canvas, for NATURAL_SIZE. The first one is the
	 * baseline of the first line for an inline container.
	 */
	int natural[2];

	/** Heights of the captions above and below a table */
	int caption[2];


	/**
	 * Form control data, or NULL if not a form control.
	 */
	struct form_control* gadget;


	/**
	 * (Image)map to use with this object, or NULL if none
	 */
	char *usemap;


	/**
	 * Background image for this box, or NULL if none
	 */
	struct hlcache_handle *background;


	/**
	 * Object in this box (usually an image), or NULL if none.
	 */
	struct hlcache_handle* object;

	/**
	 * Parameters for the object, or NULL.
	 */
	struct object_params *object_params;


	/**
	 * Iframe's browser_window, or NULL if none
	 */
	struct browser_window *iframe;

};


#endif
