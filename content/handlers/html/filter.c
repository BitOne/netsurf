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
 * Filters, masks and clip paths that are elements of SVG, used by boxes.
 *
 * The element is written as a drawing of its own when it is needed for the
 * first time after a build of the boxes, and read again if the text changed.
 */

#include <math.h>
#include <stdlib.h>
#include <string.h>

#include <svgtiny.h>

#include "utils/nsurl.h"
#include "utils/utils.h"
#include "netsurf/content.h"
#include "netsurf/plotters.h"
#include "content/hlcache.h"
#include "content/content_protected.h"
#include "html/html.h"
#include "html/private.h"
#include "html/box.h"
#include "html/box_inspect.h"
#include "html/filter.h"
#include "html/object.h"
#include "html/picture.h"
#include "html/redraw_group.h"
#include "html/redraw_layers.h"
#include "html/transform.h"
#include "html/xml.h"
#include "image/svg.h"
#include "image/svg_filter.h"

/** Element that boxes refer to */
struct html_reference {
	struct html_reference *next;
	char *url;		/**< Value without url() */
	unsigned int build;	/**< When it was looked up, 0 for never */
	char *text;		/**< Drawing with the element, or NULL */
	size_t length;
	struct svgtiny_filter *filter;
	/** Drawing of a box with the mask or clip path */
	struct svgtiny_diagram *diagram;
	int width, height;	/**< Size of that box */
	int reach;		/**< How far the picture goes around it */
	/** Attributes of the picture that name the element, not a copy */
	const char *name;
	bool ended;		/**< The text is a whole file */
};

/** Image of a filter that is drawn */
struct image_job {
	const struct html_paint *p;
	const struct svgtiny_primitive *image;
	const struct rect *area;	/**< Place of the picture */
	struct hlcache_handle *h;
	float part[4];		/**< Place in the picture */
	struct rect cut;	/**< The same in whole pixels */
};

/** Get the address in a url(), for the caller to free. */
static char *address_of(const char *s)
{
	if (strncmp(s, "url(", 4) != 0)
		return NULL;
	s += 4;
	if (*s == '"')
		return strndup(s + 1, strcspn(s + 1, "\""));
	return strndup(s, strcspn(s, ")"));
}

/* exported function documented in html/filter.h */
const char *html_filter_skip(const char *s)
{
	s += strcspn(s, "(\"");
	if (s[0] == '(' && s[1] == '"')
		s += 2 + strcspn(s + 2, "\"");
	s += strcspn(s, ")");
	if (*s == ')')
		s++;
	return s + strspn(s, " ");
}

/** Get the name of an element of the page from its address, or NULL. */
static const char *local_name(const html_content *c, const char *url)
{
	const char *base = nsurl_access(content_get_url(
			(struct content *) &c->base));
	size_t length = strcspn(base, "#");

	if (*url == '#')
		return url + 1;
	return strncmp(url, base, length) == 0 && url[length] == '#' ?
			url + length + 1 : NULL;
}

/** Find what was fetched for a box, NULL if it is not there yet. */
static struct hlcache_handle *find_file(const html_content *c,
		const struct box *box, const char *address)
{
	struct content_html_object *o;
	struct hlcache_handle *found = NULL;
	nsurl *url;

	if (nsurl_create(address, &url) != NSERROR_OK)
		return NULL;
	for (o = c->object_list; o != NULL && found == NULL; o = o->next)
		if (o->background && o->content != NULL && (box == NULL ||
				o->box == box) && content_get_status(
				o->content) == CONTENT_STATUS_DONE &&
				nsurl_compare(o->url, url, NSURL_COMPLETE))
			found = o->content;
	nsurl_unref(url);
	return found;
}

/** Forget what was read for a reference. */
static void drop_reading(struct html_reference *r)
{
	if (r->filter != NULL)
		svgtiny_filter_free(r->filter);
	if (r->diagram != NULL)
		svgtiny_free(r->diagram);
	r->filter = NULL;
	r->diagram = NULL;
}

/**
 * Find an element that a box refers to.
 *
 * \param c    document
 * \param box  the box
 * \param s    value that starts with url()
 * \return the element, its text is NULL if it is not there
 */
static struct html_reference *find_reference(html_content *c,
		const struct box *box, const char *s)
{
	char *url = address_of(s), *text = NULL;
	struct html_reference *r;
	struct hlcache_handle *h;
	const char *name;
	const uint8_t *data;
	size_t length = 0;

	if (url == NULL)
		return NULL;
	for (r = c->references; r != NULL && strcmp(r->url, url) != 0;
			r = r->next)
		;
	if (r == NULL) {
		r = calloc(1, sizeof(*r));
		if (r == NULL) {
			free(url);
			return NULL;
		}
		r->url = url;
		r->next = c->references;
		c->references = r;
	} else {
		free(url);
	}
	if (r->build == c->build + 1)
		return r;
	name = local_name(c, r->url);
	if (name != NULL) {
		text = html_svg_write_named(c, name, &length);
	} else {
		h = find_file(c, box, r->url);
		if (h == NULL)
			return r;
		data = content_get_source_data(h, &length);
		text = data == NULL ? NULL : malloc(length + 1);
		if (text != NULL) {
			memcpy(text, data, length);
			text[length] = '\0';
		}
	}
	r->build = c->build + 1;
	if (text != NULL && r->text != NULL && r->length == length &&
			memcmp(text, r->text, length) == 0) {
		free(text);
		return r;
	}
	drop_reading(r);
	free(r->text);
	r->text = text;
	r->length = length;
	r->ended = name == NULL;
	return r;
}

/** Add the end of a drawing to the text of a reference. */
static char *end_text(const struct html_reference *r, const char *more,
		size_t *length)
{
	size_t n = strlen(more), old = r->length;
	char *text = malloc(old + n + 7);

	while (old > 6 && r->ended && memcmp(r->text + old - 6, "</svg>", 6) !=
			0)
		old--;
	if (r->ended)
		old = old > 6 ? old - 6 : r->length;
	if (text == NULL)
		return NULL;
	memcpy(text, r->text, old);
	memcpy(text + old, more, n);
	memcpy(text + old + n, "</svg>", 7);
	*length = old + n + 6;
	return text;
}

/** Find a filter element, NULL if it is not there. */
static struct svgtiny_filter *find_filter(html_content *c,
		const struct box *box, const char *s)
{
	struct html_reference *r = find_reference(c, box, s);
	const char *id;
	char *text;
	size_t length;

	if (r == NULL || r->text == NULL || r->filter != NULL)
		return r == NULL ? NULL : r->filter;
	id = strchr(r->url, '#');
	if (id == NULL || id[1] == '\0')
		return NULL;
	if (local_name(c, r->url) == NULL) {
		r->filter = svgtiny_filter_create(r->text, r->length, id + 1);
		return r->filter;
	}
	text = end_text(r, "", &length);
	if (text != NULL)
		r->filter = svgtiny_filter_create(text, length, id + 1);
	free(text);
	return r->filter;
}

/** Start to fetch a file for a box. */
static bool fetch(html_content *c, struct box *box, const char *address)
{
	bool ok = true;
	nsurl *url;

	if (nsurl_create(address, &url) != NSERROR_OK)
		return true;
	if (find_file(c, box, address) == NULL)
		ok = html_fetch_object(c, url, box, CONTENT_IMAGE, true);
	nsurl_unref(url);
	return ok;
}

/** Get the whole address of the image of a filter, for the caller to free. */
static char *image_address(const html_content *c,
		const struct svgtiny_primitive *p)
{
	char *address;
	nsurl *url;

	if (p->type != svgtiny_FE_IMAGE || p->href == NULL ||
			p->href[0] == '#' || nsurl_join(c->base_url, p->href,
			&url) != NSERROR_OK)
		return NULL;
	address = strdup(nsurl_access(url));
	nsurl_unref(url);
	return address;
}

/** Start to fetch what a list of filters needs. */
static bool fetch_filters(html_content *c, struct box *box, const char *s)
{
	struct svgtiny_filter *f;
	bool ok = true;
	unsigned int i;
	char *url;

	while (ok && (s = strstr(s, "url(")) != NULL) {
		url = address_of(s);
		if (url == NULL)
			return false;
		if (local_name(c, url) == NULL) {
			ok = fetch(c, box, url);
			free(url);
			s = html_filter_skip(s);
			continue;
		}
		free(url);
		f = find_filter(c, box, s);
		for (i = 0; f != NULL && ok && i < f->count; i++) {
			url = image_address(c, &f->primitive[i]);
			if (url != NULL)
				ok = fetch(c, box, url);
			free(url);
		}
		s = html_filter_skip(s);
	}
	return ok;
}

/* exported function documented in html/filter.h */
bool html_filter_fetch(html_content *c, struct box *box)
{
	lwc_string *filter, *below;

	if (box->style == NULL)
		return true;
	filter = css_computed_clip_path(box->style);
	if (filter != NULL && strncmp(lwc_string_data(filter), "url(\"", 5) == 0
			&& lwc_string_data(filter)[5] != '#'
			&& fetch_filters(c, box, lwc_string_data(filter)) ==
			false)
		return false;
	filter = css_computed_filter(box->style);
	below = css_computed_backdrop_filter(box->style);
	return (filter == NULL || fetch_filters(c, box,
			lwc_string_data(filter))) && (below == NULL ||
			fetch_filters(c, box, lwc_string_data(below)));
}

/** Make an area hold a box and the boxes in it, from the place of the box. */
static void add_boxes(const struct box *b, double side[4])
{
	double part[4];
	const struct box *c;
	int i;

	side[0] = min(side[0], -b->border[LEFT].width);
	side[1] = min(side[1], -b->border[TOP].width);
	side[2] = max(side[2], b->padding[LEFT] + b->width +
			b->padding[RIGHT] + b->border[RIGHT].width);
	side[3] = max(side[3], b->padding[TOP] + b->height +
			b->padding[BOTTOM] + b->border[BOTTOM].width);
	if (b->style != NULL && box_overflow_x(b) !=
			CSS_OVERFLOW_VISIBLE)
		return;
	for (c = b->children; c != NULL; c = c->next) {
		part[0] = part[1] = INFINITY;
		part[2] = part[3] = -INFINITY;
		add_boxes(c, part);
		if ((c->flags & TRANSFORMED) != 0 &&
				c->transform->hidden == false)
			html_matrix_bounds(c->transform->m, part);
		for (i = 0; i < 2; i++) {
			side[i] = min(side[i], part[i] + (i == 0 ? c->x :
					c->y));
			side[i + 2] = max(side[i + 2], part[i + 2] + (i == 0 ?
					c->x : c->y));
		}
	}
}

/** Set the place of a filter to that of a box. */
static void find_place(const struct html_paint *p, const struct rect *area,
		struct svg_filter_place *place)
{
	double side[4] = { 0, 0, 0, 0 };
	float x, y;

	memset(place, 0, sizeof(*place));
	place->sx = place->sy = p->scale;
	place->tx = p->edge.x0 - area->x0;
	place->ty = p->edge.y0 - area->y0;
	place->viewport[0] = (p->edge.x1 - p->edge.x0) / p->scale;
	place->viewport[1] = (p->edge.y1 - p->edge.y0) / p->scale;
	place->box[2] = place->viewport[0];
	place->box[3] = place->viewport[1];
	if (place->box[2] > 0 && place->box[3] > 0)
		return;
	add_boxes(p->box, side);
	x = p->border[LEFT] / p->scale;
	y = p->border[TOP] / p->scale;
	place->box[0] = min(0, x + side[0]);
	place->box[1] = min(0, y + side[1]);
	place->box[2] = max(place->viewport[0], x + side[2]) -
			place->box[0];
	place->box[3] = max(place->viewport[1], y + side[3]) -
			place->box[1];
}

/** Paint the image of a filter. */
static bool paint_image(void *pw, const struct rect *area)
{
	const struct image_job *job = pw;
	struct rect r = job->cut;
	struct content_redraw_data data = {
		.x = lroundf(job->part[0]) + job->area->x0,
		.y = lroundf(job->part[1]) + job->area->y0,
		.width = lroundf(job->part[2]),
		.height = lroundf(job->part[3]),
		.background_colour = 0xffffff,
		.scale = 1
	};

	r.x0 += job->area->x0;
	r.x1 += job->area->x0;
	r.y0 += job->area->y0;
	r.y1 += job->area->y0;
	if (r.x0 >= r.x1 || r.y0 >= r.y1 || data.width <= 0 ||
			data.height <= 0)
		return true;
	return job->p->ctx->plot->clip(job->p->ctx, &r) == NSERROR_OK &&
			content_redraw(job->h, &data, &r, job->p->ctx);
}

/** Get how much of the free space is before an image: Min, Mid or Max. */
static float align(const char *word)
{
	return strncmp(word, "Min", 3) == 0 ? 0 : strncmp(word, "Max", 3) ==
			0 ? 1 : 0.5f;
}

/** Make a picture without colours. */
static void clear(struct picture *p)
{
	memset(p->dot, 0, sizeof(*p->dot) * p->w * p->h);
}

/** Draw the image of a filter, which is a file or an element. */
static void draw_image(const struct svg_filter_place *at,
		const struct svgtiny_primitive *image, const float part[4],
		const struct rect *cut, struct picture *out)
{
	struct image_job job = *(struct image_job *) at->pw;
	const char *ratio = image->ratio;
	char *address;
	struct picture drawn;
	float w, h, k;

	if (image->drawing != NULL) {
		svg_draw_filter_image(at, image, part, cut, out);
		return;
	}
	address = image_address(job.p->c, image);
	job.h = address == NULL ? NULL : find_file(job.p->c, NULL, address);
	free(address);
	if (job.h == NULL)
		return;
	memcpy(job.part, part, sizeof(job.part));
	job.cut = *cut;
	w = content_get_width(job.h);
	h = content_get_height(job.h);
	if (strncmp(ratio, "none", 4) != 0 && w > 0 && h > 0) {
		k = strstr(ratio, "slice") != NULL ? max(part[2] / w, part[3] /
				h) : min(part[2] / w, part[3] / h);
		if (strlen(ratio) < 8)
			ratio = "xMidYMid";
		job.part[0] += (part[2] - w * k) * align(ratio + 1);
		job.part[1] += (part[3] - h * k) * align(ratio + 5);
		job.part[2] = w * k;
		job.part[3] = h * k;
	}
	if (html_group_alone(job.p->ctx, job.area, paint_image, &job,
			&drawn) == false)
		return;
	if (drawn.w == out->w && drawn.h == out->h) {
		free(out->dot);
		out->dot = drawn.dot;
	} else {
		clear(out);
		free(drawn.dot);
	}
}

/* exported function documented in html/filter.h */
void html_filter_apply(const struct html_paint *p, const char *s,
		const struct rect *area, bool *secret, struct picture *out)
{
	struct svgtiny_filter *f = find_filter((html_content *) p->c, p->box,
			s);
	struct image_job job = { .p = p, .area = area };
	struct svg_filter_place place;

	if (f == NULL)
		return;
	find_place(p, area, &place);
	place.image = draw_image;
	place.pw = &job;
	place.secret = *secret;
	svg_filter_apply(f, &place, out);
	*secret = place.secret;
}

/* exported function documented in html/filter.h */
float html_filter_reach(const struct html_paint *p, const char *s)
{
	struct svgtiny_filter *f = find_filter((html_content *) p->c, p->box,
			s);
	struct svg_filter_place place;
	float part[4], reach;

	if (f == NULL)
		return 0;
	find_place(p, &p->edge, &place);
	svg_filter_region(f, &place, part);
	reach = max(max(-part[0], -part[1]), max(part[2] - (p->edge.x1 -
			p->edge.x0), part[3] - (p->edge.y1 - p->edge.y0)));
	return max(reach, 0.f) + svg_filter_reach(f, &place);
}

/* exported function documented in html/filter.h */
bool html_reference_found(const struct html_paint *p, const char *s)
{
	struct html_reference *r = find_reference((html_content *) p->c,
			p->box, s);

	return r != NULL && r->text != NULL;
}

/** Tell if the element of a reference is a mask. */
static bool names_mask(const struct html_reference *r)
{
	const char *id = strchr(r->url, '#'), *s = r->text;
	size_t length = id == NULL ? 0 : strlen(++id);

	while (length > 0 && s != NULL && (s = strstr(s, " id=")) != NULL) {
		s += 5;
		if (strncmp(s, id, length) != 0 || (s[length] != '"' &&
				s[length] != '\''))
			continue;
		while (s > r->text && *s != '<')
			s--;
		return strncmp(s, "<mask", 5) == 0;
	}
	return false;
}

/* exported function documented in html/filter.h */
bool html_reference_is_mask(const struct html_paint *p, const char *s)
{
	struct html_reference *r;

	if (strncmp(s, "url(\"", 5) != 0 || strcspn(s, "#") > strcspn(s, ")"))
		return false;
	r = find_reference((html_content *) p->c, p->box, s);
	return r != NULL && r->text != NULL && names_mask(r);
}

/**
 * Get a drawing of the border box of a box with its mask or clip path.
 *
 * \param reach  how far the drawing goes on around the box, or less than 0
 */
static struct svgtiny_diagram *find_diagram(const struct html_paint *p,
		const char *s, const char *name, int reach)
{
	struct html_reference *r = find_reference((html_content *) p->c,
			p->box, s);
	int w = (p->edge.x1 - p->edge.x0) / p->scale;
	int h = (p->edge.y1 - p->edge.y0) / p->scale;
	char more[400], *text;
	const char *id;
	size_t length;

	id = r == NULL ? NULL : strchr(r->url, '#');
	if (id == NULL || r->text == NULL || strlen(id) > 200 || w <= 0 ||
			h <= 0 || strpbrk(id, "\"&<>()") != NULL ||
			(name[0] == 'm' && names_mask(r) == false))
		return NULL;
	if (r->diagram != NULL && (r->width != w || r->height != h ||
			r->reach < reach || strcmp(r->name, name) != 0)) {
		svgtiny_free(r->diagram);
		r->diagram = NULL;
	}
	if (r->diagram == NULL) {
		snprintf(more, sizeof(more), "<svg width=\"%d\" height=\"%d\" "
				"viewBox=\"0 0 %d %d\" overflow=\"visible\">"
				"<rect %s=\"url(%s)\" width=\"%d\" "
				"height=\"%d\" %s stroke-width=\"%d\"/>"
				"</svg>", w, h, w, h, name, id, w, h,
				reach <= 0 ? "" :
				"fill=\"none\" stroke=\"#000\"",
				reach <= 0 ? 0 : max(reach * 2, min(w, h) +
				2));
		text = end_text(r, more, &length);
		r->diagram = svgtiny_create();
		if (text != NULL && r->diagram != NULL)
			svgtiny_parse(r->diagram, text, length, "", w, h);
		free(text);
		r->reach = reach;
		r->name = name;
		r->width = w;
		r->height = h;
	}
	return r->diagram;
}

/* exported function documented in html/filter.h */
bool html_reference_draw(const struct html_paint *p, const char *s,
		const char *name, const struct rect *clip)
{
	int reach = ceilf(max(max(p->edge.x0 - clip->x0, clip->x1 -
			p->edge.x1), max(p->edge.y0 - clip->y0, clip->y1 -
			p->edge.y1)) / p->scale);
	struct svgtiny_diagram *d = find_diagram(p, s, name, reach <= 0 ? 0 :
			(reach + 255) & ~255);
	float m[6] = { p->scale, 0, 0, p->scale, p->edge.x0, p->edge.y0 };

	return d == NULL || (p->ctx->plot->clip(p->ctx, clip) ==
			NSERROR_OK && svg_draw_diagram(p->ctx, d, m, clip));
}

/* exported function documented in html/filter.h */
bool html_reference_hides(const struct html_paint *p, const char *s, float x,
		float y)
{
	struct svgtiny_diagram *d = html_reference_found(p, s) ?
			find_diagram(p, s, "clip-path", -1) : NULL;
	const struct svgtiny_clip *clip;
	unsigned int i;
	int which;

	if (d == NULL || d->shape_count == 0)
		return false;
	for (which = d->shape[d->shape_count - 1].clip; which != svgtiny_NONE;
			which = clip->outer) {
		clip = &d->clip[which];
		for (i = 0; i < clip->part_count; i++)
			if (html_group_in_path(clip->part[i].path,
					clip->part[i].path_length,
					clip->part[i].even_odd, x, y))
				break;
		if (i == clip->part_count)
			return true;
	}
	return false;
}

/* exported function documented in html/filter.h */
void html_reference_forget(html_content *c)
{
	struct html_reference *r;

	while ((r = c->references) != NULL) {
		c->references = r->next;
		drop_reading(r);
		free(r->url);
		free(r->text);
		free(r);
	}
}
