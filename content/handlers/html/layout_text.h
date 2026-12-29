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
 * Lines of text: where they end, and how their spaces grow (interface).
 */

#ifndef NETSURF_HTML_LAYOUT_TEXT_H_
#define NETSURF_HTML_LAYOUT_TEXT_H_

#include <stdbool.h>
#include <libcss/libcss.h>

#include "utils/linebreak.h"

struct box;
struct html_content;
struct plot_font_style;

/** Ways to break a line inside a word that does not fit */
enum word_break {
	BREAK_NEVER,	/**< words are not broken */
	BREAK_LAST,	/**< words are broken when they do not fit on a line */
	BREAK_SMALL	/**< the same, and the smallest width is a character */
};

/** How a text breaks into lines. */
struct text_rules {
	struct linebreak_rules lines;	/**< rules between characters */
	uint8_t word;	/**< an enum word_break */
	bool wrap;	/**< lines can end in the text */
	bool keep;	/**< spaces are kept, they hang at the end of a line */
};

/** State of the search for the smallest width of a line. */
struct text_min {
	struct linebreak state;
	const struct box *before; /**< last box with text or a picture */
	int run;	/**< width since the last place where a line can end */
	int spaces;	/**< width of the spaces after that */
	int min;	/**< widest part so far */
};

/** Whether a style lets no line break happen between words. */
bool layout_is_no_wrap(const css_computed_style *style);

/** Whether a style keeps the spaces and line feeds of the document. */
bool layout_keeps_spaces(const css_computed_style *style);

/** Whether a box in a line is placed later, out of the line. */
bool layout_leaves_line(const struct box *b);

/** Get the rules of the text in a box. */
void layout_text_rules(const struct box *b, struct text_rules *rules);

/**
 * Find the width of the space after a box in a line.
 *
 * \param content  The document
 * \param b        The box
 * \return the width, 0 if there is no space
 */
int layout_space(const struct html_content *content, struct box *b);

/**
 * Find the width of a box that has only tabs.
 *
 * \param content  The document
 * \param b        The box
 * \param x        Place of the box from the start of its block
 */
int layout_tab_width(const struct html_content *content, const struct box *b,
		int x);

/** Whether a box has only tabs. */
bool layout_is_tab(const struct box *b);

/**
 * Get the text that shows where a word is broken.
 *
 * \param b       Box with the start of the word
 * \param length  Updated to the length of the text
 */
const char *layout_hyphen(const struct box *b, size_t *length);

/** Make a box as it was before it got its place in a line. */
void layout_reset_text(struct box *b);

/**
 * Tell if a line can end between the boxes from first up to a box.
 *
 * \param first  first box of the line
 * \param end    the box, or NULL for the end of the text
 */
bool layout_has_break(struct box *first, const struct box *end);

/**
 * End a line that is too long.
 *
 * \param content  the document
 * \param first    first box of the line
 * \param stop     first box that has no place yet, or NULL
 * \param width    width of the line
 * \param floats   floats make the line shorter
 * \param next     updated to the first box of the next line
 * \param x        updated to the end of the line, without spaces that hang
 * \param below    updated to true if nothing fits next to the floats
 * \param whole    updated to false if no place between words fits
 * \return false on memory exhaustion
 */
bool layout_break_line(struct html_content *content, struct box *first,
		struct box *stop, int width, bool floats, struct box **next,
		int *x, bool *below, bool *whole);

/**
 * Take the spaces at the end of a line out of it.
 *
 * \param content  the document
 * \param first    first box of the line, all have their place
 * \param end      box after the line, or NULL
 * \param width    width of the line
 * \param x        end of the line
 * \param forced   nothing but the text itself ends the line here
 * \return the end of the line without the spaces
 */
int layout_trim_line(struct html_content *content, struct box *first,
		const struct box *end, int width, int x, bool forced);

/**
 * Make the spaces of a line wider.
 *
 * \param content  the document
 * \param first    first box of the line, all have their place
 * \param end      box after the line, or NULL
 * \param extra    the width to add
 * \return whether there was something to make wider
 */
bool layout_justify_line(const struct html_content *content,
		struct box *first, const struct box *end, int extra);

/** Add a text to the search for the smallest width of a line. */
void layout_min_text(const struct html_content *content, struct box *b,
		const struct plot_font_style *fstyle, struct text_min *min);

/** Add a picture or another box to that search. */
void layout_min_object(const struct html_content *content, struct box *b,
		int width, struct text_min *min);

/** Add the space after a box to that search. */
void layout_min_space(const struct html_content *content, struct box *b,
		struct text_min *min);

/** Get the smallest width of the line. */
int layout_min_end(struct text_min *min);

#endif
