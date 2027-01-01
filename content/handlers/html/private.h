/*
 * Copyright 2004 James Bursa <bursa@users.sourceforge.net>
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
 * Private data for text/html content.
 */

#ifndef NETSURF_HTML_PRIVATE_H
#define NETSURF_HTML_PRIVATE_H

#include <dom/bindings/hubbub/parser.h>

#include "netsurf/types.h"
#include "content/content_protected.h"
#include "content/handlers/css/utils.h"


struct gui_layout_table;
struct scrollbar_msg_data;
struct content_redraw_data;
struct selection;

typedef enum {
	HTML_DRAG_NONE,			/** No drag */
	HTML_DRAG_SELECTION,		/** Own; Text selection */
	HTML_DRAG_SCROLLBAR,		/** Not own; drag in scrollbar widget */
	HTML_DRAG_TEXTAREA_SELECTION,	/** Not own; drag in textarea widget */
	HTML_DRAG_TEXTAREA_SCROLLBAR,	/** Not own; drag in textarea widget */
	HTML_DRAG_CONTENT_SELECTION,	/** Not own; drag in child content */
	HTML_DRAG_CONTENT_SCROLL	/** Not own; drag in child content */
} html_drag_type;

/**
 * For drags we don't own
 */
union html_drag_owner {
	bool no_owner;
	struct box *content;
	struct scrollbar *scrollbar;
	struct box *textarea;
};

typedef enum {
	HTML_SELECTION_NONE,		/** No selection */
	HTML_SELECTION_TEXTAREA,	/** Selection in one of our textareas */
	HTML_SELECTION_SELF,		/** Selection in this html content */
	HTML_SELECTION_CONTENT		/** Selection in child content */
} html_selection_type;

/**
 * For getting at selections in this content or things in this content
 */
union html_selection_owner {
	bool none;
	struct box *textarea;
	struct box *content;
};

typedef enum {
	HTML_FOCUS_SELF,		/**< Focus is our own */
	HTML_FOCUS_CONTENT,		/**< Focus belongs to child content */
	HTML_FOCUS_TEXTAREA		/**< Focus belongs to textarea */
} html_focus_type;

/**
 * For directing input
 */
union html_focus_owner {
	bool self;
	struct box *textarea;
	struct box *content;
};

/** Type given to SVG files that are shown as documents */
#define HTML_SVG_TYPE "application/x-svg-document"

/** A style sheet of a script, which many trees can use */
struct html_shared_sheet {
	struct html_shared_sheet *next;
	unsigned int id; /**< number that the script side gave to the text */
	unsigned int uses; /**< number of places that use it */
	css_stylesheet *sheet;
};

/** Style sheet that is in the selection context of a page */
struct html_used_sheet {
	css_stylesheet *sheet; /**< only to compare */
	css_origin origin;
	struct dom_string *media; /**< media it is for, or NULL for all */
	struct dom_node *root; /**< its shadow root, or NULL */
	struct dom_node *owner; /**< element around it, only to compare */
	unsigned int loaded; /**< serial of a sheet from a file, which can be
			      * gone already, 0 for all others */
};

/** Use of a style sheet of a script by a tree */
struct html_adopted {
	struct dom_node *root; /**< shadow root, or NULL for the document */
	unsigned int index; /**< place in the list of the tree */
	struct html_shared_sheet *shared;
};

/**
 * Data specific to CONTENT_HTML.
 */
typedef struct html_content {
	struct content base;

	dom_hubbub_parser *parser; /**< Parser object handle */
	bool parse_completed; /**< Whether the parse has been completed */
	bool xml; /**< Whether the document is parsed as XML */
	bool xml_parsed; /**< Whether the XML parser has run */
	bool conversion_begun; /**< Whether or not the conversion has begun */

	/** Breaks between the columns that are laid out, or NULL */
	struct column_breaks *breaks;

	/** Document tree */
	dom_document *document;
	/** Quirkyness of document */
	dom_document_quirks_mode quirks;

	/** Encoding of source, NULL if unknown. */
	char *encoding;
	/** Source of encoding information. */
	dom_hubbub_encoding_source encoding_source;

	/** Base URL (may be a copy of content->url). */
	struct nsurl *base_url;
	/** Base target */
	char *base_target;

	/** Content has been aborted in the LOADING state */
	bool aborted;

	/** Whether a meta refresh has been handled */
	bool refresh;

	/** Whether a layout (reflow) is in progress */
	bool reflowing;

	/** Whether an initial layout has been done */
	bool had_initial_layout;

	/** Whether scripts are enabled for this content */
	bool enable_scripting;

	/* Title element node */
	dom_node *title;

	/** A talloc context purely for the render box tree */
	int *bctx;
	/** A context pointer for the box conversion, NULL if no conversion
	 * is in progress.
	 */
	void *box_conversion_context;
	/** Box tree, or NULL. */
	struct box *layout;

	/** Font callback table */
	const struct gui_layout_table *font_func;

	/** Number of entries in scripts */
	unsigned int scripts_count;
	/** Scripts */
	struct html_script *scripts;
	/** javascript thread in use */
	struct jsthread *jsthread;

	/** Number of entries in stylesheet_content. */
	unsigned int stylesheet_count;
	/** Stylesheets. Each may be NULL. */
	struct html_stylesheet *stylesheets;
	/**< Style selection context */
	css_select_ctx *select_ctx;
	/**< Style selection media specification */
	css_media media;
	/** CSS length conversion context for document. */
	css_unit_ctx unit_len_ctx;

	/** Pictures of elements without a box */
	struct loose_image *loose_images;
	/** Pictures that wait until they are near to the window, or did */
	struct html_lazy_image *lazy_images;
	/** Number of these that wait */
	unsigned int lazy_waiting;
	/** What was scrolled, for the events of the scripts */
	struct html_scrolled *scrolled;
	/** Place of the window that the scripts know about */
	int scrolled_x, scrolled_y;
	/** Place of the caret of a text that scripts edit, or NULL */
	struct dom_node *caret_node;
	unsigned int caret_at;
	/** Names of pictures that scripts have made */
	struct image_blob *image_blobs;
	/** How many of them are not there yet */
	int loose_loading;
	/** The pictures of hidden elements were asked for */
	bool looked_for_images;
	/**< Universal selector */
	lwc_string *universal;

	/** Number of entries in object_list. */
	unsigned int num_objects;
	/** List of objects. */
	struct content_html_object *object_list;
	/** Forms, in reverse order to document. */
	struct form *forms;
	/** Hash table of imagemaps. */
	struct imagemap **imagemaps;

	/** Address set by a script without loading it */
	struct nsurl *script_url;
	/** Number of pages that scripts added before and after this one */
	int script_back, script_forward;
	/** Script that runs now */
	struct dom_node *running_script;
	/** Scripts added to the tree that did not run yet */
	struct html_inserted_script *inserted_scripts;
	/** Last change that touched all styles, see html/styles.c */
	uint32_t styles_changed;

	/** Number of the current build of the box tree, never 0 */
	unsigned int build;
	/** Time of the last build, for \ref dom_script_changed */
	uint32_t built_time;
	/** Svg elements that show elements outside of them, see html/xml.c */
	struct html_svg_user *svg_users;
	/** Other drawings that svg elements show parts of */
	struct html_svg_file *svg_files;
	/** Filters, masks and clip paths in use, see html/filter.c */
	struct html_reference *references;
	/** Scroll positions for the boxes of the next layout */
	struct kept_scroll *kept_scroll;
	/** Texts of the page depend on their place, see html/generated.c */
	bool has_generated;
	/** Boxes of the last build may be used again */
	bool keep_boxes;
	/** All boxes must be made again */
	bool drop_boxes;
	/** Some length depends on the size of letters in a font */
	bool font_units;
	/** Too many styles have such lengths to remember them */
	bool font_units_all;
	/** The style attribute of this node is being changed */
	struct dom_node *style_attribute;
	/** Number of the current layout */
	unsigned int layout_number;
	/** Changes when all remembered layouts are wrong */
	unsigned int layout_epoch;
	/** Size of the window in the last layout */
	int layout_width;
	int layout_height;
	/** Module scripts still load, so the page is not loaded yet */
	bool modules_loading;
	/** Last mouse position in the page, buttons and modifier keys */
	int mouse_x, mouse_y, mouse_button, mouse_keys;

	/** Fonts from the style sheets */
	struct html_font *fonts;
	/** What texts of the page asked for */
	struct html_font_want *font_wants;
	/** Number of style selection contexts that were made */
	unsigned int selections;

	/** Animations, NULL as long as there are none */
	struct html_animations *animations;

	/** Positioned boxes, the first is the page */
	struct html_layer *layers;
	int layer_count;
	/** A background or box does not move when the page scrolls */
	bool has_fixed;
	/** Whether a style has vertical text. */
	bool has_vertical;
	/** Whether a layout showed or hid a scroll bar of a box. */
	bool bars_changed;
	/** Boxes got other styles without a new build of the tree. */
	bool layers_stale;
	/** The places of texts for a selection are not made yet. */
	bool labels_stale;
	/** Whether a box with round corners cuts its content. */
	bool has_round_clip;
	/** Boxes share a space, see html/space.h. */
	bool has_space;
	/** Whether a box has a sticky position. */
	bool has_sticky;

	/** Replaced style sheets that the selection context still uses */
	css_stylesheet **old_sheets;
	/** Number of the script that waits for style sheets, or 0 */
	unsigned int waiting_script;
	/** Style sheets that a script made for the document */
	struct html_adopted *adopted_sheets;
	unsigned int adopted_sheet_count;
	/** The sheets of scripts, each one once */
	struct html_shared_sheet *shared_sheets;
	int old_sheet_count;
	/** The selection context was made before the page was complete */
	bool early_layout; /**< the layout is for scripts only */
	int early_x; /**< scroll place set by scripts while loading */
	int early_y; /**< the same from top to bottom */
	int seen_x; /**< scroll place when a script asked what moved */
	int seen_y; /**< the same from top to bottom */

	/** Objects of the previous box tree during an update */
	struct content_html_object *old_objects;
	/** Form controls that belong to no form */
	struct form *loose_controls;
	/** The document has image maps */
	bool has_maps;
	/** The document has frames inside the page */
	bool has_iframes;
	/** The document changed since the box tree was built */
	bool dirty;
	/** The size of an object changed since the last layout */
	bool laid_out; /**< a layout was made since containers were compared */
	bool relayout;
	/** The elements changed since the style sheets were looked for */
	bool scan_stale;
	/** The parser made a template element */
	bool has_templates;
	/** Number of style sheets when they were looked for */
	unsigned int scanned_sheets;
	/** The set of style sheets changed */
	bool sheets_dirty;
	/** Some sheet has other rules than before, or can have */
	bool sheets_replaced;
	/** Sheets in the selection context */
	struct html_used_sheet *used_sheets;
	unsigned int used_sheet_count;
	/** An update of the box tree is planned */
	bool rebuild_planned;
	/** An update of the box tree is running */
	bool rebuilding;
	/** The last update of the box tree worked */
	bool rebuild_ok;
	/** The load event was fired */
	bool loaded;
	/** Duration of the last update in milliseconds */
	int rebuild_ms;
	/** The planned update waits longer because scripts are busy */
	bool rebuild_rests;
	/** Observers look at the boxes, these stay as they are */
	bool observed;
	/** The update that observers have seen */
	unsigned int observed_build;

	/** Browser window containing this document, or NULL if not open. */
	struct browser_window *bw;

	/** Frameset information */
	struct content_html_frames *frameset;

	/** Inline frame information */
	struct content_html_iframe *iframe;

	/** Content of type CONTENT_HTML containing this, or NULL if not an
	 * object within a page. */
	struct html_content *page;

	/** Current drag type */
	html_drag_type drag_type;
	/** Widget capturing all mouse events */
	union html_drag_owner drag_owner;

	/** Current selection state */
	html_selection_type selection_type;
	/** Current selection owner */
	union html_selection_owner selection_owner;

	/** Current input focus target type */
	html_focus_type focus_type;
	/** Current input focus target */
	union html_focus_owner focus_owner;

	/** HTML content's own text selection object */
	struct selection *sel;

	/**
	 * Open core-handled form SELECT menu, or NULL if none
	 *  currently open.
	 */
	struct form_control *visible_select_menu;

} html_content;

/**
 * Render padding and margin box outlines in html_redraw().
 */
extern bool html_redraw_debug;


/* in html/html.c */

/**
 * redraw a box
 *
 * \param htmlc HTML content
 * \param box The box to redraw.
 */
void html__redraw_a_box(html_content *htmlc, struct box *box);


/**
 * Complete conversion of an HTML document
 *
 * \param htmlc Content to convert
 */
void html_finish_conversion(html_content *htmlc);


/** Free a list of descriptions of inline frames. */
void html_destroy_iframe(struct content_html_iframe *iframe);

/**
 * Test if an HTML content conversion can begin
 *
 * \param htmlc		html content to test
 * \return true iff the html content conversion can begin
 */
bool html_can_begin_conversion(html_content *htmlc);


/** Tell if a script element of any page runs now. */
bool html_runs_page_script(void);

/** Run the script that waits for style sheets, if they are all there. */
void html_script_sheets_changed(html_content *c);

/** Get the size of the window and the font sizes. */
void html_get_dimensions(html_content *htmlc);

/**
 * Begin conversion of an HTML document
 *
 * \param htmlc Content to convert
 */
bool html_begin_conversion(html_content *htmlc);


/**
 * execute some text as a script element
 */
bool html_exec(struct content *c, const char *src, size_t srclen);


/**
 * Attempt script execution for defer and async scripts
 *
 * execute scripts using algorithm found in:
 * http://www.whatwg.org/specs/web-apps/current-work/multipage/scripting-1.html#the-script-element
 *
 * \param htmlc html content.
 * \param allow_defer allow deferred execution, if not, only async scripts.
 * \return NSERROR_OK error code.
 */
nserror html_script_exec(html_content *htmlc, bool allow_defer);


/**
 * Free all script resources and references for a html content.
 *
 * \param htmlc html content.
 * \return NSERROR_OK or error code.
 */
nserror html_script_free(html_content *htmlc);


/**
 * Check if any of the scripts loaded were insecure
 */
bool html_saw_insecure_scripts(html_content *htmlc);


/**
 * Complete the HTML content state machine *iff* all scripts are finished
 */
nserror html_proceed_to_done(html_content *html);


/* in html/redraw.c */
bool html_redraw(struct content *c, struct content_redraw_data *data,
		const struct rect *clip, const struct redraw_context *ctx);


/* in html/redraw_border.c */
bool html_redraw_borders(struct box *box, int x_parent, int y_parent,
		int p_width, int p_height, const struct rect *clip, float scale,
		const struct redraw_context *ctx);


/**
 * Get the width of a border on the screen. A border that is there stays at
 * least one pixel wide.
 */
int html_scaled_border(const struct box *box, int side, float scale);

bool html_redraw_inline_borders(struct box *box, struct rect b,
		const struct rect *clip, float scale, bool first, bool last,
		const struct redraw_context *ctx);


/* in html/script.c */
dom_hubbub_error html_process_script(void *ctx, dom_node *node);

/**
 * Run a module script that a script of the page added.
 *
 * \return whether it is a module script
 */
bool html_run_module(struct html_content *c, dom_node *node);


/* in html/forms.c */
struct form *html_forms_get_forms(const char *docenc, dom_html_document *doc);
/**
 * Add a form of the document that a script made, if it is not known yet.
 *
 * \param content  content of the document
 * \param node     form element
 */
void html_forms_add(struct html_content *content, dom_node *node);
struct form_control *html_forms_get_control_for_node(struct html_content *content,
		dom_node *node);


/* in html/css_fetcher.c */
/**
 * Register the fetcher for the pseudo x-ns-css scheme.
 *
 * \return NSERROR_OK on successful registration or error code on failure.
 */
nserror html_css_fetcher_register(void);
nserror html_css_fetcher_add_item(dom_string *data, struct nsurl *base_url,
		uint32_t *key);


/* Events */
/**
 * Construct an event and fire it at the DOM
 *
 */
bool fire_generic_dom_event(dom_string *type, dom_node *target,
		    bool bubbles, bool cancelable);

/**
 * Construct a keyboard event and fire it at the DOM
 */
bool fire_dom_keyboard_event(dom_string *type, dom_node *target,
		bool bubbles, bool cancelable, uint32_t key);

/* Useful dom_string pointers */
struct dom_string;

extern struct dom_string *html_dom_string_map;
extern struct dom_string *html_dom_string_id;
extern struct dom_string *html_dom_string_name;
extern struct dom_string *html_dom_string_area;
extern struct dom_string *html_dom_string_a;
extern struct dom_string *html_dom_string_nohref;
extern struct dom_string *html_dom_string_href;
extern struct dom_string *html_dom_string_target;
extern struct dom_string *html_dom_string_shape;
extern struct dom_string *html_dom_string_default;
extern struct dom_string *html_dom_string_rect;
extern struct dom_string *html_dom_string_rectangle;
extern struct dom_string *html_dom_string_coords;
extern struct dom_string *html_dom_string_circle;
extern struct dom_string *html_dom_string_poly;
extern struct dom_string *html_dom_string_polygon;
extern struct dom_string *html_dom_string_text_javascript;
extern struct dom_string *html_dom_string_type;
extern struct dom_string *html_dom_string_src;

/** Note the style that the unit rem refers to, and keep it. */
void html_hold_root_style(html_content *c, const css_computed_style *style);

#endif
