/*
 * Copyright 2020 Vincent Sanders <vince@netsurf-browser.org>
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
 * HTML content handler CSS interface.
 */

#ifndef NETSURF_HTML_CSS_H
#define NETSURF_HTML_CSS_H

/**
 * Initialise html content css handling.
 *
 * \return NSERROR_OK on success else error code
 */
nserror html_css_init(void);

/**
 * Finalise html content css handling.
 */
void html_css_fini(void);

/**
 * create a new css selection context for an html content.
 *
 * \param c The html content to create css selction on.
 * \param select_ctx A pointer to receive the new context.
 * \return NSERROR_OK on success and \a select_ctx updated else error code
 */
nserror html_css_new_selection_context(struct html_content *c, css_select_ctx **select_ctx);

/**
 * Change the selection context for shadow trees that got their style sheets
 * or lost them. Only the elements in these trees get new styles.
 *
 * \param c  HTML content with a selection context
 * \return false if other sheets changed too and a new context is needed
 */
bool html_css_update_trees(struct html_content *c);

/** Free the list of the sheets in the selection context. */
void html_css_forget_used(struct html_content *c);

/**
 * Initialise core stylesheets for a content
 *
 * \param c content structure to update
 * \return NSERROR_OK on success or error code
 */
nserror html_css_new_stylesheets(struct html_content *c);

/**
 * Initialise quirk stylesheets for a content
 *
 * \param c content structure to update
 * \return NSERROR_OK on success or error code
 */
nserror html_css_quirks_stylesheets(struct html_content *c);

/**
 * Free all css stylesheets associated with an HTML content. 
 *
 * \param html The HTML content to free stylesheets from.
 * \return NSERROR_OK on success or error code.
 */
nserror html_css_free_stylesheets(struct html_content *html);

/**
 * determine if any of the stylesheets were loaded insecurely
 *
 * \param htmlc The HTML content to check.
 * \return true if there were insecurely loadd stylesheets else false.
 */
bool html_css_saw_insecure_stylesheets(struct html_content *htmlc);

/**
 * process a css stylesheet dom LINK node 
 *
 * \param htmlc The HTML content.
 * \param node the DOM link node to process. 
 * \return true on success else false.
 */
bool html_css_process_link(struct html_content *htmlc, dom_node *node);

/**
 * process a css style dom node 
 *
 * \param htmlc The HTML content.
 * \param node the DOM node to process. 
 * \return true on success else false.
 */
bool html_css_process_style(struct html_content *htmlc, dom_node *node);

/**
 * process a css style dom node update 
 *
 * \param htmlc The HTML content.
 * \param node the DOM node to process. 
 * \return true on success else false.
 */
bool html_css_update_style(struct html_content *htmlc, dom_node *node);



/** Test if a script of the parser has to wait for style sheets. */
bool html_css_blocks_scripts(struct html_content *c);

/** Test if elements still wait for the events of their style sheets. */
bool html_css_events_waiting(struct html_content *c);

/** Look again at a link element after a change of its attributes. */
void html_css_update_link(struct html_content *htmlc, dom_node *node);

/**
 * Note that a script enabled a link, so an alternate sheet is used.
 */
void html_css_enable_link(struct html_content *htmlc, dom_node *node);

/** Get the number of the last load of an element's sheet, or 0. */
unsigned int html_css_sheet_serial(struct html_content *c, dom_node *node);

/**
 * Get the source text of the sheet of a link, or of a sheet that it imports.
 *
 * \param c      The HTML content
 * \param node   Link or style element
 * \param path   Index of the import to follow in each sheet
 * \param depth  Number of imports to follow
 * \param size   Updated to the length of the text
 * \param url    Updated to the address of the sheet
 * \return the text, or NULL if the sheet is not there
 */
const char *html_css_sheet_text(struct html_content *c, dom_node *node,
		const unsigned int *path, unsigned int depth, size_t *size,
		const char **url);

/**
 * Give a sheet of a script to a document or a shadow root.
 *
 * \param c      content that has the tree
 * \param root   shadow root, or NULL for the document
 * \param index  place in the list of the tree
 * \param id     number of this text, or 0 to end the list at the place
 * \param text   the style sheet, or NULL if it may be known
 * \param size   length of the text
 * \return false if there is no text and the sheet is not known
 */
bool html_css_adopt_sheet(struct html_content *c, struct dom_node *root,
		unsigned int index, unsigned int id, const char *text,
		size_t size);

/** Parse the changed style elements now. */
void html_css_refresh_styles(struct html_content *c);

/** Free the style sheets that no selection context uses any more. */
void html_css_free_old_sheets(struct html_content *c);

#endif
