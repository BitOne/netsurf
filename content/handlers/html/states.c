/*
 * This file is part of NetSurf, http://www.netsurf-browser.org/
 *
 * NetSurf is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; version 2 of the License.
 */

/**
 * \file
 * States of elements that selectors ask for.
 */

#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <dom/dom.h>
#include <dom/core/script.h>

#include "utils/corestrings.h"
#include "utils/utils.h"
#include "html/events.h"
#include "html/states.h"
#include "html/styles.h"

#define HTML_NS "http://www.w3.org/1999/xhtml"

/** Numbers of the pseudo classes, in the order of their names. */
enum state {
	STATE_ANY_LINK,
	STATE_WEBKIT_ANY_LINK,
	STATE_FOCUS_WITHIN,
	STATE_FOCUS_VISIBLE,
	STATE_PLACEHOLDER_SHOWN,
	STATE_INDETERMINATE,
	STATE_DEFAULT,
	STATE_REQUIRED,
	STATE_OPTIONAL,
	STATE_VALID,
	STATE_INVALID,
	STATE_IN_RANGE,
	STATE_OUT_OF_RANGE,
	STATE_READ_ONLY,
	STATE_READ_WRITE,
	STATE_DEFINED,
	STATE_HEADING,
	STATE_DIR,
	STATE_OPEN,
	STATE_PAUSED,
	STATE_MUTED,
	STATE_HAS_SLOTTED,
	STATE_MODAL,
	STATE_POPOVER_OPEN,
	STATE_NEVER
};

static const char * const state_names[] = {
	"any-link", "-webkit-any-link", "focus-within", "focus-visible",
	"placeholder-shown", "indeterminate", "default", "required",
	"optional", "valid", "invalid", "in-range", "out-of-range",
	"read-only", "read-write", "defined", "heading", "dir", "open",
	"paused", "muted", "has-slotted", "modal", "popover-open",
	"active-view-transition", "autofill", "buffering",
	"fullscreen", "picture-in-picture", "playing", "seeking", "stalled", "state", "target-within",
	"user-invalid", "user-valid", "volume-locked", "-webkit-autofill",
	"-webkit-full-screen"
};

/** Tell if a text is one of the words of a list with spaces around each. */
static bool in_words(const char *words, const char *text, size_t length)
{
	const char *p;

	for (p = words; *p != '\0'; p += strcspn(p, " ")) {
		p++;
		if (length != 0 && (*p | 32) == (*text | 32) &&
				strncasecmp(p, text, length) == 0 &&
				p[length] == ' ')
			return true;
		if (*p == '\0')
			break;
	}
	return false;
}

/** Tell if a node is an HTML element with one of some names. */
static bool is_one_of(dom_node *node, const char *names)
{
	dom_string *name, *ns;

	if (dom_script_type(node) != DOM_ELEMENT_NODE)
		return false;
	name = dom_script_name(node);
	ns = dom_script_namespace(node);
	return name != NULL && (ns == NULL || strcmp(dom_string_data(ns),
			HTML_NS) == 0) && in_words(names,
			dom_string_data(name), dom_string_byte_length(name));
}

/** Get the text of an attribute, or NULL. The element keeps the text. */
static const char *attribute(dom_node *node, const char *name)
{
	dom_string *value = dom_script_attribute((dom_element *)node, name,
			strlen(name));

	return value != NULL ? dom_string_data(value) : NULL;
}

/** Tell if the type of an input is one of some words. */
static bool has_type(dom_node *node, const char *types)
{
	const char *type = attribute(node, "type");

	return type != NULL && in_words(types, type, strlen(type));
}

#define TYPES_WITHOUT_TEXT " hidden range color checkbox radio file submit " \
	"image reset button "
#define TYPES_WITH_RANGE " number range date month week time datetime-local "

/** Tell if an element is a control in which one can type. */
static bool is_text_control(dom_node *node)
{
	return is_one_of(node, " textarea ") || (is_one_of(node, " input ") &&
			has_type(node, TYPES_WITHOUT_TEXT) == false);
}

/** Get the value of a control, which the caller unreferences, or NULL. */
static dom_string *control_value(dom_node *node)
{
	dom_string *value = NULL;

	if (is_one_of(node, " input "))
		dom_html_input_element_get_value(
				(dom_html_input_element *)node, &value);
	else if (is_one_of(node, " textarea "))
		dom_html_text_area_element_get_value(
				(dom_html_text_area_element *)node, &value);
	return value;
}

/** Tell if a control has no value. */
static bool is_blank(dom_node *node)
{
	dom_string *value = control_value(node);
	bool blank = value == NULL || dom_string_byte_length(value) == 0;

	if (value != NULL)
		dom_string_unref(value);
	return blank;
}

/** Get the next node in document order below a root, or NULL. */
static dom_node *next_inside(dom_node *node, dom_node *root)
{
	dom_node *next = dom_script_first(node);

	while (next == NULL && node != NULL && node != root) {
		next = dom_script_next(node);
		if (next == NULL)
			node = dom_script_parent(node);
	}
	return next;
}

/** Get the closest element around a node with one of some names, or NULL. */
static dom_node *around(dom_node *node, const char *names)
{
	do
		node = dom_script_parent(node);
	while (node != NULL && is_one_of(node, names) == false);
	return node;
}

/** Whether a node was in the top layer since the browser started. */
static bool has_top_layer;

/* exported function documented in html/states.h */
void html_set_script_state(dom_node *node, unsigned int state, bool on)
{
	void *data = NULL, *old;
	uintptr_t states;

	dom_node_get_user_data(node, corestring_dom___ns_key_states, &data);
	states = (uintptr_t)data;
	states = on ? states | state : states & ~(uintptr_t)state;
	has_top_layer = has_top_layer || state >= HTML_STATE_ORDER;
	if ((void *)states != data)
		dom_node_set_user_data(node, corestring_dom___ns_key_states,
				(void *)states, NULL, &old);
}

/* exported function documented in html/states.h */
int html_top_place(dom_node *node)
{
	void *data = NULL;

	if (has_top_layer == false || node == NULL)
		return 0;
	dom_node_get_user_data(node, corestring_dom___ns_key_states, &data);
	return (uintptr_t)data / HTML_STATE_ORDER;
}

/* exported function documented in html/states.h */
bool html_has_script_state(dom_node *node, unsigned int state)
{
	void *data = NULL;

	dom_node_get_user_data(node, corestring_dom___ns_key_states, &data);
	return ((uintptr_t)data & state) != 0;
}

/* exported function documented in html/states.h */
bool html_state_asks_around(int state)
{
	return state == STATE_PLACEHOLDER_SHOWN || state == STATE_INDETERMINATE ||
			state == STATE_DEFAULT || state == STATE_DIR ||
			state == STATE_HAS_SLOTTED || (state >= STATE_VALID &&
			state <= STATE_OUT_OF_RANGE);
}

/* exported function documented in html/states.h */
int html_state_find(const char *name, size_t length)
{
	size_t i;

	for (i = 0; i < NOF_ELEMENTS(state_names); i++)
		if (strncasecmp(state_names[i], name, length) == 0 &&
				state_names[i][length] == '\0')
			return i;
	return -1;
}

/* exported function documented in html/states.h */
bool html_node_can_be_disabled(dom_node *node)
{
	return is_one_of(node, " button input select textarea optgroup option "
			"fieldset ");
}

/* exported function documented in html/states.h */
bool html_node_is_disabled(dom_node *node)
{
	dom_node *n = node, *child, *first;

	if (html_node_can_be_disabled(node) == false)
		return false;
	if (attribute(node, "disabled") != NULL)
		return true;
	if (is_one_of(node, " option optgroup ")) {
		n = dom_script_parent(node);
		return n != NULL && is_one_of(n, " optgroup select ") &&
				html_node_is_disabled(n);
	}
	for (child = node; (n = dom_script_parent(child)) != NULL; child = n) {
		if (is_one_of(n, " fieldset ") == false ||
				attribute(n, "disabled") == NULL)
			continue;
		first = dom_script_first(n);
		while (first != NULL && is_one_of(first, " legend ") == false)
			first = dom_script_next(first);
		if (first != child)
			return true;
	}
	return false;
}

/** Compare the value of a control with an attribute that is a limit. */
static int compare_limit(dom_node *node, const char *value, const char *limit)
{
	double a, b;

	if (has_type(node, " number range ") == false)
		return strcmp(value, limit);
	a = strtod(value, NULL);
	b = strtod(limit, NULL);
	return a < b ? -1 : a > b;
}

/** Tell where the value of a control is: 0 in its range, 1 outside of it, and
 * -1 if it has no range. */
static int range_state(dom_node *node)
{
	const char *min = attribute(node, "min"), *max = attribute(node, "max");
	const char *text;
	dom_string *value;
	bool outside;

	if (is_one_of(node, " input ") == false ||
			has_type(node, TYPES_WITH_RANGE) == false ||
			html_node_is_disabled(node) ||
			(has_type(node, " range ") == false &&
			attribute(node, "readonly") != NULL))
		return -1;
	if (min != NULL && *min == '\0')
		min = NULL;
	if (max != NULL && *max == '\0')
		max = NULL;
	if (has_type(node, " range "))
		return 0;
	if (min == NULL && max == NULL)
		return -1;
	value = control_value(node);
	if (value == NULL)
		return 0;
	text = dom_string_data(value);
	outside = *text != '\0' && ((min != NULL &&
			compare_limit(node, text, min) < 0) || (max != NULL &&
			compare_limit(node, text, max) > 0));
	dom_string_unref(value);
	return outside;
}

/** Tell if no radio button of a group is on. */
static bool group_is_off(dom_node *node)
{
	const char *name = attribute(node, "name"), *other;
	dom_node *form = around(node, " form "), *root = node, *n;
	bool on = false;

	dom_html_input_element_get_checked((dom_html_input_element *)node,
			&on);
	if (on || name == NULL || *name == '\0')
		return on == false;
	while (dom_script_parent(root) != NULL)
		root = dom_script_parent(root);
	for (n = form != NULL ? form : root; n != NULL && on == false;
			n = next_inside(n, form != NULL ? form : root)) {
		if (is_one_of(n, " input ") == false ||
				has_type(n, " radio ") == false)
			continue;
		other = attribute(n, "name");
		if (other != NULL && strcmp(name, other) == 0 &&
				around(n, " form ") == form)
			dom_html_input_element_get_checked(
					(dom_html_input_element *)n, &on);
	}
	return on == false;
}

/** Tell if a control has to have a value and has none. */
static bool is_missing(dom_node *node)
{
	bool on = false;
	dom_node *n;

	if (attribute(node, "required") == NULL)
		return false;
	if (is_one_of(node, " select ")) {
		for (n = next_inside(node, node); n != NULL;
				n = next_inside(n, node)) {
			if (is_one_of(n, " option ") == false)
				continue;
			dom_html_option_element_get_selected(
					(dom_html_option_element *)n, &on);
			if (on && (attribute(n, "value") == NULL ?
					dom_script_first(n) != NULL :
					*attribute(n, "value") != '\0'))
				return false;
		}
		return true;
	}
	if (is_one_of(node, " input ") && has_type(node, " radio "))
		return group_is_off(node);
	if (is_one_of(node, " input ") && has_type(node, " checkbox ")) {
		dom_html_input_element_get_checked(
				(dom_html_input_element *)node, &on);
		return on == false;
	}
	return is_blank(node);
}

/** Tell if the text of an address field does not look like an address. */
static bool is_mistyped(dom_node *node)
{
	const char *text, *at;
	dom_string *value;
	bool wrong;

	if (is_one_of(node, " input ") == false ||
			has_type(node, " email url ") == false)
		return false;
	value = control_value(node);
	if (value == NULL)
		return false;
	text = dom_string_data(value);
	at = strchr(text, has_type(node, " email ") ? '@' : ':');
	wrong = *text != '\0' && (at == NULL || at == text || at[1] == '\0' ||
			strchr(text, ' ') != NULL || (*at == '@' &&
			strchr(at + 1, '@') != NULL));
	dom_string_unref(value);
	return wrong;
}

/** Tell if the value of a control is checked: 1 if it is wrong, 0 if it is
 * right and -1 if it is not checked. */
static int value_state(dom_node *node)
{
	if (is_one_of(node, " input select textarea button ") == false ||
			html_node_is_disabled(node) ||
			around(node, " datalist ") != NULL)
		return -1;
	if (is_one_of(node, " input ") && has_type(node,
			" hidden reset button "))
		return -1;
	if (is_one_of(node, " button ") && has_type(node, " reset button "))
		return -1;
	if (attribute(node, "readonly") != NULL &&
			(is_one_of(node, " textarea ") ||
			is_one_of(node, " input ")))
		return -1;
	return html_has_script_state(node, HTML_STATE_CUSTOM_ERROR) ||
			is_missing(node) || is_mistyped(node) ||
			range_state(node) == 1;
}

/** Tell if a form or a control is as ":valid" or ":invalid" ask. */
static bool has_validity(dom_node *node, bool invalid)
{
	dom_node *n;

	if (is_one_of(node, " form fieldset ") == false)
		return value_state(node) == invalid;
	for (n = next_inside(node, node); n != NULL; n = next_inside(n, node))
		if (value_state(n) == 1)
			return invalid;
	return invalid == false;
}

/** Tell if a user can change the text of an element. */
static bool is_editable(dom_node *node)
{
	const char *value;

	if (is_one_of(node, " input textarea "))
		return is_text_control(node) &&
				attribute(node, "readonly") == NULL &&
				html_node_is_disabled(node) == false;
	for (; node != NULL && dom_script_type(node) == DOM_ELEMENT_NODE;
			node = dom_script_parent(node)) {
		value = attribute(node, "contenteditable");
		if (value != NULL && (*value == '\0' || in_words(
				" true plaintext-only ", value,
				strlen(value))))
			return true;
		if (value != NULL && strcasecmp(value, "false") == 0)
			return false;
	}
	return false;
}

/** Tell if an element is the one that is chosen when nothing else is. */
static bool is_default(dom_node *node)
{
	dom_node *form, *n;

	if (is_one_of(node, " option "))
		return attribute(node, "selected") != NULL;
	if (is_one_of(node, " input ") && has_type(node, " checkbox radio "))
		return attribute(node, "checked") != NULL;
	form = around(node, " form ");
	for (n = form; n != NULL; n = next_inside(n, form))
		if ((is_one_of(n, " input ") && has_type(n,
				" submit image ")) || (is_one_of(n,
				" button ") && has_type(n,
				" reset button ") == false))
			return n == node;
	return false;
}

/** Get the direction of the first letter that has one: 1 for left to right,
 * -1 for right to left, 0 if there is none. */
static int text_direction(const char *text, size_t length)
{
	const unsigned char *p = (const unsigned char *)text;
	const unsigned char *end = p + length;
	uint32_t c;
	int more;

	while (p < end) {
		c = *p++;
		more = c >= 0xf0 ? 3 : c >= 0xe0 ? 2 : c >= 0xc0 ? 1 : 0;
		if (more > 0)
			c &= 0x3f >> more;
		for (; more > 0 && p < end; more--)
			c = c << 6 | (*p++ & 0x3f);
		if ((c >= 0x5be && c <= 0x5f4) || c == 0x200f ||
				(c >= 0x608 && c <= 0x64a) ||
				(c >= 0x66d && c <= 0x6ef) ||
				(c >= 0x6fa && c <= 0x8ff) ||
				(c >= 0xfb1d && c <= 0xfdff) ||
				(c >= 0xfe70 && c <= 0xfefe) ||
				(c >= 0x10800 && c <= 0x10fff) ||
				(c >= 0x1e800 && c <= 0x1efff))
			return -1;
		if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
				c == 0xaa || c == 0xb5 || c == 0xba ||
				(c >= 0xc0 && c <= 0x2b8 && c != 0xd7 &&
				c != 0xf7) || (c >= 0x370 && c <= 0x589 &&
				c != 0x37e) || (c >= 0x900 && c <= 0x1fff) ||
				c == 0x200e || (c >= 0x2c00 && c <= 0x2dff) ||
				(c >= 0x3005 && c <= 0xd7ff) ||
				(c >= 0xe000 && c <= 0xfb17) ||
				(c >= 0xff21 && c <= 0xffdc) ||
				(c >= 0x10000 && c <= 0x107ff) ||
				(c >= 0x11000 && c <= 0x1d7ff) ||
				c >= 0x20000)
			return 1;
	}
	return 0;
}

/** Get the direction of the text in an element, like text_direction. */
static int content_direction(dom_node *root)
{
	dom_node *n = next_inside(root, root), *next;
	dom_string *text;
	const char *dir;
	int direction;

	for (; n != NULL; n = next) {
		next = next_inside(n, root);
		if (dom_script_type(n) == DOM_ELEMENT_NODE) {
			dir = attribute(n, "dir");
			if (is_one_of(n, " bdi script style textarea ") ||
					(dir != NULL && in_words(
					" ltr rtl auto ", dir, strlen(dir)))) {
				while (n != root && dom_script_next(n) == NULL)
					n = dom_script_parent(n);
				next = n == root ? NULL : dom_script_next(n);
			}
			continue;
		}
		if (dom_script_type(n) != DOM_TEXT_NODE)
			continue;
		text = NULL;
		dom_characterdata_get_data((dom_characterdata *)n, &text);
		if (text == NULL)
			continue;
		direction = text_direction(dom_string_data(text),
				dom_string_byte_length(text));
		dom_string_unref(text);
		if (direction != 0)
			return direction;
	}
	return 0;
}

/** Tell if the text of an element goes from right to left. */
static bool is_rtl(dom_node *node)
{
	dom_string *value;
	const char *dir;
	int direction;
	bool automatic;

	for (; node != NULL && dom_script_type(node) == DOM_ELEMENT_NODE;
			node = dom_script_shown_parent(node)) {
		dir = attribute(node, "dir");
		if (dir != NULL && strcasecmp(dir, "rtl") == 0)
			return true;
		if (dir != NULL && strcasecmp(dir, "ltr") == 0)
			return false;
		automatic = dir != NULL && strcasecmp(dir, "auto") == 0;
		if (automatic && (is_one_of(node, " textarea ") ||
				(is_one_of(node, " input ") && has_type(node,
				" checkbox radio number date time month week "
				"color range file image datetime-local ") ==
				false))) {
			value = control_value(node);
			direction = value == NULL ? 0 : text_direction(
					dom_string_data(value),
					dom_string_byte_length(value));
			if (value != NULL)
				dom_string_unref(value);
			return direction < 0;
		}
		if (automatic || is_one_of(node, " bdi ")) {
			direction = content_direction(node);
			if (direction != 0 || automatic)
				return direction < 0;
		}
		if (is_one_of(node, " input ") && has_type(node, " tel "))
			return false;
	}
	return false;
}

/** Tell if an element is a heading of one of some levels. */
static bool is_heading(dom_node *node, const char *levels, size_t length)
{
	const char *end = levels + length;
	int level;

	if (is_one_of(node, " h1 h2 h3 h4 h5 h6 ") == false)
		return false;
	if (levels == NULL)
		return true;
	level = dom_string_data(dom_script_name(node))[1] - '0';
	for (; levels < end; levels++) {
		if (strtol(levels, NULL, 10) == level)
			return true;
		levels = memchr(levels, ',', end - levels);
		if (levels == NULL)
			break;
	}
	return false;
}

/* exported function documented in html/states.h */
bool html_node_has_state(dom_node *node, int state, const char *value,
		size_t length, bool for_style)
{
	bool on = false;

	if (for_style && (state == STATE_PLACEHOLDER_SHOWN ||
			state == STATE_DIR || (state >= STATE_VALID &&
			state <= STATE_OUT_OF_RANGE)))
		html_style_asks_value();
	switch (state) {
	case STATE_ANY_LINK:
	case STATE_WEBKIT_ANY_LINK:
		return is_one_of(node, " a area ") &&
				attribute(node, "href") != NULL;
	case STATE_FOCUS_WITHIN:
		return html_node_has_focus_within(node, for_style);
	case STATE_FOCUS_VISIBLE:
		return html_node_is_focus(node, for_style);
	case STATE_PLACEHOLDER_SHOWN:
		return is_text_control(node) && attribute(node,
				"placeholder") != NULL && is_blank(node) &&
				has_type(node, " date month week time "
				"datetime-local ") == false;
	case STATE_INDETERMINATE:
		if (is_one_of(node, " progress "))
			return attribute(node, "value") == NULL;
		if (is_one_of(node, " input ") == false)
			return false;
		if (has_type(node, " radio "))
			return group_is_off(node);
		return has_type(node, " checkbox ") && html_has_script_state(node,
				HTML_STATE_INDETERMINATE);
	case STATE_DEFAULT:
		return is_default(node);
	case STATE_REQUIRED:
	case STATE_OPTIONAL:
		if (is_one_of(node, " input select textarea ") == false)
			return false;
		on = attribute(node, "required") != NULL &&
				(is_one_of(node, " input ") == false ||
				has_type(node, " hidden range color submit "
				"image reset button ") == false);
		return on == (state == STATE_REQUIRED);
	case STATE_VALID:
	case STATE_INVALID:
		return has_validity(node, state == STATE_INVALID);
	case STATE_IN_RANGE:
		return range_state(node) == 0;
	case STATE_OUT_OF_RANGE:
		return range_state(node) == 1;
	case STATE_READ_ONLY:
		return is_editable(node) == false;
	case STATE_READ_WRITE:
		return is_editable(node);
	case STATE_DEFINED:
		return dom_script_name(node) == NULL || strchr(dom_string_data(
				dom_script_name(node)), '-') == NULL ||
				html_has_script_state(node, HTML_STATE_UPGRADED);
	case STATE_HEADING:
		return is_heading(node, value, length);
	case STATE_DIR:
		return value != NULL && strcasecmp(value,
				is_rtl(node) ? "rtl" : "ltr") == 0;
	case STATE_OPEN:
		return is_one_of(node, " details dialog ") &&
				attribute(node, "open") != NULL;
	case STATE_PAUSED:
		return is_one_of(node, " audio video ");
	case STATE_MUTED:
		return is_one_of(node, " audio video ") &&
				attribute(node, "muted") != NULL;
	case STATE_HAS_SLOTTED:
		return is_one_of(node, " slot ") && dom_script_shown_first(
				node) != dom_script_first(node);
	case STATE_MODAL:
		return html_has_script_state(node, HTML_STATE_MODAL);
	case STATE_POPOVER_OPEN:
		return html_has_script_state(node, HTML_STATE_POPOVER);
	}
	return false;
}

/** Tell if a language is in a range of languages, both without a NUL. */
static bool in_range(const char *tag, size_t tag_length, const char *range,
		size_t range_length)
{
	const char *t = tag, *t_end = tag + tag_length;
	const char *r = range, *r_end = range + range_length;
	size_t n, m;
	const char *p;

	if (tag_length == 0 || range_length == 0)
		return tag_length == range_length;
	for (p = t; p < t_end; p += n + 1) {
		for (n = 0; p + n < t_end && p[n] != '-'; n++)
			;
		if (n > 8)
			return false;
	}
	while (r < r_end) {
		for (n = 0; r + n < r_end && r[n] != '-'; n++)
			;
		if (n == 1 && *r == '*') {
			if (r == range)
				for (; t < t_end && *t != '-'; t++)
					;
			r += n + 1;
			t += t < t_end && *t == '-';
			continue;
		}
		for (;;) {
			if (t >= t_end)
				return false;
			for (m = 0; t + m < t_end && t[m] != '-'; m++)
				;
			if (m == n && strncasecmp(t, r, n) == 0)
				break;
			if (m == 1 || r == range)
				return false;
			t += m + 1;
		}
		t += m + 1;
		r += n + 1;
	}
	return true;
}

/* exported function documented in html/states.h */
bool html_node_has_language(dom_node *node, const char *ranges, size_t length)
{
	const char *tag = NULL, *end = ranges + length, *comma;

	for (; node != NULL && dom_script_type(node) == DOM_ELEMENT_NODE &&
			tag == NULL; node = dom_script_shown_parent(node))
		tag = attribute(node, "lang");
	if (tag == NULL)
		tag = "";
	for (;; ranges = comma + 1) {
		comma = memchr(ranges, ',', end - ranges);
		if (in_range(tag, strlen(tag), ranges, (comma != NULL ? comma :
				end) - ranges))
			return true;
		if (comma == NULL)
			return false;
	}
}

/* exported function documented in html/states.h */
bool html_attribute_is_caseless(dom_node *node, const char *name,
		size_t length)
{
	dom_string *ns;

	if (in_words(" accept accept-charset align alink axis bgcolor charset "
			"checked clear codetype color compact declare defer "
			"dir direction disabled enctype face frame hreflang "
			"http-equiv lang language link media method multiple "
			"nohref noresize noshade nowrap readonly rel rev "
			"rules scope scrolling selected shape target text "
			"type valign valuetype vlink ", name, length) == false)
		return false;
	ns = dom_script_namespace(node);
	return ns == NULL || strcmp(dom_string_data(ns), HTML_NS) == 0;
}
