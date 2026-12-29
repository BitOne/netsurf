/*
 * Copyright 2026 The NetSurf Browser Project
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
 * Player for video and audio elements.
 *
 * Scripts of the browser give it the bytes and control it. A thread decodes.
 * All times are in microseconds.
 */

#ifndef NETSURF_HTML_MEDIA_H
#define NETSURF_HTML_MEDIA_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

struct bitmap;
struct box;
struct rect;
struct dom_node;
struct html_content;

/** Number of sources that an element can have at once */
#define MEDIA_SOURCES 4

/** What a player does now */
struct media_state {
	int64_t time;		/**< place in the media */
	bool ended;		/**< all was played */
	bool waiting;		/**< it plays but has no data */
	bool ready;		/**< the picture for this time is there */
	int w, h;		/**< size of the pictures, or 0 */
	unsigned int shown, dropped;	/**< number of pictures */
};

/** What a source has */
struct media_source {
	int w, h;		/**< size of the pictures, or 0 for no video */
	int rate, channels;	/**< of the sound, or 0 for no sound */
	int64_t length;		/**< length that the file tells, or -1 */
	size_t size;		/**< bytes of the samples that are kept */
};

/** Give a source of an element more bytes of its file.
 *
 * \param shift  added to all times
 * \return false if they cannot be played or without memory
 */
bool html_media_add(struct dom_node *n, unsigned int source, const uint8_t *p,
		size_t size, int64_t shift);

/** Forget bytes of a source that are not complete. */
void html_media_restart(struct dom_node *n, unsigned int source);

/** Get what a source has. False if it got no start of a file so far. */
bool html_media_source(struct dom_node *n, unsigned int source,
		struct media_source *out);

/** Remove samples of a source between two times. */
void html_media_remove(struct dom_node *n, unsigned int source, int64_t from,
		int64_t to);

/** Remove a source with all it has. */
void html_media_drop(struct dom_node *n, unsigned int source);

/** Get the times that a source has samples for, as pairs of start and end.
 * Returns the number of pairs. */
int html_media_ranges(struct dom_node *n, unsigned int source, int64_t *out,
		int count);

/** Play or stop. The volume is from 0 to 1. */
void html_media_play(struct dom_node *n, bool play, double rate, double volume);

/** Go to a time. */
void html_media_seek(struct dom_node *n, int64_t time);

/** Tell if more samples can come after the last one. */
void html_media_finish(struct dom_node *n, bool finished);

/** Get what the player does. */
void html_media_state(struct dom_node *n, struct media_state *out);

/** Get the picture to show, or NULL. */
struct bitmap *html_media_bitmap(struct dom_node *n);

/** Tell where the picture is on the screen. */
void html_media_place(struct dom_node *n, const struct rect *r);

/**
 * Find the box of a video whose picture hid all of an area when it was painted
 * the last time, or NULL.
 */
struct box *html_media_cover(const struct rect *area);

/** Note that a video does not hide what is below as long as it stays there. */
void html_media_show_below(struct dom_node *n);

/** Stop all players of a page that is closed. */
void html_media_close(struct html_content *c);

#endif
