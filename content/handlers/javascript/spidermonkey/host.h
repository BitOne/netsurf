/*
 * This file is part of NetSurf, http://www.netsurf-browser.org/
 *
 * NetSurf is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; version 2 of the License.
 */

/**
 * \file
 * Services of the browser for the script engine.
 *
 * Nodes are opaque here. Functions that return a new or detached node give
 * a reference to the caller, all others do not.
 */

#ifndef NETSURF_JAVASCRIPT_HOST_H
#define NETSURF_JAVASCRIPT_HOST_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

struct host_node;
struct html_content;
struct browser_window;
struct jsthread;
struct html_animation_event;

/** A text with the object that owns it. */
struct host_text {
	const char *data;
	size_t length;
	void *owner;
	bool heap;
};

/** Release a text. */
void host_text_free(struct host_text *text);

/* Tree */
struct host_node *host_parent(struct host_node *n);
/** Get the shadow root of an element, or NULL. */
struct host_node *host_shadow(struct host_node *n);

/** Get the element of a shadow root, or NULL. */
struct host_node *host_shadow_host(struct host_node *n);

/** Get the slot that shows a node, or NULL. */
struct host_node *host_slot(struct host_node *n);

/** Make a fragment the shadow root of an element. */
void host_set_shadow(struct host_node *n, struct host_node *root,
		unsigned int kind);

/** Give a node its slot in a shadow root with manual slots. */
void host_assign_slot(struct host_node *n, struct host_node *slot);

struct host_node *host_first(struct host_node *n);
struct host_node *host_last(struct host_node *n);
struct host_node *host_previous(struct host_node *n);
struct host_node *host_next(struct host_node *n);
struct host_node *host_document(struct host_node *n);
int host_type(struct host_node *n);
void host_ref(struct host_node *n);
void host_unref(struct host_node *n);
void *host_object(struct host_node *n);
void host_set_object(struct host_node *n, void *object);

/** Get the name, prefix or namespace of a node, false if there is none. */
bool host_name(struct host_node *n, char part, struct host_text *out);
/** Tell if an element has a name. The case has no meaning in HTML. */
bool host_has_name(struct host_node *n, const char *name, size_t length);

/** Get the value of a text, comment, attribute or instruction. */
bool host_value(struct host_node *n, struct host_text *out);
int host_set_value(struct host_node *n, const char *s, size_t length);
bool host_text_content(struct host_node *n, struct host_text *out);
int host_set_text_content(struct host_node *n, const char *s, size_t length);

/** Insert a node before another or at the end. Returns a DOM error code. */
int host_insert(struct host_node *parent, struct host_node *child,
		struct host_node *before);
int host_remove(struct host_node *parent, struct host_node *child);
struct host_node *host_clone(struct host_node *n, bool deep);
void host_adopt(struct host_node *doc, struct host_node *n);

/* Attributes */

/** Get the key of a name, which stays valid, or NULL without memory. */
const void *host_key(const char *name, size_t length);

/** Get the value of the attribute with a key. The text belongs to the
 * attribute. Returns NULL when there is none. */
const char *host_attribute_key(struct host_node *n, const void *key,
		size_t *value_length);

/** Tell if an element has the class with a key. */
bool host_has_class(struct host_node *n, const void *key);
bool host_attribute(struct host_node *n, const char *name, size_t length,
		struct host_text *out);
int host_set_attribute(struct host_node *n, const char *ns, size_t ns_length,
		const char *name, size_t length, const char *value,
		size_t value_length);
int host_remove_attribute(struct host_node *n, const char *ns,
		size_t ns_length, const char *name, size_t length);
/** Get an attribute node by its place, the caller owns a reference. */
struct host_node *host_attribute_node(struct host_node *n, unsigned int i);

/* Creation */
int host_create(struct host_node *doc, char kind, const char *ns,
		size_t ns_length, const char *name, size_t length,
		struct host_node **out);
struct host_node *host_new_document(void);
struct host_node *host_new_doctype(const char *name, const char *public_id,
		const char *system_id);
struct host_node *host_parse_document(const char *s, size_t length, bool xml);
/**
 * Parse the markup that a script puts in an element.
 *
 * \param doc        Document for the new nodes
 * \param s          Markup
 * \param length     Length of the markup
 * \param context    Element that the markup is for, or another node
 * \param container  Updated to the node that has the result as its children
 * \return A fragment that the caller owns, or NULL if there is no memory
 */
struct host_node *host_parse_fragment(struct host_node *doc, const char *s,
		size_t length, struct host_node *context,
		struct host_node **container);
bool host_doctype_ids(struct host_node *n, struct host_text *public_id,
		struct host_text *system_id);

/* Elements */

/** Whether some element ever had a name, or a value of the attribute "name".
 * May be true for one that was not used. */
bool host_name_used(bool attribute, const char *name, size_t length);

struct host_node *host_by_id(struct host_node *doc, const char *id,
		size_t length);
bool host_form_get(struct host_node *n, char what, struct host_text *out);
bool host_form_set(struct host_node *n, char what, const char *s,
		size_t length);

/* Page */
bool host_quirks(struct host_node *doc);
/**
 * Get the state of a font by its address, after a layout.
 *
 * \return 0 if no text needs it, 1 if it is on its way, 2 if it is there and
 *         3 if it did not load
 */
int host_font_state(struct html_content *c, const char *url);

/** Tell if fonts of the page are on their way, after a layout. */
bool host_fonts_loading(struct html_content *c);
bool host_write(struct html_content *c, const char *s, size_t length);
/** Note if module scripts still load. The load event waits for them. */
void host_modules_loading(struct html_content *c, bool loading);

/** Get the type of a document. */
const char *host_content_type(struct html_content *c);

/** Tell if the page came with template elements. */
bool host_has_templates(struct html_content *c);

/** Tell if the parser runs a script of the page, so that writing goes there. */
bool host_parsing(struct html_content *c);
struct html_content *host_content(struct host_node *n);
struct host_node *host_content_document(struct html_content *c);
void host_flush(struct host_node *n);
/**
 * Rectangle of the border box, border and padding widths, size of the content,
 * scroll offsets, the part of the place that comes from a transform, and the margins.
 */
bool host_rect(struct host_node *n, int out[24]);
/**
 * Get a number that stays the same while nothing on a page moves. It is -1 if
 * an update is planned and the last one was seen already.
 */
double host_moves(struct html_content *c);
/** Tell if a page is an app that comes with the browser. */
bool host_is_app(struct html_content *c);
/** Keep the boxes as they are while observers look at them, or stop that.
 * Returns true if the boxes are not up to date. */
bool host_observe(struct html_content *c, bool on);
/** Tell if a node is in a document, also below a shadow root. */
bool host_is_connected(struct host_node *n);
/** Tell if an element is, or could become, a custom element. With a name only
 * this kind of element counts. */
bool host_may_be_custom(struct host_node *n, const char *name, size_t length);

/**
 * Tell if content-visibility on an element above a node hides the node.
 */
bool host_is_skipped(struct host_node *n);
/** Rectangle around the border box after the transforms. */
bool host_bounds(struct host_node *n, double out[4]);

/**
 * Get the rectangles of the lines or columns that a box is in.
 *
 * \param n     the node
 * \param out   updated to place and size of the rectangles
 * \param size  number of rectangles that there is room for
 * \return number of rectangles
 */
int host_parts(struct host_node *n, double (*out)[4], int size);
/**
 * Get the usual form of a value of a grid or transform property.
 *
 * Returns 1 if it is valid, 0 if not, -1 for other properties.
 */
int host_check_value(const char *name, const char *value,
		struct host_text *out);
void host_dirty(struct html_content *c);
void host_scroll_to(struct host_node *n, struct html_content *c,
		struct browser_window *bw, int x, int y);

/**
 * Find the elements at a point of the window, the top one first.
 *
 * \param most  size of out
 * \return number of elements
 */
int host_hits(struct html_content *c, int x, int y, struct host_node **out,
		int most);

/**
 * Get what an IntersectionObserver needs to know about an element.
 *
 * \param n     the element
 * \param root  element that is the view, or NULL for the window
 * \param out   updated to the sides of the element, of the area that the
 *              boxes between it and the view leave, and of the root
 * \return 0 without a box, 1 if the root does not hold it, 2 if it does
 */
int host_seen(struct host_node *n, struct host_node *root,
		const double margin[8], double out[12]);
#define HOST_ANIMATION_NUMBERS 11

/** What scripts get to know about an animation */
struct host_animation {
	int id;
	int kind;
	const char *name;
	struct host_node *node;
	int pseudo;
	double progress;
	double iteration;
	const char *easing;
	const double *numbers;
	bool waiting; /**< starts with the first layout */
	int order; /**< place among those of an element */
};

/** Get the time of the animations of a document. */
double host_animation_now(struct host_node *doc);

/** Start an animation. Returns its number or 0. */
int host_animation_new(struct host_node *doc, struct host_node *n, int pseudo,
		const char *frames, const double *numbers, const char *easing);

/** Get an animation. */
bool host_animation_get(struct host_node *doc, int id,
		struct host_animation *out);

/** Change an animation. The easing and the keyframes may be NULL. If it was
 * played or paused, the styles do not do that any more. */
bool host_animation_set(struct host_node *doc, int id, const double *numbers,
		const char *easing, const char *frames, bool played);

/** End an animation. */
void host_animation_cancel(struct host_node *doc, int id);

/** Get the keyframes of an animation as text. */
bool host_animation_frames(struct host_node *doc, int id,
		struct host_text *out);

/** Call a function with every animation of a document. */
void host_animation_each(struct host_node *doc, void (*cb)(void *pw,
		const struct host_animation *a), void *pw);

/** Get the usual form of a timing function. */
bool host_easing(const char *text, size_t length, struct host_text *out);

/** Get one event of a list from html/animation.h. */
void host_animation_event(const struct html_animation_event *list, int i,
		const char **type, struct host_node **n, int *pseudo,
		const char **name, double *time, int *id);

bool host_style(struct host_node *n, const char *pseudo,
		struct host_text *out);

/**
 * Get a computed value that is one word.
 *
 * \param n     the element
 * \param name  name of the property
 * \param word  updated to the value
 * \param size  room for it
 * \return false if it is not known
 */
bool host_style_word(struct host_node *n, const char *name, char *word,
		size_t size);

/** Get where a part of a text is in the window, see html_text_rects(). */
int host_text_rects(struct host_node *n, unsigned int from, unsigned int to,
		int (*out)[4], int size);

/** Find the text at a place of the window, see html_text_at(). */
struct host_node *host_text_at(struct host_node *root, int x, int y,
		unsigned int *at);

/** Show the caret at a place of a text, or nowhere for NULL. */
void host_caret(struct html_content *c, struct host_node *n, unsigned int at);

/**
 * Read or write the clipboard.
 *
 * \param text    new text, or NULL to read it
 * \param length  length of the text, updated when it is read
 * \return the text that was read, for free(), or NULL
 */
char *host_clipboard(const char *text, size_t *length);

/** Get the element that the offsets of another one count from, or NULL. */
struct host_node *host_offset_parent(struct host_node *n,
		struct host_node *body);

/** Font of a text that a script draws */
struct host_font {
	const char *families;	/**< names, each ends with a new line */
	double size;		/**< in pixels */
	int weight;
	int slant;		/**< 0 for none, 1 for italic, 2 for oblique */
	double letter_spacing, word_spacing; /**< in pixels */
	bool rtl;		/**< the text goes from right to left */
};

/** Give a picture that a script has made a name. */
void host_name_blob(struct host_node *n, const char *name, size_t length,
		const char *address, size_t address_length);

/** Get the outline of a text as a path. Free the result. */
float *host_outline(struct host_node *n, const struct host_font *font,
		const char *s, size_t length, unsigned int *count);

/** Measure a text: width, ascent, descent, height of the x and capitals. */
void host_measure(struct host_node *n, const struct host_font *font,
		const char *s, size_t length, double out[5]);

/** Read a colour, with red in the lowest byte. Returns 0 if it is wrong, and 2
 * if it depends on the colour of the text. */
int host_colour(const char *text, uint32_t *out);

/** Test if a text can be the value of a custom property. */
bool host_valid_value(const char *value, size_t length);

/** Test a media query: 0 if it does not fit, 1 if it does, 2 if it is not
 * valid. */
int host_media(struct html_content *c, const char *query, size_t length);

/**
 * Check the types of a custom property and its initial value.
 *
 * \param syntax        The types
 * \param length        Length of the types
 * \param value         The initial value, or NULL
 * \param value_length  Length of the value
 * \return 0 if both are right, 1 for wrong types, 2 for a wrong value
 */
int host_check_type(const char *syntax, size_t length, const char *value,
		size_t value_length);

/** Evaluate a condition of the supports rule of style sheets. */
bool host_supports(const char *condition, size_t length);

/** Get the value of a custom property. Returns false if it has none. */
bool host_custom_property(struct host_node *n, const char *pseudo,
		const char *name, size_t length, struct host_text *out);
void host_set_sheet(struct host_node *n, const char *css, size_t length);

/** Get the number of the last load of an element's style sheet, or 0. */
unsigned int host_sheet_serial(struct host_node *n);

/** Note that a script enabled a link to a style sheet. */
void host_enable_link(struct host_node *n);

/** Get the source of a style sheet or of a sheet that it imports, or NULL. */
const char *host_sheet_text(struct host_node *n, const unsigned int *path,
		unsigned int depth, size_t *size, const char **url);

/** Give a sheet of a script to a document or a shadow root. The number 0 ends
 * the list at the place. False if the text is needed. */
bool host_adopt_sheet(struct host_node *root, unsigned int index,
		unsigned int id, const char *css, size_t length);
void host_focus(struct host_node *n);
/** Note the element with the focus for :focus, or NULL. */
void host_note_focus(struct html_content *c, struct host_node *n);
/** Get the number of a pseudo class by its name, or -1. */
int host_state_find(const char *name, size_t length);
/** Tell if an element is in the state of a pseudo class. */
bool host_has_state(struct host_node *n, int state, const char *value,
		size_t length);
/** Set a state that only scripts can change, a number of html/states.h. */
void host_set_state(struct host_node *n, unsigned int state, bool on);
/** Tell if the language of an element is in a list with commas. */
bool host_has_language(struct host_node *n, const char *ranges, size_t length);
bool host_is_disabled(struct host_node *n);
bool host_can_be_disabled(struct host_node *n);
/** Tell if HTML compares the values of an attribute without case. */
bool host_attribute_is_caseless(struct host_node *n, const char *name,
		size_t length);
bool host_is_hover(struct host_node *n);
bool host_is_focus(struct host_node *n);
/** Get the width and the height that a page can be scrolled over. */
void host_page_size(struct html_content *c, int size[2]);

/** Set how many pages a script added before and after the present one. */
void host_set_visits(struct browser_window *bw, struct html_content *c,
		int back, int forward);

/** Get the element of the script that runs, or NULL. */
struct host_node *host_running_script(struct html_content *c);
void host_no_script(struct host_node *n);

/** Tell if a window is a frame in a page. */
bool host_is_frame(struct browser_window *bw);

/** Get the width of the scroll bar of a window in pixels of the page. */
int host_bar_size(struct browser_window *bw);

/* Window */
void host_window_size(struct html_content *c, struct browser_window *bw,
		int *w, int *h, int *sx, int *sy);
bool host_url(struct html_content *c, struct browser_window *bw,
		struct host_text *out);
bool host_join(struct html_content *c, const char *base, const char *url,
		struct host_text *out);
void host_navigate(struct browser_window *bw, struct html_content *c,
		const char *url, const char *post);
void host_reload(struct browser_window *bw);
void host_history(struct browser_window *bw, int delta);
void host_set_url(struct browser_window *bw, struct html_content *c,
		const char *url);
/** Forget page changes that wait for a window that goes away. */
void host_forget_window(struct browser_window *bw);
struct jsthread *host_parent_thread(struct browser_window *bw);
/** Get the thread of a frame by its place in the window, or NULL. */
struct jsthread *host_child_thread(struct browser_window *bw, int place);
/** Count the frames of a window. */
int host_child_count(struct browser_window *bw);
/**
 * Write the origin of a page. A blank page or one written in an attribute has
 * the origin of the page around it. The result is "null" for a page that has
 * nothing in common with others.
 */
void host_origin(struct browser_window *bw, struct html_content *c,
		char *out, size_t space);
struct host_node *host_frame_element(struct browser_window *bw);
struct jsthread *host_frame_thread(struct host_node *iframe,
		struct host_node **doc);
bool host_cookies(struct html_content *c, struct host_text *out);
/** Tell if the user wants the versions of sites for phones. */
bool host_is_mobile(void);
/** Tell if a page may send the user to its version for phones. It may not when
 * it did so a moment ago, since that version has sent the user back then. */
bool host_try_mobile(const char *url);
void host_set_cookie(struct html_content *c, const char *s);

/* Time and network */
void host_schedule(int ms, void (*fn)(void *), void *pw);
void host_log(const char *s);
/** Get the folder for files that may be lost, or NULL if there is none. */
const char *host_cache_folder(void);

/** Receives the answer to a request, with status 0 for a failure. */
typedef void (*host_answer)(void *pw, int status, const char *url,
		const char *headers, const char *body, size_t length);
void *host_request(struct html_content *c, const char *method,
		const char *url, const char *headers, const char *body,
		size_t length, host_answer answer, void *pw);
void host_abort(void *request);
/** Wait for a request. The answer comes before this returns. */
void host_wait(void *request);

/* Events from the page */
/** Handle an event of the page in the engine, true if it was cancelled. */
bool engine_event(struct jsthread *thread, const char *type,
		struct host_node *target, bool bubbles, bool cancelable,
		const char *key, const int *mouse);

#ifdef __cplusplus
}
#endif

#endif
