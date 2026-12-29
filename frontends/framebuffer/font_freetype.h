/*
 * Copyright 2008 Vincent Sanders <vince@simtec.co.uk>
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

#ifndef NETSURF_FB_FONT_FREETYPE_H
#define NETSURF_FB_FONT_FREETYPE_H

#include <ft2build.h>  
#include FT_FREETYPE_H 
#include FT_GLYPH_H

extern int ft_load_type;

/**
 * Paint a glyph.
 *
 * \param pw     data of the caller
 * \param glyph  the picture
 * \param x      place on the line
 * \param y      the line
 * \param thick  it is painted twice to look bold
 */
typedef void fb_glyph_draw(void *pw, FT_BitmapGlyph glyph, int x, int y,
		bool thick);

/**
 * Paint a text.
 *
 * \param fstyle  style of the text
 * \param x       start of the text
 * \param y       the line
 * \param text    the text in UTF-8
 * \param length  its length
 * \param draw    what paints a glyph
 * \param pw      data for this function
 */
void fb_font_draw(const plot_font_style_t *fstyle, int x, int y,
		const char *text, size_t length, fb_glyph_draw *draw, void *pw);

/** Tell if a character is one of the spaces that only have a width. */
bool fb_font_is_blank(uint32_t c);

/** Whether a character is never seen and has no width. */
bool fb_font_is_hidden(uint32_t c);

/** Whether a style has space between characters. */
static inline bool fb_font_is_spaced(const plot_font_style_t *fstyle)
{
	return (fstyle->letter_spacing | fstyle->word_spacing |
			fstyle->stretch) != 0;
}

/**
 * Get the space after a character.
 *
 * \param fstyle  style of the text
 * \param ucs4    the character
 * \param string  the text after it
 * \param length  length of that text
 * \return pixels times 1024
 */
int fb_font_extra(const plot_font_style_t *fstyle, uint32_t ucs4,
		const char *string, size_t length);

#endif /* NETSURF_FB_FONT_FREETYPE_H */
