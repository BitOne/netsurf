/*
 * This file is part of NetSurf, http://www.netsurf-browser.org/
 *
 * NetSurf is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; version 2 of the License.
 */

/**
 * \file
 * Services of the browser for the script engine.
 */

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/select.h>
#include <dom/dom.h>
#include <dom/core/script.h>
#include <dom/bindings/hubbub/parser.h>
#include <dom/bindings/xml/xmlparser.h>
#include <libcss/libcss.h>

#include "utils/ascii.h"
#include "utils/corestrings.h"
#include "utils/errors.h"
#include "utils/log.h"
#include "utils/nsoption.h"
#include "utils/nsurl.h"
#include "utils/utils.h"
#include "netsurf/browser.h"
#include "netsurf/browser_window.h"
#include "netsurf/content.h"
#include <nsutils/time.h>
#include "netsurf/clipboard.h"
#include "netsurf/misc.h"
#include "netsurf/window.h"
#include "content/content_protected.h"
#include "content/fetch.h"
#include "content/fetchers/resource.h"
#include "content/adblock.h"
#include "content/hlcache.h"
#include "content/urldb.h"
#include "css/dump.h"
#include "css/select.h"
#include "css/hints.h"
#include "css/utils.h"
#include "netsurf/layout.h"
#include "netsurf/browser.h"
#include "netsurf/browser_window.h"
#include "desktop/browser_history.h"
#include "desktop/browser_private.h"
#include "desktop/gui_internal.h"
#include "desktop/scrollbar.h"
#include "desktop/textarea.h"
#include "desktop/frames.h"
#include "content/fetch.h"
#include "content/llcache.h"
#include "html/scroll_event.h"
#include "html/text_place.h"
#include "html/states.h"
#include "html/styles.h"
#include "html/events.h"
#include "html/animation.h"
#include "html/box.h"
#include "html/box_construct.h"
#include "html/box_inspect.h"
#include "html/image_source.h"
#include "html/loose_image.h"
#include "html/css.h"
#include "html/dom_event.h"
#include "html/form_internal.h"
#include "html/html.h"
#include "html/layers.h"
#include "html/layout.h"
#include "html/layout_contain.h"
#include "html/private.h"
#include "html/rebuild.h"
#include "javascript/js.h"

#include "host.h"
#include "css/value.h"
#include "html/fonts.h"
#include "html/transform.h"
#include "html/xml.h"
#include "html/layout_internal.h"

#define N(n) ((struct dom_node *)(n))
#define H(n) ((struct host_node *)(n))
#define HTML_NS "http://www.w3.org/1999/xhtml"

/** Make a text of a string of the DOM library, which keeps its reference. */
static bool give(dom_string *s, struct host_text *out)
{
	if (s == NULL)
		return false;
	out->data = dom_string_data(s);
	out->length = dom_string_byte_length(s);
	out->owner = s;
	out->heap = false;
	return true;
}

/** Make a text of memory that the text will free. */
static bool give_heap(char *s, size_t length, struct host_text *out)
{
	if (s == NULL)
		return false;
	out->data = s;
	out->length = length;
	out->owner = s;
	out->heap = true;
	return true;
}

/** Make a string of the DOM library, or NULL for no text. */
static dom_string *text(const char *s, size_t length)
{
	dom_string *out = NULL;

	if (s != NULL)
		dom_string_create((const uint8_t *)s, length, &out);
	return out;
}

/** Load the picture of an img element that got another address. */
static void picture_changed(struct host_node *n)
{
	html_content *c = host_content(n);

	if (c != NULL && host_has_name(n, "img", 3))
		html_loose_image_changed(c, N(n));
}

/** Drop a string that may be missing. */
static void drop(dom_string *s)
{
	if (s != NULL)
		dom_string_unref(s);
}

void host_text_free(struct host_text *t)
{
	if (t->owner == NULL)
		return;
	if (t->heap)
		free(t->owner);
	else
		dom_string_unref(t->owner);
	t->owner = NULL;
}

struct host_node *host_parent(struct host_node *n)
{
	return H(dom_script_parent(N(n)));
}

struct host_node *host_shadow(struct host_node *n)
{
	return H(dom_script_shadow(N(n)));
}

struct host_node *host_shadow_host(struct host_node *n)
{
	return H(dom_script_host(N(n)));
}

struct host_node *host_slot(struct host_node *n)
{
	return H(dom_script_slot(N(n)));
}

void host_assign_slot(struct host_node *n, struct host_node *slot)
{
	html_content *c = host_content(n);

	dom_script_assign_slot(N(n), N(slot));
	if (c != NULL) {
		html_styles_changed(c, N(n));
		html_dirty(c);
	}
}

void host_set_shadow(struct host_node *n, struct host_node *root,
		unsigned int kind)
{
	html_content *c = host_content(n);

	dom_script_set_shadow_kind(N(root), kind);
	dom_script_set_shadow(N(n), N(root));
	if (c != NULL) {
		html_styles_changed(c, N(n));
		html_dirty(c);
	}
}

struct host_node *host_first(struct host_node *n)
{
	return H(dom_script_first(N(n)));
}

struct host_node *host_last(struct host_node *n)
{
	return H(dom_script_last(N(n)));
}

struct host_node *host_previous(struct host_node *n)
{
	return H(dom_script_previous(N(n)));
}

struct host_node *host_next(struct host_node *n)
{
	return H(dom_script_next(N(n)));
}

struct host_node *host_document(struct host_node *n)
{
	return H(dom_script_owner(N(n)));
}

int host_type(struct host_node *n)
{
	return dom_script_type(N(n));
}

void host_ref(struct host_node *n)
{
	dom_node_ref(N(n));
}

void host_unref(struct host_node *n)
{
	dom_node_unref(N(n));
}

void *host_object(struct host_node *n)
{
	return dom_script_object(N(n));
}

void host_set_object(struct host_node *n, void *object)
{
	dom_script_set_object(N(n), object);
}

bool host_has_name(struct host_node *n, const char *name, size_t length)
{
	dom_string *s = dom_script_name(N(n)), *ns;

	if (s == NULL || dom_string_byte_length(s) != length)
		return false;
	if (memcmp(dom_string_data(s), name, length) == 0)
		return true;
	ns = dom_script_namespace(N(n));
	return (ns == NULL || strcmp(dom_string_data(ns), HTML_NS) == 0) &&
			strncasecmp(dom_string_data(s), name, length) == 0;
}

bool host_name(struct host_node *n, char part, struct host_text *out)
{
	dom_string *s = part == 'n' ? dom_script_name(N(n)) : part == 'p' ?
			dom_script_prefix(N(n)) : dom_script_namespace(N(n));

	return s != NULL && give(dom_string_ref(s), out);
}

bool host_value(struct host_node *n, struct host_text *out)
{
	dom_string *s = NULL;

	if (host_type(n) == DOM_ATTRIBUTE_NODE)
		dom_attr_get_value((dom_attr *)n, &s);
	else
		dom_node_get_node_value(N(n), &s);
	return give(s, out);
}

int host_set_value(struct host_node *n, const char *s, size_t length)
{
	dom_string *t = text(s, length);
	int code;

	if (host_type(n) == DOM_ATTRIBUTE_NODE)
		code = dom_attr_set_value((dom_attr *)n, t);
	else
		code = dom_characterdata_set_data((dom_characterdata *)n, t);
	drop(t);
	return code;
}

bool host_text_content(struct host_node *n, struct host_text *out)
{
	dom_string *s = NULL;

	dom_node_get_text_content(N(n), &s);
	return give(s, out);
}

int host_set_text_content(struct host_node *n, const char *s, size_t length)
{
	struct host_node *child, *node = NULL;
	int code = 0;

	while ((child = host_first(n)) != NULL) {
		code = host_remove(n, child);
		if (code != 0)
			return code;
	}
	if (length == 0)
		return 0;
	code = host_create(host_document(n), 't', NULL, 0, s, length, &node);
	if (code == 0) {
		code = host_insert(n, node, NULL);
		host_unref(node);
	}
	return code;
}

int host_insert(struct host_node *parent, struct host_node *child,
		struct host_node *before)
{
	struct dom_node *result = NULL;
	struct host_node *doc = host_document(parent);
	html_content *c;
	int code;

	if (host_document(child) != doc) {
		if (host_parent(child) != NULL) {
			code = host_remove(host_parent(child), child);
			if (code != 0)
				return code;
		}
		host_adopt(doc, child);
	}
	if (before == NULL)
		code = dom_node_append_child(N(parent), N(child), &result);
	else
		code = dom_node_insert_before(N(parent), N(child), N(before),
				&result);
	if (code == 0 && result != NULL)
		dom_node_unref(result);
	c = host_content(parent);
	if (c != NULL)
		html_run_inserted_scripts(c);
	return code;
}

int host_remove(struct host_node *parent, struct host_node *child)
{
	struct dom_node *result = NULL;
	int code = dom_node_remove_child(N(parent), N(child), &result);

	if (code == 0 && result != NULL)
		dom_node_unref(result);
	return code;
}

struct host_node *host_clone(struct host_node *n, bool deep)
{
	struct dom_node *result = NULL;

	dom_node_clone_node(N(n), deep, &result);
	return H(result);
}

void host_adopt(struct host_node *doc, struct host_node *n)
{
	dom_script_adopt((struct dom_document *)doc, N(n));
}

const void *host_key(const char *name, size_t length)
{
	lwc_string *key;

	return lwc_intern_string(name, length, &key) == lwc_error_ok ?
			key : NULL;
}

bool host_has_class(struct host_node *n, const void *key)
{
	return dom_script_has_class((dom_element *)n, key);
}

const char *host_attribute_key(struct host_node *n, const void *key,
		size_t *value_length)
{
	dom_string *value = dom_script_attribute_key((dom_element *)n, key);

	if (value == NULL)
		return NULL;
	*value_length = dom_string_byte_length(value);
	return dom_string_data(value);
}

bool host_attribute(struct host_node *n, const char *name, size_t length,
		struct host_text *out)
{
	dom_string *t, *value = NULL;
	bool has = false;

	value = dom_script_attribute((dom_element *)n, name, length);
	if (value != NULL)
		return give(dom_string_ref(value), out);
	if (dom_script_lacks_attribute((dom_element *)n, name, length))
		return false;
	t = text(name, length);
	dom_element_has_attribute((dom_element *)n, t, &has);
	if (has)
		dom_element_get_attribute((dom_element *)n, t, &value);
	drop(t);
	return give(value, out);
}

int host_set_attribute(struct host_node *n, const char *ns, size_t ns_length,
		const char *name, size_t length, const char *value,
		size_t value_length)
{
	dom_string *s = text(ns, ns_length), *k = text(name, length);
	dom_string *v = text(value, value_length);
	html_content *c = NULL;
	int code;

	if (s == NULL && length == 5 && memcmp(name, "style", 5) == 0)
		c = host_content(n);
	if (c != NULL)
		c->style_attribute = N(n);
	if (s != NULL)
		code = dom_element_set_attribute_ns((dom_element *)n, s, k, v);
	else
		code = dom_element_set_attribute((dom_element *)n, k, v);
	if (c != NULL)
		c->style_attribute = NULL;
	if (code == 0 && s == NULL && ((length == 3 && memcmp(name, "src",
			3) == 0) || (length == 6 && memcmp(name, "srcset",
			6) == 0)))
		picture_changed(n);
	drop(s);
	drop(k);
	drop(v);
	return code;
}

int host_remove_attribute(struct host_node *n, const char *ns,
		size_t ns_length, const char *name, size_t length)
{
	dom_string *s = text(ns, ns_length), *k = text(name, length);
	int code;

	if (s != NULL)
		code = dom_element_remove_attribute_ns((dom_element *)n, s, k);
	else
		code = dom_element_remove_attribute((dom_element *)n, k);
	drop(s);
	drop(k);
	return code == DOM_NOT_FOUND_ERR ? 0 : code;
}

struct host_node *host_attribute_node(struct host_node *n, unsigned int i)
{
	dom_namednodemap *map = NULL;
	struct dom_node *attr = NULL;

	if (dom_node_get_attributes(N(n), &map) != DOM_NO_ERR || map == NULL)
		return NULL;
	dom_namednodemap_item(map, i, &attr);
	dom_namednodemap_unref(map);
	return H(attr);
}

int host_create(struct host_node *d, char kind, const char *ns,
		size_t ns_length, const char *name, size_t length,
		struct host_node **out)
{
	dom_document *doc = (dom_document *)d;
	dom_string *k = text(name, length), *s = text(ns, ns_length);
	void *node = NULL;
	int code = DOM_NOT_SUPPORTED_ERR;

	switch (kind) {
	case 'e':
		code = dom_document_create_element_ns(doc, s, k,
				(dom_element **)&node);
		break;
	case 't':
		code = dom_document_create_text_node(doc, k,
				(dom_text **)&node);
		break;
	case 'c':
		code = dom_document_create_comment(doc, k,
				(dom_comment **)&node);
		break;
	case 'd':
		code = dom_document_create_cdata_section(doc, k,
				(dom_cdata_section **)&node);
		break;
	case 'f':
		code = dom_document_create_document_fragment(doc,
				(dom_document_fragment **)&node);
		break;
	case 'a':
		code = s != NULL ? dom_document_create_attribute_ns(doc, s, k,
				(dom_attr **)&node) :
				dom_document_create_attribute(doc, k,
				(dom_attr **)&node);
		break;
	case 'p':
		code = dom_document_create_processing_instruction(doc, s, k,
				(dom_processing_instruction **)&node);
		break;
	}
	drop(k);
	drop(s);
	*out = node;
	return code;
}

struct host_node *host_new_document(void)
{
	dom_document *doc = NULL;

	dom_implementation_create_document(DOM_IMPLEMENTATION_HTML, NULL, NULL,
			NULL, NULL, NULL, &doc);
	return H(doc);
}

struct host_node *host_new_doctype(const char *name, const char *public_id,
		const char *system_id)
{
	dom_document_type *type = NULL;

	dom_implementation_create_document_type(name, public_id, system_id,
			&type);
	return H(type);
}

bool host_doctype_ids(struct host_node *n, struct host_text *public_id,
		struct host_text *system_id)
{
	dom_string *s = NULL;

	dom_document_type_get_public_id((dom_document_type *)n, &s);
	give(s, public_id);
	s = NULL;
	dom_document_type_get_system_id((dom_document_type *)n, &s);
	give(s, system_id);
	return true;
}

/** Ignore a message of a parser. */
static void quiet(uint32_t severity, void *pw, const char *msg, ...)
{
}

struct host_node *host_parse_document(const char *s, size_t length, bool xml)
{
	dom_document *doc = NULL;

	if (xml) {
		dom_xml_parser *p = dom_xml_parser_create("UTF-8", NULL, quiet,
				NULL, &doc);
		bool ok;
		if (p == NULL)
			return NULL;
		ok = dom_xml_parser_parse_chunk(p, (uint8_t *)s, length) ==
				DOM_XML_OK && dom_xml_parser_completed(p) ==
				DOM_XML_OK;
		dom_xml_parser_destroy(p);
		if (ok == false && doc != NULL) {
			dom_node_unref(doc);
			doc = NULL;
		}
	} else {
		dom_hubbub_parser_params params = { .enc = "UTF-8" };
		dom_hubbub_parser *p = NULL;
		if (dom_hubbub_parser_create(&params, &p, &doc) !=
				DOM_HUBBUB_OK)
			return NULL;
		dom_hubbub_parser_parse_chunk(p, (const uint8_t *)s, length);
		dom_hubbub_parser_completed(p);
		dom_hubbub_parser_destroy(p);
	}
	return H(doc);
}

/** Test if a text is in a list with a blank before and after each word. */
static bool is_word_of(const char *list, const char *word, size_t length)
{
	char key[24] = " ";
	size_t i;

	if (length > sizeof(key) - 3)
		return false;
	for (i = 0; i < length; i++)
		key[i + 1] = ascii_to_lower(word[i]);
	key[length + 1] = ' ';
	key[length + 2] = 0;
	return strstr(list, key) != NULL;
}

/**
 * Choose what to put before markup, so that the parser reads it like in its
 * element.
 *
 * \param context  Element that the markup is for, or another node
 * \return The markup to put before, "" for an html element or NULL if the
 *         markup is only a text
 */
static const char *fragment_start(struct host_node *context)
{
	dom_string *name, *space;
	const char *s, *uri;
	size_t length;

	if (host_type(context) != DOM_ELEMENT_NODE)
		return "<html><head></head><body>";
	name = dom_script_name(N(context));
	space = dom_script_namespace(N(context));
	s = dom_string_data(name);
	length = dom_string_length(name);
	uri = space != NULL ? dom_string_data(space) : "";
	if (strstr(uri, "/svg") != NULL)
		return is_word_of(" foreignobject desc title ", s, length) ?
				"<html><head></head><body>" :
				"<html><head></head><body><svg>";
	if (strstr(uri, "MathML") != NULL)
		return "<html><head></head><body><math>";
	if (is_word_of(" style script xmp iframe noembed noframes noscript "
			"plaintext ", s, length))
		return NULL;
	if (is_word_of(" title textarea ", s, length))
		return "<html><head></head><body><title>";
	if (is_word_of(" table tbody thead tfoot tr colgroup template ", s,
			length))
		return "<html><head></head><body><template>";
	if (is_word_of(" select ", s, length))
		return "<html><head></head><body><select>";
	return is_word_of(" html ", s, length) ? "" :
			"<html><head></head><body>";
}

struct host_node *host_parse_fragment(struct host_node *doc, const char *s,
		size_t length, struct host_node *context,
		struct host_node **container)
{
	dom_hubbub_parser_params params = { .enc = "UTF-8", .fix_enc = true,
		.enable_script = true };
	dom_hubbub_parser *p = NULL;
	dom_document_fragment *fragment = NULL;
	dom_document_quirks_mode mode = DOM_DOCUMENT_QUIRKS_MODE_NONE;
	const char *start = fragment_start(context);
	struct host_node *text, *n;

	if (start == NULL) {
		dom_document_create_document_fragment((dom_document *)doc,
				&fragment);
		if (host_create(doc, 't', NULL, 0, s, length, &text) ==
				DOM_NO_ERR && text != NULL) {
			host_insert(H(fragment), text, NULL);
			host_unref(text);
		}
		*container = H(fragment);
		return H(fragment);
	}
	dom_document_get_quirks_mode((dom_document *)doc, &mode);
	if (dom_hubbub_fragment_parser_create(&params, (dom_document *)doc, &p,
			&fragment) != DOM_HUBBUB_OK)
		return NULL;
	if (*start != 0)
		dom_hubbub_parser_parse_chunk(p, (const uint8_t *)start,
				strlen(start));
	dom_hubbub_parser_parse_chunk(p, (const uint8_t *)s, length);
	dom_hubbub_parser_completed(p);
	dom_hubbub_parser_destroy(p);
	dom_document_set_quirks_mode((dom_document *)doc, mode);

	for (n = host_first(H(fragment)); n != NULL && host_type(n) !=
			DOM_ELEMENT_NODE; n = host_next(n))
		;
	if (n != NULL && *start != 0) {
		n = host_first(n);
		n = n != NULL ? host_next(n) : NULL;
		if (n != NULL && start[strlen("<html><head></head><body>")] !=
				0)
			n = host_first(n);
	}
	*container = n;
	return H(fragment);
}

/** Look for an element with an id below a node. */
static struct dom_node *find_id(struct dom_node *n, const char *id,
		size_t length)
{
	struct dom_node *found;
	dom_string *s;

	for (; n != NULL; n = dom_script_next(n)) {
		if (dom_script_type(n) != DOM_ELEMENT_NODE)
			continue;
		s = dom_script_attribute((dom_element *)n, "id", 2);
		if (s != NULL && dom_string_byte_length(s) == length &&
				memcmp(dom_string_data(s), id, length) == 0)
			return n;
		found = find_id(dom_script_first(n), id, length);
		if (found != NULL)
			return found;
	}
	return NULL;
}

bool host_name_used(bool attribute, const char *name, size_t length)
{
	return dom_script_name_used(attribute ? DOM_SCRIPT_NAMES :
			DOM_SCRIPT_ELEMENTS, name, length);
}

struct host_node *host_by_id(struct host_node *doc, const char *id,
		size_t length)
{
	dom_element *found = NULL;
	dom_string *s;

	if (length > 0 && dom_script_type(N(doc)) == DOM_DOCUMENT_NODE) {
		s = text(id, length);
		dom_document_get_element_by_id((dom_document *) doc, s,
				&found);
		drop(s);
		if (found != NULL)
			dom_node_unref(found);
		return H(found);
	}
	return length == 0 ? NULL : H(find_id(dom_script_first(N(doc)), id,
			length));
}

/** Get the type of an HTML element. */
static dom_html_element_type tag_of(struct host_node *n)
{
	dom_html_element_type tag = DOM_HTML_ELEMENT_TYPE__UNKNOWN;

	if (host_type(n) == DOM_ELEMENT_NODE)
		dom_html_element_get_tag_type(N(n), &tag);
	return tag;
}

bool host_form_get(struct host_node *n, char what, struct host_text *out)
{
	dom_string *s = NULL;
	bool on = false;

	switch (tag_of(n)) {
	case DOM_HTML_ELEMENT_TYPE_INPUT:
		if (what == 'v') {
			dom_html_input_element_get_value(
					(dom_html_input_element *)n, &s);
			return give(s, out);
		}
		dom_html_input_element_get_checked(
				(dom_html_input_element *)n, &on);
		return on;
	case DOM_HTML_ELEMENT_TYPE_TEXTAREA:
		dom_html_text_area_element_get_value(
				(dom_html_text_area_element *)n, &s);
		return give(s, out);
	case DOM_HTML_ELEMENT_TYPE_OPTION:
		dom_html_option_element_get_selected(
				(dom_html_option_element *)n, &on);
		return on;
	default:
		return false;
	}
}

bool host_form_set(struct host_node *n, char what, const char *s,
		size_t length)
{
	html_content *c = host_content(n);
	struct form_control *control;
	struct box *box;
	dom_string *t;

	switch (tag_of(n)) {
	case DOM_HTML_ELEMENT_TYPE_INPUT:
		if (what == 'v') {
			t = s != NULL ? text(s, length) : NULL;
			dom_html_input_element_set_value(
					(dom_html_input_element *)n, t);
			drop(t);
		} else {
			dom_html_input_element_set_checked(
					(dom_html_input_element *)n,
					length != 0);
		}
		break;
	case DOM_HTML_ELEMENT_TYPE_TEXTAREA:
		t = text(s, length);
		dom_html_text_area_element_set_value(
				(dom_html_text_area_element *)n, t);
		drop(t);
		break;
	case DOM_HTML_ELEMENT_TYPE_OPTION:
		dom_html_option_element_set_selected(
				(dom_html_option_element *)n, length != 0);
		break;
	default:
		return false;
	}
	if (c == NULL)
		return true;
	box = box_for_node(N(n));
	control = box != NULL ? box->gadget : NULL;
	if (control != NULL && what == 'v') {
		form_gadget_sync_with_dom(control);
		html_value_changed(c, N(n));
	} else {
		if (control != NULL && what == 'c')
			control->selected = length != 0;
		html_styles_changed(c, N(n));
		html_dirty(c);
	}
	return true;
}

bool host_quirks(struct host_node *doc)
{
	dom_document_quirks_mode mode = DOM_DOCUMENT_QUIRKS_MODE_NONE;

	dom_document_get_quirks_mode((dom_document *)doc, &mode);
	return mode == DOM_DOCUMENT_QUIRKS_MODE_FULL;
}

const char *host_content_type(html_content *c)
{
	const char *type = c == NULL || c->xml == false ? "text/html" :
			lwc_string_data(c->base.mime_type);

	return strcmp(type, HTML_SVG_TYPE) == 0 ? "image/svg+xml" : type;
}

int host_font_state(html_content *c, const char *url)
{
	if (c == NULL)
		return 0;
	html_flush(c);
	return html_fonts_state(c, url);
}

bool host_fonts_loading(html_content *c)
{
	if (c == NULL)
		return false;
	html_flush(c);
	return html_fonts_loading(c);
}

bool host_has_templates(html_content *c)
{
	return c != NULL && c->has_templates;
}

bool host_parsing(html_content *c)
{
	return c != NULL && c->parser != NULL && c->parse_completed == false &&
			c->running_script != NULL;
}

void host_modules_loading(html_content *c, bool loading)
{
	if (c == NULL)
		return;
	c->modules_loading = loading;
	if (loading == false)
		html_check_load(c);
}

bool host_write(html_content *c, const char *s, size_t length)
{
	if (host_parsing(c) == false)
		return false;
	dom_hubbub_parser_insert_chunk(c->parser, (const uint8_t *)s, length);
	return true;
}

html_content *host_content(struct host_node *n)
{
	html_content *c = NULL;

	dom_node_get_user_data(dom_script_owner(N(n)),
			corestring_dom___ns_key_html_content_data, &c);
	return c;
}

struct host_node *host_content_document(html_content *c)
{
	return H(c->document);
}

/** Get the window that shows a page or loads it, or NULL. */
static struct browser_window *window_of(html_content *c)
{
	return c->bw != NULL || c->jsthread == NULL ? c->bw :
			js_thread_window(c->jsthread);
}

void host_flush(struct host_node *n)
{
	html_content *c = host_content(n), *outer;
	struct browser_window *bw;
	struct box *box;

	if (c == NULL || c->observed)
		return;
	bw = window_of(c);
	if (bw != NULL && bw->parent != NULL && bw->node != NULL) {
		host_flush(H(bw->node));
		bw = window_of(c);
	}
	if (bw != NULL && bw->parent != NULL && bw->node != NULL) {
		outer = host_content(H(bw->node));
		box = outer != NULL && outer->early_layout ?
				box_for_node(bw->node) : NULL;
		if (box != NULL && browser_window_fit_frame(bw, box) &&
				c->early_layout)
			html_dirty(c);
	}
	html_flush(c);
}

/**
 * Get the area of an inline box that has several lines.
 *
 * \param box  start of the inline box
 * \param out  place and size, updated
 */
static void inline_lines(const struct box *box, int out[4])
{
	const struct box *b;
	int left = box->x, right = box->x;

	for (b = box->next; b != NULL && b != box->inline_end; b = b->next) {
		if (b->type != BOX_TEXT && b->type != BOX_INLINE_BLOCK &&
				b->type != BOX_INLINE_FLEX)
			continue;
		left = min(left, b->x);
		right = max(right, b->x + b->width);
	}
	out[0] += left - box->x;
	out[2] = right - left;
	out[3] = box->inline_end->y - box->y + box->padding[TOP] +
			box->height + box->padding[BOTTOM];
}

/* exported function documented in host.h */
bool host_is_skipped(struct host_node *n)
{
	struct box *box;

	host_flush(n);
	box = box_for_node(N(n));
	while (box != NULL && (box = box->parent) != NULL)
		if (layout_contain_hides(box))
			return true;
	return false;
}

/** Get how far a page is scrolled. */
static void page_scroll(html_content *c, struct browser_window *bw, int *x,
		int *y)
{
	if (c != NULL && c->base.status == CONTENT_STATUS_LOADING) {
		*x = c->early_x;
		*y = c->early_y;
	} else
		browser_window_scroll_position(bw, x, y);
}

/** Get what host_rect() gives, from the last layout. */
static bool rect_of(struct host_node *n, int out[24])
{
	struct box *box, *b;
	html_content *c = host_content(n);
	int x, y, i, sx = 0, sy = 0, area[4];
	enum box_side start[2];

	memset(out, 0, 24 * sizeof(int));
	box = box_for_node(N(n));
	if (box == NULL || c == NULL || c->had_initial_layout == false)
		return false;
	html_layers_stick(c);
	box_coords(box, &x, &y);
	page_scroll(c, c->bw, &sx, &sy);
	for (b = box; b != NULL; b = b->parent)
		if (b->style != NULL && css_computed_position(b->style) ==
				CSS_POSITION_FIXED &&
				html_transform_above(b) == NULL)
			sx = sy = 0;
	out[0] = x - sx - box->border[LEFT].width;
	out[1] = y - sy - box->border[TOP].width;
	out[2] = box->padding[LEFT] + box->width + box->padding[RIGHT];
	out[3] = box->padding[TOP] + box->height + box->padding[BOTTOM];
	if (box->type == BOX_INLINE && box->inline_end != NULL &&
			box->mode != 0) {
		box_inline_bounds(box, area);
		out[0] += area[0] + box->border[LEFT].width;
		out[1] += area[1] + box->border[TOP].width;
		out[2] = area[2] - box->border[LEFT].width -
				box->border[RIGHT].width;
		out[3] = area[3] - box->border[TOP].width -
				box->border[BOTTOM].width;
	} else if (box->type == BOX_INLINE && box->inline_end != NULL) {
		struct box *last = box->inline_end;
		if (last->y == box->y)
			out[2] = last->x + last->width - box->x +
					last->padding[RIGHT];
		else
			inline_lines(box, out);
	}
	for (i = 0; i < 4; i++) {
		out[4 + i] = box->border[i].width;
		out[8 + i] = box->padding[i];
	}
	out[2] += out[4 + LEFT] + out[4 + RIGHT];
	out[3] += out[4 + TOP] + out[4 + BOTTOM];
	out[22] = box_bar_width(box);
	out[23] = box_bar_height(box);
	out[12] = out[2] - out[4 + LEFT] - out[4 + RIGHT];
	out[13] = out[3] - out[4 + TOP] - out[4 + BOTTOM];
	start[0] = LEFT;
	start[1] = TOP;
	if (box->style != NULL)
		layout_scroll_starts(box, start);
	out[12] = max(out[12], start[0] == RIGHT ? out[12] - box->extent.x0 :
			box->extent.x1) - out[22];
	out[13] = max(out[13], start[1] == BOTTOM ? out[13] - box->extent.y0 :
			box->extent.y1) - out[23];
	out[14] = box_scroll_x(box);
	out[15] = box_scroll_y(box);
	if (box->gadget != NULL && box->gadget->type == GADGET_TEXTAREA) {
		textarea_get_scroll(box->gadget->data.text.ta, &out[14],
				&out[15], &x, &y);
		out[13] = max(y, out[3] - out[4 + TOP] - out[4 + BOTTOM]);
	}
	for (i = 0; i < 4; i++)
		out[18 + i] = lh__non_auto_margin(box, i);
	if (box->transform != NULL) {
		out[16] = box->transform->x;
		out[17] = box->transform->y;
	}
	return true;
}

bool host_rect(struct host_node *n, int out[24])
{
	host_flush(n);
	return rect_of(n, out);
}

double host_moves(html_content *c)
{
	int x, y;

	if (c == NULL)
		return 0;
	if (html_update_waits(c)) {
		if (c->observed_build == c->build)
			return -1;
	} else {
		host_flush(H(c->document));
	}
	c->observed_build = c->build;
	page_scroll(c, c->bw, &x, &y);
	if (x != c->seen_x || y != c->seen_y)
		html_moved();
	c->seen_x = x;
	c->seen_y = y;
	return html_move_count();
}

bool host_is_app(html_content *c)
{
	return c != NULL && (c->bw == NULL || c->bw->parent == NULL) &&
			fetch_resource_is_app(content_get_url(&c->base));
}

bool host_observe(html_content *c, bool on)
{
	if (c == NULL)
		return false;
	c->observed = on;
	return c->dirty || c->relayout;
}

bool host_is_connected(struct host_node *n)
{
	struct host_node *next = n;

	while (next != NULL) {
		n = next;
		next = host_parent(n);
		if (next == NULL)
			next = host_shadow_host(n);
	}
	return host_type(n) == DOM_DOCUMENT_NODE;
}

bool host_may_be_custom(struct host_node *n, const char *name, size_t length)
{
	dom_string *s;
	bool has = false;

	if (host_type(n) != DOM_ELEMENT_NODE)
		return false;
	s = dom_script_name(N(n));
	if (s != NULL && memchr(dom_string_data(s), '-',
			dom_string_byte_length(s)) != NULL && (name == NULL ||
			(dom_string_byte_length(s) >= length &&
			strncasecmp(dom_string_data(s) +
			dom_string_byte_length(s) - length, name, length) ==
			0)))
		return true;
	if (name == NULL && html_has_script_state(N(n), HTML_STATE_UPGRADED))
		return true;
	if (dom_script_name_used(DOM_SCRIPT_NAMES, "is", 2))
		dom_element_has_attribute((dom_element *)n, corestring_dom_is,
				&has);
	return has;
}

/** Get what host_bounds() gives, from the numbers of rect_of(). */
static void bounds_in(struct host_node *n, const int r[24], double out[4])
{
	struct box *box = box_for_node(N(n));
	int i, x, y;

	for (i = 0; i < 4; i++)
		out[i] = r[i] + (i > 1 ? r[i - 2] : 0);
	if ((box->flags & TRANSFORMED) != 0 || html_matrix_above(box) != NULL) {
		box_coords(box, &x, &y);
		x -= r[0] + box->border[LEFT].width;
		y -= r[1] + box->border[TOP].width;
		for (i = 0; i < 4; i++)
			out[i] += i % 2 == 0 ? x : y;
		html_transform_bounds(box, out);
		for (i = 0; i < 4; i++)
			out[i] -= i % 2 == 0 ? x : y;
	}
	out[2] -= out[0];
	out[3] -= out[1];
}

/** Get what host_bounds() gives, from the last layout. */
static bool bounds_of(struct host_node *n, double out[4])
{
	int r[24];

	if (rect_of(n, r) == false)
		return false;
	bounds_in(n, r, out);
	return true;
}

bool host_bounds(struct host_node *n, double out[4])
{
	host_flush(n);
	return bounds_of(n, out);
}

int host_parts(struct host_node *n, double (*out)[4], int size)
{
	struct box *box;
	struct rect clip;
	double whole[4];
	int r[24], i, x, y, x0, y0, count;

	if (host_bounds(n, whole) == false || size < 1)
		return 0;
	memcpy(out[0], whole, sizeof(whole));
	box = box_for_node(N(n));
	if ((box->flags & TRANSFORMED) != 0 || html_matrix_above(box) != NULL)
		return 1;
	if (box->type == BOX_INLINE && box->inline_end != NULL &&
			(box->mode != 0 ? box->inline_end->x != box->x :
			box->inline_end->y != box->y)) {
		count = box_line_parts(box, out, size);
		x = box->border[LEFT].width;
		y = box->border[TOP].width;
		if (box->mode != 0) {
			box_inline_bounds(box, r);
			x = -r[0];
			y = -r[1];
		}
		for (i = 0; i < count; i++) {
			out[i][0] += whole[0] + x;
			out[i][1] += whole[1] + y;
		}
		return count;
	}
	if (box->type == BOX_INLINE || rect_of(n, r) == false)
		return 1;
	box_coords(box, &x0, &y0);
	for (i = 0, count = 1; i < count && i < size; i++) {
		x = x0;
		y = y0;
		count = box_parts(box, i, &x, &y, &clip);
		if (count < 2)
			return 1;
		out[i][0] = whole[0] + x - x0;
		out[i][1] = max(y - box->border[TOP].width, clip.y0) - y0 +
				box->border[TOP].width + whole[1];
		out[i][2] = r[2];
		out[i][3] = min(y - box->border[TOP].width + r[3], clip.y1) -
				max(y - box->border[TOP].width, clip.y0);
	}
	return min(count, size);
}

void host_dirty(struct html_content *c)
{
	html_dirty(c);
}

/** Get the width or the height of the view of a page. */
static int bw_width(html_content *c, struct browser_window *bw, bool width)
{
	int w, h, x, y;

	host_window_size(c, bw, &w, &h, &x, &y);
	return width ? w : h;
}

void host_scroll_to(struct host_node *n, html_content *c,
		struct browser_window *bw, int x, int y)
{
	struct box *box;
	struct rect rect = { x, y, x, y };

	if (n == NULL) {
		if (c != NULL)
			html_flush(c);
		if (c != NULL && c->base.status == CONTENT_STATUS_LOADING) {
			c->early_x = max(0, min(x, c->base.width -
					bw_width(c, bw, true)));
			c->early_y = max(0, min(y, c->base.height -
					bw_width(c, bw, false)));
		} else if (bw != NULL)
			browser_window_set_scroll(bw, &rect);
		return;
	}
	host_flush(n);
	box = box_for_node(N(n));
	if (box != NULL && box_set_scroll(box, x, y)) {
		html_moved();
		html__redraw_a_box(host_content(n), box);
		html_scroll_note(host_content(n), N(n));
	}
}

/** Get the element that a box, or a text in a block, belongs to. */
static struct dom_node *hit_element(const struct box *box)
{
	struct dom_node *n = box_element(box);

	while (n == NULL && box->parent != NULL && (box->type == BOX_TEXT ||
			box->type == BOX_INLINE_CONTAINER)) {
		box = box->parent;
		n = box_element(box);
	}
	return n;
}

int host_hits(html_content *c, int x, int y, struct host_node **out, int most)
{
	struct box *hits[256];
	struct dom_node *n;
	int sx, sy, i, k, size, count = 0;

	html_flush(c);
	if (c->layout == NULL || c->had_initial_layout == false)
		return 0;
	page_scroll(c, c->bw, &sx, &sy);
	size = html_hits(c, x + sx, y + sy, hits, 256);
	for (i = 0; i < size && count < most; i++) {
		n = hit_element(hits[i]);
		for (k = 0; k < count && out[k] != H(n); k++)
			;
		if (n != NULL && k == count)
			out[count++] = H(n);
	}
	return count;
}

/** Whether a box cuts what is in it, apart from the root of the page. */
static bool is_cutter(const struct box *b)
{
	return b->style != NULL && b->parent != NULL &&
			b->parent->parent != NULL && b->type != BOX_INLINE &&
			(box_overflow_x(b) != CSS_OVERFLOW_VISIBLE ||
			box_overflow_y(b) != CSS_OVERFLOW_VISIBLE);
}

/** Get the area inside of the borders of the box of an element. */
static bool inner_bounds(struct host_node *n, double out[4])
{
	int r[24];

	if (rect_of(n, r) == false)
		return false;
	bounds_in(n, r, out);
	out[0] += r[4 + LEFT];
	out[1] += r[4 + TOP];
	out[2] += out[0] - r[4 + LEFT] - r[4 + RIGHT] - r[22];
	out[3] += out[1] - r[4 + TOP] - r[4 + BOTTOM] - r[23];
	return true;
}

int host_seen(struct host_node *n, struct host_node *root,
		const double margin[8], double out[12])
{
	enum css_position_e pos, next;
	struct dom_node *e;
	struct box *b;
	double in[4], frame[4], more, size;
	int i, top = 0;

	if (host_bounds(n, out) == false)
		return 0;
	out[2] += out[0];
	out[3] += out[1];
	out[4] = out[5] = -HUGE_VAL;
	out[6] = out[7] = HUGE_VAL;
	if (root != NULL) {
		b = box_for_node(N(root));
		if (b == NULL || bounds_of(root, out + 8) == false)
			return 1;
		out[10] += out[8];
		out[11] += out[9];
		if (is_cutter(b))
			inner_bounds(root, out + 8);
	}
	b = box_for_node(N(n));
	pos = b->style == NULL ? CSS_POSITION_STATIC :
			css_computed_position(b->style);
	for (b = b->parent; b != NULL; b = b->parent) {
		next = b->style == NULL || b->type == BOX_TEXT ?
				CSS_POSITION_STATIC :
				css_computed_position(b->style);
		if (html_box_holds_all(b) == false && (pos ==
				CSS_POSITION_FIXED || (pos ==
				CSS_POSITION_ABSOLUTE && next ==
				CSS_POSITION_STATIC)))
			continue;
		e = box_element(b);
		if (root != NULL && e == N(root)) {
			top = 1;
			break;
		}
		if (e != NULL && is_cutter(b) && inner_bounds(H(e), in)) {
			for (i = 0; i < 4; i++) {
				size = i % 2 == 0 ? in[3] - in[1] :
						in[2] - in[0];
				more = margin[4 + i] != 0 ? size * margin[i] /
						100 : margin[i];
				if (box_overflow_x(b) == CSS_OVERFLOW_CLIP)
					more = 0;
				frame[(i + 1) % 4] = more;
			}
			for (i = 0; i < 2; i++) {
				out[4 + i] = max(out[4 + i], in[i] -
						frame[i]);
				out[6 + i] = min(out[6 + i], in[2 + i] +
						frame[2 + i]);
			}
		}
		pos = next;
	}
	return root == NULL || top == 1 ? 2 : 1;
}

/** Compute the style of an element that may have no box. */
static css_select_results *style_of(html_content *c, struct dom_node *n,
		const css_computed_style **root)
{
	struct dom_node *parent = dom_script_shown_parent(n);
	css_select_results *above = NULL, *own;
	const css_computed_style *parent_style = NULL;

	if (parent != NULL && dom_script_type(parent) == DOM_ELEMENT_NODE) {
		above = style_of(c, parent, root);
		if (above != NULL)
			parent_style = above->styles[CSS_PSEUDO_ELEMENT_NONE];
	}
	own = box_get_style(c, parent_style, *root != NULL ? *root :
			parent_style, n);
	if (*root == NULL && own != NULL)
		*root = own->styles[CSS_PSEUDO_ELEMENT_NONE];
	if (above != NULL && above->styles[CSS_PSEUDO_ELEMENT_NONE] != *root)
		css_select_results_destroy(above);
	return own;
}

/** Write the values that depend on the layout. */
static void dump_used(FILE *f, html_content *c, struct box *box,
		const css_computed_style *style)
{
	int width = 0, height = 0;

	if (box != NULL && c->had_initial_layout) {
		width = box->border[LEFT].width + box->padding[LEFT] +
				box->width + box->padding[RIGHT] +
				box->border[RIGHT].width;
		height = box->border[TOP].width + box->padding[TOP] +
				box->height + box->padding[BOTTOM] +
				box->border[BOTTOM].width;
		if (box->tracks != NULL && lh__box_is_grid(box))
			layout_grid_dump(f, box, c);
	}
	if (box != NULL && (box->flags & FLEX_ITEM) != 0 &&
			lh__box_is_absolute(box) == false) {
		if (css_computed_min_is_auto(style, false))
			fprintf(f, " min-width: auto");
		if (css_computed_min_is_auto(style, true))
			fprintf(f, " min-height: auto");
	}
	html_transform_dump(f, style, &c->unit_len_ctx, width, height);
}

/** Get the up to date styles of an element, or NULL. */
static css_select_results *styles_now(struct host_node *n)
{
	html_content *c = host_content(n);
	css_select_results *own;
	const css_computed_style *root = NULL;
	bool early;

	if (c == NULL)
		return NULL;
	host_flush(n);
	early = html_prepare_styles(c);
	if (c->select_ctx == NULL)
		return NULL;
	own = style_of(c, N(n), &root);
	if (early) {
		css_select_ctx_destroy(c->select_ctx);
		c->select_ctx = NULL;
		html_css_free_old_sheets(c);
	}
	return own;
}

/** Choose the style of an element or of its pseudo element. */
static const css_computed_style *pick_style(css_select_results *own,
		const char *pseudo)
{
	int which = CSS_PSEUDO_ELEMENT_NONE;

	if (pseudo != NULL && strstr(pseudo, "before") != NULL)
		which = CSS_PSEUDO_ELEMENT_BEFORE;
	else if (pseudo != NULL && strstr(pseudo, "after") != NULL)
		which = CSS_PSEUDO_ELEMENT_AFTER;
	else if (pseudo != NULL && strstr(pseudo, "marker") != NULL)
		which = CSS_PSEUDO_ELEMENT_MARKER;
	else if (pseudo != NULL && strstr(pseudo, "placeholder") != NULL)
		which = CSS_PSEUDO_ELEMENT_PLACEHOLDER;
	else if (pseudo != NULL && strstr(pseudo, "first-letter") != NULL)
		which = CSS_PSEUDO_ELEMENT_FIRST_LETTER;
	else if (pseudo != NULL && strstr(pseudo, "first-line") != NULL)
		which = CSS_PSEUDO_ELEMENT_FIRST_LINE;
	return own->styles[which] != NULL ? own->styles[which] :
			own->styles[CSS_PSEUDO_ELEMENT_NONE];
}

/**
 * Get the style of a pseudo element that no rule is for, or of the first letter
 * or line of a flex or grid container, which has none.
 *
 * \return a new style, or NULL if the pseudo element has a style
 */
static css_computed_style *blank_style(html_content *c,
		css_select_results *own, const char *pseudo)
{
	const css_computed_style *style = own->styles[CSS_PSEUDO_ELEMENT_NONE];
	uint8_t display = css_computed_display_static(style);
	bool first = pseudo != NULL && strstr(pseudo, "first-l") != NULL;
	nscss_select_ctx ctx = { 0 };

	if (pseudo == NULL || c == NULL || (first == false &&
			strstr(pseudo, "before") == NULL &&
			strstr(pseudo, "after") == NULL &&
			strstr(pseudo, "marker") == NULL))
		return NULL;
	if (pick_style(own, pseudo) != style && (first == false ||
			(display != CSS_DISPLAY_FLEX &&
			display != CSS_DISPLAY_INLINE_FLEX &&
			display != CSS_DISPLAY_GRID &&
			display != CSS_DISPLAY_INLINE_GRID)))
		return NULL;
	ctx.ctx = c->select_ctx;
	ctx.quirks = c->quirks == DOM_DOCUMENT_QUIRKS_MODE_FULL;
	ctx.base_url = c->base_url;
	ctx.universal = c->universal;
	return nscss_get_blank_style(&ctx, &c->unit_len_ctx, style);
}

/** Write the animation and transition properties that are set. */
static void dump_animation(FILE *f, const css_computed_style *style)
{
	static const char *const names[] = {
		"animation-name", "animation-duration", "animation-delay",
		"animation-timing-function", "animation-iteration-count",
		"animation-direction", "animation-fill-mode",
		"animation-play-state", "animation-composition",
		"transition-property", "transition-duration",
		"transition-delay", "transition-timing-function",
		"transition-behavior"
	};
	lwc_string *value;
	size_t i;

	for (i = 0; i < sizeof(names) / sizeof(names[0]); i++) {
		value = css_computed_animation(style, names[i]);
		if (value != NULL)
			fprintf(f, " %s: %.*s", names[i],
					(int)lwc_string_length(value),
					lwc_string_data(value));
	}
}

/** Tell if an element is a table or a cell. */
static bool is_table_part(dom_node *n)
{
	dom_html_element_type tag;

	return dom_html_element_get_tag_type(n, &tag) == DOM_NO_ERR &&
			(tag == DOM_HTML_ELEMENT_TYPE_TABLE ||
			tag == DOM_HTML_ELEMENT_TYPE_TD ||
			tag == DOM_HTML_ELEMENT_TYPE_TH);
}

/** Text of a style that was written before. */
struct style_text {
	css_computed_style *style;	/**< the style, or NULL */
	css_computed_style *root;	/**< style for rem, or NULL */
	css_unit_ctx unit;		/**< sizes the text was made with */
	uint32_t fonts;			/**< fonts it was made with */
	char *text;			/**< the text */
	size_t length;			/**< its length */
};

/** Number of styles whose text is kept */
#define STYLE_TEXTS 64

/**
 * Get what a style says as text, which is kept for the next time.
 *
 * A style does not change once it is made, and those that are remembered are
 * kept, so the same address is the same style.
 *
 * \return the text, or NULL if there is no memory
 */
static const struct style_text *text_of_style(const css_computed_style *style,
		const css_unit_ctx *unit)
{
	static struct style_text texts[STYLE_TEXTS];
	struct style_text *t = &texts[((uintptr_t) style >> 4) % STYLE_TEXTS];
	FILE *part;

	if (t->style != style || t->fonts != html_fonts_serial() ||
			memcmp(&t->unit, unit, sizeof(*unit)) != 0) {
		if (t->style != NULL)
			css_computed_style_destroy(t->style);
		if (t->root != NULL)
			css_computed_style_destroy(t->root);
		free(t->text);
		memset(t, 0, sizeof(*t));
		part = open_memstream(&t->text, &t->length);
		if (part == NULL)
			return NULL;
		nscss_dump_computed_style(part, style, unit);
		css_value_dump(part, style, unit);
		dump_animation(part, style);
		if (fclose(part) != 0) {
			free(t->text);
			t->text = NULL;
			return NULL;
		}
		t->style = css_computed_style_ref(
				(css_computed_style *) style);
		if (unit->root_style != NULL)
			t->root = css_computed_style_ref((css_computed_style *)
					unit->root_style);
		memcpy(&t->unit, unit, sizeof(*unit));
		t->fonts = html_fonts_serial();
	}
	return t;
}

bool host_style_word(struct host_node *n, const char *name, char *word,
		size_t size)
{
	css_select_results *own = styles_now(n);
	html_content *c = host_content(n);
	const struct style_text *t;
	size_t length = strlen(name), count;
	const char *at;
	bool found = false;

	if (own == NULL)
		return false;
	t = text_of_style(own->styles[CSS_PSEUDO_ELEMENT_NONE],
			&c->unit_len_ctx);
	for (at = t != NULL ? strstr(t->text, name) : NULL; at != NULL;
			at = strstr(at + length, name)) {
		if ((at != t->text && at[-1] != ' ') || at[length] != ':' ||
				at[length + 1] != ' ')
			continue;
		at += length + 2;
		count = strcspn(at, " }");
		found = count > 0 && count < size;
		if (found) {
			memcpy(word, at, count);
			word[count] = '\0';
		}
		length = 0;
		break;
	}
	css_select_results_destroy(own);
	return found;
}

struct host_node *host_offset_parent(struct host_node *n,
		struct host_node *body)
{
	struct box *box;
	dom_node *p;
	uint8_t own, position;

	host_flush(n);
	box = box_for_node(N(n));
	if (box == NULL || box->style == NULL)
		return NULL;
	own = css_computed_position(box->style);
	for (p = dom_script_parent(N(n)); p != NULL &&
			dom_script_type(p) == DOM_ELEMENT_NODE;
			p = dom_script_parent(p)) {
		box = box_for_node(p);
		position = box != NULL && box->style != NULL ?
				css_computed_position(box->style) :
				CSS_POSITION_STATIC;
		if (box != NULL && box->style != NULL &&
				html_box_holds_all(box))
			return H(p);
		if (own == CSS_POSITION_FIXED)
			continue;
		if (H(p) == body || position != CSS_POSITION_STATIC ||
				(own == CSS_POSITION_STATIC &&
				is_table_part(p)))
			return H(p);
	}
	return NULL;
}

bool host_style(struct host_node *n, const char *pseudo,
		struct host_text *out)
{
	css_select_results *own = styles_now(n);
	html_content *c = host_content(n);
	const css_computed_style *style;
	const struct style_text *t;
	css_computed_style *blank;
	char *data = NULL;
	size_t length = 0;
	FILE *f;

	if (own == NULL)
		return false;
	blank = blank_style(c, own, pseudo);
	style = blank != NULL ? blank : pick_style(own, pseudo);
	f = open_memstream(&data, &length);
	if (f != NULL) {
		t = text_of_style(style, &c->unit_len_ctx);
		if (t != NULL)
			fwrite(t->text, 1, t->length, f);
		dump_used(f, c, style ==
				own->styles[CSS_PSEUDO_ELEMENT_NONE] ?
				box_for_node(N(n)) : NULL, style);
		html_svg_dump(f, N(n), style);
		fclose(f);
	}
	if (blank != NULL)
		css_computed_style_destroy(blank);
	css_select_results_destroy(own);
	return give_heap(data, length, out);
}

bool host_valid_value(const char *value, size_t length)
{
	return css_stylesheet_valid_value(value, length);
}

int host_media(struct html_content *c, const char *query, size_t length)
{
	if (css_media_is_valid(query, length) == false)
		return 2;
	if (c != NULL && c->document != NULL && c->bw != NULL &&
			c->bw->parent != NULL)
		host_flush(H(c->document));
	return c != NULL && css_media_matches(query, length, &c->unit_len_ctx,
			&c->media);
}

/** Get an empty style sheet, for its settings. */
static css_stylesheet *empty_sheet(void)
{
	static css_stylesheet *sheet;

	if (sheet == NULL)
		sheet = nscss_create_sheet((const uint8_t *) "", 0, "UTF-8",
				"about:blank", false);
	return sheet;
}

int host_check_type(const char *syntax, size_t length, const char *value,
		size_t value_length)
{
	css_stylesheet *sheet = empty_sheet();
	css_error error;

	if (sheet == NULL)
		return 1;
	error = css_stylesheet_check_type(sheet, syntax, length, value,
			value_length);
	return error == CSS_OK ? 0 : error == CSS_INVALID ? 1 : 2;
}

bool host_supports(const char *condition, size_t length)
{
	css_stylesheet *sheet = empty_sheet();

	return sheet != NULL && css_stylesheet_supports(sheet, condition,
			length);
}

bool host_custom_property(struct host_node *n, const char *pseudo,
		const char *name, size_t length, struct host_text *out)
{
	css_select_results *own = styles_now(n);
	lwc_string *key, *value;
	char *copy = NULL;

	if (own == NULL)
		return false;
	if (lwc_intern_string(name, length, &key) == lwc_error_ok) {
		value = css_computed_custom_property(pick_style(own, pseudo),
				key);
		lwc_string_unref(key);
		if (value != NULL) {
			length = lwc_string_length(value);
			copy = malloc(length + 1);
			if (copy != NULL) {
				memcpy(copy, lwc_string_data(value), length);
				copy[length] = '\0';
			}
		}
	}
	css_select_results_destroy(own);
	return copy != NULL && give_heap(copy, length, out);
}

void host_set_sheet(struct host_node *n, const char *css, size_t length)
{
	html_content *c = host_content(n);
	dom_string *old = NULL;

	if (c == NULL)
		return;
	dom_node_set_user_data(N(n), corestring_dom___ns_key_sheet_text,
			css == NULL ? NULL : text(css, length), NULL, &old);
	drop(old);
	html_css_update_style(c, N(n));
	html_dirty(c);
}

unsigned int host_sheet_serial(struct host_node *n)
{
	html_content *c = host_content(n);

	return c == NULL ? 0 : html_css_sheet_serial(c, N(n));
}

void host_enable_link(struct host_node *n)
{
	html_content *c = host_content(n);

	if (c != NULL)
		html_css_enable_link(c, N(n));
}

const char *host_sheet_text(struct host_node *n, const unsigned int *path,
		unsigned int depth, size_t *size, const char **url)
{
	html_content *c = host_content(n);

	return c == NULL ? NULL : html_css_sheet_text(c, N(n), path, depth,
			size, url);
}

bool host_adopt_sheet(struct host_node *root, unsigned int index,
		unsigned int id, const char *css, size_t length)
{
	html_content *c = host_content(root);

	if (c == NULL)
		return true;
	if (html_css_adopt_sheet(c, dom_script_type(N(root)) ==
			DOM_DOCUMENT_NODE ? NULL : N(root), index, id, css,
			length) == false)
		return false;
	html_dirty(c);
	return true;
}

void host_focus(struct host_node *n)
{
	struct box *box;
	html_content *c = host_content(n);

	host_flush(n);
	box = box_for_node(N(n));
	if (c == NULL)
		return;
	if (box != NULL && box->gadget != NULL &&
			(box->gadget->type == GADGET_TEXTBOX ||
			box->gadget->type == GADGET_PASSWORD ||
			box->gadget->type == GADGET_TEXTAREA))
		textarea_restore_caret(box->gadget->data.text.ta);
	else if (c->focus_type == HTML_FOCUS_TEXTAREA)
		textarea_set_caret(c->focus_owner.textarea->gadget->
				data.text.ta, -1);
}

/** Get the distance from places in the window to places on the page. */
static bool page_shift(struct host_node *n, int *dx, int *dy)
{
	struct box *box;
	dom_node *p;
	int r[24];

	host_flush(n);
	for (p = N(n); p != NULL; p = dom_script_parent(p)) {
		box = box_for_node(p);
		if (dom_script_type(p) != DOM_ELEMENT_NODE || box == NULL ||
				rect_of(H(p), r) == false)
			continue;
		box_coords(box, dx, dy);
		*dx -= box->border[LEFT].width + r[0];
		*dy -= box->border[TOP].width + r[1];
		return true;
	}
	return false;
}

int host_text_rects(struct host_node *n, unsigned int from, unsigned int to,
		int (*out)[4], int size)
{
	html_content *c = host_content(n);
	int i, count, dx, dy;

	host_flush(n);
	if (c == NULL || page_shift(n, &dx, &dy) == false)
		return 0;
	count = html_text_rects(c, N(n), from, to, out, size);
	for (i = 0; i < count; i++) {
		out[i][0] -= dx;
		out[i][1] -= dy;
	}
	return count;
}

struct host_node *host_text_at(struct host_node *root, int x, int y,
		unsigned int *at)
{
	html_content *c = host_content(root);
	int dx, dy;

	host_flush(root);
	if (c == NULL || page_shift(root, &dx, &dy) == false)
		return NULL;
	return H(html_text_at(c, N(root), x + dx, y + dy, at));
}

void host_caret(html_content *c, struct host_node *n, unsigned int at)
{
	if (n != NULL)
		host_flush(n);
	html_caret_set(c, n != NULL ? N(n) : NULL, at);
}

char *host_clipboard(const char *text, size_t *length)
{
	char *data = NULL;

	if (text != NULL)
		guit->clipboard->set(text, *length, NULL, 0);
	else
		guit->clipboard->get(&data, length);
	return data;
}

void host_note_focus(html_content *c, struct host_node *n)
{
	html_set_focus_node(c, n != NULL ? N(n) : NULL);
}

int host_state_find(const char *name, size_t length)
{
	return html_state_find(name, length);
}

bool host_has_state(struct host_node *n, int state, const char *value,
		size_t length)
{
	return html_node_has_state(N(n), state, value, length, false);
}

void host_set_state(struct host_node *n, unsigned int state, bool on)
{
	html_content *c = host_content(n);

	html_set_script_state(N(n), state, on);
	if (c == NULL)
		return;
	html_styles_changed(c, N(n));
	html_dirty(c);
}

bool host_has_language(struct host_node *n, const char *ranges, size_t length)
{
	return html_node_has_language(N(n), ranges, length);
}

bool host_is_disabled(struct host_node *n)
{
	return html_node_is_disabled(N(n));
}

bool host_can_be_disabled(struct host_node *n)
{
	return html_node_can_be_disabled(N(n));
}

bool host_attribute_is_caseless(struct host_node *n, const char *name,
		size_t length)
{
	return html_attribute_is_caseless(N(n), name, length);
}

bool host_is_hover(struct host_node *n)
{
	return html_node_is_hover(N(n), false);
}

bool host_is_focus(struct host_node *n)
{
	return html_node_is_focus(N(n), false);
}

struct host_node *host_running_script(html_content *c)
{
	return H(c->running_script);
}

void host_no_script(struct host_node *n)
{
	void *old = NULL;

	dom_node_set_user_data(N(n), corestring_dom___ns_key_script_done,
			(void *)1, NULL, &old);
}

void host_page_size(html_content *c, int size[2])
{
	bool known = c != NULL && c->had_initial_layout;

	size[0] = known ? c->base.width : 0;
	size[1] = known ? c->base.height : 0;
}

void host_window_size(html_content *c, struct browser_window *bw, int *w,
		int *h, int *sx, int *sy)
{
	*w = 800;
	*h = 600;
	*sx = *sy = 0;
	if (bw == NULL)
		return;
	if (bw->window != NULL) {
		browser_window_get_dimensions(bw, w, h);
		*w /= browser_window_get_scale(bw);
		*h /= browser_window_get_scale(bw);
	} else {
		*w = bw->width;
		*h = bw->height;
	}
	page_scroll(c, bw, sx, sy);
}

int host_bar_size(struct browser_window *bw)
{
	return browser_window_bar_size(bw);
}

bool host_url(html_content *c, struct browser_window *bw,
		struct host_text *out)
{
	char *s;
	size_t length;

	if (c == NULL)
		return false;
	if (c->script_url != NULL)
		return give_heap(strdup(nsurl_access(c->script_url)),
				strlen(nsurl_access(c->script_url)), out);
	if (c->bw != NULL)
		bw = c->bw;
	if (bw != NULL && bw->frag_id != NULL) {
		nsurl *full = NULL;
		if (nsurl_refragment(content_get_url(&c->base), bw->frag_id,
				&full) == NSERROR_OK) {
			nsurl_get(full, NSURL_WITH_FRAGMENT, &s, &length);
			nsurl_unref(full);
			return give_heap(s, length, out);
		}
	}
	if (nsurl_get(content_get_url(&c->base), NSURL_WITH_FRAGMENT, &s,
			&length) != NSERROR_OK)
		return false;
	return give_heap(s, length, out);
}

bool host_join(html_content *c, const char *base, const char *url,
		struct host_text *out)
{
	nsurl *b = NULL, *result = NULL;
	char *s = NULL;
	size_t length = 0;

	if (base != NULL && *base != 0) {
		if (nsurl_create(base, &b) != NSERROR_OK)
			return false;
	} else if (c != NULL) {
		b = nsurl_ref(c->base_url);
	} else if (nsurl_create("about:blank", &b) != NSERROR_OK) {
		return false;
	}
	if (nsurl_join(b, url, &result) == NSERROR_OK) {
		nsurl_get(result, NSURL_WITH_FRAGMENT, &s, &length);
		nsurl_unref(result);
	}
	nsurl_unref(b);
	return give_heap(s, length, out);
}

/** A page change that waits for the running script to end. */
struct navigation {
	struct browser_window *bw;
	nsurl *url;
	nsurl *referrer;
	char *post;
	struct navigation *next;
};

/** Page changes that wait. */
static struct navigation *navigations;

/** Change the page. */
static void navigate_now(void *pw)
{
	struct navigation *nav = pw, **p;

	for (p = &navigations; *p != NULL; p = &(*p)->next) {
		if (*p == nav) {
			*p = nav->next;
			break;
		}
	}
	if (nav->bw != NULL)
		browser_window_navigate(nav->bw, nav->url, nav->referrer,
				BW_NAVIGATE_HISTORY, nav->post, NULL,
				nav->bw->parent != NULL ?
				nav->bw->parent->current_content : NULL);
	nsurl_unref(nav->url);
	if (nav->referrer != NULL)
		nsurl_unref(nav->referrer);
	free(nav->post);
	free(nav);
}

void host_navigate(struct browser_window *bw, html_content *c,
		const char *url, const char *post)
{
	struct navigation *nav, *other;

	if (bw == NULL || strncasecmp(url, "javascript:", 11) == 0)
		return;
	nav = calloc(1, sizeof(*nav));
	if (nav == NULL)
		return;
	if ((c != NULL ? nsurl_join(c->base_url, url, &nav->url) :
			nsurl_create(url, &nav->url)) != NSERROR_OK) {
		free(nav);
		return;
	}
	for (other = navigations; other != NULL; other = other->next)
		if (other->bw == bw)
			other->bw = NULL;
	nav->bw = bw;
	nav->referrer = c != NULL ? nsurl_ref(content_get_url(&c->base)) :
			NULL;
	nav->post = post != NULL ? strdup(post) : NULL;
	nav->next = navigations;
	navigations = nav;
	if (bw->browser_window_type == BROWSER_WINDOW_IFRAME)
		bw->frame_loading = true;
	guit->misc->schedule(0, navigate_now, nav);
}

/** Load the page again. */
static void reload_now(void *pw)
{
	browser_window_reload(pw, false);
}

void host_forget_window(struct browser_window *bw)
{
	struct navigation *nav;

	for (nav = navigations; nav != NULL; nav = nav->next)
		if (nav->bw == bw)
			nav->bw = NULL;
	guit->misc->schedule(-1, reload_now, bw);
}

void host_reload(struct browser_window *bw)
{
	if (bw != NULL)
		guit->misc->schedule(0, reload_now, bw);
}

/** Go one page back. */
static void back_now(void *pw)
{
	browser_window_history_back(pw, false);
}

/** Go one page forward. */
static void forward_now(void *pw)
{
	browser_window_history_forward(pw, false);
}

void host_history(struct browser_window *bw, int delta)
{
	if (bw != NULL)
		guit->misc->schedule(0, delta < 0 ? back_now : forward_now, bw);
}

void host_set_visits(struct browser_window *bw, html_content *c, int back,
		int forward)
{
	if (c == NULL)
		return;
	c->script_back = back;
	c->script_forward = forward;
	if (bw != NULL && bw->window != NULL && c->script_url != NULL)
		guit->window->set_url(bw->window, c->script_url);
}

void host_set_url(struct browser_window *bw, html_content *c, const char *url)
{
	nsurl *next = NULL;

	if (c == NULL || nsurl_join(c->base_url, url, &next) != NSERROR_OK)
		return;
	if (c->script_url != NULL)
		nsurl_unref(c->script_url);
	c->script_url = next;
	if (bw != NULL && bw->window != NULL)
		guit->window->set_url(bw->window, next);
	if (bw != NULL && bw->current_content != NULL &&
			hlcache_handle_get_content(bw->current_content) ==
			(struct content *)c)
		browser_window_history_set_url(bw, next);
}

/** Get the page that holds the frame of a window, which may still load. */
static html_content *page_around(struct browser_window *bw)
{
	struct hlcache_handle *h;

	if (bw == NULL || bw->parent == NULL)
		return NULL;
	if (bw->node != NULL)
		return host_content(H(bw->node));
	h = bw->parent->current_content;
	return h != NULL && content_get_type(h) == CONTENT_HTML ?
			(html_content *)hlcache_handle_get_content(h) : NULL;
}

struct jsthread *host_parent_thread(struct browser_window *bw)
{
	html_content *c = page_around(bw);

	return c != NULL ? c->jsthread : NULL;
}

int host_child_count(struct browser_window *bw)
{
	return bw != NULL ? bw->iframe_count : 0;
}

struct jsthread *host_child_thread(struct browser_window *bw, int place)
{
	struct hlcache_handle *h;

	if (bw == NULL || place < 0 || place >= bw->iframe_count ||
			bw->iframes[place] == NULL)
		return NULL;
	h = bw->iframes[place]->current_content;
	if (h == NULL || content_get_type(h) != CONTENT_HTML)
		return NULL;
	return ((html_content *)hlcache_handle_get_content(h))->jsthread;
}

/** Whether the address of a page is one of a kind, such as "https". */
static bool has_scheme(nsurl *url, const char *name)
{
	size_t length = strlen(name);

	return strncasecmp(nsurl_access(url), name, length) == 0 &&
			nsurl_access(url)[length] == ':';
}

void host_origin(struct browser_window *bw, html_content *c, char *out,
		size_t space)
{
	html_content *around;
	nsurl *url = NULL, *inner = NULL;
	lwc_string *scheme, *host, *port;

	snprintf(out, space, "null");
	while (c != NULL) {
		url = content_get_url(&c->base);
		around = page_around(bw);
		if (has_scheme(url, "about") == false && (around == NULL ||
				bw->node == NULL ||
				has_scheme(url, "data") == false ||
				html_is_written_page(around, bw->node, url) ==
				false))
			break;
		bw = bw != NULL ? bw->parent : NULL;
		c = around;
	}
	if (c == NULL)
		return;
	if (fetch_resource_is_app(url)) {
		snprintf(out, space, "app:");
		return;
	}
	if (has_scheme(url, "file")) {
		snprintf(out, space, "file://");
		return;
	}
	if (has_scheme(url, "blob")) {
		if (nsurl_create(nsurl_access(url) + 5, &inner) != NSERROR_OK)
			return;
		url = inner;
	}
	if (has_scheme(url, "http") || has_scheme(url, "https")) {
		scheme = nsurl_get_component(url, NSURL_SCHEME);
		host = nsurl_get_component(url, NSURL_HOST);
		port = nsurl_get_component(url, NSURL_PORT);
		if (scheme != NULL && host != NULL)
			snprintf(out, space, "%s://%s%s%s",
					lwc_string_data(scheme),
					lwc_string_data(host),
					port != NULL ? ":" : "", port != NULL ?
					lwc_string_data(port) : "");
		if (scheme != NULL)
			lwc_string_unref(scheme);
		if (host != NULL)
			lwc_string_unref(host);
		if (port != NULL)
			lwc_string_unref(port);
	}
	if (inner != NULL)
		nsurl_unref(inner);
}

struct host_node *host_frame_element(struct browser_window *bw)
{
	return bw != NULL ? H(bw->node) : NULL;
}

/** Tell if a frame element shows a blank page. */
static bool is_blank_frame(dom_node *iframe)
{
	dom_string *src = NULL;
	bool has = false, blank;

	dom_element_has_attribute(iframe, corestring_dom_srcdoc, &has);
	if (has)
		return false;
	dom_element_get_attribute(iframe, corestring_dom_src, &src);
	blank = src == NULL || dom_string_byte_length(src) == 0 ||
			strncasecmp(dom_string_data(src), "about:blank",
			11) == 0 || strncasecmp(dom_string_data(src),
			"javascript:", 11) == 0;
	drop(src);
	return blank;
}

/** Get the document that a frame window shows or loads. */
static html_content *frame_content(struct browser_window *bw)
{
	struct hlcache_handle *h = bw->current_content;

	if (h == NULL)
		h = bw->loading_content;
	if (h == NULL || hlcache_handle_get_content(h) == NULL ||
			content_get_type(h) != CONTENT_HTML ||
			((html_content *)hlcache_handle_get_content(h))
			->document == NULL)
		return NULL;
	return (html_content *)hlcache_handle_get_content(h);
}

/** Load the blank page of a new frame at once. */
static void load_blank(struct browser_window *bw)
{
	int i;

	for (i = 0; i < 4 && bw->loading_content != NULL; i++) {
		fetch_poll_scheme(corestring_lwc_about);
		llcache_notify_url(corestring_nsurl_about_blank);
	}
}

/** Find the document shown by an object element. */
static html_content *object_document(html_content *c, dom_node *n)
{
	struct content_html_object *o;

	for (o = c->object_list; o != NULL; o = o->next)
		if (o->box != NULL && o->box->node == n &&
				o->background == false &&
				o->content != NULL &&
				content_get_type(o->content) == CONTENT_HTML &&
				content_get_status(o->content) ==
				CONTENT_STATUS_DONE)
			return (html_content *)hlcache_handle_get_content(
					o->content);
	return NULL;
}

struct jsthread *host_frame_thread(struct host_node *iframe,
		struct host_node **doc)
{
	html_content *c = host_content(iframe), *inner;
	struct browser_window *bw, *parent;
	bool blank;

	*doc = NULL;
	if (c == NULL)
		return NULL;
	parent = c->bw != NULL ? c->bw : js_thread_window(c->jsthread);
	if (parent == NULL)
		return NULL;
	if (tag_of(iframe) == DOM_HTML_ELEMENT_TYPE_OBJECT ||
			tag_of(iframe) == DOM_HTML_ELEMENT_TYPE_EMBED) {
		inner = object_document(c, N(iframe));
		if (inner == NULL)
			return NULL;
		if (inner->jsthread == NULL && inner->enable_scripting)
			js_newthread(parent->jsheap, parent, inner,
					&inner->jsthread);
		*doc = H(inner->document);
		return inner->jsthread;
	}
	if (html_node_is_connected(N(iframe)) == false)
		return NULL;
	blank = is_blank_frame(N(iframe));
	bw = browser_window_early_frame(parent, N(iframe), blank);
	if (bw == NULL)
		return NULL;
	if (blank && frame_content(bw) == NULL)
		load_blank(bw);
	inner = frame_content(bw);
	if (inner == NULL)
		return NULL;
	if (inner->jsthread == NULL && inner->enable_scripting)
		js_newthread(bw->jsheap != NULL ? bw->jsheap : parent->jsheap,
				bw, inner, &inner->jsthread);
	*doc = H(inner->document);
	return inner->jsthread;
}

bool host_is_mobile(void)
{
	return nsoption_bool(mobile_sites);
}

bool host_try_mobile(const char *url)
{
	static char *last;
	static uint64_t when;
	uint64_t now = 0;
	bool again;

	nsu_getmonotonic_ms(&now);
	again = last != NULL && strcmp(last, url) == 0 && now - when < 20000;
	free(last);
	last = strdup(url);
	when = now;
	return again == false;
}

bool host_cookies(html_content *c, struct host_text *out)
{
	char *s = c == NULL ? NULL : urldb_get_cookie(
			content_get_url(&c->base), false);

	return s != NULL && give_heap(s, strlen(s), out);
}

void host_set_cookie(html_content *c, const char *s)
{
	if (c != NULL)
		urldb_set_cookie(s, content_get_url(&c->base), NULL);
}

void host_schedule(int ms, void (*fn)(void *), void *pw)
{
	guit->misc->schedule(ms, fn, pw);
}

void host_log(const char *s)
{
	fprintf(stderr, "js: %s\n", s);
}

bool host_is_frame(struct browser_window *bw)
{
	return bw != NULL && bw->parent != NULL;
}

const char *host_cache_folder(void)
{
	return nsoption_charp(disc_cache_path);
}

/** A request made by a script. */
struct request {
	bool waiting; /**< a script waits, do not use the scheduler */
	void (*step)(void *); /**< what to do next while a script waits */
	struct fetch *fetch;
	nsurl *url;
	nsurl *referer;
	char *method;
	char *post;
	char **headers;
	int header_count;
	char *answer_headers;
	size_t answer_headers_length;
	char *body;
	size_t length, space;
	int status;
	int redirects;
	host_answer answer;
	void *pw;
};

static void request_start(struct request *r);

/** Do a step of a request a little later. */
static void later(struct request *r, void (*step)(void *))
{
	r->step = step;
	if (r->waiting == false)
		guit->misc->schedule(0, step, r);
}

/** Free a request. */
static void request_free(struct request *r)
{
	int i;

	nsurl_unref(r->url);
	if (r->referer != NULL)
		nsurl_unref(r->referer);
	for (i = 0; i < r->header_count; i++)
		free(r->headers[i]);
	free(r->headers);
	free(r->method);
	free(r->post);
	free(r->answer_headers);
	free(r->body);
	free(r);
}

/** Give the answer to the script. */
static void request_done(void *pw)
{
	struct request *r = pw;

	r->answer(r->pw, r->status, nsurl_access(r->url), r->answer_headers !=
			NULL ? r->answer_headers : "", r->body != NULL ?
			r->body : "", r->length);
	request_free(r);
}

/** Handle a message about a request. */
static void request_message(const fetch_msg *msg, void *pw)
{
	struct request *r = pw;
	nsurl *next = NULL;
	char *grown;
	size_t need;

	switch (msg->type) {
	case FETCH_HEADER:
		need = r->answer_headers_length +
				msg->data.header_or_data.len + 2;
		grown = realloc(r->answer_headers, need);
		if (grown == NULL)
			break;
		r->answer_headers = grown;
		memcpy(grown + r->answer_headers_length,
				msg->data.header_or_data.buf,
				msg->data.header_or_data.len);
		r->answer_headers_length += msg->data.header_or_data.len;
		if (grown[r->answer_headers_length - 1] != '\n')
			grown[r->answer_headers_length++] = '\n';
		grown[r->answer_headers_length] = 0;
		break;
	case FETCH_DATA:
		need = r->length + msg->data.header_or_data.len + 1;
		if (need > r->space) {
			grown = realloc(r->body, need * 2);
			if (grown == NULL)
				break;
			r->body = grown;
			r->space = need * 2;
		}
		memcpy(r->body + r->length, msg->data.header_or_data.buf,
				msg->data.header_or_data.len);
		r->length += msg->data.header_or_data.len;
		r->body[r->length] = 0;
		break;
	case FETCH_REDIRECT:
		r->fetch = NULL;
		if (++r->redirects < 10 && nsurl_join(r->url,
				msg->data.redirect, &next) == NSERROR_OK) {
			nsurl_unref(r->url);
			r->url = next;
			free(r->post);
			r->post = NULL;
			free(r->method);
			r->method = strdup("GET");
			r->answer_headers_length = 0;
			later(r, (void *)request_start);
			break;
		}
		r->status = 0;
		later(r, request_done);
		break;
	case FETCH_FINISHED:
		r->status = fetch_http_code(r->fetch);
		if (r->status == 0)
			r->status = 200;
		r->fetch = NULL;
		later(r, request_done);
		break;
	case FETCH_NOTMODIFIED:
	case FETCH_TIMEDOUT:
	case FETCH_ERROR:
	case FETCH_AUTH:
	case FETCH_CERT_ERR:
	case FETCH_SSL_ERR:
		r->fetch = NULL;
		r->status = 0;
		later(r, request_done);
		break;
	default:
		break;
	}
}

/** Send a request. */
static void request_start(struct request *r)
{
	r->step = NULL;
	if (fetch_is_blocked(r->url, r->referer, ADBLOCK_REQUEST)) {
		r->fetch = NULL;
		r->status = 0;
		later(r, request_done);
		return;
	}
	r->headers[r->header_count + fetch_type_headers(r->url, r->referer,
			ADBLOCK_REQUEST, (const char **)r->headers +
			r->header_count)] = NULL;
	fetch_set_next_method(r->method);
	if (fetch_start(r->url, r->referer, request_message, r, false, r->post,
			NULL, true, false, (const char **)r->headers,
			&r->fetch) != NSERROR_OK) {
		r->fetch = NULL;
		r->status = 0;
		later(r, request_done);
	}
	r->headers[r->header_count] = NULL;
	fetch_set_next_method(NULL);
}

void *host_request(html_content *c, const char *method, const char *url,
		const char *headers, const char *body, size_t length,
		host_answer answer, void *pw)
{
	struct request *r = calloc(1, sizeof(*r));
	const char *end;

	if (r == NULL)
		return NULL;
	if (nsurl_create(url, &r->url) != NSERROR_OK) {
		free(r);
		return NULL;
	}
	r->referer = c != NULL ? nsurl_ref(content_get_url(&c->base)) : NULL;
	r->method = strdup(method);
	r->post = body != NULL ? strndup(body, length) : NULL;
	r->headers = calloc(64 + FETCH_TYPE_HEADERS, sizeof(char *));
	r->answer = answer;
	r->pw = pw;
	while (*headers != 0 && r->header_count < 62) {
		end = strchr(headers, '\n');
		if (end == NULL)
			end = headers + strlen(headers);
		if (end > headers)
			r->headers[r->header_count++] = strndup(headers,
					end - headers);
		headers = *end != 0 ? end + 1 : end;
	}
	request_start(r);
	return r;
}

void host_abort(void *request)
{
	struct request *r = request;

	guit->misc->schedule(-1, request_done, r);
	guit->misc->schedule(-1, (void *)request_start, r);
	if (r->fetch != NULL)
		fetch_abort(r->fetch);
	request_free(r);
}

void host_wait(void *request)
{
	struct request *r = request;
	void (*step)(void *) = r->step;
	fd_set in, out, err;
	struct timeval wait;
	int max;

	r->waiting = true;
	if (step != NULL)
		guit->misc->schedule(-1, step, r);
	while (r->step != request_done) {
		step = r->step;
		r->step = NULL;
		if (step != NULL) {
			step(r);
			continue;
		}
		FD_ZERO(&in);
		FD_ZERO(&out);
		FD_ZERO(&err);
		max = -1;
		fetch_fdset(&in, &out, &err, &max);
		if (r->step != NULL)
			continue;
		wait.tv_sec = 0;
		wait.tv_usec = 10000;
		select(max + 1, &in, &out, &err, &wait);
	}
	request_done(r);
}

int host_check_value(const char *name, const char *value,
		struct host_text *out)
{
	char *text = NULL;
	int ok = css_check_value(name, value, &text);

	return ok != 1 ? ok : give_heap(text, strlen(text), out);
}

double host_animation_now(struct host_node *doc)
{
	html_content *c = host_content(doc);

	return c != NULL ? html_animation_now(c) : 0;
}

int host_animation_new(struct host_node *doc, struct host_node *n, int pseudo,
		const char *frames, const double *numbers, const char *easing)
{
	html_content *c = host_content(doc);

	if (c == NULL || host_content(n) != c)
		return 0;
	return html_animation_new(c, N(n), pseudo, frames, numbers, easing);
}

/** Copy what is known about an animation. */
static struct host_animation describe(const struct html_animation_info *info)
{
	struct host_animation a = { info->id, info->kind, info->name,
			H(info->node), info->pseudo, info->progress,
			info->iteration, info->easing, info->numbers,
			info->waiting, info->order };

	return a;
}

bool host_animation_get(struct host_node *doc, int id,
		struct host_animation *out)
{
	struct html_animation_info info;

	if (html_animation_get(host_content(doc), id, &info) == false)
		return false;
	*out = describe(&info);
	return true;
}

bool host_animation_set(struct host_node *doc, int id, const double *numbers,
		const char *easing, const char *frames, bool played)
{
	return html_animation_set(host_content(doc), id, numbers, easing,
			frames, played);
}

void host_animation_cancel(struct host_node *doc, int id)
{
	html_animation_cancel(host_content(doc), id);
}

bool host_animation_frames(struct host_node *doc, int id,
		struct host_text *out)
{
	char *text = html_animation_frames(host_content(doc), id);

	return text != NULL && give_heap(text, strlen(text), out);
}

/** The function that wants to know every animation */
struct each {
	void (*cb)(void *pw, const struct host_animation *a);
	void *pw;
};

/** Pass an animation on. */
static void pass_animation(void *pw, const struct html_animation_info *info)
{
	struct host_animation a = describe(info);
	struct each *each = pw;

	each->cb(each->pw, &a);
}

void host_animation_each(struct host_node *doc, void (*cb)(void *pw,
		const struct host_animation *a), void *pw)
{
	struct each each = { cb, pw };

	html_animation_each(host_content(doc), pass_animation, &each);
}

bool host_easing(const char *text, size_t length, struct host_text *out)
{
	lwc_string *value = NULL;
	char *copy;

	if (css_animation_normalise("animation-timing-function", text, length,
			&value) != CSS_OK || value == NULL)
		return false;
	length = lwc_string_length(value);
	copy = strndup(lwc_string_data(value), length);
	lwc_string_unref(value);
	if (copy == NULL || strstr(copy, "), ") != NULL || strcmp(copy,
			"inherit") == 0) {
		free(copy);
		return false;
	}
	return give_heap(copy, length, out);
}

void host_animation_event(const struct html_animation_event *list, int i,
		const char **type, struct host_node **n, int *pseudo,
		const char **name, double *time, int *id)
{
	*type = list[i].type;
	*n = H(list[i].node);
	*pseudo = list[i].pseudo;
	*name = list[i].name != NULL ? list[i].name : "";
	*time = list[i].time;
	*id = list[i].id;
}

/** Most families in the font of a canvas */
#define FAMILIES_MAX 16

/** Free the names of a font. */
static void drop_families(lwc_string **names)
{
	for (; *names != NULL; names++)
		lwc_string_unref(*names);
}

/**
 * Make the style of a font.
 *
 * \param names  gets the names of the families, ended by NULL
 */
static void make_font(struct host_node *n, const struct host_font *font,
		lwc_string *names[FAMILIES_MAX + 1], plot_font_style_t *out)
{
	static const char *const generic[] = { "sans-serif", "serif",
			"monospace", "cursive", "fantasy" };
	html_content *c = host_content(n);
	const char *s = font->families, *end;
	int count = 0, i;
	bool known = false;

	memset(out, 0, sizeof(*out));
	for (; *s != '\0' && count < FAMILIES_MAX && known == false;
			s = end + 1) {
		end = strchr(s, '\n');
		if (end == NULL)
			break;
		for (i = 0; i < 5; i++) {
			if (strlen(generic[i]) == (size_t) (end - s) &&
					memcmp(generic[i], s, end - s) == 0) {
				out->family = i;
				known = true;
			}
		}
		if (known == false && lwc_intern_string(s, end - s,
				&names[count]) == lwc_error_ok)
			count++;
	}
	names[count] = NULL;
	out->families = count > 0 ? names : NULL;
	out->size = min(font->size, 10000.) * 72 / browser_get_dpi() *
			PLOT_STYLE_SCALE + .5;
	out->weight = font->weight;
	out->flags = (font->slant == 1 ? FONTF_ITALIC : font->slant == 2 ?
			FONTF_OBLIQUE : FONTF_NONE) |
			(font->rtl ? FONTF_RTL : FONTF_NONE);
	out->letter_spacing = font->letter_spacing * 1024;
	out->word_spacing = font->word_spacing * 1024;
	out->document = c == NULL ? NULL : &c->unit_len_ctx;
}

/* Documented in host.h */
float *host_outline(struct host_node *n, const struct host_font *font,
		const char *s, size_t length, unsigned int *count)
{
	lwc_string *names[FAMILIES_MAX + 1];
	plot_font_style_t style;
	float *path = NULL;

	*count = 0;
	make_font(n, font, names, &style);
	if (guit->layout->outline != NULL && style.size > 0)
		path = guit->layout->outline(&style, s, length, count);
	drop_families(names);
	return path;
}

/* Documented in host.h */
void host_measure(struct host_node *n, const struct host_font *font,
		const char *s, size_t length, double out[5])
{
	lwc_string *names[FAMILIES_MAX + 1];
	plot_font_style_t style;
	int width = 0, ascent = 0, descent = 0, line = 0;
	size_t at;

	make_font(n, font, names, &style);
	if (style.size > 0)
		guit->layout->width(&style, s, length, &width);
	if (style.size > 0 && guit->layout->metrics != NULL)
		guit->layout->metrics(&style, &ascent, &descent, &line);
	out[0] = width;
	if (font->letter_spacing != 0 || font->word_spacing != 0) {
		style.letter_spacing = style.word_spacing = 0;
		guit->layout->width(&style, s, length, &width);
		out[0] = width;
		for (at = 0; at < length; at++) {
			if ((s[at] & 0xc0) != 0x80)
				out[0] += font->letter_spacing;
			if (s[at] == ' ')
				out[0] += font->word_spacing;
		}
	}
	out[1] = ascent;
	out[2] = descent;
	out[3] = out[4] = 0;
	if (guit->layout->measure != NULL && style.size > 0) {
		out[3] = guit->layout->measure(&style,
				PLOT_FONT_MEASURE_EX_HEIGHT) * font->size;
		out[4] = guit->layout->measure(&style,
				PLOT_FONT_MEASURE_CAP_HEIGHT) * font->size;
	}
	drop_families(names);
}

/* Documented in host.h */
int host_colour(const char *text, uint32_t *out)
{
	css_color c;
	uint32_t value = 0;
	int kind;

	kind = css_colour_from_text(text, &value);
	c = value;
	if (kind == 0) {
		if (text[strspn(text, "0123456789abcdefABCDEF")] == '\0' ||
				strcspn(text, "#( \t") != strlen(text))
			return 0;
		if (strcasecmp(text, "currentcolor") == 0)
			return 2;
		if (strcasecmp(text, "transparent") == 0)
			c = 0;
		else if (nscss_parse_colour(text, &c) == false)
			return 0;
	}
	*out = (c & 0xff00ff00) | (c >> 16 & 0xff) | (c & 0xff) << 16;
	return kind == 0 ? 1 : kind;
}

/* Documented in host.h */
void host_name_blob(struct host_node *n, const char *name, size_t length,
		const char *address, size_t address_length)
{
	html_content *c = host_content(n);

	if (c != NULL)
		html_image_name_blob(c, name, length, address, address_length);
}
