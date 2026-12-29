/*
 * Copyright 2012 Vincent Sanders <vince@netsurf-browser.org>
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
 * implementation of content handling for text/html scripts.
 */

#include <assert.h>
#include <ctype.h>
#include <stdint.h>
#include <stdbool.h>
#include <ctype.h>
#include <string.h>
#include <strings.h>
#include <strings.h>
#include <stdlib.h>

#include <dom/dom.h>
#include <dom/core/script.h>

#include "utils/config.h"
#include "utils/corestrings.h"
#include "utils/log.h"
#include "utils/messages.h"
#include "netsurf/content.h"
#include "javascript/js.h"
#include "content/content_protected.h"
#include "content/content_factory.h"
#include "content/fetch.h"
#include "content/hlcache.h"

#include "html/html.h"
#include "html/private.h"
#include "html/css.h"

typedef bool (script_handler_t)(struct jsthread *jsthread, const uint8_t *data, size_t size, const char *name);


static script_handler_t *select_script_handler(content_type ctype)
{
	if (ctype == CONTENT_JS) {
		return js_exec;
	}
	return NULL;
}


/** How many scripts of page elements run, one inside the other. */
static int scripts_running;

/* exported internal interface documented in html/private.h */
bool html_runs_page_script(void)
{
	return scripts_running > 0;
}

/** Run a script and note its element while it runs. */
static void
run_script(html_content *c, script_handler_t *handler, dom_node *node,
		const uint8_t *data, size_t size, const char *name)
{
	dom_node *before = c->running_script;

	c->running_script = node;
	scripts_running++;
	handler(c->jsthread, data, size, name);
	scripts_running--;
	c->running_script = before;
}

/** Tell the page that an external script has run or could not be loaded. */
static void script_event(html_content *c, dom_node *node, const char *type)
{
	if (c->jsthread != NULL && node != NULL)
		js_fire_event(c->jsthread, type, c->document, node);
}

/** Tell if a node is in a template, where scripts do not run. */
static bool is_in_template(dom_node *node)
{
	dom_string *name;

	for (; node != NULL; node = dom_script_outer(node)) {
		name = dom_script_name(node);
		if (name != NULL && strcasecmp(dom_string_data(name),
				"template") == 0)
			return true;
	}
	return false;
}

/** Check that a script element holds a script that can run here. */
static bool is_plain_script(dom_node *node, dom_string *type)
{
	static const char * const types[] = {
		"", "text/javascript", "application/javascript",
		"application/x-javascript", "text/ecmascript",
		"application/ecmascript", "text/jscript", "text/livescript",
		"text/x-javascript", "text/x-ecmascript", "text/javascript1.0",
		"text/javascript1.1", "text/javascript1.2",
		"text/javascript1.3", "text/javascript1.4",
		"text/javascript1.5"
	};
	const char *s = dom_string_data(type);
	size_t length = dom_string_byte_length(type), i;
	bool skip = false;

	dom_element_has_attribute(node, corestring_dom_nomodule, &skip);
	if (skip)
		return false;
	while (length > 0 && isspace((unsigned char)*s)) {
		s++;
		length--;
	}
	while (length > 0 && isspace((unsigned char)s[length - 1]))
		length--;
	for (i = 0; i < sizeof(types) / sizeof(types[0]); i++)
		if (strlen(types[i]) == length &&
				strncasecmp(types[i], s, length) == 0)
			return true;
	return false;
}


/* exported internal interface documented in html/html_internal.h */
nserror html_script_exec(html_content *c, bool allow_defer)
{
	unsigned int i;
	struct html_script *s;
	script_handler_t *script_handler;
	bool have_run_something = false;

	if (c->jsthread == NULL) {
		return NSERROR_BAD_PARAMETER;
	}

	for (i = 0, s = c->scripts; i != c->scripts_count; i++, s++) {
		if (s->already_started) {
			continue;
		}

		if ((s->type == HTML_SCRIPT_ASYNC) ||
		    (allow_defer && (s->type == HTML_SCRIPT_DEFER))) {
			/* ensure script content is present */
			if (s->data.handle == NULL)
				continue;

			/* ensure script content fetch status is not an error */
			if (content_get_status(s->data.handle) ==
					CONTENT_STATUS_ERROR)
				continue;

			/* ensure script handler for content type */
			script_handler = select_script_handler(
					content_get_type(s->data.handle));
			if (script_handler == NULL)
				continue; /* unsupported type */

			if (content_get_status(s->data.handle) ==
					CONTENT_STATUS_DONE) {
				/* external script is now available */
				const uint8_t *data;
				size_t size;
				data = content_get_source_data(
						s->data.handle, &size );
				dom_node *node = s->node;
				s->already_started = true;
				run_script(c, script_handler, node,
					       data, size, nsurl_access(hlcache_handle_get_url(s->data.handle)));
				script_event(c, node, "load");
				have_run_something = true;
				/* We have to re-acquire this here since the
				 * c->scripts array may have been reallocated
				 * as a result of executing this script.
				 */
				s = &(c->scripts[i]);
			}
		}
	}

	if (have_run_something) {
		return html_proceed_to_done(c);
	}

	return NSERROR_OK;
}

/* create new html script entry */
static struct html_script *
html_process_new_script(html_content *c,
			dom_node *node,
			dom_string *mimetype,
			enum html_script_type type)
{
	struct html_script *nscript;
	/* add space for new script entry */
	nscript = realloc(c->scripts,
			  sizeof(struct html_script) * (c->scripts_count + 1));
	if (nscript == NULL) {
		return NULL;
	}

	c->scripts = nscript;

	/* increment script entry count */
	nscript = &c->scripts[c->scripts_count];
	c->scripts_count++;

	nscript->node = dom_node_ref(node);
	nscript->already_started = false;
	nscript->parser_inserted = false;
	nscript->force_async = true;
	nscript->loading = false;
	nscript->ready_exec = false;
	nscript->async = false;
	nscript->defer = false;

	nscript->type = type;
	memset(&nscript->data, 0, sizeof(nscript->data));

	nscript->mimetype = dom_string_ref(mimetype); /* reference mimetype */

	return nscript;
}

/**
 * Callback for asyncronous scripts
 */
static nserror
convert_script_async_cb(hlcache_handle *script,
			  const hlcache_event *event,
			  void *pw)
{
	html_content *parent = pw;
	unsigned int i;
	struct html_script *s;

	/* Find script */
	for (i = 0, s = parent->scripts; i != parent->scripts_count; i++, s++) {
		if (s->type == HTML_SCRIPT_ASYNC && s->data.handle == script)
			break;
	}

	assert(i != parent->scripts_count);

	switch (event->type) {
	case CONTENT_MSG_LOADING:
		break;

	case CONTENT_MSG_READY:
		break;

	case CONTENT_MSG_DONE:
		NSLOG(netsurf, INFO, "script %d done '%s'", i,
		      nsurl_access(hlcache_handle_get_url(script)));
		parent->base.active--;
		s->loading = false;
		NSLOG(netsurf, INFO, "%d fetches active", parent->base.active);

		break;

	case CONTENT_MSG_ERROR:
		NSLOG(netsurf, INFO, "script %s failed: %s",
		      nsurl_access(hlcache_handle_get_url(script)),
		      event->data.errordata.errormsg);

		hlcache_handle_release(script);
		s->data.handle = NULL;
		parent->base.active--;
		s->loading = false;
		script_event(parent, s->node, "error");
		s = &parent->scripts[i];
		NSLOG(netsurf, INFO, "%d fetches active", parent->base.active);

		break;

	default:
		break;
	}

	/* if there are no active fetches remaining begin post parse
	 * conversion
	 */
	if (html_can_begin_conversion(parent)) {
		html_begin_conversion(parent);
	}

	/* if we have already started converting though, then we can handle the
	 * scripts as they come in.
	 */
	else if (parent->conversion_begun) {
		html_script_exec(parent, false);
		return html_proceed_to_done(parent);
	}

	return NSERROR_OK;
}

/**
 * Callback for defer scripts
 */
static nserror
convert_script_defer_cb(hlcache_handle *script,
			  const hlcache_event *event,
			  void *pw)
{
	html_content *parent = pw;
	unsigned int i;
	struct html_script *s;

	/* Find script */
	for (i = 0, s = parent->scripts; i != parent->scripts_count; i++, s++) {
		if (s->type == HTML_SCRIPT_DEFER && s->data.handle == script)
			break;
	}

	assert(i != parent->scripts_count);

	switch (event->type) {

	case CONTENT_MSG_DONE:
		NSLOG(netsurf, INFO, "script %d done '%s'", i,
		      nsurl_access(hlcache_handle_get_url(script)));
		parent->base.active--;
		NSLOG(netsurf, INFO, "%d fetches active", parent->base.active);

		break;

	case CONTENT_MSG_ERROR:
		NSLOG(netsurf, INFO, "script %s failed: %s",
		      nsurl_access(hlcache_handle_get_url(script)),
		      event->data.errordata.errormsg);

		hlcache_handle_release(script);
		s->data.handle = NULL;
		parent->base.active--;
		script_event(parent, s->node, "error");
		s = &parent->scripts[i];
		NSLOG(netsurf, INFO, "%d fetches active", parent->base.active);

		break;

	default:
		break;
	}

	/* if there are no active fetches remaining begin post parse
	 * conversion
	 */
	if (html_can_begin_conversion(parent)) {
		html_begin_conversion(parent);
	}

	return NSERROR_OK;
}

/** Let the parser go on after a script. */
static void continue_parsing(html_content *c)
{
	unsigned int i;

	for (i = 0; i != c->scripts_count; i++)
		if (c->scripts[i].type == HTML_SCRIPT_SYNC &&
				c->scripts[i].already_started == false)
			return;
	if (c->parser != NULL)
		dom_hubbub_parser_pause(c->parser, false);
}

/** Run a script that was loaded for the parser. */
static void run_loaded_script(html_content *c, unsigned int i)
{
	struct html_script *s = &c->scripts[i];
	script_handler_t *handler;
	dom_node *node = s->node;
	const uint8_t *data;
	size_t size;

	s->already_started = true;
	handler = select_script_handler(content_get_type(s->data.handle));
	if (handler == NULL || c->jsthread == NULL)
		return;
	data = content_get_source_data(s->data.handle, &size);
	run_script(c, handler, node, data, size, nsurl_access(
			hlcache_handle_get_url(s->data.handle)));
	script_event(c, node, "load");
}

/** Run a script that is written in its element. */
static void run_inline_script(html_content *c, unsigned int i)
{
	dom_string *text = c->scripts[i].data.string;
	script_handler_t *handler = select_script_handler(CONTENT_JS);

	c->scripts[i].already_started = true;
	if (handler != NULL)
		run_script(c, handler, c->scripts[i].node,
				(const uint8_t *)dom_string_data(text),
				dom_string_byte_length(text),
				"?inline script?");
}

/* exported internal interface documented in html/private.h */
void html_script_sheets_changed(html_content *c)
{
	unsigned int i = c->waiting_script;

	if (i == 0 || html_css_blocks_scripts(c))
		return;
	c->waiting_script = 0;
	c->base.active--;
	if (c->scripts[i - 1].type == HTML_SCRIPT_INLINE)
		run_inline_script(c, i - 1);
	else
		run_loaded_script(c, i - 1);
	continue_parsing(c);
}

/**
 * Callback for syncronous scripts
 */
static nserror
convert_script_sync_cb(hlcache_handle *script,
			  const hlcache_event *event,
			  void *pw)
{
	html_content *parent = pw;
	unsigned int i;
	struct html_script *s;

	/* Find script */
	for (i = 0, s = parent->scripts; i != parent->scripts_count; i++, s++) {
		if (s->type == HTML_SCRIPT_SYNC && s->data.handle == script)
			break;
	}

	assert(i != parent->scripts_count);

	switch (event->type) {
	case CONTENT_MSG_DONE:
		NSLOG(netsurf, INFO, "script %d done '%s'", i,
		      nsurl_access(hlcache_handle_get_url(script)));
		if (parent->waiting_script == 0 &&
				html_css_blocks_scripts(parent)) {
			parent->waiting_script = i + 1;
			break;
		}
		parent->base.active--;
		run_loaded_script(parent, i);
		continue_parsing(parent);
		break;

	case CONTENT_MSG_ERROR:
		NSLOG(netsurf, INFO, "script %s failed: %s",
		      nsurl_access(hlcache_handle_get_url(script)),
		      event->data.errordata.errormsg);

		hlcache_handle_release(script);
		s->data.handle = NULL;
		s->already_started = true;
		parent->base.active--;
		script_event(parent, s->node, "error");
		continue_parsing(parent);
		break;

	default:
		break;
	}

	/* if there are no active fetches remaining begin post parse
	 * conversion
	 */
	if (html_can_begin_conversion(parent)) {
		html_begin_conversion(parent);
	}

	return NSERROR_OK;
}

/**
 * process a script with a src tag
 */
static dom_hubbub_error
exec_src_script(html_content *c,
		dom_node *node,
		dom_string *mimetype,
		dom_string *src)
{
	nserror ns_error;
	nsurl *joined;
	hlcache_child_context child;
	struct html_script *nscript;
	bool async;
	bool defer;
	dom_html_script_element_flags flags = 0;
	enum html_script_type script_type;
	hlcache_handle_callback script_cb;
	dom_hubbub_error ret = DOM_HUBBUB_OK;
	dom_exception exc; /* returned by libdom functions */

	/* src url */
	ns_error = nsurl_join(c->base_url, dom_string_data(src), &joined);
	if (ns_error != NSERROR_OK) {
		content_broadcast_error(&c->base, NSERROR_NOMEM, NULL);
		return DOM_HUBBUB_NOMEM;
	}

	NSLOG(netsurf, INFO, "script %i '%s'", c->scripts_count,
	      nsurl_access(joined));

	/* there are three ways to process the script tag at this point:
	 *
	 * Syncronously  pause the parent parse and continue after
	 *                 the script has downloaded and executed. (default)
	 * Async         Start the script downloading and execute it when it
	 *                 becomes available.
	 * Defered       Start the script downloading and execute it when
	 *                 the page has completed parsing, may be set along
	 *                 with async where it is ignored.
	 */

	/* we interpret the presence of the async and defer attribute
	 * as true and ignore its value, technically only the empty
	 * value or the attribute name itself are valid. However
	 * various browsers interpret this in various ways the most
	 * compatible approach is to be liberal and accept any
	 * value. Note setting the values to "false" still makes them true!
	 */
	exc = dom_element_has_attribute(node, corestring_dom_async, &async);
	if (exc != DOM_NO_ERR) {
		return DOM_HUBBUB_OK; /* dom error */
	}

	dom_html_script_element_get_flags((dom_html_script_element *)node,
			&flags);
	if (c->parse_completed || (c->xml == false && (flags &
			DOM_HTML_SCRIPT_ELEMENT_FLAG_PARSER_INSERTED) == 0)) {
		/* After parse completed, all scripts are essentially async */
		async = true;
		defer = false;
	}

	if (async) {
		/* asyncronous script */
		script_type = HTML_SCRIPT_ASYNC;
		script_cb = convert_script_async_cb;

	} else {
		exc = dom_element_has_attribute(node,
						corestring_dom_defer, &defer);
		if (exc != DOM_NO_ERR) {
			return DOM_HUBBUB_OK; /* dom error */
		}

		if (defer) {
			/* defered script */
			script_type = HTML_SCRIPT_DEFER;
			script_cb = convert_script_defer_cb;
		} else {
			/* syncronous script */
			script_type = HTML_SCRIPT_SYNC;
			script_cb = convert_script_sync_cb;
		}
	}

	nscript = html_process_new_script(c, node, mimetype, script_type);
	if (nscript == NULL) {
		nsurl_unref(joined);
		content_broadcast_error(&c->base, NSERROR_NOMEM, NULL);
		return DOM_HUBBUB_NOMEM;
	}

	/* set up child fetch encoding and quirks */
	child.charset = c->encoding;
	child.quirks = c->base.quirks;

	ns_error = hlcache_handle_retrieve(joined,
					   0,
					   content_get_url(&c->base),
					   NULL,
					   script_cb,
					   c,
					   &child,
					   CONTENT_SCRIPT,
					   &nscript->data.handle);


	nsurl_unref(joined);

	if (ns_error != NSERROR_OK) {
		/* @todo Deal with fetch error better. currently assume
		 * fetch never became active
		 */
		/* mark duff script fetch as already started */
		nscript->already_started = true;
		NSLOG(netsurf, INFO, "Fetch failed with error %d", ns_error);
	} else {
		/* update base content active fetch count */
		c->base.active++;
		NSLOG(netsurf, INFO, "%d fetches active", c->base.active);

		switch (script_type) {
		case HTML_SCRIPT_SYNC:
			ret =  DOM_HUBBUB_HUBBUB_ERR | HUBBUB_PAUSED;
			break;

		case HTML_SCRIPT_ASYNC:
			nscript->loading = true;
			break;

		case HTML_SCRIPT_DEFER:
			break;

		default:
			assert(0);
		}
	}

	return ret;
}

static dom_hubbub_error
exec_inline_script(html_content *c, dom_node *node, dom_string *mimetype)
{
	dom_string *script;
	dom_exception exc; /* returned by libdom functions */
	dom_html_script_element_flags flags = 0;
	struct html_script *nscript;

	/* does not appear to be a src so script is inline content */
	exc = dom_node_get_text_content(node, &script);
	if ((exc != DOM_NO_ERR) || (script == NULL)) {
		return DOM_HUBBUB_OK; /* no contents, skip */
	}

	nscript = html_process_new_script(c, node, mimetype, HTML_SCRIPT_INLINE);
	if (nscript == NULL) {
		dom_string_unref(script);

		content_broadcast_error(&c->base, NSERROR_NOMEM, NULL);
		return DOM_HUBBUB_NOMEM;

	}

	nscript->data.string = script;
	dom_html_script_element_get_flags((dom_html_script_element *)node,
			&flags);
	if (c->waiting_script == 0 && c->parse_completed == false &&
			(flags & DOM_HTML_SCRIPT_ELEMENT_FLAG_PARSER_INSERTED)
			!= 0 && scripts_running == 0 &&
			html_css_blocks_scripts(c)) {
		c->waiting_script = c->scripts_count;
		c->base.active++;
		return DOM_HUBBUB_HUBBUB_ERR | HUBBUB_PAUSED;
	}
	run_inline_script(c, c->scripts_count - 1);
	return DOM_HUBBUB_OK;
}


/* exported internal interface documented in html/html_internal.h */
bool html_run_module(html_content *c, dom_node *node)
{
	dom_string *type = NULL;
	bool module;

	if (c->jsthread == NULL || dom_element_get_attribute(node,
			corestring_dom_type, &type) != DOM_NO_ERR ||
			type == NULL)
		return false;
	module = strcasecmp(dom_string_data(type), "module") == 0;
	dom_string_unref(type);
	if (module)
		js_fire_event(c->jsthread, "module", c->document, node);
	return module;
}

/**
 * process script node parser callback
 *
 *
 */
dom_hubbub_error
html_process_script(void *ctx, dom_node *node)
{
	html_content *c = (html_content *)ctx;
	dom_exception exc; /* returned by libdom functions */
	dom_string *src, *mimetype;
	dom_hubbub_error err = DOM_HUBBUB_OK;

	void *done = NULL;

	if (is_in_template(node))
		return DOM_HUBBUB_OK;
	dom_node_get_user_data(node, corestring_dom___ns_key_script_done,
			&done);
	if (done != NULL)
		return DOM_HUBBUB_OK;
	dom_node_set_user_data(node, corestring_dom___ns_key_script_done,
			(void *)1, NULL, &done);

	/* ensure javascript context is available */
	/* We should only ever be here if scripting was enabled for this
	 * content so it's correct to make a javascript context if there
	 * isn't one already. */
	if (c->jsthread == NULL) {
		union content_msg_data msg_data;

		msg_data.jsthread = &c->jsthread;
		content_broadcast(&c->base, CONTENT_MSG_GETTHREAD, &msg_data);
		NSLOG(netsurf, INFO, "javascript context %p ", c->jsthread);
		if (c->jsthread == NULL) {
			/* no context and it could not be created, abort */
			return DOM_HUBBUB_OK;
		}
	}

	NSLOG(netsurf, INFO, "content %p parser %p node %p", c, c->parser,
	      node);

	exc = dom_element_get_attribute(node, corestring_dom_type, &mimetype);
	if (exc != DOM_NO_ERR || mimetype == NULL) {
		mimetype = dom_string_ref(corestring_dom_text_javascript);
	}

	if (is_plain_script(node, mimetype) == false) {
		dom_string_unref(mimetype);
		return DOM_HUBBUB_OK;
	}
	dom_string_unref(mimetype);
	mimetype = dom_string_ref(corestring_dom_text_javascript);

	exc = dom_element_get_attribute(node, corestring_dom_src, &src);
	if (exc != DOM_NO_ERR || src == NULL) {
		err = exec_inline_script(c, node, mimetype);
	} else {
		err = exec_src_script(c, node, mimetype, src);
		dom_string_unref(src);
	}

	dom_string_unref(mimetype);

	return err;
}

/* exported internal interface documented in html/html_internal.h */
bool html_saw_insecure_scripts(html_content *htmlc)
{
	struct html_script *s;
	unsigned int i;

	for (i = 0, s = htmlc->scripts; i != htmlc->scripts_count; i++, s++) {
		if (s->type == HTML_SCRIPT_INLINE) {
			/* Inline scripts are no less secure than their
			 * containing HTML content
			 */
			continue;
		}
		if (s->data.handle == NULL) {
			/* We've not begun loading this? */
			continue;
		}
		if (content_saw_insecure_objects(s->data.handle)) {
			return true;
		}
	}

	return false;
}

/* exported internal interface documented in html/html_internal.h */
nserror html_script_free(html_content *html)
{
	unsigned int i;

	for (i = 0; i != html->scripts_count; i++) {
		dom_node_unref(html->scripts[i].node);
		if (html->scripts[i].mimetype != NULL) {
			dom_string_unref(html->scripts[i].mimetype);
		}

		switch (html->scripts[i].type) {
		case HTML_SCRIPT_INLINE:
			if (html->scripts[i].data.string != NULL) {
				dom_string_unref(html->scripts[i].data.string);
			}
			break;
		case HTML_SCRIPT_SYNC:
			/* fallthrough */
		case HTML_SCRIPT_ASYNC:
			/* fallthrough */
		case HTML_SCRIPT_DEFER:
			if (html->scripts[i].data.handle != NULL) {
				hlcache_handle_release(html->scripts[i].data.handle);
			}
			break;
		}
	}
	free(html->scripts);

	return NSERROR_OK;
}
