/*
 * Copyright 2009 John-Mark Bell <jmb@netsurf-browser.org>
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

#include <assert.h>
#include <string.h>
#include <strings.h>
#include <dom/core/script.h>

#include "utils/nsoption.h"
#include "utils/corestrings.h"
#include "utils/log.h"
#include "utils/nsurl.h"
#include "netsurf/plot_style.h"
#include "netsurf/url_db.h"
#include "desktop/system_colour.h"

#include "html/events.h"
#include "html/states.h"
#include "html/generated.h"
#include "html/styles.h"
#include "css/internal.h"
#include "css/hints.h"
#include "css/select.h"

static css_error node_name(void *pw, void *node, css_qname *qname);
static css_error node_classes(void *pw, void *node,
		lwc_string ***classes, uint32_t *n_classes);
static css_error node_id(void *pw, void *node, lwc_string **id);
static css_error named_parent_node(void *pw, void *node,
		const css_qname *qname, void **parent);
static css_error named_sibling_node(void *pw, void *node,
		const css_qname *qname, void **sibling);
static css_error similar_sibling_node(void *pw, void *node,
		const css_qname *qname, void **sibling);
static css_error named_generic_sibling_node(void *pw, void *node,
		const css_qname *qname, void **sibling);
static css_error parent_node(void *pw, void *node, void **parent);
static css_error sibling_node(void *pw, void *node, void **sibling);
static css_error node_has_name(void *pw, void *node,
		const css_qname *qname, bool *match);
static css_error node_has_class(void *pw, void *node,
		lwc_string *name, bool *match);
static css_error node_has_id(void *pw, void *node,
		lwc_string *name, bool *match);
static css_error node_has_attribute(void *pw, void *node,
		const css_qname *qname, bool *match);
static css_error node_has_attribute_equal(void *pw, void *node,
		const css_qname *qname, lwc_string *value,
		css_attribute_letters letters, bool *match);
static css_error node_has_attribute_dashmatch(void *pw, void *node,
		const css_qname *qname, lwc_string *value,
		css_attribute_letters letters, bool *match);
static css_error node_has_attribute_includes(void *pw, void *node,
		const css_qname *qname, lwc_string *value,
		css_attribute_letters letters, bool *match);
static css_error node_has_attribute_prefix(void *pw, void *node,
		const css_qname *qname, lwc_string *value,
		css_attribute_letters letters, bool *match);
static css_error node_has_attribute_suffix(void *pw, void *node,
		const css_qname *qname, lwc_string *value,
		css_attribute_letters letters, bool *match);
static css_error node_has_attribute_substring(void *pw, void *node,
		const css_qname *qname, lwc_string *value,
		css_attribute_letters letters, bool *match);
static css_error node_is_root(void *pw, void *node, bool *match);
static css_error node_is_end(void *pw, void *node, bool same_name,
		bool after, bool *match);
static css_error node_count_siblings(void *pw, void *node,
		bool same_name, bool after, int32_t *count);
static css_error node_is_empty(void *pw, void *node, bool *match);
static css_error node_is_link(void *pw, void *node, bool *match);
static css_error node_is_hover(void *pw, void *node, bool *match);
static css_error node_is_active(void *pw, void *node, bool *match);
static css_error node_is_focus(void *pw, void *node, bool *match);
static css_error node_is_enabled(void *pw, void *node, bool *match);
static css_error node_is_disabled(void *pw, void *node, bool *match);
static css_error node_is_checked(void *pw, void *node, bool *match);
static css_error node_is_target(void *pw, void *node, bool *match);
static css_error node_is_lang(void *pw, void *node,
		lwc_string *lang, bool *match);
static css_error node_has_state(void *pw, void *node, lwc_string *name,
		lwc_string *value, bool *match);
static css_error node_first_child(void *pw, void *node, void **child);
static css_error node_next_sibling(void *pw, void *node, void **sibling);
static void node_asks_has(void *pw, void *node, const void *list,
		bool beside, bool match);
static css_error ua_default_for_property(void *pw, uint32_t property,
		css_hint *hint);
static css_error set_libcss_node_data(void *pw, void *node,
		void *libcss_node_data);
static css_error get_libcss_node_data(void *pw, void *node,
		void **libcss_node_data);
static css_error node_container(void *pw, void *node,
		const css_computed_style **style, css_fixed *width,
		css_fixed *height);
static css_error node_shown_parent(void *pw, void *node, void **parent);
static css_error node_trees(void *pw, void *node, css_tree *trees,
		uint32_t *count, bool *alone);
static css_error node_is_part(void *pw, void *node, void *host,
		lwc_string *names, bool *match);
static css_error node_attribute(void *pw, void *node, lwc_string *name,
		lwc_string **value);

/**
 * Selection callback table for libcss
 */
static css_select_handler selection_handler = {
	CSS_SELECT_HANDLER_VERSION_1,

	node_name,
	node_classes,
	node_id,
	named_ancestor_node,
	named_parent_node,
	named_sibling_node,
	similar_sibling_node,
	named_generic_sibling_node,
	parent_node,
	sibling_node,
	node_has_name,
	node_has_class,
	node_has_id,
	node_has_attribute,
	node_has_attribute_equal,
	node_has_attribute_dashmatch,
	node_has_attribute_includes,
	node_has_attribute_prefix,
	node_has_attribute_suffix,
	node_has_attribute_substring,
	node_is_root,
	node_is_end,
	node_count_siblings,
	node_is_empty,
	node_is_link,
	node_is_visited,
	node_is_hover,
	node_is_active,
	node_is_focus,
	node_is_enabled,
	node_is_disabled,
	node_is_checked,
	node_is_target,
	node_is_lang,
	node_has_state,
	node_first_child,
	node_next_sibling,
	node_asks_has,
	node_container,
	node_shown_parent,
	node_trees,
	node_is_part,
	node_attribute,
	node_presentational_hint,
	ua_default_for_property,
	set_libcss_node_data,
	get_libcss_node_data,
};

/**
 * Create a style sheet or an inline style
 *
 * \param data          Source data
 * \param len           Length of data in bytes
 * \param charset       Charset of data, or NULL if unknown
 * \param url           Base URL of document containing data
 * \param allow_quirks  True to permit CSS parsing quirks
 * \return Pointer to stylesheet, or NULL on failure.
 */
static css_stylesheet *create_sheet(bool is_inline, const uint8_t *data,
		size_t len, const char *charset, const char *url, bool allow_quirks)
{
	css_stylesheet_params params;
	css_stylesheet *sheet;
	css_error error;

	params.params_version = CSS_STYLESHEET_PARAMS_VERSION_1;
	params.level = CSS_LEVEL_DEFAULT;
	params.charset = charset;
	params.url = url;
	params.title = NULL;
	params.allow_quirks = allow_quirks;
	params.inline_style = is_inline;
	params.resolve = nscss_resolve_url;
	params.resolve_pw = NULL;
	params.import = NULL;
	params.import_pw = NULL;
	params.color = ns_system_colour;
	params.color_pw = NULL;
	params.font = nscss_system_font;
	params.font_pw = NULL;

	error = css_stylesheet_create(&params, &sheet);
	if (error != CSS_OK) {
		NSLOG(netsurf, INFO, "Failed creating sheet: %d", error);
		return NULL;
	}

	error = css_stylesheet_append_data(sheet, data, len);
	if (error != CSS_OK && error != CSS_NEEDDATA) {
		NSLOG(netsurf, INFO, "failed appending data: %d", error);
		css_stylesheet_destroy(sheet);
		return NULL;
	}

	error = css_stylesheet_data_done(sheet);
	if (error != CSS_OK) {
		NSLOG(netsurf, INFO, "failed completing parse: %d", error);
		css_stylesheet_destroy(sheet);
		return NULL;
	}

	return sheet;
}

/* exported interface documented in css/select.h */
css_stylesheet *nscss_create_inline_style(const uint8_t *data, size_t len,
		const char *charset, const char *url, bool allow_quirks)
{
	return create_sheet(true, data, len, charset, url, allow_quirks);
}

/* exported interface documented in css/select.h */
css_stylesheet *nscss_create_sheet(const uint8_t *data, size_t len,
		const char *charset, const char *url, bool allow_quirks)
{
	return create_sheet(false, data, len, charset, url, allow_quirks);
}

/* Handler for libcss_node_data, stored as libdom node user data */
static void nscss_dom_user_data_handler(dom_node_operation operation,
		dom_string *key, void *data, struct dom_node *src,
		struct dom_node *dst)
{
	css_error error;

	if (dom_string_isequal(corestring_dom___ns_key_libcss_node_data,
			key) == false || data == NULL) {
		return;
	}

	switch (operation) {
	case DOM_NODE_CLONED:
		error = css_libcss_node_data_handler(&selection_handler,
				CSS_NODE_CLONED,
				NULL, src, dst, data);
		if (error != CSS_OK)
			NSLOG(netsurf, INFO,
			      "Failed to clone libcss_node_data.");
		break;

	case DOM_NODE_RENAMED:
		error = css_libcss_node_data_handler(&selection_handler,
				CSS_NODE_MODIFIED,
				NULL, src, NULL, data);
		if (error != CSS_OK)
			NSLOG(netsurf, INFO,
			      "Failed to update libcss_node_data.");
		break;

	case DOM_NODE_IMPORTED:
	case DOM_NODE_ADOPTED:
	case DOM_NODE_DELETED:
		error = css_libcss_node_data_handler(&selection_handler,
				CSS_NODE_DELETED,
				NULL, src, NULL, data);
		if (error != CSS_OK)
			NSLOG(netsurf, INFO,
			      "Failed to delete libcss_node_data.");
		break;

	default:
		NSLOG(netsurf, INFO, "User data operation not handled.");
		assert(0);
	}
}

/**
 * Get style selection results for an element
 *
 * \param ctx             CSS selection context
 * \param n               Element to select for
 * \param media           Permitted media types
 * \param unit_unit_len_ctx    Unit length conversion context
 * \param inline_style    Inline style associated with element, or NULL
 * \return Pointer to selection results (containing computed styles),
 *         or NULL on failure
 */
css_select_results *nscss_get_style(nscss_select_ctx *ctx, dom_node *n,
		const css_media *media,
		const css_unit_ctx *unit_len_ctx,
		const css_stylesheet *inline_style)
{
	css_computed_style *composed;
	css_select_results *styles;
	int pseudo_element;
	css_error error;

	/* Select style for node */
	error = css_select_style(ctx->ctx, n, unit_len_ctx, media, inline_style,
			ctx->parent_style, &selection_handler, ctx, &styles);

	if (error != CSS_OK || styles == NULL) {
		/* Failed selecting partial style -- bail out */
		return NULL;
	}

	/* If there's a parent style, compose with partial to obtain
	 * complete computed style for element */
	if (ctx->parent_style != NULL) {
		/* Complete the computed style, by composing with the parent
		 * element's style */
		error = css_computed_style_compose(ctx->parent_style,
				styles->styles[CSS_PSEUDO_ELEMENT_NONE],
				unit_len_ctx, &composed);
		if (error != CSS_OK) {
			css_select_results_destroy(styles);
			return NULL;
		}

		/* Replace select_results style with composed style */
		css_computed_style_destroy(
				styles->styles[CSS_PSEUDO_ELEMENT_NONE]);
		styles->styles[CSS_PSEUDO_ELEMENT_NONE] = composed;
	}

	for (pseudo_element = CSS_PSEUDO_ELEMENT_NONE + 1;
			pseudo_element < CSS_PSEUDO_ELEMENT_COUNT;
			pseudo_element++) {

		if (styles->styles[pseudo_element] == NULL)
			/* There were no rules concerning this pseudo element */
			continue;

		/* Complete the pseudo element's computed style, by composing
		 * with the base element's style */
		error = css_computed_style_compose(
				styles->styles[CSS_PSEUDO_ELEMENT_NONE],
				styles->styles[pseudo_element],
				unit_len_ctx, &composed);
		if (error != CSS_OK) {
			/* TODO: perhaps this shouldn't be quite so
			 * catastrophic? */
			css_select_results_destroy(styles);
			return NULL;
		}

		/* Replace select_results style with composed style */
		css_computed_style_destroy(styles->styles[pseudo_element]);
		styles->styles[pseudo_element] = composed;
	}

	return styles;
}

/**
 * Get a blank style
 *
 * \param ctx           CSS selection context
 * \param unit_unit_len_ctx  Unit length conversion context
 * \param parent        Parent style to cascade inherited properties from
 * \return Pointer to blank style, or NULL on failure
 */
css_computed_style *nscss_get_blank_style(nscss_select_ctx *ctx,
		const css_unit_ctx *unit_len_ctx,
		const css_computed_style *parent)
{
	css_computed_style *partial, *composed;
	css_error error;

	error = css_select_default_style(ctx->ctx,
			&selection_handler, ctx, &partial);
	if (error != CSS_OK) {
		return NULL;
	}

	/* TODO: Do we really need to compose?  Initial style shouldn't
	 * have any inherited properties. */
	error = css_computed_style_compose(parent, partial,
			unit_len_ctx, &composed);
	css_computed_style_destroy(partial);
	if (error != CSS_OK) {
		css_computed_style_destroy(composed);
		return NULL;
	}

	return composed;
}

/******************************************************************************
 * Style selection callbacks                                                  *
 ******************************************************************************/

/**
 * Callback to retrieve a node's name.
 *
 * \param pw     HTML document
 * \param node   DOM node
 * \param qname  Pointer to location to receive node name
 * \return CSS_OK on success,
 *         CSS_NOMEM on memory exhaustion.
 */
css_error node_name(void *pw, void *node, css_qname *qname)
{
	dom_node *n = node;
	dom_string *name;
	dom_exception err;

	err = dom_node_get_node_name(n, &name);
	if (err != DOM_NO_ERR)
		return CSS_NOMEM;

	qname->ns = NULL;

	err = dom_string_intern(name, &qname->name);
	if (err != DOM_NO_ERR) {
		dom_string_unref(name);
		return CSS_NOMEM;
	}

	dom_string_unref(name);

	return CSS_OK;
}

/**
 * Callback to retrieve a node's classes.
 *
 * \param pw         HTML document
 * \param node       DOM node
 * \param classes    Pointer to location to receive class name array
 * \param n_classes  Pointer to location to receive length of class name array
 * \return CSS_OK on success,
 *         CSS_NOMEM on memory exhaustion.
 *
 * \note The returned array will be destroyed by libcss. Therefore, it must
 *       be allocated using the same allocator as used by libcss during style
 *       selection.
 */
css_error node_classes(void *pw, void *node,
		lwc_string ***classes, uint32_t *n_classes)
{
	dom_node *n = node;
	dom_exception err;

	*classes = NULL;
	*n_classes = 0;

	err = dom_element_get_classes(n, classes, n_classes);
	if (err != DOM_NO_ERR)
		return CSS_NOMEM;

	return CSS_OK;
}

/**
 * Callback to retrieve a node's ID.
 *
 * \param pw    HTML document
 * \param node  DOM node
 * \param id    Pointer to location to receive id value
 * \return CSS_OK on success,
 *         CSS_NOMEM on memory exhaustion.
 */
css_error node_id(void *pw, void *node, lwc_string **id)
{
	dom_node *n = node;
	dom_string *attr;
	dom_exception err;

	*id = NULL;

	/** \todo Assumes an HTML DOM */
	err = dom_html_element_get_id(n, &attr);
	if (err != DOM_NO_ERR)
		return CSS_NOMEM;

	if (attr != NULL) {
		err = dom_string_intern(attr, id);
		if (err != DOM_NO_ERR) {
			dom_string_unref(attr);
			return CSS_NOMEM;
		}
		dom_string_unref(attr);
	}

	return CSS_OK;
}

/**
 * Callback to find a named ancestor node.
 *
 * \param pw        HTML document
 * \param node      DOM node
 * \param qname     Node name to search for
 * \param ancestor  Pointer to location to receive ancestor
 * \return CSS_OK.
 *
 * \post \a ancestor will contain the result, or NULL if there is no match
 */
css_error named_ancestor_node(void *pw, void *node,
		const css_qname *qname, void **ancestor)
{
	dom_element_named_ancestor_node(node, qname->name,
			(struct dom_element **)ancestor);
	dom_node_unref(*ancestor);

	return CSS_OK;
}

/**
 * Callback to find a named parent node
 *
 * \param pw      HTML document
 * \param node    DOM node
 * \param qname   Node name to search for
 * \param parent  Pointer to location to receive parent
 * \return CSS_OK.
 *
 * \post \a parent will contain the result, or NULL if there is no match
 */
css_error named_parent_node(void *pw, void *node,
		const css_qname *qname, void **parent)
{
	dom_element_named_parent_node(node, qname->name,
			(struct dom_element **)parent);
	dom_node_unref(*parent);

	return CSS_OK;
}

/**
 * Callback to find a named sibling node.
 *
 * \param pw       HTML document
 * \param node     DOM node
 * \param qname    Node name to search for
 * \param sibling  Pointer to location to receive sibling
 * \return CSS_OK.
 *
 * \post \a sibling will contain the result, or NULL if there is no match
 */
css_error named_sibling_node(void *pw, void *node,
		const css_qname *qname, void **sibling)
{
	dom_node *n = node;
	dom_node *prev;
	dom_exception err;

	*sibling = NULL;
	html_style_asks_siblings(node, true, false);

	/* Find sibling element */
	err = dom_node_get_previous_sibling(n, &n);
	if (err != DOM_NO_ERR)
		return CSS_OK;

	while (n != NULL) {
		dom_node_type type;

		err = dom_node_get_node_type(n, &type);
		if (err != DOM_NO_ERR) {
			dom_node_unref(n);
			return CSS_OK;
		}

		if (type == DOM_ELEMENT_NODE)
			break;

		err = dom_node_get_previous_sibling(n, &prev);
		if (err != DOM_NO_ERR) {
			dom_node_unref(n);
			return CSS_OK;
		}

		dom_node_unref(n);
		n = prev;
	}

	if (n != NULL) {
		dom_string *name;

		err = dom_node_get_node_name(n, &name);
		if (err != DOM_NO_ERR) {
			dom_node_unref(n);
			return CSS_OK;
		}

		dom_node_unref(n);

		if (dom_string_caseless_lwc_isequal(name, qname->name)) {
			*sibling = n;
		}

		dom_string_unref(name);
	}

	return CSS_OK;
}

/**
 * Callback to find a named generic sibling node.
 *
 * \param pw       HTML document
 * \param node     DOM node
 * \param qname    Node name to search for
 * \param sibling  Pointer to location to receive ancestor
 * \return CSS_OK.
 *
 * \post \a sibling will contain the result, or NULL if there is no match
 */
css_error named_generic_sibling_node(void *pw, void *node,
		const css_qname *qname, void **sibling)
{
	dom_node *n = node;
	dom_node *prev;
	dom_exception err;

	*sibling = NULL;
	html_style_asks_siblings(node, true, false);

	err = dom_node_get_previous_sibling(n, &n);
	if (err != DOM_NO_ERR)
		return CSS_OK;

	while (n != NULL) {
		dom_node_type type;
		dom_string *name;

		err = dom_node_get_node_type(n, &type);
		if (err != DOM_NO_ERR) {
			dom_node_unref(n);
			return CSS_OK;
		}

		if (type == DOM_ELEMENT_NODE) {
			err = dom_node_get_node_name(n, &name);
			if (err != DOM_NO_ERR) {
				dom_node_unref(n);
				return CSS_OK;
			}

			if (dom_string_caseless_lwc_isequal(name,
					qname->name)) {
				dom_string_unref(name);
				dom_node_unref(n);
				*sibling = n;
				break;
			}
			dom_string_unref(name);
		}

		err = dom_node_get_previous_sibling(n, &prev);
		if (err != DOM_NO_ERR) {
			dom_node_unref(n);
			return CSS_OK;
		}

		dom_node_unref(n);
		n = prev;
	}

	return CSS_OK;
}

/** Callback to get the previous sibling with a name, to look if its style can
 * be used again. */
css_error similar_sibling_node(void *pw, void *node,
		const css_qname *qname, void **sibling)
{
	dom_node *n = node;

	do {
		n = dom_script_previous(n);
	} while (n != NULL && (dom_script_type(n) != DOM_ELEMENT_NODE ||
			dom_string_caseless_lwc_isequal(dom_script_name(n),
			qname->name) == false));
	*sibling = n;
	return CSS_OK;
}

/**
 * Callback to retrieve the parent of a node.
 *
 * \param pw      HTML document
 * \param node    DOM node
 * \param parent  Pointer to location to receive parent
 * \return CSS_OK.
 *
 * \post \a parent will contain the result, or NULL if there is no match
 */
css_error parent_node(void *pw, void *node, void **parent)
{
	dom_element_parent_node(node, (struct dom_element **)parent);
	dom_node_unref(*parent);

	return CSS_OK;
}

/**
 * Callback to retrieve the preceding sibling of a node.
 *
 * \param pw       HTML document
 * \param node     DOM node
 * \param sibling  Pointer to location to receive sibling
 * \return CSS_OK.
 *
 * \post \a sibling will contain the result, or NULL if there is no match
 */
css_error sibling_node(void *pw, void *node, void **sibling)
{
	dom_node *n = node;
	dom_node *prev;
	dom_exception err;

	*sibling = NULL;
	html_style_asks_siblings(node, true, false);

	/* Find sibling element */
	err = dom_node_get_previous_sibling(n, &n);
	if (err != DOM_NO_ERR)
		return CSS_OK;

	while (n != NULL) {
		dom_node_type type;

		err = dom_node_get_node_type(n, &type);
		if (err != DOM_NO_ERR) {
			dom_node_unref(n);
			return CSS_OK;
		}

		if (type == DOM_ELEMENT_NODE)
			break;

		err = dom_node_get_previous_sibling(n, &prev);
		if (err != DOM_NO_ERR) {
			dom_node_unref(n);
			return CSS_OK;
		}

		dom_node_unref(n);
		n = prev;
	}

	if (n != NULL) {
		/** \todo Sort out reference counting */
		dom_node_unref(n);

		*sibling = n;
	}

	return CSS_OK;
}

/**
 * Callback to determine if a node has the given name.
 *
 * \param pw     HTML document
 * \param node   DOM node
 * \param qname  Name to match
 * \param match  Pointer to location to receive result
 * \return CSS_OK.
 *
 * \post \a match will contain true if the node matches and false otherwise.
 */
css_error node_has_name(void *pw, void *node,
		const css_qname *qname, bool *match)
{
	nscss_select_ctx *ctx = pw;
	dom_node *n = node;

	if (lwc_string_isequal(qname->name, ctx->universal, match) ==
			lwc_error_ok && *match == false) {
		dom_string *name;
		dom_exception err;

		err = dom_node_get_node_name(n, &name);
		if (err != DOM_NO_ERR)
			return CSS_OK;

		/* Element names are case insensitive in HTML */
		*match = dom_string_caseless_lwc_isequal(name, qname->name);

		dom_string_unref(name);
	}

	return CSS_OK;
}

/**
 * Callback to determine if a node has the given class.
 *
 * \param pw     HTML document
 * \param node   DOM node
 * \param name   Name to match
 * \param match  Pointer to location to receive result
 * \return CSS_OK.
 *
 * \post \a match will contain true if the node matches and false otherwise.
 */
css_error node_has_class(void *pw, void *node,
		lwc_string *name, bool *match)
{
	dom_node *n = node;
	dom_exception err;

	/** \todo: Ensure that libdom performs case-insensitive
	 * matching in quirks mode */
	err = dom_element_has_class(n, name, match);

	assert(err == DOM_NO_ERR);

	return CSS_OK;
}

/**
 * Callback to determine if a node has the given id.
 *
 * \param pw     HTML document
 * \param node   DOM node
 * \param name   Name to match
 * \param match  Pointer to location to receive result
 * \return CSS_OK.
 *
 * \post \a match will contain true if the node matches and false otherwise.
 */
css_error node_has_id(void *pw, void *node,
		lwc_string *name, bool *match)
{
	nscss_select_ctx *ctx = pw;
	dom_node *n = node;
	dom_string *attr;
	dom_exception err;

	*match = false;

	/** \todo Assumes an HTML DOM */
	err = dom_html_element_get_id(n, &attr);
	if (err != DOM_NO_ERR)
		return CSS_OK;

	if (attr != NULL) {
		*match = ctx->quirks ? dom_string_caseless_lwc_isequal(attr,
				name) : dom_string_lwc_isequal(attr, name);

		dom_string_unref(attr);
	}

	return CSS_OK;
}

/**
 * Callback to determine if a node has an attribute with the given name.
 *
 * \param pw     HTML document
 * \param node   DOM node
 * \param qname  Name to match
 * \param match  Pointer to location to receive result
 * \return CSS_OK on success,
 *         CSS_NOMEM on memory exhaustion.
 *
 * \post \a match will contain true if the node matches and false otherwise.
 */
css_error node_has_attribute(void *pw, void *node,
		const css_qname *qname, bool *match)
{
	dom_node *n = node;
	dom_string *name;
	dom_exception err;

	if (lwc_string_length(qname->name) == 5 && strncasecmp(
			lwc_string_data(qname->name), "style", 5) == 0)
		html_style_asks_attribute();

	err = dom_string_create_interned(
			(const uint8_t *) lwc_string_data(qname->name),
			lwc_string_length(qname->name), &name);
	if (err != DOM_NO_ERR)
		return CSS_NOMEM;

	err = dom_element_has_attribute(n, name, match);
	if (err != DOM_NO_ERR) {
		dom_string_unref(name);
		return CSS_OK;
	}

	dom_string_unref(name);

	return CSS_OK;
}

/** Tell if a name has a capital letter. */
static bool has_capital(const char *name, size_t length)
{
	while (length > 0) {
		length--;
		if (name[length] >= 'A' && name[length] <= 'Z')
			return true;
	}
	return false;
}

/**
 * Get the value of an attribute to compare
 *
 * \param node     DOM node
 * \param qname    Name of the attribute
 * \param length   Updated to the length of the value
 * \return The value, or NULL if there is no attribute
 */
static const char *attribute_value(dom_node *node, const css_qname *qname,
		size_t *length)
{
	const char *name = lwc_string_data(qname->name);
	size_t len = lwc_string_length(qname->name);
	dom_string *value = dom_script_attribute((dom_element *)node, name,
			len), *copy = NULL;

	if (value == NULL && has_capital(name, len) && dom_string_create(
			(const uint8_t *)name, len, &copy) == DOM_NO_ERR) {
		dom_element_get_attribute(node, copy, &value);
		dom_string_unref(copy);
		if (value != NULL)
			dom_string_unref(value);
	}
	if (len == 5 && strncasecmp(name, "style", 5) == 0)
		html_style_asks_attribute();
	*length = value != NULL ? dom_string_byte_length(value) : 0;
	return value != NULL ? dom_string_data(value) : NULL;
}

/** Callback to get the value of an attribute. */
static css_error node_attribute(void *pw, void *node, lwc_string *name,
		lwc_string **value)
{
	css_qname qname = { NULL, name };
	size_t length;
	const char *text = attribute_value(node, &qname, &length);
	lwc_string *lower;

	*value = NULL;
	if (text == NULL && has_capital(lwc_string_data(name),
			lwc_string_length(name)) && lwc_string_tolower(name,
			&lower) == lwc_error_ok) {
		qname.name = lower;
		if (html_node_is_html(node))
			text = attribute_value(node, &qname, &length);
		lwc_string_unref(lower);
	}
	if (text != NULL && lwc_intern_string(text, length, value) !=
			lwc_error_ok)
		return CSS_NOMEM;
	return CSS_OK;
}

/**
 * Compare a part of the value of an attribute
 *
 * \param node     DOM node
 * \param qname    Name of the attribute
 * \param letters  How letters are compared
 * \param a        Text in the value
 * \param b        Text to match
 * \param n        Length of both
 * \return True if they are the same
 */
static bool same_text(dom_node *node, const css_qname *qname,
		css_attribute_letters letters, const char *a, const char *b,
		size_t n)
{
	if (strncasecmp(a, b, n) != 0)
		return false;
	return letters == CSS_ATTRIBUTE_LETTERS_ANY_CASE ||
			strncmp(a, b, n) == 0 ||
			(letters == CSS_ATTRIBUTE_LETTERS_NORMAL &&
			html_attribute_is_caseless(node,
			lwc_string_data(qname->name),
			lwc_string_length(qname->name)));
}

/**
 * Callback to determine if a node has an attribute with a given value
 *
 * \param pw       HTML document
 * \param node     DOM node
 * \param qname    Name to match
 * \param value    Value to match
 * \param letters  How letters are compared
 * \param match    Pointer to location to receive result
 * \return CSS_OK
 */
css_error node_has_attribute_equal(void *pw, void *node,
		const css_qname *qname, lwc_string *value,
		css_attribute_letters letters, bool *match)
{
	const char *want = lwc_string_data(value), *have;
	size_t n = lwc_string_length(value), length;

	have = attribute_value(node, qname, &length);
	*match = have != NULL && length == n &&
			same_text(node, qname, letters, have, want, n);

	return CSS_OK;
}

/**
 * Callback to determine if a node has an attribute that is a value, or that
 * starts with it and a dash
 *
 * \param pw       HTML document
 * \param node     DOM node
 * \param qname    Name to match
 * \param value    Value to match
 * \param letters  How letters are compared
 * \param match    Pointer to location to receive result
 * \return CSS_OK
 */
css_error node_has_attribute_dashmatch(void *pw, void *node,
		const css_qname *qname, lwc_string *value,
		css_attribute_letters letters, bool *match)
{
	const char *want = lwc_string_data(value), *have;
	size_t n = lwc_string_length(value), length;

	have = attribute_value(node, qname, &length);
	*match = have != NULL && length >= n &&
			same_text(node, qname, letters, have, want, n) &&
			(length == n || have[n] == '-');

	return CSS_OK;
}

/**
 * Callback to determine if a node has an attribute with a given word in it
 *
 * \param pw       HTML document
 * \param node     DOM node
 * \param qname    Name to match
 * \param value    Value to match
 * \param letters  How letters are compared
 * \param match    Pointer to location to receive result
 * \return CSS_OK
 */
css_error node_has_attribute_includes(void *pw, void *node,
		const css_qname *qname, lwc_string *value,
		css_attribute_letters letters, bool *match)
{
	const char *want = lwc_string_data(value), *have;
	size_t n = lwc_string_length(value), length;

	have = attribute_value(node, qname, &length);
	*match = false;
	while (n > 0 && length > 0 && *match == false) {
		size_t word = strcspn(have, " \t\r\n\f");

		*match = word == n && same_text(node, qname, letters,
				have, want, n);
		word += word < length;
		have += word;
		length -= word;
	}

	return CSS_OK;
}

/**
 * Callback to determine if a node has an attribute that starts with a value
 *
 * \param pw       HTML document
 * \param node     DOM node
 * \param qname    Name to match
 * \param value    Value to match
 * \param letters  How letters are compared
 * \param match    Pointer to location to receive result
 * \return CSS_OK
 */
css_error node_has_attribute_prefix(void *pw, void *node,
		const css_qname *qname, lwc_string *value,
		css_attribute_letters letters, bool *match)
{
	const char *want = lwc_string_data(value), *have;
	size_t n = lwc_string_length(value), length;

	have = attribute_value(node, qname, &length);
	*match = n > 0 && length >= n &&
			same_text(node, qname, letters, have, want, n);

	return CSS_OK;
}

/**
 * Callback to determine if a node has an attribute that ends with a value
 *
 * \param pw       HTML document
 * \param node     DOM node
 * \param qname    Name to match
 * \param value    Value to match
 * \param letters  How letters are compared
 * \param match    Pointer to location to receive result
 * \return CSS_OK
 */
css_error node_has_attribute_suffix(void *pw, void *node,
		const css_qname *qname, lwc_string *value,
		css_attribute_letters letters, bool *match)
{
	const char *want = lwc_string_data(value), *have;
	size_t n = lwc_string_length(value), length;

	have = attribute_value(node, qname, &length);
	*match = n > 0 && length >= n &&
			same_text(node, qname, letters, have + length - n,
			want, n);

	return CSS_OK;
}

/**
 * Callback to determine if a node has an attribute that contains a value
 *
 * \param pw       HTML document
 * \param node     DOM node
 * \param qname    Name to match
 * \param value    Value to match
 * \param letters  How letters are compared
 * \param match    Pointer to location to receive result
 * \return CSS_OK
 */
css_error node_has_attribute_substring(void *pw, void *node,
		const css_qname *qname, lwc_string *value,
		css_attribute_letters letters, bool *match)
{
	const char *want = lwc_string_data(value), *have;
	size_t n = lwc_string_length(value), length;

	have = attribute_value(node, qname, &length);
	*match = false;
	for (; n > 0 && length >= n && *match == false; have++, length--)
		*match = same_text(node, qname, letters, have, want, n);

	return CSS_OK;
}

/**
 * Callback to determine if a node is the root node of the document.
 *
 * \param pw     HTML document
 * \param node   DOM node
 * \param match  Pointer to location to receive result
 * \return CSS_OK.
 *
 * \post \a match will contain true if the node matches and false otherwise.
 */
css_error node_is_root(void *pw, void *node, bool *match)
{
	dom_node *n = node;
	dom_node *parent;
	dom_node_type type;
	dom_exception err;

	err = dom_node_get_parent_node(n, &parent);
	if (err != DOM_NO_ERR) {
		return CSS_NOMEM;
	}

	if (parent != NULL) {
		err = dom_node_get_node_type(parent, &type);

		dom_node_unref(parent);

		if (err != DOM_NO_ERR)
			return CSS_NOMEM;

		if (type != DOM_DOCUMENT_NODE) {
			*match = false;
			return CSS_OK;
		}
	}

	*match = true;

	return CSS_OK;
}

/** Tell if two elements have the same name and namespace. */
static bool same_type(dom_node *a, dom_node *b)
{
	dom_string *x = dom_script_name(a), *y = dom_script_name(b);
	dom_string *s = dom_script_namespace(a), *t = dom_script_namespace(b);

	return x != NULL && y != NULL && (x == y ||
			dom_string_caseless_isequal(x, y)) && (s == t ||
			(s != NULL && t != NULL && dom_string_isequal(s, t)));
}

/** Callback to tell if a node has no sibling on one side. */
css_error node_is_end(void *pw, void *n, bool same_name, bool after,
		bool *match)
{
	dom_node *node = n;

	if (same_name)
		html_style_asks_siblings(node, after == false, after);
	else
		html_style_asks_end(node, after);
	do {
		node = after ? dom_script_next(node) :
				dom_script_previous(node);
	} while (node != NULL && (dom_script_type(node) != DOM_ELEMENT_NODE ||
			(same_name && same_type(n, node) == false)));
	*match = node == NULL;
	return CSS_OK;
}

/** The last answer of node_count_siblings() for one kind of question */
struct sibling_count {
	dom_node *node;
	uint32_t time; /**< of the tree */
	int32_t count;
};

/**
 * Callback to count a node's siblings.
 *
 * Styles are mostly made in the order of the document, so the count starts from
 * the last answer if that was for a node before this one.
 *
 * \param pw         HTML document
 * \param n          DOM node
 * \param same_name  Only count siblings with the same name, or all
 * \param after      Count anteceding instead of preceding siblings
 * \param count      Pointer to location to receive result
 * \return CSS_OK.
 *
 * \post \a count will contain the number of siblings
 */
css_error node_count_siblings(void *pw, void *n, bool same_name,
		bool after, int32_t *count)
{
	static struct sibling_count last[2][2];
	struct sibling_count *l = &last[same_name][after];
	const uint32_t time = dom_script_tree_time();
	dom_node *node = n;
	int32_t cnt = 0, steps = 0;

	html_style_asks_siblings(node, after == false, after);
	while (node != NULL && (l->time != time || node != l->node ||
			(same_name && same_type(n, node) == false)) &&
			(after == false || steps < 8)) {
		node = dom_script_previous(node);
		cnt += node != NULL && dom_script_type(node) ==
				DOM_ELEMENT_NODE && (same_name == false ||
				same_type(n, node));
		steps++;
	}
	if (node != NULL && node == l->node && l->time == time) {
		cnt = after ? l->count - cnt : l->count + cnt;
	} else if (after) {
		cnt = 0;
		for (node = dom_script_next(n); node != NULL;
				node = dom_script_next(node))
			cnt += dom_script_type(node) == DOM_ELEMENT_NODE &&
					(same_name == false ||
					same_type(n, node));
	}
	l->node = n;
	l->time = time;
	l->count = cnt;
	*count = cnt;
	return CSS_OK;
}

/**
 * Callback to determine if a node is empty.
 *
 * \param pw     HTML document
 * \param node   DOM node
 * \param match  Pointer to location to receive result
 * \return CSS_OK.
 *
 * \post \a match will contain true if the node is empty and false otherwise.
 */
css_error node_is_empty(void *pw, void *node, bool *match)
{
	dom_node *n = node, *next;
	dom_exception err;
	uint32_t length = 0;

	*match = true;
	html_style_asks_content(node);

	err = dom_node_get_first_child(n, &n);
	if (err != DOM_NO_ERR) {
		return CSS_BADPARM;
	}

	while (n != NULL) {
		dom_node_type ntype;
		err = dom_node_get_node_type(n, &ntype);
		if (err != DOM_NO_ERR) {
			dom_node_unref(n);
			return CSS_BADPARM;
		}

		if (ntype == DOM_TEXT_NODE || ntype == DOM_CDATA_SECTION_NODE)
			dom_characterdata_get_length(
					(dom_characterdata *)n, &length);
		if (ntype == DOM_ELEMENT_NODE || length > 0) {
			*match = false;
			dom_node_unref(n);
			break;
		}

		err = dom_node_get_next_sibling(n, &next);
		if (err != DOM_NO_ERR) {
			dom_node_unref(n);
			return CSS_BADPARM;
		}
		dom_node_unref(n);
		n = next;
	}

	return CSS_OK;
}

/**
 * Callback to determine if a node is a linking element.
 *
 * \param pw     HTML document
 * \param n      DOM node
 * \param match  Pointer to location to receive result
 * \return CSS_OK.
 *
 * \post \a match will contain true if the node matches and false otherwise.
 */
css_error node_is_link(void *pw, void *n, bool *match)
{
	dom_node *node = n;
	dom_exception exc;
	dom_string *node_name = NULL;

	exc = dom_node_get_node_name(node, &node_name);
	if ((exc != DOM_NO_ERR) || (node_name == NULL)) {
		return CSS_NOMEM;
	}

	if (dom_string_caseless_lwc_isequal(node_name, corestring_lwc_a)) {
		bool has_href;
		exc = dom_element_has_attribute(node, corestring_dom_href,
				&has_href);
		if ((exc == DOM_NO_ERR) && (has_href)) {
			*match = true;
		} else {
			*match = false;
		}
	} else {
		*match = false;
	}
	dom_string_unref(node_name);

	return CSS_OK;
}

/**
 * Callback to determine if a node is a linking element whose target has been
 * visited.
 *
 * \param pw     HTML document
 * \param node   DOM node
 * \param match  Pointer to location to receive result
 * \return CSS_OK.
 *
 * \post \a match will contain true if the node matches and false otherwise.
 */
css_error node_is_visited(void *pw, void *node, bool *match)
{
	nscss_select_ctx *ctx = pw;
	nsurl *url;
	nserror error;
	const struct url_data *data;

	dom_exception exc;
	dom_node *n = node;
	dom_string *s = NULL;

	*match = false;

	exc = dom_node_get_node_name(n, &s);
	if ((exc != DOM_NO_ERR) || (s == NULL)) {
		return CSS_NOMEM;
	}

	if (!dom_string_caseless_lwc_isequal(s, corestring_lwc_a)) {
		/* Can't be visited; not ancher element */
		dom_string_unref(s);
		return CSS_OK;
	}

	/* Finished with node name string */
	dom_string_unref(s);
	s = NULL;

	exc = dom_element_get_attribute(n, corestring_dom_href, &s);
	if ((exc != DOM_NO_ERR) || (s == NULL)) {
		/* Can't be visited; not got a URL */
		return CSS_OK;
	}

	/* Make href absolute */
	/* TODO: this duplicates what we do for box->href
	 *       should we put the absolute URL on the dom node? */
	error = nsurl_join(ctx->base_url, dom_string_data(s), &url);

	/* Finished with href string */
	dom_string_unref(s);

	if (error != NSERROR_OK) {
		/* Couldn't make nsurl object */
		return CSS_NOMEM;
	}

	data = urldb_get_url_data(url);

	/* Visited if in the db and has
	 * non-zero visit count */
	if (data != NULL && data->visits > 0)
		*match = true;

	nsurl_unref(url);

	return CSS_OK;
}

/**
 * Callback to determine if a node is currently being hovered over.
 *
 * \param pw     HTML document
 * \param node   DOM node
 * \param match  Pointer to location to receive result
 * \return CSS_OK.
 *
 * \post \a match will contain true if the node matches and false otherwise.
 */
css_error node_is_hover(void *pw, void *node, bool *match)
{
	*match = html_node_is_hover(node, true);

	return CSS_OK;
}

/**
 * Callback to determine if a node is currently activated.
 *
 * \param pw     HTML document
 * \param node   DOM node
 * \param match  Pointer to location to receive result
 * \return CSS_OK.
 *
 * \post \a match will contain true if the node matches and false otherwise.
 */
css_error node_is_active(void *pw, void *node, bool *match)
{
	/** \todo Support active nodes */

	*match = false;

	return CSS_OK;
}

/**
 * Callback to determine if a node has the input focus.
 *
 * \param pw     HTML document
 * \param node   DOM node
 * \param match  Pointer to location to receive result
 * \return CSS_OK.
 *
 * \post \a match will contain true if the node matches and false otherwise.
 */
css_error node_is_focus(void *pw, void *node, bool *match)
{
	*match = html_node_is_focus(node, true);

	return CSS_OK;
}

/** Tell if a node is an element. */
static bool is_element(dom_node *n)
{
	dom_node_type type;

	return dom_node_get_node_type(n, &type) == DOM_NO_ERR &&
			type == DOM_ELEMENT_NODE;
}

/** Tell if a control is on. */
static bool is_checked(dom_node *n)
{
	dom_html_element_type tag = DOM_HTML_ELEMENT_TYPE__UNKNOWN;
	dom_string *type = NULL;
	bool on = false;

	if (is_element(n) == false)
		return false;
	dom_html_element_get_tag_type(n, &tag);
	if (tag == DOM_HTML_ELEMENT_TYPE_OPTION) {
		dom_html_option_element_get_selected(
				(dom_html_option_element *)n, &on);
	} else if (tag == DOM_HTML_ELEMENT_TYPE_INPUT) {
		dom_html_input_element_get_type((dom_html_input_element *)n,
				&type);
		if (type != NULL && (dom_string_caseless_lwc_isequal(type,
				corestring_lwc_checkbox) ||
				dom_string_caseless_lwc_isequal(type,
				corestring_lwc_radio)))
			dom_html_input_element_get_checked(
					(dom_html_input_element *)n, &on);
		if (type != NULL)
			dom_string_unref(type);
	}
	return on;
}

/**
 * Callback to determine if a node is enabled.
 *
 * \param pw     HTML document
 * \param node   DOM node
 * \param match  Pointer to location to receive result
 * \return CSS_OK.
 *
 * \post \a match with contain true if the node is enabled and false otherwise.
 */
css_error node_is_enabled(void *pw, void *node, bool *match)
{
	*match = html_node_can_be_disabled(node) &&
			html_node_is_disabled(node) == false;

	return CSS_OK;
}

/**
 * Callback to determine if a node is disabled.
 *
 * \param pw     HTML document
 * \param node   DOM node
 * \param match  Pointer to location to receive result
 * \return CSS_OK.
 *
 * \post \a match with contain true if the node is disabled and false otherwise.
 */
css_error node_is_disabled(void *pw, void *node, bool *match)
{
	*match = html_node_is_disabled(node);

	return CSS_OK;
}

/**
 * Callback to determine if a node is checked.
 *
 * \param pw     HTML document
 * \param node   DOM node
 * \param match  Pointer to location to receive result
 * \return CSS_OK.
 *
 * \post \a match with contain true if the node is checked and false otherwise.
 */
css_error node_is_checked(void *pw, void *node, bool *match)
{
	html_style_asks_siblings(node, true, true);
	*match = is_checked(node);

	return CSS_OK;
}

/**
 * Callback to determine if a node is the target of the document URL.
 *
 * \param pw     HTML document
 * \param node   DOM node
 * \param match  Pointer to location to receive result
 * \return CSS_OK.
 *
 * \post \a match with contain true if the node matches and false otherwise.
 */
css_error node_is_target(void *pw, void *node, bool *match)
{
	/** \todo Support target */

	*match = false;

	return CSS_OK;
}

/**
 * Callback to determine if a node has the given language
 *
 * \param pw     HTML document
 * \param node   DOM node
 * \param lang   Language specifier to match
 * \param match  Pointer to location to receive result
 * \return CSS_OK.
 *
 * \post \a match will contain true if the node matches and false otherwise.
 */
css_error node_is_lang(void *pw, void *node,
		lwc_string *lang, bool *match)
{
	*match = html_node_has_language(node, lwc_string_data(lang),
			lwc_string_length(lang));

	return CSS_OK;
}

/** Callback to test the pseudo classes that libcss knows by name only. */
css_error node_has_state(void *pw, void *node, lwc_string *name,
		lwc_string *value, bool *match)
{
	int state = html_state_find(lwc_string_data(name),
			lwc_string_length(name));

	if (html_state_asks_around(state)) {
		html_style_asks_content(node);
		html_style_asks_siblings(node, true, true);
	}
	*match = html_node_has_state(node, state, value != NULL ?
			lwc_string_data(value) : NULL, value != NULL ?
			lwc_string_length(value) : 0, true);

	return CSS_OK;
}

/** Skip nodes that are not elements. */
static dom_node *element_from(dom_node *node)
{
	while (node != NULL && dom_script_type(node) != DOM_ELEMENT_NODE)
		node = dom_script_next(node);
	return node;
}

/** Callback to get the first child that is an element. */
css_error node_first_child(void *pw, void *node, void **child)
{
	*child = element_from(dom_script_first(node));

	return CSS_OK;
}

/** Callback to get the next sibling that is an element. */
css_error node_next_sibling(void *pw, void *node, void **sibling)
{
	html_style_asks_siblings(node, false, true);
	*sibling = element_from(dom_script_next(node));

	return CSS_OK;
}

/** Callback to get the parent in the tree that is shown. */
css_error node_shown_parent(void *pw, void *node, void **parent)
{
	dom_node *n = dom_script_shown_parent(node);

	*parent = n != NULL && is_element(n) ? n : NULL;

	return CSS_OK;
}

/** Get an attribute that shadow trees use, or NULL. */
static dom_string *tree_attribute(dom_node *node, const char *name)
{
	return dom_script_attribute((dom_element *)node, name, strlen(name));
}

/** Get the element of the shadow root that a node is in, or NULL. */
static dom_node *host_around(dom_node *node)
{
	return dom_script_host(dom_script_root(node));
}

/** Add a tree to the ones whose rules can apply to an element. */
static void add_tree(css_tree *trees, uint32_t *count, dom_node *root,
		void *through, css_tree_relation relation)
{
	css_tree *tree = &trees[*count];

	if (*count == CSS_MAX_TREES)
		return;
	tree->host = dom_script_host(root);
	tree->root = tree->host != NULL ? root : NULL;
	tree->through = through;
	tree->relation = relation;
	(*count)++;
}

/** Callback to get the trees whose rules can apply to an element. */
css_error node_trees(void *pw, void *node, css_tree *trees, uint32_t *count,
		bool *alone)
{
	dom_node *hosts[CSS_MAX_TREES - 1], *host = NULL, *slot, *parent;
	uint32_t depth = 0;

	*count = 0;
	*alone = false;
	if (dom_script_has_shadows() == false) {
		memset(trees, 0, sizeof(*trees));
		trees->relation = CSS_TREE_OWN;
		*count = 1;
		return CSS_OK;
	}
	if (tree_attribute(node, "part") != NULL)
		host = host_around(node);
	while (host != NULL && depth < CSS_MAX_TREES - 1) {
		hosts[depth++] = host;
		host = tree_attribute(host, "exportparts") == NULL ? NULL :
				host_around(host);
	}
	*alone = depth > 0;
	while (depth-- > 0)
		add_tree(trees, count, dom_script_root(hosts[depth]),
				hosts[depth], CSS_TREE_PART);
	add_tree(trees, count, dom_script_root(node), NULL, CSS_TREE_OWN);
	for (slot = dom_script_is_slot(node) ? NULL : dom_script_slot(node);
			slot != NULL; slot = dom_script_slot(slot)) {
		add_tree(trees, count, dom_script_root(slot), slot,
				CSS_TREE_SLOTTED);
		*alone = true;
	}
	if (dom_script_shadow(node) != NULL) {
		add_tree(trees, count, dom_script_shadow(node), NULL,
				CSS_TREE_HOST);
		*alone = true;
	}
	parent = dom_script_parent(node);
	*alone |= parent != NULL && dom_script_host(parent) != NULL;

	return CSS_OK;
}

/** Tell if a list of words has a word. */
static bool has_word(dom_string *list, const char *word, size_t length)
{
	const char *s = list == NULL ? "" : dom_string_data(list);
	size_t n;

	while (*(s += strspn(s, " \t\r\n\f")) != '\0') {
		n = strcspn(s, " \t\r\n\f");
		if (n == length && memcmp(s, word, n) == 0)
			return true;
		s += n;
	}
	return false;
}

/** Tell if an element is a part with a name, seen from outside an element. */
static bool is_part(dom_node *node, dom_node *host, const char *name,
		size_t length)
{
	dom_node *inner = host_around(node), *outer;
	dom_string *exports;
	const char *s, *end, *colon, *to;

	if (inner == host)
		return has_word(tree_attribute(node, "part"), name, length);
	while (inner != NULL && (outer = host_around(inner)) != host)
		inner = outer;
	exports = inner == NULL ? NULL : tree_attribute(inner, "exportparts");
	if (exports == NULL)
		return false;
	for (s = dom_string_data(exports); *s != '\0'; s = end +
			(*end == ',')) {
		s += strspn(s, " \t\r\n\f");
		end = s + strcspn(s, ",");
		colon = memchr(s, ':', end - s);
		to = colon == NULL ? s : colon + 1;
		to += strspn(to, " \t\r\n\f");
		if (strncmp(to, name, length) == 0 &&
				strcspn(to, " \t\r\n\f,:") == length &&
				is_part(node, inner, s,
				strcspn(s, " \t\r\n\f,:")))
			return true;
	}
	return false;
}

/** Callback to tell if an element is a part with some names. */
css_error node_is_part(void *pw, void *node, void *host, lwc_string *names,
		bool *match)
{
	const char *s = lwc_string_data(names);
	const char *end = s + lwc_string_length(names), *comma;

	*match = true;
	for (; s < end && *match; s = comma + 1) {
		comma = memchr(s, ',', end - s);
		if (comma == NULL)
			comma = end;
		*match = is_part(node, host, s, comma - s);
	}

	return CSS_OK;
}

/** Callback to note that a style depends on what is in and after a node. */
void node_asks_has(void *pw, void *node, const void *list, bool beside,
		bool match)
{
	const nscss_select_ctx *ctx = pw;

	html_style_asks_has(node, ctx->ctx, list, beside, match);
}

/* exported function documented in css/select.h */
bool nscss_has(nscss_select_ctx *ctx, dom_node *n, const void *list,
		const css_media *media)
{
	bool match = false;

	css_select_has(ctx->ctx, n, list, media, &selection_handler, ctx,
			&match);
	return match;
}

/**
 * Callback to get what \@container rules can ask about an element.
 *
 * \param pw      HTML document
 * \param node    DOM node
 * \param style   Updated to its style, or NULL
 * \param width   Updated to the width of its content
 * \param height  Updated to the height of its content
 * \return CSS_OK
 */
static css_error node_container(void *pw, void *node,
		const css_computed_style **style, css_fixed *width,
		css_fixed *height)
{
	*style = html_container_style(node, width, height);
	return CSS_OK;
}

/**
 * Callback to retrieve the User-Agent defaults for a CSS property.
 *
 * \param pw        HTML document
 * \param property  Property to retrieve defaults for
 * \param hint      Pointer to hint object to populate
 * \return CSS_OK       on success,
 *         CSS_INVALID  if the property should not have a user-agent default.
 */
css_error ua_default_for_property(void *pw, uint32_t property, css_hint *hint)
{
	if (property == CSS_PROP_COLOR) {
		hint->data.color = 0xff000000;
		hint->status = CSS_COLOR_COLOR;
	} else if (property == CSS_PROP_FONT_FAMILY) {
		hint->data.strings = NULL;
		switch (nsoption_int(font_default)) {
		case PLOT_FONT_FAMILY_SANS_SERIF:
			hint->status = CSS_FONT_FAMILY_SANS_SERIF;
			break;
		case PLOT_FONT_FAMILY_SERIF:
			hint->status = CSS_FONT_FAMILY_SERIF;
			break;
		case PLOT_FONT_FAMILY_MONOSPACE:
			hint->status = CSS_FONT_FAMILY_MONOSPACE;
			break;
		case PLOT_FONT_FAMILY_CURSIVE:
			hint->status = CSS_FONT_FAMILY_CURSIVE;
			break;
		case PLOT_FONT_FAMILY_FANTASY:
			hint->status = CSS_FONT_FAMILY_FANTASY;
			break;
		}
	} else if (property == CSS_PROP_QUOTES) {
		hint->data.strings = NULL;
		hint->status = CSS_QUOTES_AUTO;
	} else if (property == CSS_PROP_VOICE_FAMILY) {
		/** \todo Fix this when we have voice-family done */
		hint->data.strings = NULL;
		hint->status = 0;
	} else {
		return CSS_INVALID;
	}

	return CSS_OK;
}

css_error set_libcss_node_data(void *pw, void *node, void *libcss_node_data)
{
	dom_node *n = node;
	dom_exception err;
	void *old_node_data;

	/* Set this node's node data */
	err = dom_node_set_user_data(n,
			corestring_dom___ns_key_libcss_node_data,
			libcss_node_data, nscss_dom_user_data_handler,
			(void *) &old_node_data);
	if (err != DOM_NO_ERR) {
		return CSS_NOMEM;
	}

	if (old_node_data != NULL && old_node_data != libcss_node_data)
		css_libcss_node_data_handler(&selection_handler,
				CSS_NODE_DELETED, NULL, n, NULL, old_node_data);

	return CSS_OK;
}

css_error get_libcss_node_data(void *pw, void *node, void **libcss_node_data)
{
	dom_node *n = node;
	dom_exception err;

	/* Get this node's node data */
	err = dom_node_get_user_data(n,
			corestring_dom___ns_key_libcss_node_data,
			libcss_node_data);
	if (err != DOM_NO_ERR) {
		return CSS_NOMEM;
	}

	return CSS_OK;
}
