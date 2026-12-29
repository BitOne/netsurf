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
 * Shaping of text: from characters to the glyphs of one font. This is the
 * only file that knows HarfBuzz.
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <hb.h>
#include <hb-ot.h>

#include "utils/utils.h"
#include "netsurf/plot_style.h"

#include "framebuffer/font_shape.h"

/** Largest number of features that a style can set */
#define FEATURE_MAX 64

/** A font for shaping. */
struct shape_font {
	hb_font_t *font; /**< the font of HarfBuzz */
	const struct shape_calls *calls; /**< what gives its data */
	void *pw; /**< data for these functions */
	const struct plot_font_details *rule; /**< settings of its rule */
	int size; /**< size that the font has now */
	bool plain; /**< it has no rules */
	/** Settings that the answer of shape_font_uses_space() is for */
	const struct plot_font_details *asked;
	bool has_asked; /**< there is an answer */
	bool uses_space; /**< the answer */
};

/** The text that is shaped, kept for the next one */
static hb_buffer_t *buffer;

/** The last glyphs */
static struct shape_glyph *glyphs;
static unsigned int glyphs_size;

/** What gives data to all fonts */
static hb_font_funcs_t *funcs;

/** Get a table of a font. */
static hb_blob_t *get_table(hb_face_t *face, hb_tag_t tag, void *pw)
{
	struct shape_font *font = pw;
	size_t size = 0;
	uint8_t *data = font->calls->table(font->pw, tag, &size);

	(void) face;
	if (data == NULL)
		return NULL;
	return hb_blob_create((const char *) data, size,
			HB_MEMORY_MODE_WRITABLE, data, free);
}

/** Get the glyph of a character. */
static hb_bool_t get_glyph(hb_font_t *hb, void *pw, hb_codepoint_t c,
		hb_codepoint_t *glyph, void *user)
{
	struct shape_font *font = pw;

	(void) hb;
	(void) user;
	*glyph = font->calls->glyph(font->pw, c, 0);
	return *glyph != 0;
}

/** Get the glyph of a character with a variation selector. */
static hb_bool_t get_variant(hb_font_t *hb, void *pw, hb_codepoint_t c,
		hb_codepoint_t selector, hb_codepoint_t *glyph, void *user)
{
	struct shape_font *font = pw;

	(void) hb;
	(void) user;
	*glyph = font->calls->glyph(font->pw, c, selector);
	return *glyph != 0;
}

/** Get the width of a glyph. */
static hb_position_t get_width(hb_font_t *hb, void *pw, hb_codepoint_t glyph,
		void *user)
{
	struct shape_font *font = pw;

	(void) hb;
	(void) user;
	return font->calls->width(font->pw, glyph) * 64;
}

/** Get the box of a glyph. */
static hb_bool_t get_box(hb_font_t *hb, void *pw, hb_codepoint_t glyph,
		hb_glyph_extents_t *extents, void *user)
{
	struct shape_font *font = pw;
	int box[4];

	(void) hb;
	(void) user;
	if (font->calls->box(font->pw, glyph, box) == false)
		return false;
	extents->x_bearing = box[0] * 64;
	extents->y_bearing = box[1] * 64;
	extents->width = box[2] * 64;
	extents->height = -box[3] * 64;
	return true;
}

/** Make what all fonts share. */
static bool make_shared(void)
{
	if (buffer != NULL)
		return true;
	buffer = hb_buffer_create();
	funcs = hb_font_funcs_create();
	if (hb_buffer_allocation_successful(buffer) == false ||
			funcs == hb_font_funcs_get_empty()) {
		hb_buffer_destroy(buffer);
		buffer = NULL;
		return false;
	}
	hb_buffer_set_flags(buffer,
			HB_BUFFER_FLAG_REMOVE_DEFAULT_IGNORABLES);
	hb_font_funcs_set_nominal_glyph_func(funcs, get_glyph, NULL, NULL);
	hb_font_funcs_set_variation_glyph_func(funcs, get_variant, NULL,
			NULL);
	hb_font_funcs_set_glyph_h_advance_func(funcs, get_width, NULL, NULL);
	hb_font_funcs_set_glyph_extents_func(funcs, get_box, NULL, NULL);
	return true;
}

/* exported interface documented in framebuffer/font_shape.h */
uint32_t shape_script(uint32_t c)
{
	hb_script_t script;

	if (c < 0x80)
		return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ?
				(uint32_t) HB_SCRIPT_LATIN :
				SHAPE_SCRIPT_COMMON;
	script = hb_unicode_script(hb_unicode_funcs_get_default(), c);
	if (script == HB_SCRIPT_COMMON || script == HB_SCRIPT_INHERITED ||
			script == HB_SCRIPT_UNKNOWN)
		return SHAPE_SCRIPT_COMMON;
	return script;
}

/* exported interface documented in framebuffer/font_shape.h */
uint32_t shape_compose(uint32_t a, uint32_t b)
{
	hb_codepoint_t both;

	return hb_unicode_compose(hb_unicode_funcs_get_default(), a, b, &both)
			? both : 0;
}

/* exported interface documented in framebuffer/font_shape.h */
bool shape_script_is_simple(uint32_t script)
{
	switch (script) {
	case SHAPE_SCRIPT_COMMON:
	case HB_SCRIPT_LATIN:
	case HB_SCRIPT_GREEK:
	case HB_SCRIPT_CYRILLIC:
	case HB_SCRIPT_ARMENIAN:
	case HB_SCRIPT_GEORGIAN:
	case HB_SCRIPT_HAN:
	case HB_SCRIPT_HIRAGANA:
	case HB_SCRIPT_KATAKANA:
	case HB_SCRIPT_BOPOMOFO:
		return true;
	default:
		return false;
	}
}

/* exported interface documented in framebuffer/font_shape.h */
uint32_t shape_mirror(uint32_t c)
{
	return hb_unicode_mirroring(hb_unicode_funcs_get_default(), c);
}

/* exported interface documented in framebuffer/font_shape.h */
bool shape_script_is_rtl(uint32_t script)
{
	return script != SHAPE_SCRIPT_COMMON &&
			hb_script_get_horizontal_direction(script) ==
			HB_DIRECTION_RTL;
}

/** Whether a font has a table that is not empty. */
static bool has_table(hb_face_t *face, hb_tag_t tag)
{
	hb_blob_t *blob = hb_face_reference_table(face, tag);
	bool found = hb_blob_get_length(blob) > 0;

	hb_blob_destroy(blob);
	return found;
}

/* exported interface documented in framebuffer/font_shape.h */
struct shape_font *shape_font_new(const struct shape_calls *calls, void *pw,
		const struct plot_font_details *rule)
{
	struct shape_font *font;
	hb_face_t *face;

	if (make_shared() == false)
		return NULL;
	font = calloc(1, sizeof(*font));
	if (font == NULL)
		return NULL;
	font->calls = calls;
	font->pw = pw;
	font->rule = rule;
	face = hb_face_create_for_tables(get_table, font, NULL);
	font->font = hb_font_create(face);
	font->plain = hb_ot_layout_has_substitution(face) == false &&
			hb_ot_layout_has_positioning(face) == false &&
			has_table(face, HB_TAG('k', 'e', 'r', 'n')) == false;
	hb_face_destroy(face);
	if (font->font == hb_font_get_empty()) {
		free(font);
		return NULL;
	}
	hb_font_set_funcs(font->font, funcs, font, NULL);
	return font;
}

/* exported interface documented in framebuffer/font_shape.h */
void shape_font_free(struct shape_font *font)
{
	if (font == NULL)
		return;
	hb_font_destroy(font->font);
	free(font);
}

/* exported interface documented in framebuffer/font_shape.h */
void shape_font_set_axes(struct shape_font *font, const float *values,
		unsigned int count)
{
	hb_font_set_var_coords_design(font->font, values, count);
}

/* exported interface documented in framebuffer/font_shape.h */
bool shape_font_is_plain(const struct shape_font *font)
{
	return font->plain;
}

/** Tell if the rules of some features look at a glyph. */
static bool looks_at(hb_face_t *face, hb_tag_t table,
		const hb_tag_t *features, uint32_t glyph)
{
	hb_set_t *lookups = hb_set_create(), *found = hb_set_create();
	hb_codepoint_t lookup = HB_SET_VALUE_INVALID;
	bool uses = false;

	hb_ot_layout_collect_lookups(face, table, NULL, NULL, features,
			lookups);
	while (uses == false && hb_set_next(lookups, &lookup)) {
		hb_ot_layout_lookup_collect_glyphs(face, table, lookup, found,
				found, found, NULL);
		uses = hb_set_has(found, glyph);
	}
	hb_set_destroy(lookups);
	hb_set_destroy(found);
	return uses;
}

/* exported interface documented in framebuffer/font_shape.h */
bool shape_font_uses_space(struct shape_font *font, uint32_t space,
		const struct plot_font_details *details)
{
	hb_tag_t features[FEATURE_MAX + 8] = { HB_TAG('l', 'i', 'g', 'a'),
		HB_TAG('c', 'l', 'i', 'g'), HB_TAG('c', 'a', 'l', 't'),
		HB_TAG('c', 'c', 'm', 'p'), HB_TAG('l', 'o', 'c', 'l'),
		HB_TAG('r', 'l', 'i', 'g') };
	unsigned int count = 6, i;
	hb_face_t *face = hb_font_get_face(font->font);

	if (font->plain || space == 0)
		return false;
	if (font->has_asked && font->asked == details)
		return font->uses_space;
	if (details != NULL && details->kerning)
		features[count++] = HB_TAG('k', 'e', 'r', 'n');
	for (i = 0; details != NULL && i < details->feature_count &&
			count < NOF_ELEMENTS(features) - 1; i++)
		if (details->features[i].value != 0)
			features[count++] = details->features[i].tag;
	for (i = 0; font->rule != NULL && i < font->rule->feature_count &&
			count < NOF_ELEMENTS(features) - 1; i++)
		if (font->rule->features[i].value != 0)
			features[count++] = font->rule->features[i].tag;
	features[count] = HB_TAG_NONE;
	font->uses_space = looks_at(face, HB_OT_TAG_GSUB, features, space) ||
			looks_at(face, HB_OT_TAG_GPOS, features, space);
	font->asked = details;
	font->has_asked = true;
	return font->uses_space;
}

/** Whether a font has a feature that changes glyphs, for Latin text. */
static bool has_feature(struct shape_font *font, uint32_t tag)
{
	hb_face_t *face = hb_font_get_face(font->font);
	hb_tag_t tags[4];
	unsigned int count = 4, index, feature;

	if (font->plain)
		return false;
	hb_ot_tags_from_script_and_language(HB_SCRIPT_LATIN,
			HB_LANGUAGE_INVALID, &count, tags, NULL, NULL);
	hb_ot_layout_table_select_script(face, HB_OT_TAG_GSUB, count, tags,
			&index, NULL);
	return hb_ot_layout_language_find_feature(face, HB_OT_TAG_GSUB, index,
			HB_OT_LAYOUT_DEFAULT_LANGUAGE_INDEX, tag, &feature);
}

/** List the features for small capitals. Returns their number. */
static int caps_features(struct shape_font *font, int caps, hb_tag_t tags[2])
{
	bool petite = caps == PLOT_FONT_CAPS_PETITE ||
			caps == PLOT_FONT_CAPS_ALL_PETITE;

	if (petite && has_feature(font, HB_TAG('p', 'c', 'a', 'p')) == false)
		petite = false;
	tags[0] = petite ? HB_TAG('p', 'c', 'a', 'p') :
			HB_TAG('s', 'm', 'c', 'p');
	tags[1] = petite ? HB_TAG('c', '2', 'p', 'c') :
			HB_TAG('c', '2', 's', 'c');
	switch (caps) {
	case PLOT_FONT_CAPS_NONE:
		return 0;
	case PLOT_FONT_CAPS_UNICASE:
		tags[0] = HB_TAG('u', 'n', 'i', 'c');
		return 1;
	case PLOT_FONT_CAPS_TITLING:
		tags[0] = HB_TAG('t', 'i', 't', 'l');
		return 1;
	case PLOT_FONT_CAPS_ALL_SMALL:
	case PLOT_FONT_CAPS_ALL_PETITE:
		return 2;
	default:
		return 1;
	}
}

/* exported interface documented in framebuffer/font_shape.h */
bool shape_font_has_caps(struct shape_font *font, int caps)
{
	hb_tag_t tags[2];
	int count = caps_features(font, caps, tags);

	return has_feature(font, tags[0]) &&
			(count < 2 || has_feature(font, tags[1]));
}

/** Get the feature for raised letters. */
static hb_tag_t position_feature(int position)
{
	return position == PLOT_FONT_POSITION_SUB ? HB_TAG('s', 'u', 'b', 's')
			: HB_TAG('s', 'u', 'p', 's');
}

/* exported interface documented in framebuffer/font_shape.h */
bool shape_font_has_position(struct shape_font *font, int position)
{
	return has_feature(font, position_feature(position));
}

/** Add a feature for the whole text. */
static void add_feature(hb_feature_t *list, unsigned int *count, hb_tag_t tag,
		uint32_t value)
{
	if (*count == FEATURE_MAX)
		return;
	list[*count] = (hb_feature_t) { .tag = tag, .value = value,
			.start = HB_FEATURE_GLOBAL_START,
			.end = HB_FEATURE_GLOBAL_END };
	(*count)++;
}

/** Add some settings of a style that are for the family of a text. */
static void add_settings(hb_feature_t *list, unsigned int *count,
		const struct shape_text *text,
		const struct plot_font_details *details, unsigned int from,
		unsigned int to)
{
	const struct plot_font_setting *set;
	bool same;

	for (; from < to; from++) {
		set = &details->features[from];
		if (set->family != NULL && (text->family == NULL ||
				lwc_string_caseless_isequal(set->family,
				(lwc_string *) text->family, &same) !=
				lwc_error_ok || same == false))
			continue;
		add_feature(list, count, set->tag, set->value);
	}
}

/** List the features for a text. */
static unsigned int list_features(struct shape_font *font,
		const struct shape_text *text, hb_feature_t *list)
{
	const struct plot_font_details *details = text->details;
	unsigned int count = 0;
	hb_tag_t tags[2];
	int i, n;

	if (font->rule != NULL)
		add_settings(list, &count, text, font->rule, 0,
				font->rule->feature_count);
	if (details != NULL) {
		add_settings(list, &count, text, details, 0,
				details->late_features);
		n = text->tiny ? 0 : caps_features(font, details->caps, tags);
		for (i = 0; i < n; i++)
			add_feature(list, &count, tags[i], 1);
		if (details->position != PLOT_FONT_POSITION_NORMAL &&
				text->tiny == false)
			add_feature(list, &count, position_feature(
					details->position), 1);
	}
	if (text->spaced) {
		add_feature(list, &count, HB_TAG('l', 'i', 'g', 'a'), 0);
		add_feature(list, &count, HB_TAG('c', 'l', 'i', 'g'), 0);
	}
	if (details != NULL)
		add_settings(list, &count, text, details,
				details->late_features,
				details->feature_count);
	return count;
}

/** Tell which language a text has. */
static hb_language_t find_language(const struct plot_font_details *details,
		const struct plot_font_details *rule)
{
	char name[32];

	if (rule != NULL && rule->system != NULL && (details == NULL ||
			details->system == NULL))
		details = rule;
	if (details == NULL)
		return hb_language_from_string("en", -1);
	if (details->system != NULL) {
		snprintf(name, sizeof(name), "x-hbot-%02x%02x%02x%02x",
				(uint8_t) details->system[0],
				(uint8_t) details->system[1],
				(uint8_t) details->system[2],
				(uint8_t) details->system[3]);
		return hb_language_from_string(name, -1);
	}
	return hb_language_from_string(details->language != NULL ?
			details->language : "en", -1);
}

/* exported interface documented in framebuffer/font_shape.h */
const struct shape_glyph *shape_run(struct shape_font *font,
		const struct shape_text *text, unsigned int *count)
{
	hb_script_t script = text->script == SHAPE_SCRIPT_COMMON ?
			HB_SCRIPT_LATIN : (hb_script_t) text->script;
	hb_feature_t features[FEATURE_MAX];
	const hb_glyph_position_t *place;
	const hb_glyph_info_t *info;
	struct shape_glyph *more;
	unsigned int i;

	if (font->size != text->size) {
		hb_font_set_scale(font->font, text->size, text->size);
		font->size = text->size;
	}
	hb_buffer_clear_contents(buffer);
	hb_buffer_add_codepoints(buffer, text->text, text->length, 0,
			text->length);
	hb_buffer_set_direction(buffer, text->rtl ? HB_DIRECTION_RTL :
			HB_DIRECTION_LTR);
	hb_buffer_set_script(buffer, script);
	hb_buffer_set_language(buffer, find_language(text->details,
			font->rule));
	hb_shape(font->font, buffer, features, list_features(font, text,
			features));
	info = hb_buffer_get_glyph_infos(buffer, count);
	place = hb_buffer_get_glyph_positions(buffer, count);
	if (*count > glyphs_size) {
		more = realloc(glyphs, *count * 2 * sizeof(*glyphs));
		if (more == NULL)
			return NULL;
		glyphs = more;
		glyphs_size = *count * 2;
	}
	for (i = 0; i < *count; i++) {
		glyphs[i].glyph = info[i].codepoint;
		glyphs[i].from = info[i].cluster;
		glyphs[i].width = place[i].x_advance;
		glyphs[i].x = place[i].x_offset;
		glyphs[i].y = place[i].y_offset;
	}
	return glyphs;
}
