/*
 * Copyright 2006 Richard Wilson <info@tinct.net>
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
 * Frame and frameset creation and manipulation (interface).
 */

#ifndef NETSURF_DESKTOP_FRAMES_H_
#define NETSURF_DESKTOP_FRAMES_H_

#include <stdbool.h>

struct scrollbar_msg_data;
struct content_html_iframe;
struct content_html_frames;

/**
 * Get the width that the scroll bar of the main window takes.
 *
 * \param bw  The browser window, may be NULL
 * \return Width in pixels, 0 for a frame
 */
int browser_window_bar_size(struct browser_window *bw);

/**
 * Get the size of an inline frame, with its scrollbars.
 *
 * \param bw      The window
 * \param width   Updated to the width
 * \param height  Updated to the height
 * \return false if the window is not an inline frame
 */
bool browser_window_frame_size(struct browser_window *bw, int *width,
		int *height);

/**
 * Give an inline frame the size of its box, before the page is shown.
 *
 * \param bw   The window of the frame
 * \param box  Its box in the page around it
 * \return true if the size changed
 */
bool browser_window_fit_frame(struct browser_window *bw, struct box *box);

/**
 * Tell the window of an inline frame that its box goes away.
 *
 * \param window  The window of the frame
 */
void browser_window_forget_box(struct browser_window *window);

/**
 * Get the window of a frame element of a page that may still load.
 *
 * A frame that has no window yet gets one with a blank page.
 *
 * \param bw    The window of the page
 * \param node  The frame element
 * \param make  Make a window if there is none
 * \return the window, or NULL
 */
struct browser_window *browser_window_early_frame(struct browser_window *bw,
		struct dom_node *node, bool make);

/**
 * Create and open iframes for a browser window.
 *
 * \param bw The browser window to create iframes for.
 * \return NSERROR_OK or error code on faliure.
 */
nserror browser_window_create_iframes(struct browser_window *bw);

/**
 * Recalculate iframe positions following a resize.
 *
 * \param bw The browser window to reposition iframes for
 */
void browser_window_recalculate_iframes(struct browser_window *bw);

/**
 * Invalidate an iframe causing a redraw.
 *
 * \param bw The browser window to invalidate
 */
nserror browser_window_invalidate_iframe(struct browser_window *bw);

/**
 * Destroy iframes opened in browser_window_create_iframes()
 *
 * \param bw The browser window to destroy iframes for.
 * \return NSERROR_OK
 */
nserror browser_window_destroy_iframes(struct browser_window *bw);

/**
 * Create and open a frameset for a browser window.
 *
 * \param[in,out] bw The browser window to create the frameset for
 * \return NSERROR_OK or error code on faliure
 */
nserror browser_window_create_frameset(struct browser_window *bw);

void browser_window_recalculate_frameset(struct browser_window *bw);
bool browser_window_frame_resize_start(struct browser_window *bw,
		browser_mouse_state mouse, int x, int y,
		browser_pointer_shape *pointer);
void browser_window_resize_frame(struct browser_window *bw, int x, int y);

void browser_window_scroll_callback(void *client_data,
		struct scrollbar_msg_data *scrollbar_data);


/**
 * Create, remove, and update browser window scrollbars
 *
 * \param  bw    The browser window
 */
void browser_window_handle_scrollbars(struct browser_window *bw);

/** Whether an inline frame of the window still loads its document. */
bool browser_window_frames_loading(struct browser_window *bw);

/** Tell the parent of an inline frame that the document has loaded. */
void browser_window_loaded(struct browser_window *bw);

#endif
