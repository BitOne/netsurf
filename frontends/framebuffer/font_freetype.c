/*
 * Copyright 2005 James Bursa <bursa@users.sourceforge.net>
 *           2008 Vincent Sanders <vince@simtec.co.uk>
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

#include <sys/param.h>
#include <assert.h>
#include <math.h>

#include <ft2build.h>
#include FT_CACHE_H

#include "netsurf/inttypes.h"
#include "utils/filepath.h"
#include "utils/linebreak.h"
#include "utils/utf8.h"
#include FT_MULTIPLE_MASTERS_H
#include FT_TRUETYPE_TABLES_H
#include FT_MODULE_H
#include FT_OUTLINE_H

#include "utils/log.h"
#include "utils/nsoption.h"
#include "netsurf/utf8.h"
#include "netsurf/layout.h"
#include "netsurf/browser.h"
#include "netsurf/plot_style.h"
#include "netsurf/plotters.h"

#include "framebuffer/gui.h"
#include "framebuffer/font.h"
#include "framebuffer/font_private.h"
#include "framebuffer/font_shape.h"
#include "framebuffer/findfile.h"

/* glyph cache minimum size */
#define CACHE_MIN_SIZE (100 * 1024)

static FT_Library library; 
static FTC_Manager ft_cmanager;
static FTC_CMapCache ft_cmap_cache ;
static FTC_ImageCache ft_image_cache;

int ft_load_type;

/** An axis of a variable font. */
struct font_axis {
	uint32_t tag; /**< its name */
	float least; /**< smallest value */
	float normal; /**< value if there is no other */
	float most; /**< largest value */
};

/** A font that belongs to a page. */
struct page_font {
	struct page_font *next;
	struct plot_font_face face; /**< what the font is for */
	const uint8_t *data; /**< the file */
	size_t size; /**< size of the file */
	uint8_t *unpacked; /**< memory of the file if it was compressed */
	struct font_axis *axes; /**< axes of a variable font */
	int axis_count; /**< number of axes */
	struct fb_faceid_s *used; /**< what is made from it */
};

/** Most axes of a variable font */
#define AXIS_MAX 64

/** Fonts that belong to pages */
static struct page_font *page_fonts;

/** Fonts of the system with letters that are slanted here */
static fb_faceid_t *slanted_faces;

static void forget_choices(void);

enum fb_face_e {
	FB_FACE_SANS_SERIF = 0,
	FB_FACE_SANS_SERIF_BOLD,
	FB_FACE_SANS_SERIF_ITALIC,
	FB_FACE_SANS_SERIF_ITALIC_BOLD,
	FB_FACE_SERIF,
	FB_FACE_SERIF_BOLD,
	FB_FACE_SERIF_ITALIC,
	FB_FACE_SERIF_ITALIC_BOLD,
	FB_FACE_MONOSPACE,
	FB_FACE_MONOSPACE_BOLD,
	FB_FACE_CURSIVE,
	FB_FACE_FANTASY,
	FB_FACE_SYMBOLS,
	FB_FACE_EASTERN,
	FB_FACE_EMOJI,
	FB_FACE_COUNT
};

/* defines for accesing the faces */
#define FB_FACE_DEFAULT 0

static fb_faceid_t *fb_faces[FB_FACE_COUNT];

/** Set the axes of a variable font. */
static void set_design(FT_Face face, const struct fb_faceid_s *id)
{
	int count = id->font->axis_count, i;
	FT_Fixed *values = calloc(count, sizeof(*values));

	for (i = 0; values != NULL && i < count; i++)
		values[i] = id->axes[i] * 65536;
	if (values != NULL)
		FT_Set_Var_Design_Coordinates(face, count, values);
	free(values);
}

/**
 * map cache manager handle to face id
 */
static FT_Error
ft_face_requester(FTC_FaceID face_id,
		  FT_Library  library,
		  FT_Pointer request_data,
		  FT_Face *face )
{
        FT_Error error;
        fb_faceid_t *fb_face = (fb_faceid_t *)face_id;
        int cidx;

	FT_Matrix matrix = { 0x10000, fb_face->shear, 0, 0x10000 };

	if (fb_face->font != NULL)
		error = FT_New_Memory_Face(library, fb_face->font->data,
				fb_face->font->size, 0, face);
	else
		error = FT_New_Face(library, fb_face->fontfile,
				fb_face->index, face);
        if (error) {
                NSLOG(netsurf, INFO, "Could not find font (code %d)", error);
        } else {
		if (fb_face->axes != NULL)
			set_design(*face, fb_face);
		if (fb_face->shear != 0)
			FT_Set_Transform(*face, &matrix, NULL);

                error = FT_Select_Charmap(*face, FT_ENCODING_UNICODE);
                if (error) {
                        NSLOG(netsurf, INFO,
                              "Could not select charmap (code %d)", error);
                } else {
                        for (cidx = 0; cidx < (*face)->num_charmaps; cidx++) {
                                if ((*face)->charmap == (*face)->charmaps[cidx]) {
                                        fb_face->cidx = cidx;
                                        break;
                                }
                        }
                }
        }
        NSLOG(netsurf, INFO, "Loaded face from %s",
	      fb_face->fontfile != NULL ? fb_face->fontfile : "page");

        return error;
}

/**
 * create new framebuffer face and cause it to be loaded to check its ok
 */
static fb_faceid_t *
fb_new_face(const char *option, const char *resname, const char *fontname)
{
        fb_faceid_t *newf;
        FT_Error error;
        FT_Face aface;
	char buf[PATH_MAX];

        newf = calloc(1, sizeof(fb_faceid_t));
	if (newf == NULL)
		return NULL;
	newf->scale = 1;

        if (option != NULL) {
                newf->fontfile = strdup(option);
        } else {
		filepath_sfind(respaths, buf, fontname);
                newf->fontfile = strdup(buf);
        }

        error = FTC_Manager_LookupFace(ft_cmanager, (FTC_FaceID)newf, &aface);
        if (error) {
                NSLOG(netsurf, INFO, "Could not find font face %s (code %d)",
                      fontname, error);
                free(newf->fontfile);
                free(newf);
                newf = NULL;
        }

        return newf;
}

/* exported interface documented in framebuffer/font.h */
bool fb_font_init(void)
{
	FT_UInt latin = 1;
        FT_Error error;
        FT_ULong max_cache_size;
        FT_UInt max_faces = 48;
	fb_faceid_t *fb_face;

        /* freetype library initialise */
        error = FT_Init_FreeType( &library ); 
        if (error) {
                NSLOG(netsurf, INFO,
                      "Freetype could not initialised (code %d)", error);
                return false;
        }

	FT_Property_Set(library, "autofitter", "fallback-script", &latin);

        /* set the Glyph cache size up */
        max_cache_size = nsoption_int(fb_font_cachesize) * 1024; 

	if (max_cache_size < CACHE_MIN_SIZE) {
		max_cache_size = CACHE_MIN_SIZE;
	}

        /* cache manager initialise */
        error = FTC_Manager_New(library, 
                                max_faces, 
                                0, 
                                max_cache_size, 
                                ft_face_requester, 
                                NULL, 
                                &ft_cmanager);
        if (error) {
                NSLOG(netsurf, INFO,
                      "Freetype could not initialise cache manager (code %d)",
                      error);
                FT_Done_FreeType(library);
                return false;
        }

        error = FTC_CMapCache_New(ft_cmanager, &ft_cmap_cache);

        error = FTC_ImageCache_New(ft_cmanager, &ft_image_cache);

	/* need to obtain the generic font faces */

	/* Start with the sans serif font */
	fb_face = fb_new_face(nsoption_charp(fb_face_sans_serif),
			      "sans_serif.ttf",
			      NETSURF_FB_FONT_SANS_SERIF);
	if (fb_face == NULL) {
		/* The sans serif font is the default and must be found. */
                NSLOG(netsurf, INFO, "Could not find the default font");
                FTC_Manager_Done(ft_cmanager);
                FT_Done_FreeType(library);
                return false;
        } else {
		fb_faces[FB_FACE_SANS_SERIF] = fb_face;
	}

	/* Bold sans serif face */
	fb_face = fb_new_face(nsoption_charp(fb_face_sans_serif_bold),
                            "sans_serif_bold.ttf",
                            NETSURF_FB_FONT_SANS_SERIF_BOLD);
	if (fb_face == NULL) {
		/* seperate bold face unavailabe use the normal weight version */
		fb_faces[FB_FACE_SANS_SERIF_BOLD] = fb_faces[FB_FACE_SANS_SERIF];
	} else {
		fb_faces[FB_FACE_SANS_SERIF_BOLD] = fb_face;
	}

	/* Italic sans serif face */
	fb_face = fb_new_face(nsoption_charp(fb_face_sans_serif_italic),
			      "sans_serif_italic.ttf",
			      NETSURF_FB_FONT_SANS_SERIF_ITALIC);
	if (fb_face == NULL) {
		/* seperate italic face unavailabe use the normal weight version */
		fb_faces[FB_FACE_SANS_SERIF_ITALIC] = fb_faces[FB_FACE_SANS_SERIF];
	} else {
		fb_faces[FB_FACE_SANS_SERIF_ITALIC] = fb_face;
	}

	/* Bold italic sans serif face */
	fb_face = fb_new_face(nsoption_charp(fb_face_sans_serif_italic_bold), 
			      "sans_serif_italic_bold.ttf",
			      NETSURF_FB_FONT_SANS_SERIF_ITALIC_BOLD);
	if (fb_face == NULL) {
		/* seperate italic face unavailabe use the normal weight version */
		fb_faces[FB_FACE_SANS_SERIF_ITALIC_BOLD] = fb_faces[FB_FACE_SANS_SERIF];
	} else {
		fb_faces[FB_FACE_SANS_SERIF_ITALIC_BOLD] = fb_face;
	}

	/* serif face */
	fb_face = fb_new_face(nsoption_charp(fb_face_serif),
                            "serif.ttf",
			      NETSURF_FB_FONT_SERIF);
	if (fb_face == NULL) {
		/* serif face unavailabe use the default */
		fb_faces[FB_FACE_SERIF] = fb_faces[FB_FACE_SANS_SERIF];
	} else {
		fb_faces[FB_FACE_SERIF] = fb_face;
	}

	/* bold serif face*/
	fb_face = fb_new_face(nsoption_charp(fb_face_serif_bold),
			      "serif_bold.ttf",
			      NETSURF_FB_FONT_SERIF_BOLD);
	if (fb_face == NULL) {
		/* bold serif face unavailabe use the normal weight */
		fb_faces[FB_FACE_SERIF_BOLD] = fb_faces[FB_FACE_SERIF];
	} else {
		fb_faces[FB_FACE_SERIF_BOLD] = fb_face;
	}

	/* italic serif faces */
	fb_faces[FB_FACE_SERIF_ITALIC] = fb_new_face(NULL,
			"serif_italic.ttf", NETSURF_FB_FONT_SERIF_ITALIC);
	fb_faces[FB_FACE_SERIF_ITALIC_BOLD] = fb_new_face(NULL,
			"serif_italic_bold.ttf",
			NETSURF_FB_FONT_SERIF_ITALIC_BOLD);

	/* face for characters that no other one has */
	fb_faces[FB_FACE_SYMBOLS] = fb_new_face(NULL, "symbols.ttf",
			NETSURF_FB_FONT_SYMBOLS);
	fb_faces[FB_FACE_EASTERN] = fb_new_face(NULL, "eastern.ttf",
			NETSURF_FB_FONT_EASTERN);
	fb_faces[FB_FACE_EMOJI] = fb_new_face(NULL, "emoji.ttf",
			NETSURF_FB_FONT_EMOJI);


	/* monospace face */
	fb_face = fb_new_face(nsoption_charp(fb_face_monospace),
			      "monospace.ttf",
			      NETSURF_FB_FONT_MONOSPACE);
	if (fb_face == NULL) {
		/* serif face unavailabe use the default */
		fb_faces[FB_FACE_MONOSPACE] = fb_faces[FB_FACE_SANS_SERIF];
	} else {
		fb_faces[FB_FACE_MONOSPACE] = fb_face;
	}

	/* bold monospace face*/
	fb_face = fb_new_face(nsoption_charp(fb_face_monospace_bold),
			      "monospace_bold.ttf",
			      NETSURF_FB_FONT_MONOSPACE_BOLD);
	if (fb_face == NULL) {
		/* bold serif face unavailabe use the normal weight */
		fb_faces[FB_FACE_MONOSPACE_BOLD] = fb_faces[FB_FACE_MONOSPACE];
	} else {
		fb_faces[FB_FACE_MONOSPACE_BOLD] = fb_face;
	}

	/* cursive face */
	fb_face = fb_new_face(nsoption_charp(fb_face_cursive),
			      "cursive.ttf",
			      NETSURF_FB_FONT_CURSIVE);
	if (fb_face == NULL) {
		/* cursive face unavailabe use the default */
		fb_faces[FB_FACE_CURSIVE] = fb_faces[FB_FACE_SANS_SERIF];
	} else {
		fb_faces[FB_FACE_CURSIVE] = fb_face;
	}

	/* fantasy face */
	fb_face = fb_new_face(nsoption_charp(fb_face_fantasy),
			      "fantasy.ttf",
			      NETSURF_FB_FONT_FANTASY);
	if (fb_face == NULL) {
		/* fantasy face unavailabe use the default */
		fb_faces[FB_FACE_FANTASY] = fb_faces[FB_FACE_SANS_SERIF];
	} else {
		fb_faces[FB_FACE_FANTASY] = fb_face;
	}

        
        /* set the default render mode */
        if (nsoption_bool(fb_font_monochrome) == true)
                ft_load_type = FT_LOAD_MONOCHROME; /* faster but less pretty */
        else
                ft_load_type = 0;
        
        return true;
}

/* exported interface documented in framebuffer/font.h */
bool fb_font_finalise(void)
{
	fb_faceid_t *face;
	int i, j;

	forget_choices();
        FTC_Manager_Done(ft_cmanager);
        FT_Done_FreeType(library);

	while ((face = slanted_faces) != NULL) {
		slanted_faces = face->next;
		shape_font_free(face->shape);
		free(face->fontfile);
		free(face);
	}

	for (i = 0; i < FB_FACE_COUNT; i++) {
		if (fb_faces[i] == NULL)
			continue;

		/* Unset any faces that duplicate this one */
		for (j = i + 1; j < FB_FACE_COUNT; j++) {
			if (fb_faces[i] == fb_faces[j])
				fb_faces[j] = NULL;
		}

		shape_font_free(fb_faces[i]->shape);
		free(fb_faces[i]->fontfile);
		free(fb_faces[i]);

		fb_faces[i] = NULL;
	}

        return true;
}

/** Number of lists of choices, a power of two */
#define CHOICE_LISTS 64

static struct font_choice *choices[CHOICE_LISTS];

/** The choice that was used last */
static struct font_choice *last_choice;

static void forget_advances(void);

/** Forget which fonts fit which style. */
static void forget_choices(void)
{
	struct font_choice *choice;
	lwc_string **family;
	int i;

	for (i = 0; i < CHOICE_LISTS; i++) {
		while ((choice = choices[i]) != NULL) {
			choices[i] = choice->next;
			for (family = choice->families; *family != NULL;
					family++)
				lwc_string_unref(*family);
			free(choice->families);
			free(choice);
		}
	}
	last_choice = NULL;
	forget_advances();
	fb_words_forget();
}

/** Tell what slant a style wants: 0 for none, 1 for italic, 2 for oblique. */
static uint8_t wants_italic(const plot_font_style_t *fstyle)
{
	return (fstyle->flags & FONTF_ITALIC) != 0 ? 1 :
			(fstyle->flags & FONTF_OBLIQUE) != 0 ? 2 : 0;
}

/** Tell if a choice is the one for a style. */
static bool is_choice(const struct font_choice *choice,
		const plot_font_style_t *fstyle)
{
	size_t i = 0;

	if (choice->document != fstyle->document ||
			choice->family != fstyle->family ||
			choice->weight != fstyle->weight ||
			choice->details != fstyle->details ||
			choice->italic != wants_italic(fstyle) ||
			(choice->optical != 0 && choice->optical !=
			fstyle->size))
		return false;
	if (fstyle->families != NULL)
		for (; fstyle->families[i] != NULL; i++)
			if (choice->families[i] != fstyle->families[i])
				return false;
	return choice->families[i] == NULL;
}

/** Set the axes of a list of settings. */
static void set_axes(const struct page_font *font, float *values,
		const struct plot_font_details *details)
{
	const struct plot_font_setting *set;
	unsigned int i;
	int j;

	for (i = 0; details != NULL && i < details->axis_count; i++) {
		set = &details->axes[i];
		for (j = 0; j < font->axis_count; j++)
			if (font->axes[j].tag == set->tag)
				values[j] = set->value;
	}
}

/**
 * Find the value of each axis of a font of a page for a style.
 *
 * \param font    the font
 * \param want    what the style asks
 * \param more    more of the style, or NULL
 * \param size    size of the text in pixels
 * \param values  updated to the values
 * \param slant   updated to false if the font slants its letters
 */
static void find_axes(const struct page_font *font,
		const struct plot_font_want *want,
		const struct plot_font_details *more, float size,
		float *values, bool *slant)
{
	const struct plot_font_face *face = &font->face;
	float value, angle = want->italic ? 14 : want->angle;
	int i;

	for (i = 0; i < font->axis_count; i++) {
		value = font->axes[i].normal;
		switch (font->axes[i].tag) {
		case FT_MAKE_TAG('w', 'g', 'h', 't'):
			value = face->any_weight ? want->weight :
					MAX(face->weight_min, MIN(
					face->weight_max, want->weight));
			break;
		case FT_MAKE_TAG('w', 'd', 't', 'h'):
			value = face->any_width ? want->width :
					MAX(face->width_min, MIN(
					face->width_max, want->width));
			break;
		case FT_MAKE_TAG('s', 'l', 'n', 't'):
			if (face->italic || (*slant &&
					(face->any_angle == false ||
					font->axes[i].least >= 0)))
				break;
			if (*slant == false)
				angle = MAX(face->angle_min, MIN(
						face->angle_max, angle));
			if (angle == 0)
				break;
			value = -angle;
			*slant = false;
			break;
		case FT_MAKE_TAG('i', 't', 'a', 'l'):
			value = 0;
			if ((want->italic == false && *slant == false &&
					face->italic == false) ||
					(*slant && face->any_angle == false))
				break;
			value = 1;
			*slant = false;
			break;
		case FT_MAKE_TAG('o', 'p', 's', 'z'):
			if (more == NULL || more->no_optical == false)
				value = size * face->size_adjust / 100;
			break;
		}
		values[i] = value;
	}
	set_axes(font, values, face->details);
	set_axes(font, values, more);
	for (i = 0; i < font->axis_count; i++)
		values[i] = MAX(font->axes[i].least, MIN(font->axes[i].most,
				values[i]));
}

/** Get a font of a page with some axes, a slant and a size. */
static fb_faceid_t *use_font(struct page_font *font, const float *axes,
		int shear, float scale)
{
	size_t size = font->axis_count * sizeof(*axes);
	fb_faceid_t *face;
	float *copy;

	for (face = font->used; face != NULL; face = face->next)
		if (face->shear == shear && face->scale == scale &&
				(size == 0 || memcmp(face->axes, axes, size) ==
				0))
			return face;
	face = calloc(1, sizeof(*face) + size);
	if (face == NULL)
		return NULL;
	if (size > 0) {
		copy = (float *) (face + 1);
		memcpy(copy, axes, size);
		face->axes = copy;
	}
	face->font = font;
	face->shear = shear;
	face->scale = scale;
	face->next = font->used;
	font->used = face;
	return face;
}

/** Get a font of the system with a slant and a size. */
static fb_faceid_t *use_system(fb_faceid_t *from, int shear, float scale)
{
	fb_faceid_t *face;

	if (from == NULL || (from->shear == shear && from->scale == scale))
		return from;
	for (face = slanted_faces; face != NULL; face = face->next)
		if (face->shear == shear && face->scale == scale &&
				face->index == from->index &&
				strcmp(face->fontfile, from->fontfile) == 0)
			return face;
	face = calloc(1, sizeof(*face));
	if (face == NULL || (face->fontfile = strdup(from->fontfile)) ==
			NULL) {
		free(face);
		return NULL;
	}
	face->index = from->index;
	face->cidx = from->cidx;
	face->shear = shear;
	face->scale = scale;
	face->next = slanted_faces;
	slanted_faces = face;
	return face;
}

/** Get the same font in another size. */
static fb_faceid_t *resize(fb_faceid_t *face, float scale)
{
	if (face->font != NULL)
		return use_font((struct page_font *) face->font, face->axes,
				face->shear, scale);
	return use_system(face, face->shear, scale);
}

/** Get the slant that is made here for a style, 0 for none. */
static int find_shear(const struct font_choice *choice)
{
	const struct plot_font_details *more = choice->details;
	float angle = 14;

	if (choice->italic == 0 || (more != NULL && more->no_slant))
		return 0;
	if (choice->italic == 2 && more != NULL)
		angle = more->angle;
	return tanf(MAX(-60, MIN(60, angle)) * (float) M_PI / 180) * 65536;
}

/** Get the size of a glyph in parts of the size of the font. */
static float glyph_part(FT_Face face, uint32_t c, bool wide)
{
	if (FT_Load_Char(face, c, FT_LOAD_NO_SCALE) != 0 ||
			FT_Get_Char_Index(face, c) == 0)
		return 0;
	return (float) (wide ? face->glyph->metrics.horiAdvance :
			face->glyph->metrics.horiBearingY) /
			face->units_per_EM;
}

/** Get a measure of a font for font-size-adjust, 0 if it has none. */
static float find_measure(fb_faceid_t *id, uint8_t measure)
{
	FT_Face face = fb_font_face(id);
	const TT_OS2 *os2;
	float value;

	if (face == NULL || face->units_per_EM == 0)
		return 0;
	os2 = FT_Get_Sfnt_Table(face, FT_SFNT_OS2);
	switch (measure) {
	case PLOT_FONT_MEASURE_EX_HEIGHT:
		if (os2 != NULL && os2->version >= 2 && os2->sxHeight > 0)
			return (float) os2->sxHeight / face->units_per_EM;
		value = glyph_part(face, 'x', false);
		return value > 0 ? value : 0.5;
	case PLOT_FONT_MEASURE_CAP_HEIGHT:
		if (os2 != NULL && os2->version >= 2 && os2->sCapHeight > 0)
			return (float) os2->sCapHeight / face->units_per_EM;
		value = glyph_part(face, 'H', false);
		return value > 0 ? value : (float) face->ascender /
				face->units_per_EM;
	case PLOT_FONT_MEASURE_CH_WIDTH:
		value = glyph_part(face, '0', true);
		return value > 0 ? value : 0.5;
	case PLOT_FONT_MEASURE_UNDERLINE_PLACE:
		return -(float) face->underline_position / face->units_per_EM;
	case PLOT_FONT_MEASURE_UNDERLINE_SIZE:
		return (float) face->underline_thickness / face->units_per_EM;
	default:
		return FT_Get_Char_Index(face, 0x6c34) == 0 ? 1 :
				glyph_part(face, 0x6c34, true);
	}
}

/** Change the size of a font of a choice to what the style asks. */
static fb_faceid_t *adjust_size(const struct font_choice *choice,
		fb_faceid_t *face)
{
	const struct plot_font_details *more = choice->details;
	float target, own;

	if (face == NULL || more == NULL || more->measure ==
			PLOT_FONT_MEASURE_NONE)
		return face;
	target = more->adjust;
	if (more->adjust_font) {
		if (choice->count == 0)
			return face;
		target = find_measure(choice->fonts[0].face, more->measure) *
				choice->fonts[0].face->scale;
	}
	own = find_measure(face, more->measure);
	return own == 0 ? face : resize(face, target / own);
}

/** Add a face to a choice unless it is there. */
static void add_choice(struct font_choice *choice, fb_faceid_t *face,
		bool thick)
{
	int i;

	face = adjust_size(choice, face);
	for (i = 0; i < choice->count; i++)
		if (choice->fonts[i].face == face)
			return;
	if (face == NULL || i == CHOICE_MAX)
		return;
	choice->fonts[i].face = face;
	choice->fonts[i].thick = thick && (choice->details == NULL ||
			choice->details->no_bold == false);
	choice->fonts[i].faked = false;
	choice->fonts[i].raise = 0;
	choice->fonts[i].tiny = NULL;
	choice->count++;
}

/** Add the font of the system for a generic family to a choice. */
static void add_generic(struct font_choice *choice,
		plot_font_generic_family_t family)
{
	bool bold = choice->weight >= 600;
	int face;

	switch (family) {
	case PLOT_FONT_FAMILY_SERIF:
		face = choice->italic ? FB_FACE_SERIF_ITALIC : FB_FACE_SERIF;
		break;
	case PLOT_FONT_FAMILY_MONOSPACE:
		face = FB_FACE_MONOSPACE;
		break;
	case PLOT_FONT_FAMILY_CURSIVE:
		add_choice(choice, fb_faces[FB_FACE_CURSIVE], false);
		return;
	case PLOT_FONT_FAMILY_FANTASY:
		add_choice(choice, fb_faces[FB_FACE_FANTASY], false);
		return;
	default:
		add_choice(choice, fb_faces[choice->italic ? bold ?
				FB_FACE_SANS_SERIF_ITALIC_BOLD :
				FB_FACE_SANS_SERIF_ITALIC : bold ?
				FB_FACE_SANS_SERIF_BOLD :
				FB_FACE_SANS_SERIF], false);
		return;
	}
	if (fb_faces[face] == NULL)
		face = FB_FACE_SERIF;
	if (bold && fb_faces[face + 1] != NULL)
		face++;
	add_choice(choice, choice->italic && face != FB_FACE_SERIF_ITALIC &&
			face != FB_FACE_SERIF_ITALIC_BOLD ?
			use_system(fb_faces[face], find_shear(choice), 1) :
			fb_faces[face], false);
}

/** Add the font of the system that a name stands for to a choice. */
static void add_named(struct font_choice *choice, lwc_string *name)
{
	static const struct {
		const char *name;
		plot_font_generic_family_t family;
	} names[] = {
		{ "arial", PLOT_FONT_FAMILY_SANS_SERIF },
		{ "helvetica", PLOT_FONT_FAMILY_SANS_SERIF },
		{ "liberation sans", PLOT_FONT_FAMILY_SANS_SERIF },
		{ "arimo", PLOT_FONT_FAMILY_SANS_SERIF },
		{ "system-ui", PLOT_FONT_FAMILY_SANS_SERIF },
		{ "ui-sans-serif", PLOT_FONT_FAMILY_SANS_SERIF },
		{ "times new roman", PLOT_FONT_FAMILY_SERIF },
		{ "times", PLOT_FONT_FAMILY_SERIF },
		{ "liberation serif", PLOT_FONT_FAMILY_SERIF },
		{ "tinos", PLOT_FONT_FAMILY_SERIF },
		{ "ui-serif", PLOT_FONT_FAMILY_SERIF },
		{ "courier new", PLOT_FONT_FAMILY_MONOSPACE },
		{ "courier", PLOT_FONT_FAMILY_MONOSPACE },
		{ "liberation mono", PLOT_FONT_FAMILY_MONOSPACE },
		{ "cousine", PLOT_FONT_FAMILY_MONOSPACE },
		{ "ui-monospace", PLOT_FONT_FAMILY_MONOSPACE }
	};
	const char *plain = lwc_string_data(name);
	size_t i;

	plain += *plain == ' ';
	for (i = 0; i < sizeof(names) / sizeof(*names); i++)
		if (strcasecmp(plain, names[i].name) == 0)
			add_generic(choice, names[i].family);
	if (strcasecmp(lwc_string_data(name), "dejavu sans") == 0)
		add_choice(choice, fb_faces[FB_FACE_SYMBOLS], false);
}

/** Tell if a font of a page has an axis whose range is not limited. */
static bool has_axis(const struct page_font *font, uint32_t tag)
{
	int i;

	for (i = 0; font->face.any_weight && i < font->axis_count; i++)
		if (font->axes[i].tag == tag)
			return true;
	return false;
}

/** Prepare small capitals and raised letters that some fonts do not have. */
static void prepare_small(struct font_choice *choice)
{
	const struct plot_font_details *more = choice->details;
	struct shape_font *shape;
	fb_faceid_t *face;
	bool caps, position;
	int i;

	if (more == NULL || (more->caps == PLOT_FONT_CAPS_NONE &&
			more->position == PLOT_FONT_POSITION_NORMAL))
		return;
	for (i = 0; i < choice->count; i++) {
		face = choice->fonts[i].face;
		shape = fb_words_shape(face);
		caps = more->no_caps == false && more->caps !=
				PLOT_FONT_CAPS_NONE && more->caps !=
				PLOT_FONT_CAPS_TITLING && (shape == NULL ||
				shape_font_has_caps(shape, more->caps) ==
				false);
		position = more->no_position == false && more->position !=
				PLOT_FONT_POSITION_NORMAL && (shape == NULL ||
				shape_font_has_position(shape, more->position)
				== false);
		if (caps == false && position == false)
			continue;
		if (position)
			choice->fonts[i].raise = more->position ==
					PLOT_FONT_POSITION_SUPER ? 33 : -20;
		choice->fonts[i].tiny = resize(face, face->scale *
				(caps ? 0.8f : 1) * (position ? 0.65f : 1));
		choice->fonts[i].faked = choice->fonts[i].tiny != NULL;
		choice->fakes = true;
	}
}

/** Add the fonts of a page with a name that fit best to a choice. */
static void add_page_fonts(struct font_choice *choice, lwc_string *name,
		float size)
{
	struct page_font *font;
	struct plot_font_want want;
	int64_t best = INT64_MAX;
	float axes[AXIS_MAX];
	bool same, slant;
	int i;

	plot_font_wanted(choice->weight, choice->italic == 1 ? FONTF_ITALIC :
			choice->italic == 2 ? FONTF_OBLIQUE : FONTF_NONE,
			choice->details, &want);

	for (font = page_fonts; font != NULL; font = font->next) {
		if (font->face.document == choice->document &&
				lwc_string_caseless_isequal(font->face.family,
				name, &same) == lwc_error_ok && same)
			best = MIN(best, plot_font_misfit(&font->face, &want));
	}
	for (font = page_fonts; best != INT64_MAX && font != NULL;
			font = font->next) {
		if (font->face.document != choice->document ||
				lwc_string_caseless_isequal(font->face.family,
				name, &same) != lwc_error_ok || same == false)
			continue;
		if (plot_font_misfit(&font->face, &want) != best)
			continue;
		slant = choice->italic && font->face.italic == false &&
				font->face.angle_min == 0 &&
				font->face.angle_max == 0;
		find_axes(font, &want, choice->details, size, axes, &slant);
		for (i = 0; i < font->axis_count; i++)
			if (font->axes[i].tag == FT_MAKE_TAG('o', 'p', 's',
					'z') && (choice->details == NULL ||
					choice->details->no_optical == false))
				choice->optical = -1;
		add_choice(choice, use_font(font, axes, slant ?
				find_shear(choice) : 0,
				font->face.size_adjust / 100),
				choice->weight >= 600 &&
				font->face.weight_max < 600 &&
				has_axis(font, FT_MAKE_TAG('w', 'g', 'h', 't'))
				== false);
	}
}

/** Find the fonts to try for a style. */
static struct font_choice *find_choice(const plot_font_style_t *fstyle)
{
	struct font_choice *choice = last_choice, **list;
	uintptr_t hash = fstyle->weight / 100 * 5 + fstyle->family * 11 +
			wants_italic(fstyle) * 32 +
			((uintptr_t) fstyle->details >> 4);
	size_t count = 0, i;

	if (choice != NULL && is_choice(choice, fstyle))
		return choice;
	if (fstyle->families != NULL)
		for (; fstyle->families[count] != NULL; count++)
			hash += (uintptr_t) fstyle->families[count] >> 4;
	list = &choices[hash % CHOICE_LISTS];
	for (choice = *list; choice != NULL; choice = choice->next) {
		if (is_choice(choice, fstyle)) {
			last_choice = choice;
			return choice;
		}
	}
	choice = calloc(1, sizeof(*choice));
	if (choice == NULL)
		return NULL;
	choice->families = calloc(count + 1, sizeof(*choice->families));
	if (choice->families == NULL) {
		free(choice);
		return NULL;
	}
	for (i = 0; i < count; i++)
		choice->families[i] = lwc_string_ref(fstyle->families[i]);
	choice->document = fstyle->document;
	choice->family = fstyle->family;
	choice->weight = fstyle->weight;
	choice->italic = wants_italic(fstyle);
	choice->details = fstyle->details;
	choice->spaces = -1;
	for (i = 0; i < count; i++) {
		if (page_fonts != NULL && choice->document != NULL)
			add_page_fonts(choice, choice->families[i],
					(float) fstyle->size * 96 / 72 /
					PLOT_STYLE_SCALE);
		add_named(choice, choice->families[i]);
	}
	if (choice->count > CHOICE_MAX - 5)
		choice->count = CHOICE_MAX - 5;
	add_generic(choice, choice->family);
	if (choice->count == 0)
		add_choice(choice, fb_faces[FB_FACE_DEFAULT], false);
	add_generic(choice, PLOT_FONT_FAMILY_SANS_SERIF);
	add_choice(choice, fb_faces[FB_FACE_SYMBOLS], false);
	add_choice(choice, fb_faces[FB_FACE_EASTERN], false);
	add_choice(choice, fb_faces[FB_FACE_EMOJI], false);
	if (choice->optical != 0)
		choice->optical = fstyle->size;
	prepare_small(choice);
	choice->next = *list;
	*list = choice;
	last_choice = choice;
	return choice;
}

/** Remove a font of a page. */
static void free_font(struct page_font *font)
{
	fb_faceid_t *face;

	while ((face = font->used) != NULL) {
		font->used = face->next;
		FTC_Manager_RemoveFaceID(ft_cmanager, (FTC_FaceID) face);
		shape_font_free(face->shape);
		free(face);
	}
	if (font->face.family != NULL)
		lwc_string_unref(font->face.family);
	free((void *) font->face.ranges);
	free(font->axes);
	free(font->unpacked);
	free(font);
}

/** Read the axes of a variable font. */
static void read_axes(struct page_font *font, FT_Face face)
{
	FT_MM_Var *var;
	int i, count;

	if (FT_HAS_MULTIPLE_MASTERS(face) == 0 || FT_Get_MM_Var(face, &var) !=
			0)
		return;
	count = MIN(var->num_axis, AXIS_MAX);
	font->axes = calloc(count, sizeof(*font->axes));
	if (font->axes != NULL && count == (int) var->num_axis)
		font->axis_count = count;
	for (i = 0; i < font->axis_count; i++) {
		font->axes[i].tag = var->axis[i].tag;
		font->axes[i].least = var->axis[i].minimum / 65536.0f;
		font->axes[i].normal = var->axis[i].def / 65536.0f;
		font->axes[i].most = var->axis[i].maximum / 65536.0f;
	}
	FT_Done_MM_Var(library, var);
}

/**
 * Open a new font of a page.
 *
 * A compressed font is unpacked once, not again for each weight.
 *
 * \param font  the font, updated
 * \return true if it is a font
 */
static bool open_font(struct page_font *font)
{
	FT_Face face;

	if (FT_New_Memory_Face(library, font->data, font->size, 0, &face) != 0)
		return false;
	read_axes(font, face);
	if (face->stream->base != NULL && face->stream->base != font->data) {
		font->unpacked = malloc(face->stream->size);
		if (font->unpacked != NULL) {
			memcpy(font->unpacked, face->stream->base,
					face->stream->size);
			font->data = font->unpacked;
			font->size = face->stream->size;
		}
	}
	FT_Done_Face(face);
	return true;
}

/** Add a font that belongs to a page. */
static nserror fb_font_add(const struct plot_font_face *face,
		const uint8_t *data, size_t size)
{
	struct page_font *font = calloc(1, sizeof(*font));
	struct page_font **link = &page_fonts;
	uint32_t *ranges = NULL;
	float axes[AXIS_MAX];
	fb_faceid_t *used;
	FT_Face loaded;
	int i;

	if (font == NULL)
		return NSERROR_NOMEM;
	font->face = *face;
	font->face.family = lwc_string_ref(face->family);
	font->face.ranges = NULL;
	font->data = data;
	font->size = size;
	if (face->range_count > 0) {
		ranges = malloc(face->range_count * 2 * sizeof(*ranges));
		if (ranges == NULL) {
			free_font(font);
			return NSERROR_NOMEM;
		}
		memcpy(ranges, face->ranges, face->range_count * 2 *
				sizeof(*ranges));
		font->face.ranges = ranges;
	}
	if (open_font(font) == false) {
		free_font(font);
		return NSERROR_NOT_FOUND;
	}
	for (i = 0; i < font->axis_count; i++)
		axes[i] = font->axes[i].normal;
	if ((used = use_font(font, axes, 0, 1)) == NULL || FTC_Manager_LookupFace(ft_cmanager,
			(FTC_FaceID) used, &loaded) != 0) {
		free_font(font);
		return NSERROR_NOT_FOUND;
	}
	while (*link != NULL && (*link)->face.order > face->order)
		link = &(*link)->next;
	font->next = *link;
	*link = font;
	forget_choices();
	return NSERROR_OK;
}

/** Remove the fonts of a page, or only the one of an owner. */
static void fb_font_remove(const void *document, const void *owner)
{
	struct page_font **link = &page_fonts, *font;
	bool found = false;

	while ((font = *link) != NULL) {
		if (font->face.document != document || (owner != NULL &&
				font->face.owner != owner)) {
			link = &font->next;
			continue;
		}
		*link = font->next;
		if (found == false)
			forget_choices();
		found = true;
		free_font(font);
	}
}

/* exported interface documented in framebuffer/font_private.h */
void fb_font_scaler(const plot_font_style_t *fstyle, FTC_Scaler srec,
		fb_faceid_t *face)
{
	srec->face_id = (FTC_FaceID) face;
	srec->width = srec->height = (fstyle->size * 64) / PLOT_STYLE_SCALE;
	if (face->scale != 1)
		srec->width = srec->height = lroundf(srec->width *
				face->scale);
	srec->pixel = 0;
	srec->x_res = srec->y_res = browser_get_dpi();
}

/** Number of character widths that are kept, a power of two */
#define ADVANCE_COUNT 4096

static struct advance advances[ADVANCE_COUNT];

/* exported interface documented in framebuffer/freetype_font.h */
bool fb_font_is_hidden(uint32_t c)
{
	return c == 0xad || (c >= 0x200b && c <= 0x200f) ||
			(c >= 0x202a && c <= 0x202e) ||
			(c >= 0x2060 && c <= 0x206f) || c == 0xfeff ||
			(c >= 0xfe00 && c <= 0xfe0f);
}

/* exported interface documented in framebuffer/font_private.h */
bool fb_font_is_cursive(uint32_t c)
{
	return c >= 0x600 && (c < 0x780 || (c >= 0x7c0 && c < 0x800) ||
			(c >= 0x840 && c < 0x900) || (c >= 0x1800 && c <
			0x18b0) || (c >= 0xa840 && c < 0xa880) ||
			(c >= 0xfb50 && c < 0xfe00) || (c >= 0xfe70 && c <
			0xfeff) || (c >= 0x10ac0 && c < 0x10b00) ||
			(c >= 0x10b80 && c < 0x10bb0) || (c >= 0x10d00 && c <
			0x10d40) || (c >= 0x1e900 && c < 0x1e960));
}

/* exported interface documented in framebuffer/freetype_font.h */
int fb_font_extra(const plot_font_style_t *fstyle, uint32_t ucs4,
		const char *string, size_t length)
{
	uint32_t next;
	int extra = fb_font_is_cursive(ucs4) ? 0 : fstyle->letter_spacing;

	if (fb_font_is_hidden(ucs4))
		return 0;
	if (length > 0 && (uint8_t) string[0] >= 0xcc) {
		next = utf8_to_ucs4(string, length);
		if (linebreak_is_mark(next))
			return 0;
	}
	if (ucs4 == ' ' || ucs4 == 0xa0)
		extra += fstyle->word_spacing;
	if (fstyle->stretch != 0 && linebreak_stretches(ucs4,
			fstyle->stretch_all))
		extra += fstyle->stretch;
	return extra;
}

/** Forget all character widths. */
static void forget_advances(void)
{
	memset(advances, 0, sizeof(advances));
}

/* exported interface documented in framebuffer/font_private.h */
void fb_font_find(const plot_font_style_t *fstyle, struct advance *font)
{
	font->choice = find_choice(fstyle);
	font->size = fstyle->size * browser_get_dpi();
}

/** Tell if a font of a page is for a character. */
static bool has_range(const struct page_font *font, uint32_t ucs4)
{
	size_t i;

	if (font == NULL || font->face.ranges == NULL)
		return true;
	for (i = 0; i < font->face.range_count; i++)
		if (ucs4 >= font->face.ranges[2 * i] &&
				ucs4 <= font->face.ranges[2 * i + 1])
			return true;
	return false;
}

/** Tell if a character is a small colour picture unless the text asks for a
 * letter: those with the property Emoji_Presentation. */
static bool is_picture(uint32_t c)
{
	static const uint16_t low[] = { 0x231a, 0x231b, 0x23e9, 0x23ec, 0x23f0,
		0x23f0, 0x23f3, 0x23f3, 0x25fd, 0x25fe, 0x2614, 0x2615, 0x2648,
		0x2653, 0x267f, 0x267f, 0x2693, 0x2693, 0x26a1, 0x26a1, 0x26aa,
		0x26ab, 0x26bd, 0x26be, 0x26c4, 0x26c5, 0x26ce, 0x26ce, 0x26d4,
		0x26d4, 0x26ea, 0x26ea, 0x26f2, 0x26f3, 0x26f5, 0x26f5, 0x26fa,
		0x26fa, 0x26fd, 0x26fd, 0x2705, 0x2705, 0x270a, 0x270b, 0x2728,
		0x2728, 0x274c, 0x274c, 0x274e, 0x274e, 0x2753, 0x2755, 0x2757,
		0x2757, 0x2795, 0x2797, 0x27b0, 0x27b0, 0x27bf, 0x27bf, 0x2b1b,
		0x2b1c, 0x2b50, 0x2b50, 0x2b55, 0x2b55 };
	size_t i;

	if (c >= 0x1f000)
		return c < 0x1fb00;
	if (c < low[0] || c > 0x2b55)
		return false;
	for (i = 0; i < sizeof(low) / sizeof(low[0]); i += 2)
		if (c >= low[i] && c <= low[i + 1])
			return true;
	return false;
}

/** Find a character in the font of colour pictures, 0 if it has none. */
static FT_UInt find_picture(const struct font_choice *choice, uint32_t c,
		int *which)
{
	int i;

	for (i = choice->count - 1; i >= 0; i--) {
		if (fb_font_is_coloured(choice->fonts[i].face) == false)
			continue;
		*which = i;
		return fb_font_lookup(choice->fonts[i].face, c);
	}
	return 0;
}

/** Find the glyph of a character, 0 if no font has one. */
static FT_UInt find_glyph(const struct font_choice *choice, uint32_t ucs4,
		int *which)
{
	fb_faceid_t *face;
	FT_UInt glyph;
	int i, first = -1;
	bool picture = (ucs4 & FB_PICTURE) != 0 || is_picture(ucs4);

	ucs4 &= ~FB_PICTURE;
	for (i = 0; i < choice->count; i++) {
		face = choice->fonts[i].face;
		if (picture && face->font == NULL) {
			glyph = find_picture(choice, ucs4, which);
			if (glyph != 0)
				return glyph;
			picture = false;
		}
		if (has_range(face->font, ucs4) == false)
			continue;
		glyph = FTC_CMapCache_Lookup(ft_cmap_cache, (FTC_FaceID) face,
				face->cidx, ucs4);
		if (glyph != 0) {
			*which = i;
			return glyph;
		}
		if (first < 0 && face->font == NULL)
			first = i;
	}
	*which = MAX(first, 0);
	return 0;
}

/* exported interface documented in framebuffer/freetype_font.h */
bool fb_font_is_blank(uint32_t c)
{
	return (c >= 0x2000 && c <= 0x200a) || c == 0x202f || c == 0x205f ||
			c == 0x3000;
}

/**
 * Get the width of a character that no font has.
 *
 * Spaces have the width of their name. The wide characters of East Asian
 * texts are squares.
 *
 * \param srec  size of the font
 * \param c     the character
 * \param width updated to the width in pixels, if there is a rule for it
 */
static void missing_width(const FTC_ScalerRec *srec, uint32_t c, int *width)
{
	static const uint8_t parts[] = { 90, 180, 90, 180, 60, 45, 30, 90, 45,
		36, 18 };
	int em = (srec->width * srec->x_res + 72 * 32) / (72 * 64);
	int part = 0;

	if (c >= 0x2000 && c <= 0x200a)
		part = parts[c - 0x2000];
	else if (c == 0x202f)
		part = 36;
	else if (c == 0x205f)
		part = 40;
	else if (c == 0x3000 || linebreak_is_wide(c))
		part = 180;
	if (part != 0)
		*width = (em * part + 90) / 180;
}

/* exported interface documented in framebuffer/font_private.h */
bool fb_font_is_coloured(const fb_faceid_t *face)
{
	return face->font == NULL && fb_faces[FB_FACE_EMOJI] != NULL &&
			strcmp(face->fontfile,
			fb_faces[FB_FACE_EMOJI]->fontfile) == 0;
}

/* exported interface documented in framebuffer/font_private.h */
FT_UInt fb_font_lookup(fb_faceid_t *face, uint32_t ucs4)
{
	return FTC_CMapCache_Lookup(ft_cmap_cache, (FTC_FaceID) face,
			face->cidx, ucs4);
}

/* exported interface documented in framebuffer/font_private.h */
FT_Face fb_font_face(fb_faceid_t *face)
{
	FT_Face found;

	return FTC_Manager_LookupFace(ft_cmanager, (FTC_FaceID) face, &found)
			!= 0 ? NULL : found;
}

/* exported interface documented in framebuffer/font_private.h */
lwc_string *fb_font_family(const fb_faceid_t *face)
{
	return face->font == NULL ? NULL : face->font->face.family;
}

/* exported interface documented in framebuffer/font_private.h */
const struct plot_font_details *fb_font_details(const fb_faceid_t *face)
{
	return face->font == NULL ? NULL : face->font->face.details;
}

/* exported interface documented in framebuffer/font_private.h */
int fb_font_axis_count(const fb_faceid_t *face)
{
	return face->font == NULL ? 0 : face->font->axis_count;
}

/* exported interface documented in framebuffer/font_private.h */
FT_Glyph fb_font_glyph(const plot_font_style_t *fstyle, fb_faceid_t *face,
		FT_UInt number)
{
	FTC_ScalerRec srec;
	FT_Glyph glyph;

	fb_font_scaler(fstyle, &srec, face);
	if (srec.width == 0)
		return NULL;
	if (FTC_ImageCache_LookupScaler(ft_image_cache, &srec,
			fb_font_is_coloured(face) ? FT_LOAD_RENDER |
			FT_LOAD_COLOR | FT_LOAD_NO_HINTING :
			FT_LOAD_RENDER | FT_LOAD_FORCE_AUTOHINT | ft_load_type,
			number, &glyph, NULL) != 0)
		return NULL;
	return glyph;
}

/* exported interface documented in framebuffer/font_private.h */
FT_BitmapGlyph fb_font_glyph_between(const plot_font_style_t *fstyle,
		fb_faceid_t *face, FT_UInt number, int quarter)
{
	static struct FT_BitmapGlyphRec_ out;
	static size_t size;
	FTC_ScalerRec srec;
	FT_Glyph glyph;
	const FT_Bitmap *from;
	const uint8_t *row;
	uint8_t *to;
	int first, width, start, i, sum;
	unsigned j;

	fb_font_scaler(fstyle, &srec, face);
	srec.width *= 4;
	if (srec.width == 0 || ft_load_type != 0 || fb_font_is_coloured(face) ||
			FTC_ImageCache_LookupScaler(ft_image_cache, &srec,
			FT_LOAD_RENDER | FT_LOAD_FORCE_AUTOHINT, number,
			&glyph, NULL) != 0 ||
			glyph->format != FT_GLYPH_FORMAT_BITMAP)
		return NULL;
	from = &((FT_BitmapGlyph) glyph)->bitmap;
	if (from->pixel_mode != FT_PIXEL_MODE_GRAY)
		return NULL;
	first = ((FT_BitmapGlyph) glyph)->left + quarter;
	start = first & 3;
	width = (start + from->width + 3) / 4;
	if (size < (size_t) width * from->rows) {
		to = realloc(out.bitmap.buffer, (size_t) width * from->rows);
		if (to == NULL)
			return NULL;
		out.bitmap.buffer = to;
		size = (size_t) width * from->rows;
	}
	for (j = 0; j < from->rows; j++) {
		row = from->buffer + (ptrdiff_t) j * from->pitch;
		to = out.bitmap.buffer + (size_t) j * width;
		for (i = sum = 0; i < (int) from->width; i++) {
			sum += row[i];
			if (((i + start) & 3) == 3) {
				*to++ = sum >> 2;
				sum = 0;
			}
		}
		if (((i + start) & 3) != 0)
			*to = sum >> 2;
	}
	out.bitmap.width = out.bitmap.pitch = width;
	out.bitmap.rows = from->rows;
	out.bitmap.pixel_mode = FT_PIXEL_MODE_GRAY;
	out.bitmap.num_grays = 256;
	out.left = first >> 2;
	out.top = ((FT_BitmapGlyph) glyph)->top;
	return &out;
}

/* exported interface documented in framebuffer/font_private.h */
const struct advance *fb_font_advance(const plot_font_style_t *fstyle,
		const struct advance *font, uint32_t ucs4)
{
	uint32_t hash = ucs4 ^ (font->size * 31) ^
			((uint32_t)(uintptr_t)font->choice >> 3) * 17;
	struct advance *a = &advances[(hash ^ (hash >> 12)) &
			(ADVANCE_COUNT - 1)];
	FTC_ScalerRec srec;
	FT_Glyph glyph;
	int which, width = 0;

	if (a->choice == font->choice && a->size == font->size &&
			a->ucs4 == ucs4)
		return a;
	a->choice = font->choice;
	a->size = font->size;
	a->ucs4 = ucs4;
	a->glyph = find_glyph(font->choice, ucs4, &which);
	a->font = which;
	a->width = 0;
	ucs4 &= ~FB_PICTURE;
	if (fb_font_is_hidden(ucs4))
		return a;
	glyph = fb_font_glyph(fstyle, a->choice->fonts[which].face, a->glyph);
	if (glyph != NULL)
		width = glyph->advance.x >> 16;
	if (ucs4 >= 0x1100 && a->glyph == 0) {
		fb_font_scaler(fstyle, &srec, a->choice->fonts[which].face);
		missing_width(&srec, ucs4, &width);
	}
	a->width = width;
	return a;
}

/**
 * Get the place of the end of a letter of a text whose letters stand upright.
 *
 * \param fstyle  style of the text
 * \param string  the text
 * \param length  its length
 * \param at      the letter, updated to the next one
 * \param sum     the start of the letter times 1024, updated to its end
 * \return the end in pixels
 */
static int upright_end(const plot_font_style_t *fstyle, const char *string,
		size_t length, size_t *at, int64_t *sum)
{
	uint32_t c = utf8_to_ucs4(string + *at, length - *at);
	int ascent = 0, descent = 0, line;
	size_t next = linebreak_cluster(string, length, *at);

	fb_font_metrics(fstyle, &ascent, &descent, &line);
	if (fb_font_is_hidden(c) == false)
		*sum += (int64_t) (ascent + descent) << 10;
	*sum += fb_font_extra(fstyle, c, string + next, length - next);
	*at = next;
	return (*sum + 512) >> 10;
}

/* exported interface documented in framebuffer/freetype_font.h */
nserror
fb_font_width(const plot_font_style_t *fstyle,
                         const char *string, size_t length,
                         int *width)
{
	struct fb_walker walker;
	bool spaced = fb_font_is_spaced(fstyle);
	int64_t extra = 0;
	size_t at, next;
	uint32_t c;
	plot_font_style_t room;
	const plot_font_style_t *laid = fb_font_measured(fstyle, &room);

	if (laid != fstyle) {
		fb_font_width(laid, string, length, width);
		*width = lroundf(*width * fstyle->zoom);
		return NSERROR_OK;
	}
	*width = 0;
	if (fstyle->turn == PLOT_FONT_UPRIGHT) {
		for (at = 0; at < length;)
			*width = upright_end(fstyle, string, length, &at,
					&extra);
		*width = MAX(*width, 0);
		return NSERROR_OK;
	}
	fb_words_begin(&walker, fstyle, string, length);
	for (at = walker.end; at < length; at = walker.end) {
		fb_words_find(&walker, at);
		*width += walker.word == NULL ? walker.width :
				fb_words_width(walker.word);
	}
	if (spaced == false)
		return NSERROR_OK;
	for (at = 0; at < length; at = next) {
		c = utf8_to_ucs4(string + at, length - at);
		next = utf8_next(string, length, at);
		extra += fb_font_extra(fstyle, c, string + next,
				length - next);
	}
	*width = MAX(*width + ((extra + 512) >> 10), 0);
	return NSERROR_OK;
}


/* exported interface documented in framebuffer/freetype_font.h */
nserror
fb_font_position(const plot_font_style_t *fstyle,
		const char *string, size_t length,
		int x, size_t *char_offset, int *actual_x)
{
        uint32_t ucs4;
        size_t nxtchr = 0;
	struct fb_walker walker;
        int prev_x = 0;
	int64_t sum = 0;
	size_t next;

        *actual_x = 0;
	fb_words_begin(&walker, fstyle, string, length);
        while (nxtchr < length) {
                ucs4 = utf8_to_ucs4(string + nxtchr, length - nxtchr);

		if (fstyle->turn == PLOT_FONT_UPRIGHT) {
			next = nxtchr;
			*actual_x = upright_end(fstyle, string, length, &next,
					&sum);
			if (*actual_x > x)
				break;
			prev_x = *actual_x;
			nxtchr = next;
			continue;
		}
		sum += (int64_t) fb_words_advance(&walker, nxtchr) << 10;
		if (fb_font_is_spaced(fstyle)) {
			next = utf8_next(string, length, nxtchr);
			sum += fb_font_extra(fstyle, ucs4, string + next,
					length - next);
		}
		*actual_x = (sum + 512) >> 10;
                if (*actual_x > x)
                        break;

                prev_x = *actual_x;
                nxtchr = utf8_next(string, length, nxtchr);
        }

        /* choose nearest of previous and last x */
        if (abs(*actual_x - x) > abs(prev_x - x))
                *actual_x = prev_x;

        *char_offset = nxtchr;
	return NSERROR_OK;
}


/**
 * Find where to split a string to make it fit a width.
 *
 * \param  fstyle       style for this text
 * \param  string       UTF-8 string to measure
 * \param  length       length of string, in bytes
 * \param  x            width available
 * \param  char_offset  updated to offset in string of actual_x, [1..length]
 * \param  actual_x     updated to x coordinate of character closest to x
 * \return  true on success, false on error and error reported
 *
 * On exit, char_offset indicates first character after split point.
 *
 * Note: char_offset of 0 should never be returned.
 *
 *   Returns:
 *     char_offset giving split point closest to x, where actual_x <= x
 *   else
 *     char_offset giving split point closest to x, where actual_x > x
 *
 * Returning char_offset == length means no split possible
 */
static nserror
fb_font_split(const plot_font_style_t *fstyle,
		const char *string, size_t length,
		int x, size_t *char_offset, int *actual_x)
{
        uint32_t ucs4;
        size_t nxtchr = 0;
        int last_space_x = 0;
        int last_space_idx = 0;
	uint32_t before = 0;
	struct fb_walker walker;
	int64_t sum = 0;
	size_t next;

        *actual_x = 0;
	fb_words_begin(&walker, fstyle, string, length);
        while (nxtchr < length) {
                ucs4 = utf8_to_ucs4(string + nxtchr, length - nxtchr);

                if (ucs4 == 0x20 || (nxtchr > 0 &&
				utf8_can_break(before, ucs4) &&
				(before != '-' || nxtchr > 1))) {
                        last_space_x = *actual_x;
                        last_space_idx = nxtchr;
                }
		before = ucs4;

		if (fstyle->turn == PLOT_FONT_UPRIGHT) {
			next = nxtchr;
			*actual_x = upright_end(fstyle, string, length, &next,
					&sum);
		} else
			*actual_x += fb_words_advance(&walker, nxtchr);
                if (*actual_x > x && last_space_idx != 0) {
                        /* string has exceeded available width and we've
                         * found a space; return previous space */
                        *actual_x = last_space_x;
                        *char_offset = last_space_idx;
                        return NSERROR_OK;
                }

                nxtchr = utf8_next(string, length, nxtchr);
        }

        *char_offset = nxtchr;

	return NSERROR_OK;
}

/** Get the first font of a choice that is for the space. */
static const struct chosen_font *first_font(const struct font_choice *choice)
{
	int i = 0;

	while (i < choice->count - 1 && has_range(choice->fonts[i].face->font,
			' ') == false)
		i++;
	return &choice->fonts[i];
}

/** Get a measure in pixels from the font, or from its rule if it has one. */
static int metric(int value, int units, int pixels, float percent)
{
	if (percent >= 0)
		return (percent * pixels / 100 + PLOT_STYLE_SCALE / 2) /
				PLOT_STYLE_SCALE;
	return (value * pixels / units + PLOT_STYLE_SCALE / 2) /
			PLOT_STYLE_SCALE;
}

/* exported interface documented in framebuffer/freetype_font.h */
nserror
fb_font_metrics(const plot_font_style_t *fstyle, int *ascent, int *descent,
		int *line)
{
	FTC_ScalerRec srec;
	FT_Size size;
	const struct font_choice *choice;
	const struct page_font *font;
	fb_faceid_t *first;
	int pixels, gap, units;

	choice = find_choice(fstyle);
	if (choice == NULL)
		return NSERROR_NOMEM;
	first = first_font(choice)->face;
	fb_font_scaler(fstyle, &srec, first);
	if (srec.width == 0) {
		*ascent = *descent = *line = 0;
		return NSERROR_OK;
	}
	if (FTC_Manager_LookupSize(ft_cmanager, &srec, &size) != 0)
		return NSERROR_NOT_FOUND;
	units = size->face->units_per_EM;
	pixels = fstyle->size * browser_get_dpi() / 72;
	if (first->scale != 1)
		pixels = lroundf(pixels * first->scale);
	font = first->font;
	*ascent = metric(size->face->ascender, units, pixels, font == NULL ?
			-1 : font->face.ascent);
	*descent = metric(-size->face->descender, units, pixels, font == NULL ?
			-1 : font->face.descent);
	gap = metric(MAX(0, size->face->height - size->face->ascender +
			size->face->descender), units, pixels, font == NULL ?
			-1 : font->face.line_gap);
	*line = *ascent + *descent + gap;
	return NSERROR_OK;
}

/** Get a measure of the first font of a style. */
static float fb_font_measure(const plot_font_style_t *fstyle, uint8_t measure)
{
	struct font_choice *choice = find_choice(fstyle);
	fb_faceid_t *face;
	float value;

	if (choice == NULL)
		return 0;
	if (measure == PLOT_FONT_MEASURE_EX_HEIGHT && choice->ex != 0)
		return choice->ex;
	face = first_font(choice)->face;
	value = find_measure(face, measure) * face->scale;
	if (measure == PLOT_FONT_MEASURE_EX_HEIGHT)
		choice->ex = value;
	return value;
}

/** What is known while ink is searched. */
struct ink_search {
	int top;	/**< first row, relative to the baseline */
	int bottom;	/**< row after the last one */
	uint8_t *ink;	/**< columns with ink */
	int width;	/**< number of columns */
};

/** Mark the columns where a glyph has ink. */
static void find_ink(void *pw, FT_BitmapGlyph glyph, int x, int y, bool thick)
{
	const struct ink_search *s = pw;
	const FT_Bitmap *map = &glyph->bitmap;
	int row = MAX(0, s->top - y + glyph->top);
	int end = MIN((int) map->rows, s->bottom - y + glyph->top);
	const uint8_t *line;
	int i, at;
	bool dark;

	for (; row < end; row++) {
		line = map->buffer + row * map->pitch;
		for (i = 0; i < (int) map->width; i++) {
			dark = map->pixel_mode == FT_PIXEL_MODE_BGRA ?
					line[i * 4 + 3] > 0x60 :
					map->pixel_mode == FT_PIXEL_MODE_MONO ?
					line[i / 8] >> (7 - i % 8) & 1 :
					line[i] > 0x60;
			at = x + glyph->left + i;
			if (dark && at >= 0 && at < s->width)
				s->ink[at] = 1;
			if (dark && thick && at + 1 >= 0 && at + 1 < s->width)
				s->ink[at + 1] = 1;
		}
	}
}

/** Find the columns of a text that have ink between two heights. */
static void fb_font_ink(const plot_font_style_t *fstyle, const char *string,
		size_t length, int top, int bottom, uint8_t *ink, int width)
{
	struct ink_search search = { top, bottom, ink, width };

	fb_font_draw(fstyle, 0, 0, string, length, find_ink, &search);
}

/** Add a command to the path of a text. */
static void trace(struct fb_outline *o, enum path_command command,
		const float *at, int points)
{
	float *more;
	int i;

	if (o->count + 7 > o->size) {
		more = realloc(o->p, (o->size * 2 + 512) * sizeof(*more));
		if (more == NULL) {
			o->failed = true;
			return;
		}
		o->p = more;
		o->size = o->size * 2 + 512;
	}
	o->p[o->count++] = command;
	for (i = 0; i < points * 2; i++)
		o->p[o->count++] = at[i];
	if (points > 0) {
		o->at[0] = at[points * 2 - 2];
		o->at[1] = at[points * 2 - 1];
	}
}

/** Place a point of a glyph in the path of a text. */
static void trace_point(const struct fb_outline *o, const FT_Vector *v,
		float out[2])
{
	out[0] = o->x + v->x / 64.f;
	out[1] = o->y - v->y / 64.f;
}

/** End a shape of a glyph. */
static void trace_end(struct fb_outline *o)
{
	if (o->open)
		trace(o, PLOTTER_PATH_CLOSE, NULL, 0);
	o->open = false;
}

/** Start a shape of a glyph. */
static int trace_move(const FT_Vector *to, void *pw)
{
	float p[2];

	trace_end(pw);
	trace_point(pw, to, p);
	trace(pw, PLOTTER_PATH_MOVE, p, 1);
	((struct fb_outline *) pw)->open = true;
	return 0;
}

/** Add a line of a glyph. */
static int trace_line(const FT_Vector *to, void *pw)
{
	float p[2];

	trace_point(pw, to, p);
	trace(pw, PLOTTER_PATH_LINE, p, 1);
	return 0;
}

/** Add a curve with one control point of a glyph. */
static int trace_conic(const FT_Vector *control, const FT_Vector *to, void *pw)
{
	const struct fb_outline *o = pw;
	float c[2], p[6];
	int i;

	trace_point(o, control, c);
	trace_point(o, to, p + 4);
	for (i = 0; i < 2; i++) {
		p[i] = o->at[i] + (c[i] - o->at[i]) * 2 / 3;
		p[i + 2] = p[i + 4] + (c[i] - p[i + 4]) * 2 / 3;
	}
	trace(pw, PLOTTER_PATH_BEZIER, p, 3);
	return 0;
}

/** Add a curve with two control points of a glyph. */
static int trace_cubic(const FT_Vector *a, const FT_Vector *b,
		const FT_Vector *to, void *pw)
{
	float p[6];

	trace_point(pw, a, p);
	trace_point(pw, b, p + 2);
	trace_point(pw, to, p + 4);
	trace(pw, PLOTTER_PATH_BEZIER, p, 3);
	return 0;
}

/* exported interface documented in framebuffer/font_private.h */
void fb_font_trace(const plot_font_style_t *fstyle, fb_faceid_t *face,
		FT_UInt glyph, int x, int y, bool thick,
		struct fb_outline *out)
{
	static const FT_Outline_Funcs functions = {
		trace_move, trace_line, trace_conic, trace_cubic, 0, 0
	};
	FTC_ScalerRec srec;
	FT_Size size;
	int i;

	fb_font_scaler(fstyle, &srec, face);
	if (srec.width == 0 || FTC_Manager_LookupSize(ft_cmanager, &srec,
			&size) != 0 || FT_Load_Glyph(size->face, glyph,
			FT_LOAD_NO_BITMAP | FT_LOAD_NO_HINTING) != 0 ||
			size->face->glyph->format != FT_GLYPH_FORMAT_OUTLINE)
		return;
	for (i = 0; i < (thick ? 2 : 1); i++) {
		out->x = x + i;
		out->y = y;
		FT_Outline_Decompose(&size->face->glyph->outline, &functions,
				out);
		trace_end(out);
	}
}

/** Get the outline of a text, see struct gui_layout_table. */
static float *fb_font_outline(const plot_font_style_t *fstyle,
		const char *string, size_t length, unsigned int *count)
{
	struct fb_outline out = { 0 };

	fb_font_draw(fstyle, 0, 0, string, length, NULL, &out);
	if (out.failed) {
		free(out.p);
		return NULL;
	}
	*count = out.count;
	return out.p;
}

static struct gui_layout_table layout_table = {
	.width = fb_font_width,
	.position = fb_font_position,
	.split = fb_font_split,
	.metrics = fb_font_metrics,
	.measure = fb_font_measure,
	.ink = fb_font_ink,
	.outline = fb_font_outline,
	.add_font = fb_font_add,
	.remove_fonts = fb_font_remove,
};

struct gui_layout_table *framebuffer_layout_table = &layout_table;


struct gui_utf8_table *framebuffer_utf8_table = NULL;

/*
 * Local Variables:
 * c-basic-offset:8
 * End:
 */
