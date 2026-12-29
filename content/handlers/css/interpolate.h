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
 * Computed values as text and values between two of them.
 */

#ifndef NETSURF_CSS_INTERPOLATE_H_
#define NETSURF_CSS_INTERPOLATE_H_

#include <stdbool.h>
#include <libcss/libcss.h>

/** The computed values of a style, as text */
struct css_snapshot;

/** How two values are put together */
enum css_mix {
	CSS_MIX_BETWEEN, /**< a value between the two */
	CSS_MIX_ADD, /**< the second one added to the first one */
	CSS_MIX_ACCUMULATE /**< the numbers of both added */
};

/**
 * Get the computed values of a style.
 *
 * \param style  the style, which must live as long as the result
 * \param ctx    unit conversion context
 * \return the values, or NULL if there is no memory
 */
struct css_snapshot *css_snapshot_make(const css_computed_style *style,
		const css_unit_ctx *ctx);

/** Hold the computed values of a style. css_snapshot_free() lets them go. */
struct css_snapshot *css_snapshot_ref(struct css_snapshot *s);

/** Free the computed values of a style. */
void css_snapshot_free(struct css_snapshot *s);

/**
 * Get one value in a form that the style parser reads, with lengths in pixels.
 *
 * \param s     the values
 * \param name  name of a longhand or a custom property
 * \return the value, which belongs to s, or NULL if there is none
 */
const char *css_snapshot_get(struct css_snapshot *s, const char *name);

/**
 * Find the properties that differ, without the custom ones.
 *
 * \param a   values of one style
 * \param b   values of another style
 * \param cb  gets the name and both values, which belong to a and b
 * \param pw  data for the function
 */
void css_snapshot_diff(struct css_snapshot *a, struct css_snapshot *b,
		void (*cb)(void *pw, const char *name, const char *from,
		const char *to), void *pw);

/** Room for a value from css_compare_value() */
#define CSS_VALUE_ROOM 48

/**
 * Compare a property of two styles without a snapshot.
 *
 * \param name  name of the property
 * \param a     one style
 * \param b     another style
 * \param from  updated to the value in a, if it differs
 * \param to    updated to the value in b, if it differs
 * \return 0 if it is the same, 1 if it differs, -1 if a snapshot is needed
 */
int css_compare_value(const char *name, const css_computed_style *a,
		const css_computed_style *b, char from[CSS_VALUE_ROOM],
		char to[CSS_VALUE_ROOM]);

/** Whether a property is inherited. */
bool css_is_inherited(const char *name);

/**
 * Put two values together.
 *
 * \param name  name of the property
 * \param a     first value, as css_snapshot_get() gives it
 * \param b     second value
 * \param p     how far the result is from the first to the second value, not
 *              used to add
 * \param mix   what to do
 * \param size  width and height of the border box
 * \return the value, which the caller frees, or NULL if the values can not be
 *         put together
 */
char *css_interpolate(const char *name, const char *a, const char *b, double p,
		enum css_mix mix, const double size[2]);

#endif
