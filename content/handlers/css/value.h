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
 * Reader for the values that libcss gives as text.
 *
 * libcss has checked the text and written it in its usual form.
 */

#ifndef NETSURF_CSS_VALUE_H_
#define NETSURF_CSS_VALUE_H_

#include <stdbool.h>
#include <stdio.h>
#include <libcss/libcss.h>

/** What a number stands for */
enum css_amount_kind {
	CSS_AMOUNT_NONE, /**< there is no number */
	CSS_AMOUNT_NUMBER,
	CSS_AMOUNT_LENGTH, /**< in pixels */
	CSS_AMOUNT_FLEX,
	CSS_AMOUNT_ANGLE /**< in radians */
};

/** A number with a unit, or the result of a function like calc() */
struct css_amount {
	enum css_amount_kind kind;
	double value; /**< with the percentages in it */
	bool percent; /**< a percentage was used */
};

/**
 * Read a number.
 *
 * \param text   updated to the end of the number and the spaces after it
 * \param style  style that lengths depend on
 * \param ctx    unit conversion context
 * \param base   what 100% stands for
 * \param out    updated to the number
 * \return false if there is no number
 */
bool css_amount_read(const char **text, const css_computed_style *style,
		const css_unit_ctx *ctx, double base, struct css_amount *out);

/**
 * Read the number of a function of a filter, within its limits.
 *
 * \param name   text that starts with the name of the function
 * \param text   updated to the end of the number and the spaces after it
 * \param style  style that lengths depend on
 * \param ctx    unit conversion context
 * \return the number, radians for hue-rotate and pixels for blur
 */
double css_filter_amount(const char *name, const char **text,
		const css_computed_style *style, const css_unit_ctx *ctx);

/**
 * Whether will-change has one of some names.
 *
 * \param names  names with a space before and after each of them
 */
bool css_will_change(const css_computed_style *style, const char *names);

/** Go over a character and the spaces after it, if it is the next one. */
bool css_value_take(const char **text, char c);

/** Go over a word and the spaces after it, if it is the next one. */
bool css_value_word(const char **text, const char *word);

/** Go over the name and the bracket of a function, if it is the next one. */
bool css_value_function(const char **text, const char *name);

/**
 * Write a value that is kept as text with its lengths in pixels.
 *
 * \return the text for the caller to free, NULL without memory
 */
char *css_value_plain(lwc_string *value, const css_computed_style *style,
		const css_unit_ctx *ctx);

/**
 * Write the computed values for flex and grid layout, and the other values
 * that are kept as text, as declarations without semicolons.
 */
void css_value_dump(FILE *f, const css_computed_style *style,
		const css_unit_ctx *ctx);

#endif
