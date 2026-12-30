/*
 * Copyright 2013 Vincent Sanders <vince@netsurf-browser.org>
 *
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
 * Processing for html content css operations.
 */

#include "utils/config.h"

#include <assert.h>
#include <ctype.h>
#include <stdint.h>
#include <string.h>
#include <strings.h>
#include <stdlib.h>
#include <dom/dom.h>
#include <dom/core/script.h>

#include "utils/nsoption.h"
#include "utils/corestrings.h"
#include "utils/log.h"
#include "netsurf/inttypes.h"
#include "netsurf/misc.h"
#include "netsurf/fetch.h"
#include "netsurf/content.h"
#include "utils/file.h"
#include "netsurf/content.h"
#include "content/hlcache.h"
#include "content/adblock.h"
#include "css/css.h"
#include "css/select.h"
#include "desktop/gui_internal.h"

#include "html/styles.h"
#include "html/html.h"
#include "html/rebuild.h"
#include "javascript/js.h"
#include "html/private.h"
#include "html/css.h"
#include "html/rebuild.h"
#include "html/font_details.h"

static nsurl *html_default_stylesheet_url;
static nsurl *html_adblock_stylesheet_url;
static nsurl *html_quirks_stylesheet_url;
static nsurl *html_user_stylesheet_url;

/**
 * Convert css error to netsurf error.
 */
static nserror css_error_to_nserror(css_error error)
{
	switch (error) {
	case CSS_OK:
		return NSERROR_OK;

	case CSS_NOMEM:
		return NSERROR_NOMEM;

	case CSS_BADPARM:
		return NSERROR_BAD_PARAMETER;

	case CSS_INVALID:
		return NSERROR_INVALID;

	case CSS_FILENOTFOUND:
		return NSERROR_NOT_FOUND;

	case CSS_NEEDDATA:
		return NSERROR_NEED_DATA;

	case CSS_BADCHARSET:
		return NSERROR_BAD_ENCODING;

	case CSS_EOF:
	case CSS_IMPORTS_PENDING:
	case CSS_PROPERTY_NOT_SET:
	default:
		break;
	}
	return NSERROR_CSS;
}


/** Send the waiting events of the style sheets to their elements. */
static void send_sheet_events(void *pw)
{
	html_content *c = pw;
	const char *event;
	dom_node *node;
	unsigned int i;

	for (i = STYLESHEET_START; i < c->stylesheet_count; i++) {
		event = c->stylesheets[i].event;
		node = c->stylesheets[i].node;
		if (event == NULL || node == NULL)
			continue;
		c->stylesheets[i].event = NULL;
		dom_node_ref(node);
		if (c->jsthread != NULL)
			js_fire_event(c->jsthread, event, c->document, node);
		dom_node_unref(node);
	}
	html_check_load(c);
}

/** Plan an event for the element of a style sheet. */
static void plan_sheet_event(html_content *c, struct html_stylesheet *s,
		const char *event)
{
	if (s->node == NULL)
		return;
	s->event = event;
	guit->misc->schedule(0, send_sheet_events, c);
}

/* exported interface documented in html/css.h */
bool html_css_events_waiting(html_content *c)
{
	unsigned int i;

	for (i = STYLESHEET_START; i < c->stylesheet_count; i++)
		if (c->stylesheets[i].event != NULL)
			return true;
	return false;
}

/* exported interface documented in html/css.h */
bool html_css_blocks_scripts(html_content *c)
{
	struct html_stylesheet *s;
	unsigned int i;

	for (i = STYLESHEET_START; i < c->stylesheet_count; i++) {
		s = &c->stylesheets[i];
		if (s->blocking && s->node != NULL && s->sheet != NULL &&
				content_get_status(s->sheet) !=
				CONTENT_STATUS_DONE)
			return true;
	}
	return false;
}

/** Whether an element is a link to a sheet that is off unless the page asks
 * for it. */
static bool is_alternate(dom_node *node)
{
	dom_html_element_type tag = DOM_HTML_ELEMENT_TYPE__UNKNOWN;
	dom_string *rel = NULL;
	bool alternate;

	dom_html_element_get_tag_type(node, &tag);
	if (tag != DOM_HTML_ELEMENT_TYPE_LINK)
		return false;
	dom_element_get_attribute(node, corestring_dom_rel, &rel);
	alternate = rel != NULL && strcasestr(dom_string_data(rel),
			"alternate") != NULL;
	if (rel != NULL)
		dom_string_unref(rel);
	return alternate;
}

/** Whether a script took the attribute "disabled" away from a link. */
static bool is_enabled(dom_node *node)
{
	void *enabled = NULL;

	dom_node_get_user_data(node, corestring_dom_disabled, &enabled);
	return enabled != NULL;
}

/* exported interface documented in html/css.h */
void html_css_enable_link(html_content *c, dom_node *node)
{
	void *old;

	dom_node_set_user_data(node, corestring_dom_disabled, node, NULL,
			&old);
	c->sheets_dirty = c->sheets_replaced = true;
}

/** Tell if scripts have to wait for the sheet of an element. */
static bool sheet_blocks(dom_node *node)
{
	dom_string *media = NULL;
	bool blocks;

	if (html_runs_page_script() || is_alternate(node))
		return false;
	dom_element_get_attribute(node, corestring_dom_media, &media);
	blocks = media == NULL || strcasecmp(dom_string_data(media),
			"print") != 0;
	if (media != NULL)
		dom_string_unref(media);
	return blocks;
}

/** Note that a style sheet has new rules. */
static void sheet_is_new(struct html_stylesheet *s)
{
	static unsigned int serial;

	s->serial = ++serial;
}

/**
 * Callback for fetchcache() for stylesheets.
 */
static nserror
html_convert_css_callback(hlcache_handle *css,
			  const hlcache_event *event,
			  void *pw)
{
	html_content *parent = pw;
	unsigned int i;
	struct html_stylesheet *s;

	/* Find sheet */
	for (i = 0, s = parent->stylesheets;
	     i != parent->stylesheet_count;
	     i++, s++) {
		if (s->sheet == css)
			break;
	}

	assert(i != parent->stylesheet_count);

	switch (event->type) {

	case CONTENT_MSG_DONE:
		NSLOG(netsurf, INFO, "done stylesheet slot %d '%s'", i,
		      nsurl_access(hlcache_handle_get_url(css)));
		sheet_is_new(s);
		plan_sheet_event(parent, s, "load");
		parent->base.active--;
		NSLOG(netsurf, INFO, "%d fetches active", parent->base.active);
		break;

	case CONTENT_MSG_ERROR:
		NSLOG(netsurf, INFO, "stylesheet %s failed: %s",
		      nsurl_access(hlcache_handle_get_url(css)),
		      event->data.errordata.errormsg);

		hlcache_handle_release(css);
		s->sheet = NULL;
		sheet_is_new(s);
		plan_sheet_event(parent, s, "error");
		parent->base.active--;
		NSLOG(netsurf, INFO, "%d fetches active", parent->base.active);
		break;

	case CONTENT_MSG_POINTER:
		/* Really don't want this to continue after the switch */
		return NSERROR_OK;

	default:
		break;
	}

	if (parent->select_ctx != NULL) {
		parent->sheets_dirty = parent->sheets_replaced = true;
		html_dirty(parent);
	}
	html_script_sheets_changed(parent);
	if (html_can_begin_conversion(parent)) {
		html_begin_conversion(parent);
	}

	return NSERROR_OK;
}


static nserror
html_stylesheet_from_domnode(html_content *c,
			     dom_node *node,
			     nsurl *base,
			     hlcache_handle **sheet)
{
	hlcache_child_context child;
	dom_string *style;
	nsurl *url;
	dom_exception exc;
	nserror error;
	uint32_t key;
	char urlbuf[64];

	child.charset = c->encoding;
	child.quirks = c->base.quirks;

	exc = dom_node_get_user_data(node, corestring_dom___ns_key_sheet_text,
			&style);
	if (exc == DOM_NO_ERR && style != NULL)
		dom_string_ref(style);
	else
		exc = dom_node_get_text_content(node, &style);
	if ((exc != DOM_NO_ERR) || (style == NULL)) {
		NSLOG(netsurf, INFO, "No text content");
		return NSERROR_OK;
	}

	error = html_css_fetcher_add_item(style, base, &key);
	if (error != NSERROR_OK) {
		dom_string_unref(style);
		return error;
	}

	dom_string_unref(style);

	snprintf(urlbuf, sizeof(urlbuf), "x-ns-css:%"PRIu32"", key);

	error = nsurl_create(urlbuf, &url);
	if (error != NSERROR_OK) {
		return error;
	}

	error = hlcache_handle_retrieve(url, 0,
			content_get_url(&c->base), NULL,
			html_convert_css_callback, c, &child, CONTENT_CSS,
			sheet);
	if (error != NSERROR_OK) {
		nsurl_unref(url);
		return error;
	}

	nsurl_unref(url);

	c->base.active++;
	NSLOG(netsurf, INFO, "%d fetches active", c->base.active);

	return NSERROR_OK;
}


/**
 * Process an inline stylesheet in the document.
 *
 * \param  c      content structure
 * \param  style  xml node of style element
 * \return  true on success, false if an error occurred
 */
static struct html_stylesheet *
html_create_style_element(html_content *c, dom_node *style)
{
	dom_string *val;
	dom_exception exc;
	struct html_stylesheet *stylesheets;

	/* type='text/css', or not present (invalid but common) */
	exc = dom_element_get_attribute(style, corestring_dom_type, &val);
	if (exc == DOM_NO_ERR && val != NULL) {
		if (!dom_string_caseless_lwc_isequal(val,
				corestring_lwc_text_css)) {
			dom_string_unref(val);
			return NULL;
		}
		dom_string_unref(val);
	}

	/* Extend array */
	stylesheets = realloc(c->stylesheets,
			      sizeof(struct html_stylesheet) *
			      (c->stylesheet_count + 1));
	if (stylesheets == NULL) {

		content_broadcast_error(&c->base, NSERROR_NOMEM, NULL);
		return false;

	}
	c->stylesheets = stylesheets;

	memset(&c->stylesheets[c->stylesheet_count], 0,
			sizeof(struct html_stylesheet));
	c->stylesheets[c->stylesheet_count].node = dom_node_ref(style);
	c->stylesheets[c->stylesheet_count].blocking = sheet_blocks(style);
	c->stylesheet_count++;

	return c->stylesheets + (c->stylesheet_count - 1);
}


static bool
html_css_process_modified_style(html_content *c, struct html_stylesheet *s)
{
	hlcache_handle *sheet = NULL;
	nserror error;

	error = html_stylesheet_from_domnode(c, s->node,
			s->base != NULL ? s->base : c->base_url, &sheet);
	if (error != NSERROR_OK) {
		NSLOG(netsurf, INFO, "Failed to update sheet");
		content_broadcast_error(&c->base, error, NULL);
		return false;
	}

	if (sheet != NULL) {
		NSLOG(netsurf, INFO, "Updating sheet %p with %p", s->sheet,
		      sheet);

		if (s->sheet != NULL) {
			switch (content_get_status(s->sheet)) {
			case CONTENT_STATUS_DONE:
				break;
			default:
				hlcache_handle_abort(s->sheet);
				c->base.active--;
				NSLOG(netsurf, INFO, "%d fetches active",
				      c->base.active);
			}
			hlcache_handle_release(s->sheet);
		}
		s->sheet = sheet;
	}

	s->modified = false;

	return true;
}


/** Keep a sheet that is no longer used until the styles are made again. */
static void retire_sheet(html_content *c, css_stylesheet *sheet)
{
	css_stylesheet **all;

	if (sheet == NULL)
		return;
	all = realloc(c->old_sheets, (c->old_sheet_count + 1) *
			sizeof(css_stylesheet *));
	if (all == NULL)
		return;
	c->old_sheets = all;
	c->old_sheets[c->old_sheet_count++] = sheet;
}

/** Parse a style element at once, unless it needs other files. */
static bool process_direct(html_content *c, struct html_stylesheet *s)
{
	dom_string *text = NULL;
	css_stylesheet *sheet;
	bool by_script;

	dom_node_get_user_data(s->node, corestring_dom___ns_key_sheet_text,
			&text);
	by_script = text != NULL;
	if (by_script)
		dom_string_ref(text);
	else
		dom_node_get_text_content(s->node, &text);
	sheet = nscss_create_sheet((const uint8_t *)(text != NULL ?
			dom_string_data(text) : ""), text != NULL ?
			dom_string_byte_length(text) : 0, "UTF-8",
			nsurl_access(s->base != NULL ? s->base : c->base_url),
			c->quirks != DOM_DOCUMENT_QUIRKS_MODE_NONE);
	if (text != NULL)
		dom_string_unref(text);
	if (sheet != NULL && by_script == false) {
		sheet_is_new(s);
		plan_sheet_event(c, s, "load");
	}
	retire_sheet(c, s->direct);
	s->direct = sheet;
	return sheet != NULL;
}

/* exported interface documented in html/css.h */
void html_css_refresh_styles(html_content *c)
{
	unsigned int i;

	for (i = 0; i != c->stylesheet_count; i++) {
		if (c->stylesheets[i].modified == false)
			continue;
		if (process_direct(c, &c->stylesheets[i])) {
			if (c->stylesheets[i].sheet != NULL)
				hlcache_handle_release(c->stylesheets[i].sheet);
			c->stylesheets[i].sheet = NULL;
			c->stylesheets[i].modified = false;
		} else {
			html_css_process_modified_style(c, &c->stylesheets[i]);
			c->sheets_replaced = true;
		}
		c->sheets_dirty = true;
	}
}

/** Free style sheets that were replaced. */
void html_css_free_old_sheets(html_content *c)
{
	while (c->old_sheet_count > 0)
		css_stylesheet_destroy(c->old_sheets[--c->old_sheet_count]);
	free(c->old_sheets);
	c->old_sheets = NULL;
}

/** Update the changed style elements and go on with the page. */
static void html_css_process_modified_styles(void *pw)
{
	html_content *c = pw;
	unsigned int i;

	html_css_refresh_styles(c);
	for (i = 0; i != c->stylesheet_count; i++) {
		if (c->stylesheets[i].modified) {
			guit->misc->schedule(1000,
					html_css_process_modified_styles, c);
			return;
		}
	}
	if (c->select_ctx != NULL && c->early_layout == false)
		html_dirty(c);
	else if (c->base.status == CONTENT_STATUS_LOADING &&
			html_can_begin_conversion(c))
		html_begin_conversion(c);
}


/* exported function documented in html/css.h */
bool html_css_update_style(html_content *c, dom_node *style)
{
	unsigned int i;
	struct html_stylesheet *s;

	/* Find sheet */
	for (i = 0, s = c->stylesheets;	i != c->stylesheet_count; i++, s++) {
		if (s->node == style)
			break;
	}
	if (i == c->stylesheet_count) {
		s = html_create_style_element(c, style);
	}
	if (s == NULL) {
		NSLOG(netsurf, INFO,
		      "Could not find or create inline stylesheet for %p",
		      style);
		return false;
	}

	s->modified = true;

	guit->misc->schedule(0, html_css_process_modified_styles, c);

	return true;
}


/* exported function documented in html/css.h */
bool html_css_process_style(html_content *c, dom_node *node)
{
	unsigned int i;
	struct html_stylesheet *s;

	/* Find sheet */
	for (i = 0, s = c->stylesheets;	i != c->stylesheet_count; i++, s++) {
		if (s->node == node)
			break;
	}

		/* Should already exist */
	if (i == c->stylesheet_count) {
		return false;
	}

	return true;
}


/** Test if an element has an attribute. */
static bool has_attribute(dom_node *node, dom_string *name)
{
	bool has = false;

	dom_element_has_attribute(node, name, &has);
	return has;
}

/** Take the sheet away from a link element. */
static void forget_link(html_content *c, dom_node *node)
{
	dom_string *old = NULL;
	unsigned int i;

	dom_node_set_user_data(node, corestring_dom___ns_key_sheet_text, NULL,
			NULL, &old);
	if (old != NULL)
		dom_string_unref(old);

	for (i = STYLESHEET_START; i < c->stylesheet_count; i++) {
		if (c->stylesheets[i].node != node)
			continue;
		dom_node_unref(node);
		c->stylesheets[i].node = NULL;
		c->stylesheets[i].event = NULL;
	}
}

/** Send a load event to a link that asks for a file in advance. The file itself
 * is only fetched when the page uses it. */
static void note_preload(html_content *c, dom_node *node)
{
	struct html_stylesheet *all;

	forget_link(c, node);
	all = realloc(c->stylesheets, sizeof(struct html_stylesheet) *
			(c->stylesheet_count + 1));
	if (all == NULL)
		return;
	c->stylesheets = all;
	memset(&all[c->stylesheet_count], 0, sizeof(struct html_stylesheet));
	all[c->stylesheet_count].node = dom_node_ref(node);
	plan_sheet_event(c, &all[c->stylesheet_count++], "load");
}

/* exported interface documented in html/css.h */
void html_css_update_link(html_content *c, dom_node *node)
{
	dom_string *rel = NULL, *href = NULL;
	struct html_stylesheet *s = NULL;
	nsurl *url = NULL;
	unsigned int i;
	bool is_sheet;

	for (i = STYLESHEET_START; i < c->stylesheet_count; i++)
		if (c->stylesheets[i].node == node)
			s = &c->stylesheets[i];
	dom_element_get_attribute(node, corestring_dom_rel, &rel);
	dom_element_get_attribute(node, corestring_dom_href, &href);
	is_sheet = rel != NULL && href != NULL && has_attribute(node,
			corestring_dom_disabled) == false && strcasestr(
			dom_string_data(rel), "stylesheet") != NULL;
	if (href != NULL)
		nsurl_join(c->base_url, dom_string_data(href), &url);
	if (s != NULL && (is_sheet == false || url == NULL || s->base == NULL ||
			nsurl_compare(url, s->base, NSURL_COMPLETE) == false)) {
		forget_link(c, node);
		s = NULL;
	}
	if (s == NULL && is_sheet)
		html_css_process_link(c, node);
	c->sheets_dirty = c->sheets_replaced = true;
	if (url != NULL)
		nsurl_unref(url);
	if (rel != NULL)
		dom_string_unref(rel);
	if (href != NULL)
		dom_string_unref(href);
}

/* exported interface documented in html/css.h */
unsigned int html_css_sheet_serial(html_content *c, dom_node *node)
{
	unsigned int i;

	for (i = STYLESHEET_START; i < c->stylesheet_count; i++)
		if (c->stylesheets[i].node == node)
			return c->stylesheets[i].serial;
	return 0;
}

/* exported interface documented in html/css.h */
const char *html_css_sheet_text(html_content *c, dom_node *node,
		const unsigned int *path, unsigned int depth, size_t *size,
		const char **url)
{
	hlcache_handle *sheet = NULL;
	struct nscss_import *imports;
	unsigned int i;
	uint32_t count;

	for (i = STYLESHEET_START; i < c->stylesheet_count; i++)
		if (c->stylesheets[i].node == node)
			sheet = c->stylesheets[i].sheet;
	for (i = 0; i < depth && sheet != NULL; i++) {
		if (hlcache_handle_get_content(sheet) == NULL)
			return NULL;
		imports = nscss_get_imports(sheet, &count);
		sheet = path[i] < count ? imports[path[i]].c : NULL;
	}
	if (sheet == NULL || hlcache_handle_get_content(sheet) == NULL ||
			content_get_status(sheet) != CONTENT_STATUS_DONE)
		return NULL;
	*url = nsurl_access(hlcache_handle_get_url(sheet));
	return (const char *)content__get_source_data(
			hlcache_handle_get_content(sheet), size);
}

/** Stop using one of the sheets that scripts gave to a tree. */
static void drop_adopted(html_content *c, unsigned int at)
{
	struct html_adopted *a = &c->adopted_sheets[at];
	struct html_shared_sheet *shared = a->shared, **link;

	if (a->root != NULL)
		dom_node_unref(a->root);
	c->adopted_sheet_count--;
	memmove(a, a + 1, (c->adopted_sheet_count - at) * sizeof(*a));
	if (--shared->uses > 0)
		return;
	for (link = &c->shared_sheets; *link != shared;
			link = &(*link)->next)
		;
	*link = shared->next;
	retire_sheet(c, shared->sheet);
	free(shared);
}

/** Find a sheet of scripts, or make it if there is a text. */
static struct html_shared_sheet *get_shared(html_content *c, unsigned int id,
		const char *text, size_t size)
{
	struct html_shared_sheet *s;

	for (s = c->shared_sheets; s != NULL; s = s->next)
		if (s->id == id)
			return s;
	if (text == NULL)
		return NULL;
	s = calloc(1, sizeof(*s));
	if (s == NULL)
		return NULL;
	s->id = id;
	s->sheet = nscss_create_sheet((const uint8_t *)text, size, "UTF-8",
			nsurl_access(c->base_url),
			c->quirks != DOM_DOCUMENT_QUIRKS_MODE_NONE);
	s->next = c->shared_sheets;
	c->shared_sheets = s;
	return s;
}

/* exported interface documented in html/css.h */
bool html_css_adopt_sheet(html_content *c, dom_node *root, unsigned int index,
		unsigned int id, const char *text, size_t size)
{
	struct html_shared_sheet *shared = NULL;
	struct html_adopted *all;
	unsigned int i;

	if (id != 0) {
		shared = get_shared(c, id, text, size);
		if (shared == NULL)
			return false;
		shared->uses++;
	}
	c->sheets_dirty = true;
	for (i = c->adopted_sheet_count; i-- > 0; )
		if (c->adopted_sheets[i].root == root && (id == 0 ?
				c->adopted_sheets[i].index >= index :
				c->adopted_sheets[i].index == index))
			drop_adopted(c, i);
	if (shared == NULL)
		return true;
	all = realloc(c->adopted_sheets, (c->adopted_sheet_count + 1) *
			sizeof(*all));
	if (all == NULL)
		return true;
	c->adopted_sheets = all;
	for (i = c->adopted_sheet_count; i > 0 && all[i - 1].root == root &&
			all[i - 1].index > index; i--)
		all[i] = all[i - 1];
	all[i].root = root == NULL ? NULL : dom_node_ref(root);
	all[i].index = index;
	all[i].shared = shared;
	c->adopted_sheet_count++;
	return true;
}

/* exported function documented in html/css.h */
bool html_css_process_link(html_content *htmlc, dom_node *node)
{
	dom_string *rel, *type_attr, *href;
	struct html_stylesheet *stylesheets;
	nsurl *joined;
	dom_exception exc;
	nserror ns_error;
	hlcache_child_context child;

	/* rel=<space separated list, including 'stylesheet'> */
	exc = dom_element_get_attribute(node, corestring_dom_rel, &rel);
	if (exc != DOM_NO_ERR || rel == NULL)
		return true;

	if (strcasestr(dom_string_data(rel), "stylesheet") == NULL) {
		if (strcasestr(dom_string_data(rel), "preload") != NULL ||
				strcasestr(dom_string_data(rel),
				"prefetch") != NULL)
			note_preload(htmlc, node);
		dom_string_unref(rel);
		return true;
	}
	dom_string_unref(rel);

	if (nsoption_bool(author_level_css) == false ||
			has_attribute(node, corestring_dom_disabled)) {
		return true;
	}

	/* type='text/css' or not present */
	exc = dom_element_get_attribute(node, corestring_dom_type, &type_attr);
	if (exc == DOM_NO_ERR && type_attr != NULL) {
		if (!dom_string_caseless_lwc_isequal(type_attr,
				corestring_lwc_text_css)) {
			dom_string_unref(type_attr);
			return true;
		}
		dom_string_unref(type_attr);
	}

	/* href='...' */
	exc = dom_element_get_attribute(node, corestring_dom_href, &href);
	if (exc != DOM_NO_ERR || href == NULL)
		return true;

	/* TODO: only the first preferred stylesheets (ie.
	 * those with a title attribute) should be loaded
	 * (see HTML4 14.3) */

	ns_error = nsurl_join(htmlc->base_url, dom_string_data(href), &joined);
	if (ns_error != NSERROR_OK) {
		dom_string_unref(href);
		goto no_memory;
	}
	dom_string_unref(href);

	NSLOG(netsurf, INFO, "linked stylesheet %i '%s'",
	      htmlc->stylesheet_count, nsurl_access(joined));

	/* extend stylesheets array to allow for new sheet */
	stylesheets = realloc(htmlc->stylesheets,
			      sizeof(struct html_stylesheet) *
			      (htmlc->stylesheet_count + 1));
	if (stylesheets == NULL) {
		nsurl_unref(joined);
		ns_error = NSERROR_NOMEM;
		goto no_memory;
	}

	htmlc->stylesheets = stylesheets;
	forget_link(htmlc, node);
	memset(&htmlc->stylesheets[htmlc->stylesheet_count], 0,
			sizeof(struct html_stylesheet));
	htmlc->stylesheets[htmlc->stylesheet_count].node = dom_node_ref(node);
	htmlc->stylesheets[htmlc->stylesheet_count].base = nsurl_ref(joined);
	htmlc->stylesheets[htmlc->stylesheet_count].blocking =
			sheet_blocks(node);

	/* start fetch */
	child.charset = htmlc->encoding;
	child.quirks = htmlc->base.quirks;

	ns_error = hlcache_handle_retrieve(joined, 0,
			content_get_url(&htmlc->base),
			NULL, html_convert_css_callback,
			htmlc, &child, CONTENT_CSS,
			&htmlc->stylesheets[htmlc->stylesheet_count].sheet);

	nsurl_unref(joined);

	if (ns_error != NSERROR_OK)
		goto no_memory;

	htmlc->stylesheet_count++;

	htmlc->base.active++;
	NSLOG(netsurf, INFO, "%d fetches active", htmlc->base.active);

	return true;

no_memory:
	content_broadcast_error(&htmlc->base, ns_error, NULL);
	return false;
}


/* exported interface documented in html/html.h */
struct html_stylesheet *html_get_stylesheets(hlcache_handle *h, unsigned int *n)
{
	html_content *c = (html_content *) hlcache_handle_get_content(h);

	assert(c != NULL);
	assert(n != NULL);

	*n = c->stylesheet_count;

	return c->stylesheets;
}


/* exported function documented in html/css.h */
bool html_css_saw_insecure_stylesheets(html_content *html)
{
	struct html_stylesheet *s;
	unsigned int i;

	for (i = 0, s = html->stylesheets; i < html->stylesheet_count;
	     i++, s++) {
		if (s->sheet != NULL) {
			if (content_saw_insecure_objects(s->sheet)) {
				return true;
			}
		}
	}

	return false;
}


/* exported function documented in html/css.h */
nserror html_css_free_stylesheets(html_content *html)
{
	unsigned int i;

	guit->misc->schedule(-1, html_css_process_modified_styles, html);
	guit->misc->schedule(-1, send_sheet_events, html);

	for (i = 0; i != html->stylesheet_count; i++) {
		if (html->stylesheets[i].sheet != NULL) {
			hlcache_handle_release(html->stylesheets[i].sheet);
		}
		if (html->stylesheets[i].direct != NULL &&
				(i >= STYLESHEET_START ||
				i == STYLESHEET_ADBLOCK_PAGE))
			css_stylesheet_destroy(html->stylesheets[i].direct);
		if (html->stylesheets[i].node != NULL) {
			dom_node_unref(html->stylesheets[i].node);
		}
		if (html->stylesheets[i].base != NULL)
			nsurl_unref(html->stylesheets[i].base);
	}
	free(html->stylesheets);
	while (html->adopted_sheet_count > 0)
		drop_adopted(html, html->adopted_sheet_count - 1);
	free(html->adopted_sheets);
	html_css_forget_used(html);
	html->adopted_sheets = NULL;
	html_css_free_old_sheets(html);

	return NSERROR_OK;
}


/**
 * Get a style sheet of the browser.
 *
 * It is read once and kept, so a script at the start of a page can already
 * see the final styles.
 */
static css_stylesheet *browser_sheet(const char *name)
{
	static struct {
		const char *name;
		css_stylesheet *sheet;
	} sheets[2];
	char *path = NULL, *text;
	nsurl *url;
	FILE *f;
	long size;
	int i;

	for (i = 0; i < 2 && sheets[i].name != NULL; i++)
		if (strcmp(sheets[i].name, name) == 0)
			return sheets[i].sheet;
	if (i == 2)
		return NULL;
	sheets[i].name = name;

	url = guit->fetch->get_resource_url(name);
	if (url == NULL)
		return NULL;
	if (guit->file->nsurl_to_path(url, &path) == NSERROR_OK) {
		f = fopen(path, "rb");
		if (f != NULL) {
			fseek(f, 0, SEEK_END);
			size = ftell(f);
			rewind(f);
			text = malloc(size > 0 ? size : 1);
			if (text != NULL && fread(text, 1, size, f) ==
					(size_t)size)
				sheets[i].sheet = nscss_create_sheet(
						(const uint8_t *)text, size,
						"UTF-8", nsurl_access(url),
						false);
			free(text);
			fclose(f);
		}
		free(path);
	}
	nsurl_unref(url);
	return sheets[i].sheet;
}


/* exported function documented in html/css.h */
nserror html_css_quirks_stylesheets(html_content *c)
{
	if (c->quirks == DOM_DOCUMENT_QUIRKS_MODE_FULL)
		c->stylesheets[STYLESHEET_QUIRKS].direct =
				browser_sheet("quirks.css");
	return NSERROR_OK;
}


/** Add the style sheets that hide advertisements. */
static void add_blocking_sheets(html_content *c)
{
	static css_stylesheet *common;
	const char *page = nsurl_access(content_get_url(&c->base)), *text;
	char *own;
	size_t length;
	bool with_common;

	own = adblock_page_css(page, &with_common);
	if (own != NULL)
		c->stylesheets[STYLESHEET_ADBLOCK_PAGE].direct =
				nscss_create_sheet((const uint8_t *) own,
				strlen(own), "UTF-8", page, false);
	free(own);
	if (with_common == false)
		return;
	if (common == NULL) {
		text = adblock_common_css(&length);
		if (text != NULL)
			common = nscss_create_sheet((const uint8_t *) text,
					length, "UTF-8", "resource:adblock.css",
					false);
	}
	c->stylesheets[STYLESHEET_ADBLOCK].direct = common;
}

/* exported function documented in html/css.h */
nserror html_css_new_stylesheets(html_content *c)
{
	nserror ns_error;
	hlcache_child_context child;

	if (c->stylesheets != NULL) {
		return NSERROR_OK; /* already initialised */
	}

	/* stylesheet 0 is the base style sheet,
	 * stylesheet 1 is the quirks mode style sheet,
	 * stylesheet 2 is the adblocking stylesheet,
	 * stylesheet 3 is the adblocking stylesheet of the site,
	 * stylesheet 4 is the user stylesheet */
	c->stylesheets = calloc(STYLESHEET_START,
			sizeof(struct html_stylesheet));
	if (c->stylesheets == NULL) {
		return NSERROR_NOMEM;
	}

	c->stylesheets[STYLESHEET_BASE].sheet = NULL;
	c->stylesheets[STYLESHEET_QUIRKS].sheet = NULL;
	c->stylesheets[STYLESHEET_ADBLOCK].sheet = NULL;
	c->stylesheets[STYLESHEET_ADBLOCK_PAGE].sheet = NULL;
	c->stylesheets[STYLESHEET_USER].sheet = NULL;
	c->stylesheet_count = STYLESHEET_START;

	child.charset = c->encoding;
	child.quirks = c->base.quirks;

	c->stylesheets[STYLESHEET_BASE].direct = browser_sheet("default.css");

	if (nsoption_bool(block_advertisements))
		add_blocking_sheets(c);

	ns_error = hlcache_handle_retrieve(html_user_stylesheet_url, 0,
			content_get_url(&c->base), NULL,
			html_convert_css_callback, c, &child, CONTENT_CSS,
			&c->stylesheets[STYLESHEET_USER].sheet);
	if (ns_error != NSERROR_OK) {
		return ns_error;
	}

	c->base.active++;
	NSLOG(netsurf, INFO, "%d fetches active", c->base.active);

	return ns_error;
}


/** Get the name of a set of style sheets that an element belongs to, or NULL. */
static dom_string *sheet_title(dom_node *node)
{
	dom_string *title = NULL;

	dom_element_get_attribute(node, corestring_dom_title, &title);
	if (title != NULL && dom_string_byte_length(title) == 0) {
		dom_string_unref(title);
		title = NULL;
	}
	return title;
}

/** Get the name of the set of style sheets in use: the first one, or NULL. */
static dom_string *preferred_title(html_content *c)
{
	dom_string *title;
	unsigned int i;

	for (i = STYLESHEET_START; i < c->stylesheet_count; i++) {
		if (c->stylesheets[i].node == NULL ||
				c->stylesheets[i].order == 0 ||
				is_alternate(c->stylesheets[i].node))
			continue;
		title = sheet_title(c->stylesheets[i].node);
		if (title != NULL)
			return title;
	}
	return NULL;
}

/**
 * Test if the sheet of an element is not used: the element is disabled, or it
 * belongs to another named set than the one in use.
 */
static bool is_switched_off(dom_node *node, dom_string *preferred)
{
	dom_html_element_type tag = DOM_HTML_ELEMENT_TYPE__UNKNOWN;
	dom_string *title;
	bool off;

	dom_html_element_get_tag_type(node, &tag);
	if (tag == DOM_HTML_ELEMENT_TYPE_LINK &&
			has_attribute(node, corestring_dom_disabled))
		return true;
	if (is_alternate(node))
		return is_enabled(node) == false;
	title = sheet_title(node);
	if (title == NULL)
		return false;
	off = preferred != NULL && dom_string_isequal(title, preferred) ==
			false;
	dom_string_unref(title);
	return off;
}

/** Get the element around a style element, or NULL. */
static dom_node *owner_of(dom_node *node)
{
	dom_node *parent = NULL;
	dom_node_type type;

	if (dom_node_get_parent_node(node, &parent) != DOM_NO_ERR ||
			parent == NULL)
		return NULL;
	if (dom_node_get_node_type(parent, &type) != DOM_NO_ERR ||
			type != DOM_ELEMENT_NODE) {
		dom_node_unref(parent);
		return NULL;
	}
	dom_node_unref(parent);
	return parent;
}

/** Add a sheet to a list of sheets. */
static bool use_sheet(struct html_used_sheet **list, unsigned int *count,
		css_stylesheet *sheet, css_origin origin, dom_node *node,
		dom_node *root)
{
	struct html_used_sheet *all;

	if (sheet == NULL)
		return true;
	all = realloc(*list, (*count + 1) * sizeof(*all));
	if (all == NULL)
		return false;
	*list = all;
	all += (*count)++;
	memset(all, 0, sizeof(*all));
	all->sheet = sheet;
	all->origin = origin;
	if (node != NULL) {
		dom_element_get_attribute(node, corestring_dom_media,
				&all->media);
		all->owner = owner_of(node);
	}
	if (all->media != NULL && dom_string_byte_length(all->media) == 0) {
		dom_string_unref(all->media);
		all->media = NULL;
	}
	if (root != NULL && dom_script_host(root) != NULL)
		all->root = dom_node_ref(root);
	return true;
}

/** Free a list of sheets. */
static void free_used(struct html_used_sheet *list, unsigned int count)
{
	unsigned int i;

	for (i = 0; i < count; i++) {
		if (list[i].media != NULL)
			dom_string_unref(list[i].media);
		if (list[i].root != NULL)
			dom_node_unref(list[i].root);
	}
	free(list);
}

/** Make the list of the sheets that apply to the page now. */
static bool find_used(html_content *c, struct html_used_sheet **list,
		unsigned int *count)
{
	dom_string *preferred = preferred_title(c);
	const struct html_stylesheet *hsheet;
	css_stylesheet *sheet;
	css_origin origin;
	uint32_t i, place;
	bool ok = true;

	for (place = STYLESHEET_BASE; ok && place != STYLESHEET_START +
			c->stylesheet_count; place++) {
		i = place;
		if (place >= STYLESHEET_START) {
			for (i = STYLESHEET_START; i < c->stylesheet_count; i++)
				if (c->stylesheets[i].order == place -
						STYLESHEET_START + 1)
					break;
			if (i == c->stylesheet_count)
				continue;
		}
		hsheet = &c->stylesheets[i];
		sheet = NULL;
		origin = i < STYLESHEET_ADBLOCK ? CSS_ORIGIN_UA :
				i < STYLESHEET_START ? CSS_ORIGIN_USER :
				CSS_ORIGIN_AUTHOR;
		if (hsheet->direct != NULL)
			sheet = hsheet->direct;
		else if (hsheet->sheet != NULL &&
				hlcache_handle_get_content(hsheet->sheet) !=
				NULL && content_get_status(hsheet->sheet) ==
				CONTENT_STATUS_DONE)
			sheet = nscss_get_stylesheet(hsheet->sheet);
		if (hsheet->node != NULL && is_switched_off(hsheet->node,
				preferred))
			sheet = NULL;
		ok = use_sheet(list, count, sheet, origin, hsheet->node,
				hsheet->node == NULL ? NULL :
				dom_script_root(hsheet->node));
		if (ok && sheet != NULL && hsheet->direct == NULL)
			(*list)[*count - 1].loaded = hsheet->serial;
	}
	if (preferred != NULL)
		dom_string_unref(preferred);

	for (i = c->adopted_sheet_count; i-- > 0; )
		if (c->adopted_sheets[i].root != NULL && dom_script_host(
				c->adopted_sheets[i].root) == NULL)
			drop_adopted(c, i);
	for (i = 0; ok && i < c->adopted_sheet_count; i++)
		ok = use_sheet(list, count, c->adopted_sheets[i].shared->sheet,
				CSS_ORIGIN_AUTHOR, NULL,
				c->adopted_sheets[i].root);
	return ok;
}

/** Add a sheet of the list to a selection context. */
static css_error append_used(css_select_ctx *ctx,
		const struct html_used_sheet *used)
{
	const char *media = used->media == NULL ? "all" :
			dom_string_data(used->media);
	css_error error;

	if (used->root != NULL)
		error = css_select_ctx_append_tree_sheet(ctx, used->sheet,
				media, used->root);
	else
		error = css_select_ctx_append_sheet(ctx, used->sheet,
				used->origin, media);
	if (error == CSS_OK && used->owner != NULL)
		css_select_ctx_set_owner(ctx, used->owner);
	return error;
}

/** Take note of the names that the sheets give to font features. */
static void sheets_are_new(html_content *c, css_select_ctx *ctx)
{
	c->selections++;
	font_details_find_names(&c->unit_len_ctx, ctx, &c->media,
			&c->unit_len_ctx);
}

/** Tell if two entries of a list are for the same use of a sheet. */
static bool is_same_use(const struct html_used_sheet *a,
		const struct html_used_sheet *b)
{
	return a->sheet == b->sheet && a->loaded == b->loaded &&
			a->origin == b->origin &&
			a->owner == b->owner && a->root == b->root &&
			(a->media == b->media || (a->media != NULL &&
			b->media != NULL &&
			dom_string_isequal(a->media, b->media)));
}

/**
 * Mark the elements that change when the page uses another list of sheets.
 *
 * \param c      the page
 * \param now    the new list
 * \param count  its length
 * \param ctx    selection context for the new list
 * \return false if it is not known which elements change
 */
static bool mark_difference(html_content *c, const struct html_used_sheet *now,
		unsigned int count, const css_select_ctx *ctx)
{
	const struct html_used_sheet *old = c->used_sheets;
	unsigned int i, last, at = 0, old_count = c->used_sheet_count;
	css_select_targets *targets;
	bool ok = true, changed = false;

	if (c->select_ctx == NULL || old == NULL)
		return false;
	targets = css_select_targets_create();
	if (targets == NULL)
		return false;
	for (i = 0; ok && i < old_count; i++) {
		for (last = at; last < count &&
				is_same_use(&old[i], &now[last]) == false;
				last++)
			;
		if (last == count) {
			ok = old[i].loaded == 0 &&
					css_select_targets_add_sheet(targets,
					old[i].sheet);
			changed = true;
			ctx = NULL;
			continue;
		}
		for (; ok && at < last; at++) {
			ok = css_select_targets_add_sheet(targets,
					now[at].sheet);
			changed = true;
		}
		at = last + 1;
	}
	for (; ok && at < count; at++) {
		ok = css_select_targets_add_sheet(targets, now[at].sheet);
		changed = true;
	}
	ok = ok && changed && html_sheets_changed(c, targets, ctx);
	css_select_targets_destroy(targets);
	return ok;
}

/* exported function documented in html/css.h */
nserror
html_css_new_selection_context(html_content *c, css_select_ctx **ret_select_ctx)
{
	struct html_used_sheet *used = NULL;
	unsigned int i, count = 0;
	css_error css_ret;
	css_select_ctx *select_ctx;

	/* check that the base stylesheet loaded; layout fails without it */
	if (c->stylesheets[STYLESHEET_BASE].direct == NULL) {
		html_styles_changed(c, NULL);
		return NSERROR_CSS_BASE;
	}

	/* Create selection context */
	css_ret = css_select_ctx_create(&select_ctx);
	if (css_ret != CSS_OK) {
		html_styles_changed(c, NULL);
		return css_error_to_nserror(css_ret);
	}

	if (find_used(c, &used, &count) == false)
		css_ret = CSS_NOMEM;
	for (i = 0; i < count && css_ret == CSS_OK; i++)
		css_ret = append_used(select_ctx, &used[i]);
	if (css_ret != CSS_OK) {
		html_styles_changed(c, NULL);
		free_used(used, count);
		css_select_ctx_destroy(select_ctx);
		return css_error_to_nserror(css_ret);
	}
	if (mark_difference(c, used, count, select_ctx) == false)
		html_styles_changed(c, NULL);
	html_css_forget_used(c);
	c->used_sheets = used;
	c->used_sheet_count = count;
	c->sheets_replaced = false;

	/* return new selection context to caller */
	sheets_are_new(c, select_ctx);
	*ret_select_ctx = select_ctx;
	return NSERROR_OK;
}

/* exported function documented in html/css.h */
void html_css_forget_used(html_content *c)
{
	free_used(c->used_sheets, c->used_sheet_count);
	c->used_sheets = NULL;
	c->used_sheet_count = 0;
}

/** Find the next sheet of a tree in a list. */
static const struct html_used_sheet *next_of(const struct html_used_sheet *list,
		unsigned int count, unsigned int *at, const dom_node *root)
{
	for (; *at < count; (*at)++)
		if (list[*at].root == root)
			return &list[(*at)++];
	return NULL;
}

/** How the sheets of a tree differ between two lists. */
enum difference { SAME, ADDED, REMOVED, REPLACED };

/** Compare the sheets of a tree in two lists. */
static enum difference compare_tree(const struct html_used_sheet *old,
		unsigned int old_count, const struct html_used_sheet *now,
		unsigned int count, const dom_node *root)
{
	unsigned int i = 0, j = 0;
	const struct html_used_sheet *a = next_of(old, old_count, &i, root);
	const struct html_used_sheet *b = next_of(now, count, &j, root);

	if (a == NULL)
		return b == NULL ? SAME : ADDED;
	if (b == NULL)
		return REMOVED;
	while (a != NULL && b != NULL) {
		if (a->sheet != b->sheet || a->origin != b->origin ||
				a->owner != b->owner ||
				(a->media == NULL) != (b->media == NULL) ||
				(a->media != NULL && dom_string_isequal(
				a->media, b->media) == false))
			return REPLACED;
		a = next_of(old, old_count, &i, root);
		b = next_of(now, count, &j, root);
	}
	return a == NULL && b == NULL ? SAME : REPLACED;
}

/* exported function documented in html/css.h */
bool html_css_update_trees(html_content *c)
{
	struct html_used_sheet *used = NULL, *old = c->used_sheets;
	unsigned int i, count = 0, old_count = c->used_sheet_count;
	const dom_node *last = NULL;
	enum difference difference;
	bool ok, added = false;

	if (c->sheets_replaced || old == NULL)
		return false;
	ok = find_used(c, &used, &count) && compare_tree(old, old_count, used,
			count, NULL) == SAME;
	for (i = 0; ok && i < old_count; i++) {
		if (old[i].root == last)
			continue;
		last = old[i].root;
		difference = last == NULL ? SAME : compare_tree(old, old_count,
				used, count, last);
		ok = difference == SAME || (difference == REMOVED &&
				html_styles_use_has() == false);
	}
	if (ok == false) {
		free_used(used, count);
		return false;
	}

	for (i = 0; i < old_count; i++) {
		if (old[i].root == NULL || compare_tree(old, old_count, used,
				count, old[i].root) == SAME)
			continue;
		css_select_ctx_remove_tree(c->select_ctx, old[i].root);
		if (dom_script_host(old[i].root) != NULL)
			html_tree_styles_changed(c,
					dom_script_host(old[i].root));
	}
	for (i = 0; ok && i < count; i++) {
		if (used[i].root == NULL || compare_tree(old, old_count, used,
				count, used[i].root) == SAME)
			continue;
		ok = append_used(c->select_ctx, &used[i]) == CSS_OK;
		html_tree_styles_changed(c, dom_script_host(used[i].root));
		added = true;
	}
	html_css_forget_used(c);
	c->used_sheets = used;
	c->used_sheet_count = count;
	if (added)
		sheets_are_new(c, c->select_ctx);
	return ok;
}


/* exported function documented in html/css.h */
nserror html_css_init(void)
{
	nserror error;

	error = html_css_fetcher_register();
	if (error != NSERROR_OK)
		return error;

	error = nsurl_create("resource:default.css",
			&html_default_stylesheet_url);
	if (error != NSERROR_OK)
		return error;

	error = nsurl_create("resource:adblock.css",
			&html_adblock_stylesheet_url);
	if (error != NSERROR_OK)
		return error;

	error = nsurl_create("resource:quirks.css",
			&html_quirks_stylesheet_url);
	if (error != NSERROR_OK)
		return error;

	error = nsurl_create("resource:user.css",
			&html_user_stylesheet_url);

	return error;
}


/* exported function documented in html/css.h */
void html_css_fini(void)
{
	if (html_user_stylesheet_url != NULL) {
		nsurl_unref(html_user_stylesheet_url);
		html_user_stylesheet_url = NULL;
	}

	if (html_quirks_stylesheet_url != NULL) {
		nsurl_unref(html_quirks_stylesheet_url);
		html_quirks_stylesheet_url = NULL;
	}

	if (html_adblock_stylesheet_url != NULL) {
		nsurl_unref(html_adblock_stylesheet_url);
		html_adblock_stylesheet_url = NULL;
	}

	if (html_default_stylesheet_url != NULL) {
		nsurl_unref(html_default_stylesheet_url);
		html_default_stylesheet_url = NULL;
	}
}
