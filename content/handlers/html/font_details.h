/*
 * Copyright 2009 John-Mark Bell <jmb@netsurf-browser.org>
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
 * What styles say about their fonts besides the usual.
 */

#ifndef NETSURF_HTML_FONT_DETAILS_H
#define NETSURF_HTML_FONT_DETAILS_H

#include <libcss/libcss.h>
#include <libcss/font_face.h>

struct plot_font_details;

/**
 * Get what a style says about its font besides the usual.
 *
 * \param style     the style
 * \param document  page of the style
 * \return the description, which is never freed, or NULL if there is nothing
 */
const struct plot_font_details *font_details(const css_computed_style *style,
		const void *document);

/** Get the features, the axes and the language of a font face, or NULL. */
const struct plot_font_details *font_details_of_face(
		const css_font_face_details *face);

/** Read the \@font-feature-values rules of a page again. */
void font_details_find_names(const void *document, css_select_ctx *ctx,
		const css_media *media, const css_unit_ctx *unit_ctx);

/** Forget the \@font-feature-values rules of a page. */
void font_details_forget(const void *document);

/**
 * Read a number or a percentage, also calc() without other units.
 *
 * \param text  start of the value, updated to its end
 */
float font_details_number(const char **text);

#endif
