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

#ifndef NETSURF_HTML_FONTS_H
#define NETSURF_HTML_FONTS_H

#include <stdbool.h>
#include <libcss/libcss.h>

struct html_content;

/**
 * Look again for the fonts that texts need after the style sheets changed.
 *
 * \param c  the page
 */
void html_fonts_recheck(struct html_content *c);

/**
 * Fetch the fonts for a text that the page describes with \@font-face.
 *
 * \param c       the page
 * \param style   style of the text
 * \param text    the text in UTF-8, or NULL if it is not known yet
 * \param length  length of the text
 */
void html_fonts_want(struct html_content *c, const css_computed_style *style,
		const char *text, size_t length);

/**
 * Get the state of a font by its address.
 *
 * \return 0 if no text needs it, 1 if it is on its way, 2 if it is there and
 *         3 if it did not load
 */
int html_fonts_state(const struct html_content *c, const char *url);

/** Tell if fonts of a page are on their way. */
bool html_fonts_loading(const struct html_content *c);

/**
 * Let the load event wait for the fonts that are on their way.
 *
 * To call when the page becomes ready: fonts that scripts wanted earlier must
 * not hold up the parser.
 */
void html_fonts_await(struct html_content *c);

/** Stop waiting for fonts, for a page whose load was stopped. */
void html_fonts_stop(struct html_content *c);

/** Get a number that changes when a font arrives. */
uint32_t html_fonts_serial(void);

/** Free the fonts of a page. */
void html_fonts_free(struct html_content *c);

#endif
