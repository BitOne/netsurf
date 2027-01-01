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
 * Results of filters, kept for the next time the same pixels are filtered.
 */

#ifndef NETSURF_HTML_FILTER_CACHE_H
#define NETSURF_HTML_FILTER_CACHE_H

#include <stdbool.h>

struct html_content;
struct bitmap;
struct picture;

/** What a filter is used on */
struct filter_source {
	const struct html_content *c;
	const char *filter;	/**< text of the filters */
	float scale;		/**< pixels for a pixel of the page */
	int w, h;
	struct bitmap *black;	/**< painted on black */
	struct bitmap *white;	/**< painted on white */
};

/** Whether the result of filters only depends on their text and the pixels. */
bool filter_cache_allows(const char *filter);

/**
 * Look for the result of filters.
 *
 * \param s  what the filters are used on
 * \return the result, it stays until the next one is added, or NULL
 */
const struct picture *filter_cache_find(const struct filter_source *s);

/**
 * Keep the result of filters.
 *
 * \param s    what the filters were used on, its bitmaps are taken over
 * \param out  result, its pixels are taken over
 * \return the result, it stays until the next one is added, or NULL if it could
 *         not be kept and nothing was taken over
 */
const struct picture *filter_cache_add(const struct filter_source *s,
		const struct picture *out);

/** Forget the results for a page. */
void filter_cache_forget(const struct html_content *c);

#endif
