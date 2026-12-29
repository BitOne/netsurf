/*
 * This file is part of NetSurf, http://www.netsurf-browser.org/
 *
 * NetSurf is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; version 2 of the License.
 */

/**
 * \file
 * CSS selectors for scripts.
 */

#ifndef NETSURF_JAVASCRIPT_SELECTORS_H
#define NETSURF_JAVASCRIPT_SELECTORS_H

#include <string>

#include "host.h"

struct selector_list;

/** Get the compiled form of a selector, NULL if it is not valid. */
const selector_list *selector_compile(const std::string &text);

/** Write a selector in the usual form, false if it is not valid. A strict
 * check does not accept what ":is()" leaves out. */
bool selector_write(const std::string &text, bool strict, std::string &out);

/** Tell if the case of classes and ids is ignored in the document of a node. */
bool selector_quirks(host_node *n);

/** Whether some element can match, as far as the names that were used tell. */
bool selector_possible(const selector_list *list);

/** Tell if an element matches. The scope is used for ":scope", and quirks is
 * what selector_quirks gives for it. */
bool selector_match(const selector_list *list, host_node *element,
		host_node *scope, bool quirks);

/** Get the next node in document order below a root, or NULL. */
host_node *next_in_tree(host_node *n, host_node *root);

#endif
