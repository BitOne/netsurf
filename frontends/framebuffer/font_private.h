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
 * What the files for the fonts of FreeType share.
 */

#ifndef NETSURF_FB_FONT_PRIVATE_H
#define NETSURF_FB_FONT_PRIVATE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include <ft2build.h>
#include FT_CACHE_H

#include "netsurf/plot_style.h"

struct page_font;
struct shape_font;
struct fb_word;

/* cache manager faceID data to create freetype faceid on demand */
typedef struct fb_faceid_s {
	char *fontfile; /* path to font */
	int index; /* index of font */
	int cidx; /* character map index for unicode */
	struct fb_faceid_s *next; /* next one made from the same font */
	const struct page_font *font; /* font of a page, or NULL */
	const float *axes; /* value of each axis, or NULL */
	int shear; /* slant that is made here times 65536, 0 for none */
	float scale; /* size of the letters, 1 is normal */
	struct shape_font *shape; /* the font for shaping, or NULL */
} fb_faceid_t;

/** Added to a character that is followed by the sign for a colour picture */
#define FB_PICTURE 0x40000000

/** Largest number of fonts that are tried for a character */
#define CHOICE_MAX 24

/** The fonts to try for the characters of a style, the best one first. */
struct font_choice {
	struct font_choice *next;
	const void *document; /**< page of the style */
	lwc_string **families; /**< names in the style, ended by NULL */
	plot_font_generic_family_t family; /**< generic family of the style */
	int weight; /**< weight of the style */
	uint8_t italic; /**< 1 for an italic style, 2 for oblique */
	const struct plot_font_details *details; /**< more of the style */
	/** Small letters have to be made for some font */
	bool fakes;
	plot_style_fixed optical; /**< the size that it is for, 0 for all */
	int8_t spaces; /**< words are shaped with spaces: 1, 0, -1 unknown */
	int count; /**< number of fonts */
	float ex; /**< height of the x in the first font, 0 if unknown */
	struct chosen_font {
		fb_faceid_t *face;
		bool thick; /**< it is painted twice to look bold */
		bool faked; /**< small letters are made here */
		int8_t raise; /**< how far they are raised, in percent */
		fb_faceid_t *tiny; /**< the font in the size for them */
	} fonts[CHOICE_MAX];
};

/** A character in the fonts of a style. */
struct advance {
	const struct font_choice *choice; /**< the fonts */
	uint32_t size; /**< size of the font */
	uint32_t ucs4; /**< the character */
	FT_UInt glyph; /**< number of the glyph in its font */
	int16_t width; /**< its width in pixels */
	uint8_t font; /**< which of the fonts has it */
};

/** Fill in the font and the size of a style. */
void fb_font_scaler(const plot_font_style_t *fstyle, FTC_Scaler srec,
		fb_faceid_t *face);

/** Prepare to look for character widths in a font. */
void fb_font_find(const plot_font_style_t *fstyle, struct advance *font);

/** Find a character in the fonts of a style, valid until the next call. */
const struct advance *fb_font_advance(const plot_font_style_t *fstyle,
		const struct advance *font, uint32_t ucs4);

/**
 * Get the picture of a glyph that begins between two pixels.
 *
 * \param quarter  how many quarters of a pixel it moves to the right
 * \return the picture, valid until the next call, or NULL if the glyph has
 *         only the picture at whole pixels
 */
FT_BitmapGlyph fb_font_glyph_between(const plot_font_style_t *fstyle,
		fb_faceid_t *face, FT_UInt number, int quarter);

/** Get the picture of a glyph, or NULL. */
FT_Glyph fb_font_glyph(const plot_font_style_t *fstyle, fb_faceid_t *face,
		FT_UInt glyph);

/** Path that is made from the outlines of glyphs */
struct fb_outline {
	float *p; /**< elements of the path */
	unsigned int count; /**< number of elements */
	unsigned int size; /**< number of elements that fit */
	float x, y; /**< place of the glyph */
	float at[2]; /**< last point */
	bool open; /**< a shape was started */
	bool failed; /**< there is no memory */
};

/** Add the outline of a glyph to a path. */
void fb_font_trace(const plot_font_style_t *fstyle, fb_faceid_t *face,
		FT_UInt glyph, int x, int y, bool thick,
		struct fb_outline *out);

/** Tell if a font has colour pictures. */
bool fb_font_is_coloured(const fb_faceid_t *face);

/** Get the glyph of a character in one font, 0 if it has none. */
FT_UInt fb_font_lookup(fb_faceid_t *face, uint32_t ucs4);

/** Get the FreeType face of a font, or NULL. */
FT_Face fb_font_face(fb_faceid_t *face);

/** Get the family of a font of a page, or NULL. */
lwc_string *fb_font_family(const fb_faceid_t *face);

/** Where in a text the widths of characters are asked. */
struct fb_walker {
	const plot_font_style_t *fstyle; /**< style of the text */
	struct advance font; /**< its fonts */
	const char *string; /**< the text */
	size_t length; /**< its length */
	const struct fb_word *word; /**< the word at the place, or NULL */
	size_t start; /**< start of the word */
	size_t end; /**< end of the word */
	int width; /**< width of the character if there is no word */
};

/** Get the style that a text was measured with before it was scaled. */
const plot_font_style_t *fb_font_measured(const plot_font_style_t *fstyle,
		plot_font_style_t *room);

/** Begin to ask for the characters of a text. */
void fb_words_begin(struct fb_walker *walker, const plot_font_style_t *fstyle,
		const char *string, size_t length);

/** Find the word at a place that is not in the last one. */
void fb_words_find(struct fb_walker *walker, size_t at);

/** Get the width of a word in pixels. */
int fb_words_width(const struct fb_word *word);

/** Get the width of each character of a word, at the place of its first byte. */
const int16_t *fb_words_advances(const struct fb_word *word);

/** Get the width of the character at a place of a text. */
static inline int fb_words_advance(struct fb_walker *walker, size_t at)
{
	if (at >= walker->end)
		fb_words_find(walker, at);
	return walker->word == NULL ? walker->width :
			fb_words_advances(walker->word)[at - walker->start];
}

/** Mark of a font of a choice that stands for its small letters */
#define FB_SMALL 0x80

/** Get a font of a choice by its number. */
static inline fb_faceid_t *fb_choice_face(const struct font_choice *choice,
		int number)
{
	return (number & FB_SMALL) != 0 ?
			choice->fonts[number & ~FB_SMALL].tiny :
			choice->fonts[number].face;
}

/** Get the font for shaping, or NULL. */
struct shape_font *fb_words_shape(fb_faceid_t *face);

/** Get the number of axes of a font. */
int fb_font_axis_count(const fb_faceid_t *face);

/** Get the settings of the rule that a font comes from, or NULL. */
const struct plot_font_details *fb_font_details(const fb_faceid_t *face);

/** Forget all words, because the fonts have changed. */
void fb_words_forget(void);

/** Tell if a letter belongs to a script that joins its letters. */
bool fb_font_is_cursive(uint32_t c);

#endif
