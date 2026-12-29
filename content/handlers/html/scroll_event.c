/*
 * This file is part of NetSurf, http://www.netsurf-browser.org/
 *
 * NetSurf is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; version 2 of the License.
 */


/**
 * \file
 * Implementation of the events for scrolling.
 *
 * The events are sent when the browser is back in its main loop. All the
 * scrolling up to then gives one event for each thing that moved.
 */

#include <stdbool.h>
#include <stdlib.h>

#include "utils/utils.h"
#include "utils/errors.h"
#include "netsurf/content.h"
#include "netsurf/misc.h"
#include "netsurf/browser_window.h"
#include "netsurf/types.h"
#include "desktop/browser_private.h"
#include "desktop/gui_internal.h"
#include "javascript/js.h"
#include "html/private.h"
#include "html/scroll_event.h"

/** Time without movement, in milliseconds, after which scrolling ended. */
#define QUIET 150

/** An element that was scrolled. */
struct html_scrolled {
	struct html_scrolled *next;
	dom_node *node;	/**< the element, or NULL for the window */
	bool told;	/**< the event for the last movement was sent */
};

/** Send an event to an element, or to the document for NULL. */
static void send_event(html_content *c, const char *type, dom_node *n)
{
	if (c->jsthread != NULL && c->aborted == false)
		js_fire_event(c->jsthread, type, c->document, n);
}

/** Send the events for what stopped to move. */
static void tell_end(void *pw)
{
	html_content *c = pw;
	struct html_scrolled *s;

	while ((s = c->scrolled) != NULL) {
		c->scrolled = s->next;
		send_event(c, "scrollend", s->node);
		if (s->node != NULL)
			dom_node_unref(s->node);
		free(s);
	}
}

/** Send the events for what moved. */
static void tell(void *pw)
{
	html_content *c = pw;
	struct html_scrolled *s;

	for (s = c->scrolled; s != NULL; s = s->next) {
		if (s->told == false) {
			s->told = true;
			send_event(c, "scroll", s->node);
		}
	}
	guit->misc->schedule(QUIET, tell_end, c);
}

/* exported function documented in html/scroll_event.h */
void html_scroll_note(html_content *c, dom_node *n)
{
	struct html_scrolled *s;

	if (c->jsthread == NULL)
		return;
	for (s = c->scrolled; s != NULL && s->node != n; s = s->next)
		;
	if (s == NULL) {
		s = calloc(1, sizeof(*s));
		if (s == NULL)
			return;
		s->node = n == NULL ? NULL : dom_node_ref(n);
		s->next = c->scrolled;
		c->scrolled = s;
	}
	s->told = false;
	guit->misc->schedule(-1, tell_end, c);
	guit->misc->schedule(0, tell, c);
}

/* exported function documented in html/scroll_event.h */
void html_scroll_look(html_content *c)
{
	int x, y;

	if (c->jsthread == NULL || c->bw == NULL)
		return;
	browser_window_scroll_position(c->bw, &x, &y);
	if (x == c->scrolled_x && y == c->scrolled_y)
		return;
	c->scrolled_x = x;
	c->scrolled_y = y;
	html_scroll_note(c, NULL);
}

/* exported function documented in html/scroll_event.h */
void html_scroll_free(html_content *c)
{
	struct html_scrolled *s;

	guit->misc->schedule(-1, tell, c);
	guit->misc->schedule(-1, tell_end, c);
	while ((s = c->scrolled) != NULL) {
		c->scrolled = s->next;
		if (s->node != NULL)
			dom_node_unref(s->node);
		free(s);
	}
}
