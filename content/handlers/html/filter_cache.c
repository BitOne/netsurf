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
 * Implementation of the store for results of filters.
 */

#include <ctype.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "utils/errors.h"
#include "netsurf/bitmap.h"
#include "desktop/gui_internal.h"
#include "html/filter_cache.h"
#include "html/picture.h"

/** Most bytes that the results use together */
#define BYTES_MAX (16 << 20)

/** Result of filters */
struct entry {
	struct entry *next;
	struct filter_source source;
	char *filter;
	struct picture out;
	size_t bytes;
};

/** Results, the last used is the first */
static struct entry *entries;

/** Free a result. */
static void free_entry(struct entry *e)
{
	guit->bitmap->destroy(e->source.black);
	guit->bitmap->destroy(e->source.white);
	free(e->filter);
	free(e->out.dot);
	free(e);
}

/** Free the results that were not used for the longest time. */
static void make_room(void)
{
	struct entry **at = &entries, *e;
	size_t bytes = 0;

	while ((e = *at) != NULL) {
		bytes += e->bytes;
		if (bytes > BYTES_MAX) {
			*at = e->next;
			bytes -= e->bytes;
			free_entry(e);
		} else {
			at = &e->next;
		}
	}
}

/** Compare the pixels of two bitmaps. */
static bool same_pixels(struct bitmap *a, struct bitmap *b, int w, int h)
{
	const uint32_t *p = (void *) guit->bitmap->get_buffer(a);
	const uint32_t *q = (void *) guit->bitmap->get_buffer(b);
	size_t p_row = guit->bitmap->get_rowstride(a) / 4;
	size_t q_row = guit->bitmap->get_rowstride(b) / 4;
	uint32_t other;
	int x, y;

	for (y = 0; y < h; y++, p += p_row, q += q_row) {
		for (x = 0, other = 0; x + 4 <= w; x += 4)
			other |= (p[x] ^ q[x]) | (p[x + 1] ^ q[x + 1]) |
					(p[x + 2] ^ q[x + 2]) |
					(p[x + 3] ^ q[x + 3]);
		for (; x < w; x++)
			other |= p[x] ^ q[x];
		if (other != 0)
			return false;
	}
	return true;
}

/* exported function documented in html/filter_cache.h */
bool filter_cache_allows(const char *filter)
{
	const char *s = filter;

	while (*s != '\0') {
		if (strncmp(s, "url(", 4) == 0)
			return false;
		if (strncmp(s, "drop-shadow(", 12) == 0 && s[12] != '#')
			return false;
		if (*s == '#') {
			s++;
			while (isxdigit((unsigned char)*s))
				s++;
		} else if (isdigit((unsigned char)*s)) {
			while (isdigit((unsigned char)*s) || *s == '.')
				s++;
			if (isalpha((unsigned char)*s) &&
					strncmp(s, "px", 2) != 0 &&
					strncmp(s, "deg", 3) != 0)
				return false;
		} else {
			s++;
		}
	}
	return true;
}

/* exported function documented in html/filter_cache.h */
const struct picture *filter_cache_find(const struct filter_source *s)
{
	struct entry **at, *e;

	for (at = &entries; (e = *at) != NULL; at = &e->next) {
		if (e->source.w != s->w || e->source.h != s->h ||
				e->source.scale != s->scale ||
				strcmp(e->filter, s->filter) != 0 ||
				!same_pixels(e->source.black, s->black, s->w,
						s->h) ||
				!same_pixels(e->source.white, s->white, s->w,
						s->h))
			continue;
		*at = e->next;
		e->next = entries;
		entries = e;
		return &e->out;
	}
	return NULL;
}

/* exported function documented in html/filter_cache.h */
const struct picture *filter_cache_add(const struct filter_source *s,
		const struct picture *out)
{
	size_t count = (size_t)s->w * s->h;
	size_t bytes = count * (sizeof(*out->dot) + 8);
	struct entry *e;

	if (bytes > BYTES_MAX)
		return NULL;
	e = calloc(1, sizeof(*e));
	if (e != NULL)
		e->filter = strdup(s->filter);
	if (e == NULL || e->filter == NULL) {
		free(e);
		return NULL;
	}
	e->source = *s;
	e->source.filter = e->filter;
	e->out = *out;
	e->bytes = bytes;
	e->next = entries;
	entries = e;
	make_room();
	return &e->out;
}

/* exported function documented in html/filter_cache.h */
void filter_cache_forget(const struct html_content *c)
{
	struct entry **at = &entries, *e;

	while ((e = *at) != NULL) {
		if (e->source.c == c) {
			*at = e->next;
			free_entry(e);
		} else {
			at = &e->next;
		}
	}
}
