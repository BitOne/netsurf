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

#include <stdlib.h>
#include <string.h>
#include <dom/dom.h>

#include <dom/core/script.h>
#include "utils/corestrings.h"
#include "utils/utf8.h"
#include "netsurf/keypress.h"
#include "desktop/textarea.h"
#include "content/content_protected.h"
#include "netsurf/content.h"
#include "javascript/js.h"
#include "html/styles.h"
#include "html/private.h"
#include "html/box.h"
#include "html/box_inspect.h"
#include "html/events.h"
#include "html/form_internal.h"
#include "html/layers.h"
#include "html/rebuild.h"

/** Number of places for nodes with a style that depends on a state. */
#define ASKED_SIZE 16384

/** Modifier keys and button state for the script engine. */
enum {
	HELD_CTRL = 1,
	HELD_SHIFT = 2,
	HELD_ALT = 4,
	HELD_BUTTON = 8
};

static dom_node *hover_node, *focus_node;
static const void *asked[ASKED_SIZE];
static int asked_count;
static bool asked_lost;
static html_content *pressed;

/** Find the place of a node in the list of nodes with state styles. */
static const void **asked_place(const void *node)
{
	unsigned int i = ((uintptr_t)node >> 3) * 2654435761u % ASKED_SIZE;

	while (asked[i] != NULL && asked[i] != node)
		i = (i + 1) % ASKED_SIZE;
	return &asked[i];
}

/** Note that a style depends on the state of a node. */
static void ask(const void *node)
{
	const void **place = asked_place(node);

	if (*place != NULL)
		return;
	if (asked_count >= ASKED_SIZE / 2) {
		memset(asked, 0, sizeof asked);
		asked_count = 0;
		asked_lost = true;
		place = asked_place(node);
	}
	*place = node;
	asked_count++;
}

/** Tell if a node is another node or around it. */
static bool is_around(dom_node *outer, dom_node *inner)
{
	while (inner != NULL && inner != outer)
		inner = dom_script_outer(inner);
	return inner != NULL;
}

/** Tell if a node is in a document. */
bool html_node_is_connected(dom_node *node)
{
	while (dom_script_outer(node) != NULL)
		node = dom_script_outer(node);
	return dom_script_type(node) == DOM_DOCUMENT_NODE;
}

/**
 * Mark the elements that are around one node only, if a style depends on them.
 *
 * \param html   the page
 * \param node   the node that gets or loses the state
 * \param other  the node that has the state after or before it
 */
static void mark_state(html_content *html, dom_node *node, dom_node *other)
{
	dom_node *n;

	for (n = node; n != NULL && ((n == node && node == focus_node) ||
			is_around(n, other) == false); n = dom_script_outer(n)) {
		if (*asked_place(n) == NULL)
			continue;
		html_styles_changed(html, n);
		html_dirty(html);
	}
}

/** Change the node that has a state. */
static void set_state(html_content *html, dom_node **state, dom_node *node)
{
	dom_node *old = *state;

	if (old == node)
		return;
	if (asked_lost) {
		asked_lost = false;
		html_styles_changed(html, NULL);
		html_dirty(html);
	}
	mark_state(html, old, node);
	if (node != NULL)
		dom_node_ref(node);
	*state = node;
	mark_state(html, node, old);
	if (old != NULL)
		dom_node_unref(old);
}

/* exported function documented in html/events.h */
bool html_node_is_hover(struct dom_node *node, bool for_style)
{
	if (for_style)
		ask(node);
	return hover_node != NULL && is_around(node, hover_node);
}

/** Whether an element has the focus of a node in its shadow root. */
static bool delegates(struct dom_node *node, struct dom_node *focus)
{
	struct dom_node *root = dom_script_shadow(node);
	struct dom_node *n = focus;

	if (root == NULL || (dom_script_shadow_kind(root) &
			DOM_SCRIPT_DELEGATES_FOCUS) == 0)
		return false;
	while (n != NULL && n != root)
		n = dom_script_outer(n);
	return n != NULL;
}

/* exported function documented in html/events.h */
bool html_node_is_focus(struct dom_node *node, bool for_style)
{
	if (for_style)
		ask(node);
	return focus_node != NULL && html_node_is_connected(node) &&
			(node == focus_node || delegates(node, focus_node));
}

/* exported function documented in html/events.h */
bool html_node_has_focus_within(struct dom_node *node, bool for_style)
{
	if (for_style)
		ask(node);
	return focus_node != NULL && html_node_is_connected(focus_node) &&
			is_around(node, focus_node);
}

/* exported function documented in html/events.h */
void html_set_focus_node(html_content *html, struct dom_node *node)
{
	set_state(html, &focus_node, node);
}

/** Forget a node if it belongs to a page. */
static void forget(dom_node **state, html_content *html)
{
	dom_document *doc = NULL;

	if (*state == NULL)
		return;
	dom_node_get_owner_document(*state, &doc);
	if (doc == html->document) {
		dom_node_unref(*state);
		*state = NULL;
	}
	if (doc != NULL)
		dom_node_unref((dom_node *)doc);
}

/* exported function documented in html/events.h */
void html_forget_event_nodes(html_content *html)
{
	forget(&hover_node, html);
	forget(&focus_node, html);
	if (pressed == html)
		pressed = NULL;
}

/** Find the innermost element at a point of the page. */
static dom_node *element_at(html_content *html, int x, int y, bool *frame)
{
	dom_node_type type;
	dom_node *found = NULL;
	struct box *box;
	int bx = 0, by = 0;

	*frame = false;
	box = html_layer_at_point(html, x, y, &bx, &by);
	while (box != NULL) {
		if (box->node != NULL && (box->style == NULL ||
				css_computed_visibility(box->style) !=
				CSS_VISIBILITY_HIDDEN) &&
				dom_node_get_node_type(box->node, &type) ==
				DOM_NO_ERR && type == DOM_ELEMENT_NODE) {
			found = box->node;
			*frame = box->iframe != NULL || (box->object != NULL &&
				content_get_type(box->object) == CONTENT_HTML);
		}
		box = box_at_point(&html->unit_len_ctx, box, x, y, &bx, &by);
	}
	return found;
}

/** Tell the engine about an event. */
static bool send(html_content *html, const char *type, dom_node *node,
		const char *key)
{
	int mouse[4] = { html->mouse_x, html->mouse_y, html->mouse_button,
			html->mouse_keys };

	return js_user_event(html->jsthread, type, node, key, mouse);
}

/* exported function documented in html/events.h */
enum html_script_result html_script_mouse(html_content *html,
		browser_mouse_state mouse, int x, int y)
{
	enum html_script_result result = HTML_SCRIPT_NONE;
	bool frame = false, moved;
	dom_node *node = NULL;

	if (html->layout == NULL || html->reflowing)
		return result;
	if ((mouse & BROWSER_MOUSE_LEAVE) == 0)
		node = element_at(html, x, y, &frame);
	if (node != NULL)
		dom_node_ref(node);
	set_state(html, &hover_node, node);

	moved = x != html->mouse_x || y != html->mouse_y;
	html->mouse_x = x;
	html->mouse_y = y;
	html->mouse_button = 0;
	html->mouse_keys = (mouse & BROWSER_MOUSE_MOD_1 ? HELD_SHIFT : 0) |
			(mouse & BROWSER_MOUSE_MOD_2 ? HELD_CTRL : 0) |
			(mouse & BROWSER_MOUSE_MOD_3 ? HELD_ALT : 0) |
			(pressed == html ? HELD_BUTTON : 0);
	if (html->jsthread == NULL || (frame && pressed != html)) {
		if (node != NULL)
			dom_node_unref(node);
		return result;
	}

	if (moved) {
		send(html, "hover", node, NULL);
		if (node != NULL)
			send(html, "mousemove", node, NULL);
	}
	if (pressed == html && (mouse & (BROWSER_MOUSE_PRESS_1 |
			BROWSER_MOUSE_DRAG_1 | BROWSER_MOUSE_DRAG_ON |
			BROWSER_MOUSE_HOLDING_1)) == 0) {
		pressed = NULL;
		html->mouse_keys &= ~HELD_BUTTON;
		if (node != NULL)
			send(html, "mouseup", node, NULL);
	}
	if (node != NULL && (mouse & BROWSER_MOUSE_PRESS_1)) {
		pressed = html;
		html->mouse_keys |= HELD_BUTTON;
		if (send(html, "mousedown", node, NULL))
			result = HTML_SCRIPT_CANCELLED;
	}
	if (node != NULL && (mouse & BROWSER_MOUSE_CLICK_1)) {
		send(html, "click", node, NULL);
		result = HTML_SCRIPT_CLICKED;
		if (mouse & BROWSER_MOUSE_DOUBLE_CLICK)
			send(html, "dblclick", node, NULL);
	}
	if (node != NULL && (mouse & BROWSER_MOUSE_PRESS_2)) {
		html->mouse_button = 2;
		if (send(html, "contextmenu", node, NULL))
			result = HTML_SCRIPT_CANCELLED;
	}
	if (node != NULL)
		dom_node_unref(node);
	return result;
}

/** Get the name that scripts know for a key. */
static const char *key_name(uint32_t key, char text[8], int *held)
{
	static const struct {
		uint32_t key;
		const char *name;
		int held;
	} names[] = {
		{ NS_KEY_SELECT_ALL, "a", HELD_CTRL },
		{ NS_KEY_COPY_SELECTION, "c", HELD_CTRL },
		{ NS_KEY_DELETE_LEFT, "Backspace", 0 },
		{ NS_KEY_TAB, "Tab", 0 },
		{ NS_KEY_NL, "Enter", 0 },
		{ NS_KEY_SHIFT_TAB, "Tab", HELD_SHIFT },
		{ NS_KEY_CR, "Enter", 0 },
		{ NS_KEY_DELETE_LINE, "u", HELD_CTRL },
		{ NS_KEY_PASTE, "v", HELD_CTRL },
		{ NS_KEY_CUT_SELECTION, "x", HELD_CTRL },
		{ NS_KEY_CLEAR_SELECTION, "z", HELD_CTRL },
		{ NS_KEY_ESCAPE, "Escape", 0 },
		{ NS_KEY_LEFT, "ArrowLeft", 0 },
		{ NS_KEY_RIGHT, "ArrowRight", 0 },
		{ NS_KEY_UP, "ArrowUp", 0 },
		{ NS_KEY_DOWN, "ArrowDown", 0 },
		{ NS_KEY_DELETE_RIGHT, "Delete", 0 },
		{ NS_KEY_LINE_START, "Home", 0 },
		{ NS_KEY_LINE_END, "End", 0 },
		{ NS_KEY_TEXT_START, "Home", 0 },
		{ NS_KEY_TEXT_END, "End", 0 },
		{ NS_KEY_WORD_LEFT, "ArrowLeft", HELD_CTRL },
		{ NS_KEY_DELETE_WORD_LEFT, "Backspace", HELD_CTRL },
		{ NS_KEY_WORD_RIGHT, "ArrowRight", HELD_CTRL },
		{ NS_KEY_DELETE_WORD_RIGHT, "Delete", HELD_CTRL },
		{ NS_KEY_PAGE_UP, "PageUp", 0 },
		{ NS_KEY_PAGE_DOWN, "PageDown", 0 },
		{ NS_KEY_UNDO, "z", HELD_CTRL },
		{ NS_KEY_REDO, "y", HELD_CTRL }
	};
	unsigned int i;

	*held = 0;
	for (i = 0; i < sizeof names / sizeof names[0]; i++) {
		if (names[i].key == key) {
			*held = names[i].held;
			return names[i].name;
		}
	}
	text[utf8_from_ucs4(key, text)] = '\0';
	return text;
}

/* exported function documented in html/events.h */
bool html_script_key(html_content *html, uint32_t key)
{
	const char *name;
	char text[8];

	if (html->jsthread == NULL)
		return false;
	name = key_name(key, text, &html->mouse_keys);
	return send(html, "key", NULL, name);
}

/* exported function documented in html/events.h */
void html_script_key_done(html_content *html, uint32_t key)
{
	const char *name;
	char text[8];

	if (html->jsthread == NULL)
		return;
	name = key_name(key, text, &html->mouse_keys);
	send(html, "keyup", NULL, name);
}

/* exported function documented in html/events.h */
void html_script_input(struct form_control *control, bool finished)
{
	html_content *html = control->html;
	dom_node *node;

	if (html == NULL || html->jsthread == NULL || control->node == NULL)
		return;
	node = control->node;
	dom_node_ref(node);
	send(html, finished ? "changed" : "input", node, NULL);
	dom_node_unref(node);
}
