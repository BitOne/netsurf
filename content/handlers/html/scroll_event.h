/*
 * This file is part of NetSurf, http://www.netsurf-browser.org/
 *
 * NetSurf is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; version 2 of the License.
 */


/**
 * \file
 * Events for the scripts of a page when something was scrolled.
 */

#ifndef NETSURF_HTML_SCROLL_EVENT_H
#define NETSURF_HTML_SCROLL_EVENT_H

struct html_content;
struct dom_node;

/** Check, when a page is painted, if its window was scrolled. */
void html_scroll_look(struct html_content *c);

/** Note that the user scrolled the content of an element. */
void html_scroll_note(struct html_content *c, struct dom_node *n);

/** Forget the events that were not sent. */
void html_scroll_free(struct html_content *c);

#endif
