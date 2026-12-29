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
 * Documents parsed as XML, and SVG elements.
 */

#ifndef NETSURF_HTML_XML_H
#define NETSURF_HTML_XML_H

#include <stdbool.h>
#include <stdio.h>
#include <libcss/libcss.h>
#include <dom/dom.h>
#include <dom/bindings/hubbub/errors.h>

struct html_content;
struct box;

/** Tell if a type of file is parsed as XML. */
bool html_is_xml_type(lwc_string *type);

/**
 * Parse an XML document that has arrived and run its scripts.
 *
 * It is called again when a script it waits for has run.
 */
dom_hubbub_error html_xml_complete(struct html_content *c);

/** Tell if a node is an svg element. */
bool html_is_svg(dom_node *n);

/** Show an svg element as an image. */
bool html_box_svg(dom_node *n, struct html_content *c, struct box *box,
		bool *convert_children);

/**
 * Build the boxes of svg elements again if elements they refer to, which are
 * not in them, changed. Call it before boxes are built again.
 */
void html_svg_refresh(struct html_content *c);

/**
 * Write an element of the page and those it refers to as a drawing.
 *
 * The end tag of the drawing is not written.
 *
 * \param c       document
 * \param id      name of the element
 * \param length  gets the length of the text
 * \return text for the caller to free, or NULL if there is no such element
 */
char *html_svg_write_named(struct html_content *c, const char *id,
		size_t *length);

/** Write the computed values of the properties of SVG that are set. */
void html_svg_dump(FILE *f, dom_node *n, const css_computed_style *style);

/** Free what is known about references of svg elements. */
void html_svg_forget(struct html_content *c);

#endif
