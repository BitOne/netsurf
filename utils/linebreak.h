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
 * Places where a line of text can end (interface).
 */

#ifndef NETSURF_UTILS_LINEBREAK_H_
#define NETSURF_UTILS_LINEBREAK_H_

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/** How strict the rules for Chinese and Japanese are */
enum linebreak_strict {
	LINEBREAK_AUTO,
	LINEBREAK_LOOSE,
	LINEBREAK_NORMAL,
	LINEBREAK_STRICT,
	LINEBREAK_ANYWHERE	/**< around every character */
};

/** What happens between letters */
enum linebreak_words {
	LINEBREAK_WORDS,	/**< by the kind of letters */
	LINEBREAK_ALL,		/**< lines can end between all letters */
	LINEBREAK_KEEP		/**< lines never end between letters */
};

/** Rules of a text. All 0 is right for most texts. */
struct linebreak_rules {
	uint8_t strict;		/**< an enum linebreak_strict */
	uint8_t words;		/**< an enum linebreak_words */
	bool east_asian;	/**< the language is Chinese or Japanese */
	bool break_spaces;	/**< a line can end after each space */
	bool no_hyphens;	/**< soft hyphens do nothing */
};

/** What is known of the text before a character. All 0 at its start. */
struct linebreak {
	uint32_t last;	/**< last character that is not a combining mark */
	uint32_t real;	/**< last character */
	int32_t cluster; /**< state of the search for whole characters */
	bool space;	/**< there are spaces after it */
	bool odd_flag;	/**< half of the letters of a flag were seen */
	bool alone;	/**< the last character is a hyphen after a space */
};

/** Character that stands for a picture or another box in a line */
#define LINEBREAK_OBJECT 0xfffc

/**
 * Add a character to a text.
 *
 * \param state  the text before, updated
 * \param rules  rules of the text
 * \param c      the character
 * \return whether a line can end before the character
 */
bool linebreak_next(struct linebreak *state,
		const struct linebreak_rules *rules, uint32_t c);

/** Whether a character is a space that hangs at the end of a line. */
bool linebreak_is_space(uint32_t c);

/**
 * Whether the line can grow after a character when a text is justified.
 *
 * \param c    the character
 * \param all  it can grow after every character
 */
bool linebreak_stretches(uint32_t c, bool all);

/** Whether a character is a mark on the character before. */
bool linebreak_is_mark(uint32_t c);

/** Whether a character is one of those that are wide in East Asian text. */
bool linebreak_is_wide(uint32_t c);

/**
 * Find the end of a character with all its marks.
 *
 * \param s     text
 * \param l     its length
 * \param from  start of the character
 */
size_t linebreak_cluster(const char *s, size_t l, size_t from);

#endif
