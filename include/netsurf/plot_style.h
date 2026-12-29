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
 * plotter style interfaces, generic styles and style colour helpers.
 */

#ifndef NETSURF_PLOT_STYLE_H
#define NETSURF_PLOT_STYLE_H

#include <stdbool.h>
#include <stdint.h>
#include <libwapcaplet/libwapcaplet.h>
#include "netsurf/types.h"

/** light grey widget base colour */
#define WIDGET_BASEC 0xd9d9d9

/** black blob colour */
#define WIDGET_BLOBC 0x000000

/** Transparent colour value. */
#define NS_TRANSPARENT 0x01000000

/** 22:10 fixed point */
#define PLOT_STYLE_RADIX (10)

/** Scaling factor for plot styles */
#define PLOT_STYLE_SCALE (1 << PLOT_STYLE_RADIX)

/* type for fixed point numbers */
typedef int32_t plot_style_fixed;

/* Convert an int to fixed point */
#define plot_style_int_to_fixed(v) ((v) << PLOT_STYLE_RADIX)

/* Convert fixed point to int */
#define plot_style_fixed_to_int(v) ((v) >> PLOT_STYLE_RADIX)

/* Convert fixed point to float */
#define plot_style_fixed_to_float(v) (((float)v) / PLOT_STYLE_SCALE)

/* Convert fixed point to double */
#define plot_style_fixed_to_double(v) (((double)v) / PLOT_STYLE_SCALE)

/**
 * Type of plot operation
 */
typedef enum {
	PLOT_OP_TYPE_NONE = 0, /**< No operation */
	PLOT_OP_TYPE_SOLID, /**< Solid colour */
	PLOT_OP_TYPE_DOT, /**< Dotted plot */
	PLOT_OP_TYPE_DASH, /**< Dashed plot */
} plot_operation_type_t;


/** Kinds of paint for paths that are not one colour */
enum plot_paint_type {
	PLOT_PAINT_LINEAR,	/**< Gradient along a line */
	PLOT_PAINT_RADIAL,	/**< Gradient between two circles */
	PLOT_PAINT_TILE,	/**< Picture that is repeated */
	/** Gradient around x1 and y1 that starts at the angle r */
	PLOT_PAINT_CONIC
};

/** What a gradient does before its start and after its end */
enum plot_spread {
	PLOT_SPREAD_PAD,
	PLOT_SPREAD_REFLECT,
	PLOT_SPREAD_REPEAT
};

/** Colour at a place of a gradient */
struct plot_stop {
	float offset;		/**< Place from 0 to 1, never decreasing */
	float part[4];		/**< Red, green, blue, opacity: 0 to 255 */
};

/** What a tile does outside of its own place */
enum plot_edge {
	PLOT_EDGE_REPEAT,	/**< It is there again */
	PLOT_EDGE_STRETCH,	/**< Its last pixels go on */
	PLOT_EDGE_NONE		/**< Nothing is painted */
};

/** Paint for paths that is not one colour */
struct plot_paint {
	enum plot_paint_type type;
	/** Matrix from the space of the paint to that of the path */
	float matrix[6];
	/** Start and end of a line, or centre of the circle and focus */
	float x1, y1, x2, y2;
	float r;		/**< Radius of the circle */
	float focus_r;		/**< Radius of the circle at the focus */
	enum plot_spread spread;
	const struct plot_stop *stop;
	unsigned int stop_count;
	/** Pixels of a tile with red in the lowest byte. The colour is not
	 * multiplied by the opacity. */
	const uint32_t *pixels;
	int columns, rows;	/**< Size of the tile in pixels */
	float width, height;	/**< Size of the tile in its space */
	enum plot_edge edge_x;	/**< At the left and right of a tile */
	enum plot_edge edge_y;	/**< Above and below a tile */
	bool sharp;		/**< Do not mix the pixels of a tile */
};

/** Path that hides all that is outside of it */
struct plot_clip {
	const float *path;
	unsigned int length;
	float matrix[6];	/**< Matrix to the space of the drawn path */
	bool even_odd;
	/** Follows a path that has to be seen as one shape with this one */
	bool joined;
};

/**
 * Plot style for stroke/fill plotters
 */
typedef struct plot_style_s {
	plot_operation_type_t stroke_type; /**< Stroke plot type */
	plot_style_fixed stroke_width; /**< Width of stroke, in pixels */
	colour stroke_colour; /**< Colour of stroke */
	plot_operation_type_t fill_type; /**< Fill plot type */
	colour fill_colour; /**< Colour of fill */
	uint8_t stroke_clear; /**< 255 minus the opacity of a path stroke */
	uint8_t fill_clear; /**< 255 minus the opacity of a path fill */
	bool fill_even_odd; /**< Fill rule for paths */
	bool stroke_round_end; /**< Path strokes have round ends */
	bool stroke_square_end; /**< Path strokes have square ends */
	bool stroke_round_join; /**< Path strokes have round joins */
	bool stroke_bevel_join; /**< Path strokes have flat joins */
	bool stroke_no_dots; /**< Lines without a length have no ends */
	/** Width of a path stroke if it is not 0, stroke_width is too coarse
	 * for paths that a matrix enlarges */
	float stroke_size;
	/** Longest corner of a path stroke in widths, 0 for the usual one */
	float stroke_miter;
	const float *dash; /**< Lengths of dashes and gaps, or NULL */
	unsigned int dash_count; /**< Number of lengths */
	float dash_start; /**< Place in the dashes where paths start */
	const struct plot_paint *fill_paint; /**< Instead of the colour */
	const struct plot_paint *stroke_paint; /**< Instead of the colour */
	const struct plot_clip *clip; /**< Shapes that clip a path, or NULL */
	unsigned int clip_count; /**< Number of these shapes */
} plot_style_t;


/**
 * Generic font family type
 */
typedef enum {
	PLOT_FONT_FAMILY_SANS_SERIF = 0,
	PLOT_FONT_FAMILY_SERIF,
	PLOT_FONT_FAMILY_MONOSPACE,
	PLOT_FONT_FAMILY_CURSIVE,
	PLOT_FONT_FAMILY_FANTASY,
	PLOT_FONT_FAMILY_COUNT /**< Number of generic families */
} plot_font_generic_family_t;


/**
 * Font plot flags
 */
typedef enum {
	FONTF_NONE = 0,
	FONTF_ITALIC = 1,
	FONTF_OBLIQUE = 2,
	FONTF_SMALLCAPS = 4,
	FONTF_LTR = 8, /**< All of the text goes from left to right */
	FONTF_RTL = 16, /**< All of the text goes from right to left */
} plot_font_flags_t;

/** A feature of a font or an axis of a variable font. */
struct plot_font_setting {
	uint32_t tag; /**< Its four letters, the first one in the high byte */
	float value; /**< What it is set to */
	/** Family that the setting is for, or NULL for all */
	lwc_string *family;
};

/** Which letters are small capitals */
enum plot_font_caps {
	PLOT_FONT_CAPS_NONE,
	PLOT_FONT_CAPS_SMALL,
	PLOT_FONT_CAPS_ALL_SMALL,
	PLOT_FONT_CAPS_PETITE,
	PLOT_FONT_CAPS_ALL_PETITE,
	PLOT_FONT_CAPS_UNICASE,
	PLOT_FONT_CAPS_TITLING
};

/** Small letters above or below the line */
enum plot_font_position {
	PLOT_FONT_POSITION_NORMAL,
	PLOT_FONT_POSITION_SUB,
	PLOT_FONT_POSITION_SUPER
};

/** How characters that can be an emoji look */
enum plot_font_emoji {
	PLOT_FONT_EMOJI_NORMAL,
	PLOT_FONT_EMOJI_TEXT,
	PLOT_FONT_EMOJI_EMOJI,
	PLOT_FONT_EMOJI_UNICODE
};

/** A measure of a font that font-size-adjust keeps the same */
enum plot_font_measure {
	PLOT_FONT_MEASURE_NONE,
	PLOT_FONT_MEASURE_EX_HEIGHT,
	PLOT_FONT_MEASURE_CAP_HEIGHT,
	PLOT_FONT_MEASURE_CH_WIDTH,
	PLOT_FONT_MEASURE_IC_WIDTH,
	PLOT_FONT_MEASURE_IC_HEIGHT,
	PLOT_FONT_MEASURE_UNDERLINE_PLACE,
	PLOT_FONT_MEASURE_UNDERLINE_SIZE
};

/**
 * What a style says about its font besides the usual.
 *
 * Styles that say the same share one of these, so that the pointers can be
 * compared. They are never changed or freed.
 */
struct plot_font_details {
	/** Features to turn on or off, a later one wins. Those from
	 * late_features on are stronger than letter spacing. */
	const struct plot_font_setting *features;
	const struct plot_font_setting *axes; /**< Axes, a later one wins */
	unsigned int feature_count; /**< Number of features */
	unsigned int late_features; /**< Those from font-variant and so on */
	unsigned int axis_count; /**< Number of axes */
	const char *language; /**< Language of the text, or NULL */
	/** OpenType name of a language that is used instead, or NULL */
	const char *system;
	float stretch; /**< Width of the letters in percent, 100 is normal */
	float angle; /**< Slant in degrees if the style is oblique */
	float adjust; /**< Size of the measure in parts of the font size */
	uint8_t measure; /**< An enum plot_font_measure */
	uint8_t caps; /**< An enum plot_font_caps */
	uint8_t position; /**< An enum plot_font_position */
	uint8_t emoji; /**< An enum plot_font_emoji */
	bool kerning; /**< Kerning was asked for, also around spaces */
	bool no_optical; /**< The size does not change the optical size */
	bool no_bold; /**< Do not make bold letters from others */
	bool no_slant; /**< Do not slant letters */
	bool no_caps; /**< Do not make small capitals from capitals */
	bool no_position; /**< Do not make letters above or below the line */
	bool adjust_font; /**< The size of the first font is the measure */
};

/** How the letters of a text stand on their line. */
enum plot_font_turn {
	PLOT_FONT_FLAT, /**< horizontal text */
	PLOT_FONT_MIXED, /**< turned to the right, wide letters stand upright */
	PLOT_FONT_RIGHT, /**< all are turned to the right */
	PLOT_FONT_LEFT, /**< all are turned to the left */
	PLOT_FONT_UPRIGHT /**< all stand upright */
};

/**
 * Font style for plotting
 */
typedef struct plot_font_style {
	/**
	 * Array of pointers to font families.
	 *
	 * May be NULL.  Array is NULL terminated.
	 */
	lwc_string * const * families;
	plot_font_generic_family_t family; /**< Generic family to plot with */
	plot_style_fixed size; /**< Font size, in pt */
	int weight; /**< Font weight: value in range [1,1000] as per CSS */
	plot_font_flags_t flags; /**< Font flags */
	colour background; /**< Background colour to blend to, if appropriate */
	colour foreground; /**< Colour of text */
	const void *document; /**< Page whose own fonts may be used, or NULL */
	/** Pixels to add after each character, times 1024 */
	int letter_spacing;
	int word_spacing; /**< The same for each space */
	int stretch; /**< The same where a justified line can grow */
	bool stretch_all; /**< A justified line can grow after all characters */
	const struct plot_font_details *details; /**< More, or NULL if usual */
	uint8_t turn; /**< An enum plot_font_turn */
	bool turned; /**< Paint as turn says, or else as horizontal text */
	/** Scale since the text was measured, 0 if it never changed */
	float zoom;
	plot_style_fixed measured; /**< Font size that the text was measured with */
} plot_font_style_t;

/**
 * Scale the font of text that was measured before. Its letters keep their
 * places in the scaled text.
 */
static inline void plot_font_style_scale(plot_font_style_t *style, float scale)
{
	if (scale == 1.0f)
		return;
	if (style->zoom == 0) {
		style->zoom = 1;
		style->measured = style->size;
	}
	style->zoom *= scale;
	style->size *= scale;
	style->letter_spacing *= scale;
	style->word_spacing *= scale;
	style->stretch *= scale;
}


/** What a font of a page is for. */
struct plot_font_face {
	const void *document; /**< The page */
	const void *owner; /**< Who gave the font */
	lwc_string *family; /**< Name of its family */
	int weight_min; /**< Smallest weight that it has */
	int weight_max; /**< Largest weight that it has */
	bool italic; /**< It is an italic font */
	bool any_weight; /**< The range of weights was not told */
	bool any_width; /**< The range of widths was not told */
	bool any_angle; /**< The slant was not told */
	float width_min; /**< Smallest width of its letters in percent */
	float width_max; /**< Largest width of its letters */
	float angle_min; /**< Smallest slant in degrees, 0 if it has none */
	float angle_max; /**< Largest slant in degrees */
	float size_adjust; /**< Size of its letters in percent */
	float ascent; /**< Ascent in percent of the size, or less than 0 */
	float descent; /**< Descent in percent of the size, or less than 0 */
	float line_gap; /**< Line gap in percent of the size, or less than 0 */
	const struct plot_font_details *details; /**< Settings, or NULL */
	const uint32_t *ranges; /**< First and last character of each range */
	size_t range_count; /**< Number of ranges, 0 for all characters */
	int order; /**< Place in the style sheets, a later one goes first */
};

/** What a style asks of a font in a family. */
struct plot_font_want {
	int weight; /**< The weight */
	bool italic; /**< An italic font */
	float angle; /**< Slant in degrees if it is not italic, 0 for none */
	float width; /**< Width of the letters in percent */
};

/**
 * Tell what a style asks of a font.
 *
 * \param weight   weight of the style
 * \param flags    flags of the style
 * \param details  more of the style, or NULL
 * \param want     updated to what it asks
 */
void plot_font_wanted(int weight, plot_font_flags_t flags,
		const struct plot_font_details *details,
		struct plot_font_want *want);

/**
 * Tell how badly a font fits a style.
 *
 * \param face  what the font is for
 * \param want  what the style asks
 * \return a number that is smaller for a better font
 */
int64_t plot_font_misfit(const struct plot_font_face *face,
		const struct plot_font_want *want);

/* Darken a colour by taking seven eighths of each channel's intensity */
#define half_darken_colour(c1)						\
	((((7 * (c1 & 0xff00ff)) >> 3) & 0xff00ff) |			\
	 (((7 * (c1 & 0x00ff00)) >> 3) & 0x00ff00))

/* Darken a colour by taking three quarters of each channel's intensity */
#define darken_colour(c1)						\
	((((3 * (c1 & 0xff00ff)) >> 2) & 0xff00ff) |			\
	 (((3 * (c1 & 0x00ff00)) >> 2) & 0x00ff00))

/* Darken a colour by taking nine sixteenths of each channel's intensity */
#define double_darken_colour(c1)					\
	((((9 * (c1 & 0xff00ff)) >> 4) & 0xff00ff) |			\
	 (((9 * (c1 & 0x00ff00)) >> 4) & 0x00ff00))

/* Lighten a colour by taking seven eighths of each channel's intensity
 * and adding a full one eighth intensity */
#define half_lighten_colour(c1)						\
	(((((7 * (c1 & 0xff00ff)) >> 3) + 0x200020) & 0xff00ff) |	\
	 ((((7 * (c1 & 0x00ff00)) >> 3) + 0x002000) & 0x00ff00))

/* Lighten a colour by taking 12/16ths of each channel's intensity
 * and adding a full 4/16ths intensity */
#define lighten_colour(c1)						\
	(((((3 * (c1 & 0xff00ff)) >> 2) + 0x400040) & 0xff00ff) |	\
	 ((((3 * (c1 & 0x00ff00)) >> 2) + 0x004000) & 0x00ff00))

/* Lighten a colour by taking 9/16ths of each channel's intensity
 * and adding a full 7/16ths intensity */
#define double_lighten_colour(c1)					\
	(((((9 * (c1 & 0xff00ff)) >> 4) + 0x700070) & 0xff00ff) |	\
	 ((((9 * (c1 & 0x00ff00)) >> 4) + 0x007000) & 0x00ff00))

/* Blend two colours by taking half the intensity of each channel in the first
 * colour and adding them to half the intensity of each channel in the second
 * colour */
#define blend_colour(c0, c1)						\
	(((((c0 & 0xff00ff) + (c1 & 0xff00ff)) >> 1) & 0xff00ff) |	\
	 ((((c0 & 0x00ff00) + (c1 & 0x00ff00)) >> 1) & 0x00ff00))

/**
 * Obtain the luminance of a colour according to ITU BT.601
 *
 * ITU BT.601 formula is
 * Y = 0.299 R + 0.587 G + 0.114 B
 * actual values are
 * Y = 76/255 R + 150/255 G + 29/255 B
 * Y = 0.298 R + 0.588 G + 0.113 B
 *
 * @note if additional performance is required this could be altered to
 *       Y = 0.375 R + 0.5 G + 0.125 B
 *       with
 *       Y = (R << 1 + R + G << 2 + B) >> 3
 */
#define colour_lightness(c0)						\
	((((c0 & 0x0000ff) *  77) >>  8) +				\
	 (((c0 & 0x00ff00) * 151) >> 16) +				\
	 (((c0 & 0xff0000) *  30) >> 24))

/* Choose either black or white, depending on which is nearest to the
 * percieved lightness of the supplied colour, c0. */
#define colour_to_bw_nearest(c0)					\
	((colour_lightness(c0) > (0xff / 2)) ? 0xffffff : 0x000000)

/* Choose either black or white, depending on which is furthest from the
 * percieved lightness of the supplied colour, c0. */
#define colour_to_bw_furthest(c0)					\
	((colour_lightness(c0) > (0xff / 2)) ? 0x000000 : 0xffffff)

/* Mix two colours according to the proportion given by p, where 0 <= p <= 255
 * p = 0 gives result ==> c1,  p = 255 gives result ==> c0 */
#define mix_colour(c0, c1, p)						\
	((((((c1 & 0xff00ff) * (255 - p)) +				\
	    ((c0 & 0xff00ff) * (      p))   ) >> 8) & 0xff00ff) |	\
	 (((((c1 & 0x00ff00) * (255 - p)) +				\
	    ((c0 & 0x00ff00) * (      p))   ) >> 8) & 0x00ff00))

/* Get the red channel from a colour */
#define red_from_colour(c)						\
	((c      ) & 0xff)

/* Get the green channel from a colour */
#define green_from_colour(c)						\
	((c >>  8) & 0xff)

/* Get the blue channel from a colour */
#define blue_from_colour(c)						\
	((c >> 16) & 0xff)

/* Swap red and blue channels in a colour */
#define colour_rb_swap(c)						\
	(((0x000000ff & c) << 16) |					\
	 ((0x0000ff00 & c)      ) |					\
	 ((0x00ff0000 & c) >> 16))

/** Colour components */
enum plot_colour_component {
	PLOT_COLOUR_COMPONENT_RED,
	PLOT_COLOUR_COMPONENT_GREEN,
	PLOT_COLOUR_COMPONENT_BLUE,
	PLOT_COLOUR_COMPONENT_ALPHA,
};

/**
 * Engorge a particular colour channel.
 *
 * \param[in] col   The colour to engorge a component of.
 * \param[in] dark  Whether col is a dark colour.
 * \param[in] comp  Colour component to engorge.
 */
static inline colour colour_engorge_component(
		colour col,
		bool dark,
		enum plot_colour_component comp)
{
	static const colour msk[PLOT_COLOUR_COMPONENT_ALPHA] = {
		[PLOT_COLOUR_COMPONENT_RED]   = 0x0000ff,
		[PLOT_COLOUR_COMPONENT_GREEN] = 0x00ff00,
		[PLOT_COLOUR_COMPONENT_BLUE]  = 0xff0000,
	};
	colour d = dark ? darken_colour(col) : double_darken_colour(col);
	colour l = dark ? double_lighten_colour(col) : lighten_colour(col);

	assert(comp < PLOT_COLOUR_COMPONENT_ALPHA);

	return (msk[comp] & l) | (~msk[comp] & d);
}


/* global fill styles */
extern plot_style_t *plot_style_fill_white;
extern plot_style_t *plot_style_fill_red;
extern plot_style_t *plot_style_fill_black;


/* Box model debug outline styles for content, padding and margin edges */
extern plot_style_t const * const plot_style_content_edge;
extern plot_style_t const * const plot_style_padding_edge;
extern plot_style_t const * const plot_style_margin_edge;


/* Broken object replacement styles */
extern plot_style_t const * const plot_style_broken_object;
extern plot_font_style_t const * const plot_fstyle_broken_object;


/* other styles */
extern plot_style_t *plot_style_caret;
extern plot_style_t *plot_style_fill_wbasec;
extern plot_style_t *plot_style_fill_darkwbasec;
extern plot_style_t *plot_style_fill_lightwbasec;
extern plot_style_t *plot_style_fill_wblobc;
extern plot_style_t *plot_style_stroke_wblobc;
extern plot_style_t *plot_style_stroke_darkwbasec;
extern plot_style_t *plot_style_stroke_lightwbasec;


/* Default font style */
extern plot_font_style_t const * const plot_style_font;


#endif
