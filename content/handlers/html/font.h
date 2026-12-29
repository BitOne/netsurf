/*
 * Copyright 2014 Vincent Sanders <vince@netsurf-browser.org>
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
 * Internal font handling interfaces.
 *
 * These functions provide font related services. They all work on
 * UTF-8 strings with lengths given.
 */

#ifndef NETSURF_HTML_FONT_H
#define NETSURF_HTML_FONT_H

struct plot_font_style;
struct box;

/**
 * Populate a font style using data from a computed CSS style
 *
 * \param unit_len_ctx  Length conversion context
 * \param css      Computed style to consider
 * \param fstyle   Font style to populate
 */
void font_plot_style_from_css(const css_unit_ctx *unit_len_ctx,
			      const css_computed_style *css,
			      struct plot_font_style *fstyle);

/**
 * Populate a font style for the text of a box, with the width that its spaces
 * have in a justified line.
 *
 * \param unit_len_ctx  Length conversion context
 * \param box           Box with the text
 * \param fstyle        Font style to populate
 */
void font_plot_style_from_box(const css_unit_ctx *unit_len_ctx,
			      const struct box *box,
			      struct plot_font_style *fstyle);

/** Get the weight for plotting of a CSS font weight. */
int plot_font_weight(css_fixed weight);

/**
 * Measure the unit ch or ex of a font, for libcss.
 *
 * \param pw     length conversion context of the document
 * \param style  style with the font, or NULL
 * \param unit   CSS_UNIT_CH or CSS_UNIT_EX
 * \return the length in CSS pixels
 */
css_fixed font_measure_unit(void *pw, const css_computed_style *style,
		const css_unit unit);

#endif
