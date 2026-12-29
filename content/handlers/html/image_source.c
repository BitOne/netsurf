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
 * Choice of the picture of an img element: srcset, sizes and picture.
 */

#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <dom/dom.h>

#include "utils/ascii.h"
#include "utils/corestrings.h"
#include "content/content_factory.h"
#include "css/select.h"

#include "html/html.h"
#include "html/private.h"
#include "html/image_source.h"

/** Get an attribute by name. Free the result with dom_string_unref(). */
static dom_string *attribute(dom_node *n, const char *name)
{
	dom_string *key, *value = NULL;

	if (dom_string_create((const uint8_t *) name, strlen(name), &key) !=
			DOM_NO_ERR)
		return NULL;
	if (dom_element_get_attribute(n, key, &value) != DOM_NO_ERR)
		value = NULL;
	dom_string_unref(key);
	return value;
}

/** Tell if a node is an element with a name. */
static bool is_element(dom_node *n, const char *name)
{
	dom_node_type type;
	dom_string *tag = NULL;
	bool same;

	if (dom_node_get_node_type(n, &type) != DOM_NO_ERR ||
			type != DOM_ELEMENT_NODE ||
			dom_element_get_tag_name(n, &tag) != DOM_NO_ERR ||
			tag == NULL)
		return false;
	same = dom_string_byte_length(tag) == strlen(name) &&
			strncasecmp(dom_string_data(tag), name,
			strlen(name)) == 0;
	dom_string_unref(tag);
	return same;
}

/** Get a sheet with settings for parsing lengths. */
static css_stylesheet *length_sheet(void)
{
	static css_stylesheet *sheet;

	if (sheet == NULL)
		sheet = nscss_create_sheet((const uint8_t *) "", 0, "UTF-8",
				"about:blank", false);
	return sheet;
}

/** Find the end of a part that ends at a comma outside of brackets. */
static const char *part_end(const char *s, const char *e)
{
	int depth = 0;

	for (; s < e && (*s != ',' || depth > 0); s++) {
		if (*s == '(')
			depth++;
		else if (*s == ')')
			depth--;
	}
	return s;
}

/**
 * Get the width that a sizes attribute gives a picture.
 *
 * \param c      The page
 * \param sizes  The attribute, or NULL
 * \return the width in CSS pixels
 */
static float source_size(html_content *c, dom_string *sizes)
{
	const char *s, *e, *end, *from, *cut;
	css_fixed px;
	int depth;

	if (sizes != NULL) {
		s = dom_string_data(sizes);
		e = s + dom_string_byte_length(sizes);
		for (; s < e; s = end + 1) {
			end = part_end(s, e);
			for (from = end; from > s && ascii_is_space(from[-1]);
					from--)
				;
			cut = from;
			for (depth = 0; from > s && (depth > 0 ||
					ascii_is_space(from[-1]) == false);
					from--) {
				if (from[-1] == ')')
					depth++;
				else if (from[-1] == '(')
					depth--;
			}
			if (css_stylesheet_length(length_sheet(), from,
					cut - from, &c->unit_len_ctx, &px) ==
					false || px < 0)
				continue;
			while (s < from && ascii_is_space(*s))
				s++;
			if (s == from || css_media_matches(s, from - s,
					&c->unit_len_ctx, &c->media))
				return FIXTOFLT(px);
		}
	}
	return FIXTOFLT(c->unit_len_ctx.viewport_width);
}

/**
 * Choose a picture of a srcset attribute.
 *
 * \param c        The page
 * \param srcset   The attribute
 * \param sizes    The sizes attribute, or NULL
 * \param density  Set to the picture pixels for each CSS pixel
 * \return the address, or NULL if there is none
 */
static dom_string *choose(html_content *c, dom_string *srcset,
		dom_string *sizes, float *density)
{
	const char *s = dom_string_data(srcset), *url, *end, *word;
	const char *e = s + dom_string_byte_length(srcset);
	const char *best = NULL;
	size_t length = 0;
	const float screen = FIXTOFLT(c->unit_len_ctx.device_dpi) / 96;
	float width = -1, d;
	dom_string *result = NULL;

	*density = 1;
	while (s < e) {
		while (s < e && (ascii_is_space(*s) || *s == ','))
			s++;
		url = s;
		while (s < e && ascii_is_space(*s) == false)
			s++;
		end = s;
		if (url == end)
			break;
		d = 1;
		if (end[-1] == ',') {
			while (end > url && end[-1] == ',')
				end--;
		} else {
			word = s;
			s = part_end(s, e);
			while (word < s && ascii_is_space(*word))
				word++;
			if (word < s) {
				char *unit;

				d = strtof(word, &unit);
				if (unit < s && *unit == 'w') {
					if (width < 0)
						width = source_size(c, sizes);
					d = width > 0 ? d / width : 1;
				} else if (unit >= s || *unit != 'x') {
					continue;
				}
			}
		}
		if (best == NULL || (*density < screen * 0.95f ? d > *density :
				d >= screen * 0.95f && d < *density)) {
			best = url;
			length = end - url;
			*density = d;
		}
	}
	if (best == NULL || *density <= 0 || dom_string_create(
			(const uint8_t *) best, length, &result) != DOM_NO_ERR)
		return NULL;
	return result;
}

/** Tell if a source element can be used here. */
static bool usable(html_content *c, dom_node *source)
{
	dom_string *media = attribute(source, "media");
	dom_string *type = attribute(source, "type");
	lwc_string *mime;
	bool ok = true;

	if (media != NULL) {
		ok = css_media_matches(dom_string_data(media),
				dom_string_byte_length(media),
				&c->unit_len_ctx, &c->media);
		dom_string_unref(media);
	}
	if (type != NULL) {
		if (ok && dom_string_byte_length(type) > 0 &&
				dom_string_intern(type, &mime) == DOM_NO_ERR) {
			ok = content_factory_type_from_mime_type(mime) ==
					CONTENT_IMAGE;
			lwc_string_unref(mime);
		}
		dom_string_unref(type);
	}
	return ok;
}

/** Choose a picture of the srcset and sizes attributes of an element. */
static dom_string *from_element(html_content *c, dom_node *n, float *density)
{
	dom_string *srcset = attribute(n, "srcset"), *sizes, *url;

	if (srcset == NULL)
		return NULL;
	sizes = attribute(n, "sizes");
	url = choose(c, srcset, sizes, density);
	dom_string_unref(srcset);
	if (sizes != NULL)
		dom_string_unref(sizes);
	return url;
}

/** Address of the data that a script has given a name */
struct image_blob {
	struct image_blob *next;
	dom_string *name;
	dom_string *address;	/**< data address */
};

/* exported function documented in html/image_source.h */
void html_image_name_blob(html_content *c, const char *name, size_t length,
		const char *address, size_t address_length)
{
	struct image_blob *blob = calloc(1, sizeof(*blob));

	if (blob == NULL)
		return;
	blob->next = c->image_blobs;
	c->image_blobs = blob;
	if (dom_string_create((const uint8_t *) name, length, &blob->name) !=
			DOM_NO_ERR)
		blob->name = NULL;
	if (dom_string_create((const uint8_t *) address, address_length,
			&blob->address) != DOM_NO_ERR)
		blob->address = NULL;
}

/* exported function documented in html/image_source.h */
void html_image_free_blobs(html_content *c)
{
	struct image_blob *blob;

	while ((blob = c->image_blobs) != NULL) {
		c->image_blobs = blob->next;
		if (blob->name != NULL)
			dom_string_unref(blob->name);
		if (blob->address != NULL)
			dom_string_unref(blob->address);
		free(blob);
	}
}

/** Replace the name of data of a script by its address. */
static dom_string *find_blob(const html_content *c, dom_string *url)
{
	const struct image_blob *blob;

	if (url == NULL || c->image_blobs == NULL ||
			strncmp(dom_string_data(url), "blob:", 5) != 0)
		return url;
	for (blob = c->image_blobs; blob != NULL; blob = blob->next) {
		if (blob->name != NULL && blob->address != NULL &&
				dom_string_isequal(blob->name, url)) {
			dom_string_unref(url);
			return dom_string_ref(blob->address);
		}
	}
	return url;
}

/* exported function documented in html/image_source.h */
dom_string *html_image_source(html_content *c, dom_node *img, float *density)
{
	dom_node *parent = NULL, *n = NULL, *next;
	dom_string *url = NULL;

	*density = 1;
	if (dom_node_get_parent_node(img, &parent) == DOM_NO_ERR &&
			parent != NULL) {
		if (is_element(parent, "picture") && dom_node_get_first_child(
				parent, &n) != DOM_NO_ERR)
			n = NULL;
		dom_node_unref(parent);
	}
	while (n != NULL && n != img && url == NULL) {
		if (is_element(n, "source") && usable(c, n))
			url = from_element(c, n, density);
		if (dom_node_get_next_sibling(n, &next) != DOM_NO_ERR)
			next = NULL;
		dom_node_unref(n);
		n = next;
	}
	if (n != NULL)
		dom_node_unref(n);
	if (url == NULL)
		url = from_element(c, img, density);
	if (url == NULL)
		url = attribute(img, "src");
	return find_blob(c, url);
}
