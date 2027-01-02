/*
 * Copyright 2005 James Bursa <bursa@users.sourceforge.net>
 * Copyright 2003 Phil Mellor <monkeyson@users.sourceforge.net>
 * Copyright 2005 John M Bell <jmb202@ecs.soton.ac.uk>
 * Copyright 2006 Richard Wilson <info@tinct.net>
 * Copyright 2008 Michael Drake <tlsa@netsurf-browser.org>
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
 * Implementation of conversion from DOM tree to box tree.
 */

#include <string.h>
#include <dom/dom.h>
#include <dom/core/script.h>

#include "utils/errors.h"
#include "utils/nsoption.h"
#include "utils/corestrings.h"
#include "utils/talloc.h"
#include "utils/string.h"
#include "utils/ascii.h"
#include "utils/nsurl.h"
#include "utils/utf8.h"
#include "utils/utils.h"
#include "netsurf/misc.h"
#include "css/select.h"
#include "desktop/gui_internal.h"

#include "html/styles.h"
#include "html/animation.h"
#include "html/private.h"
#include "html/layout_turn.h"
#include "html/redraw_layers.h"
#include "html/object.h"
#include "html/box.h"
#include "html/box_manipulate.h"
#include "html/box_construct.h"
#include "html/generated.h"
#include "html/layout.h"
#include "html/fonts.h"
#include "html/box_special.h"
#include "html/box_normalise.h"
#include "html/form_internal.h"
#include "html/layout_text.h"
#include "html/text_transform.h"

/**
 * Context for box tree construction
 */
struct box_construct_ctx {
	html_content *content;		/**< Content we're constructing for */

	dom_node *n;			/**< Current node to process */

	struct box *root_box;		/**< Root box in the tree */

	box_construct_complete_cb cb;	/**< Callback to invoke on completion */

	int *bctx;			/**< talloc context */
};

/**
 * Transient properties for construction of current node
 */
struct box_construct_props {
	/** Style from which to inherit, or NULL if none */
	const css_computed_style *parent_style;
	/** Current link target, or NULL if none */
	struct nsurl *href;
	/** Current frame target, or NULL if none */
	const char *target;
	/** Current title attribute, or NULL if none */
	const char *title;
	/** Identity of the current block-level container */
	struct box *containing_block;
	/** Current container for inlines, or NULL if none
	 * \note If non-NULL, will be the last child of containing_block */
	struct box *inline_container;
	/** Whether the current node is the root of the DOM tree */
	bool node_is_root;
	/** Node that the text is in, or NULL */
	dom_node *text_node;
};

static const content_type image_types = CONTENT_IMAGE;

/* mapping from CSS display to box type
 * this table must be in sync with libcss' css_display enum */
static const box_type box_map[] = {
	BOX_BLOCK,           /* CSS_DISPLAY_INHERIT */
	BOX_INLINE,          /* CSS_DISPLAY_INLINE */
	BOX_BLOCK,           /* CSS_DISPLAY_BLOCK */
	BOX_BLOCK,           /* CSS_DISPLAY_LIST_ITEM */
	BOX_INLINE,          /* CSS_DISPLAY_RUN_IN */
	BOX_INLINE_BLOCK,    /* CSS_DISPLAY_INLINE_BLOCK */
	BOX_TABLE,           /* CSS_DISPLAY_TABLE */
	BOX_TABLE,           /* CSS_DISPLAY_INLINE_TABLE */
	BOX_TABLE_ROW_GROUP, /* CSS_DISPLAY_TABLE_ROW_GROUP */
	BOX_TABLE_ROW_GROUP, /* CSS_DISPLAY_TABLE_HEADER_GROUP */
	BOX_TABLE_ROW_GROUP, /* CSS_DISPLAY_TABLE_FOOTER_GROUP */
	BOX_TABLE_ROW,       /* CSS_DISPLAY_TABLE_ROW */
	BOX_NONE,            /* CSS_DISPLAY_TABLE_COLUMN_GROUP */
	BOX_NONE,            /* CSS_DISPLAY_TABLE_COLUMN */
	BOX_TABLE_CELL,      /* CSS_DISPLAY_TABLE_CELL */
	BOX_BLOCK,           /* CSS_DISPLAY_TABLE_CAPTION */
	BOX_NONE,            /* CSS_DISPLAY_NONE */
	BOX_FLEX,            /* CSS_DISPLAY_FLEX */
	BOX_INLINE_FLEX,     /* CSS_DISPLAY_INLINE_FLEX */
	BOX_FLEX,            /* CSS_DISPLAY_GRID */
	BOX_INLINE_FLEX,     /* CSS_DISPLAY_INLINE_GRID */
	BOX_NONE,            /* CSS_DISPLAY_CONTENTS */
	BOX_BLOCK,           /* CSS_DISPLAY_FLOW_ROOT */
	BOX_INLINE,          /* CSS_DISPLAY_RUBY */
	BOX_INLINE_BLOCK,    /* CSS_DISPLAY_RUBY_TEXT */
};


/**
 * determine if a box is the root node
 *
 * \param n node to check
 * \return true if node is root else false.
 */
static inline bool box_is_root(dom_node *n)
{
	dom_node *parent = dom_script_shown_parent(n);

	return parent == NULL || dom_script_type(parent) == DOM_DOCUMENT_NODE;
}

/**
 * Find the nearest element with display: contents around a node.
 *
 * \param n      The first element to look at
 * \param block  The containing block
 * \return its entry in the block, or NULL if an element with a box is nearer
 */
static struct box *find_contents(dom_node *n, const struct box *block)
{
	struct box *b;

	for (; n != NULL && box_for_node(n) == NULL; n = dom_script_shown_parent(n)) {
		for (b = block->contents; b != NULL; b = b->next) {
			if (b->node == n)
				return b;
		}
	}
	return NULL;
}

/**
 * Extract transient construction properties
 *
 * \param n      Current DOM node to convert
 * \param props  Property object to populate
 */
static void
box_extract_properties(dom_node *n, struct box_construct_props *props)
{
	dom_node *parent = dom_script_shown_parent(n);
	struct box *box;

	memset(props, 0, sizeof(*props));

	props->node_is_root = box_is_root(n);

	/* Find the nearest ancestor with a box */
	while (props->node_is_root == false && parent != NULL &&
			box_for_node(parent) == NULL)
		parent = dom_script_shown_parent(parent);
	box = props->node_is_root || parent == NULL ? NULL :
			box_for_node(parent);
	if (box != NULL) {
		props->parent_style = box->style;
		props->href = box->href;
		props->target = box->target;
		props->title = box->title;
	}

	/* Children of nodes that created an inline box will generate boxes
	 * which are attached as _siblings_ of the box generated for their
	 * parent node. So the containing block may be further out. */
	while (box != NULL && (box->type == BOX_INLINE ||
			box->type == BOX_BR || box->type == BOX_NONE)) {
		do {
			parent = dom_script_shown_parent(parent);
		} while (parent != NULL && box_for_node(parent) == NULL);
		box = parent == NULL ? NULL : box_for_node(parent);
	}
	props->containing_block = box;

	if (box != NULL && box->contents != NULL) {
		box = find_contents(dom_script_shown_parent(n), box);
		if (box != NULL) {
			props->parent_style = box->style;
			props->href = box->href;
			props->target = box->target;
			props->title = box->title;
		}
	}

	/* Compute current inline container, if any */
	if (props->containing_block != NULL &&
			props->containing_block->last != NULL &&
			props->containing_block->last->type ==
				BOX_INLINE_CONTAINER)
		props->inline_container = props->containing_block->last;
}


/* exported function documented in html/box_construct.h */
css_select_results *
box_get_style(html_content *c,
	      const css_computed_style *parent_style,
	      const css_computed_style *root_style,
	      dom_node *n)
{
	dom_string *s = NULL;
	css_stylesheet *inline_style = NULL;
	css_select_results *styles;
	nscss_select_ctx ctx;

	styles = html_known_styles(c, n, parent_style);
	if (styles != NULL)
		return styles;

	/* Firstly, construct inline stylesheet, if any */
	if (nsoption_bool(author_level_css)) {
		dom_exception err;
		err = dom_element_get_attribute(n, corestring_dom_style, &s);
		if (err != DOM_NO_ERR) {
			return NULL;
		}
	}

	if (s != NULL) {
		inline_style = nscss_create_inline_style(
				(const uint8_t *) dom_string_data(s),
				dom_string_byte_length(s),
				c->encoding,
				nsurl_access(c->base_url),
				c->quirks != DOM_DOCUMENT_QUIRKS_MODE_NONE);

		if (inline_style == NULL) {
			dom_string_unref(s);
			return NULL;
		}
	}

	/* Populate selection context */
	ctx.ctx = c->select_ctx;
	ctx.quirks = (c->quirks == DOM_DOCUMENT_QUIRKS_MODE_FULL);
	ctx.base_url = c->base_url;
	ctx.universal = c->universal;
	ctx.root_style = root_style;
	ctx.parent_style = parent_style;

	/* Select style for element */
	if (root_style != NULL && c->unit_len_ctx.root_style == NULL)
		html_hold_root_style(c, root_style);
	html_style_asks_font(false);
	styles = nscss_get_style(&ctx, n, &c->media, &c->unit_len_ctx,
			inline_style);
	if (styles != NULL)
		html_note_measured(c, styles);

	/* No longer need inline style */
	if (inline_style != NULL)
		css_stylesheet_destroy(inline_style);

	if (styles != NULL)
		styles = html_animate(c, n, parent_style, root_style,
				s != NULL ? dom_string_data(s) : NULL,
				s != NULL ? dom_string_byte_length(s) : 0,
				styles);
	if (s != NULL)
		dom_string_unref(s);
	if (styles != NULL) {
		html_note_measured(c, styles);
		html_remember_styles(c, n, parent_style, styles);
		layout_note_style(c, styles->styles[CSS_PSEUDO_ELEMENT_NONE]);
	}

	return styles;
}

/**
 * Whether an inline box has to be a block in its line, as its lines have
 * another direction than those around it.
 */
static bool is_turned(html_content *c, const struct box *box,
		const css_computed_style *parent_style)
{
	return c->has_vertical && box->type == BOX_INLINE &&
			box->style != NULL && parent_style != NULL &&
			layout_style_frame(box->style) !=
			layout_style_frame(parent_style);
}




static inline bool box__style_is_float(const struct box *box)
{
	return css_computed_float(box->style) == CSS_FLOAT_LEFT ||
	       css_computed_float(box->style) == CSS_FLOAT_RIGHT;
}

static inline bool box__is_flex(const struct box *box)
{
	return box->type == BOX_FLEX || box->type == BOX_INLINE_FLEX;
}

static inline bool box__containing_block_is_flex(
		const struct box_construct_props *props)
{
	return props->containing_block != NULL &&
	       box__is_flex(props->containing_block);
}

/**
 * Give a flex or grid item the type of a block. See CSS Display 2.7.
 */
static void blockify(struct box *box)
{
	switch (box->type) {
	case BOX_INLINE_FLEX:
		box->type = BOX_FLEX;
		break;
	case BOX_INLINE:
	case BOX_INLINE_BLOCK:
	case BOX_TABLE_CELL:
	case BOX_TABLE_ROW:
	case BOX_TABLE_ROW_GROUP:
		box->type = BOX_BLOCK;
		break;
	default:
		break;
	}
}

/** Whether a box holds a float. */
static bool is_float(const struct box *box)
{
	return box->type == BOX_FLOAT_LEFT || box->type == BOX_FLOAT_RIGHT;
}

/** Whether a style takes a box out of the flow by its position. */
static bool is_positioned(const css_computed_style *style)
{
	return css_computed_position(style) == CSS_POSITION_ABSOLUTE ||
			css_computed_position(style) == CSS_POSITION_FIXED;
}

/** Whether a box is taken out of its line by its position. */
static bool is_absolute(const struct box *box)
{
	return (box->type == BOX_INLINE_BLOCK ||
			box->type == BOX_INLINE_FLEX) && box->style != NULL &&
			is_positioned(box->style);
}

/**
 * Go back from a box on a line to the first one that can have a space after
 * it. Floats, positioned boxes and starts of elements can not.
 */
static struct box *text_before(struct box *before)
{
	while (before != NULL && (is_float(before) || is_absolute(before) ||
			(before->type == BOX_INLINE &&
			before->inline_end == NULL &&
			(before->flags & (CONVERT_CHILDREN | IS_REPLACED)) ==
			CONVERT_CHILDREN)))
		before = before->prev;
	return before;
}

/**
 * Put a space after a box, unless there is one already.
 *
 * \param before  The box, or NULL for the start of a line
 * \param style   Style of the text that the space is in
 */
static void space_after(struct box *before, const css_computed_style *style)
{
	struct box *b = before;

	while (b != NULL && b->space == 0 && (b->type == BOX_INLINE_END ||
			is_float(b) || is_absolute(b) ||
			(b->type == BOX_INLINE &&
			(b->flags & (CONVERT_CHILDREN | IS_REPLACED)) ==
			CONVERT_CHILDREN)))
		b = b->prev;
	if (before == NULL || before->type == BOX_BR ||
			(b != NULL && b->space != 0) || (b != NULL &&
			b->type == BOX_TEXT && b->length > 0 &&
			layout_keeps_spaces(b->style) &&
			b->text[b->length - 1] == ' '))
		return;
	before->space = UNKNOWN_WIDTH;
	before->space_style = style;
}

/**
 * Add a box for a text or the end of a line.
 *
 * \param props   Properties of the place of the text
 * \param type    BOX_TEXT or BOX_BR
 * \param text    The text
 * \param length  Its length
 * \param lang    Its language
 * \param bctx    Memory context of the boxes
 * \return the box, or NULL on memory exhaustion
 */
static struct box *add_line_text(struct box_construct_props *props,
		box_type type, const char *text, size_t length,
		enum text_language lang, int *bctx)
{
	struct box *box;

	if (props->inline_container == NULL) {
		/* Child of a block without a current container (i.e. this box
		 * is the first child of its parent, or was preceded by
		 * block-level siblings) */
		box = box_create(NULL, NULL, false, NULL, NULL, NULL, NULL,
				bctx);
		if (box == NULL)
			return NULL;
		box->type = BOX_INLINE_CONTAINER;
		box_add_child(props->containing_block, box);
		props->inline_container = box;
	}

	/** \todo Dropping const here is not clever */
	box = box_create(NULL, (css_computed_style *) props->parent_style,
			false, props->href, props->target, props->title, NULL,
			bctx);
	if (box == NULL)
		return NULL;
	box->type = type;
	box->language = lang;
	box->text_node = props->text_node;
	if (type == BOX_TEXT) {
		box->text = talloc_strndup(box, text, length);
		if (box->text == NULL)
			return NULL;
		box->length = strlen(box->text);
	}
	box_add_child(props->inline_container, box);
	return box;
}

/** Get the character before the end of the text so far. */
static uint32_t last_character(const struct box_construct_props *props)
{
	const struct box *b = props->inline_container == NULL ? NULL :
			props->inline_container->last;

	for (; b != NULL; b = b->prev) {
		if (b->space != 0 || b->type == BOX_BR || b->object != NULL)
			break;
		if (b->type == BOX_TEXT && b->length > 0)
			return utf8_to_ucs4(b->text + utf8_prev(b->text,
					b->length), b->length - utf8_prev(
					b->text, b->length));
		if (b->type != BOX_INLINE && b->type != BOX_INLINE_END)
			break;
	}
	return ' ';
}

/** Add a text with single spaces, or none at its ends. */
static bool add_collapsed(struct box_construct_props *props, const char *text,
		size_t length, enum text_language lang, int *bctx)
{
	struct box *box;
	bool start = length > 0 && text[0] == ' ';
	bool end = length > 1 && text[length - 1] == ' ';

	if (start && props->inline_container != NULL)
		space_after(text_before(props->inline_container->last),
				props->parent_style);
	if (length == 0 || (start && length == 1))
		return true;
	box = add_line_text(props, BOX_TEXT, text + start, length - start - end,
			lang, bctx);
	if (box != NULL && end)
		box->space = UNKNOWN_WIDTH;
	return box != NULL;
}

/** Add a text that keeps its spaces. Tabs have their own boxes. */
static bool add_kept(struct box_construct_props *props, const char *text,
		size_t length, enum text_language lang, int *bctx)
{
	bool each = css_computed_white_space_collapse(props->parent_style) ==
			CSS_WHITE_SPACE_COLLAPSE_BREAK_SPACES;
	size_t n;

	for (; length > 0; text += n, length -= n) {
		for (n = 0; n < length && text[n] != '\t'; n++)
			;
		while (n == 0 || (n < length && text[0] == '\t' &&
				text[n] == '\t' && each == false))
			n++;
		if (add_line_text(props, BOX_TEXT, text, n, lang, bctx) == NULL)
			return false;
	}
	return true;
}

/** Whether a text has characters that can look different by language. */
static bool needs_language(const struct box_construct_props *props,
		const char *text)
{
	if (css_computed_text_transform(props->parent_style) !=
			CSS_TEXT_TRANSFORM_NONE ||
			css_computed_line_break(props->parent_style) != NULL)
		return true;
	for (; *text != '\0'; text++)
		if ((unsigned char) *text >= 0xe3 &&
				(unsigned char) *text <= 0xef)
			return true;
	return false;
}

/**
 * Construct the boxes for a piece of text.
 *
 * \param props    Properties of the place of the text
 * \param content  The text, its reference is given up
 * \param bctx     Memory context of the boxes
 * \return true on success, false on memory exhaustion
 */
static bool construct_text(struct box_construct_props *props,
		dom_string *content, int *bctx)
{
	uint8_t how = css_computed_white_space_collapse(props->parent_style);
	uint8_t transform = css_computed_text_transform(props->parent_style);
	bool kept = layout_keeps_spaces(props->parent_style), ok = true;
	enum text_language lang = TEXT_OTHER;
	char *text, *changed, *line;
	size_t length;

	text = how == CSS_WHITE_SPACE_COLLAPSE_COLLAPSE ?
			squash_whitespace(dom_string_data(content)) :
			strndup(dom_string_data(content),
			dom_string_byte_length(content));
	dom_string_unref(content);
	if (text == NULL)
		return false;
	if (props->text_node != NULL && needs_language(props, text))
		lang = text_find_language(props->text_node);
	if (transform != CSS_TEXT_TRANSFORM_NONE) {
		changed = text_transform(text, transform, lang,
				last_character(props));
		free(text);
		if (changed == NULL)
			return false;
		text = changed;
	}
	if (how == CSS_WHITE_SPACE_COLLAPSE_COLLAPSE) {
		ok = add_collapsed(props, text, strlen(text), lang, bctx);
		free(text);
		return ok;
	}

	line = text;
	if (props->containing_block->flags & PRE_STRIP) {
		/* swallow a single leading new line */
		if (line[0] == '\r' && line[1] == '\n')
			line += 2;
		else if (line[0] == '\r' || line[0] == '\n')
			line++;
		props->containing_block->flags &= ~PRE_STRIP;
	}
	while (ok) {
		length = strcspn(line, "\r\n");
		if (kept) {
			ok = add_kept(props, line, length, lang, bctx);
		} else if (length > 0) {
			char end = line[length];

			line[length] = '\0';
			changed = squash_whitespace(line);
			line[length] = end;
			ok = changed != NULL && add_collapsed(props, changed,
					strlen(changed), lang, bctx);
			free(changed);
		}
		line += length;
		if (*line == '\0')
			break;
		line += line[0] == '\r' && line[1] == '\n' ? 2 : 1;
		ok = ok && add_line_text(props, BOX_BR, NULL, 0, lang, bctx) !=
				NULL;
	}
	free(text);
	return ok;
}

/* exported function documented in html/box_construct.h */
void box_forget_sizes(struct box *box)
{
	struct box *b;

	for (b = box; b != NULL; b = b->parent)
		b->max_width = UNKNOWN_MAX_WIDTH;
	layout_forget(box);
}

/* exported function documented in html/box_construct.h */
char *box_text_transform(struct box *box, char *text,
		const css_computed_style *style)
{
	char *changed = text_transform(text, css_computed_text_transform(
			style), box->language, ' ');
	char *copy = changed == NULL ? NULL : talloc_strdup(box, changed);

	free(changed);
	talloc_free(text);
	return copy;
}

/* exported function documented in html/box_construct.h */
bool box_set_text(struct box *box, const char *text, size_t length)
{
	enum css_white_space_e white_space =
			css_computed_white_space(box->style);
	struct box *letter = box;
	char *copy, *squashed, *s;

	while (letter->prev != NULL && (letter->prev->flags & FIRST_LETTER))
		letter = letter->prev;
	if (letter != box)
		html_first_letter_join(letter);
	while (box->next != NULL && (box->next->flags & CLONE)) {
		box->space = box->next->space;
		box->space_style = box->next->space_style;
		box->next = box->next->next;
	}
	if (box->next != NULL)
		box->next->prev = box;
	else if (box->parent != NULL && box->type == BOX_TEXT)
		box->parent->last = box;

	copy = talloc_strndup(box, text, length);
	if (copy != NULL && css_computed_text_transform(box->style) !=
			CSS_TEXT_TRANSFORM_NONE && box->type == BOX_TEXT &&
			(box->flags & INSIDE_MARKER) == 0)
		copy = box_text_transform(box, copy, box->style);
	if (copy == NULL)
		return false;
	if (box->type == BOX_TEXT && (box->flags & INSIDE_MARKER) == 0 &&
			(white_space == CSS_WHITE_SPACE_NORMAL ||
			white_space == CSS_WHITE_SPACE_NOWRAP)) {
		squashed = squash_whitespace(copy);
		talloc_free(copy);
		if (squashed == NULL)
			return false;
		copy = talloc_strdup(box, squashed);
		free(squashed);
		if (copy == NULL)
			return false;
		if (copy[0] == ' ') {
			space_after(text_before(box->prev), box->style);
			copy++;
		}
	}
	box->text = copy;
	box->length = strlen(copy);
	for (s = strchr(copy, '\t'); s != NULL; s = strchr(s, '\t'))
		*s = ' ';
	if (box->type == BOX_TEXT && (box->flags & INSIDE_MARKER) == 0 &&
			box->length > 0 &&
			copy[box->length - 1] == ' ' &&
			white_space != CSS_WHITE_SPACE_PRE &&
			white_space != CSS_WHITE_SPACE_PRE_WRAP) {
		box->space = UNKNOWN_WIDTH;
		box->length--;
	}
	box->width = UNKNOWN_WIDTH;
	box->flags &= ~MEASURED;
	box_forget_sizes(box);
	return true;
}

/** Start to fetch an image for a box. */
static bool fetch_image(html_content *content, struct box *box,
		lwc_string *address, bool background)
{
	nsurl *url;
	bool ok;

	if (nsurl_create(lwc_string_data(address), &url) != NSERROR_OK)
		return true;
	ok = html_fetch_object(content, url, box, image_types, background);
	nsurl_unref(url);
	return ok;
}

/* exported function documented in html/box_construct.h */
bool box_fetch_background(html_content *content, struct box *box)
{
	lwc_string *address = NULL;

	if (nsoption_bool(background_images) == false)
		return true;
	if (html_paint_fetch(content, box) == false)
		return false;
	return css_computed_background_image(box->style, &address) !=
			CSS_BACKGROUND_IMAGE_IMAGE || address == NULL ||
			fetch_image(content, box, address, true);
}

/** Make sure that there is a line of text to add to. */
static bool need_line(struct box_construct_props *props, int *bctx)
{
	if (props->inline_container != NULL)
		return true;
	props->inline_container = box_create(NULL, NULL, false, NULL, NULL,
			NULL, NULL, bctx);
	if (props->inline_container == NULL)
		return false;
	props->inline_container->type = BOX_INLINE_CONTAINER;
	box_add_child(props->containing_block, props->inline_container);
	return true;
}

/** Add a box to the line that a text goes to. */
static struct box *add_text_box(html_content *content,
		struct box_construct_props *props)
{
	struct box *box;

	if (need_line(props, content->bctx) == false)
		return NULL;
	box = box_create(NULL, (css_computed_style *) props->parent_style,
			false, props->href, props->target, props->title, NULL,
			content->bctx);
	if (box != NULL) {
		box->type = BOX_TEXT;
		box_add_child(props->inline_container, box);
	}
	return box;
}

/** Add a picture to the line that a text goes to. */
static struct box *add_picture(html_content *content,
		struct box_construct_props *props, lwc_string *address)
{
	nscss_select_ctx ctx = {
		.ctx = content->select_ctx,
		.quirks = content->quirks == DOM_DOCUMENT_QUIRKS_MODE_FULL,
		.base_url = content->base_url,
		.universal = content->universal
	};
	css_computed_style *style;
	struct box *box;

	if (need_line(props, content->bctx) == false)
		return NULL;
	style = nscss_get_blank_style(&ctx, &content->unit_len_ctx,
			props->parent_style);
	if (style == NULL)
		return NULL;
	box = box_create(NULL, style, true, props->href, props->target,
			props->title, NULL, content->bctx);
	if (box == NULL)
		return NULL;
	box->type = BOX_INLINE;
	box->flags |= IS_REPLACED;
	box_add_child(props->inline_container, box);
	return fetch_image(content, box, address, false) ? box : NULL;
}

/** Get the first picture of the content property of a style, or NULL. */
static lwc_string *first_image(const css_computed_content_item *items)
{
	for (; items != NULL && items->type != CSS_COMPUTED_CONTENT_NONE &&
			items->type != CSS_COMPUTED_CONTENT_ALT; items++)
		if (items->type == CSS_COMPUTED_CONTENT_URI)
			return items->data.uri;
	return NULL;
}

/**
 * Construct the marker of a list item.
 *
 * \param content  Content of type CONTENT_HTML that is being processed
 * \param box      Box of the list item, already in the tree
 * \param owner    Box of the element, the same for an element
 * \param pseudo   Pseudo element that is the list item, or
 *                 CSS_PSEUDO_ELEMENT_MARKER for an element
 * \return true on success, false on memory exhaustion
 */
static bool construct_marker(html_content *content, struct box *box,
		struct box *owner, int pseudo)
{
	css_computed_style *style = pseudo == CSS_PSEUDO_ELEMENT_MARKER ?
			owner->styles->styles[pseudo] : NULL;
	const css_computed_content_item *items = NULL;
	struct box_construct_props props = { 0 };
	lwc_string *image = NULL;
	struct box *marker;
	uint8_t kind = CSS_CONTENT_NORMAL;
	int item = GENERATED_LIST_STYLE;

	if (style != NULL)
		kind = css_computed_content(style, &items);
	else
		style = box->style;
	if (kind == CSS_CONTENT_NONE)
		return true;
	if (kind == CSS_CONTENT_SET) {
		image = first_image(items);
		item = GENERATED_ALL;
	} else {
		if (css_computed_list_style_image(box->style, &image) !=
				CSS_LIST_STYLE_IMAGE_URI)
			image = NULL;
		if (image == NULL && css_computed_list_style_type(box->style)
				== CSS_LIST_STYLE_TYPE_NONE)
			return true;
	}
	if (css_computed_list_style_position(box->style) ==
			CSS_LIST_STYLE_POSITION_INSIDE) {
		props.containing_block = box;
		props.parent_style = style;
		props.href = box->href;
		props.target = box->target;
		props.title = box->title;
		if (kind == CSS_CONTENT_SET && image != NULL)
			return add_picture(content, &props, image) != NULL;
		marker = add_text_box(content, &props);
		if (marker != NULL)
			marker->flags |= INSIDE_MARKER;
	} else {
		marker = box_create(NULL, style, false, NULL, NULL,
				box->title, NULL, content->bctx);
		if (marker != NULL) {
			marker->type = BOX_BLOCK;
			marker->parent = box;
			box->list_marker = marker;
		}
	}
	if (marker == NULL)
		return false;
	html_fonts_want(content, style, NULL, 0);
	if (image != NULL && nsoption_bool(foreground_images) &&
			fetch_image(content, marker, image, false) == false)
		return false;
	return html_generated_add(content, owner, marker, pseudo, item);
}

/**
 * Construct the texts and pictures of the content property.
 *
 * \param content  Content of type CONTENT_HTML that is being processed
 * \param props    Properties of the place, updated
 * \param owner    Box of the element
 * \param pseudo   The pseudo element
 * \param items    Items of the property
 * \return true on success, false on memory exhaustion
 */
static bool construct_items(html_content *content,
		struct box_construct_props *props, struct box *owner,
		int pseudo, const css_computed_content_item *items)
{
	dom_string *text;
	struct box *box;
	int i;

	for (i = 0; items[i].type != CSS_COMPUTED_CONTENT_NONE &&
			items[i].type != CSS_COMPUTED_CONTENT_ALT; i++) {
		switch (items[i].type) {
		case CSS_COMPUTED_CONTENT_STRING:
			if (dom_string_create((const uint8_t *)
					lwc_string_data(items[i].data.string),
					lwc_string_length(
					items[i].data.string), &text) !=
					DOM_NO_ERR)
				return false;
			if (dom_string_byte_length(text) == 0)
				dom_string_unref(text);
			else if (html_fonts_want(content, props->parent_style,
					dom_string_data(text),
					dom_string_byte_length(text)),
					construct_text(props, text,
					content->bctx) ==
					false)
				return false;
			break;
		case CSS_COMPUTED_CONTENT_URI:
			if (add_picture(content, props, items[i].data.uri) ==
					NULL)
				return false;
			break;
		case CSS_COMPUTED_CONTENT_NO_OPEN_QUOTE:
		case CSS_COMPUTED_CONTENT_NO_CLOSE_QUOTE:
			if (html_generated_add(content, owner, NULL, pseudo,
					i) == false)
				return false;
			break;
		default:
			html_fonts_want(content, props->parent_style, NULL, 0);
			box = add_text_box(content, props);
			if (box == NULL || html_generated_add(content, owner,
					box, pseudo, i) == false)
				return false;
			break;
		}
	}
	return true;
}

/** Whether an element keeps its content if the style has a picture for it. */
static bool is_form_control(dom_node *n)
{
	dom_html_element_type type;

	return dom_html_element_get_tag_type(n, &type) == DOM_NO_ERR &&
			(type == DOM_HTML_ELEMENT_TYPE_INPUT ||
			type == DOM_HTML_ELEMENT_TYPE_BUTTON ||
			type == DOM_HTML_ELEMENT_TYPE_SELECT ||
			type == DOM_HTML_ELEMENT_TYPE_TEXTAREA ||
			type == DOM_HTML_ELEMENT_TYPE_IFRAME);
}

/**
 * Whether a style replaces the content of its element by one picture.
 *
 * \param style  The style
 * \param image  Updated to the address of the picture
 */
static bool is_replaced_by(const css_computed_style *style,
		lwc_string **image)
{
	const css_computed_content_item *items = NULL;

	if (css_computed_content(style, &items) != CSS_CONTENT_SET ||
			items == NULL ||
			items[0].type != CSS_COMPUTED_CONTENT_URI ||
			(items[1].type != CSS_COMPUTED_CONTENT_NONE &&
			items[1].type != CSS_COMPUTED_CONTENT_ALT))
		return false;
	*image = items[0].data.uri;
	return true;
}

/** Tell if an element with children can have pseudo elements in its box. */
static bool takes_generated(const struct box *box)
{
	return (box->flags & IS_REPLACED) == 0 || (box->gadget != NULL &&
			(box->gadget->type == GADGET_BUTTON ||
			box->gadget->type == GADGET_SUBMIT ||
			box->gadget->type == GADGET_RESET));
}

/**
 * Construct the boxes of a :before or :after pseudo element.
 *
 * \param content  Content of type CONTENT_HTML that is being processed
 * \param box      Box of the element, already in the tree
 * \param outer    Properties of the place of the element
 * \param pseudo   The pseudo element
 * \return true on success, false on memory exhaustion
 */
static bool construct_generated(html_content *content, struct box *box,
		const struct box_construct_props *outer, int pseudo)
{
	const css_computed_style *style = box->styles->styles[pseudo];
	struct box_construct_props props = *outer;
	const css_computed_content_item *items = NULL;
	css_computed_style *own = (css_computed_style *) style;
	enum css_display_e display;
	lwc_string *background = NULL;
	struct box *gen, *end;
	bool flex, out_of_flow, ok = true;

	if (style == NULL || css_computed_content(style, &items) !=
			CSS_CONTENT_SET || ns_computed_display(style, false) ==
			CSS_DISPLAY_NONE)
		return true;

	switch (box->type) {
	case BOX_BLOCK:
	case BOX_INLINE_BLOCK:
	case BOX_TABLE_CELL:
	case BOX_FLEX:
	case BOX_INLINE_FLEX:
		props.containing_block = box;
		break;
	case BOX_INLINE:
	case BOX_NONE:
		if (props.containing_block == NULL)
			return true;
		break;
	default:
		return true;
	}
	props.inline_container = props.containing_block->last;
	if (props.inline_container != NULL && props.inline_container->type !=
			BOX_INLINE_CONTAINER)
		props.inline_container = NULL;
	props.href = box->href;
	props.target = box->target;
	props.title = box->title;
	props.parent_style = style;

	if (css_computed_display_static(style) == CSS_DISPLAY_CONTENTS)
		return construct_items(content, &props, box, pseudo, items);
	if (nsoption_bool(background_images) == false ||
			css_computed_background_image(style, &background) !=
			CSS_BACKGROUND_IMAGE_IMAGE)
		background = NULL;

	flex = props.containing_block->type == BOX_FLEX ||
			props.containing_block->type == BOX_INLINE_FLEX;
	out_of_flow = css_computed_position(style) == CSS_POSITION_ABSOLUTE ||
			css_computed_position(style) == CSS_POSITION_FIXED;
	display = ns_computed_display_static(style);

	gen = box_create(NULL, own, false, box->href, box->target, box->title,
			NULL, content->bctx);
	if (gen == NULL)
		return false;
	if (out_of_flow && flex == false && (display == CSS_DISPLAY_INLINE ||
			display == CSS_DISPLAY_INLINE_BLOCK ||
			display == CSS_DISPLAY_INLINE_TABLE ||
			display == CSS_DISPLAY_INLINE_GRID ||
			display == CSS_DISPLAY_INLINE_FLEX)) {
		gen->type = BOX_INLINE_BLOCK;
	} else {
		gen->type = box_map[ns_computed_display(style, false)];
		switch (gen->type) {
		case BOX_INLINE:
		case BOX_INLINE_BLOCK:
		case BOX_INLINE_FLEX:
			if (flex)
				blockify(gen);
			break;
		case BOX_FLEX:
			break;
		default:
			gen->type = BOX_BLOCK;
			break;
		}
		if (out_of_flow && flex == false &&
				props.inline_container != NULL) {
			gen->type = gen->type == BOX_FLEX ? BOX_INLINE_FLEX :
					BOX_INLINE_BLOCK;
			gen->flags |= BLOCK_IN_LINE;
		}
	}

	layout_note_style(content, style);
	if (is_turned(content, gen, box->style))
		gen->type = BOX_INLINE_BLOCK;
	if (gen->type == BOX_INLINE)
		gen->flags |= CONVERT_CHILDREN;
	if (gen->type == BOX_INLINE && background == NULL &&
			items[0].type == CSS_COMPUTED_CONTENT_STRING &&
			lwc_string_length(items[0].data.string) == 0 &&
			items[1].type == CSS_COMPUTED_CONTENT_NONE)
		return true;

	if (gen->type == BOX_BLOCK && flex == false && out_of_flow == false &&
			(css_computed_float(style) == CSS_FLOAT_LEFT ||
			css_computed_float(style) == CSS_FLOAT_RIGHT)) {
		struct box *flt = box_create(NULL, NULL, false, NULL, NULL,
				NULL, NULL, content->bctx);

		if (flt == NULL || need_line(&props, content->bctx) == false)
			return false;
		flt->type = css_computed_float(style) == CSS_FLOAT_LEFT ?
				BOX_FLOAT_LEFT : BOX_FLOAT_RIGHT;
		box_add_child(props.inline_container, flt);
		box_add_child(flt, gen);
	} else if (gen->type == BOX_BLOCK || gen->type == BOX_FLEX) {
		box_add_child(props.containing_block, gen);
	} else {
		if (need_line(&props, content->bctx) == false)
			return false;
		box_add_child(props.inline_container, gen);
	}

	if (background != NULL)
		ok = fetch_image(content, gen, background, true);
	else if (nsoption_bool(background_images))
		ok = html_paint_fetch(content, gen);

	if (gen->type != BOX_INLINE) {
		props.containing_block = gen;
		props.inline_container = NULL;
	}
	if (ok && gen->type != BOX_INLINE && css_computed_display_static(style)
			== CSS_DISPLAY_LIST_ITEM)
		ok = construct_marker(content, gen, box, pseudo);
	ok = ok && construct_items(content, &props, box, pseudo, items);

	if (gen->type == BOX_INLINE) {
		end = box_create(NULL, own, false, box->href, box->target,
				box->title, NULL, content->bctx);
		if (end == NULL)
			return false;
		end->type = BOX_INLINE_END;
		box_add_child(props.inline_container, end);
		gen->inline_end = end;
		end->inline_end = gen;
	}
	return ok;
}

/** Mark the boxes below a box as kept and move their memory. */
static void keep_boxes(struct box *box, unsigned int build, int *bctx)
{
	for (; box != NULL; box = box->next) {
		if (box->flags & FIRST_LETTER)
			box = html_first_letter_join(box);
		box->build = build;
		box->flags &= ~SEARCH_ROOT;
		talloc_steal(bctx, box);
		if (box->list_marker != NULL)
			keep_boxes(box->list_marker, build, bctx);
		keep_boxes(box->contents, build, bctx);
		keep_boxes(box->children, build, bctx);
	}
}

/** Forget the widths that depend on the height of a box further out. */
static void forget_limits(struct box *box)
{
	if (box->height_limits == false)
		return;
	box->height_limits = false;
	box->max_width = UNKNOWN_MAX_WIDTH;
	for (box = box->children; box != NULL; box = box->next)
		forget_limits(box);
}

/**
 * Take the box of an element from the old tree if nothing in it changed.
 *
 * \param ctx     Tree construction context
 * \param props   Properties of the place of the element
 * \param styles  Styles of the element
 * \return the box without a place in a tree, or NULL to construct a new one
 */
static struct box *keep_box(struct box_construct_ctx *ctx,
		const struct box_construct_props *props,
		const css_select_results *styles)
{
	html_content *c = ctx->content;
	struct box *box = box_for_node(ctx->n);

	if (box == NULL || c->keep_boxes == false || props->node_is_root ||
			dom_script_changed(ctx->n) > c->built_time)
		return NULL;
	switch (box->type) {
	case BOX_BLOCK:
	case BOX_INLINE_BLOCK:
	case BOX_FLEX:
	case BOX_INLINE_FLEX:
	case BOX_TABLE:
		break;
	default:
		return NULL;
	}
	if (is_positioned(box->style) && ((box->flags & BLOCK_IN_LINE) != 0 ||
			box->type == BOX_BLOCK || box->type == BOX_FLEX) &&
			((box->flags & BLOCK_IN_LINE) != 0) !=
			(props->inline_container != NULL &&
			!box__containing_block_is_flex(props)))
		return NULL;
	if (box->build == c->build || box->styles == NULL ||
			box->parent == NULL ||
			memcmp(box->styles->styles, styles->styles,
			sizeof(styles->styles)) != 0 ||
			box->title != NULL || props->title != NULL ||
			box->target != NULL || props->target != NULL ||
			box->href != props->href ||
			((box->flags & FLEX_ITEM) != 0) !=
			box__containing_block_is_flex(props))
		return NULL;

	if (box->prev != NULL)
		box->prev->next = box->next;
	else
		box->parent->children = box->next;
	if (box->next != NULL)
		box->next->prev = box->prev;
	else
		box->parent->last = box->prev;
	box->next = box->prev = box->parent = NULL;
	box->next_float = box->float_container = NULL;
	box->space = 0;
	box->space_style = NULL;
	keep_boxes(box, c->build, ctx->bctx);
	forget_limits(box);
	if (box->ruby == RUBY_NOTE) {
		box->ruby = RUBY_NONE;
		box->type = BOX_INLINE_BLOCK;
	}
	return box;
}

/**
 * Tell if an element shows something that is not made of its children. With
 * display: contents it shows nothing.
 */
static bool is_replaced_element(dom_node *n)
{
	static const char *const names[] = { "br", "wbr", "meter", "progress",
			"canvas", "embed", "object", "audio", "iframe", "img",
			"video", "frame", "frameset", "input", "textarea",
			"select" };
	const char *name = dom_string_data(dom_script_name(n));
	size_t i;

	for (i = 0; i < sizeof(names) / sizeof(*names); i++) {
		if (strcasecmp(name, names[i]) == 0)
			return true;
	}
	return false;
}

/**
 * Add an element for table columns to its table.
 *
 * Its box has no place in the tree. It is in the list of the table for
 * elements without a box, and the layout of the table gives it a size.
 */
static bool construct_column(html_content *content, dom_node *n,
		struct box *box, const struct box_construct_props *props)
{
	dom_string *s = NULL;
	lwc_string *image = NULL;

	box->type = BOX_NONE;
	if (props->containing_block == NULL ||
			props->containing_block->type != BOX_TABLE)
		return true;
	if (dom_element_get_attribute(n, corestring_dom_span, &s) !=
			DOM_NO_ERR)
		return false;
	box->columns = 1;
	if (s != NULL) {
		if (dom_string_data(s)[0] >= '0' && dom_string_data(s)[0] <= '9')
			box->columns = clamp(strtol(dom_string_data(s), NULL,
					10), 1, 1000);
		dom_string_unref(s);
	}
	box->rows = 0;
	box->x = box->y = box->width = box->height = 0;
	box->node = dom_node_ref(n);
	box->next = props->containing_block->contents;
	box->parent = props->containing_block;
	props->containing_block->contents = box;
	dom_script_set_box(n, box);
	if (nsoption_bool(background_images) == false)
		return true;
	if (css_computed_background_image(box->style, &image) ==
			CSS_BACKGROUND_IMAGE_IMAGE && image != NULL &&
			fetch_image(content, box, image, true) == false)
		return false;
	return html_paint_fetch(content, box);
}

/** Whether an element is inside a group of columns, but is no column. */
static bool in_columns(dom_node *n, enum css_display_e display)
{
	dom_node *parent = dom_script_parent(n);
	struct box *box = parent == NULL ? NULL : box_for_node(parent);

	return box != NULL && box->type == BOX_NONE &&
			display != CSS_DISPLAY_TABLE_COLUMN;
}

/**
 * Construct the box tree for an XML element.
 *
 * \param ctx               Tree construction context
 * \param convert_children  Whether to convert children
 * \return  true on success, false on memory exhaustion
 */
static bool
box_construct_element(struct box_construct_ctx *ctx, bool *convert_children)
{
	dom_string *title0, *s;
	lwc_string *id = NULL;
	enum css_display_e css_display;
	struct box *box = NULL;
	css_select_results *styles = NULL;
	lwc_string *replacement;
	dom_exception err;
	struct box_construct_props props;
	const css_computed_style *root_style = NULL;
	box_flags bars = 0;

	assert(ctx->n != NULL);

	box_extract_properties(ctx->n, &props);

	if (props.containing_block != NULL) {
		/* In case the containing block is a pre block, we clear
		 * the PRE_STRIP flag since it is not used if we follow
		 * the pre with a tag */
		props.containing_block->flags &= ~PRE_STRIP;
	}

	if (props.node_is_root == false) {
		root_style = ctx->root_box->style;
	}

	styles = box_get_style(ctx->content, props.parent_style, root_style,
			ctx->n);
	if (styles == NULL)
		return false;

	box = ctx->content->keep_boxes ? box_for_node(ctx->n) : NULL;
	if (box != NULL)
		bars = box->flags & (HAS_BAR_X | HAS_BAR_Y);
	box = keep_box(ctx, &props, styles);
	if (box != NULL) {
		css_select_results_destroy(styles);
		*convert_children = false;
		goto place;
	}
	dom_script_set_box(ctx->n, NULL);

	/* Extract title attribute, if present */
	err = dom_element_get_attribute(ctx->n, corestring_dom_title, &title0);
	if (err != DOM_NO_ERR)
		return false;

	if (title0 != NULL) {
		char *t = squash_whitespace(dom_string_data(title0));

		dom_string_unref(title0);

		if (t == NULL)
			return false;

		props.title = talloc_strdup(ctx->bctx, t);

		free(t);

		if (props.title == NULL)
			return false;
	}

	/* Extract id attribute, if present */
	err = dom_element_get_attribute(ctx->n, corestring_dom_id, &s);
	if (err != DOM_NO_ERR)
		return false;

	if (s != NULL) {
		err = dom_string_intern(s, &id);
		if (err != DOM_NO_ERR)
			id = NULL;

		dom_string_unref(s);
	}

	box = box_create(styles, styles->styles[CSS_PSEUDO_ELEMENT_NONE], false,
			props.href, props.target, props.title, id,
			ctx->bctx);
	if (box == NULL)
		return false;
	box->flags |= bars;
	if (props.title != NULL && title0 != NULL)
		talloc_steal(box, props.title);

	/* If this is the root box, add it to the context */
	if (props.node_is_root)
		ctx->root_box = box;

	if (css_computed_text_overflow(box->style) != NULL)
		html_fonts_want(ctx->content, box->style, "\xe2\x80\xa6", 3);

	/* Deal with colspan/rowspan */
	err = dom_element_get_attribute(ctx->n, corestring_dom_colspan, &s);
	if (err != DOM_NO_ERR)
		return false;

	if (s != NULL) {
		const char *val = dom_string_data(s);

		/* Convert to a number, clamping to [1,1000] according to 4.9.11 */
		if ('0' <= val[0] && val[0] <= '9')
			box->columns = clamp(strtol(val, NULL, 10), 1, 1000);

		dom_string_unref(s);
}

	err = dom_element_get_attribute(ctx->n, corestring_dom_rowspan, &s);
	if (err != DOM_NO_ERR)
		return false;

	if (s != NULL) {
		const char *val = dom_string_data(s);

		/* Convert to a number, clamping to [0,65534] according to 4.9.11 */
		if ('0' <= val[0] && val[0] <= '9')
			box->rows = clamp(strtol(val, NULL, 10), 0, 65534);

		dom_string_unref(s);
	}

	css_display = ns_computed_display_static(box->style);

	if (css_display == CSS_DISPLAY_CONTENTS && !props.node_is_root &&
			!is_replaced_element(ctx->n)) {
		box->type = BOX_NONE;
		box->node = dom_node_ref(ctx->n);
		box->next = props.containing_block->contents;
		props.containing_block->contents = box;
		return construct_generated(ctx->content, box, &props,
				CSS_PSEUDO_ELEMENT_BEFORE);
	}

	if (props.node_is_root == false && (css_display ==
			CSS_DISPLAY_TABLE_COLUMN || css_display ==
			CSS_DISPLAY_TABLE_COLUMN_GROUP)) {
		*convert_children = css_display ==
				CSS_DISPLAY_TABLE_COLUMN_GROUP;
		return construct_column(ctx->content, ctx->n, box,
				&props);
	}

	/* Set box type from computed display */
	if (box__containing_block_is_flex(&props) == false &&
			(css_computed_position(box->style) ==
			CSS_POSITION_ABSOLUTE ||
			css_computed_position(box->style) ==
			CSS_POSITION_FIXED) &&
			(css_display == CSS_DISPLAY_INLINE ||
			 css_display == CSS_DISPLAY_RUBY ||
			 css_display == CSS_DISPLAY_RUBY_TEXT ||
			 css_display == CSS_DISPLAY_INLINE_BLOCK ||
			 css_display == CSS_DISPLAY_INLINE_TABLE ||
			 css_display == CSS_DISPLAY_INLINE_GRID ||
			 css_display == CSS_DISPLAY_INLINE_FLEX)) {
		/* Special case for absolute positioning: make absolute inlines
		 * into inline block so that the boxes are constructed in an
		 * inline container as if they were not absolutely positioned.
		 * Layout expects and handles this. */
		box->type = box_map[CSS_DISPLAY_INLINE_BLOCK];
	} else if (props.node_is_root) {
		/* Special case for root element: force it to BLOCK or FLEX, or the
		 * rest of the layout will break. */
		box->type = box_map[ns_computed_display(box->style, true)];
		if (box->type != BOX_FLEX)
			box->type = BOX_BLOCK;
	} else {
		/* Normal mapping */
		box->type = box_map[ns_computed_display(box->style,
				props.node_is_root)];
		if (box__containing_block_is_flex(&props) &&
				box->type != BOX_INLINE)
			blockify(box);
	}

	if ((box->type == BOX_FLEX || box->type == BOX_INLINE_FLEX) &&
			(is_replaced_element(ctx->n) || strcasecmp(
			dom_string_data(dom_script_name(ctx->n)), "svg") ==
			0) && is_form_control(ctx->n) == false)
		box->type = box->type == BOX_FLEX ? BOX_BLOCK :
				BOX_INLINE_BLOCK;

	if (box->type != BOX_NONE && nsoption_bool(foreground_images) &&
			is_form_control(ctx->n) == false &&
			is_replaced_by(box->style, &replacement)) {
		if (fetch_image(ctx->content, box, replacement, false) ==
				false)
			return false;
		box->flags |= IS_REPLACED;
		*convert_children = false;
	} else if (convert_special_elements(ctx->n,
				     ctx->content,
				     box,
				     convert_children) == false) {
		return false;
	}

	if (is_turned(ctx->content, box, props.parent_style) &&
			is_replaced_element(ctx->n) == false)
		box->type = BOX_INLINE_BLOCK;
	if (box__containing_block_is_flex(&props))
		blockify(box);
	else if (props.inline_container != NULL &&
			(box->type == BOX_BLOCK || box->type == BOX_FLEX) &&
			is_positioned(box->style)) {
		/* It does not end the line */
		box->type = box->type == BOX_BLOCK ? BOX_INLINE_BLOCK :
				BOX_INLINE_FLEX;
		box->flags |= BLOCK_IN_LINE;
	}

	/* A form control or a turned root element has no line to be in */
	if (props.node_is_root && box->type != BOX_NONE &&
			box->type != BOX_FLEX)
		box->type = BOX_BLOCK;

	if (box->type == BOX_NONE || in_columns(ctx->n, css_display) ||
			(ns_computed_display(box->style,
			props.node_is_root) == CSS_DISPLAY_NONE &&
			props.node_is_root == false)) {
		css_select_results_destroy(styles);
		box->styles = NULL;
		box->style = NULL;

		/* Invalidate associated gadget, if any */
		if (box->gadget != NULL) {
			box->gadget->box = NULL;
			box->gadget = NULL;
		}

		/* Can't do this, because the lifetimes of boxes and gadgets
		 * are inextricably linked. Fortunately, talloc will save us
		 * (for now) */
		/* box_free_box(box); */

		*convert_children = false;

		return true;
	}

	/* Attach DOM node to box */
	dom_script_set_box(ctx->n, box);

	/* Attach box to DOM node */
	box->node = dom_node_ref(ctx->n);
	if (box__containing_block_is_flex(&props))
		box->flags |= FLEX_ITEM;

place:

	if (props.inline_container == NULL &&
			(box->type == BOX_INLINE ||
			 box->type == BOX_BR ||
			 box->type == BOX_INLINE_BLOCK ||
			 box->type == BOX_INLINE_FLEX ||
			 (box__style_is_float(box) &&
			  !box__containing_block_is_flex(&props))) &&
			props.node_is_root == false) {
		/* Found an inline child of a block without a current container
		 * (i.e. this box is the first child of its parent, or was
		 * preceded by block-level siblings) */
		assert(props.containing_block != NULL &&
				"Box must have containing block.");

		props.inline_container = box_create(NULL, NULL, false, NULL,
				NULL, NULL, NULL, ctx->bctx);
		if (props.inline_container == NULL)
			return false;

		props.inline_container->type = BOX_INLINE_CONTAINER;

		box_add_child(props.containing_block, props.inline_container);
	}

	if (box->build == 0 && box_fetch_background(ctx->content, box) ==
			false)
		return false;

	if (*convert_children)
		box->flags |= CONVERT_CHILDREN;

	if (box->type == BOX_INLINE || box->type == BOX_BR ||
			box->type == BOX_INLINE_FLEX ||
			box->type == BOX_INLINE_BLOCK) {
		/* Inline container must exist, as we'll have
		 * created it above if it didn't */
		assert(props.inline_container != NULL);

		box_add_child(props.inline_container, box);
		if (box->type == BOX_INLINE && box->build == 0 &&
				strcasecmp(dom_string_data(dom_script_name(
				ctx->n)), "wbr") == 0) {
			props.parent_style = box->style;
			if (add_line_text(&props, BOX_TEXT, "\xe2\x80\x8b", 3,
					TEXT_OTHER, ctx->bctx) == NULL)
				return false;
		}
	} else {
		if (props.node_is_root == false &&
				box__containing_block_is_flex(&props) == false &&
				(css_computed_float(box->style) ==
				CSS_FLOAT_LEFT ||
				css_computed_float(box->style) ==
				CSS_FLOAT_RIGHT)) {
			/* Float: insert a float between the parent and box. */
			struct box *flt = box_create(NULL, NULL, false,
					props.href, props.target, props.title,
					NULL, ctx->bctx);
			if (flt == NULL)
				return false;

			if (css_computed_float(box->style) == CSS_FLOAT_LEFT)
				flt->type = BOX_FLOAT_LEFT;
			else
				flt->type = BOX_FLOAT_RIGHT;

			box_add_child(props.inline_container, flt);
			box_add_child(flt, box);
		} else {
			/* Non-floated block-level box: add to containing block
			 * if there is one. If we're the root box, then there
			 * won't be. */
			if (props.containing_block != NULL)
				box_add_child(props.containing_block, box);
		}
	}

	if (box->build != 0)
		return true;
	if (box->styles->styles[CSS_PSEUDO_ELEMENT_FIRST_LETTER] != NULL)
		ctx->content->has_generated = true;
	if ((box->type == BOX_BLOCK || box->type == BOX_INLINE_BLOCK) &&
			!(box->flags & IS_REPLACED) &&
			css_computed_display_static(box->style) ==
			CSS_DISPLAY_LIST_ITEM && construct_marker(ctx->content,
			box, box, CSS_PSEUDO_ELEMENT_MARKER) == false)
		return false;

	/* Handle the :before pseudo element */
	if (*convert_children && takes_generated(box) &&
			construct_generated(ctx->content, box, &props,
			CSS_PSEUDO_ELEMENT_BEFORE) == false)
		return false;

	return true;
}


/** Whether a text is hidden by a closed details element. */
static bool in_closed_details(dom_node *n)
{
	dom_node *parent = NULL;
	bool open = true;

	if (dom_node_get_parent_node(n, &parent) != DOM_NO_ERR ||
			parent == NULL)
		return false;
	if (strcasecmp(dom_string_data(dom_script_name(parent)),
			"details") == 0 && dom_element_has_attribute(parent,
			corestring_dom_open, &open) != DOM_NO_ERR)
		open = true;
	dom_node_unref(parent);
	return open == false;
}

/**
 * Construct the box tree for an XML text node.
 *
 * \param  ctx  Tree construction context
 * \return  true on success, false on memory exhaustion
 */
static bool box_construct_text(struct box_construct_ctx *ctx)
{
	struct box_construct_props props;
	dom_string *content;
	dom_exception err;

	assert(ctx->n != NULL);

	box_extract_properties(ctx->n, &props);

	assert(props.containing_block != NULL);

	if (in_closed_details(ctx->n) || in_columns(ctx->n, CSS_DISPLAY_INLINE))
		return true;

	err = dom_characterdata_get_data(ctx->n, &content);
	if (err != DOM_NO_ERR || content == NULL)
		return false;
	if (dom_string_byte_length(content) == 0 || (props.inline_container ==
			NULL && box__containing_block_is_flex(&props) &&
			strspn(dom_string_data(content), " \t\r\n\f") ==
			dom_string_byte_length(content))) {
		dom_string_unref(content);
		return true;
	}

	html_fonts_want(ctx->content, props.parent_style,
			dom_string_data(content),
			dom_string_byte_length(content));

	props.text_node = ctx->n;
	return construct_text(&props, content, ctx->bctx);
}


/**
 * Complete construction of the box tree for an element.
 *
 * \param n        DOM node to construct for
 * \param content  Containing document
 *
 * This will be called after all children of an element have been processed
 */
static void box_construct_element_after(dom_node *n, html_content *content)
{
	struct box_construct_props props;
	struct box *box = box_for_node(n);

	assert(box != NULL);
	if (box->build != 0 || box->type == BOX_NONE)
		return;

	box_extract_properties(n, &props);

	if (box->type == BOX_INLINE || box->type == BOX_BR) {
		/* Insert INLINE_END into containing block */
		struct box *inline_end;
		bool has_children;
		dom_exception err;

		err = dom_node_has_child_nodes(n, &has_children);
		if (err != DOM_NO_ERR)
			return;

		if ((box->flags & CONVERT_CHILDREN) && box->styles != NULL &&
				takes_generated(box)) {
			/* Handle the :after pseudo element */
			construct_generated(content, box, &props,
					CSS_PSEUDO_ELEMENT_AFTER);
			if (box->next != NULL)
				has_children = true;
			box_extract_properties(n, &props);
		}

		if (has_children == false ||
				(box->flags & CONVERT_CHILDREN) == 0) {
			/* No children, or didn't want children converted */
			return;
		}

		if (props.inline_container == NULL) {
			/* Create inline container if we don't have one */
			props.inline_container = box_create(NULL, NULL, false,
					NULL, NULL, NULL, NULL, content->bctx);
			if (props.inline_container == NULL)
				return;

			props.inline_container->type = BOX_INLINE_CONTAINER;

			box_add_child(props.containing_block,
					props.inline_container);
		}

		inline_end = box_create(NULL, box->style, false,
				box->href, box->target, box->title,
				box->id == NULL ? NULL :
				lwc_string_ref(box->id), content->bctx);
		if (inline_end != NULL) {
			inline_end->type = BOX_INLINE_END;

			assert(props.inline_container != NULL);

			box_add_child(props.inline_container, inline_end);

			box->inline_end = inline_end;
			inline_end->inline_end = box;
		}
	} else if ((box->flags & CONVERT_CHILDREN) && box->styles != NULL &&
			takes_generated(box)) {
		/* Handle the :after pseudo element */
		construct_generated(content, box, &props,
				CSS_PSEUDO_ELEMENT_AFTER);
	}
}


/** Construct the :after pseudo element of an element without a box. */
static void construct_contents_after(dom_node *n, html_content *content)
{
	struct box_construct_props props;
	struct box *box;

	box_extract_properties(n, &props);
	if (props.containing_block == NULL)
		return;
	for (box = props.containing_block->contents; box != NULL;
			box = box->next) {
		if (box->node == n) {
			construct_generated(content, box, &props,
					CSS_PSEUDO_ELEMENT_AFTER);
			return;
		}
	}
}

/**
 * Find the next node in the DOM tree, completing element construction
 * where appropriate.
 *
 * \param n                 Current node
 * \param content           Containing content
 * \param convert_children  Whether to consider children of \a n
 * \return Next node to process, or NULL if complete
 *
 * \note \a n will be unreferenced
 */
static dom_node *
next_node(dom_node *n, html_content *content, bool convert_children)
{
	dom_node *at = n, *next = NULL;

	if (convert_children)
		next = dom_script_shown_first(at);
	while (next == NULL) {
		if (box_for_node(at) != NULL)
			box_construct_element_after(at, content);
		else if (dom_script_type(at) == DOM_ELEMENT_NODE)
			construct_contents_after(at, content);
		if (box_is_root(at))
			break;
		next = dom_script_shown_next(at);
		if (next == NULL)
			at = dom_script_shown_parent(at);
	}
	if (next != NULL)
		dom_node_ref(next);
	dom_node_unref(n);
	return next;
}

/**
 * Convert an ELEMENT node to a box tree fragment,
 * then schedule conversion of the next ELEMENT node
 */
static void convert_xml_to_box(struct box_construct_ctx *ctx)
{
	dom_node *next;
	bool convert_children;

	do {
		convert_children = true;

		assert(ctx->n != NULL);

		if (box_construct_element(ctx, &convert_children) == false) {
			ctx->cb(ctx->content, false);
			dom_node_unref(ctx->n);
			free(ctx);
			return;
		}

		/* Find next element to process, converting text nodes as we go */
		next = next_node(ctx->n, ctx->content, convert_children);
		while (next != NULL) {
			dom_node_type type;
			dom_exception err;

			err = dom_node_get_node_type(next, &type);
			if (err != DOM_NO_ERR) {
				ctx->cb(ctx->content, false);
				dom_node_unref(next);
				free(ctx);
				return;
			}

			if (type == DOM_ELEMENT_NODE)
				break;

			if (type == DOM_TEXT_NODE) {
				ctx->n = next;
				if (box_construct_text(ctx) == false) {
					ctx->cb(ctx->content, false);
					dom_node_unref(ctx->n);
					free(ctx);
					return;
				}
			}

			next = next_node(next, ctx->content, true);
		}

		ctx->n = next;

		if (next == NULL) {
			/* Conversion complete */
			struct box root;

			memset(&root, 0, sizeof(root));

			root.type = BOX_BLOCK;
			root.children = root.last = ctx->root_box;
			root.children->parent = &root;
			if (html_generated_fill(ctx->content, ctx->root_box) ==
					false) {
				ctx->cb(ctx->content, false);
				free(ctx);
				return;
			}

			/** \todo Remove box_normalise_block */
			if (box_normalise_block(&root, ctx->root_box,
					ctx->content) == false) {
				ctx->cb(ctx->content, false);
			} else {
				ctx->content->layout = root.children;
				ctx->content->layout->parent = NULL;

				ctx->cb(ctx->content, true);
			}

			assert(ctx->n == NULL);

			free(ctx);
			return;
		}
	} while (true);
}


/* exported function documented in html/box_construct.h */
nserror
dom_to_box(dom_node *n,
	   html_content *c,
	   box_construct_complete_cb cb,
	   void **box_conversion_context)
{
	struct box_construct_ctx *ctx;

	assert(box_conversion_context != NULL);

	if (c->bctx == NULL) {
		/* create a context allocation for this box tree */
		c->bctx = talloc_zero(0, int);
		if (c->bctx == NULL) {
			return NSERROR_NOMEM;
		}
	}

	ctx = malloc(sizeof(*ctx));
	if (ctx == NULL) {
		return NSERROR_NOMEM;
	}

	ctx->content = c;
	ctx->n = dom_node_ref(n);
	ctx->root_box = NULL;
	ctx->cb = cb;
	ctx->bctx = c->bctx;

	*box_conversion_context = ctx;

	return guit->misc->schedule(0, (void *)convert_xml_to_box, ctx);
}

/* exported function documented in html/box_construct.h */
nserror
dom_to_box_now(dom_node *n,
	   html_content *c,
	       box_construct_complete_cb cb)
{
	struct box_construct_ctx *ctx;

	if (c->bctx == NULL) {
		/* create a context allocation for this box tree */
		c->bctx = talloc_zero(0, int);
		if (c->bctx == NULL) {
			return NSERROR_NOMEM;
		}
	}

	ctx = malloc(sizeof(*ctx));
	if (ctx == NULL) {
		return NSERROR_NOMEM;
	}

	ctx->content = c;
	ctx->n = dom_node_ref(n);
	ctx->root_box = NULL;
	ctx->cb = cb;
	ctx->bctx = c->bctx;

	convert_xml_to_box(ctx);
	return NSERROR_OK;
}


/* exported function documented in html/box_construct.h */
nserror cancel_dom_to_box(void *box_conversion_context)
{
	struct box_construct_ctx *ctx = box_conversion_context;
	nserror err;

	err = guit->misc->schedule(-1, (void *)convert_xml_to_box, ctx);
	if (err != NSERROR_OK) {
		return err;
	}

	dom_node_unref(ctx->n);
	free(ctx);

	return NSERROR_OK;
}


/* exported function documented in html/box_construct.h */
struct box *box_for_node(dom_node *n)
{
	return dom_script_box(n);
}

/* exported function documented in html/box_construct.h */
bool
box_extract_link(const html_content *content,
		 const dom_string *dsrel,
		 nsurl *base,
		 nsurl **result)
{
	char *s, *s1, *apos0 = 0, *apos1 = 0, *quot0 = 0, *quot1 = 0;
	unsigned int i, j, end;
	nserror error;
	const char *rel;

	rel = dom_string_data(dsrel);

	s1 = s = malloc(3 * strlen(rel) + 1);
	if (!s)
		return false;

	/* copy to s, removing white space and control characters */
	for (i = 0; rel[i] && ascii_is_space(rel[i]); i++)
		;
	for (end = strlen(rel);
	     (end != i) && ascii_is_space(rel[end - 1]);
	     end--)
		;
	for (j = 0; i != end; i++) {
		if ((unsigned char) rel[i] < 0x20) {
			; /* skip control characters */
		} else if (rel[i] == ' ') {
			s[j++] = '%';
			s[j++] = '2';
			s[j++] = '0';
		} else {
			s[j++] = rel[i];
		}
	}
	s[j] = 0;

	if (content->enable_scripting == false) {
		/* extract first quoted string out of "javascript:" link */
		if (strncmp(s, "javascript:", 11) == 0) {
			apos0 = strchr(s, '\'');
			if (apos0)
				apos1 = strchr(apos0 + 1, '\'');
			quot0 = strchr(s, '"');
			if (quot0)
				quot1 = strchr(quot0 + 1, '"');
			if (apos0 && apos1 &&
					(!quot0 || !quot1 || apos0 < quot0)) {
				*apos1 = 0;
				s1 = apos0 + 1;
			} else if (quot0 && quot1) {
				*quot1 = 0;
				s1 = quot0 + 1;
			}
		}
	}

	/* construct absolute URL */
	error = nsurl_join(base, s1, result);
	free(s);
	if (error != NSERROR_OK) {
		*result = NULL;
		return false;
	}

	return true;
}
