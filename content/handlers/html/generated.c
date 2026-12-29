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
 *
 * The construction of the box tree makes empty boxes for these texts. When the
 * tree is complete, one walk over the document counts and fills them. Only
 * documents with such texts need the walk. Boxes that are kept from the last
 * tree have their texts already. They only change if the value is another one.
 *
 * A counter belongs to the element that resets it. The following siblings of
 * the element and what is in them see it too. So a counter carries the depth of
 * its element, and goes when the parent of the element ends.
 */

#include <limits.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <dom/dom.h>
#include <dom/core/script.h>

#include "utils/corestrings.h"
#include "utils/talloc.h"
#include "utils/utf8.h"
#include "utils/utils.h"
#include "css/utils.h"
#include "html/private.h"
#include "html/box.h"
#include "html/box_construct.h"
#include "html/box_manipulate.h"
#include "html/layout.h"
#include "html/styles.h"
#include "html/generated.h"
#include "html/layout_contain.h"

/** A counter that the current element can see */
struct counter {
	lwc_string *name; /**< not a reference */
	int32_t value; /**< the value now */
	int level; /**< depth of the element that made it */
	bool reversed; /**< it goes down for list items */
	int start; /**< number of its automatic start, or -1 */
	bool counting; /**< the automatic start is not complete */
};

/** An automatic start of a reversed counter */
struct start {
	int64_t value; /**< all changes before the first given value */
	int64_t last; /**< the last change, the counter ends there */
};

/** Text that grows */
struct buffer {
	char *data;
	size_t length;
	size_t size;
};

/** An element that keeps its counters and quotes inside */
struct scope {
	int first; /**< number of counters outside */
	int depth; /**< depth of quotes outside */
	int level; /**< depth of the element */
};

/** State of a walk over the document */
struct walk {
	html_content *c;
	struct counter *counters; /**< all counters, the inner ones last */
	int count; /**< number of counters */
	int counters_size;
	struct start *starts; /**< automatic starts in document order */
	int start_count;
	int starts_size;
	int next_start; /**< number of the next automatic start */
	bool measure; /**< find the automatic starts, change no text */
	bool restart; /**< automatic starts are needed */
	bool failed; /**< there was no memory */
	int depth; /**< depth of quotes */
	struct scope *scopes; /**< elements that keep counters inside */
	int scope_count; /**< number of them, the inner one is last */
	int scopes_size;
	struct buffer text;
	lwc_string *list_item; /**< name of the counter of list items */
};

/** Quote marks of a language */
struct marks {
	char language[8];
	const char *mark[4]; /**< open, close, and the same for inner quotes */
};

#define DOUBLE "\xe2\x80\x9c", "\xe2\x80\x9d"
#define SINGLE "\xe2\x80\x98", "\xe2\x80\x99"
#define ANGLE "\xc2\xab", "\xc2\xbb"
#define SMALL_ANGLE "\xe2\x80\xb9", "\xe2\x80\xba"
#define LOW "\xe2\x80\x9e", "\xe2\x80\x9c"
#define LOW_SINGLE "\xe2\x80\x9a", "\xe2\x80\x98"
#define LOW_RIGHT "\xe2\x80\x9e", "\xe2\x80\x9d"
#define CORNER "\xe3\x80\x8c", "\xe3\x80\x8d"
#define WHITE_CORNER "\xe3\x80\x8e", "\xe3\x80\x8f"
#define RIGHT_DOUBLE "\xe2\x80\x9d", "\xe2\x80\x9d"
#define RIGHT_SINGLE "\xe2\x80\x99", "\xe2\x80\x99"

/** Quote marks of the languages that do not use the English ones, sorted */
static const struct marks marks[] = {
	{ "am", { ANGLE, SMALL_ANGLE } },
	{ "ar", { "\xe2\x80\x9d", "\xe2\x80\x9c", "\xe2\x80\x99",
			"\xe2\x80\x98" } },
	{ "be", { ANGLE, LOW } },
	{ "bg", { LOW, LOW } },
	{ "bs", { LOW_RIGHT, SINGLE } },
	{ "ca", { ANGLE, DOUBLE } },
	{ "cs", { LOW, LOW_SINGLE } },
	{ "de", { LOW, LOW_SINGLE } },
	{ "el", { ANGLE, DOUBLE } },
	{ "es", { ANGLE, DOUBLE } },
	{ "et", { LOW, ANGLE } },
	{ "eu", { ANGLE, SMALL_ANGLE } },
	{ "fa", { ANGLE, SMALL_ANGLE } },
	{ "fi", { RIGHT_DOUBLE, RIGHT_SINGLE } },
	{ "fr", { ANGLE, ANGLE } },
	{ "fr-ch", { ANGLE, SMALL_ANGLE } },
	{ "he", { RIGHT_DOUBLE, RIGHT_SINGLE } },
	{ "hr", { LOW, LOW_SINGLE } },
	{ "hu", { LOW_RIGHT, "\xc2\xbb", "\xc2\xab" } },
	{ "hy", { ANGLE, ANGLE } },
	{ "is", { LOW, LOW_SINGLE } },
	{ "it", { ANGLE, DOUBLE } },
	{ "ja", { CORNER, WHITE_CORNER } },
	{ "ka", { LOW, ANGLE } },
	{ "kk", { ANGLE, DOUBLE } },
	{ "lt", { LOW, LOW } },
	{ "lv", { ANGLE, ANGLE } },
	{ "mk", { LOW, "\xe2\x80\x99", "\xe2\x80\x98" } },
	{ "nb", { ANGLE, SINGLE } },
	{ "nl", { SINGLE, SINGLE } },
	{ "nn", { ANGLE, SINGLE } },
	{ "no", { ANGLE, SINGLE } },
	{ "pl", { LOW_RIGHT, ANGLE } },
	{ "pt-pt", { ANGLE, DOUBLE } },
	{ "ro", { LOW_RIGHT, ANGLE } },
	{ "ru", { ANGLE, LOW } },
	{ "sk", { LOW, LOW_SINGLE } },
	{ "sl", { LOW, LOW_SINGLE } },
	{ "sq", { ANGLE, DOUBLE } },
	{ "sr", { LOW, LOW_SINGLE } },
	{ "sv", { RIGHT_DOUBLE, RIGHT_SINGLE } },
	{ "tk", { DOUBLE, DOUBLE } },
	{ "uk", { ANGLE, LOW } },
	{ "zh-hant", { CORNER, WHITE_CORNER } },
	{ "zh-hk", { CORNER, WHITE_CORNER } },
	{ "zh-tw", { CORNER, WHITE_CORNER } }
};

/** Quote marks of all other languages */
static const struct marks usual_marks = { "", { DOUBLE, SINGLE } };

/** Add characters to the text of the walk. */
static void add(struct walk *w, const char *s, size_t length)
{
	size_t size = (w->text.length + length) * 2 + 32;
	char *data;

	if (w->text.length + length > w->text.size) {
		data = realloc(w->text.data, size);
		if (data == NULL) {
			w->failed = true;
			return;
		}
		w->text.data = data;
		w->text.size = size;
	}
	memcpy(w->text.data + w->text.length, s, length);
	w->text.length += length;
}

/** Add an interned string to the text of the walk. */
static void add_string(struct walk *w, lwc_string *s)
{
	if (s != NULL)
		add(w, lwc_string_data(s), lwc_string_length(s));
}

/** Add the text of a counter in a counter style. */
static void add_number(struct walk *w, int32_t value, uint8_t type,
		lwc_string *name, bool affixes)
{
	char shorter[64], *large;
	size_t length = 0;

	if (type == CSS_LIST_STYLE_TYPE_STRING) {
		add_string(w, name);
		return;
	}
	if (css_format_counter(type, name, value, affixes, shorter,
			sizeof(shorter), &length) != CSS_OK)
		return;
	if (length <= sizeof(shorter)) {
		add(w, shorter, length);
		return;
	}
	large = malloc(length);
	if (large != NULL && css_format_counter(type, name, value, affixes,
			large, length, &length) == CSS_OK)
		add(w, large, length);
	free(large);
}

/** Find the innermost counter with a name. */
static struct counter *find_counter(struct walk *w, lwc_string *name)
{
	int i;

	for (i = w->count - 1; i >= 0; i--)
		if (w->counters[i].name == name)
			return &w->counters[i];
	return NULL;
}

/** Find the innermost counter with a name that may be changed here. */
static struct counter *find_own_counter(struct walk *w, lwc_string *name)
{
	struct counter *c = find_counter(w, name);

	return c != NULL && w->scope_count > 0 && c - w->counters <
			w->scopes[w->scope_count - 1].first ? NULL : c;
}

/** Get the depth for a counter that no element made. */
static int own_level(struct walk *w, int level)
{
	return w->scope_count > 0 ? w->scopes[w->scope_count - 1].level + 1 :
			level;
}

/** Start to keep counters and quotes inside an element. */
static void enter_scope(struct walk *w, int level)
{
	struct scope *scopes;

	if (w->scope_count == w->scopes_size) {
		scopes = realloc(w->scopes, (w->scopes_size + 8) * 2 *
				sizeof(*scopes));
		if (scopes == NULL) {
			w->failed = true;
			return;
		}
		w->scopes = scopes;
		w->scopes_size = (w->scopes_size + 8) * 2;
	}
	w->scopes[w->scope_count].first = w->count;
	w->scopes[w->scope_count].depth = w->depth;
	w->scopes[w->scope_count++].level = level;
}

/** Go back to the counters and quotes outside of an element. */
static void leave_scope(struct walk *w)
{
	struct scope *s = &w->scopes[--w->scope_count];

	w->count = min(w->count, s->first);
	w->depth = s->depth;
}

/** Get the number of an automatic start. */
static int new_start(struct walk *w)
{
	struct start *starts;
	int number = w->next_start++;

	if (w->measure == false) {
		if (number >= w->start_count)
			w->restart = true;
		return number;
	}
	if (number >= w->starts_size) {
		starts = realloc(w->starts, (number + 1) * 2 *
				sizeof(*starts));
		if (starts == NULL) {
			w->failed = true;
			return -1;
		}
		w->starts = starts;
		w->starts_size = (number + 1) * 2;
	}
	w->starts[number].value = 0;
	w->starts[number].last = 0;
	w->start_count = number + 1;
	return number;
}

/**
 * Make a counter.
 *
 * \param w          The walk
 * \param name       Name of the counter
 * \param value      Its value
 * \param level      Depth of the element
 * \param reversed   Whether it goes down for list items
 * \param automatic  Whether a reversed counter ends at one or so
 */
static void make_counter(struct walk *w, lwc_string *name, int32_t value,
		int level, bool reversed, bool automatic)
{
	struct counter *c = find_own_counter(w, name), *counters;
	int64_t sum;

	if (c == NULL || c->level != level) {
		if (w->count == w->counters_size) {
			counters = realloc(w->counters, (w->count + 8) * 2 *
					sizeof(*counters));
			if (counters == NULL) {
				w->failed = true;
				return;
			}
			w->counters = counters;
			w->counters_size = (w->count + 8) * 2;
		}
		c = &w->counters[w->count++];
	}
	c->name = name;
	c->value = value;
	c->level = level;
	c->reversed = reversed;
	c->start = automatic ? new_start(w) : -1;
	c->counting = automatic && w->measure && c->start >= 0;
	if (automatic && w->measure == false && c->start >= 0 &&
			c->start < w->start_count) {
		sum = w->starts[c->start].value + w->starts[c->start].last;
		c->value = sum > INT32_MAX ? INT32_MAX : sum;
	}
}

/** Add to a counter. A value that is too large stays as it was. */
static void increment_counter(struct walk *w, lwc_string *name, int32_t by,
		int level)
{
	struct counter *c = find_own_counter(w, name);
	int64_t value;

	if (c == NULL) {
		make_counter(w, name, 0, own_level(w, level), false, false);
		c = find_own_counter(w, name);
		if (c == NULL)
			return;
	}
	value = (int64_t) c->value + by;
	if (value >= INT32_MIN && value <= INT32_MAX)
		c->value = value;
	if (c->counting) {
		w->starts[c->start].value -= by;
		if (by != 0)
			w->starts[c->start].last = -(int64_t) by;
	}
}

/** Give a counter another value. */
static void set_counter(struct walk *w, lwc_string *name, int32_t value,
		int level, int32_t last)
{
	struct counter *c = find_own_counter(w, name);

	if (c == NULL) {
		make_counter(w, name, value, own_level(w, level), false, false);
		return;
	}
	c->value = value;
	if (c->counting) {
		w->starts[c->start].value += (int64_t) value + last;
		c->counting = false;
	}
}

/** Tell if a list of counters has the one for list items. */
static bool has_list_item(struct walk *w, const css_computed_counter *list)
{
	for (; list != NULL && list->name != NULL; list++)
		if (list->name == w->list_item)
			return true;
	return false;
}

/** Tell if an element has a certain name, written in small letters. */
static bool is_named(dom_node *node, const char *name)
{
	return strcasecmp(dom_string_data(dom_script_name(node)), name) == 0;
}

/** Get a number from an attribute. */
static bool get_number(dom_node *node, const char *name, int32_t *value)
{
	dom_string *s = dom_script_attribute((dom_element *) node, name,
			strlen(name));
	const char *text;
	char *end;
	long long v;

	if (s == NULL)
		return false;
	text = dom_string_data(s);
	v = strtoll(text, &end, 10);
	if (end == text)
		return false;
	*value = v > INT32_MAX ? INT32_MAX : v < INT32_MIN ? INT32_MIN : v;
	return true;
}

/** Make the counter of the items of a list element. */
static void start_list(struct walk *w, dom_node *node, int level)
{
	bool ordered = is_named(node, "ol"), reversed;
	int32_t start = 1;
	bool given;

	if (ordered == false && is_named(node, "ul") == false &&
			is_named(node, "menu") == false &&
			is_named(node, "dir") == false)
		return;
	reversed = ordered && dom_script_attribute((dom_element *) node,
			"reversed", 8) != NULL;
	given = ordered && get_number(node, "start", &start);
	if (reversed)
		make_counter(w, w->list_item, start < INT32_MAX ? start + 1 :
				start, level + 1, true, given == false);
	else
		make_counter(w, w->list_item, start > INT32_MIN ? start - 1 :
				start, level + 1, false, false);
}

/**
 * Change the counters for an element or a pseudo element.
 *
 * \param w      The walk
 * \param node   The element, or NULL for a pseudo element
 * \param style  Its style
 * \param level  Its depth
 */
static void count(struct walk *w, dom_node *node,
		const css_computed_style *style, int level)
{
	const css_computed_counter *list = NULL, *increments = NULL, *i;
	struct counter *c;
	int32_t value, last;

	css_computed_counter_reset(style, &list);
	if (node != NULL && has_list_item(w, list) == false)
		start_list(w, node, level);
	for (; list != NULL && list->name != NULL; list++)
		make_counter(w, list->name, list->value, level,
				list->reversed, list->automatic);

	css_computed_counter_increment(style, &increments);
	if (css_computed_display_static(style) == CSS_DISPLAY_LIST_ITEM &&
			has_list_item(w, increments) == false) {
		c = find_counter(w, w->list_item);
		increment_counter(w, w->list_item, c != NULL && c->reversed ?
				-1 : 1, level);
	}
	for (i = increments; i != NULL && i->name != NULL; i++)
		increment_counter(w, i->name, i->value, level);

	list = NULL;
	css_computed_counter_set(style, &list);
	for (; list != NULL && list->name != NULL; list++) {
		last = list->name == w->list_item && css_computed_display_static(
				style) == CSS_DISPLAY_LIST_ITEM &&
				has_list_item(w, increments) == false ? -1 : 0;
		for (i = increments; i != NULL && i->name != NULL; i++)
			if (i->name == list->name)
				last += i->value;
		set_counter(w, list->name, list->value, level, last);
	}
	if (node == NULL || is_named(node, "li") == false)
		return;
	list = NULL;
	css_computed_counter_set(style, &list);
	if (has_list_item(w, list) == false && get_number(node, "value",
			&value)) {
		last = has_list_item(w, increments) ? 0 : -1;
		for (i = increments; i != NULL && i->name != NULL; i++)
			if (i->name == w->list_item)
				last += i->value;
		set_counter(w, w->list_item, value, level, last);
	}
}

/** Get the styles of an element that can be without a box. */
static const css_select_results *styles_of(html_content *c, dom_node *node)
{
	struct box *box = box_for_node(node);
	css_select_results *styles;

	if (box != NULL)
		return box->styles;
	styles = html_last_styles(node);
	return styles;
}

/** Find the quote marks for the language of an element. */
static const struct marks *find_marks(dom_node *node)
{
	dom_string *language = NULL;
	const struct marks *best = &usual_marks;
	const char *s;
	size_t i, length;

	for (; node != NULL && language == NULL; node = dom_script_shown_parent(
			node)) {
		if (dom_script_type(node) != DOM_ELEMENT_NODE)
			continue;
		language = dom_script_attribute((dom_element *) node, "lang",
				4);
		if (language == NULL)
			language = dom_script_attribute((dom_element *) node,
					"xml:lang", 8);
	}
	if (language == NULL)
		return best;
	s = dom_string_data(language);
	for (i = 0; i < sizeof(marks) / sizeof(*marks); i++) {
		length = strlen(marks[i].language);
		if (strncasecmp(s, marks[i].language, length) == 0 &&
				(s[length] == '\0' || s[length] == '-'))
			best = &marks[i];
	}
	return best;
}

/** Add a quote mark to the text of the walk. */
static void add_mark(struct walk *w, dom_node *node,
		const css_computed_style *style, int depth, bool close)
{
	const css_select_results *styles;
	lwc_string **strings = NULL;
	const struct marks *m;
	uint8_t type = css_computed_quotes(style, &strings);
	int pairs = 0;

	while (type == CSS_QUOTES_MATCH_PARENT && node != NULL) {
		node = dom_script_shown_parent(node);
		if (node == NULL || dom_script_type(node) != DOM_ELEMENT_NODE)
			break;
		styles = styles_of(w->c, node);
		if (styles == NULL)
			break;
		type = css_computed_quotes(styles->styles[
				CSS_PSEUDO_ELEMENT_NONE], &strings);
	}
	if (type != CSS_QUOTES_STRING) {
		m = find_marks(node != NULL ? dom_script_shown_parent(node) : NULL);
		add(w, m->mark[(depth > 0 ? 2 : 0) + close], strlen(m->mark[
				(depth > 0 ? 2 : 0) + close]));
		return;
	}
	if (strings == NULL)
		return;
	while (strings[pairs * 2] != NULL && strings[pairs * 2 + 1] != NULL)
		pairs++;
	if (pairs == 0)
		return;
	if (depth >= pairs)
		depth = pairs - 1;
	add_string(w, strings[depth * 2 + close]);
}

/** Add the values of all counters with a name. */
static void add_counters(struct walk *w, const css_computed_content_item *item)
{
	bool some = false;
	int i;

	for (i = 0; i < w->count; i++) {
		if (w->counters[i].name != item->data.counters.name)
			continue;
		if (some)
			add_string(w, item->data.counters.sep);
		add_number(w, w->counters[i].value, item->data.counters.style,
				item->data.counters.text, false);
		some = true;
	}
	if (some == false)
		add_number(w, 0, item->data.counters.style,
				item->data.counters.text, false);
}

/* exported function documented in html/generated.h */
bool html_node_is_html(dom_node *node)
{
	static const char html[] = "http://www.w3.org/1999/xhtml";
	dom_string *space = NULL;
	bool same;

	if (dom_node_get_namespace(node, &space) != DOM_NO_ERR || space == NULL)
		return true;
	same = strcmp(dom_string_data(space), html) == 0;
	dom_string_unref(space);
	return same;
}

/** Get an attribute of an element by its name in small letters. */
static dom_string *small_attribute(dom_node *node, lwc_string *name)
{
	dom_string *value;
	lwc_string *lower;

	if (lwc_string_tolower(name, &lower) != lwc_error_ok)
		return NULL;
	value = dom_script_attribute((dom_element *) node, lwc_string_data(
			lower), lwc_string_length(lower));
	lwc_string_unref(lower);
	return value;
}

/** Tell if an element has no box, but what is in it has. */
static bool is_transparent(const struct box *box)
{
	return box != NULL && box->style != NULL && css_computed_display_static(
			box->style) == CSS_DISPLAY_CONTENTS;
}

/** Add the text of an item of the content property. */
static void add_item(struct walk *w, dom_node *node,
		const css_computed_style *style,
		const css_computed_content_item *item)
{
	dom_string *s;
	struct counter *c;

	switch (item->type) {
	case CSS_COMPUTED_CONTENT_STRING:
		add_string(w, item->data.string);
		break;
	case CSS_COMPUTED_CONTENT_ATTR:
		s = html_node_is_html(node) ? small_attribute(node, item->data.attr) :
				dom_script_attribute((dom_element *) node,
				lwc_string_data(item->data.attr),
				lwc_string_length(item->data.attr));
		if (s != NULL)
			add(w, dom_string_data(s), dom_string_byte_length(s));
		break;
	case CSS_COMPUTED_CONTENT_COUNTER:
		c = find_counter(w, item->data.counter.name);
		add_number(w, c != NULL ? c->value : 0,
				item->data.counter.style,
				item->data.counter.text, false);
		break;
	case CSS_COMPUTED_CONTENT_COUNTERS:
		add_counters(w, item);
		break;
	case CSS_COMPUTED_CONTENT_OPEN_QUOTE:
		add_mark(w, node, style, w->depth, false);
		w->depth++;
		break;
	case CSS_COMPUTED_CONTENT_NO_OPEN_QUOTE:
		w->depth++;
		break;
	case CSS_COMPUTED_CONTENT_CLOSE_QUOTE:
		if (w->depth > 0)
			add_mark(w, node, style, --w->depth, true);
		break;
	case CSS_COMPUTED_CONTENT_NO_CLOSE_QUOTE:
		if (w->depth > 0)
			w->depth--;
		break;
	default:
		break;
	}
}

/** Apply text-transform to a marker. It does not come from the element. */
static void transform_marker(const struct box *box, struct box *marker)
{
	const css_computed_style *style = box->styles->styles[
			CSS_PSEUDO_ELEMENT_MARKER];

	if (style != NULL && css_computed_text_transform(style) !=
			css_computed_text_transform(box->styles->styles[
			CSS_PSEUDO_ELEMENT_NONE]) && marker->length > 0) {
		marker->text = box_text_transform(marker, marker->text, style);
		marker->length = marker->text == NULL ? 0 :
				strlen(marker->text);
	}
}

/** Fill the texts of an element or of one of its pseudo elements. */
static void fill(struct walk *w, dom_node *node, struct box *box, int pseudo)
{
	const css_computed_content_item *items = NULL;
	const css_computed_style *style;
	struct box_generated *g;
	struct counter *c;
	int i;

	for (g = box->generated; g != NULL; g = g->next) {
		if (g->pseudo != pseudo)
			continue;
		style = box->styles->styles[pseudo];
		w->text.length = 0;
		if (g->item == GENERATED_LIST_STYLE) {
			if (pseudo == CSS_PSEUDO_ELEMENT_MARKER)
				style = box->styles->styles[
						CSS_PSEUDO_ELEMENT_NONE];
			c = find_counter(w, w->list_item);
			add_number(w, c != NULL ? c->value : 0,
					css_computed_list_style_type(style),
					css_computed_list_style_text(style),
					true);
		} else if (style != NULL && css_computed_content(style,
				&items) == CSS_CONTENT_SET && items != NULL) {
			for (i = 0; items[i].type !=
					CSS_COMPUTED_CONTENT_NONE &&
					items[i].type !=
					CSS_COMPUTED_CONTENT_ALT; i++)
				if (g->item == i || g->item == GENERATED_ALL)
					add_item(w, node, style, &items[i]);
		}
		if (w->measure || g->box == NULL || (g->text != NULL &&
				g->length == w->text.length && memcmp(g->text,
				w->text.data, g->length) == 0))
			continue;
		g->text = talloc_realloc(box, g->text, char,
				w->text.length + 1);
		if (g->text == NULL) {
			w->failed = true;
			return;
		}
		if (w->text.length > 0)
			memcpy(g->text, w->text.data, w->text.length);
		g->length = w->text.length;
		if (box_set_text(g->box, g->text, g->length) == false)
			w->failed = true;
		else if (pseudo == CSS_PSEUDO_ELEMENT_MARKER)
			transform_marker(box, g->box);
	}
}

/** Count for a pseudo element that has a place in the text, and fill it. */
static void fill_pseudo(struct walk *w, dom_node *node, struct box *box,
		int pseudo, int level)
{
	const css_computed_content_item *items;
	const css_computed_style *style = box->styles->styles[pseudo];

	if (style == NULL || (box->flags & IS_REPLACED) != 0 ||
			css_computed_content(style, &items) !=
			CSS_CONTENT_SET || css_computed_display_static(style)
			== CSS_DISPLAY_NONE)
		return;
	count(w, NULL, style, level);
	fill(w, node, box, pseudo);
}

/** Forget the counters of elements that are too deep. */
static void leave(struct walk *w, int level)
{
	while (w->count > 0 && w->counters[w->count - 1].level > level)
		w->count--;
}

/** Find the box of an element, also if it only keeps its styles. */
static struct box *find_box(dom_node *node)
{
	struct box *box = box_for_node(node), *b;
	dom_node *n;

	if (box != NULL)
		return box;
	for (n = dom_script_shown_parent(node); n != NULL; n = dom_script_shown_parent(n)) {
		if (dom_script_type(n) != DOM_ELEMENT_NODE)
			return NULL;
		box = box_for_node(n);
		if (box != NULL && box->type != BOX_INLINE)
			break;
	}
	if (box == NULL)
		return NULL;
	for (b = box->contents; b != NULL; b = b->next)
		if (b->node == node)
			return b;
	return NULL;
}

/** Whether an element keeps its counters and quotes inside. */
static bool keeps_inside(const struct box *box)
{
	return box->style != NULL && is_transparent(box) == false &&
			layout_contain_style(box->style);
}

/** Walk over the document once. */
static void walk_once(struct walk *w, dom_node *root)
{
	dom_node *node = root, *next;
	struct box *box;
	int level = 0;

	w->count = 0;
	w->next_start = 0;
	w->depth = 0;
	w->scope_count = 0;
	while (node != NULL && w->failed == false && w->restart == false) {
		next = NULL;
		box = dom_script_type(node) == DOM_ELEMENT_NODE ?
				find_box(node) : NULL;
		if (box != NULL && box->styles != NULL) {
			if (is_transparent(box))
				level--;
			else
				count(w, node, box->style, level);
			if (keeps_inside(box))
				enter_scope(w, level);
			fill(w, node, box, CSS_PSEUDO_ELEMENT_MARKER);
			fill_pseudo(w, node, box, CSS_PSEUDO_ELEMENT_BEFORE,
					level + 1);
			if ((box->flags & IS_REPLACED) == 0)
				next = dom_script_shown_first(node);
		}
		if (next != NULL) {
			level++;
			node = next;
			continue;
		}
		for (;;) {
			if (box != NULL && box->styles != NULL) {
				fill_pseudo(w, node, box,
						CSS_PSEUDO_ELEMENT_AFTER,
						level + 1);
				if (keeps_inside(box) && w->failed == false)
					leave_scope(w);
				if (is_transparent(box))
					level++;
				leave(w, level);
				if (w->measure == false)
					html_first_letter(w->c, box);
			}
			if (node == root)
				return;
			next = dom_script_shown_next(node);
			if (next != NULL)
				break;
			node = dom_script_shown_parent(node);
			level--;
			box = find_box(node);
		}
		node = next;
	}
}

/* exported function documented in html/generated.h */
bool html_generated_fill(html_content *c, struct box *root)
{
	struct walk w = { 0 };

	if (c->has_generated == false || root->node == NULL)
		return true;
	if (lwc_intern_string("list-item", 9, &w.list_item) != lwc_error_ok)
		return false;
	w.c = c;
	walk_once(&w, root->node);
	if (w.restart) {
		w.restart = false;
		w.measure = true;
		walk_once(&w, root->node);
		w.measure = false;
		walk_once(&w, root->node);
	}
	lwc_string_unref(w.list_item);
	free(w.counters);
	free(w.starts);
	free(w.scopes);
	free(w.text.data);
	return w.failed == false;
}

/* exported function documented in html/generated.h */
bool html_generated_add(html_content *c, struct box *owner, struct box *box,
		int pseudo, int item)
{
	struct box_generated *g = talloc_zero(owner, struct box_generated);
	struct box_generated **link = &owner->generated;

	if (g == NULL)
		return false;
	g->box = box;
	g->pseudo = pseudo;
	g->item = item;
	while (*link != NULL)
		link = &(*link)->next;
	*link = g;
	c->has_generated = true;
	return true;
}
