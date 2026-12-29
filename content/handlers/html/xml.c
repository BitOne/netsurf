/*
 * This file is part of NetSurf, http://www.netsurf-browser.org/
 *
 * NetSurf is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; version 2 of the License.
 *
 * NetSurf is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program.  If not, see <http://www.gnu.org/licenses/>.
 */

/**
 * \file
 * Implementation of documents parsed as XML, and of SVG elements.
 */

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <dom/bindings/xml/xmlparser.h>
#include <dom/core/script.h>

#include "utils/corestrings.h"
#include "utils/log.h"
#include "utils/nsurl.h"
#include "netsurf/css.h"
#include "netsurf/content.h"
#include "content/content_protected.h"
#include "content/llcache.h"
#include "css/hints.h"
#include "css/utils.h"
#include "css/value.h"
#include "html/html.h"
#include "html/private.h"
#include "html/box.h"
#include "html/box_construct.h"
#include "html/object.h"
#include "html/rebuild.h"
#include "html/transform.h"
#include "html/xml.h"

#define SVG_SPACE "http://www.w3.org/2000/svg"
#define ERROR_SPACE "http://www.mozilla.org/newlayout/xml/parsererror.xml"

/** Text that grows */
struct buffer {
	char *s;
	size_t length, size;
	bool failed;
};

/** An svg element that is written as XML */
struct writer {
	html_content *c;
	struct buffer body;	/**< Text of all below the root */
	struct buffer ids;	/**< Names of the elements in it */
	struct buffer wanted;	/**< Names that attributes refer to */
	const css_computed_style *root_style;	/**< Style of the document */
	bool colour;		/**< The body uses the colour of the root */
	bool font;		/**< The body uses the font of the root */
	unsigned int depth;	/**< Elements around the one being written */
	unsigned int count;	/**< Elements that were written */
};

/** Longest name of an element in a list, with the address of its file */
#define NAME_LIMIT 400

/** A drawing of which the page shows elements */
struct html_svg_file {
	struct html_svg_file *next;
	html_content *c;
	char *address;		/**< Address as the page has it */
	llcache_handle *h;
	dom_node *root;		/**< Its svg element, or NULL */
};

/** An svg element that refers to elements which are not in it */
struct html_svg_user {
	struct html_svg_user *next;
	dom_node *svg;
	char *wanted;		/**< Names with a space before each */
	bool missing;		/**< Some were not there */
};

bool html_is_xml_type(lwc_string *type)
{
	static const char * const types[] = { "application/xhtml+xml",
		"application/xml", "text/xml", HTML_SVG_TYPE };
	size_t i;

	for (i = 0; i < sizeof(types) / sizeof(types[0]); i++)
		if (strlen(types[i]) == lwc_string_length(type) &&
				strncasecmp(types[i], lwc_string_data(type),
				lwc_string_length(type)) == 0)
			return true;
	return false;
}

/** Ignore a message of the parser. */
static void quiet(uint32_t severity, void *pw, const char *msg, ...)
{
}

/** Replace what is in a document by a message. */
static void show_error(dom_document *doc)
{
	static const char message[] = "This page is not well formed XML.";
	dom_string *space = NULL, *name = NULL, *data = NULL;
	dom_node *child = NULL, *out = NULL;
	dom_element *e = NULL;
	dom_text *t = NULL;
	dom_exception error;

	while (dom_node_get_first_child(doc, &child) == DOM_NO_ERR &&
			child != NULL) {
		error = dom_node_remove_child(doc, child, &out);
		dom_node_unref(child);
		child = NULL;
		if (error != DOM_NO_ERR) {
			NSLOG(netsurf, WARNING, "cannot remove a node: %d",
					error);
			break;
		}
		dom_node_unref(out);
	}
	if (dom_string_create((const uint8_t *)ERROR_SPACE,
			strlen(ERROR_SPACE), &space) == DOM_NO_ERR &&
			dom_string_create((const uint8_t *)"parsererror", 11,
			&name) == DOM_NO_ERR &&
			dom_string_create((const uint8_t *)message,
			strlen(message), &data) == DOM_NO_ERR &&
			dom_document_create_element_ns(doc, space, name, &e) ==
			DOM_NO_ERR && dom_document_create_text_node(doc, data,
			&t) == DOM_NO_ERR) {
		if (dom_node_append_child(e, t, &out) == DOM_NO_ERR)
			dom_node_unref(out);
		if (dom_node_append_child(doc, e, &out) == DOM_NO_ERR)
			dom_node_unref(out);
	}
	if (t != NULL)
		dom_node_unref(t);
	if (e != NULL)
		dom_node_unref(e);
	if (data != NULL)
		dom_string_unref(data);
	if (name != NULL)
		dom_string_unref(name);
	if (space != NULL)
		dom_string_unref(space);
}

/** Parse the data of a document. */
static void parse(html_content *c)
{
	const uint8_t *data;
	size_t size;
	dom_xml_parser *p;
	bool ok;

	data = content__get_source_data(&c->base, &size);
	p = dom_xml_parser_create_for_document(c->encoding, quiet, NULL,
			c->document);
	if (p == NULL)
		return;
	ok = dom_xml_parser_parse_chunk(p, (uint8_t *)data, size) ==
			DOM_XML_OK && dom_xml_parser_completed(p) == DOM_XML_OK;
	dom_xml_parser_destroy(p);
	if (ok == false)
		show_error(c->document);
}

/** Find the first script that did not run yet. */
static dom_node *next_script(dom_node *n)
{
	dom_node *child = NULL, *next = NULL, *found;
	dom_html_element_type type = DOM_HTML_ELEMENT_TYPE__UNKNOWN;
	dom_node_type node_type = DOM_DOCUMENT_NODE;
	void *done = NULL;

	dom_node_get_node_type(n, &node_type);
	if (node_type == DOM_ELEMENT_NODE &&
			dom_html_element_get_tag_type(n, &type) == DOM_NO_ERR &&
			type == DOM_HTML_ELEMENT_TYPE_SCRIPT) {
		dom_node_get_user_data(n, corestring_dom___ns_key_script_done,
				&done);
		return done == NULL ? dom_node_ref(n) : NULL;
	}
	dom_node_get_first_child(n, &child);
	while (child != NULL) {
		found = next_script(child);
		if (found != NULL) {
			dom_node_unref(child);
			return found;
		}
		next = NULL;
		dom_node_get_next_sibling(child, &next);
		dom_node_unref(child);
		child = next;
	}
	return NULL;
}

dom_hubbub_error html_xml_complete(html_content *c)
{
	dom_hubbub_error error;
	dom_node *script;

	if (c->xml_parsed == false) {
		c->xml_parsed = true;
		parse(c);
	}
	while (c->enable_scripting && c->aborted == false &&
			(script = next_script((dom_node *)c->document)) !=
			NULL) {
		error = html_process_script(c, script);
		dom_node_unref(script);
		if (error == (DOM_HUBBUB_HUBBUB_ERR | HUBBUB_PAUSED))
			return error;
		if (c->jsthread == NULL)
			break;
	}
	return DOM_HUBBUB_OK;
}

/** Tell if a node has a name in the namespace of SVG. */
bool html_is_svg(dom_node *n)
{
	dom_string *space = NULL, *name = NULL;
	bool found;

	dom_node_get_namespace(n, &space);
	if (space == NULL)
		return false;
	dom_node_get_local_name(n, &name);
	found = name != NULL && strcmp(dom_string_data(space), SVG_SPACE) ==
			0 && strcmp(dom_string_data(name), "svg") == 0;
	dom_string_unref(space);
	if (name != NULL)
		dom_string_unref(name);
	return found;
}

/** Add text to a buffer. */
static void add(struct buffer *b, const char *s, size_t length)
{
	char *bigger;

	if (b->length + length + 1 > b->size && b->failed == false) {
		b->size = (b->length + length + 1) * 2;
		bigger = realloc(b->s, b->size);
		b->failed = bigger == NULL;
		if (bigger != NULL)
			b->s = bigger;
	}
	if (b->failed)
		return;
	memcpy(b->s + b->length, s, length);
	b->length += length;
	b->s[b->length] = '\0';
}

/** Add text that ends with a zero. */
static void add_text(struct buffer *b, const char *s)
{
	add(b, s, strlen(s));
}

/** Add text in which the marks of XML are escaped. */
static void add_escaped(struct buffer *b, const char *s)
{
	static const char stop[] = "<>&\"\1\2\3\4\5\6\7\10\13\14\16\17"
			"\20\21\22\23\24\25\26\27\30\31\32\33\34\35\36\37";
	size_t n;

	while (*s != '\0') {
		n = strcspn(s, stop);
		add(b, s, n);
		s += n;
		if (*s == '<')
			add(b, "&lt;", 4);
		else if (*s == '>')
			add(b, "&gt;", 4);
		else if (*s == '&')
			add(b, "&amp;", 5);
		else if (*s == '"')
			add(b, "&quot;", 6);
		if (*s != '\0')
			s++;
	}
}

/** Compare a name with one that has no case. Most differ in the first letter. */
static bool is_same(const char *name, const char *other)
{
	return ((name[0] ^ other[0]) & 0x5f) == 0 &&
			strcasecmp(name, other) == 0;
}

/** Get the name of SVG with its capitals, which the HTML parser lowers. */
static const char *svg_name(const char *name)
{
	static const char *const names[] = { "viewBox", "preserveAspectRatio",
			"linearGradient", "radialGradient", "gradientUnits",
			"gradientTransform", "clipPath", "clipPathUnits",
			"patternUnits", "patternTransform", "spreadMethod",
			"textPath", "foreignObject", "pathLength",
			"patternContentUnits", "maskUnits", "maskContentUnits",
			"systemLanguage", "feBlend", "feColorMatrix",
			"feComponentTransfer", "feComposite",
			"feConvolveMatrix", "feDiffuseLighting",
			"feDisplacementMap", "feDistantLight", "feDropShadow",
			"feFlood", "feFuncA", "feFuncB", "feFuncG", "feFuncR",
			"feGaussianBlur", "feImage", "feMerge", "feMergeNode",
			"feMorphology", "feOffset", "fePointLight",
			"feSpecularLighting", "feSpotLight", "feTile",
			"feTurbulence", "attributeName", "baseFrequency",
			"diffuseConstant", "edgeMode", "filterUnits",
			"kernelMatrix", "kernelUnitLength",
			"limitingConeAngle", "numOctaves", "pointsAtX",
			"pointsAtY", "pointsAtZ", "preserveAlpha",
			"primitiveUnits", "specularConstant",
			"specularExponent", "stdDeviation", "stitchTiles",
			"surfaceScale", "tableValues", "targetX", "targetY",
			"xChannelSelector", "yChannelSelector" };
	size_t i;

	for (i = 0; i < sizeof(names) / sizeof(*names); i++)
		if (is_same(name, names[i]))
			return names[i];
	return name;
}

/** Add an attribute. */
static void add_attribute(struct buffer *b, const char *name,
		const char *value)
{
	add(b, " ", 1);
	add_text(b, name);
	add(b, "=\"", 2);
	add_escaped(b, value);
	add(b, "\"", 1);
}

/** Get the number at the start of an attribute, 0 if there is none. */
static double number(dom_node *n, dom_string *name)
{
	dom_string *value = NULL;
	double d = 0;

	dom_element_get_attribute(n, name, &value);
	if (value != NULL) {
		if (strchr(dom_string_data(value), '%') == NULL)
			d = strtod(dom_string_data(value), NULL);
		dom_string_unref(value);
	}
	return d;
}

/** Write the sides of an image that are given. */
static void add_size(struct buffer *b, dom_node *n)
{
	double width = number(n, corestring_dom_width);
	double height = number(n, corestring_dom_height);
	char text[32];

	if (width > 0) {
		snprintf(text, sizeof(text), "%g", width);
		add_attribute(b, "width", text);
	}
	if (height > 0) {
		snprintf(text, sizeof(text), "%g", height);
		add_attribute(b, "height", text);
	}
}

/** Property of SVG with the value that is used if nothing sets it */
struct svg_property {
	const char *name;
	const char *initial;	/**< NULL if children do not inherit it */
	lwc_string *interned;
};

static struct svg_property svg_properties[] = {
	{ "fill", "#000", NULL },
	{ "stroke", "none", NULL },
	{ "stroke-width", "1", NULL },
	{ "fill-opacity", "1", NULL },
	{ "stroke-opacity", "1", NULL },
	{ "fill-rule", "nonzero", NULL },
	{ "clip-rule", "nonzero", NULL },
	{ "stroke-linecap", "butt", NULL },
	{ "stroke-linejoin", "miter", NULL },
	{ "stroke-miterlimit", "4", NULL },
	{ "stroke-dasharray", "none", NULL },
	{ "stroke-dashoffset", "0", NULL },
	{ "paint-order", "normal", NULL },
	{ "text-anchor", "start", NULL },
	{ "stop-color", NULL, NULL },
	{ "stop-opacity", NULL, NULL },
	{ "vector-effect", NULL, NULL },
	{ "mask-type", NULL, NULL },
	{ "color-interpolation-filters", "linearrgb", NULL },
	{ "flood-color", NULL, NULL },
	{ "flood-opacity", NULL, NULL },
	{ "lighting-color", NULL, NULL }
};

/** Number of these properties */
#define SVG_PROPERTIES (sizeof(svg_properties) / sizeof(*svg_properties))
/** Most elements in one picture */
#define ELEMENTS_LIMIT 20000
/** Most elements inside each other */
#define DEPTH_LIMIT 100

/** Tell if a word is in a list that has a space on both sides of each. */
static bool in_list(const struct buffer *list, const char *word, size_t length)
{
	const char *s = list->s;

	while (s != NULL && (s = strchr(s, ' ')) != NULL) {
		s++;
		if (strncmp(s, word, length) == 0 && s[length] == ' ')
			return true;
	}
	return false;
}

/** Add a name to a list if it can be in one. */
static void add_name(struct buffer *list, const char *name, size_t length)
{
	if (length == 0 || length > NAME_LIMIT || memchr(name, ' ', length) != NULL ||
			in_list(list, name, length))
		return;
	if (list->length == 0)
		add(list, " ", 1);
	add(list, name, length);
	add(list, " ", 1);
}

/** Note the names of elements that a value refers to. */
static void note_wanted(struct writer *w, const char *value)
{
	const char *s = value;

	if (*value == '#') {
		add_name(&w->wanted, value + 1, strlen(value + 1));
		return;
	}
	while ((s = strstr(s, "url(")) != NULL) {
		s += 4;
		s += strspn(s, " \"'");
		if (*s == '#')
			add_name(&w->wanted, s + 1, strcspn(s + 1, " \"')"));
	}
}

/** Tell if a length depends on the size of the font. */
static bool uses_font(const char *value)
{
	size_t n = strlen(value);

	return n > 2 && (strcmp(value + n - 2, "em") == 0 ||
			strcmp(value + n - 2, "ex") == 0 ||
			strcmp(value + n - 2, "ch") == 0);
}

/** Tell if a name can be written as XML. */
static bool is_plain_name(const char *name)
{
	const char *s;

	for (s = name; *s != '\0'; s++)
		if (!((*s | 32) >= 'a' && (*s | 32) <= 'z') && (s == name ||
				((*s < '0' || *s > '9') && *s != '-')))
			return false;
	return s != name;
}

/** Tell if an attribute is written from the style of the element. */
static bool is_styled(const char *name)
{
	static const char *const others[] = { "color", "opacity", "display",
			"visibility", "font-size", "font-weight",
			"transform-origin", "transform-box" };
	size_t i;

	for (i = 0; i < SVG_PROPERTIES; i++)
		if (strcmp(name, svg_properties[i].name) == 0)
			return true;
	for (i = 0; i < sizeof(others) / sizeof(*others); i++)
		if (strcmp(name, others[i]) == 0)
			return true;
	return false;
}

/** Tell if a style has a mask that is an element of the same document. */
static bool has_mask(const css_computed_style *style)
{
	lwc_string *image = css_computed_mask_image(style);

	return image != NULL && strncmp(lwc_string_data(image), "url(\"#", 6) ==
			0;
}

/** Tell if an attribute has no use or is written in another way. */
static bool is_left_out(const char *name, bool root, bool rect)
{
	if (strcmp(name, "class") == 0 || strcmp(name, "style") == 0 ||
			strcmp(name, "xmlns") == 0 ||
			strncmp(name, "data-", 5) == 0 ||
			strncmp(name, "aria-", 5) == 0 ||
			strncmp(name, "ns-", 3) == 0 ||
			strncmp(name, "on", 2) == 0)
		return true;
	if ((root || rect) && (strcmp(name, "width") == 0 ||
			strcmp(name, "height") == 0))
		return true;
	return root && (strcmp(name, "transform") == 0 ||
			strcmp(name, "x") == 0 || strcmp(name, "y") == 0);
}

/** Whether an element has a name. */
static bool is_named(dom_node *n, const char *name)
{
	dom_string *s = dom_script_name(n);

	return s != NULL && strcasecmp(dom_string_data(s), name) == 0;
}

/**
 * Copy the attributes of an element that the style does not know.
 *
 * \param w          what is written
 * \param b          buffer for the attributes
 * \param n          element
 * \param root       leave out what the box of the element does
 * \param rect       leave out the size
 * \param transform  the style has the transform, leave the attribute out
 * \param filter     the same for the filter
 * \param clip       the same for the clip path
 * \param mask       the same for the mask
 */
static void add_attributes(struct writer *w, struct buffer *b, dom_node *n,
		bool root, bool rect, bool transform, bool filter,
		bool clip, bool mask)
{
	dom_namednodemap *map = NULL;
	dom_string *name, *value;
	uint32_t i, count = 0;
	dom_attr *a;

	dom_node_get_attributes(n, &map);
	if (map == NULL)
		return;
	dom_namednodemap_get_length(map, &count);
	for (i = 0; i < count; i++) {
		const char *s, *v;

		a = NULL;
		name = value = NULL;
		dom_namednodemap_item(map, i, (void *)&a);
		if (a == NULL)
			continue;
		dom_attr_get_name(a, &name);
		dom_attr_get_value(a, &value);
		dom_node_unref(a);
		s = name != NULL ? dom_string_data(name) : "";
		v = value != NULL ? dom_string_data(value) : NULL;
		if (v != NULL && strcmp(s, "xlink:href") == 0)
			s = "href";
		if (v != NULL && is_plain_name(s) && is_left_out(s, root,
				rect) == false && is_styled(s) == false) {
			if (strcmp(s, "id") == 0)
				add_name(&w->ids, v, strlen(v));
			else if (strcmp(s, "href") == 0 ||
					strcmp(s, "mask") == 0 ||
					strcmp(s, "clip-path") == 0 ||
					strcmp(s, "filter") == 0)
				note_wanted(w, v);
			if (strcmp(s, "href") == 0 && *v != '#' &&
					strchr(v, '#') != NULL &&
					strncmp(v, "data:", 5) != 0 &&
					is_named(n, "use")) {
				add_name(&w->wanted, v, strlen(v));
				v = strchr(v, '#');
			}
			if (uses_font(v))
				w->font = true;
			if (!(transform && strcmp(s, "transform") == 0) &&
					!(filter && strcmp(s, "filter") == 0) &&
					!(mask && strcmp(s, "mask") == 0) &&
					!(clip && strcmp(s, "clip-path") == 0))
				add_attribute(b, svg_name(s), v);
		}
		if (name != NULL)
			dom_string_unref(name);
		if (value != NULL)
			dom_string_unref(value);
	}
	dom_namednodemap_unref(map);
}

/** Add the properties of SVG that are not the same as those around. */
static void add_properties(struct writer *w, struct buffer *b,
		const css_computed_style *style,
		const css_computed_style *parent)
{
	struct svg_property *p;
	lwc_string *value, *old;
	const char *s;

	for (p = svg_properties; p != svg_properties + SVG_PROPERTIES; p++) {
		if (p->interned == NULL && lwc_intern_string(p->name,
				strlen(p->name), &p->interned) != lwc_error_ok)
			continue;
		value = css_computed_custom_property(style, p->interned);
		old = parent != NULL && p->initial != NULL ?
				css_computed_custom_property(parent,
				p->interned) : NULL;
		if (value == old)
			continue;
		s = value != NULL ? lwc_string_data(value) : p->initial;
		if (strcasecmp(s, "currentcolor") == 0)
			w->colour = true;
		if (uses_font(s))
			w->font = true;
		note_wanted(w, s);
		add_attribute(b, p->name, s);
	}
}

/** Add the font if it is not the same as the one around. */
static void add_font(struct writer *w, struct buffer *b, dom_node *n,
		const css_computed_style *style,
		const css_computed_style *parent)
{
	static const char *const families[] = { "serif", "monospace" };
	css_fixed size = 0, old = 0;
	css_unit unit = CSS_UNIT_PX, old_unit = CSS_UNIT_PX;
	lwc_string **names;
	css_fixed weight = css_computed_font_weight(style);
	uint8_t family;
	uint8_t slant = css_computed_font_style(style);
	bool bold = weight >= INTTOFIX(600);
	char text[32];

	css_computed_font_size(style, &size, &unit);
	if (parent != NULL)
		css_computed_font_size(parent, &old, &old_unit);
	if (parent == NULL || size != old || unit != old_unit) {
		size = css_unit_len2css_px(style, &w->c->unit_len_ctx, size,
				unit);
		snprintf(text, sizeof(text), "%g", FIXTOFLT(size));
		add_attribute(b, "font-size", text);
	}
	if (parent != NULL ? weight != css_computed_font_weight(parent) : bold)
		add_attribute(b, "font-weight", bold ? "bold" : "normal");
	if (n == NULL || dom_script_attribute((dom_element *)n, "font-style",
			10) == NULL) {
		if (parent != NULL ? slant != css_computed_font_style(parent) :
				slant > CSS_FONT_STYLE_NORMAL)
			add_attribute(b, "font-style", slant >
					CSS_FONT_STYLE_NORMAL ? "italic" :
					"normal");
	}
	family = css_computed_font_family(style, &names);
	if ((n == NULL || dom_script_attribute((dom_element *)n, "font-family",
			11) == NULL) && (parent == NULL || family !=
			css_computed_font_family(parent, &names)))
		add_attribute(b, "font-family", family ==
				CSS_FONT_FAMILY_SERIF ? families[0] :
				family == CSS_FONT_FAMILY_MONOSPACE ?
				families[1] : "sans-serif");
}

/** Add the colour of an element. */
static void add_colour(struct buffer *b, const css_computed_style *style)
{
	css_color colour = 0;
	char text[16];

	css_computed_color(style, &colour);
	snprintf(text, sizeof(text), "#%06x", (unsigned int)colour & 0xffffff);
	add_attribute(b, "color", text);
}

/** Add numbers as an attribute. */
static void add_numbers(struct buffer *b, const char *name, const double *v,
		int count)
{
	char text[300];
	int i, n = 0;

	for (i = 0; i < count && n < (int)sizeof(text) - 24; i++)
		n += snprintf(text + n, sizeof(text) - n, "%s%.9g",
				i > 0 ? " " : "", isfinite(v[i]) ? v[i] : 0);
	add_attribute(b, name, text);
}

/** Add the size of a rectangle if its style has one. */
static void add_rect_size(struct writer *w, struct buffer *b, dom_node *n,
		const css_computed_style *style)
{
	css_fixed length = 0;
	css_unit unit = CSS_UNIT_PX;
	dom_string *s;
	char text[32];
	bool height;
	int i;

	for (i = 0; i < 2; i++) {
		height = i == 1;
		if ((height ? css_computed_height(style, &length, &unit) :
				css_computed_width(style, &length, &unit)) ==
				CSS_WIDTH_SET && unit < CSS_UNIT_PCT) {
			length = css_unit_len2css_px(style,
					&w->c->unit_len_ctx, length, unit);
			snprintf(text, sizeof(text), "%g", FIXTOFLT(length));
			add_attribute(b, height ? "height" : "width", text);
			continue;
		}
		s = dom_script_attribute((dom_element *)n, height ? "height" :
				"width", height ? 6 : 5);
		if (s != NULL)
			add_attribute(b, height ? "height" : "width",
					dom_string_data(s));
	}
}

/** Add the filters of an element. */
static void add_filters(struct writer *w, struct buffer *b, const char *text)
{
	char *out = strdup(text), alpha[2];
	char *s;

	if (out == NULL) {
		b->failed = true;
		return;
	}
	for (s = out; (s = strstr(s, "drop-shadow(")) != NULL; s++)
		if (s[strlen("drop-shadow(")] != '#')
			w->colour = true;
	for (s = out; (s = strstr(s, "drop-shadow(#")) != NULL; ) {
		s += strlen("drop-shadow(#");
		if (strspn(s, "0123456789abcdefABCDEF") != 8)
			continue;
		memcpy(alpha, s, 2);
		memmove(s, s + 2, 6);
		memcpy(s + 6, alpha, 2);
	}
	if (strstr(text, "em") != NULL || strstr(text, "ex") != NULL)
		w->font = true;
	note_wanted(w, text);
	add_attribute(b, "filter", out);
	free(out);
}

/** Add the clip path of an element. */
static void add_clip_path(struct writer *w, struct buffer *b,
		const css_computed_style *style)
{
	char *text = css_value_plain(css_computed_clip_path(style), style,
			&w->c->unit_len_ctx);

	if (text == NULL) {
		b->failed = true;
		return;
	}
	note_wanted(w, text);
	add_attribute(b, "clip-path", text);
	free(text);
}

/** Add the mask of an element. */
static void add_mask(struct writer *w, struct buffer *b,
		const css_computed_style *style)
{
	const char *image = lwc_string_data(css_computed_mask_image(style));

	note_wanted(w, image);
	add_attribute(b, "mask", image);
	if (css_computed_mask_mode(style) != NULL)
		add_attribute(b, "mask-mode", lwc_string_data(
				css_computed_mask_mode(style)));
}

/** Add what the style of an element that is not the root says. */
static void add_style(struct writer *w, dom_node *n, const char *name,
		const css_computed_style *style,
		const css_computed_style *parent)
{
	struct buffer *b = &w->body;
	css_color colour = 0, old = 0;
	css_fixed opacity = INTTOFIX(1);
	double m[10], origin[4];
	uint8_t seen = css_computed_visibility(style);

	add_properties(w, b, style, parent);
	if (css_computed_filter(style) != NULL)
		add_filters(w, b, lwc_string_data(css_computed_filter(style)));
	if (css_computed_clip_path(style) != NULL)
		add_clip_path(w, b, style);
	if (has_mask(style))
		add_mask(w, b, style);
	if (css_computed_mix_blend_mode(style) != NULL)
		add_attribute(b, "mix-blend-mode", lwc_string_data(
				css_computed_mix_blend_mode(style)));
	if (css_computed_isolation(style) != NULL)
		add_attribute(b, "isolation", lwc_string_data(
				css_computed_isolation(style)));
	css_computed_color(style, &colour);
	if (parent != NULL)
		css_computed_color(parent, &old);
	if (parent == NULL || colour != old)
		add_colour(b, style);
	if (css_computed_opacity(style, &opacity) == CSS_OPACITY_SET &&
			opacity < INTTOFIX(1)) {
		m[0] = FIXTOFLT(opacity);
		add_numbers(b, "opacity", m, 1);
	}
	if (seen != (parent != NULL ? css_computed_visibility(parent) :
			CSS_VISIBILITY_VISIBLE))
		add_attribute(b, "visibility", seen == CSS_VISIBILITY_VISIBLE ?
				"visible" : "hidden");
	add_font(w, b, n, style, parent);
	if (strcmp(name, "text") == 0)
		w->font = true;
	if (html_style_has_transform(style) ||
			css_computed_transform_origin(style) != NULL) {
		html_transform_svg(style, &w->c->unit_len_ctx, m, origin);
		if (html_style_has_transform(style))
			add_numbers(b, "ns-matrix", m, 10);
		add_numbers(b, "ns-origin", origin, 4);
		if (css_computed_transform_box(style) != NULL)
			add_attribute(b, "transform-box", lwc_string_data(
					css_computed_transform_box(style)));
	}
}

/** Tell if an element is only drawn when others refer to it. */
static bool is_definition(const char *name)
{
	static const char *const names[] = { "symbol", "linearGradient",
			"radialGradient", "clipPath", "mask", "pattern",
			"filter" };
	size_t i;

	for (i = 0; i < sizeof(names) / sizeof(*names); i++)
		if (is_same(name, names[i]))
			return true;
	return false;
}

/** Tell if there is nothing to draw in an element. */
static bool is_ignored(const char *name)
{
	static const char *const names[] = { "defs", "title", "desc", "script",
			"style", "metadata", "foreignObject",
			"marker", "image" };
	size_t i;

	for (i = 0; i < sizeof(names) / sizeof(*names); i++)
		if (is_same(name, names[i]))
			return true;
	return is_plain_name(name) == false;
}

static void write_children(struct writer *w, dom_node *n, const char *name,
		const css_computed_style *style);

/**
 * Write an element and what is in it as XML.
 *
 * \param w       what is written
 * \param n       the element
 * \param parent  style of the element around it
 * \param wanted  another element refers to it
 */
static void write_element(struct writer *w, dom_node *n,
		const css_computed_style *parent, bool wanted)
{
	dom_string *s = dom_script_name(n);
	const char *name = s != NULL ? svg_name(dom_string_data(s)) : "";
	const css_computed_style *style;
	css_select_results *own;
	struct buffer *b = &w->body;
	bool definition = is_definition(name), transform, rect;

	if (is_ignored(name) || (definition && wanted == false) ||
			w->depth >= DEPTH_LIMIT || w->count >= ELEMENTS_LIMIT)
		return;
	own = box_get_style(w->c, parent, w->root_style, n);
	if (own == NULL)
		return;
	style = own->styles[CSS_PSEUDO_ELEMENT_NONE];
	if (definition == false && ns_computed_display(style, false) ==
			CSS_DISPLAY_NONE) {
		css_select_results_destroy(own);
		return;
	}
	w->depth++;
	w->count++;
	add(b, "<", 1);
	add_text(b, name);
	transform = css_computed_transform(style) != NULL;
	rect = strcmp(name, "rect") == 0;
	add_attributes(w, b, n, false, rect, transform,
			css_computed_filter(style) != NULL,
			css_computed_clip_path(style) != NULL,
			has_mask(style));
	if (rect)
		add_rect_size(w, b, n, style);
	add_style(w, n, name, style, definition && strcmp(name, "symbol") !=
			0 ? NULL : parent);
	add(b, ">", 1);
	write_children(w, n, name, style);
	add(b, "</", 2);
	add_text(b, name);
	add(b, ">", 1);
	w->depth--;
	css_select_results_destroy(own);
}

/** Write what is in an element. */
static void write_children(struct writer *w, dom_node *n, const char *name,
		const css_computed_style *style)
{
	bool text = strcmp(name, "text") == 0 || strcmp(name, "tspan") == 0 ||
			strcmp(name, "a") == 0;
	dom_node_type type;
	dom_node *child;
	dom_string *s;

	for (child = dom_script_first(n); child != NULL;
			child = dom_script_next(child)) {
		type = dom_script_type(child);
		if (type == DOM_ELEMENT_NODE) {
			write_element(w, child, style, false);
		} else if (text && (type == DOM_TEXT_NODE ||
				type == DOM_CDATA_SECTION_NODE)) {
			s = NULL;
			dom_node_get_node_value(child, &s);
			if (s != NULL) {
				add_escaped(&w->body, dom_string_data(s));
				dom_string_unref(s);
			}
		}
	}
}

/** Get the styles of an element from those of all elements around it. */
static css_select_results *styles_of(struct writer *w, dom_node *n)
{
	dom_node *parent = dom_script_parent(n);
	css_select_results *above = NULL, *own;

	if (parent != NULL && dom_script_type(parent) == DOM_ELEMENT_NODE) {
		above = styles_of(w, parent);
		if (above == NULL)
			return NULL;
	}
	own = box_get_style(w->c, above != NULL ?
			above->styles[CSS_PSEUDO_ELEMENT_NONE] : NULL,
			above != NULL ? w->root_style : NULL, n);
	if (above != NULL)
		css_select_results_destroy(above);
	return own;
}

/** Find an element below a node by its name. */
static dom_node *find_below(dom_node *n, const char *id, size_t length)
{
	dom_node *child, *found;
	dom_string *s;

	for (child = dom_script_first(n); child != NULL;
			child = dom_script_next(child)) {
		if (dom_script_type(child) != DOM_ELEMENT_NODE)
			continue;
		s = dom_script_attribute((dom_element *)child, "id", 2);
		if (s != NULL && dom_string_byte_length(s) == length &&
				memcmp(dom_string_data(s), id, length) == 0)
			return child;
		found = find_below(child, id, length);
		if (found != NULL)
			return found;
	}
	return NULL;
}

/** Tell if a node is in another one. */
static bool is_below(dom_node *n, const dom_node *root)
{
	while (n != NULL && n != root)
		n = dom_script_parent(n);
	return n != NULL;
}

/** Read the elements of a drawing that has arrived. */
static void read_file(struct html_svg_file *f)
{
	dom_document *doc = NULL;
	dom_element *root = NULL;
	dom_xml_parser *p;
	const uint8_t *data;
	size_t size;

	data = llcache_handle_get_source_data(f->h, &size);
	p = data == NULL ? NULL : dom_xml_parser_create("UTF-8", NULL, quiet,
			NULL, &doc);
	if (p == NULL)
		return;
	if (dom_xml_parser_parse_chunk(p, (uint8_t *)data, size) ==
			DOM_XML_OK && dom_xml_parser_completed(p) ==
			DOM_XML_OK && dom_document_get_document_element(doc,
			&root) == DOM_NO_ERR && root != NULL) {
		if (dom_document_import_node(f->c->document, root, true,
				&f->root) != DOM_NO_ERR)
			f->root = NULL;
		dom_node_unref(root);
	}
	dom_xml_parser_destroy(p);
	if (doc != NULL)
		dom_node_unref(doc);
}

/** Handle news of a drawing with elements for others. */
static nserror on_file(llcache_handle *h, const llcache_event *event, void *pw)
{
	struct html_svg_file *f = pw;

	if (event->type == LLCACHE_EVENT_DONE) {
		read_file(f);
		if (f->root != NULL)
			html_dirty(f->c);
	}
	return NSERROR_OK;
}

/** Find an element of another drawing, which is fetched when needed. */
static dom_node *find_in_file(html_content *c, const char *address,
		size_t address_length, const char *id, size_t length)
{
	struct html_svg_file *f;
	nsurl *url = NULL;
	char text[NAME_LIMIT + 1];

	memcpy(text, address, address_length);
	text[address_length] = '\0';
	for (f = c->svg_files; f != NULL; f = f->next)
		if (strcmp(f->address, text) == 0)
			return f->root == NULL ? NULL : find_below(f->root, id,
					length);
	f = calloc(1, sizeof(*f));
	if (f == NULL)
		return NULL;
	f->address = strdup(text);
	if (f->address == NULL) {
		free(f);
		return NULL;
	}
	f->c = c;
	f->next = c->svg_files;
	c->svg_files = f;
	if (nsurl_join(c->base_url, text, &url) != NSERROR_OK)
		return NULL;
	if (nsurl_compare(url, content_get_url(&c->base), NSURL_SCHEME |
			NSURL_HOST | NSURL_PORT) && llcache_handle_retrieve(url,
			0, content_get_url(&c->base), NULL, on_file, f,
			&f->h) != NSERROR_OK)
		f->h = NULL;
	nsurl_unref(url);
	return NULL;
}

/** Find an element of the document by its name, without a new reference. */
static dom_node *find_named(html_content *c, const char *id, size_t length)
{
	const char *file = memchr(id, '#', length);
	dom_element *e = NULL;
	dom_string *name = NULL;

	if (file != NULL)
		return find_in_file(c, id, file - id, file + 1, id + length -
				file - 1);
	if (dom_string_create((const uint8_t *)id, length, &name) !=
			DOM_NO_ERR)
		return NULL;
	if (dom_document_get_element_by_id(c->document, name, &e) !=
			DOM_NO_ERR)
		e = NULL;
	dom_string_unref(name);
	if (e == NULL)
		return NULL;
	dom_node_unref(e);
	return (dom_node *)e;
}

/**
 * Write the elements that attributes refer to, and those these refer to.
 *
 * \param w        what is written
 * \param root     svg element that is written
 * \param missing  set if an element is not there
 * \return whether any element is not in the root
 */
static bool write_wanted(struct writer *w, dom_node *root, bool *missing)
{
	css_select_results *above;
	size_t at = 1, length;
	bool outside = false;
	dom_node *n, *own;

	while (w->wanted.failed == false && at < w->wanted.length) {
		char id[NAME_LIMIT + 1];
		const char *file;

		length = strcspn(w->wanted.s + at, " ");
		memcpy(id, w->wanted.s + at, length);
		id[length] = '\0';
		at += length + 1;
		file = strrchr(id, '#');
		if (in_list(&w->ids, file != NULL ? file + 1 : id, file != NULL
				? strlen(file + 1) : length))
			continue;
		n = find_named(w->c, id, length);
		if (n != NULL && file != NULL && w->root_style != NULL) {
			outside = true;
			add_text(&w->body, "<defs>");
			write_element(w, n, w->root_style, true);
			add_text(&w->body, "</defs>");
			continue;
		}
		outside |= file != NULL;
		if (root != NULL && (n == NULL || is_below(n, root) ==
				false)) {
			own = file != NULL ? NULL : find_below(root, id,
					length);
			outside |= own == NULL;
			if (own != NULL)
				n = own;
		}
		if (n == NULL) {
			*missing = true;
			continue;
		}
		if (n == root || is_below(root, n) ||
				dom_script_parent(n) == NULL)
			continue;
		above = styles_of(w, dom_script_parent(n));
		if (above == NULL)
			continue;
		add_text(&w->body, "<defs>");
		write_element(w, n, above->styles[CSS_PSEUDO_ELEMENT_NONE],
				true);
		add_text(&w->body, "</defs>");
		css_select_results_destroy(above);
	}
	return outside;
}

/** Remember that an svg element shows others, or forget it. */
static void note_user(html_content *c, dom_node *svg, char *wanted,
		bool missing)
{
	struct html_svg_user **u, *user;

	for (u = &c->svg_users; *u != NULL && (*u)->svg != svg;
			u = &(*u)->next)
		;
	user = *u;
	if (wanted == NULL) {
		if (user != NULL) {
			*u = user->next;
			dom_node_unref(user->svg);
			free(user->wanted);
			free(user);
		}
		return;
	}
	if (user == NULL) {
		user = calloc(1, sizeof(*user));
		if (user == NULL) {
			free(wanted);
			return;
		}
		user->svg = dom_node_ref(svg);
		user->next = c->svg_users;
		c->svg_users = user;
	}
	free(user->wanted);
	user->wanted = wanted;
	user->missing = missing;
}

/* exported function documented in html/xml.h */
void html_svg_forget(html_content *c)
{
	struct html_svg_file *f;

	while (c->svg_users != NULL)
		note_user(c, c->svg_users->svg, NULL, false);
	while ((f = c->svg_files) != NULL) {
		c->svg_files = f->next;
		if (f->h != NULL)
			llcache_handle_release(f->h);
		if (f->root != NULL)
			dom_node_unref(f->root);
		free(f->address);
		free(f);
	}
}

/* exported function documented in html/xml.h */
void html_svg_refresh(html_content *c)
{
	struct html_svg_user *u, *next;
	const char *s;
	dom_node *n;
	size_t length;

	for (u = c->svg_users; u != NULL; u = next) {
		next = u->next;
		if (is_below(u->svg, (dom_node *)c->document) == false) {
			note_user(c, u->svg, NULL, false);
			continue;
		}
		for (s = u->wanted + 1; *s != '\0'; s += length + 1) {
			length = strcspn(s, " ");
			n = find_named(c, s, length);
			if (n != NULL ? u->missing || dom_script_changed(n) >
					c->built_time : u->missing == false) {
				dom_script_change(u->svg);
				break;
			}
		}
	}
}

/** Write an svg element as XML. Returns false without memory. */
static bool write_svg(html_content *c, dom_node *n,
		const css_computed_style *style, struct buffer *out)
{
	struct writer w = { .c = c };
	css_select_results *root = NULL;
	dom_element *top = NULL;
	bool missing = false, ok;

	dom_document_get_document_element(c->document, &top);
	if (top != NULL && (dom_node *)top != n) {
		root = box_get_style(c, NULL, NULL, (dom_node *)top);
		if (root != NULL)
			w.root_style = root->styles[CSS_PSEUDO_ELEMENT_NONE];
	} else {
		w.root_style = style;
	}
	add_text(out, "<svg");
	add_attribute(out, "xmlns", SVG_SPACE);
	add_attribute(out, "ns-inline", "1");
	add_size(out, n);
	add_attributes(&w, out, n, true, false, true, true, true,
			true);
	add_properties(&w, out, style, NULL);
	write_children(&w, n, "svg", style);
	if (write_wanted(&w, n, &missing) && w.wanted.failed == false) {
		note_user(c, n, w.wanted.s, missing);
		w.wanted.s = NULL;
	} else {
		note_user(c, n, NULL, false);
	}
	if (w.colour)
		add_colour(out, style);
	if (w.font)
		add_font(&w, out, NULL, style, NULL);
	if (css_computed_visibility(style) != CSS_VISIBILITY_VISIBLE)
		add_attribute(out, "visibility", "hidden");
	add(out, ">", 1);
	if (w.body.s != NULL)
		add(out, w.body.s, w.body.length);
	add_text(out, "</svg>");
	ok = !(out->failed || w.body.failed || w.ids.failed ||
			w.wanted.failed);
	free(w.body.s);
	free(w.ids.s);
	free(w.wanted.s);
	if (root != NULL)
		css_select_results_destroy(root);
	if (top != NULL)
		dom_node_unref(top);
	return ok;
}

/* exported function documented in html/xml.h */
char *html_svg_write_named(html_content *c, const char *id, size_t *length)
{
	struct writer w = { .c = c };
	struct buffer out = { NULL, 0, 0, false };
	css_select_results *root = NULL;
	dom_element *top = NULL;
	bool missing = false, failed;

	dom_document_get_document_element(c->document, &top);
	if (top == NULL)
		return NULL;
	root = box_get_style(c, NULL, NULL, (dom_node *)top);
	if (root != NULL) {
		w.root_style = root->styles[CSS_PSEUDO_ELEMENT_NONE];
		add_name(&w.wanted, id, strlen(id));
		write_wanted(&w, NULL, &missing);
	}
	if (w.count > 0) {
		add_text(&out, "<svg");
		add_attribute(&out, "xmlns", SVG_SPACE);
		add_attribute(&out, "ns-inline", "1");
		add(&out, ">", 1);
		add(&out, w.body.s, w.body.length);
	}
	failed = out.failed || w.body.failed || w.count == 0;
	free(w.body.s);
	free(w.ids.s);
	free(w.wanted.s);
	if (root != NULL)
		css_select_results_destroy(root);
	dom_node_unref(top);
	if (failed) {
		free(out.s);
		return NULL;
	}
	*length = out.length;
	return out.s;
}

/** Write a colour or a paint for scripts. */
static void dump_paint(FILE *f, const char *value,
		const css_computed_style *style)
{
	css_color colour;

	if (strcasecmp(value, "currentcolor") == 0) {
		css_computed_color(style, &colour);
		fprintf(f, "#%08x", (unsigned int)colour);
	} else if (nscss_parse_colour(value, &colour)) {
		fprintf(f, "#%08x", (unsigned int)colour);
	} else {
		fprintf(f, "%s", value);
	}
}

/* exported function documented in html/xml.h */
void html_svg_dump(FILE *f, dom_node *n, const css_computed_style *style)
{
	dom_string *space = dom_script_namespace(n);
	struct svg_property *p;
	lwc_string *value;
	const char *s;
	char *end;
	double alpha;

	for (p = svg_properties; p != svg_properties + SVG_PROPERTIES; p++) {
		if (p->interned == NULL && lwc_intern_string(p->name,
				strlen(p->name), &p->interned) != lwc_error_ok)
			continue;
		value = css_computed_custom_property(style, p->interned);
		if (value == NULL)
			continue;
		s = lwc_string_data(value);
		fprintf(f, " %s: ", p->name);
		if (strcmp(p->name, "fill") == 0 ||
				strcmp(p->name, "stroke") == 0 ||
				strcmp(p->name, "stop-color") == 0 ||
				strcmp(p->name, "flood-color") == 0 ||
				strcmp(p->name, "lighting-color") == 0) {
			dump_paint(f, s, style);
			continue;
		}
		if (strstr(p->name, "-opacity") != NULL) {
			alpha = strtod(s, &end);
			if (end != s && *end == '%')
				alpha /= 100;
			fprintf(f, "%g", fmin(fmax(alpha, 0), 1));
			continue;
		}
		fprintf(f, "%s", s);
		if (strcmp(p->name, "stroke-width") == 0 ||
				strcmp(p->name, "stroke-dashoffset") == 0) {
			strtod(s, &end);
			if (end != s && *end == '\0')
				fprintf(f, "px");
		}
	}
	if (space != NULL && strcmp(dom_string_data(space), SVG_SPACE) == 0 &&
			html_is_svg(n) == false &&
			css_computed_transform_origin(style) == NULL)
		fprintf(f, " transform-origin: 0px 0px");
	fprintf(f, " ");
}

/** An address that was made for a picture in the document */
struct known_picture {
	char *text;		/**< Text of the picture */
	size_t length;
	nsurl *url;
};

/**
 * Get the address that holds a picture.
 *
 * \param text    Text of the picture, this function frees it
 * \param length  Length of the text
 * \return the address with a reference, or NULL without memory
 */
static nsurl *picture_url(char *text, size_t length)
{
	static struct known_picture known[64];
	static const char head[] = "data:image/svg+xml,";
	static const char hex[] = "0123456789ABCDEF";
	struct known_picture *k;
	uint32_t hash = 2166136261u;
	size_t i, n = sizeof(head) - 1;
	nsurl *u = NULL;
	char *url;

	for (i = 0; i < length; i++)
		hash = (hash ^ (uint8_t)text[i]) * 16777619;
	k = &known[(hash ^ hash >> 16) % 64];
	if (k->url != NULL && k->length == length &&
			memcmp(k->text, text, length) == 0) {
		free(text);
		return nsurl_ref(k->url);
	}

	url = malloc(sizeof(head) + length * 3);
	if (url == NULL) {
		free(text);
		return NULL;
	}
	memcpy(url, head, n);
	for (i = 0; i < length; i++) {
		unsigned char ch = text[i];
		if ((ch >= '0' && ch <= '9') || (ch >= 'A' && ch <= 'Z') ||
				(ch >= 'a' && ch <= 'z'))
			url[n++] = ch;
		else {
			url[n++] = '%';
			url[n++] = hex[ch >> 4];
			url[n++] = hex[ch & 15];
		}
	}
	url[n] = '\0';
	if (nsurl_create(url, &u) != NSERROR_OK) {
		free(text);
		free(url);
		return NULL;
	}
	free(url);
	if (k->url != NULL) {
		nsurl_unref(k->url);
		free(k->text);
	}
	k->text = text;
	k->length = length;
	k->url = nsurl_ref(u);
	return u;
}

bool html_box_svg(dom_node *n, html_content *c, struct box *box,
		bool *convert_children)
{
	struct buffer b = { NULL, 0, 0, false };
	nsurl *u;
	bool ok = true;

	*convert_children = false;
	if (box->style == NULL || ns_computed_display(box->style, false) ==
			CSS_DISPLAY_NONE)
		return true;
	if (write_svg(c, n, box->style, &b) == false) {
		free(b.s);
		return false;
	}
	u = picture_url(b.s, b.length);
	if (u != NULL) {
		box->flags |= IS_REPLACED;
		ok = html_fetch_object(c, u, box, CONTENT_IMAGE, false);
		nsurl_unref(u);
	}
	return ok;
}
