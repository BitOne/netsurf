/*
 * This file is part of NetSurf, http://www.netsurf-browser.org/
 *
 * NetSurf is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; version 2 of the License.
 */

/**
 * \file
 * Texts that depend on the place in the document: counters, quote marks,
 * markers of lists and first letters.
 */

#ifndef NETSURF_HTML_GENERATED_H
#define NETSURF_HTML_GENERATED_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

struct box;
struct html_content;
struct css_computed_style;

/** Special values of box_generated.item */
enum {
	GENERATED_LIST_STYLE = -1, /**< the marker that list-style-type gives */
	GENERATED_ALL = -2 /**< all texts of the content property */
};

/** A text of an element that is filled when the whole box tree is there. */
struct box_generated {
	struct box_generated *next; /**< next text of the element, or NULL */
	struct box *box; /**< box for the text, or NULL to show nothing */
	char *text; /**< text that was given to the box, or NULL */
	size_t length; /**< length of the text */
	int item; /**< number of the item of the content property */
	uint8_t pseudo; /**< which pseudo element has the text */
};

/**
 * Note that a text has to be filled.
 *
 * \param c       The document
 * \param owner   Box of the element
 * \param box     Box for the text, or NULL
 * \param pseudo  The pseudo element, from css_pseudo_element
 * \param item    Number of the item of the content property, or one of the
 *                special values
 * \return false if there is no memory
 */
bool html_generated_add(struct html_content *c, struct box *owner,
		struct box *box, int pseudo, int item);

/**
 * Fill the texts of the whole box tree.
 *
 * \param c     The document
 * \param root  Box of the root element
 * \return false if there is no memory
 */
bool html_generated_fill(struct html_content *c, struct box *root);

/** Give the first letter of a block its own boxes if it has a style. */
void html_first_letter(struct html_content *c, struct box *box);

/**
 * Put a first letter back in its text.
 *
 * \param box  First box of the letter
 * \return the box of the text, now at the place of the letter
 */
struct box *html_first_letter_join(struct box *box);

/** Tell if a node is an element of HTML. */
bool html_node_is_html(struct dom_node *node);

#endif
