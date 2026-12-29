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

#include <stdlib.h>
#include <string.h>
#include <libcss/font_face.h>
#include <libcss/select.h>

#include "utils/errors.h"
#include "utils/nsurl.h"
#include "utils/utf8.h"
#include "utils/utils.h"
#include "netsurf/layout.h"
#include "netsurf/plot_style.h"
#include "content/llcache.h"
#include "content/hlcache.h"
#include "desktop/gui_internal.h"

#include "html/private.h"
#include "html/font.h"
#include "html/font_details.h"
#include "html/fonts.h"
#include "html/layout_text.h"
#include "html/styles.h"
#include "html/rebuild.h"

/** A font that a page asked for, one per \@font-face rule. */
struct html_font {
	struct html_font *next;
	struct html_content *c;
	/** What the font is for */
	struct plot_font_face face;
	/** Addresses to try, the best one first */
	lwc_string **sources;
	uint32_t source_count;
	uint32_t next_source;
	/** One handle per address that was tried */
	llcache_handle **handles;
	/** Last selection context that had the font */
	unsigned int selection;
	/** Some text needs the font */
	bool wanted;
	/** The front end has the font */
	bool ready;
	/** The font is on its way */
	bool loading;
	/** The load event of the page waits for the font */
	bool awaited;
};

/** The fonts for a family, a weight and a slant that a page uses. */
struct html_font_want {
	struct html_font_want *next;
	lwc_string *family;
	struct plot_font_want what;
	/** Number of the selection context that was searched */
	unsigned int selection;
	/** The fonts that fit best */
	struct html_font **fonts;
	uint32_t count;
	/** Number of fonts that no text needed yet */
	uint32_t unused;
	/** One of the fonts has the space */
	bool space;
};

static void try_source(struct html_font *font);

/** Let the load event of the page go on if it waits for a font. */
static void stop_waiting(struct html_font *font)
{
	font->loading = false;
	if (font->awaited == false)
		return;
	font->awaited = false;
	font->c->base.active--;
	if (font->c->base.status == CONTENT_STATUS_READY)
		html_proceed_to_done(font->c);
}

/** Number of fonts that have arrived */
static uint32_t fonts_serial;

/* exported function documented in html/fonts.h */
uint32_t html_fonts_serial(void)
{
	return fonts_serial;
}

/** Give the data of a font that has arrived to the front end. */
static nserror font_event(llcache_handle *handle, const llcache_event *event,
		void *pw)
{
	struct html_font *font = pw;
	const uint8_t *data;
	size_t size;

	switch (event->type) {
	case LLCACHE_EVENT_DONE:
		data = llcache_handle_get_source_data(handle, &size);
		if (data != NULL && guit->layout->add_font(&font->face, data,
				size) == NSERROR_OK) {
			font->ready = true;
			font->c->drop_boxes = true;
			css_select_forget();
			fonts_serial++;
			html_font_arrived(font->c);
			html_dirty(font->c);
			stop_waiting(font);
		} else {
			try_source(font);
		}
		break;
	case LLCACHE_EVENT_ERROR:
		try_source(font);
		break;
	default:
		break;
	}
	return NSERROR_OK;
}

/** Fetch the next address of a font. */
static void try_source(struct html_font *font)
{
	nsurl *url;
	uint32_t i;
	nserror res;

	while (font->next_source < font->source_count) {
		i = font->next_source++;
		if (nsurl_create(lwc_string_data(font->sources[i]), &url) !=
				NSERROR_OK)
			continue;
		res = llcache_handle_retrieve(url, 0, font->c->base_url, NULL,
				font_event, font, &font->handles[i]);
		nsurl_unref(url);
		if (res == NSERROR_OK)
			return;
		font->handles[i] = NULL;
	}
	stop_waiting(font);
}

/** Let the load event of the page wait for a font. */
static void await(struct html_font *font)
{
	if (font->awaited || font->loading == false)
		return;
	font->awaited = true;
	font->c->base.active++;
}

/** List the addresses of a font face that can be used. */
static void list_sources(struct html_font *font, const css_font_face *face)
{
	const css_font_face_src *src;
	lwc_string *location;
	uint32_t count = 0, i;

	css_font_face_count_srcs(face, &count);
	font->sources = calloc(count, sizeof(*font->sources));
	font->handles = calloc(count, sizeof(*font->handles));
	if (font->sources == NULL || font->handles == NULL)
		return;
	for (i = 0; i < count; i++) {
		css_font_face_format format;

		if (css_font_face_get_src(face, i, &src) != CSS_OK ||
				css_font_face_src_location_type(src) !=
				CSS_FONT_FACE_LOCATION_TYPE_URI)
			continue;
		format = css_font_face_src_format(src);
		if (format == CSS_FONT_FACE_FORMAT_EMBEDDED_OPENTYPE ||
				format == CSS_FONT_FACE_FORMAT_SVG)
			continue;
		if (css_font_face_src_get_location(src, &location) == CSS_OK &&
				location != NULL)
			font->sources[font->source_count++] =
					lwc_string_ref(location);
	}
}

/** Describe what a font face is for. The text and the ranges are not copied. */
static void describe(const css_font_face *from, int order,
		struct plot_font_face *face)
{
	const css_font_face_details *d = css_font_face_get_details(from);
	uint8_t slant = css_font_face_font_style(from);
	uint32_t count;

	face->weight_min = plot_font_weight(d->weights[0]);
	face->weight_max = plot_font_weight(d->weights[1]);
	face->any_weight = d->weights_set == false;
	face->italic = slant == CSS_FONT_STYLE_ITALIC;
	face->angle_min = face->angle_max = 0;
	if (slant == CSS_FONT_STYLE_OBLIQUE) {
		face->angle_min = FIXTOFLT(d->angles[0]);
		face->angle_max = FIXTOFLT(d->angles[1]);
	}
	face->width_min = FIXTOFLT(d->widths[0]);
	face->width_max = FIXTOFLT(d->widths[1]);
	face->any_width = d->widths_set == false;
	face->any_angle = d->slant_set == false;
	face->size_adjust = FIXTOFLT(d->size_adjust);
	face->ascent = FIXTOFLT(d->ascent);
	face->descent = FIXTOFLT(d->descent);
	face->line_gap = FIXTOFLT(d->line_gap);
	face->details = font_details_of_face(d);
	face->ranges = css_font_face_ranges(from, &count);
	face->range_count = count;
	face->order = order;
}

/** Tell if the ranges of a font have a character. */
static bool has_character(const struct plot_font_face *face, uint32_t c)
{
	size_t i;

	for (i = 0; i < face->range_count; i++)
		if (c >= face->ranges[2 * i] && c <= face->ranges[2 * i + 1])
			return true;
	return face->range_count == 0;
}

/** Free a font of a page. */
static void free_font(struct html_font *font)
{
	uint32_t i;

	for (i = 0; i < font->source_count; i++) {
		if (font->handles[i] != NULL)
			llcache_handle_release(font->handles[i]);
		lwc_string_unref(font->sources[i]);
	}
	free(font->sources);
	free(font->handles);
	free((void *) font->face.ranges);
	lwc_string_unref(font->face.family);
	free(font);
}

/** Tell if two fonts come from the same rule. */
static bool is_same(const struct html_font *a, const struct html_font *b)
{
	uint32_t i;
	bool same;

	if (lwc_string_caseless_isequal(a->face.family, b->face.family,
			&same) != lwc_error_ok || same == false ||
			a->face.weight_min != b->face.weight_min ||
			a->face.weight_max != b->face.weight_max ||
			a->face.italic != b->face.italic ||
			a->face.angle_min != b->face.angle_min ||
			a->face.angle_max != b->face.angle_max ||
			a->face.width_min != b->face.width_min ||
			a->face.width_max != b->face.width_max ||
			a->face.size_adjust != b->face.size_adjust ||
			a->face.ascent != b->face.ascent ||
			a->face.descent != b->face.descent ||
			a->face.line_gap != b->face.line_gap ||
			a->face.details != b->face.details ||
			a->source_count != b->source_count ||
			a->face.range_count != b->face.range_count)
		return false;
	for (i = 0; i < a->source_count; i++)
		if (a->sources[i] != b->sources[i])
			return false;
	return a->face.range_count == 0 || memcmp(a->face.ranges,
			b->face.ranges, a->face.range_count * 2 *
			sizeof(*a->face.ranges)) == 0;
}

/**
 * Get the font of a page for a font face, a new one if needed.
 *
 * \param c       the page
 * \param family  name of the family
 * \param from    the font face
 * \param what    what the face is for
 * \return the font, or NULL if it has no address or on memory exhaustion
 */
static struct html_font *get_font(html_content *c, lwc_string *family,
		const css_font_face *from, const struct plot_font_face *what)
{
	struct html_font *font = calloc(1, sizeof(*font)), *old;
	size_t size = what->range_count * 2 * sizeof(*what->ranges);
	uint32_t *ranges = NULL;

	if (font == NULL)
		return NULL;
	font->c = c;
	font->face = *what;
	font->face.owner = font;
	font->face.document = &c->unit_len_ctx;
	font->face.family = lwc_string_ref(family);
	font->face.ranges = NULL;
	if (size > 0) {
		ranges = malloc(size);
		if (ranges == NULL) {
			free_font(font);
			return NULL;
		}
		memcpy(ranges, what->ranges, size);
		font->face.ranges = ranges;
	}
	list_sources(font, from);
	if (font->source_count == 0) {
		free_font(font);
		return NULL;
	}
	for (old = c->fonts; old != NULL; old = old->next) {
		if (is_same(old, font)) {
			free_font(font);
			return old;
		}
	}
	font->next = c->fonts;
	c->fonts = font;
	return font;
}

/** Let go of the fonts of a family that no style sheet has any more. */
static void drop_fonts(html_content *c, lwc_string *family)
{
	struct html_font *font;
	uint32_t i;
	bool same;

	for (font = c->fonts; font != NULL; font = font->next) {
		if (font->wanted == false || font->selection ==
				c->selections || lwc_string_caseless_isequal(
				font->face.family, family, &same) !=
				lwc_error_ok || same == false)
			continue;
		if (font->ready) {
			guit->layout->remove_fonts(font->face.document, font);
			c->drop_boxes = true;
		}
		for (i = 0; i < font->source_count; i++) {
			if (font->handles[i] != NULL)
				llcache_handle_release(font->handles[i]);
			font->handles[i] = NULL;
		}
		font->next_source = 0;
		font->wanted = font->ready = false;
		stop_waiting(font);
	}
}

/** Look for the fonts that fit best in the style sheets of the page. */
static void find_fonts(html_content *c, struct html_font_want *want)
{
	css_select_font_faces_results *results = NULL;
	struct plot_font_face what = { 0 };
	struct html_font *font;
	int64_t best = INT64_MAX;
	uint32_t i;

	want->selection = c->selections;
	want->count = want->unused = 0;
	want->space = false;
	if (css_select_font_faces(c->select_ctx, &c->media, &c->unit_len_ctx,
			want->family, &results) != CSS_OK || results == NULL) {
		drop_fonts(c, want->family);
		return;
	}
	free(want->fonts);
	want->fonts = calloc(results->n_font_faces, sizeof(*want->fonts));
	for (i = 0; i < results->n_font_faces; i++) {
		describe(results->font_faces[i], i, &what);
		best = min(best, plot_font_misfit(&what, &want->what));
	}
	for (i = 0; want->fonts != NULL && i < results->n_font_faces; i++) {
		describe(results->font_faces[i], i, &what);
		font = get_font(c, want->family, results->font_faces[i],
				&what);
		if (font == NULL)
			continue;
		font->selection = c->selections;
		if (plot_font_misfit(&what, &want->what) != best)
			continue;
		want->fonts[want->count++] = font;
		want->space |= has_character(&what, ' ');
		if (font->wanted == false)
			want->unused++;
	}
	css_select_font_faces_results_destroy(results);
	drop_fonts(c, want->family);
}

/**
 * Tell if a font is for some character of a text.
 *
 * \param face    the font
 * \param text    the text
 * \param length  length of the text
 * \param first   no font before has the space: the measures come from this one
 * \param spaces  the spaces of the text are kept
 */
static bool covers(const struct plot_font_face *face, const char *text,
		size_t length, bool first, bool spaces)
{
	uint32_t c;
	size_t i = 0;

	while (i < length) {
		c = utf8_to_ucs4(text + i, length - i);
		i = utf8_next(text, length, i);
		if (c < ' ' || (c == ' ' && spaces == false))
			continue;
		if (has_character(face, c) || (first && has_character(face,
				' ')))
			return true;
	}
	return false;
}

/** Fetch the fonts that a text needs. The parameters are those of covers(). */
static void fetch_fonts(html_content *c, struct html_font_want *want,
		const char *text, size_t length, bool first, bool spaces)
{
	struct html_font *font;
	uint32_t i;

	want->unused = 0;
	for (i = 0; i < want->count; i++) {
		font = want->fonts[i];
		if (font->wanted)
			continue;
		if (covers(&font->face, text, length, first,
				spaces) == false) {
			want->unused++;
			continue;
		}
		font->wanted = font->loading = true;
		try_source(font);
		if (c->base.status == CONTENT_STATUS_READY)
			await(font);
	}
}

/* exported function documented in html/fonts.h */
void html_fonts_want(struct html_content *c, const css_computed_style *style,
		const char *text, size_t length)
{
	uint8_t slant = css_computed_font_style(style);
	lwc_string **families = NULL;
	struct html_font_want *want;
	struct plot_font_want what;
	bool first = true;

	if (guit->layout->add_font == NULL || c->select_ctx == NULL)
		return;
	if (text == NULL) {
		text = "a0.";
		length = 3;
	}
	css_computed_font_family(style, &families);
	if (families == NULL || *families == NULL)
		return;
	plot_font_wanted(plot_font_weight(css_computed_font_weight(style)),
			slant == CSS_FONT_STYLE_ITALIC ? FONTF_ITALIC :
			slant == CSS_FONT_STYLE_OBLIQUE ? FONTF_OBLIQUE :
			FONTF_NONE, slant == CSS_FONT_STYLE_NORMAL &&
			css_computed_font_stretch(style) == NULL ? NULL :
			font_details(style, &c->unit_len_ctx), &what);
	for (; families != NULL && *families != NULL; families++) {
		for (want = c->font_wants; want != NULL; want = want->next)
			if (want->family == *families &&
					want->what.weight == what.weight &&
					want->what.italic == what.italic &&
					want->what.angle == what.angle &&
					want->what.width == what.width)
				break;
		if (want == NULL) {
			want = calloc(1, sizeof(*want));
			if (want == NULL)
				return;
			want->family = lwc_string_ref(*families);
			want->what = what;
			want->next = c->font_wants;
			c->font_wants = want;
			find_fonts(c, want);
		} else if (want->selection != c->selections) {
			find_fonts(c, want);
		}
		if (want->unused > 0)
			fetch_fonts(c, want, text, length, first,
					layout_keeps_spaces(style));
		first = first && want->space == false;
	}
}

/* exported function documented in html/fonts.h */
void html_fonts_recheck(struct html_content *c)
{
	struct html_font_want *want;
	uint32_t count, unused;

	for (want = c->font_wants; want != NULL; want = want->next) {
		if (want->selection == c->selections)
			continue;
		count = want->count;
		unused = want->unused;
		find_fonts(c, want);
		if (want->count != count || want->unused != unused)
			c->drop_boxes = true;
	}
}

/* exported function documented in html/fonts.h */
int html_fonts_state(const struct html_content *c, const char *url)
{
	const struct html_font *font;
	uint32_t i;

	for (font = c->fonts; font != NULL; font = font->next)
		for (i = 0; font->wanted && i < font->source_count; i++)
			if (strcmp(lwc_string_data(font->sources[i]), url) ==
					0)
				return font->loading ? 1 : font->ready ? 2 : 3;
	return 0;
}

/* exported function documented in html/fonts.h */
bool html_fonts_loading(const struct html_content *c)
{
	const struct html_font *font;

	for (font = c->fonts; font != NULL; font = font->next)
		if (font->loading)
			return true;
	return false;
}

/* exported function documented in html/fonts.h */
void html_fonts_await(struct html_content *c)
{
	struct html_font *font;

	for (font = c->fonts; font != NULL; font = font->next)
		await(font);
}

/* exported function documented in html/fonts.h */
void html_fonts_stop(struct html_content *c)
{
	struct html_font *font;

	for (font = c->fonts; font != NULL; font = font->next) {
		if (font->awaited)
			c->base.active--;
		font->awaited = false;
	}
}

/* exported function documented in html/fonts.h */
void html_fonts_free(struct html_content *c)
{
	struct html_font_want *want;
	struct html_font *font;

	if (guit->layout->remove_fonts != NULL)
		guit->layout->remove_fonts(&c->unit_len_ctx, NULL);
	font_details_forget(&c->unit_len_ctx);
	while ((want = c->font_wants) != NULL) {
		c->font_wants = want->next;
		lwc_string_unref(want->family);
		free(want->fonts);
		free(want);
	}
	while ((font = c->fonts) != NULL) {
		c->fonts = font->next;
		free_font(font);
	}
}
