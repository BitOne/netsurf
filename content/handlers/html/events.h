/*
 * This file is part of NetSurf, http://www.netsurf-browser.org/
 *
 * NetSurf is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; version 2 of the License.
 */

/**
 * \file
 * Mouse and keyboard events for scripts, and the :hover and :focus states.
 */

#ifndef NETSURF_HTML_EVENTS_H
#define NETSURF_HTML_EVENTS_H

#include <stdbool.h>
#include <stdint.h>

#include "netsurf/mouse.h"

struct html_content;
struct dom_node;
struct form_control;

/** What scripts did with a mouse action. */
enum html_script_result {
	HTML_SCRIPT_NONE, /**< nothing, go on */
	HTML_SCRIPT_CANCELLED, /**< a script cancelled the action */
	HTML_SCRIPT_CLICKED /**< the engine did the action of the click */
};

/** Tell scripts about a mouse action before the browser handles it. */
enum html_script_result html_script_mouse(struct html_content *html,
		browser_mouse_state mouse, int x, int y);

/** Tell scripts about a key press. Returns true when nothing is left to do. */
bool html_script_key(struct html_content *html, uint32_t key);

/** Tell scripts that a key press was handled. */
void html_script_key_done(struct html_content *html, uint32_t key);

/** Tell scripts that the user changed a control. */
void html_script_input(struct form_control *control, bool finished);

/** Note the element that has the focus, or NULL. */
void html_set_focus_node(struct html_content *html, struct dom_node *node);

/** Forget the nodes of a page that goes away. */
void html_forget_event_nodes(struct html_content *html);

/** Tell if an element or something inside it has the mouse pointer. A style
 * depends on it when for_style is set. */
bool html_node_is_hover(struct dom_node *node, bool for_style);

/** Tell if a node is in a document. */
bool html_node_is_connected(struct dom_node *node);

/** Tell if an element has the focus. */
bool html_node_is_focus(struct dom_node *node, bool for_style);

/** Tell if an element or something in it has the focus. */
bool html_node_has_focus_within(struct dom_node *node, bool for_style);

#endif
