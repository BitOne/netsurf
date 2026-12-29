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
 *
 * HTML internal font handling implementation.
 */

#include <string.h>
#include "utils/nsoption.h"
#include "utils/utils.h"
#include "netsurf/plot_style.h"

#include "netsurf/css.h"
#include "netsurf/layout.h"
#include "desktop/gui_internal.h"
#include "css/utils.h"
#include "html/box.h"
#include "html/private.h"
#include "html/layout_internal.h"

#include "html/font.h"
#include "html/styles.h"
#include "html/font_details.h"
#include "html/fonts.h"

/**
 * Map a generic CSS font family to a generic plot font family
 *
 * \param css Generic CSS font family
 * \return Plot font family
 */
static plot_font_generic_family_t
plot_font_generic_family(enum css_font_family_e css)
{
	plot_font_generic_family_t plot;

	switch (css) {
	case CSS_FONT_FAMILY_SERIF:
		plot = PLOT_FONT_FAMILY_SERIF;
		break;
	case CSS_FONT_FAMILY_MONOSPACE:
		plot = PLOT_FONT_FAMILY_MONOSPACE;
		break;
	case CSS_FONT_FAMILY_CURSIVE:
		plot = PLOT_FONT_FAMILY_CURSIVE;
		break;
	case CSS_FONT_FAMILY_FANTASY:
		plot = PLOT_FONT_FAMILY_FANTASY;
		break;
	case CSS_FONT_FAMILY_NONE:
		plot = nsoption_int(font_default);
		break;
	case CSS_FONT_FAMILY_SANS_SERIF:
	default:
		plot = PLOT_FONT_FAMILY_SANS_SERIF;
		break;
	}

	return plot;
}

/* exported function documented in html/font.h */
int plot_font_weight(css_fixed weight)
{
	return FIXTOINT(weight + FLTTOFIX(0.5));
}

/**
 * Map a CSS font style to plot font flags
 *
 * \param style  CSS font style
 * \return Computed plot flags
 */
static plot_font_flags_t plot_font_flags(enum css_font_style_e style)
{
	plot_font_flags_t flags = FONTF_NONE;

	if (style == CSS_FONT_STYLE_ITALIC)
		flags |= FONTF_ITALIC;
	else if (style == CSS_FONT_STYLE_OBLIQUE)
		flags |= FONTF_OBLIQUE;

	return flags;
}


/** Get a spacing of a text in pixels times 1024. */
static int font_spacing(const css_unit_ctx *unit_len_ctx,
		const css_computed_style *css, css_fixed length, css_unit unit)
{
	css_fixed em;

	if (css_unit_has_percent(length, unit)) {
		em = css_unit_len2device_px(css, unit_len_ctx, INTTOFIX(1),
				CSS_UNIT_EM);
		return css_unit_len2device_px_of(css, unit_len_ctx, length,
				unit, em);
	}
	return css_unit_len2device_px(css, unit_len_ctx, length, unit);
}

/* exported function documented in html/font.h */
void font_plot_style_from_box(const css_unit_ctx *unit_len_ctx,
		const struct box *box, plot_font_style_t *fstyle)
{
	font_plot_style_from_css(unit_len_ctx, box->style, fstyle);
	fstyle->stretch = box->stretch;
	if (box->parent != NULL && box->parent->bidi)
		fstyle->flags |= box->level & 1 ? FONTF_RTL : FONTF_LTR;
}

/** Get how the letters of a style stand on their line. */
static uint8_t font_turn(const css_computed_style *css)
{
	uint8_t mode = css_computed_writing_mode(css);
	lwc_string *value;

	if (mode == CSS_WRITING_MODE_HORIZONTAL_TB)
		return PLOT_FONT_FLAT;
	if (mode == CSS_WRITING_MODE_SIDEWAYS_LR)
		return PLOT_FONT_LEFT;
	if (mode == CSS_WRITING_MODE_SIDEWAYS_RL)
		return PLOT_FONT_RIGHT;
	value = css_computed_text_orientation(css);
	if (value == NULL || lwc_string_data(value)[0] == 'm')
		return PLOT_FONT_MIXED;
	return lwc_string_data(value)[0] == 'u' ? PLOT_FONT_UPRIGHT :
			PLOT_FONT_RIGHT;
}

/** Get the font of a style, without the spacing of its text. */
static void font_plot_style_basic(
		const css_unit_ctx *unit_len_ctx,
		const css_computed_style *css,
		plot_font_style_t *fstyle)
{
	lwc_string **families;
	css_fixed length = 0;
	css_unit unit = CSS_UNIT_PX;
	lwc_string *justify;
	css_color col;

	fstyle->family = plot_font_generic_family(
			css_computed_font_family(css, &families));
	fstyle->families = families;

	css_computed_font_size(css, &length, &unit);
	fstyle->size = FIXTOINT(FMUL(css_unit_font_size_len2pt(css,
				      unit_len_ctx, length, unit),
				      INTTOFIX(PLOT_STYLE_SCALE)));

	/* Fonts have sizes in steps of 1/64 point. Rounding hides that a size
	 * such as 0.8em is not exact in fixed point. */
	fstyle->size = (fstyle->size + 8) / 16 * 16;

	/* Clamp font size to configured minimum, text of size 0 is hidden */
	if (fstyle->size > 0 && fstyle->size < (nsoption_int(font_min_size) * PLOT_STYLE_SCALE) / 10)
		fstyle->size = (nsoption_int(font_min_size) * PLOT_STYLE_SCALE) / 10;

	fstyle->weight = plot_font_weight(css_computed_font_weight(css));
	fstyle->flags = plot_font_flags(css_computed_font_style(css));

	css_computed_color(css, &col);
	fstyle->foreground = nscss_color_to_ns(col);
	fstyle->background = 0;
	fstyle->document = unit_len_ctx;

	fstyle->letter_spacing = fstyle->word_spacing = fstyle->stretch = 0;
	fstyle->details = font_details(css, unit_len_ctx);
	fstyle->turn = font_turn(css);
	fstyle->turned = false;
	fstyle->zoom = 0;
	justify = css_computed_text_justify(css);
	fstyle->stretch_all = justify != NULL && strcmp(lwc_string_data(
			justify), "inter-character") == 0;
}

/* exported function documented in html/font.h */
void font_plot_style_from_css(
		const css_unit_ctx *unit_len_ctx,
		const css_computed_style *css,
		plot_font_style_t *fstyle)
{
	css_fixed length = 0;
	css_unit unit = CSS_UNIT_PX;

	font_plot_style_basic(unit_len_ctx, css, fstyle);
	if (css_computed_letter_spacing(css, &length, &unit) ==
			CSS_LETTER_SPACING_SET)
		fstyle->letter_spacing = font_spacing(unit_len_ctx, css,
				length, unit);
	if (css_computed_word_spacing(css, &length, &unit) ==
			CSS_WORD_SPACING_SET)
		fstyle->word_spacing = font_spacing(unit_len_ctx, css, length,
				unit);
}

/* exported function documented in html/font.h */
css_fixed font_measure_unit(void *pw, const css_computed_style *style,
		const css_unit unit)
{
	const css_unit_ctx *ctx = pw;
	html_content *c;
	const int digits = 16;
	plot_font_style_t fstyle;
	int width = 0, ascent, descent;
	float height;
	css_fixed em = style == NULL ? ctx->font_size_default :
			css_unit_len2css_px(style, ctx, INTTOFIX(1),
			CSS_UNIT_EM);

	if (style == NULL)
		return FMUL(em, unit == CSS_UNIT_CH ? FLTTOFIX(0.5) :
				unit == CSS_UNIT_IC ? FLTTOFIX(1) :
				unit == CSS_UNIT_CAP ? FLTTOFIX(0.7) :
				unit == CSS_UNIT_LH ? FLTTOFIX(1.2) :
				FLTTOFIX(0.6));
	c = (html_content *) ((char *) pw - offsetof(html_content,
			unit_len_ctx));
	c->font_units = true;
	html_style_asks_font(true);
	html_fonts_want(c, style, unit == CSS_UNIT_IC ?
			"\xe6\xb0\xb4" : "0", unit == CSS_UNIT_IC ? 3 : 1);
	font_plot_style_basic(ctx, style, &fstyle);
	if (unit == CSS_UNIT_LH)
		return guit->layout->metrics(&fstyle, &ascent, &descent,
				&width) != NSERROR_OK ? FMUL(em, FLTTOFIX(1.2)) :
				css_unit_device2css_px(INTTOFIX(width),
				ctx->device_dpi);
	if (unit == CSS_UNIT_EX) {
		height = guit->layout->measure == NULL ? 0 :
				guit->layout->measure(&fstyle,
				PLOT_FONT_MEASURE_EX_HEIGHT);
		return FLTTOFIX(FIXTOFLT(em) * (height > 0 ? height : 0.5f));
	}
	if ((unit == CSS_UNIT_IC || unit == CSS_UNIT_CAP) &&
			guit->layout->measure != NULL)
		return FLTTOFIX(FIXTOFLT(em) * guit->layout->measure(&fstyle,
				unit == CSS_UNIT_IC ?
				PLOT_FONT_MEASURE_IC_WIDTH :
				PLOT_FONT_MEASURE_CAP_HEIGHT));
	if (guit->layout->width(&fstyle, "0000000000000000", digits,
			&width) != NSERROR_OK)
		return FMUL(em, FLTTOFIX(0.5));
	return css_unit_device2css_px(INTTOFIX(width) / digits,
			ctx->device_dpi);
}
