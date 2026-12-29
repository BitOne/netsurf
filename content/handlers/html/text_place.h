/*
 * This file is part of NetSurf, http://www.netsurf-browser.org/
 *
 * NetSurf is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; version 2 of the License.
 */


/**
 * \file
 * Places in the text of a page: from the document to pixels and back.
 *
 * Offsets in a text count UTF-16 units, as scripts do.
 */

#ifndef NETSURF_HTML_TEXT_PLACE_H
#define NETSURF_HTML_TEXT_PLACE_H

#include <stdbool.h>

struct html_content;
struct dom_node;

/**
 * Get where a part of a text is on the page.
 *
 * \param c     the page, laid out
 * \param text  a text node
 * \param from  offset of the start
 * \param to    offset of the end, the same as the start for a caret
 * \param out   updated to the left, top, width and height of each part
 * \param size  number of parts that out has room for
 * \return number of parts
 */
int html_text_rects(struct html_content *c, struct dom_node *text,
		unsigned int from, unsigned int to, int (*out)[4], int size);

/**
 * Find the place in the text of an element that is nearest to a point.
 *
 * \param c     the page, laid out
 * \param root  the element
 * \param x     place on the page
 * \param y     place on the page
 * \param at    updated to the offset
 * \return a text node, or the element of a forced line end, or NULL
 */
struct dom_node *html_text_at(struct html_content *c, struct dom_node *root,
		int x, int y, unsigned int *at);

/**
 * Show the caret at a place, or nowhere.
 *
 * \param c   the page
 * \param n   a text node, or an element for its start, or NULL
 * \param at  offset in the text
 */
void html_caret_set(struct html_content *c, struct dom_node *n,
		unsigned int at);

/** Show the caret again, also the one of a text field, after its place may have
 * changed. */
void html_caret_update(struct html_content *c);

#endif
