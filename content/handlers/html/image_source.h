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

#ifndef NETSURF_HTML_IMAGE_SOURCE_H
#define NETSURF_HTML_IMAGE_SOURCE_H

struct html_content;
struct dom_node;
struct dom_string;

/**
 * Get the address of the picture of an img element.
 *
 * \param c        The page
 * \param img      The element
 * \param density  Set to the picture pixels for each CSS pixel
 * \return the address, free it with dom_string_unref(), or NULL
 */
struct dom_string *html_image_source(struct html_content *c,
		struct dom_node *img, float *density);

/** Give a picture that a script has made a name, and the data address that
 * stands for it. */
void html_image_name_blob(struct html_content *c, const char *name,
		size_t length, const char *address, size_t address_length);

/** Forget all of these names of a page. */
void html_image_free_blobs(struct html_content *c);

#endif
