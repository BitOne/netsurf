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
 * Shaping of text: from characters to the glyphs of one font (interface).
 */

#ifndef NETSURF_FB_FONT_SHAPE_H
#define NETSURF_FB_FONT_SHAPE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

struct plot_font_details;

/** A font for shaping. */
struct shape_font;

/** What the shaper asks about a font. */
struct shape_calls {
	/** Get a copy of a table made with malloc, or NULL */
	uint8_t *(*table)(void *pw, uint32_t tag, size_t *size);
	/** Get the glyph of a character with a variation selector or 0 */
	uint32_t (*glyph)(void *pw, uint32_t c, uint32_t selector);
	/** Get the width of a glyph in pixels */
	int (*width)(void *pw, uint32_t glyph);
	/** Get the box of a glyph in pixels: left, top, width, height */
	bool (*box)(void *pw, uint32_t glyph, int box[4]);
};

/** A glyph of a shaped text. Sizes are in parts of 1/64 pixel. */
struct shape_glyph {
	uint32_t glyph; /**< number of the glyph */
	uint32_t from; /**< first character that it stands for */
	int width; /**< distance to the next glyph */
	int x; /**< distance to the right of its place */
	int y; /**< distance above its place */
};

/** A text to shape. */
struct shape_text {
	const uint32_t *text; /**< the characters */
	unsigned int length; /**< number of characters */
	uint32_t script; /**< what shape_script() gives */
	int size; /**< size of the font in parts of 1/64 pixel */
	bool spaced; /**< there is space between the letters */
	const void *family; /**< family of the font, for its settings */
	const struct plot_font_details *details; /**< settings, or NULL */
	bool rtl; /**< it goes from right to left */
	bool tiny; /**< small letters are made without the font */
};

/** The script of characters that are in all scripts. */
#define SHAPE_SCRIPT_COMMON 0

/**
 * Get the script of a character.
 *
 * \param c  the character
 * \return its ISO 15924 name, or SHAPE_SCRIPT_COMMON
 */
uint32_t shape_script(uint32_t c);

/** Get the character that two others stand for together, 0 if there is none. */
uint32_t shape_compose(uint32_t a, uint32_t b);

/** Whether the letters of a script can be put side by side as they are. */
bool shape_script_is_simple(uint32_t script);

/** Whether a script is written from right to left. */
bool shape_script_is_rtl(uint32_t script);

/**
 * Make a font for shaping.
 *
 * \param calls  what gives its data, must stay
 * \param pw     data for these functions, also the family of the font
 * \param rule   settings of the rule of the font, or NULL
 * \return the font, or NULL on memory exhaustion
 */
struct shape_font *shape_font_new(const struct shape_calls *calls, void *pw,
		const struct plot_font_details *rule);

/** Free a font for shaping. NULL is ignored. */
void shape_font_free(struct shape_font *font);

/**
 * Set the axes of a variable font.
 *
 * \param font    the font
 * \param values  a value for each axis, in the order of the font
 * \param count   number of axes
 */
void shape_font_set_axes(struct shape_font *font, const float *values,
		unsigned int count);

/** Get the character that another one is seen as in text from right to left. */
uint32_t shape_mirror(uint32_t c);

/** Whether a font has no rules, so that each character is one glyph. */
bool shape_font_is_plain(const struct shape_font *font);

/**
 * Whether the rules that a style uses look at spaces.
 *
 * \param font     the font
 * \param space    glyph of the space
 * \param details  the settings of the style, or NULL
 */
bool shape_font_uses_space(struct shape_font *font, uint32_t space,
		const struct plot_font_details *details);

/** Whether a font has small capitals of a kind, an enum plot_font_caps. */
bool shape_font_has_caps(struct shape_font *font, int caps);

/** Whether a font has letters for an enum plot_font_position. */
bool shape_font_has_position(struct shape_font *font, int position);

/**
 * Shape a text.
 *
 * \param font   the font
 * \param text   the text
 * \param count  updated to the number of glyphs
 * \return the glyphs from left to right, valid until the next call, or NULL
 */
const struct shape_glyph *shape_run(struct shape_font *font,
		const struct shape_text *text, unsigned int *count);

#endif
