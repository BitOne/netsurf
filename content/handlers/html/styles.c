/*
 * This file is part of NetSurf, http://www.netsurf-browser.org/
 *
 * NetSurf is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; version 2 of the License.
 */

/**
 * \file
 * Memory of the styles of elements between two builds of the box tree.
 *
 * The style of an element depends on its attributes, on its ancestors and on
 * the siblings of all these. So a change of an element can only change the
 * styles inside its parent. Changes and styles carry the value of a counter,
 * which tells if a style is newer than all changes around it.
 *
 * An element is marked when the styles of its children depend on siblings, or
 * when its own style depends on its children. Without such a mark a change
 * stays inside the element that changed.
 *
 * With ":has()" the style of an element also depends on what is in it and after
 * it. The element keeps the answers, which are asked again after a change there.
 * Another answer counts as a change of the element. Where this is not possible
 * the parent of such an element is marked, and a change anywhere in it counts as
 * a change of the whole content of the parent.
 */

#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <dom/dom.h>
#include <dom/core/script.h>

#include "utils/corestrings.h"
#include "css/select.h"
#include "css/utils.h"
#include "html/private.h"
#include "html/box.h"
#include "html/box_construct.h"
#include "html/rebuild.h"
#include "html/styles.h"

/** The answer to a ":has()" for an element. */
struct answer {
	struct answer *next;
	const void *ctx; /**< selection context, only to compare */
	const void *list; /**< argument of the selector */
	uint32_t made; /**< when it was asked last */
	bool match; /**< the answer */
};

/** What is known about the styles of an element. */
struct known {
	css_select_results *styles; /**< the styles, or NULL */
	uint32_t made; /**< when the styles were made */
	uint32_t serial; /**< changes when the styles get another value */
	uint32_t parent_serial; /**< serial of the parent for these styles */
	uint32_t inside; /**< last change of the element and its content */
	uint32_t own; /**< last change of the element alone */
	bool below; /**< elements inside are marked and were not visited */
	uint32_t around; /**< last change of the element or an ancestor */
	uint32_t shown; /**< when the element was last hidden before now */
	uint32_t swept[2]; /**< when those before and after were marked */
	bool has; /**< styles of children depend on what is inside */
	bool sized; /**< styles inside depend on the size */
	bool before; /**< styles of children depend on earlier siblings */
	bool after; /**< styles of children depend on later siblings */
	bool ends[2]; /**< they depend on being the first or the last child */
	bool content; /**< the style depends on the children */
	bool beside; /**< answers of children depend on what is after them */
	dom_node *node; /**< the element, if it waits */
	struct known *waiting; /**< next element that has to ask again */
	struct answer *answers; /**< answers for the element */
	css_fixed width; /**< width of the content in the last layout */
	css_fixed height; /**< height of the content in the last layout */
};

static uint32_t counter, last_made;
static dom_node *asked_parent;
static unsigned int asked;
static struct known *waiting;
static bool uses_deep_has, uses_has, uses_attribute, uses_value, uses_sizes;
static bool uses_containers;
static bool sized_anew, asks_font;

/** Most styles with measured lengths that are remembered */
#define MAX_MEASURED 128

/** The styles that have lengths measured with a font. */
static struct {
	html_content *c;
	css_computed_style *style;
} measured[MAX_MEASURED];
static unsigned int measured_count;

/** Take an element from the list of those that have to ask again. */
static void stop_waiting(struct known *k)
{
	struct known **link = &waiting;

	if (k->node == NULL)
		return;
	while (*link != k)
		link = &(*link)->waiting;
	*link = k->waiting;
	k->node = NULL;
}

/** Remove an answer from its list. */
static void drop_answer(struct answer **link)
{
	struct answer *a = *link;

	*link = a->next;
	free(a);
}

/** Free what is known with its node. Copies of a node start with nothing. */
static void forget(dom_node_operation operation, dom_string *key, void *data,
		struct dom_node *src, struct dom_node *dst)
{
	struct known *k = data;

	if (operation != DOM_NODE_DELETED || k == NULL)
		return;
	asked_parent = NULL;
	stop_waiting(k);
	while (k->answers != NULL)
		drop_answer(&k->answers);
	if (k->styles != NULL)
		css_select_results_destroy(k->styles);
	free(k);
}

/** Get what is known about a node, or NULL. */
static struct known *get_known(dom_node *node)
{
	void *data = NULL;

	if (dom_node_get_user_data(node, corestring_dom___ns_key_styles,
			&data) != DOM_NO_ERR)
		return NULL;
	return data;
}

/** Get what is known about a node and make the record if needed. */
static struct known *need_known(dom_node *node)
{
	struct known *k = get_known(node);
	void *old;

	if (k != NULL)
		return k;
	k = calloc(1, sizeof(*k));
	if (k != NULL && dom_node_set_user_data(node,
			corestring_dom___ns_key_styles, k, forget, &old) !=
			DOM_NO_ERR) {
		free(k);
		k = NULL;
	}
	return k;
}

/** Get the record of the parent element. Returns false if its style is not the
 * one that was given. */
static bool get_parent(dom_node *node, const css_computed_style *style,
		struct known **parent)
{
	dom_node *p = NULL;

	*parent = NULL;
	if (style == NULL)
		return true;
	p = dom_script_shown_parent(node);
	if (p == NULL)
		return false;
	*parent = get_known(p);
	return *parent != NULL && (*parent)->styles != NULL &&
			(*parent)->styles->styles[CSS_PSEUDO_ELEMENT_NONE] ==
			style;
}

/* exported function documented in html/styles.h */
css_select_results *html_known_styles(html_content *c, dom_node *node,
		const css_computed_style *parent_style)
{
	struct known *k = need_known(node), *parent;

	if (k == NULL || get_parent(node, parent_style, &parent) == false)
		return NULL;
	k->around = k->inside;
	if (parent != NULL && parent->around > k->around)
		k->around = parent->around;
	if (k->styles == NULL || k->made <= c->styles_changed ||
			k->made <= k->around || k->made <= k->own ||
			k->parent_serial != (parent != NULL ?
			parent->serial : 0))
		return NULL;
	return css_select_results_copy(k->styles);
}

/* exported function documented in html/styles.h */
bool html_styles_wait_below(dom_node *node, bool visited)
{
	struct known *k = get_known(node);
	bool below = k != NULL && k->below;

	if (visited && k != NULL)
		k->below = false;
	return below;
}

/** Whether styles let an element be seen. */
static bool is_shown(const css_select_results *styles)
{
	return styles != NULL && css_computed_display_static(
			styles->styles[CSS_PSEUDO_ELEMENT_NONE]) !=
			CSS_DISPLAY_NONE;
}

/** Whether \@container rules can ask for the size of an element. */
static bool is_container(const css_select_results *styles)
{
	return styles != NULL && css_computed_container_type(
			styles->styles[CSS_PSEUDO_ELEMENT_NONE]) != NULL;
}

/** Whether an element is another container for \@container rules than before. */
static bool is_renamed(const css_select_results *old,
		const css_select_results *styles)
{
	return old != NULL && css_computed_container_name(
			old->styles[CSS_PSEUDO_ELEMENT_NONE]) !=
			css_computed_container_name(
			styles->styles[CSS_PSEUDO_ELEMENT_NONE]);
}

/** Remember when an element was hidden, before it gets new styles. */
static void note_shown(struct known *k, const struct known *parent,
		const css_select_results *styles)
{
	if (is_shown(k->styles) == false || is_shown(styles) == false)
		k->shown = ++counter;
	if (parent != NULL && parent->shown > k->shown)
		k->shown = parent->shown;
}

/* exported function documented in html/styles.h */
css_select_results *html_last_styles(dom_node *node)
{
	struct known *k = get_known(node), *parent = NULL;
	dom_node *p = dom_script_shown_parent(node);

	if (p != NULL)
		parent = get_known(p);
	if (k == NULL || is_shown(k->styles) == false || (parent != NULL &&
			k->made < parent->shown))
		return NULL;
	return k->styles;
}

/* exported function documented in html/styles.h */
void html_replace_styles(dom_node *node, css_select_results *styles)
{
	struct known *k = get_known(node);

	if (k == NULL || k->styles == NULL)
		return;
	css_select_results_destroy(k->styles);
	k->styles = css_select_results_copy(styles);
}

/* exported function documented in html/styles.h */
const css_computed_style *html_shown_style(html_content *c, dom_node *node,
		uint32_t *serial)
{
	const css_computed_style *style = NULL;
	struct known *k;

	if (dom_script_type(node) == DOM_ELEMENT_NODE) {
		k = get_known(node);
		if (k == NULL || is_shown(k->styles) == false)
			return NULL;
		style = k->styles->styles[CSS_PSEUDO_ELEMENT_NONE];
		if (serial != NULL)
			*serial = k->serial;
	}
	for (; node != NULL; node = dom_script_shown_parent(node)) {
		if (node == (dom_node *)c->document)
			return style;
		if (dom_script_type(node) != DOM_ELEMENT_NODE)
			return NULL;
		k = get_known(node);
		if (k == NULL || is_shown(k->styles) == false)
			return NULL;
	}
	return NULL;
}

/** Tell if units like "rem" have the same size with other styles of the root
 * element. */
static bool is_same_font(const css_select_results *old,
		const css_select_results *now)
{
	const css_computed_style *a, *b;
	css_fixed size[2] = { 0, 0 }, height[2] = { 0, 0 };
	css_unit size_unit[2] = { CSS_UNIT_PX, CSS_UNIT_PX };
	css_unit height_unit[2] = { CSS_UNIT_PX, CSS_UNIT_PX };
	lwc_string **family[2] = { NULL, NULL };
	unsigned int i;

	if (old == NULL)
		return false;
	a = old->styles[CSS_PSEUDO_ELEMENT_NONE];
	b = now->styles[CSS_PSEUDO_ELEMENT_NONE];
	if (css_computed_font_size(a, &size[0], &size_unit[0]) !=
			css_computed_font_size(b, &size[1], &size_unit[1]) ||
			size[0] != size[1] || size_unit[0] != size_unit[1] ||
			css_computed_line_height(a, &height[0],
			&height_unit[0]) != css_computed_line_height(b,
			&height[1], &height_unit[1]) ||
			height[0] != height[1] ||
			height_unit[0] != height_unit[1] ||
			css_computed_font_weight(a) !=
			css_computed_font_weight(b) ||
			css_computed_font_style(a) !=
			css_computed_font_style(b) ||
			css_computed_font_family(a, &family[0]) !=
			css_computed_font_family(b, &family[1]))
		return false;
	if (family[0] == NULL || family[1] == NULL)
		return family[0] == family[1];
	for (i = 0; family[0][i] != NULL && family[0][i] == family[1][i]; i++)
		;
	return family[0][i] == family[1][i];
}

/* exported function documented in html/styles.h */
void html_remember_styles(html_content *c, dom_node *node,
		const css_computed_style *parent_style,
		css_select_results *styles)
{
	struct known *k = get_known(node), *parent;
	css_select_results *old;
	bool same;

	if (k == NULL)
		return;
	if (get_parent(node, parent_style, &parent) == false) {
		if (k->styles != NULL)
			css_select_results_destroy(k->styles);
		k->styles = NULL;
		dom_script_change(node);
		return;
	}
	note_shown(k, parent, styles);
	same = k->styles != NULL && memcmp(k->styles->styles, styles->styles,
			sizeof(styles->styles)) == 0;
	if (same == false) {
		if ((uses_sizes && (is_container(k->styles) ||
				is_container(styles))) || (uses_containers &&
				is_renamed(k->styles, styles)))
			k->inside = k->around = ++counter;
		old = k->styles;
		k->styles = css_select_results_copy(styles);
		k->serial = ++counter;
		dom_script_change(node);
		if (parent_style == NULL) {
			if (is_same_font(old, k->styles) == false)
				c->styles_changed = ++counter;
			c->drop_boxes = true;
		}
		if (old != NULL)
			css_select_results_destroy(old);
	}
	k->parent_serial = parent != NULL ? parent->serial : 0;
	k->made = last_made = ++counter;
}

/** Get the node around a node. The element of a shadow root stands for it. */
static dom_node *get_around(dom_node *node)
{
	dom_node *outer = dom_script_outer(node);

	if (outer != NULL && dom_script_host(outer) != NULL)
		outer = dom_script_host(outer);
	return outer;
}

/** Get the outermost marked node around a node, or the node itself. */
static dom_node *marked_around(dom_node *node)
{
	dom_node *found = node;
	struct known *k;

	if (uses_deep_has == false)
		return node;
	while ((node = get_around(node)) != NULL) {
		k = get_known(node);
		if (k != NULL && k->has)
			found = node;
	}
	return found;
}

/** Number of elements from which it pays to look for those that change. */
#define MANY_ELEMENTS 40

/** Number of times to do this before the styles are made again. */
#define MAX_WALKS 8

/** The same for ids, which scripts often set for a moment only */
#define MAX_ID_WALKS 64

/** Number of these looks since the last style was made */
static unsigned int walks;

/** Number of attributes that can tell which elements change. */
#define MAX_ATTRIBUTES 8

/** Number of classes that an element can get at once. */
#define MAX_NAMES 16

/** Names of elements that change. */
struct wanted {
	const css_select_targets *targets;
	css_select_relation relation; /**< what changes at the elements */
	bool classes, ids, elements; /**< kinds of names there are */
	const char *attributes[MAX_ATTRIBUTES];
	unsigned int attribute_count;
};

/** Elements to mark and what to tell all others. */
struct marking {
	struct wanted own; /**< elements that change themselves */
	struct wanted children; /**< elements with children that change */
	struct wanted inside; /**< elements in which all changes */
	bool animated; /**< all elements with animations change */
	bool first; /**< the children of the first element change */
	lwc_string *names[MAX_NAMES]; /**< new classes around the elements */
	unsigned int name_count;
};

/** Take the name of an attribute that tells which elements change. */
static void take_attribute(void *pw, const char *name)
{
	struct wanted *w = pw;

	if (w->attribute_count < MAX_ATTRIBUTES)
		w->attributes[w->attribute_count] = name;
	w->attribute_count++;
}

/** Find what names there are. Returns false if there are too many. */
static bool get_wanted(struct wanted *w, const css_select_targets *targets,
		css_select_relation relation)
{
	w->targets = targets;
	w->relation = relation;
	w->classes = css_select_targets_ask(targets, CSS_TARGET_CLASS,
			relation);
	w->ids = css_select_targets_ask(targets, CSS_TARGET_ID, relation);
	w->elements = css_select_targets_ask(targets, CSS_TARGET_ELEMENT,
			relation);
	w->attribute_count = 0;
	css_select_targets_attributes(targets, relation, take_attribute, w);
	return w->attribute_count <= MAX_ATTRIBUTES;
}

/** Prepare to mark elements. Returns false if this is not possible. */
static bool prepare_marking(struct marking *m,
		const css_select_targets *targets)
{
	m->animated = css_select_targets_have_keyframes(targets);
	return css_select_targets_are_known(targets) &&
			get_wanted(&m->own, targets, CSS_TARGET_ITSELF) &&
			get_wanted(&m->children, targets,
			CSS_TARGET_CHILDREN) &&
			get_wanted(&m->inside, targets, CSS_TARGET_INSIDE);
}

/** Get a text as a name for libcss, or NULL. It has to be released. */
static lwc_string *get_name(dom_string *text)
{
	lwc_string *name = NULL;

	if (text == NULL || dom_string_intern(text, &name) != DOM_NO_ERR)
		return NULL;
	return name;
}

/** Tell if a text is one of the wanted names. */
static bool has_name(const struct wanted *w, css_select_target kind,
		dom_string *text, const void *data)
{
	lwc_string *name;
	bool found;

	if (text == NULL)
		return false;
	name = get_name(text);
	if (name == NULL)
		return true;
	found = css_select_targets_have(w->targets, kind, w->relation, name,
			data);
	lwc_string_unref(name);
	return found;
}

/** Tell if an element has one of the wanted names. The data of libcss for the
 * element can be NULL. */
static bool is_wanted(const struct wanted *w, dom_node *node, const void *data)
{
	lwc_string **classes = NULL;
	uint32_t i, count = 0;
	bool found = false;

	if (w->classes && dom_element_get_classes((dom_element *)node,
			&classes, &count) == DOM_NO_ERR) {
		for (i = 0; i < count; i++) {
			found = found || css_select_targets_have(w->targets,
					CSS_TARGET_CLASS, w->relation,
					classes[i], data);
			lwc_string_unref(classes[i]);
		}
	}
	if (found == false && w->elements)
		found = has_name(w, CSS_TARGET_ELEMENT, dom_script_name(node),
				data);
	if (found == false && w->ids)
		found = has_name(w, CSS_TARGET_ID, dom_script_attribute(
				(dom_element *)node, "id", 2), data);
	for (i = 0; found == false && i < w->attribute_count; i++)
		found = dom_script_attribute((dom_element *)node,
				w->attributes[i], strlen(w->attributes[i])) !=
				NULL;
	return found;
}

/** Tell if the styles of an element have animations. */
static bool is_animated(const struct known *k)
{
	unsigned int i;

	for (i = 0; k->styles != NULL && i < CSS_PSEUDO_ELEMENT_COUNT; i++)
		if (k->styles->styles[i] != NULL &&
				css_computed_animation(k->styles->styles[i],
				"animation-name") != NULL)
			return true;
	return false;
}

/** Mark the elements that change below a node. Returns true if there are any. */
static bool mark_targets(struct marking *m, dom_node *parent)
{
	bool all = m->first || (dom_script_type(parent) == DOM_ELEMENT_NODE &&
			is_wanted(&m->children, parent, NULL));
	bool found = false;
	struct known *k;
	dom_node *node;
	void *data;
	unsigned int i;

	m->first = false;
	for (node = dom_script_first(parent); node != NULL;
			node = dom_script_next(node)) {
		if (dom_script_type(node) != DOM_ELEMENT_NODE)
			continue;
		data = NULL;
		dom_node_get_user_data(node,
				corestring_dom___ns_key_libcss_node_data,
				&data);
		for (i = 0; data != NULL && i < m->name_count; i++)
			css_select_node_data_add_name(data, m->names[i]);
		k = get_known(node);
		if (k != NULL && is_wanted(&m->inside, node, data)) {
			k->inside = ++counter;
			found = true;
			continue;
		}
		if (k != NULL && (all || is_wanted(&m->own, node, data) ||
				(m->animated && is_animated(k)))) {
			if (k->made > k->own)
				k->own = ++counter;
			found = true;
		}
		found |= mark_targets(m, node);
	}
	k = found && dom_script_type(parent) == DOM_ELEMENT_NODE ?
			get_known(parent) : NULL;
	if (k != NULL)
		k->below = true;
	return found;
}

/** Tell if all that is in an element changes. */
static bool is_all_wanted(const struct marking *m, dom_node *node)
{
	for (; node != NULL; node = dom_script_outer(node))
		if (dom_script_type(node) == DOM_ELEMENT_NODE &&
				is_wanted(&m->inside, node, NULL))
			return true;
	return false;
}

/** Tell if selectors can tell which elements a change is for. */
static bool can_look_inside(const html_content *c)
{
	return c->select_ctx != NULL && c->sheets_dirty == false &&
			dom_script_has_shadows() == false &&
			uses_deep_has == false;
}

/** Count the elements below a node, up to a limit. */
static unsigned int count_inside(dom_node *parent, unsigned int limit)
{
	unsigned int count = 0;
	dom_node *node;

	for (node = dom_script_first(parent); node != NULL && count < limit;
			node = dom_script_next(node))
		if (dom_script_type(node) == DOM_ELEMENT_NODE)
			count += 1 + count_inside(node, limit - count - 1);
	return count;
}

/** What depends on siblings, found when it is needed first. */
struct sibling_marking {
	css_select_targets *targets;
	struct marking marking;
	bool looked; /**< it was tried */
	bool known; /**< the marking can be used */
};

/** Mark what depends on siblings in an element that has others now. Returns
 * false if all in it can change, or if it does not pay to look. */
static bool mark_sibling(html_content *c, struct sibling_marking *s,
		dom_node *node)
{
	if (count_inside(node, MANY_ELEMENTS) < MANY_ELEMENTS)
		return false;
	if (s->looked == false && can_look_inside(c)) {
		s->targets = css_select_targets_create();
		s->known = s->targets != NULL &&
				css_select_targets_add_siblings(s->targets,
				c->select_ctx) && prepare_marking(&s->marking,
				s->targets);
	}
	s->looked = true;
	if (s->known == false || is_all_wanted(&s->marking, node))
		return false;
	if (css_select_targets_are_empty(s->targets) == false)
		mark_targets(&s->marking, node);
	return true;
}

/**
 * Note that the styles in some siblings may change.
 *
 * This ends at a sibling where the same was done since styles were made last.
 */
static void mark_siblings(html_content *c, dom_node *node, bool forward)
{
	struct sibling_marking s = { .targets = NULL };
	struct known *k;

	for (; node != NULL; node = forward ? dom_script_next(node) :
			dom_script_previous(node)) {
		if (dom_script_type(node) != DOM_ELEMENT_NODE)
			continue;
		k = get_known(node);
		if (k == NULL)
			continue;
		if (k->swept[forward] > last_made)
			break;
		k->swept[forward] = ++counter;
		if (mark_sibling(c, &s, node))
			k->own = ++counter;
		else
			k->inside = ++counter;
	}
	css_select_targets_destroy(s.targets);
}

/** Let an element ask its ":has()" again before the next styles. */
static void wait_for_answers(dom_node *node)
{
	struct known *k = get_known(node);

	if (k == NULL || k->answers == NULL || k->node != NULL)
		return;
	k->node = node;
	k->waiting = waiting;
	waiting = k;
}

/** Let an element and those before it ask again. */
static void wait_with_siblings(dom_node *node)
{
	for (; node != NULL; node = dom_script_previous(node))
		if (dom_script_type(node) == DOM_ELEMENT_NODE)
			wait_for_answers(node);
}

/** Find the ":has()" whose answer can depend on a node. */
static void change_answers(dom_node *node,
		const struct dom_script_children *change)
{
	dom_node *parent;
	struct known *k = get_known(node);

	if (uses_has == false)
		return;
	if (change != NULL && k != NULL && k->beside)
		wait_with_siblings(change->previous);
	for (; node != NULL; node = parent) {
		parent = get_around(node);
		k = parent != NULL ? get_known(parent) : NULL;
		if (k != NULL && k->beside)
			wait_with_siblings(node);
		else
			wait_for_answers(node);
	}
}

/** Whether the state of some children depends on the other children. */
static bool looks_at_children(dom_node *node)
{
	static const char *const names[] = {
		"FIELDSET", "SELECT", "FORM", "DETAILS", "OPTGROUP"
	};
	dom_string *name = dom_script_name(node);
	unsigned int i;

	for (i = 0; name != NULL && i < sizeof(names) / sizeof(*names); i++)
		if (strcasecmp(dom_string_data(name), names[i]) == 0)
			return true;
	return false;
}

/** Note that the styles in the nearest element from a node on may change. */
static void mark_nearest(dom_node *node, bool forward)
{
	struct known *k;

	while (node != NULL && dom_script_type(node) != DOM_ELEMENT_NODE)
		node = forward ? dom_script_next(node) :
				dom_script_previous(node);
	k = node != NULL ? get_known(node) : NULL;
	if (k != NULL)
		k->inside = ++counter;
}

/** Note that some children came or went. */
static void children_changed(html_content *c, dom_node *node, struct known *k,
		const struct dom_script_children *change)
{
	dom_node *n;
	struct known *child;

	for (n = change->first; n != NULL; n = dom_script_next(n)) {
		child = dom_script_type(n) == DOM_ELEMENT_NODE ?
				need_known(n) : NULL;
		if (child != NULL) {
			child->inside = ++counter;
			child->swept[0] = child->swept[1] = 0;
		}
		if (n == change->last)
			break;
	}
	if (k->has || looks_at_children(node))
		k->inside = ++counter;
	if (k->before)
		mark_siblings(c, change->next, true);
	else if (k->ends[false])
		mark_nearest(change->next, true);
	if (k->after)
		mark_siblings(c, change->previous, false);
	else if (k->ends[true])
		mark_nearest(change->previous, false);
}

/**
 * Find what can change in the element that got or lost a name.
 *
 * \param targets  what depends on the name
 * \param m        gets if all children can change
 * \param kind     kind of name
 * \param name     the name
 * \return false if all that is in the element can change
 */
static bool look_at_itself(const css_select_targets *targets,
		struct marking *m, css_select_target kind, lwc_string *name)
{
	m->first |= css_select_targets_have(targets, kind, CSS_TARGET_CHILDREN,
			name, NULL);
	return css_select_targets_have(targets, kind, CSS_TARGET_INSIDE, name,
			NULL) == false;
}

/** Tell if a text has a word. */
static bool has_word(const char *text, const char *word, size_t length)
{
	size_t n;

	for (; *text != '\0'; text += n) {
		text += strspn(text, " \t\n\f\r");
		n = strcspn(text, " \t\n\f\r");
		if (n == length && memcmp(text, word, n) == 0)
			return n > 0;
	}
	return false;
}

/**
 * Find what depends on the classes that are in one text and not in another.
 *
 * \param c        the page
 * \param targets  gets the elements that depend on them
 * \param m        gets the names of the classes if they are new
 * \param new      whether they are
 * \param text     classes of the element, or its id
 * \param other    classes to leave out
 * \param kind     CSS_TARGET_CLASS or CSS_TARGET_ID
 * \return false if any element can depend on them
 */
static bool find_classes(html_content *c, css_select_targets *targets,
		struct marking *m, bool new, const char *text,
		const char *other, css_select_target kind)
{
	lwc_string *name;
	bool ok = true;
	size_t n;

	for (; ok && *text != '\0'; text += n) {
		text += strspn(text, " \t\n\f\r");
		n = strcspn(text, " \t\n\f\r");
		if (n == 0 || has_word(other, text, n))
			continue;
		if (lwc_intern_string(text, n, &name) != lwc_error_ok)
			return false;
		ok = css_select_targets_add_name(targets, c->select_ctx, name,
				kind) && look_at_itself(targets, m,
				kind, name);
		if (new && m->name_count < MAX_NAMES) {
			m->names[m->name_count++] = name;
			continue;
		}
		ok = ok && new == false;
		lwc_string_unref(name);
	}
	return ok;
}

/** Find what is inside an element that depends on its changed attribute, and
 * mark it. Returns false if this is not known. */
static bool mark_dependent(html_content *c, dom_node *node,
		const struct dom_script_attribute_change *change)
{
	css_select_targets *targets = css_select_targets_create();
	struct marking m = { .name_count = 0 };
	const char *name = dom_string_data(change->name);
	const char *old = change->old == NULL ? "" :
			dom_string_data(change->old), *now = "";
	lwc_string *attribute = get_name(change->name);
	css_select_target kind = CSS_TARGET_CLASS;
	dom_string *value;
	unsigned int i;
	bool ok;

	value = dom_script_attribute((dom_element *)node, name, strlen(name));
	ok = targets != NULL && attribute != NULL &&
			css_select_targets_add_attribute(targets,
			c->select_ctx, attribute, change->old != NULL ? old :
			NULL, value != NULL ? dom_string_data(value) : NULL) &&
			look_at_itself(targets, &m, CSS_TARGET_ATTRIBUTE,
			attribute);
	if (ok && (strcmp(name, "class") == 0 || strcmp(name, "id") == 0)) {
		if (name[0] == 'i')
			kind = CSS_TARGET_ID;
		if (value != NULL)
			now = dom_string_data(value);
		ok = find_classes(c, targets, &m, false, old, now, kind) &&
				find_classes(c, targets, &m, true, now, old,
				kind);
	}
	ok = ok && prepare_marking(&m, targets);
	ok = ok && is_all_wanted(&m, node) == false;
	if (ok && (m.name_count > 0 ||
			css_select_targets_are_empty(targets) == false)) {
		walks++;
		mark_targets(&m, node);
	}
	for (i = 0; i < m.name_count; i++)
		lwc_string_unref(m.names[i]);
	if (attribute != NULL)
		lwc_string_unref(attribute);
	css_select_targets_destroy(targets);
	return ok;
}

/** Tell if only selectors can ask for an attribute. */
static bool is_for_selectors(const char *name)
{
	return strcmp(name, "class") == 0 || strcmp(name, "id") == 0 ||
			strcmp(name, "style") == 0 ||
			strncmp(name, "data-", 5) == 0 ||
			strncmp(name, "aria-", 5) == 0;
}

/**
 * Handle a change of an attribute that only selectors can ask for.
 *
 * \param c     the page
 * \param node  the element that changed
 * \param k     what is known about it
 * \return false if all that is inside has to be marked
 */
static bool attribute_changed(html_content *c, dom_node *node,
		const struct known *k)
{
	static uint32_t walked;
	const struct dom_script_attribute_change *change =
			dom_script_attribute_changed();
	const char *name;

	if (change == NULL || change->node != node ||
			can_look_inside(c) == false || k->inside > last_made)
		return false;
	name = dom_string_data(change->name);
	if (is_for_selectors(name) == false)
		return false;
	if (walked != last_made)
		walks = 0;
	walked = last_made;
	if (walks >= (strcmp(name, "id") == 0 ? MAX_ID_WALKS : MAX_WALKS) ||
			count_inside(node, MANY_ELEMENTS) <
			MANY_ELEMENTS)
		return false;
	return mark_dependent(c, node, change);
}

/** Tell if siblings depend on the classes that are in one text and not in
 * another, or on an id. */
static bool classes_are_beside(html_content *c, const char *text,
		const char *other, css_select_target kind)
{
	lwc_string *name;
	bool found = false;
	size_t n;

	for (; found == false && *text != '\0'; text += n) {
		text += strspn(text, " \t\n\f\r");
		n = strcspn(text, " \t\n\f\r");
		if (n == 0 || has_word(other, text, n))
			continue;
		if (lwc_intern_string(text, n, &name) != lwc_error_ok)
			return true;
		found = css_select_name_is_beside(c->select_ctx, name, kind);
		lwc_string_unref(name);
	}
	return found;
}

/** Tell if what changed at an element can change the styles of its siblings. */
static bool is_beside(html_content *c, dom_node *node)
{
	const struct dom_script_attribute_change *change =
			dom_script_attribute_changed();
	const char *name, *old, *now;
	css_select_target kind;
	lwc_string *attribute;
	dom_string *value;
	bool found;

	if (change == NULL || change->node != node ||
			can_look_inside(c) == false)
		return true;
	name = dom_string_data(change->name);
	if (is_for_selectors(name) == false)
		return true;
	attribute = get_name(change->name);
	if (attribute == NULL)
		return true;
	old = change->old == NULL ? NULL : dom_string_data(change->old);
	value = dom_script_attribute((dom_element *)node, name, strlen(name));
	now = value == NULL ? NULL : dom_string_data(value);
	found = css_select_attribute_is_beside(c->select_ctx, attribute, old,
			now);
	lwc_string_unref(attribute);
	if (found || (strcmp(name, "class") != 0 && strcmp(name, "id") != 0))
		return found;
	kind = name[0] == 'i' ? CSS_TARGET_ID : CSS_TARGET_CLASS;
	old = old == NULL ? "" : old;
	now = now == NULL ? "" : now;
	return classes_are_beside(c, old, now, kind) ||
			classes_are_beside(c, now, old, kind);
}

/** Let the answers to ":has()" below a node be for another selection context.
 * With NULL they are asked again after the next change around them. */
static void move_answers(dom_node *parent, const void *ctx)
{
	struct answer *a;
	struct known *k;
	dom_node *node;

	for (node = dom_script_first(parent); node != NULL;
			node = dom_script_next(node)) {
		if (dom_script_type(node) != DOM_ELEMENT_NODE)
			continue;
		k = get_known(node);
		for (a = k != NULL ? k->answers : NULL; a != NULL; a = a->next)
			a->ctx = ctx;
		move_answers(node, ctx);
	}
}

/* exported function documented in html/styles.h */
bool html_sheets_changed(html_content *c, const css_select_targets *targets,
		const css_select_ctx *ctx)
{
	struct marking m = { .name_count = 0 };
	dom_node *root = NULL;
	struct known *k = NULL;

	if (uses_deep_has || dom_script_has_shadows() ||
			prepare_marking(&m, targets) == false)
		return false;
	dom_document_get_document_element(c->document, &root);
	if (root == NULL)
		return false;
	if (uses_has)
		move_answers((dom_node *)c->document, ctx);
	mark_targets(&m, (dom_node *)c->document);
	if (css_select_targets_ask(targets, CSS_TARGET_ROOT,
			CSS_TARGET_ITSELF))
		k = need_known(root);
	if (k != NULL)
		k->own = ++counter;
	dom_node_unref(root);
	return true;
}

/* exported function documented in html/styles.h */
void html_styles_changed(html_content *c, dom_node *node)
{
	const struct dom_script_children *change = dom_script_children_change();
	dom_node *parent, *found;
	struct known *k, *p;

	if (node != NULL)
		dom_script_change(node);
	parent = node != NULL ? get_around(node) : NULL;
	if (parent == NULL && (node == NULL || dom_script_type(node) ==
			DOM_DOCUMENT_NODE)) {
		c->styles_changed = ++counter;
		return;
	}
	if (parent == NULL) {
		k = need_known(node);
		if (k == NULL)
			c->styles_changed = ++counter;
		else
			k->inside = ++counter;
		return;
	}
	change_answers(node, change);
	found = marked_around(node);
	if (found == node && dom_script_has_shadows() &&
			(dom_script_shadow(node) != NULL ||
			dom_script_host(dom_script_root(node)) != NULL))
		found = parent;
	k = need_known(node);
	p = need_known(parent);
	if (k == NULL || p == NULL) {
		c->styles_changed = ++counter;
	} else if (found != node) {
		k = need_known(found);
		if (k != NULL && dom_script_type(found) != DOM_DOCUMENT_NODE)
			k->inside = ++counter;
		else
			c->styles_changed = ++counter;
	} else if (change != NULL && k->content == false) {
		children_changed(c, node, k, change);
	} else {
		if (attribute_changed(c, node, k))
			k->own = ++counter;
		else
			k->inside = ++counter;
		if (p->content)
			p->inside = ++counter;
		if ((p->before || p->after) && is_beside(c, node)) {
			if (p->before)
				mark_siblings(c, dom_script_next(node), true);
			if (p->after)
				mark_siblings(c, dom_script_previous(node),
						false);
		}
	}
}

/* exported function documented in html/styles.h */
void html_tree_styles_changed(html_content *c, dom_node *host)
{
	struct known *k = need_known(host);

	if (k == NULL)
		c->styles_changed = ++counter;
	else
		k->inside = ++counter;
}

/* exported function documented in html/styles.h */
bool html_styles_use_has(void)
{
	return uses_has || uses_deep_has;
}

/* exported function documented in html/styles.h */
void html_style_asks_siblings(dom_node *node, bool before, bool after)
{
	dom_node *parent = get_around(node);
	unsigned int asks = (before ? 1 : 0) | (after ? 2 : 0);
	struct known *k;

	if (parent == NULL || (parent == asked_parent &&
			(asked & asks) == asks))
		return;
	k = need_known(parent);
	if (k == NULL)
		return;
	k->before |= before;
	k->after |= after;
	asked_parent = parent;
	asked = (k->before ? 1 : 0) | (k->after ? 2 : 0);
}

/* exported function documented in html/styles.h */
void html_style_asks_end(dom_node *node, bool after)
{
	dom_node *parent = get_around(node);
	struct known *k = parent != NULL ? need_known(parent) : NULL;

	if (k != NULL)
		k->ends[after] = true;
}

/* exported function documented in html/styles.h */
void html_style_asks_content(dom_node *node)
{
	struct known *k = need_known(node);

	if (k != NULL)
		k->content = true;
}

/* exported function documented in html/styles.h */
void html_style_asks_has(dom_node *node, const void *ctx, const void *list,
		bool beside, bool match)
{
	dom_node *parent = get_around(node);
	struct known *p = parent != NULL ? need_known(parent) : NULL;
	struct known *k = need_known(node);
	struct answer *a;

	if (k == NULL)
		return;
	if (list == NULL) {
		if (p != NULL)
			p->has = true;
		uses_deep_has = true;
		return;
	}
	uses_has = true;
	if (p != NULL)
		p->beside |= beside;
	for (a = k->answers; a != NULL; a = a->next)
		if (a->list == list && a->ctx == ctx)
			break;
	if (a == NULL) {
		a = calloc(1, sizeof(*a));
		if (a == NULL)
			return;
		a->next = k->answers;
		a->list = list;
		a->ctx = ctx;
		a->match = match;
		k->answers = a;
	}
	if (a->match != match)
		k->inside = k->around = ++counter;
	a->match = match;
	a->made = ++counter;
}

/** Ask the ":has()" of an element again. */
static void ask_again(html_content *c, dom_node *node, struct known *k)
{
	nscss_select_ctx ctx = {
		.ctx = c->select_ctx,
		.quirks = c->quirks == DOM_DOCUMENT_QUIRKS_MODE_FULL,
		.base_url = c->base_url,
		.universal = c->universal,
	};
	struct answer **link = &k->answers;
	dom_node *parent = get_around(node);
	struct known *p = parent != NULL ? get_known(parent) : NULL;
	bool changed = false, match;

	while (*link != NULL) {
		if ((*link)->ctx != c->select_ctx ||
				(*link)->made <= c->styles_changed) {
			changed = true;
			drop_answer(link);
			continue;
		}
		match = nscss_has(&ctx, node, (*link)->list, &c->media);
		changed |= match != (*link)->match;
		(*link)->match = match;
		link = &(*link)->next;
	}
	if (changed == false)
		return;
	dom_script_change(node);
	k->inside = ++counter;
	if (p != NULL && p->before)
		mark_siblings(c, dom_script_next(node), true);
	if (p != NULL && p->after)
		mark_siblings(c, dom_script_previous(node), false);
}

/* exported function documented in html/styles.h */
void html_settle_has(html_content *c)
{
	struct known *k, *next;
	dom_node *node;

	if (c->select_ctx == NULL)
		return;
	for (k = waiting; k != NULL; k = next) {
		next = k->waiting;
		node = k->node;
		if (dom_script_owner(node) != (dom_node *)c->document)
			continue;
		stop_waiting(k);
		ask_again(c, node, k);
	}
}

/* exported function documented in html/styles.h */
const css_computed_style *html_container_style(dom_node *node,
		css_fixed *width, css_fixed *height)
{
	struct known *k = get_known(node);

	*width = *height = 0;
	uses_containers = true;
	if (k == NULL || is_shown(k->styles) == false)
		return NULL;
	if (is_container(k->styles)) {
		if (k->sized == false)
			sized_anew = true;
		k->sized = uses_sizes = true;
	}
	*width = k->width;
	*height = k->height;
	return k->styles->styles[CSS_PSEUDO_ELEMENT_NONE];
}

/** Look for containers with another size among a box and what is in it. */
static bool find_resized(html_content *c, struct box *box)
{
	bool found = false;
	css_fixed width, height;
	struct known *k;

	for (; box != NULL; box = box->next) {
		k = NULL;
		if (box->node != NULL && box->style != NULL &&
				css_computed_container_type(box->style) !=
				NULL && box_for_node(box->node) == box)
			k = get_known(box->node);
		if (k != NULL && k->sized) {
			width = css_unit_device2css_px(INTTOFIX(box->width),
					c->unit_len_ctx.device_dpi);
			height = css_unit_device2css_px(INTTOFIX(box->height),
					c->unit_len_ctx.device_dpi);
			if (width != k->width || height != k->height) {
				k->width = width;
				k->height = height;
				k->inside = ++counter;
				dom_script_change(box->node);
				found = true;
			}
		}
		found |= find_resized(c, box->children);
	}
	return found;
}

/* exported function documented in html/styles.h */
bool html_containers_changed(html_content *c)
{
	if (uses_sizes == false || c->layout == NULL || (c->laid_out == false &&
			sized_anew == false))
		return false;
	c->laid_out = sized_anew = false;

	return find_resized(c, c->layout);
}

/* exported function documented in html/styles.h */
void html_style_asks_font(bool asks)
{
	asks_font = asks;
}

/* exported function documented in html/styles.h */
void html_forget_measured(html_content *c)
{
	unsigned int i, left = 0;

	for (i = 0; i < measured_count; i++) {
		if (measured[i].c == c)
			css_computed_style_destroy(measured[i].style);
		else
			measured[left++] = measured[i];
	}
	measured_count = left;
}

/** Tell if styles have lengths that were measured with a font of the page. */
static bool is_measured(const html_content *c, const css_select_results *styles)
{
	unsigned int i, j;

	for (i = 0; i < CSS_PSEUDO_ELEMENT_COUNT; i++)
		for (j = 0; styles->styles[i] != NULL && j < measured_count;
				j++)
			if (measured[j].style == styles->styles[i] &&
					measured[j].c == c)
				return true;
	return false;
}

/* exported function documented in html/styles.h */
void html_note_measured(html_content *c, const css_select_results *styles)
{
	unsigned int i;

	if (asks_font == false || c->font_units_all)
		return;
	for (i = 0; i < CSS_PSEUDO_ELEMENT_COUNT; i++) {
		if (styles->styles[i] == NULL)
			continue;
		if (measured_count == MAX_MEASURED) {
			c->font_units_all = true;
			return;
		}
		measured[measured_count].c = c;
		measured[measured_count++].style = css_computed_style_ref(
				styles->styles[i]);
	}
}

/** Mark the elements below a node with lengths that were measured. Returns
 * true if there are any. */
static bool mark_measured(const html_content *c, dom_node *parent)
{
	bool found = false;
	struct known *k;
	dom_node *node;

	for (node = dom_script_first(parent); node != NULL;
			node = dom_script_next(node)) {
		if (dom_script_type(node) != DOM_ELEMENT_NODE)
			continue;
		k = get_known(node);
		if (k != NULL && k->styles != NULL &&
				is_measured(c, k->styles)) {
			k->own = ++counter;
			found = true;
		}
		found |= mark_measured(c, node);
	}
	k = found && dom_script_type(parent) == DOM_ELEMENT_NODE ?
			get_known(parent) : NULL;
	if (k != NULL)
		k->below = true;
	return found;
}

/* exported function documented in html/styles.h */
void html_font_arrived(html_content *c)
{
	if (c->font_units == false)
		return;
	if (c->font_units_all || dom_script_has_shadows())
		html_styles_changed(c, NULL);
	else
		mark_measured(c, (dom_node *)c->document);
	html_forget_measured(c);
	c->font_units_all = false;
}

/* exported function documented in html/styles.h */
void html_style_asks_attribute(void)
{
	uses_attribute = true;
}

/* exported function documented in html/styles.h */
void html_style_asks_value(void)
{
	uses_value = true;
}

/* exported function documented in html/styles.h */
void html_value_changed(html_content *c, dom_node *node)
{
	if (uses_value == false)
		return;
	html_styles_changed(c, node);
	html_dirty(c);
}

/* exported function documented in html/styles.h */
bool html_style_attribute_is_own(void)
{
	return uses_attribute == false;
}

/* exported function documented in html/styles.h */
void html_style_attribute_changed(dom_node *node)
{
	struct known *k = need_known(node);

	dom_script_change(node);
	if (k != NULL)
		k->own = ++counter;
}

/** Bring the styles below a node up to date. */
static void refresh(html_content *c, dom_node *parent,
		const css_computed_style *parent_style,
		const css_computed_style *root_style)
{
	const css_computed_style *style;
	css_select_results *styles;
	dom_node *node;
	bool known;

	for (node = dom_script_shown_first(parent); node != NULL;
			node = dom_script_shown_next(node)) {
		if (dom_script_type(node) != DOM_ELEMENT_NODE)
			continue;
		styles = html_known_styles(c, node, parent_style);
		known = styles != NULL;
		if (known && dom_script_changed(node) <= c->built_time &&
				html_styles_wait_below(node, false) == false) {
			css_select_results_destroy(styles);
			continue;
		}
		if (known == false)
			styles = box_get_style(c, parent_style, root_style,
					node);
		if (styles == NULL)
			continue;
		style = styles->styles[CSS_PSEUDO_ELEMENT_NONE];
		if (ns_computed_display(style, false) != CSS_DISPLAY_NONE) {
			html_styles_wait_below(node, true);
			refresh(c, node, style, root_style);
		}
		css_select_results_destroy(styles);
	}
}

/* exported function documented in html/styles.h */
void html_refresh_styles(html_content *c, dom_node *root)
{
	css_select_results *styles = box_get_style(c, NULL, NULL, root);

	if (styles == NULL)
		return;
	refresh(c, root, styles->styles[CSS_PSEUDO_ELEMENT_NONE],
			styles->styles[CSS_PSEUDO_ELEMENT_NONE]);
	css_select_results_destroy(styles);
}
