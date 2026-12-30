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
 * CSS animations, CSS transitions and animations of scripts.
 *
 * The values of the moment are declarations that come after those of the style
 * attribute when the style of an element is selected. A page without
 * animations has no data and no timer for them.
 */

#ifndef NETSURF_HTML_ANIMATION_H
#define NETSURF_HTML_ANIMATION_H

#include <stdbool.h>
#include <stddef.h>
#include <libcss/libcss.h>

struct dom_node;
struct html_animations;
struct html_content;

/** What made an animation */
enum html_animation_kind {
	HTML_ANIMATION_TRANSITION,
	HTML_ANIMATION_CSS,
	HTML_ANIMATION_SCRIPT
};

/** Numbers that describe an animation, with all times in milliseconds. A time
 * that is not set is not a number. */
enum html_animation_number {
	HTML_ANIMATION_START, /**< start time on the clock of html_animation_now() */
	HTML_ANIMATION_HOLD, /**< current time if it does not move */
	HTML_ANIMATION_RATE,
	HTML_ANIMATION_DELAY,
	HTML_ANIMATION_END_DELAY,
	HTML_ANIMATION_DURATION,
	HTML_ANIMATION_ITERATIONS,
	HTML_ANIMATION_ITERATION_START,
	HTML_ANIMATION_DIRECTION, /**< bit 0: reverse, bit 1: alternate */
	HTML_ANIMATION_FILL, /**< bit 0: forwards, bit 1: backwards */
	HTML_ANIMATION_GROWS, /**< 1 if each iteration starts at the end of the
			one before */
	HTML_ANIMATION_NUMBERS
};

/** Something that scripts are told about */
struct html_animation_event {
	/** type of a DOM event, or "finish" or "gone" for the object */
	const char *type;
	struct dom_node *node; /**< the element */
	int pseudo; /**< 0 for the element, 1 for ::before, 2 for ::after */
	char *name; /**< name of the animation or property */
	double time; /**< elapsed time in seconds, current time for finish */
	int id; /**< number of the animation */
	bool told; /**< whether scripts have an object for it */
};

/** What scripts get to know about an animation */
struct html_animation_info {
	int id;
	enum html_animation_kind kind;
	const char *name;
	struct dom_node *node;
	int pseudo;
	const double *numbers;
	const char *easing;
	double progress; /**< not a number if it has no effect */
	double iteration; /**< not a number if it has no effect */
	bool waiting; /**< starts with the first layout */
	int order; /**< place among those of the same element and kind */
};

/**
 * Apply the animations of an element to its styles.
 *
 * \param c       the page
 * \param n       the element
 * \param parent  style of the parent, or NULL for the root
 * \param root    style of the root, or NULL
 * \param attr    text of the style attribute, or NULL
 * \param length  length of the text
 * \param styles  styles without animations. They are given to this function.
 * \return the styles to use, or NULL if there is no memory
 */
css_select_results *html_animate(struct html_content *c, struct dom_node *n,
		const css_computed_style *parent,
		const css_computed_style *root, const char *attr,
		size_t length, css_select_results *styles);

/** Bring the animated values up to date before a script or a layout reads
 * them. */
void html_animations_sync(struct html_content *c);

/** Forget the animations of elements that are gone, before an update. */
void html_animations_check(struct html_content *c);

/** Set the timer for what happens next, after an update. */
void html_animations_plan(struct html_content *c);

/** Stop all animations of a page that goes away. */
void html_animations_destroy(struct html_content *c);

/** Get the time in milliseconds. It does not change while a script runs. */
double html_animation_now(struct html_content *c);

/**
 * Start an animation for a script.
 *
 * \param c        the page
 * \param node     the element
 * \param pseudo   0 for the element, 1 for ::before, 2 for ::after
 * \param frames   keyframes: places, a colon and declarations in braces
 * \param numbers  its numbers
 * \param easing   timing function in its usual form
 * \return the number of the animation, or 0
 */
int html_animation_new(struct html_content *c, struct dom_node *node,
		int pseudo, const char *frames, const double *numbers,
		const char *easing);

/** Get an animation. Returns false if it is gone. */
bool html_animation_get(struct html_content *c, int id,
		struct html_animation_info *info);

/**
 * Change the numbers, and the easing and the keyframes if not NULL. If it was
 * played or paused by a script, the styles do not do that any more.
 */
bool html_animation_set(struct html_content *c, int id, const double *numbers,
		const char *easing, const char *frames,
		bool played);

/** End an animation without a trace. */
void html_animation_cancel(struct html_content *c, int id);

/** Write the keyframes of an animation. Returns NULL or a text to free. */
char *html_animation_frames(struct html_content *c, int id);

/** Call a function with every animation that has an effect or will have one.
 * Scripts get an object for each. */
void html_animation_each(struct html_content *c, void (*cb)(void *pw,
		const struct html_animation_info *info), void *pw);

#endif
