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
 */

#ifndef NETSURF_HTML_STYLES_H
#define NETSURF_HTML_STYLES_H

#include <libcss/libcss.h>

struct html_content;
struct dom_node;

/**
 * Get the styles that an element had before if they are still right.
 *
 * \param parent_style The style of the parent, or NULL for the root
 * \return A copy that the caller destroys, or NULL
 */
css_select_results *html_known_styles(struct html_content *c,
		struct dom_node *node, const css_computed_style *parent_style);

/**
 * Tell if elements inside an element are marked and have to be visited, though
 * the document did not change there.
 *
 * \param visited Whether they are visited now, so the note is dropped
 */
bool html_styles_wait_below(struct dom_node *node, bool visited);

/** Remember the styles of an element. Call html_known_styles before. */
void html_remember_styles(struct html_content *c, struct dom_node *node,
		const css_computed_style *parent_style,
		css_select_results *styles);

/**
 * Get the styles that an element had when styles were last computed.
 *
 * \return The styles, which belong to the node, or NULL if the element could
 *         not be seen
 */
css_select_results *html_last_styles(struct dom_node *node);

/**
 * Give an element other styles that mean nothing for its children.
 *
 * \param styles The styles, which are copied
 */
void html_replace_styles(struct dom_node *node, css_select_results *styles);

/**
 * Get the style of an element that is in the document and that is not hidden
 * by its own display property or that of an ancestor.
 *
 * \param serial Updated to a number that changes with the style. May be NULL.
 * \return The style, which belongs to the node, or NULL
 */
const css_computed_style *html_shown_style(struct html_content *c,
		struct dom_node *node, uint32_t *serial);

/** Note that an element changed, or that all styles did if node is NULL. */
void html_styles_changed(struct html_content *c, struct dom_node *node);

/** Note whether the style that is chosen has a length measured with a font. */
void html_style_asks_font(bool asks);

/** Remember styles if they have lengths that were measured with a font. */
void html_note_measured(struct html_content *c,
		const css_select_results *styles);

/** Mark the elements that a new font of the page can change. */
void html_font_arrived(struct html_content *c);

/** Forget the measured styles of a page. */
void html_forget_measured(struct html_content *c);

/**
 * Note that the style sheets of the shadow tree of an element changed.
 */
void html_tree_styles_changed(struct html_content *c, struct dom_node *host);

/**
 * Mark the elements that some style sheets can match, after these came or went.
 *
 * \param c        the page
 * \param targets  the elements
 * \param ctx      the new selection context if it has all sheets that were
 *                 there before, or NULL
 * \return false if it is not known which elements change
 */
bool html_sheets_changed(struct html_content *c,
		const css_select_targets *targets,
		const css_select_ctx *ctx);

/** Whether some style asked for a ":has()". */
bool html_styles_use_has(void);

/** Note that a style depends on the siblings of an element. */
void html_style_asks_siblings(struct dom_node *node, bool before, bool after);

/** Note that a style depends on whether there is an element before this one, or
 * after it. */
void html_style_asks_end(struct dom_node *node, bool after);

/** Note that the style of an element depends on its children. */
void html_style_asks_content(struct dom_node *node);

/**
 * Note that a style depends on what is in an element and after it.
 *
 * \param ctx     The selection context
 * \param list    The argument of :has(), or NULL if it can not be asked again
 * \param beside  Whether it looks at what is after the element
 * \param match   Whether the element matches now
 */
void html_style_asks_has(struct dom_node *node, const void *ctx,
		const void *list, bool beside, bool match);

/**
 * Ask the :has() again whose element had a change inside or after it. To be
 * called before styles are looked at.
 */
void html_settle_has(struct html_content *c);

/**
 * Get what \@container rules can ask about an element.
 *
 * The size is the one of the last layout. If the element is a container for
 * sizes, its size is looked at after each layout from now on.
 *
 * \param width  Updated to the width of the content in CSS pixels
 * \param height Updated to the height of the content in CSS pixels
 * \return The style, which belongs to the node, or NULL
 */
const css_computed_style *html_container_style(struct dom_node *node,
		css_fixed *width, css_fixed *height);

/**
 * Look for containers that got another size in the last layout.
 *
 * \return Whether there are some. Styles that depend on them are not known any
 *         more.
 */
bool html_containers_changed(struct html_content *c);

/** Note that a style depends on the text of style attributes. */
void html_style_asks_attribute(void);

/** Note that a style depends on the value of a control. */
void html_style_asks_value(void);

/** Note that the value of a control changed. */
void html_value_changed(struct html_content *c, struct dom_node *node);

/** Tell if a style attribute has a meaning for its element only. */
bool html_style_attribute_is_own(void);

/** Note that only the style attribute of an element changed. */
void html_style_attribute_changed(struct dom_node *node);

/**
 * Bring all styles up to date. Elements that get other styles are noted as
 * changed, so that their boxes are not kept.
 */
void html_refresh_styles(struct html_content *c, struct dom_node *root);

#endif
