/*
 * This file is part of NetSurf, http://www.netsurf-browser.org/
 *
 * NetSurf is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; version 2 of the License.
 */

/**
 * \file
 * Update of the layout after a change of the document.
 */

#ifndef NETSURF_HTML_REBUILD_H
#define NETSURF_HTML_REBUILD_H

#include <stdbool.h>

struct html_content;
struct dom_node;
struct nsurl;

/** Note a change of the document. The layout is updated a little later. */
void html_dirty(struct html_content *c);

/** Note that the user did something and waits for the answer. Updates come
 * sooner for some time. */
void html_hurry(struct html_content *c);

/** Whether a slow update is planned and nobody waits for it. */
bool html_update_waits(const struct html_content *c);

/** Note that an object arrived. The page is laid out a little later. */
void html_relayout(struct html_content *c);

/** Note that boxes of a page may have another place, or none. */
void html_moved(void);

/** Get a number that changes each time html_moved() is called. */
unsigned int html_move_count(void);

/** Update the layout now if the document changed. */
void html_flush(struct html_content *c);

/** Free the layout that was made for scripts before the page was complete. */
void html_drop_early_layout(struct html_content *c);

/** Scroll the boxes of a new layout to where the old boxes were. */
void html_restore_scroll(struct html_content *c);

/** Forget a planned update. The content is about to be destroyed. */
void html_rebuild_cancel(struct html_content *c);

/**
 * Make the style rules usable at any time.
 *
 * \return true if the page is not complete, then the caller must destroy
 *         select_ctx after use and set it to NULL
 */
bool html_prepare_styles(struct html_content *c);

/** Find the inline frames and the order of the style sheets of a document. */
void html_scan_document(struct html_content *c);

/** Mark the content as done and fire the load event when it is due. */
void html_set_done(struct html_content *c);

/** Fire the load event if the document, its pictures and frames are there. */
void html_check_load(struct html_content *c);

/** A child frame that belongs to the element has loaded its document. */
void html_frame_loaded(struct hlcache_handle *h, struct dom_node *element);

/** The handler of the document has seen its load event. */
bool html_is_loaded(struct hlcache_handle *h);

/**
 * Go to a page that scripts of a document added to the history.
 *
 * \param h      content of a window
 * \param count  1 for back, -1 for forward
 * \param go     false to ask only if there is one
 * \return whether there is one
 */
bool html_visit(struct hlcache_handle *h, int count, bool go);

/** Get the address that a script gave to a document, or NULL. */
struct nsurl *html_script_url(struct hlcache_handle *h);

/** Tell scripts from the main loop that the window has another size. */
void html_plan_resize_event(struct html_content *c);

/** Whether an address is the page written in the srcdoc attribute of a frame. */
bool html_is_written_page(struct html_content *c, struct dom_node *iframe,
		struct nsurl *url);

#endif
