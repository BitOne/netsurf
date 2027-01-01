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

#ifndef NETSURF_HTML_STATES_H
#define NETSURF_HTML_STATES_H

#include <stdbool.h>
#include <stddef.h>

struct dom_node;

/** States that only the script engine can change. */
enum html_script_state {
	HTML_STATE_INDETERMINATE = 1,	/**< a check box shows no value */
	HTML_STATE_UPGRADED = 2,	/**< a custom element has its class */
	HTML_STATE_CUSTOM_ERROR = 4,	/**< a script says the value is wrong */
	HTML_STATE_POPOVER = 8,		/**< an open popover */
	HTML_STATE_MODAL = 16,		/**< an open modal dialog */
	HTML_STATE_ORDER = 256		/**< times the place in the top layer */
};

/** Set or clear a state. The caller notes the change of the element. */
void html_set_script_state(struct dom_node *node, unsigned int state, bool on);

/** Tell if a state was set by the script engine. */
bool html_has_script_state(struct dom_node *node, unsigned int state);

/** Get the place of a node in the top layer from 1 on, 0 if it is not in it. */
int html_top_place(struct dom_node *node);

/** Whether a state can depend on the children or siblings of an element. */
bool html_state_asks_around(int state);

/** Get the number of a pseudo class by its name, or -1. */
int html_state_find(const char *name, size_t length);

/**
 * Tell if an element is in the state of a pseudo class.
 *
 * \param state     Number from html_state_find
 * \param value     Argument of the pseudo class, or NULL
 * \param length    Length of the argument
 * \param for_style The answer is for a style that is kept
 */
bool html_node_has_state(struct dom_node *node, int state, const char *value,
		size_t length, bool for_style);

/** Tell if the language of an element is in a list with commas. */
bool html_node_has_language(struct dom_node *node, const char *ranges,
		size_t length);

/** Tell if a control cannot be used, by itself or by what is around it. */
bool html_node_is_disabled(struct dom_node *node);

/** Tell if an element is a control that can be disabled. */
bool html_node_can_be_disabled(struct dom_node *node);

/** Tell if HTML compares the values of an attribute without case. */
bool html_attribute_is_caseless(struct dom_node *node, const char *name,
		size_t length);

#endif
