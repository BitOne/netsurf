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
 * Changes of letters by text-transform, and the language of a text
 * (interface).
 */

#ifndef NETSURF_HTML_TEXT_TRANSFORM_H_
#define NETSURF_HTML_TEXT_TRANSFORM_H_

#include <stddef.h>
#include <stdint.h>
#include <dom/dom.h>

#include "html/box.h"

/**
 * Change the letters of a text.
 *
 * \param s       the text, it ends with a zero
 * \param how     value of text-transform
 * \param lang    language of the text
 * \param before  character before the text, or a space
 * \return the new text, or NULL on memory exhaustion
 */
char *text_transform(const char *s, uint8_t how, enum text_language lang,
		uint32_t before);

/** Find the language of a node, among those that change how text is shown. */
enum text_language text_find_language(dom_node *n);

#endif
