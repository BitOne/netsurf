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
 * Implementation of the drawing of background layers, corners and shadows.
 *
 * The values come as text from libcss, which has checked them and has written
 * them in one form, see libcss/src/parse/properties/layers.c.
 */

#include <math.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <libcss/libcss.h>

#include "utils/utils.h"
#include "utils/nsurl.h"
#include "netsurf/bitmap.h"
#include "netsurf/plotters.h"
#include "netsurf/plot_style.h"
#include "netsurf/content.h"
#include "content/hlcache.h"
#include "content/content_protected.h"
#include "content/handlers/css/utils.h"
#include "content/handlers/image/svg.h"
#include "desktop/gui_internal.h"
#include "desktop/scrollbar.h"
#include "html/html.h"
#include "html/private.h"
#include "html/box.h"
#include "html/box_inspect.h"
#include "html/object.h"
#include "html/redraw_layers.h"
#include "html/redraw_group.h"
#include "html/picture.h"
#include "html/filter.h"
#include "html/transform.h"

/** Largest number of pixels of a picture made here */
#define MAX_PIXELS (1 << 22)

/** What the parser writes for a set of pictures without a usable one */
#define NO_PICTURE "linear-gradient(#00000000)"

/** Most colours of a gradient */
#define MAX_STOPS 256

/** Colours that are made between two colours of a gradient */
#define STEPS 16

/** Function that gives the text of a property */
typedef uint8_t (*text_getter)(const css_computed_style *style,
		lwc_string **text);

/** Colour with parts from 0 to 1, multiplied by the opacity */
struct paint_colour {
	float r, g, b, a;
};

/** One colour of a gradient */
struct stop {
	struct paint_colour colour;
	float at;
	bool placed;
	bool hint;	/**< no colour, the middle between its neighbours */
};

/** Gradient that is ready to be drawn */
struct gradient {
	char kind;		/**< l, r or c */
	bool repeating;
	struct stop stop[MAX_STOPS];
	int count;
	float x, y;		/**< centre, or start of the line */
	float dx, dy;		/**< direction for a step of one pixel */
	float rx, ry;		/**< radii */
	float from;		/**< first angle in turns */
	char space[40];		/**< colour space, empty for sRGB */
};

/** Area with fractions */
struct area {
	float x, y, w, h;
};

/** Get the text of a property of a box, NULL when it has its usual value. */
static const char *value_of(const struct box *box,
		lwc_string *(*get)(const css_computed_style *style))
{
	lwc_string *text = box->style == NULL ? NULL : get(box->style);

	return text == NULL ? NULL : lwc_string_data(text);
}

/** Get the text of a property, NULL when it has its usual value. */
static const char *text_of(const struct box *box, text_getter get)
{
	lwc_string *text = NULL;

	if (box->style == NULL || get(box->style, &text) == 0 || text == NULL)
		return NULL;
	return lwc_string_data(text);
}

/** Parts of a layer that are kept as text */
enum layer_part {
	PART_IMAGES,
	PART_SIZES,
	PART_ORIGINS,
	PART_CLIPS,
	PART_POSITIONS,
	PART_REPEATS,
	PART_ATTACHMENTS
};

/**
 * Get a part of the layers of a background, or of a mask.
 *
 * \param p       state
 * \param source  box with the style
 * \param part    the part
 * \return the text, NULL when it has its usual value
 */
static const char *layer_text(const struct html_paint *p,
		const struct box *source, enum layer_part part)
{
	static const text_getter getters[] = {
		css_computed_background_images,
		css_computed_background_size,
		css_computed_background_origin,
		css_computed_background_clip,
		css_computed_background_positions,
		css_computed_background_repeats,
		css_computed_background_attachment
	};
	const char *usual = NULL;
	lwc_string *text = NULL;

	if (p->mask == false)
		return text_of(source, getters[part]);
	switch (part) {
	case PART_IMAGES:
		text = css_computed_mask_image(source->style);
		break;
	case PART_SIZES:
		text = css_computed_mask_size(source->style);
		break;
	case PART_ORIGINS:
		text = css_computed_mask_origin(source->style);
		usual = "border-box";
		break;
	case PART_POSITIONS:
		text = css_computed_mask_position(source->style);
		usual = "0% 0%";
		break;
	case PART_REPEATS:
		text = css_computed_mask_repeat(source->style);
		usual = "repeat repeat";
		break;
	case PART_CLIPS:
		text = css_computed_mask_clip(source->style);
		break;
	default:
		break;
	}
	return text == NULL ? usual : lwc_string_data(text);
}

/** Find the end of an item of a list. */
static const char *item_end(const char *s)
{
	int depth = 0;
	bool quoted = false;

	for (; *s != 0; s++) {
		if (*s == '"')
			quoted = !quoted;
		else if (quoted)
			continue;
		else if (*s == '(')
			depth++;
		else if (*s == ')')
			depth--;
		else if (*s == ',' && depth == 0)
			break;
	}
	return s;
}

/** Count the items of a list. */
static int count_items(const char *s)
{
	int n = 1;

	for (s = item_end(s); *s != 0; s = item_end(s + 1))
		n++;
	return n;
}

/** Get an item of a list, which starts again after its end. */
static const char *item_at(const char *s, int i)
{
	i %= count_items(s);
	while (i-- > 0)
		s = item_end(s) + 2;
	return s;
}

/** Take a word when it is next, and the space after it. */
static bool take(const char **s, const char *word)
{
	size_t length = strlen(word);

	if (strncmp(*s, word, length) != 0)
		return false;
	*s += length;
	*s += **s == ' ';
	return true;
}

/** Read a length in pixels and the space after it. */
static float read_length(const struct html_paint *p, const char **s,
		float whole)
{
	static const struct { char name[5]; css_unit unit; } units[] = {
		{ "px", CSS_UNIT_PX }, { "ex", CSS_UNIT_EX },
		{ "em", CSS_UNIT_EM }, { "in", CSS_UNIT_IN },
		{ "cm", CSS_UNIT_CM }, { "mm", CSS_UNIT_MM },
		{ "pt", CSS_UNIT_PT }, { "pc", CSS_UNIT_PC },
		{ "ch", CSS_UNIT_CH }, { "rem", CSS_UNIT_REM },
		{ "lh", CSS_UNIT_LH },
		{ "rlh", CSS_UNIT_RLH }, { "cap", CSS_UNIT_CAP },
		{ "ic", CSS_UNIT_IC }, { "rex", CSS_UNIT_REX },
		{ "rch", CSS_UNIT_RCH }, { "rcap", CSS_UNIT_RCAP }, { "vh", CSS_UNIT_VH },
		{ "vw", CSS_UNIT_VW }, { "vi", CSS_UNIT_VI },
		{ "vb", CSS_UNIT_VB }, { "vmin", CSS_UNIT_VMIN },
		{ "vmax", CSS_UNIT_VMAX }, { "q", CSS_UNIT_Q }
	};
	char *end;
	float v;
	size_t n, i;

	if (strncmp(*s, "calc#", 5) == 0) {
		v = FIXTOFLT(css_unit_len2device_px_of(p->box->style,
				&p->c->unit_len_ctx, strtol(*s + 5, &end, 10),
				CSS_UNIT_CALC, FLTTOFIX(whole / p->scale))) *
				p->scale;
		*s = end + (*end == ' ');
		return v;
	}
	if (p->c->unit_len_ctx.device_dpi == INTTOFIX(96) &&
			(*s)[0] >= '0' && (*s)[0] <= '9' && ((*s)[1] == ' ' ||
			(*s)[1] == '\0' || ((*s)[1] == 'p' && (*s)[2] == 'x' &&
			((*s)[3] == ' ' || (*s)[3] == '\0' ||
			(*s)[3] == ',')))) {
		v = (*s)[0] - '0';
		*s += 1;
		if (**s == 'p') {
			v *= p->scale;
			*s += 2;
		}
		*s += **s == ' ';
		return v;
	}
	v = strtof(*s, &end);
	n = strspn(end, "abcdefghijklmnopqrstuvwxyz");

	if (*end == '%') {
		v = v * whole / 100;
		n = 1;
	} else {
		for (i = 0; i < NOF_ELEMENTS(units); i++)
			if (strlen(units[i].name) == n && strncmp(end,
					units[i].name, n) == 0)
				v *= FIXTOFLT(css_unit_len2device_px(
						p->box->style,
						&p->c->unit_len_ctx,
						INTTOFIX(64), units[i].unit)) *
						p->scale / 64;
	}
	*s = end + n;
	*s += **s == ' ';
	return v;
}

/** Read a colour and the space after it. */
static struct paint_colour read_colour(const struct html_paint *p,
		const char **s)
{
	struct paint_colour out;
	css_color v = 0;
	char *end;

	if (**s == '#') {
		v = strtoul(*s + 1, &end, 16);
		*s = end;
	} else {
		css_computed_color(p->box->style, &v);
		*s += strlen("currentcolor");
	}
	*s += **s == ' ';
	out.a = (v >> 24) / 255.f;
	out.r = ((v >> 16) & 255) / 255.f * out.a;
	out.g = ((v >> 8) & 255) / 255.f * out.a;
	out.b = (v & 255) / 255.f * out.a;
	return out;
}

/** Turn a colour into a pixel of a bitmap. */
static inline uint32_t pixel(struct paint_colour c)
{
	float k = c.a > 0 ? 255 / c.a : 0;

	return (uint32_t) (c.a * 255 + .5f) << 24 |
			(uint32_t) (c.b * k + .5f) << 16 |
			(uint32_t) (c.g * k + .5f) << 8 |
			(uint32_t) (c.r * k + .5f);
}

/** Make a bitmap. The pixels are not set. */
static struct bitmap *make_bitmap(int w, int h, uint32_t **row, int *stride)
{
	struct bitmap *b;

	if (w <= 0 || h <= 0 || (int64_t) w * h > MAX_PIXELS)
		return NULL;
	b = guit->bitmap->create(w, h, BITMAP_NONE);
	if (b == NULL)
		return NULL;
	*row = (uint32_t *) (void *) guit->bitmap->get_buffer(b);
	*stride = guit->bitmap->get_rowstride(b) / 4;
	return b;
}

/** Draw a bitmap made here. */
static bool show_bitmap(const struct html_paint *p, struct bitmap *b,
		const struct rect *clip, int x, int y, int w, int h,
		bitmap_flags_t flags)
{
	nserror res;

	guit->bitmap->modified(b);
	res = p->ctx->plot->clip(p->ctx, clip);
	if (res == NSERROR_OK)
		res = p->ctx->plot->bitmap(p->ctx, b, x, y, w, h, 0xffffff,
				flags);
	if (res == NSERROR_OK && p->ctx->plot->flush != NULL)
		res = p->ctx->plot->flush(p->ctx);
	return res == NSERROR_OK;
}

/** Draw a bitmap made here and free it. */
static bool draw_bitmap(const struct html_paint *p, struct bitmap *b,
		const struct rect *clip, int x, int y, int w, int h,
		bitmap_flags_t flags)
{
	bool ok = show_bitmap(p, b, clip, x, y, w, h, flags);

	guit->bitmap->destroy(b);
	return ok;
}

/* exported function documented in html/redraw_layers.h */
struct bitmap *html_paint_keep(const struct redraw_context *ctx,
		const struct rect *area)
{
	uint32_t *row;
	int stride;
	struct bitmap *b;

	if (ctx->plot->read == NULL)
		return NULL;
	b = make_bitmap(area->x1 - area->x0, area->y1 - area->y0, &row,
			&stride);
	if (b != NULL && ctx->plot->read(ctx, area, row, stride) !=
			NSERROR_OK) {
		guit->bitmap->destroy(b);
		return NULL;
	}
	return b;
}

/* exported function documented in html/redraw_layers.h */
bool html_paint_restore(const struct redraw_context *ctx,
		struct bitmap *before, const struct rect *area, bool again)
{
	nserror res;

	guit->bitmap->modified(before);
	res = ctx->plot->clip(ctx, area);
	if (res == NSERROR_OK)
		res = ctx->plot->bitmap(ctx, before, area->x0, area->y0,
				area->x1 - area->x0, area->y1 - area->y0,
				0xffffff, BITMAPF_NONE);
	if (res == NSERROR_OK && ctx->plot->flush != NULL)
		res = ctx->plot->flush(ctx);
	if (again == false)
		guit->bitmap->destroy(before);
	return res == NSERROR_OK;
}

/** Cut an area so that it is inside another one. */
static bool cut(struct rect *r, const struct rect *by)
{
	r->x0 = max(r->x0, by->x0);
	r->y0 = max(r->y0, by->y0);
	r->x1 = min(r->x1, by->x1);
	r->y1 = min(r->y1, by->y1);
	return r->x0 < r->x1 && r->y0 < r->y1;
}

/* exported function documented in html/redraw_layers.h */
bool html_paint_has_image(const struct box *box)
{
	return box->background != NULL || text_of(box,
			css_computed_background_images) != NULL;
}

/* exported function documented in html/redraw_layers.h */
bool html_paint_has_layers(const struct box *box)
{
	float w, h, ratio;

	return text_of(box, css_computed_background_images) != NULL ||
			(box->background != NULL && svg_own_size(
			hlcache_handle_get_content(box->background), &w, &h,
			&ratio)) || text_of(box, css_computed_background_clip)
			!= NULL || text_of(box,
			css_computed_background_attachment) != NULL ||
			(box->background != NULL && (text_of(box,
			css_computed_background_size) != NULL || text_of(box,
			css_computed_background_origin) != NULL || text_of(box,
			css_computed_background_positions) != NULL ||
			text_of(box, css_computed_background_repeats) !=
			NULL));
}

/* exported function documented in html/redraw_layers.h */
bool html_paint_is_fixed(const struct box *box)
{
	const char *list = text_of(box, css_computed_background_attachment);

	return list != NULL && strstr(list, "fixed") != NULL &&
			html_box_has_transform(box) == false &&
			html_transform_above(box) == NULL;
}

/* exported function documented in html/redraw_layers.h */
bool html_paint_has_shape(const struct box *box)
{
	return text_of(box, css_computed_box_shadow) != NULL ||
			value_of(box, css_computed_border_image_source) !=
			NULL ||
			text_of(box, css_computed_border_top_left_radius) !=
			NULL || text_of(box,
			css_computed_border_top_right_radius) != NULL ||
			text_of(box, css_computed_border_bottom_right_radius)
			!= NULL || text_of(box,
			css_computed_border_bottom_left_radius) != NULL;
}

/** Whether a picture is a part of the page itself, like url(#id). */
static bool is_local(const struct html_content *c, const char *image)
{
	const char *base = nsurl_access(content_get_url(
			(struct content *) &c->base));
	size_t length = strcspn(base, "#");

	return strncmp(image, "url(\"", 5) == 0 && (image[5] == '#' ||
			(strncmp(image + 5, base, length) == 0 &&
			image[5 + length] == '#'));
}

/** Start to fetch the pictures of a list of layers. */
static bool fetch_list(struct html_content *c, struct box *box,
		const char *list)
{
	int i, count = list == NULL ? 0 : count_items(list);
	bool ok = true;

	for (i = 0; i < count && ok; i++) {
		const char *image = item_at(list, i);
		struct content_html_object *o;
		nsurl *url;
		char *s;

		if (strncmp(image, "url(\"", 5) != 0 || is_local(c, image))
			continue;
		image += 5;
		s = strndup(image, strcspn(image, "\""));
		if (s == NULL)
			return false;
		if (nsurl_create(s, &url) == NSERROR_OK) {
			for (o = c->object_list; o != NULL; o = o->next)
				if (o->box == box && o->background &&
						nsurl_compare(o->url, url,
						NSURL_COMPLETE))
					break;
			if (o == NULL)
				ok = html_fetch_object(c, url, box,
						CONTENT_IMAGE, true);
			nsurl_unref(url);
		}
		free(s);
	}
	return ok;
}

/* exported function documented in html/redraw_layers.h */
bool html_paint_fetch(struct html_content *c, struct box *box)
{
	lwc_string *mask = box->style == NULL ? NULL :
			css_computed_mask_image(box->style);

	return html_filter_fetch(c, box) && fetch_list(c, box, text_of(box,
			css_computed_background_images)) &&
			fetch_list(c, box, value_of(box,
			css_computed_border_image_source)) &&
			(mask == NULL || fetch_list(c, box,
			lwc_string_data(mask)));
}

/** Give places to the colours of a gradient that have none. */
static void place_stops(struct gradient *g)
{
	struct stop *s = g->stop;
	float last;
	int i, j;

	if (s[0].placed == false) {
		s[0].at = 0;
		s[0].placed = true;
	}
	if (s[g->count - 1].placed == false) {
		s[g->count - 1].at = 1;
		s[g->count - 1].placed = true;
	}
	last = s[0].at;
	for (i = 1; i < g->count; i++) {
		if (s[i].placed == false)
			continue;
		s[i].at = max(s[i].at, last);
		last = s[i].at;
	}
	for (i = 1; i < g->count; i = j + 1) {
		for (j = i; s[j].placed == false; j++)
			;
		for (; i < j; i++) {
			s[i].at = s[i - 1].at + (s[j].at - s[i - 1].at) /
					(j - i + 1);
			s[i].placed = true;
		}
	}
}

/** Turn a colour into a number for the mixer. */
static uint32_t whole_colour(struct paint_colour c)
{
	float k = c.a > 0 ? 255 / c.a : 0;

	return (uint32_t) (c.a * 255 + .5f) << 24 |
			(uint32_t) (c.r * k + .5f) << 16 |
			(uint32_t) (c.g * k + .5f) << 8 |
			(uint32_t) (c.b * k + .5f);
}

/** Mix two colours of a gradient. */
static struct paint_colour mix_stops(const struct gradient *g,
		struct paint_colour a, struct paint_colour b, float k)
{
	struct paint_colour out;
	uint32_t v;

	if (g->space[0] == 0) {
		out.r = a.r + (b.r - a.r) * k;
		out.g = a.g + (b.g - a.g) * k;
		out.b = a.b + (b.b - a.b) * k;
		out.a = a.a + (b.a - a.a) * k;
		return out;
	}
	v = css_mix_colours(g->space, whole_colour(a), whole_colour(b), k);
	out.a = (v >> 24) / 255.f;
	out.r = ((v >> 16) & 255) / 255.f * out.a;
	out.g = ((v >> 8) & 255) / 255.f * out.a;
	out.b = (v & 255) / 255.f * out.a;
	return out;
}

/** Add colours between the ones that are not mixed in the plain way. */
static void add_steps(struct gradient *g)
{
	struct stop *from;
	int count = g->count, i, j, next;

	for (i = 0; i < count && g->stop[i].hint == false; i++)
		;
	if (count < 2 || (i == count && g->space[0] == 0))
		return;
	from = malloc(count * sizeof(*from));
	if (from == NULL)
		return;
	memcpy(from, g->stop, count * sizeof(*from));
	g->count = 0;
	for (i = 0; i < count; i = next) {
		float middle = .5f, room;

		g->stop[g->count++] = from[i];
		next = i + 1;
		if (next < count && from[next].hint)
			next++;
		if (next >= count)
			break;
		room = from[next].at - from[i].at;
		if (room <= 0 || (next == i + 1 && g->space[0] == 0) ||
				g->count + STEPS + 2 * (count - i) >=
				MAX_STOPS)
			continue;
		if (next == i + 2)
			middle = (from[i + 1].at - from[i].at) / room;
		for (j = 1; j < STEPS; j++) {
			struct stop *s = &g->stop[g->count++];
			float k = (float) j / STEPS;

			s->at = from[i].at + room * k;
			s->placed = true;
			s->hint = false;
			k = middle <= 0 ? 1 : middle >= 1 ? 0 : powf(k,
					logf(.5f) / logf(middle));
			s->colour = mix_stops(g, from[i].colour,
					from[next].colour, k);
		}
	}
	free(from);
}

/** Read the colours of a gradient. */
static void read_stops(const struct html_paint *p, const char *s,
		struct gradient *g, float length)
{
	while (*s != ')' && g->count < MAX_STOPS - 1) {
		struct stop *stop = &g->stop[g->count++];

		stop->hint = *s != '#' && *s != 'c';
		if (stop->hint == false)
			stop->colour = read_colour(p, &s);
		while (*s != ',' && *s != ')') {
			const char *unit = s + strspn(s, "+-.0123456789");
			float at;

			if (g->kind == 'c' && *unit == 'd') {
				at = strtof(s, NULL) / 360;
				s = unit + 3;
				s += *s == ' ';
			} else {
				at = read_length(p, &s, length) /
						(length > 0 ? length : 1);
			}
			if (stop->placed && g->count < MAX_STOPS - 1) {
				g->stop[g->count] = *stop;
				stop = &g->stop[g->count++];
			}
			stop->at = at;
			stop->placed = true;
		}
		if (*s == ',')
			s += 2;
	}
	if (g->count > 0) {
		place_stops(g);
		add_steps(g);
	}
}

/** Read one part of a position and the space after it. */
static float read_position(const struct html_paint *p, const char **s,
		float space, float whole)
{
	bool far = take(s, "right") || take(s, "bottom");
	const char *unit = *s + strspn(*s, "+-.0123456789");
	float v = read_length(p, s, *unit == '%' || *unit == 'c' ?
			space : whole);

	return far ? space - v : v;
}

/** Read a gradient for an area of a size. */
static bool read_gradient(const struct html_paint *p, const char *s,
		float w, float h, struct gradient *g)
{
	float length = 1, angle, n;
	int i;

	memset(g, 0, sizeof(*g));
	g->repeating = take(&s, "repeating-");
	g->kind = *s;
	s = strchr(s, '(') + 1;
	if (take(&s, "in ")) {
		i = strcspn(s, ",");
		if (i < (int) sizeof(g->space))
			memcpy(g->space, s, i);
		s += i + 2;
	}
	if (g->kind == 'l') {
		angle = (float) M_PI;
		if (take(&s, "to ")) {
			float dx = 0, dy = 0;

			for (i = 0; i < 2; i++) {
				if (take(&s, "right"))
					dx = 1;
				else if (take(&s, "left"))
					dx = -1;
				else if (take(&s, "bottom"))
					dy = 1;
				else if (take(&s, "top"))
					dy = -1;
			}
			angle = dx != 0 && dy != 0 ? atan2f(dx * h, -dy * w) :
					atan2f(dx, -dy);
			s += 2;
		} else if (*s != '#' && *s != 'c') {
			angle = strtof(s, NULL) * (float) M_PI / 180;
			s = strchr(s, ',') + 2;
		}
		g->dx = sinf(angle);
		g->dy = -cosf(angle);
		if (fabsf(g->dx) < 1e-5f)
			g->dx = 0;
		if (fabsf(g->dy) < 1e-5f)
			g->dy = 0;
		length = fabsf(w * g->dx) + fabsf(h * g->dy);
		if (length <= 0)
			return false;
		g->x = w / 2 - g->dx * length / 2;
		g->y = h / 2 - g->dy * length / 2;
		g->dx /= length;
		g->dy /= length;
	} else if (g->kind == 'r') {
		bool circle = take(&s, "circle"), side = false, near = false;
		bool sized = false;

		g->x = w / 2;
		g->y = h / 2;
		if (circle || take(&s, "ellipse")) {
			near = take(&s, "closest-");
			if (near || take(&s, "farthest-")) {
				side = take(&s, "side");
				if (side == false)
					take(&s, "corner");
			} else {
				g->rx = read_length(p, &s, w);
				g->ry = circle ? g->rx :
						read_length(p, &s, h);
				sized = true;
			}
			take(&s, "at ");
			g->x = read_position(p, &s, w, w);
			g->y = read_position(p, &s, h, h);
			s += *s == ',' ? 2 : 0;
		}
		if (sized == false) {
			float l = fabsf(g->x), r = fabsf(w - g->x);
			float t = fabsf(g->y), b = fabsf(h - g->y);

			g->rx = near ? min(l, r) : max(l, r);
			g->ry = near ? min(t, b) : max(t, b);
			if (circle && side)
				g->rx = g->ry = near ? min(g->rx, g->ry) :
						max(g->rx, g->ry);
			else if (circle)
				g->rx = g->ry = hypotf(g->rx, g->ry);
			else if (side == false)
				g->rx *= (float) M_SQRT2,
						g->ry *= (float) M_SQRT2;
		}
		g->rx = max(g->rx, 0.01f);
		g->ry = max(g->ry, 0.01f);
		length = g->rx;
	} else {
		g->x = w / 2;
		g->y = h / 2;
		if (take(&s, "from ")) {
			g->from = strtof(s, NULL) / 360;
			s = strchr(s, ' ') + 1;
			take(&s, "at ");
			g->x = read_position(p, &s, w, w);
			g->y = read_position(p, &s, h, h);
			s += *s == ',' ? 2 : 0;
		}
	}
	read_stops(p, s, g, length);
	if (g->count == 0)
		return false;
	n = g->stop[g->count - 1].at - g->stop[0].at;
	if (g->repeating && n <= 0)
		g->repeating = false;
	return true;
}

/** Get the colour of a gradient at a place on its line. */
static inline uint32_t colour_at(const struct gradient *g, float t)
{
	const struct stop *s = g->stop, *last = s + g->count - 1;
	struct paint_colour c;
	float k;

	if (g->repeating) {
		float n = last->at - s->at;

		t = s->at + (t - s->at) - floorf((t - s->at) / n) * n;
	}
	if (t <= s->at)
		return pixel(s->colour);
	if (t >= last->at)
		return pixel(last->colour);
	while (s[1].at <= t)
		s++;
	k = (t - s->at) / (s[1].at - s->at);
	c.r = s->colour.r + (s[1].colour.r - s->colour.r) * k;
	c.g = s->colour.g + (s[1].colour.g - s->colour.g) * k;
	c.b = s->colour.b + (s[1].colour.b - s->colour.b) * k;
	c.a = s->colour.a + (s[1].colour.a - s->colour.a) * k;
	return pixel(c);
}

/**
 * Fill pixels with a gradient.
 *
 * \param g       gradient
 * \param out     first pixel
 * \param stride  pixels from one row to the next
 * \param x0      place of the first pixel in the area of the gradient
 * \param y0      place of the first pixel in the area of the gradient
 * \param w       number of pixels in a row
 * \param h       number of rows
 */
static void fill_gradient(const struct gradient *g, uint32_t *out, int stride,
		float x0, float y0, int w, int h)
{
	int x, y;

	for (y = 0; y < h; y++, out += stride) {
		float py = y0 + y + .5f - g->y, px = x0 + .5f - g->x;

		if (g->kind == 'l' && g->dx == 0) {
			uint32_t v = colour_at(g, py * g->dy);

			for (x = 0; x < w; x++)
				out[x] = v;
		} else if (g->kind == 'l' && y > 0 && g->dy == 0) {
			memcpy(out, out - stride, w * sizeof(*out));
		} else if (g->kind == 'l') {
			for (x = 0; x < w; x++)
				out[x] = colour_at(g, (px + x) * g->dx +
						py * g->dy);
		} else if (g->kind == 'r') {
			const struct stop *last = &g->stop[g->count - 1];
			uint32_t end = pixel(last->colour);
			float far = g->repeating ? INFINITY :
					max(last->at, 0.f) * last->at;
			float b = py / g->ry, a, d;

			for (x = 0; x < w; x++) {
				a = (px + x) / g->rx;
				d = a * a + b * b;
				out[x] = d > far ? end :
						colour_at(g, sqrtf(d));
			}
		} else {
			for (x = 0; x < w; x++) {
				float t = atan2f(px + x, -py) /
						(2 * (float) M_PI) - g->from;

				out[x] = colour_at(g, t - floorf(t));
			}
		}
	}
}

/** Most gradients that are kept, and the pixels of one and of all */
#define KEPT_GRADIENTS 6
#define KEPT_LEAST 4096
#define KEPT_MOST 1000000
#define KEPT_ALL 3000000

/** Picture of a gradient that takes long to make */
struct kept_gradient {
	struct gradient g;
	float x, y;		/**< place of the first pixel in the area */
	int w, h;
	struct bitmap *b;
	bool *done;		/**< which rows are filled */
	unsigned int used;	/**< when it was drawn last */
};

static struct kept_gradient *kept[KEPT_GRADIENTS];

/** Forget a kept gradient. */
static void drop_gradient(int i)
{
	if (kept[i] == NULL)
		return;
	guit->bitmap->destroy(kept[i]->b);
	free(kept[i]->done);
	free(kept[i]);
	kept[i] = NULL;
}

/** Find a kept gradient or make room for it. */
static struct kept_gradient *keep_gradient(const struct gradient *g, float x,
		float y, int w, int h)
{
	static unsigned int now;
	struct kept_gradient *k;
	int i, oldest, place, all;

	now++;
	for (i = 0; i < KEPT_GRADIENTS; i++) {
		k = kept[i];
		if (k != NULL && k->w == w && k->h == h && k->x == x &&
				k->y == y && memcmp(&k->g, g, sizeof(*g)) ==
				0) {
			k->used = now;
			return k;
		}
	}
	do {
		oldest = place = -1;
		all = w * h;
		for (i = 0; i < KEPT_GRADIENTS; i++) {
			if (kept[i] == NULL) {
				place = i;
				continue;
			}
			all += kept[i]->w * kept[i]->h;
			if (oldest < 0 || kept[i]->used < kept[oldest]->used)
				oldest = i;
		}
		if (all > KEPT_ALL || place < 0) {
			drop_gradient(oldest);
			place = oldest;
		}
	} while (all > KEPT_ALL);
	k = calloc(1, sizeof(*k));
	if (k == NULL)
		return NULL;
	k->g = *g;
	k->x = x;
	k->y = y;
	k->w = w;
	k->h = h;
	k->used = now;
	k->done = calloc(h, sizeof(*k->done));
	k->b = guit->bitmap->create(w, h, BITMAP_NONE);
	if (k->done == NULL || k->b == NULL) {
		if (k->b != NULL)
			guit->bitmap->destroy(k->b);
		free(k->done);
		free(k);
		return NULL;
	}
	kept[place] = k;
	return k;
}

/**
 * Draw a gradient without tiles from a kept picture, and fill the rows of it
 * that are missing.
 *
 * \param x,y,w,h  place of the whole gradient on the screen
 * \return false if it is not worth it, then nothing is drawn
 */
static bool draw_kept_gradient(const struct html_paint *p,
		const struct gradient *g, const struct area *tile,
		const struct rect *r, int x, int y, int w, int h)
{
	struct kept_gradient *k;
	uint32_t *row;
	int i, stride;

	if ((g->kind == 'l' && (g->dx == 0 || g->dy == 0)) ||
			(int64_t) w * h < KEPT_LEAST ||
			(int64_t) w * h > KEPT_MOST ||
			w > 2 * (r->x1 - r->x0))
		return false;
	k = keep_gradient(g, x - tile->x, y - tile->y, w, h);
	if (k == NULL)
		return false;
	row = (uint32_t *) (void *) guit->bitmap->get_buffer(k->b);
	stride = guit->bitmap->get_rowstride(k->b) / 4;
	for (i = r->y0 - y; i < r->y1 - y; i++) {
		if (k->done[i])
			continue;
		fill_gradient(g, row + i * stride, stride, k->x, k->y + i, w,
				1);
		k->done[i] = true;
	}
	return show_bitmap(p, k->b, r, x, y, w, h, BITMAPF_NONE);
}

/** Draw a gradient in tiles. */
static bool draw_gradient(const struct html_paint *p, const char *s,
		const struct area *tile, const struct rect *clip,
		bool repeat_x, bool repeat_y)
{
	struct gradient *g;
	struct bitmap *b;
	struct rect r;
	uint32_t *row;
	int stride, w = max(1, lroundf(tile->w)), h = max(1, lroundf(tile->h));
	int x = lroundf(tile->x), y = lroundf(tile->y);
	bitmap_flags_t flags = BITMAPF_NONE;
	bool ok = true;

	g = calloc(1, sizeof(*g));
	if (g == NULL)
		return false;
	r = *clip;
	if (read_gradient(p, s, tile->w, tile->h, g) == false)
		goto out;
	if (repeat_x && x <= clip->x0 && x + w >= clip->x1)
		repeat_x = false;
	if (repeat_y && y <= clip->y0 && y + h >= clip->y1)
		repeat_y = false;
	if (repeat_x == false && repeat_y == false) {
		struct rect whole = { x, y, x + w, y + h };

		if (cut(&r, &whole) == false ||
				draw_kept_gradient(p, g, tile, &r, x, y, w, h))
			goto out;
		x = r.x0;
		y = r.y0;
		w = r.x1 - r.x0;
		h = r.y1 - r.y0;
	} else {
		flags = (repeat_x ? BITMAPF_REPEAT_X : 0) |
				(repeat_y ? BITMAPF_REPEAT_Y : 0);
	}
	b = make_bitmap(w, h, &row, &stride);
	if (b == NULL)
		goto out;
	fill_gradient(g, row, stride, x - tile->x, y - tile->y, w, h);
	ok = draw_bitmap(p, b, &r, x, y, w, h, flags);
out:
	free(g);
	return ok;
}

/** Find the picture of a layer. */
static struct hlcache_handle *layer_content(const struct html_paint *p,
		const struct box *source, const char *image)
{
	struct content_html_object *o;
	struct hlcache_handle *found = NULL;
	nsurl *url;
	char *s;

	if (image == NULL)
		return source->background;
	image += strlen("url(\"");
	s = strndup(image, strcspn(image, "\""));
	if (s == NULL)
		return NULL;
	if (nsurl_create(s, &url) == NSERROR_OK) {
		for (o = p->c->object_list; o != NULL && found == NULL;
				o = o->next)
			if (o->box == source && o->background &&
					o->content != NULL &&
					content_get_status(o->content) ==
					CONTENT_STATUS_DONE &&
					nsurl_compare(o->url, url,
					NSURL_COMPLETE))
				found = o->content;
		nsurl_unref(url);
	}
	free(s);
	return found;
}

/* exported function documented in html/redraw_layers.h */
bool html_paint_own_size(const struct html_content *c,
		struct hlcache_handle *h, float *w, float *height,
		float *ratio)
{
	float k = FIXTOFLT(css_unit_css2device_px(INTTOFIX(64),
			c->unit_len_ctx.device_dpi)) / 64;

	if (svg_own_size(hlcache_handle_get_content(h), w, height, ratio) ==
			false) {
		*w = content_get_width(h);
		*height = content_get_height(h);
		*ratio = *height > 0 ? *w / *height : 0;
	}
	*w *= k;
	*height *= k;
	return *ratio > 0;
}

/** Get the own size of a picture on the screen, 0 for what it has not. */
static void own_size(const struct html_paint *p, struct hlcache_handle *h,
		float *w, float *height, float *ratio)
{
	html_paint_own_size(p->c, h, w, height, ratio);
	*w *= p->scale;
	*height *= p->scale;
}

/**
 * Find the size of the tiles of a layer.
 *
 * \param p      state
 * \param s      background-size of the layer or NULL
 * \param tile   gets the size
 * \param space  area for the position
 * \param w      own width of the picture or 0
 * \param h      own height of the picture or 0
 * \param ratio  own ratio of the picture or 0
 */
static void tile_size(const struct html_paint *p, const char *s,
		struct area *tile, const struct area *space, float w, float h,
		float ratio)
{
	bool cover = s != NULL && take(&s, "cover");
	bool contain = s != NULL && cover == false && take(&s, "contain");
	bool wide = false, high = false;

	tile->w = tile->h = 0;
	if (s != NULL && cover == false && contain == false) {
		wide = take(&s, "auto") == false;
		if (wide)
			tile->w = read_length(p, &s, space->w);
		high = strncmp(s, "auto", 4) != 0;
		if (high)
			tile->h = read_length(p, &s, space->h);
	}
	if (wide == false && high == false && cover == false &&
			contain == false) {
		if (w > 0 && h > 0) {
			tile->w = w;
			tile->h = h;
			return;
		}
		wide = w > 0;
		high = h > 0;
		tile->w = w;
		tile->h = h;
		contain = wide == false && high == false;
	}
	if (cover || contain) {
		tile->w = space->w;
		tile->h = space->h;
		if (ratio > 0 && (space->w > space->h * ratio) == cover)
			tile->h = space->w / ratio;
		else if (ratio > 0)
			tile->w = space->h * ratio;
		return;
	}
	if (wide == false)
		tile->w = ratio > 0 ? tile->h * ratio : w > 0 ? w : space->w;
	if (high == false)
		tile->h = ratio > 0 ? tile->w / ratio : h > 0 ? h : space->h;
}

/** Make the size of tiles fit a whole number of times. */
static float round_size(float size, float space)
{
	return size > 0 ? space / max(1.f, floorf(space / size + .5f)) : size;
}

/** Draw a picture in tiles. */
static bool draw_picture(const struct html_paint *p, struct hlcache_handle *h,
		const struct area *tile, const struct rect *clip,
		bool repeat_x, bool repeat_y, colour background)
{
	struct content_redraw_data data;
	struct rect r = *clip;
	int x = lroundf(tile->x), y = lroundf(tile->y);
	int w = max(1, lroundf(tile->x + tile->w) - x);
	int height = max(1, lroundf(tile->y + tile->h) - y);

	if (repeat_x == false) {
		r.x0 = max(r.x0, x);
		r.x1 = min(r.x1, x + w);
	}
	if (repeat_y == false) {
		r.y0 = max(r.y0, y);
		r.y1 = min(r.y1, y + height);
	}
	if (r.x0 >= r.x1 || r.y0 >= r.y1)
		return true;
	if (p->ctx->plot->clip(p->ctx, &r) != NSERROR_OK)
		return false;
	svg_set_size(hlcache_handle_get_content(h), w, height);
	data.x = x;
	data.y = y;
	data.width = w;
	data.height = height;
	data.background_colour = background;
	data.scale = p->scale;
	data.repeat_x = repeat_x;
	data.repeat_y = repeat_y;
	content_redraw(h, &data, &r, p->ctx);
	return true;
}

/** Get a box of the box that is drawn from the start of its name. */
static struct area box_area(const struct html_paint *p, char kind)
{
	struct area a = { p->edge.x0, p->edge.y0, p->edge.x1 - p->edge.x0,
			p->edge.y1 - p->edge.y0 };
	int i;

	kind = kind == 'f' ? 'c' : kind == 'p' || kind == 'c' ? kind : 'b';
	for (i = 0; i < 2 && kind != 'b'; i++) {
		const int *side = i == 0 ? p->border : p->padding;

		if (i == 1 && kind == 'p')
			break;
		a.x += side[LEFT];
		a.y += side[TOP];
		a.w -= side[LEFT] + side[RIGHT];
		a.h -= side[TOP] + side[BOTTOM];
	}
	a.w = max(a.w, 0.f);
	a.h = max(a.h, 0.f);
	return a;
}

/** Cut an area to the box that background-clip names. */
static bool clip_layer(const struct html_paint *p, const char *kind,
		struct rect *r)
{
	struct area a;
	struct rect by;

	if (kind == NULL)
		return true;
	if (strncmp(kind, "no-clip", 7) == 0)
		return true;
	a = box_area(p, kind[0]);
	by.x0 = a.x;
	by.y0 = a.y;
	by.x1 = a.x + a.w;
	by.y1 = a.y + a.h;
	return cut(r, &by);
}

/**
 * Whether the content of a box moves inside of it.
 */
static bool can_scroll(const struct box *box)
{
	return box->style != NULL && box->parent != NULL &&
			(box_overflow_x(box) !=
			CSS_OVERFLOW_VISIBLE || box_overflow_y(box) != CSS_OVERFLOW_VISIBLE);
}

/**
 * Get a box of the area that moves inside of a box.
 *
 * \param p     state
 * \param kind  border, padding or content
 */
static struct area scrolled_area(const struct html_paint *p, char kind)
{
	const struct box *box = p->box;
	struct area a = box_area(p, 'p');
	int more_x, more_y, back_x, back_y;

	box_scroll_limit(box, &more_x, &more_y);
	box_scroll_back(box, &back_x, &back_y);
	a.w += (more_x + back_x) * p->scale;
	a.h += (more_y + back_y) * p->scale;
	a.x -= (box_scroll_x(box) + back_x) * p->scale;
	a.y -= (box_scroll_y(box) + back_y) * p->scale;
	if (kind == 'b') {
		a.x -= p->border[LEFT];
		a.y -= p->border[TOP];
		a.w += p->border[LEFT] + p->border[RIGHT];
		a.h += p->border[TOP] + p->border[BOTTOM];
	} else if (kind == 'c') {
		a.x += p->padding[LEFT];
		a.y += p->padding[TOP];
		a.w = max(0.f, a.w - p->padding[LEFT] - p->padding[RIGHT]);
		a.h = max(0.f, a.h - p->padding[TOP] - p->padding[BOTTOM]);
	}
	return a;
}

/** Tell how one direction of a layer repeats: r, n, s or o for round. */
static char read_repeat(const char **s)
{
	if (take(s, "round"))
		return 'o';
	if (take(s, "space"))
		return 's';
	if (take(s, "no-repeat"))
		return 'n';
	take(s, "repeat");
	return 'r';
}

/**
 * Get the box that a layer of a background is cut to, NULL for all.
 *
 * \param p       state
 * \param source  box with the background
 * \param i       number of the layer
 */
static const char *layer_clip(const struct html_paint *p, struct box *source,
		int i)
{
	const char *clips = p->box->parent == NULL ? NULL :
			layer_text(p, source, PART_CLIPS);
	const char *moves = layer_text(p, source,
			PART_ATTACHMENTS);
	const char *kind = clips == NULL ? NULL : item_at(clips, i);

	if ((kind == NULL || strncmp(kind, "border-b", 8) == 0 ||
			kind[0] == 'c') && moves != NULL && item_at(moves, i)[0] == 'l' &&
			can_scroll(p->box))
		return "padding-box";
	return kind;
}

/**
 * Cut an area to where a layer of a background is drawn.
 *
 * \param p       state
 * \param source  box with the background
 * \param i       number of the layer
 * \param r       area, updated
 * \return whether something is left
 */
static bool cut_to_layer(const struct html_paint *p, struct box *source,
		int i, struct rect *r)
{
	const char *clips = layer_text(p, source, PART_CLIPS);
	const char *moves = layer_text(p, source,
			PART_ATTACHMENTS);
	struct area a;
	struct rect by;

	if (clip_layer(p, layer_clip(p, source, i), r) == false)
		return false;
	if (clips == NULL || item_at(clips, i)[0] != 'c' || moves == NULL ||
			item_at(moves, i)[0] != 'l' ||
			can_scroll(p->box) == false)
		return true;
	a = scrolled_area(p, 'c');
	by.x0 = a.x;
	by.y0 = a.y;
	by.x1 = a.x + a.w;
	by.y1 = a.y + a.h;
	return cut(r, &by);
}

/** Get how many pixels of a picture make one unit, after its address. */
static float resolution(const char *image)
{
	const char *end = item_end(image);
	float v = 0;

	while (end > image && end[-1] != ')')
		end--;
	if (*end == ' ')
		v = strtof(end, NULL);
	return v > 0 ? v : 1;
}

/** Draw one layer of a background. */
static bool draw_layer(const struct html_paint *p, struct box *source,
		const char *image, int i, const struct rect *clip,
		colour background)
{
	const css_computed_style *style = source->style;
	const char *sizes = layer_text(p, source, PART_SIZES);
	const char *origins = layer_text(p, source, PART_ORIGINS);
	const char *places = layer_text(p, source, PART_POSITIONS);
	const char *repeats = layer_text(p, source, PART_REPEATS);
	const char *attachments = layer_text(p, source,
			PART_ATTACHMENTS);
	const char *moves = attachments == NULL ? "scroll" :
			item_at(attachments, i);
	bool gradient = image != NULL && strncmp(image, "url(", 4) != 0;
	struct hlcache_handle *h = NULL;
	struct area space, tile;
	struct rect r = *clip;
	float w = 0, height = 0, ratio = 0, gap_x = 0, gap_y = 0, pixels;
	char rx = 'n', ry = 'n';
	int nx = 1, ny = 1, ix, iy;

	if (cut_to_layer(p, source, i, &r) == false)
		return true;
	if (gradient == false) {
		h = layer_content(p, source, image);
		if (h == NULL)
			return true;
		own_size(p, h, &w, &height, &ratio);
		if (ratio < 0)
			return true;
		pixels = image == NULL ? 1 : resolution(image);
		w /= pixels;
		height /= pixels;
	}

	if (moves[0] == 'f' && html_paint_is_fixed(source)) {
		int left, top;

		html_redraw_viewport(&left, &top);
		space.x = left;
		space.y = top;
		space.w = p->c->base.available_width;
		space.h = p->c->base.available_height;
	} else if (moves[0] == 'l' && can_scroll(p->box)) {
		space = scrolled_area(p, origins == NULL ? 'p' :
				item_at(origins, i)[0]);
	} else {
		space = box_area(p, origins == NULL ? 'p' :
				item_at(origins, i)[0]);
	}
	tile_size(p, sizes == NULL ? NULL : item_at(sizes, i), &tile, &space,
			w, height, ratio);

	if (repeats != NULL) {
		const char *s = item_at(repeats, i);

		rx = read_repeat(&s);
		ry = read_repeat(&s);
	} else {
		uint8_t v = css_computed_background_repeat(style);

		if (v == CSS_BACKGROUND_REPEAT_REPEAT ||
				v == CSS_BACKGROUND_REPEAT_REPEAT_X)
			rx = 'r';
		if (v == CSS_BACKGROUND_REPEAT_REPEAT ||
				v == CSS_BACKGROUND_REPEAT_REPEAT_Y)
			ry = 'r';
	}
	if (rx == 'o' || ry == 'o') {
		const char *s = sizes == NULL ? "auto auto" :
				item_at(sizes, i);
		bool free_w = strncmp(s, "auto", 4) == 0;
		bool free_h = strncmp(s + strcspn(s, " ,"), " auto", 5) == 0;
		float shape = tile.h > 0 ? tile.w / tile.h : 0;

		if (rx == 'o')
			tile.w = round_size(tile.w, space.w);
		if (ry == 'o')
			tile.h = round_size(tile.h, space.h);
		if (rx == 'o' && ry != 'o' && free_h && shape > 0)
			tile.h = tile.w / shape;
		if (ry == 'o' && rx != 'o' && free_w)
			tile.w = tile.h * shape;
	}
	if (tile.w <= 0 || tile.h <= 0)
		return true;

	if (places != NULL) {
		const char *s = item_at(places, i);

		tile.x = read_position(p, &s, space.w - tile.w,
				space.w - tile.w);
		tile.y = read_position(p, &s, space.h - tile.h,
				space.h - tile.h);
	} else {
		css_fixed x = 0, y = 0;
		css_unit xu = CSS_UNIT_PX, yu = CSS_UNIT_PX;

		css_computed_background_position(style, &x, &xu, &y, &yu);
		tile.x = FIXTOFLT(css_unit_len2device_px_of(style,
				&p->c->unit_len_ctx, x, xu, FLTTOFIX((space.w -
				tile.w) / p->scale))) * p->scale;
		tile.y = FIXTOFLT(css_unit_len2device_px_of(style,
				&p->c->unit_len_ctx, y, yu, FLTTOFIX((space.h -
				tile.h) / p->scale))) * p->scale;
	}
	if (rx == 's') {
		nx = space.w / tile.w + 1e-3f;
		gap_x = nx > 1 ? (space.w - nx * tile.w) / (nx - 1) : 0;
		if (nx > 1)
			tile.x = 0;
	}
	if (ry == 's') {
		ny = space.h / tile.h + 1e-3f;
		gap_y = ny > 1 ? (space.h - ny * tile.h) / (ny - 1) : 0;
		if (ny > 1)
			tile.y = 0;
	}
	tile.x += space.x;
	tile.y += space.y;

	if (rx == 's' && nx > 1) {
		ix = ceilf((tile.x - r.x0) / (tile.w + gap_x));
		tile.x -= ix * (tile.w + gap_x);
		nx = ceilf((r.x1 - tile.x) / (tile.w + gap_x));
	} else {
		nx = 1;
	}
	if (ry == 's' && ny > 1) {
		iy = ceilf((tile.y - r.y0) / (tile.h + gap_y));
		tile.y -= iy * (tile.h + gap_y);
		ny = ceilf((r.y1 - tile.y) / (tile.h + gap_y));
	} else {
		ny = 1;
	}
	for (iy = 0; iy < ny; iy++) {
		for (ix = 0; ix < nx; ix++) {
			struct area t = { tile.x + ix * (tile.w + gap_x),
					tile.y + iy * (tile.h + gap_y),
					tile.w, tile.h };
			bool tx = rx == 'r' || rx == 'o';
			bool ty = ry == 'r' || ry == 'o';

			if (gradient ? draw_gradient(p, image, &t, &r, tx,
					ty) == false : draw_picture(p, h, &t,
					&r, tx, ty, background) == false)
				return false;
		}
	}
	return true;
}

/** Get how much of a pixel is inside a corner, from 0 to 1. */
static float corner_cover(float x, float y, float rx, float ry)
{
	float f, g;

	if (x <= 0 || y <= 0 || rx <= 0 || ry <= 0)
		return 1;
	f = x * x / (rx * rx) + y * y / (ry * ry) - 1;
	g = 2 * sqrtf(x * x / (rx * rx * rx * rx) + y * y /
			(ry * ry * ry * ry));
	f = g > 0 ? .5f - f / g : 1;
	return f < 0 ? 0 : f > 1 ? 1 : f;
}

/** Find the radii of a box. */
static void find_radii(struct html_paint *p)
{
	static const text_getter get[4] = {
			css_computed_border_top_left_radius,
			css_computed_border_top_right_radius,
			css_computed_border_bottom_right_radius,
			css_computed_border_bottom_left_radius };
	float w = p->edge.x1 - p->edge.x0, h = p->edge.y1 - p->edge.y0;
	float k = 1, sum;
	int i;

	p->rounded = false;
	p->outer.edge = p->edge;
	for (i = 0; i < 4; i++) {
		const char *s = text_of(p->box, get[i]);

		p->outer.radius[i][0] = p->outer.radius[i][1] = 0;
		if (s == NULL || (i == 0 || i == 3 ? p->first : p->last) ==
				false)
			continue;
		p->outer.radius[i][0] = read_length(p, &s, w);
		p->outer.radius[i][1] = read_length(p, &s, h);
		if (p->outer.radius[i][0] <= 0 || p->outer.radius[i][1] <= 0)
			p->outer.radius[i][0] = p->outer.radius[i][1] = 0;
		else
			p->rounded = true;
	}
	if (p->rounded == false)
		return;
	for (i = 0; i < 4; i++) {
		int other = i ^ 1;

		sum = p->outer.radius[i][0] + p->outer.radius[other][0];
		if (sum > w)
			k = min(k, w / sum);
		other = 3 - i;
		sum = p->outer.radius[i][1] + p->outer.radius[other][1];
		if (sum > h)
			k = min(k, h / sum);
	}
	for (i = 0; i < 4; i++) {
		p->outer.radius[i][0] *= k;
		p->outer.radius[i][1] *= k;
	}
}

/* exported function documented in html/redraw_layers.h */
void html_paint_find_radii(struct html_paint *p)
{
	find_radii(p);
}

/** Find the areas of the corners. */
static void find_corners(struct html_paint *p)
{
	int top = ceilf(max(max(p->outer.radius[0][1], p->outer.radius[1][1]),
			(float) p->border[TOP]));
	int bottom = ceilf(max(max(p->outer.radius[2][1], p->outer.radius[3][1]),
			(float) p->border[BOTTOM]));
	int i;

	top = min(top, p->edge.y1 - p->edge.y0 - p->border[BOTTOM]);
	bottom = min(bottom, p->edge.y1 - p->edge.y0 - top);
	for (i = 0; i < 4; i++) {
		bool left = i == 0 || i == 3;
		struct rect *r = &p->corner[i];
		int w = ceilf(max(p->outer.radius[i][0], (float) p->border[
				left ? LEFT : RIGHT]));

		r->x0 = left ? p->edge.x0 : max(p->edge.x0, p->edge.x1 - w);
		r->x1 = left ? min(p->edge.x1, p->edge.x0 + w) : p->edge.x1;
		r->y0 = i < 2 ? p->edge.y0 : p->edge.y1 - bottom;
		r->y1 = i < 2 ? p->edge.y0 + top : p->edge.y1;
	}
	for (i = 0; i < 4; i += 2) {
		int near = i == 0 ? 0 : 3, far = i == 0 ? 1 : 2;

		p->corner[near].x1 = min(p->corner[near].x1, p->edge.x1 -
				p->border[RIGHT]);
		p->corner[far].x0 = max(p->corner[far].x0, p->edge.x0 +
				p->border[LEFT]);
	}
	p->corner[1].x0 = max(p->corner[1].x0, p->corner[0].x1);
	p->corner[2].x0 = max(p->corner[2].x0, p->corner[3].x1);
}

/** Get how much of a pixel is inside a round corner. */
static float corners_cover(const struct html_corners *c, int i, int x, int y)
{
	float rx = c->radius[i][0], ry = c->radius[i][1];
	float dx = i == 0 || i == 3 ? c->edge.x0 + rx - x - .5f :
			x + .5f - c->edge.x1 + rx;
	float dy = i < 2 ? c->edge.y0 + ry - y - .5f :
			y + .5f - c->edge.y1 + ry;

	return corner_cover(dx, dy, rx, ry);
}

/** Keep what is on the screen below round corners. */
static void corners_save(const struct html_paint *p, struct html_corners *c,
		const struct rect *clip)
{
	const struct rect *e = &c->edge;
	uint32_t *row;
	int i, stride;

	memset(c->saved, 0, sizeof(c->saved));
	if (p->ctx->plot->read == NULL)
		return;
	for (i = 0; i < 4; i++) {
		int w = ceilf(c->radius[i][0]), h = ceilf(c->radius[i][1]);
		struct rect *r = &c->area[i];

		if (w <= 0 || h <= 0)
			continue;
		r->x0 = i == 0 || i == 3 ? e->x0 : e->x1 - w;
		r->x1 = r->x0 + w;
		r->y0 = i < 2 ? e->y0 : e->y1 - h;
		r->y1 = r->y0 + h;
		if (cut(r, clip) == false)
			continue;
		c->saved[i] = make_bitmap(r->x1 - r->x0, r->y1 - r->y0, &row,
				&stride);
		if (c->saved[i] != NULL && p->ctx->plot->read(p->ctx, r, row,
				stride) != NSERROR_OK) {
			guit->bitmap->destroy(c->saved[i]);
			c->saved[i] = NULL;
		}
	}
}

/** Set how much of a row of pixels is outside of a round corner. The row is
 * outside at the edge of the box and inside from some place on. */
static void corner_row(const struct html_corners *c, int i,
		const struct rect *r, int y, uint32_t *row)
{
	int width = r->x1 - r->x0, n, x;
	bool left = i == 0 || i == 3;
	float cover = 0;

	for (n = 0; n < width; n++) {
		x = left ? n : width - 1 - n;
		if (cover < 1)
			cover = corners_cover(c, i, r->x0 + x, y);
		row[x] = (row[x] & 0xffffff) | (uint32_t) ((1 - cover) * 255 +
				.5f) << 24;
	}
}

/** Put back what was outside of round corners. */
static bool corners_restore(const struct html_paint *p, struct html_corners *c)
{
	bool ok = true;
	int i, y;

	for (i = 0; i < 4; i++) {
		const struct rect *r = &c->area[i];
		uint32_t *row;
		int stride;

		if (c->saved[i] == NULL)
			continue;
		row = (uint32_t *) (void *) guit->bitmap->get_buffer(
				c->saved[i]);
		stride = guit->bitmap->get_rowstride(c->saved[i]) / 4;
		for (y = r->y0; y < r->y1; y++, row += stride)
			corner_row(c, i, r, y, row);
		ok = draw_bitmap(p, c->saved[i], r, r->x0, r->y0,
				r->x1 - r->x0, r->y1 - r->y0, BITMAPF_NONE) &&
				ok;
		c->saved[i] = NULL;
	}
	return ok;
}

/** Find the corners of the padding or content box. */
static void inner_corners(const struct html_paint *p, char kind,
		struct html_corners *c)
{
	int i, k;

	*c = p->outer;
	memset(c->saved, 0, sizeof(c->saved));
	for (k = 0; k < (kind == 'p' ? 1 : 2); k++) {
		const int *side = k == 0 ? p->border : p->padding;

		c->edge.x0 += side[LEFT];
		c->edge.y0 += side[TOP];
		c->edge.x1 -= side[RIGHT];
		c->edge.y1 -= side[BOTTOM];
		for (i = 0; i < 4; i++) {
			c->radius[i][0] -= side[i == 0 || i == 3 ? LEFT :
					RIGHT];
			c->radius[i][1] -= side[i < 2 ? TOP : BOTTOM];
		}
	}
	for (i = 0; i < 4; i++)
		if (c->radius[i][0] <= 0 || c->radius[i][1] <= 0)
			c->radius[i][0] = c->radius[i][1] = 0;
}

/** Get how much of a pixel is inside the padding edge. */
static float inner_cover(const struct html_paint *p, int i, int x, int y)
{
	int bw = p->border[i == 0 || i == 3 ? LEFT : RIGHT];
	int bh = p->border[i < 2 ? TOP : BOTTOM];
	float rx = max(0.f, p->outer.radius[i][0] - bw);
	float ry = max(0.f, p->outer.radius[i][1] - bh);
	float dx = i == 0 || i == 3 ? p->edge.x0 + bw - x - .5f :
			x + .5f - p->edge.x1 + bw;
	float dy = i < 2 ? p->edge.y0 + bh - y - .5f :
			y + .5f - p->edge.y1 + bh;

	if (dx > 0 || dy > 0)
		return 0;
	return corner_cover(dx + rx, dy + ry, rx, ry);
}

/* exported function documented in html/redraw_layers.h */
colour html_paint_mix(uint32_t over, colour below)
{
	colour c = nscss_color_to_ns(over);
	int alpha = over >> 24;

	return alpha == 255 ? c : mix_colour(c, below, alpha);
}

/** Start to clip to the round corners inside of the border. */
static bool start_round_clip(const struct html_paint *p, const char *kind,
		const struct rect *clip, struct html_corners *c)
{
	if (p->rounded == false || kind == NULL || kind[0] == 'b' ||
			kind[0] == 't')
		return false;
	inner_corners(p, kind[0], c);
	corners_save(p, c, clip);
	return true;
}

/* exported function documented in html/redraw_layers.h */
bool html_paint_start_clip(struct html_paint *p, const struct rect *clip,
		struct html_corners *c)
{
	find_radii(p);
	return start_round_clip(p, "padding-box", clip, c);
}

/* exported function documented in html/redraw_layers.h */
bool html_paint_end_clip(const struct html_paint *p, struct html_corners *c)
{
	return corners_restore(p, c);
}

/** Layer of a background to paint alone */
struct one_layer {
	struct html_paint *p;
	struct box *source;
	colour background;
};

/** Paint one layer of a background. */
static bool paint_one_layer(void *pw, const struct rect *area)
{
	struct one_layer *l = pw;
	colour background = l->background;

	return html_paint_background(l->p, l->source, area, &background);
}

/** Paint a background whose layers are blended with those below them. */
static bool paint_blended(struct html_paint *p, struct box *source,
		const struct rect *clip, colour *background, int count)
{
	const char *modes = lwc_string_data(css_computed_background_blend_mode(
			source->style));
	struct one_layer one = { p, source, *background };
	struct picture all = { 0, 0, NULL }, top;
	struct rect r = *clip;
	int layer, modes_count = count_items(modes);
	bool ok = true;
	css_color own;

	css_computed_background_color(source->style, &own);
	if (nscss_color_is_transparent(own) == false)
		*background = html_paint_mix(own, *background);
	if (cut(&r, &p->edge) == false)
		return true;
	for (layer = count + 1; layer > 0 && ok; layer--) {
		p->layer = layer;
		ok = html_group_alone(p->ctx, &r, paint_one_layer, &one, &top);
		if (ok == false)
			break;
		if (all.dot != NULL) {
			html_group_blend(&top, &all, item_at(modes, (layer -
					1) % modes_count));
			free(all.dot);
		}
		all = top;
	}
	p->layer = 0;
	if (all.dot != NULL)
		ok = html_group_show(p->ctx, &r, &all) && ok;
	free(all.dot);
	return ok;
}

/* exported function documented in html/redraw_layers.h */
bool html_paint_background(struct html_paint *p, struct box *source,
		const struct rect *clip, colour *background)
{
	const char *images = text_of(source, css_computed_background_images);
	int count = images == NULL ? 1 : count_items(images), i;
	struct rect r = *clip;
	struct html_corners round;
	plot_style_t fill = { .fill_type = PLOT_OP_TYPE_SOLID };
	bool ok = true;
	css_color own;

	if (images != NULL && p->layer == 0 && p->ctx->plot->read != NULL &&
			css_computed_background_blend_mode(source->style) !=
			NULL)
		return paint_blended(p, source, clip, background, count);
	css_computed_background_color(source->style, &own);
	if ((p->layer == 0 || p->layer > count) &&
			nscss_color_is_transparent(own) == false &&
			cut_to_layer(p, source, count - 1, &r)) {
		*background = html_paint_mix(own, *background);
		fill.fill_colour = nscss_color_to_ns(own);
		fill.fill_clear = 255 - (own >> 24);
		const char *kind = layer_clip(p, source, count - 1);
		bool cut_round = start_round_clip(p, kind, clip, &round);

		ok = p->ctx->plot->clip(p->ctx, &r) == NSERROR_OK &&
				p->ctx->plot->rectangle(p->ctx, &fill, &r) ==
				NSERROR_OK;
		if (cut_round)
			ok = corners_restore(p, &round) && ok;
	}
	for (i = count - 1; i >= 0 && ok; i--) {
		const char *image = images == NULL ? NULL :
				item_at(images, i);
		const char *kind = layer_clip(p, source, i);
		bool cut_round;

		if ((p->layer > 0 && p->layer != i + 1) ||
				(image == NULL ? source->background == NULL :
				strncmp(image, "none", 4) == 0))
			continue;
		cut_round = start_round_clip(p, kind, clip, &round);
		ok = draw_layer(p, source, image, i, clip, *background);
		if (cut_round)
			ok = corners_restore(p, &round) && ok;
	}
	return ok;
}

/** Error function, near enough for a shadow. */
static float error_function(float x)
{
	float a = fabsf(x), t = 1 + a * (.278393f + a * (.230389f + a *
			(.000972f + a * .078108f)));

	t = 1 - 1 / (t * t * t * t);
	return x < 0 ? -t : t;
}

/** Get how much of a blurred line from a to b is at a place. */
static float blurred(float x, float a, float b, float sigma)
{
	if (b <= a)
		return 0;
	if (sigma <= 0)
		return min(1.f, max(0.f, min(x + .5f, b) - max(x - .5f, a)));
	return (error_function((x - a) / sigma * (float) M_SQRT1_2) -
			error_function((x - b) / sigma *
			(float) M_SQRT1_2)) / 2;
}

/** Shape of a shadow */
struct shadow {
	float x0, y0, x1, y1;
	float r;	/**< largest radius */
	float radius[4][2];	/**< from the top left corner clockwise */
	float sigma;
	bool inset;
	struct paint_colour colour;
};

/** Number of lines that are added up for a round corner */
#define SHADOW_LINES 12

/** What all the pixels of a row have in common in a round shadow */
struct shadow_row {
	float y;	/**< place of the row */
	float down;	/**< strength of the row, 0 if it shows nothing */
	float weight[SHADOW_LINES];
	float in[SHADOW_LINES][2];	/**< how far the corners cut a line */
	float flat;	/**< weight of the lines that no corner cuts */
	float sum;	/**< all the weights */
};

/** Find what all the pixels of a row have in common. */
static void start_shadow_row(const struct shadow *s, float y,
		struct shadow_row *row)
{
	float reach = 3 * s->sigma, a, b;
	int i, k;

	memset(row, 0, sizeof(*row));
	row->y = y;
	if (s->sigma <= 0)
		return;
	a = max(s->y0, y - reach);
	b = min(s->y1, y + reach);
	if (a >= b)
		return;
	row->down = blurred(y, s->y0, s->y1, s->sigma);
	for (i = 0; i < SHADOW_LINES; i++) {
		float at = a + (b - a) * (i + .5f) / SHADOW_LINES;
		float weight = expf(-(at - y) * (at - y) /
				(2 * s->sigma * s->sigma));

		for (k = 0; k < 4; k++) {
			float rx = s->radius[k][0], ry = s->radius[k][1];
			float d = k < 2 ? s->y0 + ry - at : at - s->y1 + ry;
			float *side = &row->in[i][k == 1 || k == 2];

			if (d > 0 && ry > 0)
				*side = max(*side, rx - rx * sqrtf(max(0.f,
						1 - d * d / (ry * ry))));
		}
		row->sum += weight;
		if (row->in[i][0] == 0 && row->in[i][1] == 0)
			row->flat += weight;
		else
			row->weight[i] = weight;
	}
}

/**
 * Get the strength of a shadow with round corners at a place.
 *
 * \param s       shadow
 * \param row     from start_shadow_row()
 * \param x       place in the row
 * \param across  strength of a line at x that no corner cuts
 */
static float round_shadow(const struct shadow *s,
		const struct shadow_row *row, float x, float across)
{
	float total, y = row->y;
	int i;

	if (s->sigma <= 0) {
		float cover = min(blurred(x, s->x0, s->x1, 0), blurred(y,
				s->y0, s->y1, 0));

		for (i = 0; i < 4; i++) {
			float rx = s->radius[i][0], ry = s->radius[i][1];

			cover = min(cover, corner_cover(i == 0 || i == 3 ?
					s->x0 + rx - x : x - s->x1 + rx,
					i < 2 ? s->y0 + ry - y :
					y - s->y1 + ry, rx, ry));
		}
		return cover;
	}
	if (row->sum <= 0)
		return 0;
	total = row->flat * across;
	for (i = 0; i < SHADOW_LINES; i++)
		if (row->weight[i] > 0)
			total += row->weight[i] * blurred(x, s->x0 +
					row->in[i][0], s->x1 - row->in[i][1],
					s->sigma);
	return row->down * total / row->sum;
}

/** Get how much of a pixel may show a shadow: inside or outside the box. */
static float shadow_room(const struct html_paint *p, bool inset, int x, int y)
{
	const struct rect *e = &p->edge;
	float room = 1;
	int i;

	if (inset == false && (x < e->x0 || y < e->y0 || x >= e->x1 ||
			y >= e->y1))
		return 1;
	for (i = 0; i < 4 && p->rounded; i++)
		room = min(room, inset ? inner_cover(p, i, x, y) :
				corners_cover(&p->outer, i, x, y));
	return inset ? room : 1 - room;
}

/** Draw the part of a shadow in an area. */
static bool draw_shadow_part(const struct html_paint *p,
		const struct shadow *s, struct rect r, const struct rect *clip)
{
	struct bitmap *b;
	struct paint_colour solid = s->colour;
	uint32_t *row, colour;
	float *across, reach = 3 * s->sigma + s->r;
	int stride, x, y, w, h;

	if (cut(&r, clip) == false)
		return true;
	w = r.x1 - r.x0;
	h = r.y1 - r.y0;
	across = malloc(w * sizeof(*across));
	b = across == NULL ? NULL : make_bitmap(w, h, &row, &stride);
	if (b == NULL) {
		free(across);
		return true;
	}
	if (solid.a > 0) {
		solid.r /= solid.a;
		solid.g /= solid.a;
		solid.b /= solid.a;
	}
	solid.a = 1;
	colour = pixel(solid) & 0xffffff;
	for (x = 0; x < w; x++)
		across[x] = blurred(r.x0 + x + .5f, s->x0, s->x1, s->sigma);
	for (y = 0; y < h; y++, row += stride) {
		float at = r.y0 + y + .5f;
		float down = blurred(at, s->y0, s->y1, s->sigma);
		bool round = s->r > 0 && (at < s->y0 + reach ||
				at > s->y1 - reach);
		struct shadow_row line;

		if (round)
			start_shadow_row(s, at, &line);
		for (x = 0; x < w; x++) {
			float px = r.x0 + x + .5f, v = across[x] * down;

			if (round && (px < s->x0 + reach ||
					px > s->x1 - reach))
				v = round_shadow(s, &line, px, across[x]);
			if (s->inset)
				v = 1 - v;
			v *= shadow_room(p, s->inset, r.x0 + x, r.y0 + y);
			row[x] = colour | (uint32_t) (v * s->colour.a * 255 +
					.5f) << 24;
		}
	}
	free(across);
	return draw_bitmap(p, b, &r, r.x0, r.y0, w, h, BITMAPF_NONE);
}

/* exported function documented in html/redraw_layers.h */
int html_paint_shadow_reach(const struct html_content *c, struct box *box)
{
	const char *list = text_of(box, css_computed_box_shadow);
	struct html_paint p = { .c = c, .box = box, .scale = 1 };
	float reach = 0;
	int i;

	for (i = list == NULL ? 0 : count_items(list); i > 0; i--) {
		const char *s = item_at(list, i - 1);
		float x = fabsf(read_length(&p, &s, 0));
		float y = fabsf(read_length(&p, &s, 0));
		float blur = read_length(&p, &s, 0);
		float spread = read_length(&p, &s, 0);

		reach = max(reach, max(x, y) + blur * 1.5f + spread + 2);
	}
	return min(reach, 4000.f);
}

/**
 * Find the radii of a shadow.
 *
 * \param p     state
 * \param s     shadow, inset is set
 * \param grow  how much larger the shadow is than its box
 * \return the largest radius of the box
 */
static float shadow_radii(const struct html_paint *p, struct shadow *s,
		float grow)
{
	float r = 0;
	int i, k;

	s->r = 0;
	for (i = 0; i < 4; i++) {
		float cover = 2 * min(p->outer.radius[i][0] /
				max(1.f, (float) (p->edge.x1 - p->edge.x0)),
				p->outer.radius[i][1] /
				max(1.f, (float) (p->edge.y1 - p->edge.y0)));

		for (k = 0; k < 2; k++) {
			int side = k == 0 ? (i == 0 || i == 3 ? LEFT : RIGHT) :
					i < 2 ? TOP : BOTTOM;
			float v = p->outer.radius[i][k];
			float add = s->inset ? grow - p->border[side] : grow;

			r = max(r, v);
			if (add > 0 && v < add && cover < 1) {
				float part = 1 - v / add;

				add *= 1 - part * part * part *
						(1 - cover * cover * cover);
			}
			v = v > 0 ? max(0.f, v + add) : 0;
			s->radius[i][k] = v;
			s->r = max(s->r, v);
		}
	}
	return r;
}

/** Draw the outer or inner shadows of a box, the last one first. */
static bool draw_shadows(const struct html_paint *p, const struct rect *clip,
		bool inset)
{
	const char *list = text_of(p->box, css_computed_box_shadow);
	int i, side;

	if (list == NULL)
		return true;
	for (i = count_items(list) - 1; i >= 0; i--) {
		const char *text = item_at(list, i);
		const struct rect *e = &p->edge;
		struct rect hole, whole, area = *clip;
		struct shadow s;
		float x, y, blur, spread, r = 0, reach;

		x = read_length(p, &text, 0);
		y = read_length(p, &text, 0);
		blur = read_length(p, &text, 0);
		spread = read_length(p, &text, 0);
		s.colour = read_colour(p, &text);
		s.inset = strncmp(text, "inset", 5) == 0;
		s.sigma = blur / 2;
		if (s.inset != inset || s.colour.a <= 0)
			continue;
		reach = ceilf(3 * s.sigma) + 1;
		if (inset) {
			whole.x0 = e->x0 + p->border[LEFT];
			whole.y0 = e->y0 + p->border[TOP];
			whole.x1 = e->x1 - p->border[RIGHT];
			whole.y1 = e->y1 - p->border[BOTTOM];
			s.x0 = whole.x0 + x + spread;
			s.y0 = whole.y0 + y + spread;
			s.x1 = whole.x1 + x - spread;
			s.y1 = whole.y1 + y - spread;
			r = shadow_radii(p, &s, -spread);
			reach += s.r * .3f;
			hole.x0 = max(whole.x0, (int) ceilf(s.x0 + reach));
			hole.y0 = max(whole.y0, (int) ceilf(s.y0 + reach));
			hole.x1 = min(whole.x1, (int) floorf(s.x1 - reach));
			hole.y1 = min(whole.y1, (int) floorf(s.y1 - reach));
			if (cut(&area, &whole) == false)
				continue;
		} else {
			s.x0 = e->x0 + x - spread;
			s.y0 = e->y0 + y - spread;
			s.x1 = e->x1 + x + spread;
			s.y1 = e->y1 + y + spread;
			r = shadow_radii(p, &s, spread);
			whole.x0 = floorf(s.x0 - reach);
			whole.y0 = floorf(s.y0 - reach);
			whole.x1 = ceilf(s.x1 + reach);
			whole.y1 = ceilf(s.y1 + reach);
			side = ceilf(r * .3f);
			hole.x0 = e->x0 + side;
			hole.y0 = e->y0 + side;
			hole.x1 = e->x1 - side;
			hole.y1 = e->y1 - side;
			if (s.x0 >= s.x1 || s.y0 >= s.y1)
				continue;
		}
		if (hole.x0 >= hole.x1 || hole.y0 >= hole.y1) {
			if (draw_shadow_part(p, &s, whole, &area) == false)
				return false;
			continue;
		}
		if (draw_shadow_part(p, &s, (struct rect) { whole.x0, whole.y0,
				whole.x1, hole.y0 }, &area) == false ||
				draw_shadow_part(p, &s, (struct rect) {
				whole.x0, hole.y1, whole.x1, whole.y1 },
				&area) == false ||
				draw_shadow_part(p, &s, (struct rect) {
				whole.x0, hole.y0, hole.x0, hole.y1 },
				&area) == false ||
				draw_shadow_part(p, &s, (struct rect) {
				hole.x1, hole.y0, whole.x1, hole.y1 },
				&area) == false)
			return false;
	}
	return true;
}

static bool has_border_picture(const struct html_paint *p);

/* exported function documented in html/redraw_layers.h */
bool html_paint_begin(struct html_paint *p, const struct rect *clip,
		bool shadow)
{
	memset(p->outer.saved, 0, sizeof(p->outer.saved));
	find_radii(p);
	p->framed = has_border_picture(p);
	if (shadow && draw_shadows(p, clip, false) == false)
		return false;
	if (p->rounded == false)
		return true;
	find_corners(p);
	corners_save(p, &p->outer, clip);
	return true;
}

/* exported function documented in html/redraw_layers.h */
bool html_paint_inner_shadow(struct html_paint *p, const struct rect *clip)
{
	return draw_shadows(p, clip, true);
}

/* exported function documented in html/redraw_layers.h */
void html_paint_border_parts(const struct html_paint *p,
		const struct rect *clip, struct rect part[3])
{
	const struct rect *c = p->corner;
	int i;

	part[0] = (struct rect) { c[0].x1, p->edge.y0, c[1].x0, c[0].y1 };
	part[1] = (struct rect) { p->edge.x0, c[0].y1, p->edge.x1, c[3].y0 };
	part[2] = (struct rect) { c[3].x1, c[3].y0, c[2].x0, p->edge.y1 };
	for (i = 0; i < 3; i++)
		if (cut(&part[i], clip) == false)
			part[i].x1 = part[i].x0;
}

/** Get the colour of a side of a border, with the light of its style. */
static colour shade_side(const struct box *box, int side, colour c)
{
	bool lit = side == TOP || side == LEFT;

	switch (box->border[side].style) {
	case CSS_BORDER_STYLE_INSET:
		lit = !lit;
		fallthrough;
	case CSS_BORDER_STYLE_OUTSET:
		return lit ? double_lighten_colour(c) : darken_colour(c);
	default:
		return c;
	}
}

/** Draw the corner of a border. */
static bool draw_border_corner(const struct html_paint *p, int i,
		const struct rect *clip)
{
	int sx = i == 0 || i == 3 ? LEFT : RIGHT, sy = i < 2 ? TOP : BOTTOM;
	uint32_t *row, colour[2] = { 0, 0 };
	struct rect r = p->corner[i];
	int stride, x, y, k;
	struct bitmap *b;

	if (p->framed || (p->border[sx] == 0 && p->border[sy] == 0) ||
			cut(&r, clip) == false)
		return true;
	if (p->again && (p->box->border[sx].c & p->box->border[sy].c) >> 24 !=
			0xff)
		return true;
	for (k = 0; k < 2; k++) {
		int side = k == 0 ? sx : sy;
		css_color c = p->box->border[side].c;

		if (p->border[side] > 0 && c >> 24 != 0)
			colour[k] = (c & 0xff000000) | (shade_side(p->box,
					side, nscss_color_to_ns(c)) &
					0xffffff);
	}
	b = make_bitmap(r.x1 - r.x0, r.y1 - r.y0, &row, &stride);
	if (b == NULL)
		return true;
	for (y = r.y0; y < r.y1; y++, row += stride) {
		int dy = i < 2 ? y - p->edge.y0 : p->edge.y1 - 1 - y;

		for (x = r.x0; x < r.x1; x++) {
			int dx = sx == LEFT ? x - p->edge.x0 :
					p->edge.x1 - 1 - x;
			uint32_t v = colour[dx * p->border[sy] >
					dy * p->border[sx]];
			float cover = 1 - inner_cover(p, i, x, y);

			row[x - r.x0] = (v & 0xffffff) | (uint32_t) ((v >> 24)
					* cover + .5f) << 24;
		}
	}
	return draw_bitmap(p, b, &r, r.x0, r.y0, r.x1 - r.x0, r.y1 - r.y0,
			BITMAPF_NONE);
}

/* exported function documented in html/redraw_layers.h */
bool html_paint_end(struct html_paint *p, const struct rect *clip)
{
	bool ok = true;
	int i;

	if (p->rounded == false)
		return true;
	for (i = 0; i < 4; i++)
		ok = draw_border_corner(p, i, clip) && ok;
	ok = corners_restore(p, &p->outer) && ok;
	p->rounded = false;
	return ok;
}

/** Pixels of the picture of a border */
struct border_picture {
	const uint32_t *p;
	uint32_t *own;		/**< pixels to free, or NULL */
	int w, h, stride;
	uint32_t solid;		/**< bits to set for a picture without holes */
	float width, height;	/**< its size in units of the page */
};

/** Where a pixel of a border picture comes from, along one line */
struct border_step {
	int a, b;	/**< the two pixels, -1 if there is nothing */
	int f;		/**< how much of the second one, up to 256 */
};

/** One direction of a border picture */
struct border_axis {
	float start, size;	/**< the area on the screen */
	float width[2];		/**< widths of the border on the screen */
	float slice[2];		/**< parts of the picture for them */
	float whole;		/**< size of the picture */
	int pixels;		/**< the same in pixels */
	char repeat;		/**< first letter of the word, 'o' for round */
};

/** What to paint to get the pixels of a picture */
struct border_painter {
	const struct redraw_context *ctx;
	struct hlcache_handle *h;
	int w, height;
	uint32_t *out;		/**< gets the pixels */
};

/** Paint a picture that has no pixels of its own. */
static bool paint_border_picture(void *pw, const struct rect *area)
{
	const struct border_painter *b = pw;
	struct content_redraw_data data = {
		.width = b->w, .height = b->height,
		.background_colour = NS_TRANSPARENT, .scale = 1
	};

	svg_set_size(hlcache_handle_get_content(b->h), b->w, b->height);
	return content_redraw(b->h, &data, area, b->ctx);
}

/** Find the pixels of a picture on a surface of its own. */
static void read_border_picture(const struct redraw_context *ctx, void *pw)
{
	struct border_painter *b = pw;
	const struct rect area = { 0, 0, b->w, b->height };
	struct picture picture = { 0, 0, NULL };
	int i;

	b->ctx = ctx;
	if (html_group_alone(ctx, &area, paint_border_picture, b, &picture) ==
			false)
		return;
	b->out = malloc(sizeof(*b->out) * b->w * b->height);
	for (i = 0; i < b->w * b->height && b->out != NULL; i++) {
		const struct dot *d = &picture.dot[i];

		b->out[i] = pixel((struct paint_colour) { d->r, d->g, d->b,
				d->a });
	}
	free(picture.dot);
}

/** Get the pixels of a picture that has none of its own. */
static uint32_t *border_painted(struct hlcache_handle *h, int w, int height)
{
	struct border_painter b = { .h = h, .w = w, .height = height };
	struct bitmap *surface;

	if ((int64_t) w * height > MAX_PIXELS)
		return NULL;
	surface = guit->bitmap->create(w, height, BITMAP_OPAQUE);
	if (surface == NULL)
		return NULL;
	guit->bitmap->paint(surface, read_border_picture, &b);
	guit->bitmap->destroy(surface);
	return b.out;
}

/**
 * Get the picture of a border.
 *
 * \param p      state
 * \param image  text of border-image-source
 * \param area   area of the border picture on the screen
 * \param out    gets the picture
 * \return whether there is one
 */
static bool border_picture(const struct html_paint *p, const char *image,
		const struct area *area, struct border_picture *out)
{
	struct hlcache_handle *h;
	struct bitmap *b;
	struct area size;
	float w, height, ratio, pixels;

	memset(out, 0, sizeof(*out));
	if (strncmp(image, "url(", 4) != 0) {
		struct gradient *g;

		out->w = out->stride = max(1, lroundf(area->w));
		out->h = max(1, lroundf(area->h));
		out->width = area->w / p->scale;
		out->height = area->h / p->scale;
		g = (int64_t) out->w * out->h > MAX_PIXELS ? NULL :
				malloc(sizeof(*g));
		if (g == NULL)
			return false;
		if (read_gradient(p, image, area->w, area->h, g))
			out->own = malloc(sizeof(*out->own) * out->w * out->h);
		if (out->own != NULL)
			fill_gradient(g, out->own, out->w, 0, 0, out->w,
					out->h);
		free(g);
		out->p = out->own;
		return out->p != NULL;
	}
	h = layer_content(p, p->box, image);
	if (h == NULL)
		return false;
	own_size(p, h, &w, &height, &ratio);
	if (ratio < 0)
		return false;
	pixels = resolution(image);
	tile_size(p, NULL, &size, area, w / pixels, height / pixels, ratio);
	out->width = size.w / p->scale;
	out->height = size.h / p->scale;
	if (size.w <= 0 || size.h <= 0)
		return false;
	b = content_get_bitmap(h);
	if (b != NULL) {
		out->w = guit->bitmap->get_width(b);
		out->h = guit->bitmap->get_height(b);
		out->stride = guit->bitmap->get_rowstride(b) / 4;
		out->solid = guit->bitmap->get_opaque(b) ? 0xff000000 : 0;
		out->p = (const uint32_t *) (const void *)
				guit->bitmap->get_buffer(b);
		return out->p != NULL && out->w > 0 && out->h > 0;
	}
	out->w = out->stride = max(1, lroundf(size.w));
	out->h = max(1, lroundf(size.h));
	out->own = border_painted(h, out->w, out->h);
	out->p = out->own;
	return out->p != NULL;
}

/** Find the two pixels for a place in a part of a picture. */
static struct border_step border_step(const struct border_axis *a, float at,
		float from, float to)
{
	float k = a->pixels / a->whole, whole;
	int low = floorf(from * k + .01f), high = ceilf(to * k - .01f) - 1;
	struct border_step s;

	high = max(low, high);
	at = at * k - .5f;
	whole = floorf(at);
	s.a = min(max((int) whole, low), high);
	s.b = min(max((int) whole + 1, low), high);
	s.f = (at - whole) * 256 + .5f;
	if (s.f <= 2 || s.f >= 254)
		s.a = s.b = s.f <= 2 ? s.a : s.b;
	s.a = min(max(s.a, 0), a->pixels - 1);
	s.b = min(max(s.b, 0), a->pixels - 1);
	return s;
}

/**
 * Find where the pixels of a line across a border picture come from.
 *
 * \param a       the direction
 * \param factor  size of the tiles between the corners, for their picture
 * \param from    first pixel on the screen
 * \param count   number of pixels
 * \param out     gets the places
 */
static void border_steps(const struct border_axis *a, float factor, int from,
		int count, struct border_step *out)
{
	float middle = a->size - a->width[0] - a->width[1];
	float part = a->whole - a->slice[0] - a->slice[1];
	float tile = a->repeat == 's' ? middle : part * factor;
	float gap = 0, first = 0, t, u;
	int i, n;

	if (a->repeat == 'o' && tile > 0)
		tile = middle / max(1.f, floorf(middle / tile + .5f));
	if (a->repeat == 'r')
		first = (middle - tile) / 2;
	if (a->repeat == 'p' && tile > 0) {
		n = middle / tile + 1e-3f;
		gap = (middle - n * tile) / (n + 1);
		first = gap;
		if (n == 0)
			tile = 0;
	}
	for (i = 0; i < count; i++) {
		out[i].a = -1;
		t = from + i + .5f - a->start;
		if (t < 0 || t >= a->size)
			continue;
		if (t < a->width[0]) {
			if (a->slice[0] > 0)
				out[i] = border_step(a, t * a->slice[0] /
						a->width[0], 0, a->slice[0]);
			continue;
		}
		if (t >= a->size - a->width[1]) {
			if (a->slice[1] > 0)
				out[i] = border_step(a, a->whole - (a->size -
						t) * a->slice[1] / a->width[1],
						a->whole - a->slice[1],
						a->whole);
			continue;
		}
		if (tile <= 0 || part <= 0)
			continue;
		u = t - a->width[0] - first;
		u -= floorf(u / (tile + gap)) * (tile + gap);
		if (u < tile)
			out[i] = border_step(a, a->slice[0] + u / tile * part,
					a->slice[0], a->slice[0] + part);
	}
}

/** Get a pixel of a border picture between four of its pixels. */
static uint32_t border_pixel(const struct border_picture *b,
		const struct border_step *x, const struct border_step *y)
{
	const uint32_t *top = b->p + y->a * b->stride;
	const uint32_t *low = b->p + y->b * b->stride;
	uint32_t v[4] = { top[x->a] | b->solid, top[x->b] | b->solid,
			low[x->a] | b->solid, low[x->b] | b->solid };
	uint32_t part[4], alpha = 0, out;
	int i, shift;

	if (v[0] == v[1] && v[0] == v[2] && v[0] == v[3])
		return v[0];
	part[0] = (256 - x->f) * (256 - y->f);
	part[1] = x->f * (256 - y->f);
	part[2] = (256 - x->f) * y->f;
	part[3] = x->f * y->f;
	for (i = 0; i < 4; i++) {
		part[i] = (part[i] >> 4) * (v[i] >> 24);
		alpha += part[i];
	}
	if (alpha == 0)
		return 0;
	out = ((alpha + 2048) >> 12) << 24;
	for (shift = 0; shift < 24; shift += 8) {
		uint64_t sum = alpha / 2;

		for (i = 0; i < 4; i++)
			sum += (uint64_t) part[i] * ((v[i] >> shift) & 0xff);
		out |= (uint32_t) (sum / alpha) << shift;
	}
	return out;
}

/** Read up to four values for the sides of a box into their places. */
static int border_values(const char *s, const char *at[4])
{
	static const int same[4] = { 0, 0, 0, 1 };
	int i, count = 0;

	while (count < 4 && *s != '\0') {
		if (take(&s, "fill"))
			continue;
		at[count++] = s;
		s += strcspn(s, " ");
		s += *s == ' ';
	}
	for (i = max(count, 1); i < 4 && count > 0; i++)
		at[i] = at[same[i]];
	return count;
}

/** Read a value that can be a number. Gives whether it is one. */
static bool border_number(const char *s, float *value)
{
	char *end;

	if (strncmp(s, "calc#", 5) == 0)
		return false;
	*value = strtof(s, &end);
	return end != s && (*end == ' ' || *end == '\0');
}

/** Find the area of the border picture. */
static struct area border_area(const struct html_paint *p)
{
	const char *text = value_of(p->box, css_computed_border_image_outset);
	const char *at[4];
	struct area a = box_area(p, 'b');
	float out[4] = { 0 };
	int i;

	if (text == NULL || border_values(text, at) == 0)
		return a;
	for (i = 0; i < 4; i++)
		if (border_number(at[i], &out[i]))
			out[i] *= p->border[i];
		else
			out[i] = read_length(p, &at[i], 0);
	a.x -= out[LEFT];
	a.y -= out[TOP];
	a.w += out[LEFT] + out[RIGHT];
	a.h += out[TOP] + out[BOTTOM];
	return a;
}

/** Find the widths of the border picture and its parts. */
static void border_sides(const struct html_paint *p, const struct area *area,
		const struct border_picture *b, float slice[4], float width[4])
{
	const char *slices = value_of(p->box, css_computed_border_image_slice);
	const char *widths = value_of(p->box, css_computed_border_image_width);
	const char *at[4], *wide[4];
	float k = 1;
	int i;

	if (slices != NULL && border_values(slices, at) == 0)
		slices = NULL;
	if (widths != NULL && border_values(widths, wide) == 0)
		widths = NULL;
	for (i = 0; i < 4; i++) {
		bool across = i == LEFT || i == RIGHT;
		float whole = across ? b->width : b->height;

		slice[i] = whole;
		if (slices != NULL && border_number(at[i], &slice[i]) == false)
			slice[i] = strncmp(at[i], "calc#", 5) == 0 ?
					read_length(p, &at[i], whole *
					p->scale) / p->scale :
					strtof(at[i], NULL) * whole / 100;
		slice[i] = min(max(slice[i], 0.f), whole);
		width[i] = 1;
		if (widths != NULL && strncmp(wide[i], "auto", 4) == 0)
			width[i] = slice[i] * p->scale;
		else if (widths == NULL || border_number(wide[i], &width[i]))
			width[i] *= p->border[i];
		else
			width[i] = max(0.f, read_length(p, &wide[i], across ?
					area->w : area->h));
	}
	if (width[LEFT] + width[RIGHT] > area->w)
		k = min(k, area->w / (width[LEFT] + width[RIGHT]));
	if (width[TOP] + width[BOTTOM] > area->h)
		k = min(k, area->h / (width[TOP] + width[BOTTOM]));
	for (i = 0; i < 4; i++)
		width[i] *= k;
}

/** Whether the border of a box is a picture that is there. */
static bool has_border_picture(const struct html_paint *p)
{
	const char *image = value_of(p->box, css_computed_border_image_source);

	return image != NULL && strcmp(image, NO_PICTURE) != 0 &&
			(strncmp(image, "url(", 4) != 0 ||
			layer_content(p, p->box, image) != NULL);
}

/** Get how much larger the parts along a side are drawn, 0 for none. */
static float side_factor(const float slice[4], const float width[4], int side)
{
	return slice[side] > 0 ? width[side] / slice[side] : 0;
}

/* exported function documented in html/redraw_layers.h */
bool html_paint_border_picture(const struct html_paint *p,
		const struct rect *clip)
{
	const char *image = value_of(p->box, css_computed_border_image_source);
	const char *slices = value_of(p->box, css_computed_border_image_slice);
	const char *repeats = value_of(p->box,
			css_computed_border_image_repeat);
	const struct area area = border_area(p);
	bool fill = slices != NULL && strstr(slices, "fill") != NULL;
	struct border_picture b;
	struct border_step *steps, *across[3], *down[3];
	struct border_axis x, y;
	struct rect r = { floorf(area.x), floorf(area.y),
			ceilf(area.x + area.w), ceilf(area.y + area.h) };
	float slice[4], width[4], factor[4];
	struct bitmap *bitmap = NULL;
	uint32_t *row;
	int stride, w, h, i, k;

	if (area.w <= 0 || area.h <= 0 || cut(&r, clip) == false)
		return true;
	w = r.x1 - r.x0;
	h = r.y1 - r.y0;
	if (border_picture(p, image, &area, &b) == false)
		return true;
	border_sides(p, &area, &b, slice, width);
	x = (struct border_axis) { area.x, area.w, { width[LEFT],
			width[RIGHT] }, { slice[LEFT], slice[RIGHT] }, b.width,
			b.w, 's' };
	y = (struct border_axis) { area.y, area.h, { width[TOP],
			width[BOTTOM] }, { slice[TOP], slice[BOTTOM] },
			b.height, b.h, 's' };
	if (repeats != NULL) {
		x.repeat = repeats[0] == 's' && repeats[1] == 'p' ? 'p' :
				repeats[0] == 'r' && repeats[1] == 'o' ? 'o' :
				repeats[0];
		repeats = strchr(repeats, ' ');
		y.repeat = repeats == NULL ? x.repeat : repeats[1] == 's' &&
				repeats[2] == 'p' ? 'p' : repeats[1] == 'r' &&
				repeats[2] == 'o' ? 'o' : repeats[1];
	}
	for (i = 0; i < 4; i++)
		factor[i] = side_factor(slice, width, i);
	steps = malloc(sizeof(*steps) * 3 * (w + h));
	if (steps != NULL)
		bitmap = make_bitmap(w, h, &row, &stride);
	if (bitmap == NULL) {
		free(steps);
		free(b.own);
		return true;
	}
	for (k = 0; k < 3; k++) {
		static const int along[2][3] = { { TOP, TOP, BOTTOM },
				{ LEFT, LEFT, RIGHT } };
		float fx = factor[along[0][k]], fy = factor[along[1][k]];

		if (k == 1 && fx == 0)
			fx = factor[BOTTOM] > 0 ? factor[BOTTOM] : p->scale;
		if (k == 1 && fy == 0)
			fy = factor[RIGHT] > 0 ? factor[RIGHT] : p->scale;
		across[k] = steps + k * w;
		down[k] = steps + 3 * w + k * h;
		border_steps(&x, fx, r.x0, w, across[k]);
		border_steps(&y, fy, r.y0, h, down[k]);
	}
	for (k = 0; k < h; k++, row += stride) {
		float t = r.y0 + k + .5f - area.y;
		int line = t < width[TOP] ? 0 : t < area.h - width[BOTTOM] ?
				1 : 2;

		for (i = 0; i < w; i++) {
			float u = r.x0 + i + .5f - area.x;
			int column = u < width[LEFT] ? 0 : u < area.w -
					width[RIGHT] ? 1 : 2;
			const struct border_step *sx = &across[line][i];
			const struct border_step *sy = &down[column][k];

			row[i] = sx->a < 0 || sy->a < 0 || (line == 1 &&
					column == 1 && fill == false) ? 0 :
					border_pixel(&b, sx, sy);
		}
	}
	free(steps);
	free(b.own);
	return draw_bitmap(p, bitmap, &r, r.x0, r.y0, w, h, BITMAPF_NONE);
}

/** Get the width of the outline of a box, 0 if there is none. */
static float outline_width(const struct html_content *c,
		const struct box *box)
{
	css_fixed length = 0;
	css_unit unit = CSS_UNIT_PX;

	if (css_computed_outline_style(box->style) <= CSS_OUTLINE_STYLE_NONE)
		return 0;
	css_computed_outline_width(box->style, &length, &unit);
	return FIXTOFLT(css_unit_len2device_px(box->style, &c->unit_len_ctx,
			length, unit));
}

/** Get the space between a box and its outline. */
static float outline_offset(const struct html_paint *p)
{
	const char *s = value_of(p->box, css_computed_outline_offset);

	if (s != NULL && strcmp(s, "inset") == 0)
		return -outline_width(p->c, p->box) * p->scale;
	return s == NULL ? 0 : read_length(p, &s, 0);
}

/* exported function documented in html/redraw_layers.h */
bool html_paint_has_outline(const struct box *box)
{
	return css_computed_outline_style(box->style) > CSS_OUTLINE_STYLE_NONE;
}

/* exported function documented in html/redraw_layers.h */
int html_paint_frame_reach(const struct html_content *c, struct box *box)
{
	struct html_paint p = { .c = c, .box = box, .scale = 1 };
	float width = outline_width(c, box), reach = 0;
	struct area a;
	int i;

	if (width > 0)
		reach = max(0.f, width + outline_offset(&p) + 2);
	if (value_of(box, css_computed_border_image_source) != NULL) {
		for (i = 0; i < 4; i++)
			p.border[i] = box->border[i].width;
		a = border_area(&p);
		reach = max(reach, max(max(-a.x, -a.y), max(a.x + a.w, a.y +
				a.h)) + 1);
	}
	return min(reach, 4000.f);
}

/* exported function documented in html/redraw_layers.h */
bool html_paint_outline(struct html_paint *p, const struct rect *clip)
{
	struct box frame = { .type = BOX_BLOCK, .style = p->box->style };
	struct html_paint q;
	struct shadow s = { 0 };
	struct rect in = p->edge, part[3];
	float size = outline_width(p->c, p->box) * p->scale;
	int width = size > 0 ? max(1, (int) size) : 0;
	int offset = lroundf(outline_offset(p));
	css_color colour = 0;
	bool ok = true;
	int i;

	css_computed_outline_color(p->box->style, &colour);
	if (width == 0 || colour >> 24 == 0)
		return true;
	in.x0 -= offset;
	in.y0 -= offset;
	in.x1 += offset;
	in.y1 += offset;
	if (in.x0 > in.x1)
		in.x0 = in.x1 = (in.x0 + in.x1) / 2;
	if (in.y0 > in.y1)
		in.y0 = in.y1 = (in.y0 + in.y1) / 2;
	frame.x = in.x0;
	frame.y = in.y0;
	frame.width = in.x1 - in.x0;
	frame.height = in.y1 - in.y0;
	for (i = 0; i < 4; i++) {
		frame.border[i].style = css_computed_outline_style(
				p->box->style);
		if (frame.border[i].style == CSS_BORDER_STYLE_AUTO)
			frame.border[i].style = CSS_BORDER_STYLE_SOLID;
		frame.border[i].c = colour;
		frame.border[i].width = width;
	}
	find_radii(p);
	if (p->rounded == false)
		return p->ctx->plot->clip(p->ctx, clip) == NSERROR_OK &&
				html_redraw_borders(&frame, 0, 0, frame.width,
				frame.height, clip, 1, p->ctx);
	q = *p;
	q.box = &frame;
	q.scale = 1;
	q.again = q.framed = false;
	q.edge = (struct rect) { in.x0 - width, in.y0 - width, in.x1 + width,
			in.y1 + width };
	shadow_radii(p, &s, offset + width);
	memset(&q.outer, 0, sizeof(q.outer));
	memcpy(q.outer.radius, s.radius, sizeof(q.outer.radius));
	q.outer.edge = q.edge;
	for (i = 0; i < 4; i++)
		q.border[i] = width;
	find_corners(&q);
	corners_save(&q, &q.outer, clip);
	html_paint_border_parts(&q, clip, part);
	for (i = 0; i < 3 && ok; i++)
		if (part[i].x0 < part[i].x1)
			ok = p->ctx->plot->clip(p->ctx, &part[i]) ==
					NSERROR_OK && html_redraw_borders(
					&frame, 0, 0, frame.width,
					frame.height, &part[i], 1, p->ctx);
	return html_paint_end(&q, clip) && ok;
}

/* exported function documented in html/redraw_layers.h */
bool html_paint_has_mask(const struct html_paint *p)
{
	const char *images = lwc_string_data(css_computed_mask_image(
			p->box->style));
	int i, count = count_items(images);

	for (i = 0; i < count; i++)
		if (strncmp(item_at(images, i), "none", 4) != 0 &&
				is_local(p->c, item_at(images, i)) == false)
			return true;
		else if (is_local(p->c, item_at(images, i)) &&
				html_reference_found(p, item_at(images, i)))
			return true;
	return false;
}

/* exported function documented in html/redraw_layers.h */
int html_paint_mask_count(const struct html_paint *p)
{
	return count_items(lwc_string_data(css_computed_mask_image(
			p->box->style)));
}

/* exported function documented in html/redraw_layers.h */
bool html_paint_mask_is_element(const struct html_paint *p, int layer)
{
	const char *image = item_at(lwc_string_data(css_computed_mask_image(
			p->box->style)), layer - 1);

	return is_local(p->c, image) || html_reference_is_mask(p, image);
}

/* exported function documented in html/redraw_layers.h */
bool html_paint_mask(struct html_paint *p, const struct rect *clip)
{
	const char *mode = p->mask_mode == NULL || *p->mask_mode == 'm' ?
			"mask" : *p->mask_mode == 'a' ?
			"mask-mode=\"alpha\" mask" :
			"mask-mode=\"luminance\" mask";
	const char *images = lwc_string_data(css_computed_mask_image(
			p->box->style));
	bool ok = true;
	int i;

	p->mask = true;
	for (i = count_items(images) - 1; i >= 0 && ok; i--)
		if (p->layer > 0 && p->layer != i + 1)
			continue;
		else if (is_local(p->c, item_at(images, i)) ||
				html_reference_is_mask(p, item_at(images, i)))
			ok = html_reference_draw(p, item_at(images, i), mode,
					clip);
		else if (strncmp(item_at(images, i), "none", 4) != 0)
			ok = draw_layer(p, p->box, item_at(images, i), i,
					clip, 0xffffff);
	p->mask = false;
	return ok;
}

/* exported function documented in html/redraw_layers.h */
bool html_paint_is_in_text(const struct box *box)
{
	const char *clips = text_of(box, css_computed_background_clip);

	return clips != NULL && strstr(clips, "text") != NULL;
}

/* exported function documented in html/redraw_layers.h */
bool html_paint_is_in_border(const struct box *box)
{
	const char *clips = text_of(box, css_computed_background_clip);

	return clips != NULL && strstr(clips, "border-area") != NULL;
}

/* exported function documented in html/redraw_layers.h */
bool html_paint_border_shape(const struct html_paint *p,
		const struct rect *clip)
{
	struct box frame = { .type = BOX_BLOCK, .style = p->box->style };
	struct html_paint q = *p;
	struct rect part[3] = { *clip };
	int i, count = p->rounded ? 3 : 1;
	bool ok = true;

	frame.x = p->edge.x0 + p->border[LEFT];
	frame.y = p->edge.y0 + p->border[TOP];
	frame.width = p->edge.x1 - p->border[RIGHT] - frame.x;
	frame.height = p->edge.y1 - p->border[BOTTOM] - frame.y;
	for (i = 0; i < 4; i++) {
		frame.border[i] = p->box->border[i];
		frame.border[i].width = p->border[i];
		frame.border[i].c = 0xff000000;
		if (frame.border[i].style > CSS_BORDER_STYLE_DOUBLE)
			frame.border[i].style = CSS_BORDER_STYLE_SOLID;
	}
	q.box = &frame;
	q.scale = 1;
	q.again = q.framed = false;
	if (p->rounded)
		html_paint_border_parts(&q, clip, part);
	for (i = 0; i < count && ok; i++)
		if (part[i].x0 < part[i].x1)
			ok = p->ctx->plot->clip(p->ctx, &part[i]) ==
					NSERROR_OK && html_redraw_borders(
					&frame, 0, 0, frame.width,
					frame.height, &part[i], 1, p->ctx);
	for (i = 0; i < 4 && ok && p->rounded; i++)
		ok = draw_border_corner(&q, i, clip);
	return ok;
}
