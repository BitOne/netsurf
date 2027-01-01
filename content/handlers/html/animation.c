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
 * Every animated element has a list of animations in the order in which they
 * apply. Its style without animations is kept, and what the animations change
 * is a list of declarations that is applied after the style attribute. A
 * timer moves the time on. If the new values only change how an element is
 * painted, its boxes get the new style and are painted again. Other changes
 * need an update of the box tree.
 *
 * Animations without an end never get much of the processor: they are painted
 * a few times a second, and they stand still if they would need a layout.
 */

#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <dom/dom.h>
#include <dom/core/script.h>
#include <nsutils/time.h>

#include "utils/corestrings.h"
#include "utils/errors.h"
#include "utils/nsurl.h"
#include "utils/utils.h"
#include "netsurf/browser_window.h"
#include "netsurf/misc.h"
#include "netsurf/types.h"
#include "content/content_protected.h"
#include "css/interpolate.h"
#include "css/select.h"
#include "css/utils.h"
#include "desktop/gui_internal.h"
#include "javascript/js.h"

#include "html/html.h"
#include "html/private.h"
#include "html/animation.h"
#include "html/box.h"
#include "html/box_construct.h"
#include "html/box_inspect.h"
#include "html/layers.h"
#include "html/rebuild.h"
#include "html/styles.h"
#include "html/transform.h"
#include "html/space.h"

#define BINS 64

#define MAX_ANIMATIONS 256

#define MAX_ITEMS 256

#define SHORT 3000

#define LONGEST_WAIT 3600000.0

/** A timing function */
struct easing {
	enum {
		EASING_LINEAR,
		EASING_BEZIER,
		EASING_STEPS,
		EASING_POINTS
	} kind;
	double v[4]; /**< points of the curve, or the number of steps */
	int place; /**< for steps: bit 0 jumps at the start, bit 1 at the end,
			both if it is 3, none if it is 0 */
	int count; /**< number of points */
	double (*points)[2]; /**< points of linear(): input, output */
};

/** Most iterations that are added to a value */
#define MAX_GROWTH 1000

/** A block of keyframes */
struct frame {
	double offset; /**< place from 0 to 1 */
	char *text; /**< declarations */
	enum css_mix mix;
	bool has_mix; /**< whether mix was given */
	bool has_easing; /**< whether easing was given */
	struct easing easing;
	char **names; /**< properties, or NULL if they were not read yet */
	int name_count;
};

/** The keyframes of an animation. Elements share them. */
struct frames {
	int refs;
	char *source; /**< the text they were made of */
	struct frame *list; /**< blocks in order of their place */
	int count;
	bool custom; /**< whether custom properties are set */
};

/** The keyframes that belong to a name */
struct named {
	struct named *next;
	char *name;
	uint32_t made; /**< state of the styles when they were looked up */
	unsigned int selection; /**< state of the style sheets then */
	struct frames *frames; /**< NULL if there are none */
};

/** The value of a property at one place */
struct point {
	double offset;
	char *text; /**< computed value, or NULL for the one below */
	enum css_mix mix; /**< CSS_MIX_BETWEEN to replace the one below */
	const struct easing *easing; /**< of the way to the next point */
};

/** What an animation does with one property */
struct track {
	char *name;
	struct point *points;
	int count;
};

/** Where an animation is */
enum phase {
	PHASE_IDLE,
	PHASE_BEFORE,
	PHASE_ACTIVE,
	PHASE_AFTER
};

/** An animation */
struct animation {
	struct animation *next;
	int id;
	int order; /**< place among those of the same kind */
	enum html_animation_kind kind;
	int pseudo;
	char *name; /**< name of the keyframes, or of the property */
	char *easing_text;
	struct easing easing; /**< of the whole animation, or for CSS of the
				keyframes that have none */
	double numbers[HTML_ANIMATION_NUMBERS];
	struct frames *frames; /**< NULL for a transition */
	struct track *tracks; /**< NULL if they were not made yet */
	int track_count;
	const css_computed_style *made_for; /**< style the tracks are for */
	uint32_t made_serial; /**< serial of the parent for the tracks */
	char *made_custom; /**< custom properties the tracks are for */
	bool paused; /**< paused by animation-play-state */
	bool waiting; /**< starts with the first layout */
	bool own_state; /**< a script played or paused it, the styles do not */
	bool own_frames; /**< a script gave it keyframes */
	bool own_easing; /**< a script gave it an easing */
	unsigned int own_numbers; /**< bits of the numbers of a script */
	bool told; /**< scripts have an object for it */
	bool finished; /**< scripts were told about the end */
	bool claimed; /**< used while a list of names is compared */
	enum phase phase; /**< at the last look */
	double iteration; /**< at the last look */
	char *reverse_from; /**< for a transition: value that a transition
				back must have as its end */
	double reverse_factor; /**< for a transition: part of the way */
};

/** One property that the animations change */
struct entry {
	char *name;
	char *value;
	bool important; /**< a transition, which is above all rules */
};

/** What the animations change */
struct overlay {
	struct entry *list;
	int count;
};

/** An element with animations */
struct element {
	struct element *next;
	dom_node *node;
	css_select_results *base; /**< styles without animations */
	struct animation *list; /**< in the order in which they apply */
	struct overlay applied[3]; /**< what the current styles have */
	double advanced; /**< time of the values in applied */
	bool stale; /**< something other than the time changed */
};

/** Number of places for the styles that changes give */
#define CHANGED 64

/** The styles that some changes give */
struct changed_styles {
	css_select_results *styles; /**< the result, or NULL if unused */
	css_select_results *base; /**< styles without the changes */
	css_computed_style *parent;
	css_computed_style *root;
	uint32_t selection; /**< number of the selection context */
	uint32_t styles_changed; /**< last change of all styles */
	char *text; /**< the changes */
};

/** Number of snapshots that are kept */
#define KNOWN 256

/** The computed values of a style. */
struct known {
	css_computed_style *style;
	struct css_snapshot *values;
};

/** The animations of a page */
struct html_animations {
	struct element *bins[BINS];
	struct named *named;
	struct html_animation_event *events; /**< for scripts */
	int event_count;
	int event_size;
	int last_id;
	double now; /**< time in milliseconds */
	bool fixed; /**< the time must not change now */
	bool stale; /**< an element is stale */
	bool busy; /**< in the timer or in an update of the values */
	double cost; /**< milliseconds to show one step */
	double tick_start; /**< when the last step began */
	bool measuring; /**< the cost of a step is being measured */
	css_unit_ctx units; /**< what the snapshots were made with */
	struct known known[KNOWN]; /**< snapshots of the current task */
	struct changed_styles changed[CHANGED];
};

/** What is needed to select a style */
struct place {
	html_content *c;
	dom_node *node;
	const css_computed_style *parent;
	const css_computed_style *root;
	const char *attr;
	size_t length;
};

/** A text that grows */
struct text {
	char *data;
	size_t length;
	size_t size;
};

static void tick(void *pw);

static const enum css_pseudo_element pseudos[3] = { CSS_PSEUDO_ELEMENT_NONE,
		CSS_PSEUDO_ELEMENT_BEFORE, CSS_PSEUDO_ELEMENT_AFTER };

/* Text */

/** Add a part to a text. */
static bool add_part(struct text *t, const char *s, size_t length)
{
	size_t size = t->length + length + 1;
	char *data;

	if (size > t->size) {
		data = realloc(t->data, size * 2);
		if (data == NULL)
			return false;
		t->data = data;
		t->size = size * 2;
	}
	memcpy(t->data + t->length, s, length);
	t->length += length;
	t->data[t->length] = '\0';
	return true;
}

/** Add a string to a text. */
static bool add_text(struct text *t, const char *s)
{
	return add_part(t, s, strlen(s));
}

/** Find a character outside of brackets and strings, or the end. */
static const char *find_outside(const char *s, const char *stops)
{
	int depth = 0;
	char quote = 0;

	for (; *s != '\0'; s++) {
		if (*s == '\\' && s[1] != '\0') {
			s++;
		} else if (quote != 0) {
			if (*s == quote)
				quote = 0;
		} else if (*s == '"' || *s == '\'') {
			quote = *s;
		} else if (depth == 0 && strchr(stops, *s) != NULL) {
			break;
		} else if (*s == '(' || *s == '[' || *s == '{') {
			depth++;
		} else if (*s == ')' || *s == ']' || *s == '}') {
			depth--;
		}
	}
	return s;
}

/** Copy an item of a list. The list begins again after its end. */
static void get_item(const char *list, int index, char *out, size_t size)
{
	const char *starts[MAX_ITEMS], *end;
	int count = 0;

	for (;;) {
		starts[count++] = list;
		end = find_outside(list, ",");
		if (*end == '\0' || count == MAX_ITEMS)
			break;
		list = end + 1 + strspn(end + 1, " ");
	}
	list = starts[index % count];
	end = find_outside(list, ",");
	snprintf(out, size, "%.*s", (int)(end - list), list);
}

/** Count the items of a list. */
static int count_items(const char *list)
{
	int count = 1;

	while (*(list = find_outside(list, ",")) != '\0' && count < MAX_ITEMS) {
		list++;
		count++;
	}
	return count;
}

/** Get an item of an animation or transition property. */
static void own_item(const css_computed_style *style, const char *name,
		const char *initial, int index, char *out, size_t size)
{
	lwc_string *value = css_computed_animation(style, name);

	get_item(value != NULL ? lwc_string_data(value) : initial, index, out,
			size);
}

/** Get a time of an animation or transition property in milliseconds. */
static double own_time(const css_computed_style *style, const char *name,
		int index)
{
	char item[64];

	own_item(style, name, "0s", index, item, sizeof(item));
	return strtod(item, NULL) * 1000;
}

/* Timing functions */

/** Free what a timing function owns. */
static void free_easing(struct easing *e)
{
	free(e->points);
	e->points = NULL;
}

/** Read the points of linear(). */
static void read_points(const char *s, struct easing *e)
{
	char *end;
	double value, place;
	int n = 0, i, k, items = count_items(s);

	e->kind = EASING_LINEAR;
	e->points = calloc(items * 2 + 2, sizeof(*e->points));
	if (e->points == NULL)
		return;
	while (n < items * 2) {
		value = strtod(s, &end);
		if (end == s)
			break;
		s = end + strspn(end, " ");
		e->points[n][1] = value;
		e->points[n++][0] = NAN;
		for (i = 0; i < 2; i++) {
			place = strtod(s, &end);
			if (end == s || *end != '%')
				break;
			s = end + 1 + strspn(end + 1, " ");
			if (i == 1)
				e->points[n++][1] = value;
			e->points[n - 1][0] = place / 100;
		}
		if (*s != ',')
			break;
		s += 1 + strspn(s + 1, " ");
	}
	if (n < 2)
		return;
	if (isnan(e->points[0][0]))
		e->points[0][0] = 0;
	if (isnan(e->points[n - 1][0]))
		e->points[n - 1][0] = 1;
	for (i = 1, place = e->points[0][0]; i < n; i++) {
		if (isnan(e->points[i][0]) == false) {
			place = e->points[i][0] = fmax(place, e->points[i][0]);
			continue;
		}
		for (k = i; isnan(e->points[k][0]); k++)
			;
		value = fmax(place, e->points[k][0]);
		place += (value - place) / (k - i + 1);
		e->points[i][0] = place;
	}
	e->count = n;
	e->kind = EASING_POINTS;
}

/** Read a timing function in its usual form. */
static struct easing read_easing(const char *s)
{
	static const struct {
		const char *name;
		double v[4];
	} curves[] = {
		{ "ease", { 0.25, 0.1, 0.25, 1 } },
		{ "ease-in", { 0.42, 0, 1, 1 } },
		{ "ease-out", { 0, 0, 0.58, 1 } },
		{ "ease-in-out", { 0.42, 0, 0.58, 1 } }
	};
	struct easing e = { EASING_LINEAR, { 0 }, 0, 0, NULL };
	size_t i;

	for (i = 0; i < sizeof(curves) / sizeof(curves[0]); i++) {
		if (strcmp(s, curves[i].name) == 0) {
			e.kind = EASING_BEZIER;
			memcpy(e.v, curves[i].v, sizeof(e.v));
		}
	}
	if (sscanf(s, "cubic-bezier(%lf, %lf, %lf, %lf)", &e.v[0], &e.v[1],
			&e.v[2], &e.v[3]) == 4) {
		e.kind = EASING_BEZIER;
	} else if (strncmp(s, "steps(", 6) == 0) {
		e.kind = EASING_STEPS;
		e.v[0] = fmax(1, strtod(s + 6, NULL));
		e.place = strstr(s, "both") != NULL ? 3 :
				strstr(s, "none") != NULL ? 0 :
				strstr(s, "start") != NULL ? 1 : 2;
	} else if (strncmp(s, "linear(", 7) == 0) {
		read_points(s + 7, &e);
	}
	return e;
}

/** Get one coordinate of a curve. */
static double curve_at(double a, double b, double t)
{
	return ((1 - 3 * b + 3 * a) * t + (3 * b - 6 * a)) * t * t + 3 * a * t;
}

/** Get a value of cubic-bezier(). */
static double bezier(const double v[4], double x)
{
	double low = 0, high = 1, t = x, slope;
	int i;

	if (x < 0 || x > 1) {
		if (x < 0)
			slope = v[0] > 0 ? v[1] / v[0] : v[1] == 0 && v[2] > 0 ?
					v[3] / v[2] : 0;
		else
			slope = v[2] < 1 ? (1 - v[3]) / (1 - v[2]) : v[3] == 1
					&& v[0] < 1 ? (1 - v[1]) / (1 - v[0]) :
					0;
		return x < 0 ? x * slope : 1 + (x - 1) * slope;
	}
	for (i = 0; i < 50; i++) {
		double at = curve_at(v[0], v[2], t);

		if (fabs(at - x) < 1e-9)
			break;
		if (at < x)
			low = t;
		else
			high = t;
		t = (low + high) / 2;
	}
	return curve_at(v[1], v[3], t);
}

/**
 * Get a value of a timing function.
 *
 * \param e       the function
 * \param x       input
 * \param before  whether steps are still before a jump that is just here
 */
static double ease(const struct easing *e, double x, bool before)
{
	double step, jumps;
	int i;

	switch (e->kind) {
	case EASING_BEZIER:
		return bezier(e->v, x);
	case EASING_STEPS:
		jumps = e->v[0] + (e->place == 3) - (e->place == 0);
		step = floor(x * e->v[0] + 1e-9) + (e->place & 1);
		if (before && fabs(x * e->v[0] - floor(x * e->v[0] + 0.5)) <
				1e-9)
			step -= 1;
		if (x >= 0 && step < 0)
			step = 0;
		if (x <= 1 && step > jumps)
			step = jumps;
		return step / fmax(1, jumps);
	case EASING_POINTS:
		for (i = 1; i < e->count - 1 && x >= e->points[i][0]; i++)
			;
		step = e->points[i][0] - e->points[i - 1][0];
		if (step <= 0)
			return e->points[x < e->points[i][0] ? i - 1 : i][1];
		return e->points[i - 1][1] + (e->points[i][1] -
				e->points[i - 1][1]) *
				(x - e->points[i - 1][0]) / step;
	default:
		return x;
	}
}

/* Keyframes */

/** Release keyframes. */
static void frames_unref(struct frames *f)
{
	int i, k;

	if (f == NULL || --f->refs > 0)
		return;
	for (i = 0; i < f->count; i++) {
		free(f->list[i].text);
		free_easing(&f->list[i].easing);
		for (k = 0; k < f->list[i].name_count; k++)
			free(f->list[i].names[k]);
		free(f->list[i].names);
	}
	free(f->list);
	free(f->source);
	free(f);
}

/** Read what a block says about timing and composition. */
static void read_block(struct frame *f)
{
	static const char timing[] = "animation-timing-function";
	static const char composition[] = "animation-composition";
	const char *s = f->text, *colon, *end;
	lwc_string *value;
	size_t length;
	char name[40];

	for (; *s != '\0'; s = *end == '\0' ? end : end + 1) {
		s += strspn(s, " \t\r\n\f;");
		end = find_outside(s, ";");
		colon = find_outside(s, ":;");
		length = colon - s;
		if (*colon != ':' || length >= sizeof(name) || (*s | 0x20) !=
				'a')
			continue;
		snprintf(name, sizeof(name), "%.*s", (int)length, s);
		if ((strcasecmp(name, timing) != 0 && strcasecmp(name,
				composition) != 0) || css_animation_normalise(
				name, colon + 1, end - colon - 1, &value) !=
				CSS_OK || value == NULL)
			continue;
		if (strcasecmp(name, timing) == 0) {
			get_item(lwc_string_data(value), 0, name, sizeof(name));
			free_easing(&f->easing);
			f->easing = read_easing(lwc_string_data(value));
			f->has_easing = true;
		} else {
			f->has_mix = true;
			f->mix = *lwc_string_data(value) == 'r' ?
					CSS_MIX_BETWEEN :
					strncmp(lwc_string_data(value), "acc",
					3) == 0 ? CSS_MIX_ACCUMULATE :
					CSS_MIX_ADD;
		}
		lwc_string_unref(value);
	}
}

/** Read one place of a block. Returns a number below 0 if it is not valid. */
static double read_place(const char *s, size_t length)
{
	char *end;
	double v;

	if (length == 4 && strncasecmp(s, "from", 4) == 0)
		return 0;
	if (length == 2 && strncasecmp(s, "to", 2) == 0)
		return 1;
	v = strtod(s, &end);
	return end == s || v < 0 || v > 100 || isnan(v) ? -1 : v / 100;
}

/** Add a block at one place, after those with the same place. */
static bool add_frame(struct frames *f, double offset, const char *text,
		size_t length)
{
	struct frame *list = realloc(f->list, (f->count + 1) * sizeof(*list));
	int i;

	if (list == NULL)
		return false;
	f->list = list;
	for (i = f->count; i > 0 && list[i - 1].offset > offset; i--)
		list[i] = list[i - 1];
	memset(&list[i], 0, sizeof(*list));
	list[i].offset = offset;
	list[i].text = strndup(text, length);
	f->count++;
	if (list[i].text == NULL) {
		list[i].text = strdup("");
		return false;
	}
	read_block(&list[i]);
	return true;
}

/** Make keyframes of their text: places and declarations in braces. */
static struct frames *make_frames(const char *source)
{
	struct frames *f = calloc(1, sizeof(*f));
	const char *s = source, *open, *close, *comma;
	double offset;

	if (f == NULL)
		return NULL;
	f->refs = 1;
	f->source = strdup(source);
	while (f->source != NULL && *s != '\0' && f->count < 1000) {
		open = s + strcspn(s, "{");
		if (*open == '\0')
			break;
		close = find_outside(open + 1, "}");
		while (s < open) {
			comma = s + strcspn(s, ",{");
			offset = read_place(s, comma - s);
			if (offset >= 0 && add_frame(f, offset, open + 1,
					close - open - 1) == false) {
				frames_unref(f);
				return NULL;
			}
			s = comma + (comma < open);
		}
		s = *close == '\0' ? close : close + 1;
	}
	if (f->source == NULL) {
		frames_unref(f);
		return NULL;
	}
	return f;
}

/** Receive a block of a rule. */
static css_error add_rule_block(void *pw, const char *places,
		const char *declarations)
{
	struct text *t = pw;

	return add_text(t, places) && add_text(t, "{") && add_text(t,
			declarations != NULL ? declarations : "") &&
			add_text(t, "}") ? CSS_OK : CSS_NOMEM;
}

/** Get the keyframes for a name, or NULL if there are none. */
static struct frames *find_frames(html_content *c, const char *name)
{
	struct html_animations *an = c->animations;
	struct text source = { NULL, 0, 0 };
	size_t length = strlen(name);
	struct frames *frames;
	struct named *n;
	css_error error;

	for (n = an->named; n != NULL; n = n->next)
		if (strcmp(n->name, name) == 0)
			break;
	if (n != NULL && n->made == c->styles_changed && n->made != 0 &&
			n->selection == c->selections)
		return n->frames;
	if (n == NULL) {
		n = calloc(1, sizeof(*n));
		if (n == NULL || (n->name = strdup(name)) == NULL) {
			free(n);
			return NULL;
		}
		n->next = an->named;
		an->named = n;
	}
	n->made = c->styles_changed;
	n->selection = c->selections;
	if (length > 1 && (*name == '"' || *name == '\'')) {
		name++;
		length -= 2;
	}
	error = add_text(&source, "") ? css_select_keyframes(c->select_ctx,
			&c->media, &c->unit_len_ctx, name, length,
			add_rule_block, &source) : CSS_NOMEM;
	if (error == CSS_OK && n->frames != NULL && strcmp(source.data,
			n->frames->source) == 0) {
		free(source.data);
		return n->frames;
	}
	frames = error == CSS_OK ? make_frames(source.data) : NULL;
	frames_unref(n->frames);
	n->frames = frames;
	free(source.data);
	return frames;
}

/* Timing */

/** The state of an animation at a moment */
struct moment {
	enum phase phase;
	bool applies; /**< whether it changes values */
	double local; /**< time of the animation */
	double active_time; /**< time in the active phase */
	double progress; /**< progress after the timing function */
	double iteration; /**< number of the iteration, from 0 */
	double first; /**< time at which the active phase begins */
	double last; /**< time at which the active phase ends */
	double end; /**< time at which the animation ends */
};

/** Get the time of an animation. */
static double local_time(const struct animation *a, double now)
{
	const double *n = a->numbers;

	if (isnan(n[HTML_ANIMATION_HOLD]) == false)
		return n[HTML_ANIMATION_HOLD];
	return (now - n[HTML_ANIMATION_START]) * n[HTML_ANIMATION_RATE];
}

/** Find where an animation is, as web-animations-1 says. */
static struct moment get_moment(const struct animation *a, double now)
{
	const double *n = a->numbers;
	double delay = n[HTML_ANIMATION_DELAY], overall, simple;
	double duration = n[HTML_ANIMATION_DURATION];
	double iterations = n[HTML_ANIMATION_ITERATIONS];
	double active = duration == 0 || iterations == 0 ? 0 :
			duration * iterations;
	int fill = n[HTML_ANIMATION_FILL];
	int direction = n[HTML_ANIMATION_DIRECTION];
	struct moment m = { PHASE_IDLE, false, local_time(a, now), 0, 0, 0, 0,
			0, 0 };
	bool backwards = n[HTML_ANIMATION_RATE] < 0, reverse;

	m.end = fmax(0, delay + active + n[HTML_ANIMATION_END_DELAY]);
	m.first = fmax(fmin(delay, m.end), 0);
	m.last = fmax(fmin(delay + active, m.end), 0);
	if (isnan(m.local))
		return m;
	if (m.local < m.first || (backwards && m.local == m.first)) {
		m.phase = PHASE_BEFORE;
		m.active_time = fmax(m.local - delay, 0);
		m.applies = (fill & 2) != 0;
	} else if (m.local > m.last || (backwards == false &&
			m.local == m.last)) {
		m.phase = PHASE_AFTER;
		m.active_time = fmax(fmin(m.local - delay, active), 0);
		m.applies = (fill & 1) != 0;
	} else {
		m.phase = PHASE_ACTIVE;
		m.active_time = m.local - delay;
		m.applies = true;
	}
	if (duration == 0)
		overall = m.phase == PHASE_BEFORE ? 0 : iterations;
	else
		overall = m.active_time / duration;
	overall += n[HTML_ANIMATION_ITERATION_START];
	simple = isinf(overall) ? fmod(n[HTML_ANIMATION_ITERATION_START], 1) :
			fmod(overall, 1);
	if (simple == 0 && m.phase != PHASE_BEFORE && m.active_time == active &&
			iterations != 0)
		simple = 1;
	m.iteration = isinf(overall) ? INFINITY : simple == 1 ?
			floor(overall) - 1 : floor(overall);
	reverse = (direction & 1) != 0;
	if ((direction & 2) != 0 && isinf(m.iteration) == false &&
			fmod(m.iteration, 2) >= 1)
		reverse = reverse == false;
	m.progress = reverse ? 1 - simple : simple;
	if (a->kind != HTML_ANIMATION_CSS || a->own_easing)
		m.progress = ease(&a->easing, m.progress, reverse ?
				m.phase == PHASE_AFTER :
				m.phase == PHASE_BEFORE);
	return m;
}

/** Whether the time of an animation moves. */
static bool is_running(const struct animation *a)
{
	const double *n = a->numbers;

	return isnan(n[HTML_ANIMATION_HOLD]) &&
			isnan(n[HTML_ANIMATION_START]) == false &&
			n[HTML_ANIMATION_RATE] != 0;
}

/* Lists */

/** Free the tracks of an animation. */
static void free_tracks(struct animation *a)
{
	int i, k;

	for (i = 0; i < a->track_count; i++) {
		for (k = 0; k < a->tracks[i].count; k++)
			free(a->tracks[i].points[k].text);
		free(a->tracks[i].points);
		free(a->tracks[i].name);
	}
	free(a->tracks);
	free(a->made_custom);
	a->tracks = NULL;
	a->track_count = 0;
	a->made_custom = NULL;
}

/** Free an animation. */
static void free_animation(struct animation *a)
{
	free_tracks(a);
	frames_unref(a->frames);
	free_easing(&a->easing);
	free(a->easing_text);
	free(a->reverse_from);
	free(a->name);
	free(a);
}

/** Free a list of changed properties. */
static void free_overlay(struct overlay *o)
{
	int i;

	for (i = 0; i < o->count; i++) {
		free(o->list[i].name);
		free(o->list[i].value);
	}
	free(o->list);
	o->list = NULL;
	o->count = 0;
}

/** Note something that scripts are told later. */
static void add_event(html_content *c, const struct element *e,
		const struct animation *a, const char *type, double time)
{
	struct html_animations *an = c->animations;
	struct html_animation_event *ev;

	if (c->jsthread == NULL)
		return;
	if (an->event_count == an->event_size) {
		ev = realloc(an->events, (an->event_size * 2 + 16) *
				sizeof(*ev));
		if (ev == NULL)
			return;
		an->events = ev;
		an->event_size = an->event_size * 2 + 16;
	}
	ev = &an->events[an->event_count];
	ev->type = type;
	ev->node = (dom_node *)dom_node_ref(e->node);
	ev->pseudo = a->pseudo;
	ev->name = strdup(a->name != NULL ? a->name : "");
	ev->time = isfinite(time) ? time : 0;
	ev->id = a->id;
	ev->told = a->told;
	an->event_count++;
}

/** Note the DOM events between the last look at an animation and now. */
static void note_phase(html_content *c, const struct element *e,
		struct animation *a, const struct moment *m)
{
	bool transition = a->kind == HTML_ANIMATION_TRANSITION;
	enum phase old = a->phase;
	double duration = a->numbers[HTML_ANIMATION_DURATION] / 1000;
	double active = (m->last - m->first) / 1000, early, whole;

	whole = a->numbers[HTML_ANIMATION_DURATION] == 0 ? 0 : duration *
			a->numbers[HTML_ANIMATION_ITERATIONS];
	early = fmax(fmin(-a->numbers[HTML_ANIMATION_DELAY] / 1000, whole), 0);
	a->phase = m->phase;
	if (a->kind == HTML_ANIMATION_SCRIPT || c->jsthread == NULL) {
		a->iteration = m->iteration;
		return;
	}
	if (transition && old == PHASE_IDLE && m->phase != PHASE_IDLE)
		add_event(c, e, a, "transitionrun", early);
	if (m->phase == PHASE_ACTIVE || m->phase == PHASE_AFTER) {
		if (old == PHASE_IDLE || old == PHASE_BEFORE)
			add_event(c, e, a, transition ? "transitionstart" :
					"animationstart", early);
		else if (old == PHASE_ACTIVE && m->phase == PHASE_ACTIVE &&
				a->iteration != m->iteration &&
				transition == false)
			add_event(c, e, a, "animationiteration",
					m->iteration * duration);
		else if (old == PHASE_AFTER && m->phase == PHASE_ACTIVE)
			add_event(c, e, a, transition ? "transitionstart" :
					"animationstart", active);
		if (m->phase == PHASE_AFTER && old != PHASE_AFTER)
			add_event(c, e, a, transition ? "transitionend" :
					"animationend", whole);
	} else if (m->phase == PHASE_BEFORE && (old == PHASE_ACTIVE ||
			old == PHASE_AFTER)) {
		if (old == PHASE_AFTER)
			add_event(c, e, a, transition ? "transitionstart" :
					"animationstart", active);
		add_event(c, e, a, transition ? "transitionend" :
				"animationend", 0);
	}
	a->iteration = m->iteration;
}

/** Take an animation out of its list and free it. */
static void drop_animation(html_content *c, struct element *e,
		struct animation *a, bool cancelled)
{
	struct html_animations *an = c->animations;
	struct animation **link = &e->list;
	struct moment m = get_moment(a, an->now);

	while (*link != a)
		link = &(*link)->next;
	*link = a->next;
	if (cancelled && a->kind != HTML_ANIMATION_SCRIPT &&
			(a->phase == PHASE_ACTIVE || (a->phase == PHASE_BEFORE
			&& a->kind == HTML_ANIMATION_TRANSITION)))
		add_event(c, e, a, a->kind == HTML_ANIMATION_CSS ?
				"animationcancel" : "transitioncancel",
				m.active_time / 1000);
	if (a->told)
		add_event(c, e, a, cancelled ? "gone" : "removed",
				m.local);
	free_animation(a);
	e->stale = an->stale = true;
}

/** Find an element that has animations. */
static struct element *find_element(html_content *c, const dom_node *n)
{
	struct element *e;

	if (c->animations == NULL)
		return NULL;
	for (e = c->animations->bins[((uintptr_t)n >> 5) % BINS]; e != NULL;
			e = e->next)
		if (e->node == n)
			return e;
	return NULL;
}

/** Forget an element. */
static void drop_element(html_content *c, struct element *e)
{
	struct element **link = &c->animations->bins[((uintptr_t)e->node >> 5) %
			BINS];
	int i;

	while (e->list != NULL)
		drop_animation(c, e, e->list, true);
	while (*link != e)
		link = &(*link)->next;
	*link = e->next;
	for (i = 0; i < 3; i++)
		free_overlay(&e->applied[i]);
	if (e->base != NULL)
		css_select_results_destroy(e->base);
	dom_node_unref(e->node);
	free(e);
}

/** Get the data for the animations of a page and make it if needed. */
static struct html_animations *need_animations(html_content *c)
{
	if (c->animations == NULL) {
		c->animations = calloc(1, sizeof(*c->animations));
		if (c->animations != NULL)
			html_animation_now(c);
	}
	return c->animations;
}

/** Find an element and note it if needed. */
static struct element *need_element(html_content *c, dom_node *n)
{
	struct element *e = find_element(c, n), **bin;

	if (e != NULL || need_animations(c) == NULL)
		return e;
	e = calloc(1, sizeof(*e));
	if (e == NULL)
		return NULL;
	e->node = (dom_node *)dom_node_ref(n);
	bin = &c->animations->bins[((uintptr_t)n >> 5) % BINS];
	e->next = *bin;
	*bin = e;
	return e;
}

/** Put an animation at its place in the list of its element. */
static void place_animation(struct element *e, struct animation *a)
{
	struct animation **link = &e->list;

	while (*link != NULL && ((*link)->kind < a->kind ||
			((*link)->kind == a->kind && (*link)->order <=
			a->order)))
		link = &(*link)->next;
	a->next = *link;
	*link = a;
}

/** Make an animation. */
static struct animation *new_animation(html_content *c, struct element *e,
		enum html_animation_kind kind, int pseudo, const char *name,
		int order)
{
	struct html_animations *an = c->animations;
	struct animation *a;
	int i, count = 0;

	for (a = e->list; a != NULL; a = a->next)
		count++;
	if (count >= MAX_ANIMATIONS)
		return NULL;
	a = calloc(1, sizeof(*a));
	if (a == NULL)
		return NULL;
	a->name = strdup(name);
	if (a->name == NULL) {
		free(a);
		return NULL;
	}
	an->last_id = an->last_id == INT32_MAX ? 1 : an->last_id + 1;
	a->id = an->last_id;
	a->kind = kind;
	a->pseudo = pseudo;
	a->order = order;
	for (i = 0; i < HTML_ANIMATION_NUMBERS; i++)
		a->numbers[i] = 0;
	a->numbers[HTML_ANIMATION_RATE] = 1;
	a->numbers[HTML_ANIMATION_ITERATIONS] = 1;
	a->numbers[HTML_ANIMATION_HOLD] = NAN;
	a->numbers[HTML_ANIMATION_START] = an->now;
	place_animation(e, a);
	guit->misc->schedule(c->had_initial_layout ? 0 : 50, tick, c);
	return a;
}

/** Set the timing function of an animation. */
static void set_easing(struct animation *a, const char *text)
{
	char *copy;

	if (a->easing_text != NULL && strcmp(a->easing_text, text) == 0)
		return;
	copy = strdup(text);
	if (copy == NULL)
		return;
	free(a->easing_text);
	a->easing_text = copy;
	free_easing(&a->easing);
	a->easing = read_easing(text);
	free_tracks(a);
}

/* Styles */

/** Make a style sheet of declarations. */
static css_stylesheet *make_sheet(html_content *c, const char *text,
		size_t length)
{
	return nscss_create_inline_style((const uint8_t *)text, length,
			c->encoding, nsurl_access(c->base_url),
			c->quirks != DOM_DOCUMENT_QUIRKS_MODE_NONE);
}

/** Select the styles of an element with more declarations for itself and for
 * its pseudo elements. */
static css_select_results *select_styles(const struct place *p,
		const char *const more[3])
{
	html_content *c = p->c;
	css_stylesheet *sheet, *sheets[3] = { NULL, NULL, NULL };
	css_select_results *styles;
	nscss_select_ctx ctx;
	int i;

	sheet = make_sheet(c, p->attr != NULL ? p->attr : "", p->length);
	if (sheet == NULL)
		return NULL;
	for (i = 0; i < 3; i++)
		if (more[i] != NULL && *more[i] != '\0')
			sheets[i] = make_sheet(c, more[i], strlen(more[i]));
	css_stylesheet_add_inline(sheet, sheets);
	ctx.ctx = c->select_ctx;
	ctx.quirks = c->quirks == DOM_DOCUMENT_QUIRKS_MODE_FULL;
	ctx.base_url = c->base_url;
	ctx.universal = c->universal;
	ctx.root_style = p->root;
	ctx.parent_style = p->parent;
	styles = nscss_get_style(&ctx, p->node, &c->media, &c->unit_len_ctx,
			sheet);
	css_stylesheet_destroy(sheet);
	return styles;
}

/** Add the name of a property to a block. */
static void add_name(void *pw, const char *name)
{
	struct frame *f = pw;
	char **names;
	int i;

	if (strncmp(name, "animation-", 10) == 0 || strncmp(name,
			"transition-", 11) == 0)
		return;
	for (i = 0; i < f->name_count; i++)
		if (strcmp(f->names[i], name) == 0)
			return;
	names = realloc(f->names, (f->name_count + 1) * sizeof(*names));
	if (names == NULL)
		return;
	f->names = names;
	names[f->name_count] = strdup(name);
	if (names[f->name_count] != NULL)
		f->name_count++;
}

/** Find the properties that each block sets. */
static void read_names(html_content *c, struct frames *frames)
{
	css_stylesheet *sheet;
	struct frame *f;
	int i, k;

	for (i = 0; i < frames->count; i++) {
		f = &frames->list[i];
		if (f->names != NULL || f->text[0] == '\0')
			continue;
		sheet = make_sheet(c, f->text, strlen(f->text));
		if (sheet == NULL)
			continue;
		css_select_declared(c->select_ctx, sheet, add_name, f);
		css_stylesheet_destroy(sheet);
		for (k = 0; k < f->name_count; k++)
			if (strncmp(f->names[k], "--", 2) == 0)
				frames->custom = true;
	}
}

/** Replace a unit in a text. Returns a text to free. */
static char *change_unit(const char *s, const char *from, const char *to)
{
	struct text t = { NULL, 0, 0 };
	size_t length = strlen(from);
	bool ok = true;

	for (; ok && *s != '\0'; s++) {
		if (t.length > 0 && isdigit((unsigned char) s[-1]) &&
				strncmp(s, from, length) == 0) {
			ok = add_text(&t, to);
			s += length - 1;
		} else {
			ok = add_part(&t, s, 1);
		}
	}
	if (ok == false) {
		free(t.data);
		t.data = NULL;
	}
	return t.data;
}

/** Mix two values with a unit that css_interpolate() does not know. It gets
 * them as angles. Returns a text to free, or NULL. */
static char *mix_unit(const char *a, const char *b, const char *unit, double p,
		enum css_mix mix)
{
	char *x = change_unit(a, unit, "deg"), *y = change_unit(b, unit, "deg");
	char *mixed = x == NULL || y == NULL ? NULL : css_interpolate("--", x,
			y, p, mix, NULL);
	char *out = mixed == NULL ? NULL : change_unit(mixed, "deg", unit);

	free(x);
	free(y);
	free(mixed);
	return out;
}

/** Mix two lists of transform functions. Returns a text to free, or NULL. */
static char *mix_functions(const char *type, const char *a, const char *b,
		double p, enum css_mix mix, const double size[2])
{
	struct text t = { NULL, 0, 0 };
	char *out;

	if (strchr(type, '|') != NULL || strcmp(a, "none") == 0 ||
			strcmp(b, "none") == 0)
		return NULL;
	if (mix == CSS_MIX_ADD && strstr(type, "list") != NULL) {
		if (add_text(&t, a) && add_text(&t, " ") && add_text(&t, b))
			return t.data;
		free(t.data);
		return NULL;
	}
	out = css_interpolate("--", a, b, p, mix, size);
	return out != NULL ? out : css_interpolate("transform", a, b, p, mix,
			size);
}

/**
 * Mix two values of a property. A custom property has the kind of value that
 * its type tells. Returns a text to free, or NULL if there is no way between
 * the values.
 */
static char *mix_values(html_content *c, const char *name, const char *a,
		const char *b, double p, enum css_mix mix, const double size[2])
{
	lwc_string *typed, *syntax = NULL;
	const char *type;
	uint32_t i;

	if (strncmp(name, "--", 2) != 0)
		return css_interpolate(name, a, b, p, mix, size);
	for (i = 0; css_select_ctx_typed_property(c->select_ctx, i, &typed,
			&syntax); i++) {
		if (strcmp(lwc_string_data(typed), name) == 0)
			break;
		syntax = NULL;
	}
	if (syntax == NULL)
		return NULL;
	type = lwc_string_data(syntax);
	if (strstr(type, "transform") != NULL)
		return mix_functions(type, a, b, p, mix, size);
	if (strstr(type, "<time") != NULL)
		return mix_unit(a, b, "s", p, mix);
	if (strstr(type, "<resolution") != NULL)
		return mix_unit(a, b, "dppx", p, mix);
	if (strstr(type, "integer") != NULL)
		return css_interpolate("z-index", a, b, p, mix, size);
	if (strstr(type, "<length") != NULL || strstr(type, "<number") !=
			NULL || strstr(type, "<percentage") != NULL ||
			strstr(type, "<color") != NULL ||
			strstr(type, "<angle") != NULL)
		return css_interpolate("--", a, b, p, mix, size);
	return NULL;
}

/** Add the value of a property at one place to the tracks. */
static void add_point(struct animation *a, const struct frame *f,
		const char *name, const char *text)
{
	struct track *t;
	struct point *p;
	int i;

	for (i = 0; i < a->track_count; i++)
		if (strcmp(a->tracks[i].name, name) == 0)
			break;
	if (i == a->track_count) {
		t = realloc(a->tracks, (i + 1) * sizeof(*t));
		if (t == NULL)
			return;
		a->tracks = t;
		memset(&t[i], 0, sizeof(*t));
		t[i].name = strdup(name);
		if (t[i].name == NULL)
			return;
		a->track_count++;
	}
	t = &a->tracks[i];
	if (t->count > 0 && a->kind == HTML_ANIMATION_CSS &&
			t->points[t->count - 1].offset == f->offset) {
		p = &t->points[t->count - 1];
		free(p->text);
	} else {
		p = realloc(t->points, (t->count + 1) * sizeof(*p));
		if (p == NULL)
			return;
		t->points = p;
		p += t->count++;
	}
	p->offset = f->offset;
	p->text = text != NULL ? strdup(text) : NULL;
	p->mix = f->mix;
	p->easing = f->has_easing ? &f->easing : a->kind == HTML_ANIMATION_CSS ?
			&a->easing : NULL;
}

/** Add the values of a block to the tracks.
 *
 * \param custom    declarations of animated custom properties, or NULL to add
 *                  only the values of custom properties
 */
static void add_block(const struct place *p, struct animation *a,
		const struct frame *f, const char *custom)
{
	const char *more[3] = { NULL, NULL, NULL };
	css_select_results *styles;
	struct css_snapshot *s;
	struct text t = { NULL, 0, 0 };
	bool is_custom;
	int i;

	if (f->name_count == 0 || (custom != NULL && add_text(&t, custom) ==
			false) || add_text(&t, f->text) == false) {
		free(t.data);
		return;
	}
	more[a->pseudo] = t.data;
	styles = select_styles(p, more);
	free(t.data);
	if (styles == NULL)
		return;
	if (styles->styles[pseudos[a->pseudo]] != NULL) {
		s = css_snapshot_make(styles->styles[pseudos[a->pseudo]],
				&p->c->unit_len_ctx);
		for (i = 0; s != NULL && i < f->name_count; i++) {
			is_custom = strncmp(f->names[i], "--", 2) == 0;
			if (is_custom == (custom == NULL))
				add_point(a, f, f->names[i],
						css_snapshot_get(s,
						f->names[i]));
		}
		css_snapshot_free(s);
	}
	css_select_results_destroy(styles);
}

/** Make the tracks of an animation if those it has are not right. */
static void make_tracks(const struct place *p, struct element *e,
		struct animation *a, const char *custom)
{
	const css_computed_style *style = e->base->styles[pseudos[a->pseudo]];
	uint32_t serial = 0;
	dom_node *parent = dom_script_shown_parent(e->node);
	int i;

	if (a->frames == NULL)
		return;
	if (parent != NULL)
		html_shown_style(p->c, parent, &serial);
	if (a->made_custom != NULL && a->made_for == style &&
			a->made_serial == serial && strcmp(a->made_custom,
			custom) == 0)
		return;
	free_tracks(a);
	read_names(p->c, a->frames);
	for (i = 0; i < a->frames->count; i++) {
		if (a->frames->custom)
			add_block(p, a, &a->frames->list[i], NULL);
		add_block(p, a, &a->frames->list[i], custom);
	}
	a->made_for = style;
	a->made_serial = serial;
	a->made_custom = strdup(custom);
}

/** The state while the values of a pseudo element are computed */
struct work {
	html_content *c;
	struct overlay *out;
	const css_computed_style *style; /**< style without animations */
	const css_unit_ctx *ctx;
	struct css_snapshot *base; /**< its values, or NULL */
	double size[2]; /**< size of the border box */
};

/** Find a changed property. */
static struct entry *find_entry(const struct overlay *o, const char *name)
{
	int i;

	for (i = 0; i < o->count; i++)
		if (strcmp(o->list[i].name, name) == 0)
			return &o->list[i];
	return NULL;
}

/** Get the value below an animation. */
static const char *get_below(struct work *w, const char *name)
{
	struct entry *entry = find_entry(w->out, name);

	if (entry != NULL)
		return entry->value;
	if (w->base == NULL && w->style != NULL)
		w->base = css_snapshot_make(w->style, w->ctx);
	return w->base != NULL ? css_snapshot_get(w->base, name) : NULL;
}

/** Get the value of a point. Returns a text to free. */
static char *point_value(struct work *w, const char *name,
		const struct point *p)
{
	const char *below = p == NULL || p->text == NULL || p->mix !=
			CSS_MIX_BETWEEN ? get_below(w, name) : NULL;
	char *value = NULL;

	if (p == NULL || p->text == NULL)
		return below != NULL ? strdup(below) : NULL;
	if (p->mix != CSS_MIX_BETWEEN && below != NULL)
		value = mix_values(w->c, name, below, p->text, 0, p->mix,
				w->size);
	return value != NULL ? value : strdup(p->text);
}

/** Get a value between two that have no values between them. */
static const char *choose_value(const char *name, const char *a, const char *b,
		double p)
{
	if (strcmp(name, "display") == 0) {
		if (strcmp(a, "none") == 0 && p > 0)
			return b;
		if (strcmp(b, "none") == 0 && p < 1)
			return a;
	}
	return p < 0.5 ? a : b;
}

/** Get the value of a track. Returns a text to free, or NULL. */
static char *track_value(struct work *w, const struct track *t, double at,
		bool before)
{
	const struct point *from = NULL, *to = NULL;
	double low = 0, high = 1, p;
	char *a, *b, *value;
	int i;

	for (i = 0; i < t->count; i++) {
		if (t->points[i].offset <= at && (t->points[i].offset < 1 ||
				at >= 1))
			from = &t->points[i];
		else if (to == NULL)
			to = &t->points[i];
	}
	if (at < 0) {
		if (t->count > 1 && t->points[0].offset == 0 &&
				t->points[1].offset == 0)
			return point_value(w, t->name, &t->points[0]);
		from = t->points[0].offset == 0 ? &t->points[0] : NULL;
		to = &t->points[0];
		for (i = 0; i < t->count && from != NULL; i++) {
			to = i + 1 < t->count ? &t->points[i + 1] : NULL;
			break;
		}
	} else if (at >= 1 && to == NULL && t->points[t->count - 1].offset ==
			1) {
		to = &t->points[t->count - 1];
		if (t->count > 1 && to[-1].offset == 1)
			return point_value(w, t->name, to);
		from = t->count > 1 ? to - 1 : NULL;
	}
	if (from == NULL && to != NULL && to->offset == 0)
		return point_value(w, t->name, to);
	low = from != NULL ? from->offset : 0;
	high = to != NULL ? to->offset : 1;
	p = high > low ? (at - low) / (high - low) : 1;
	if (from != NULL && from->easing != NULL)
		p = ease(from->easing, p, before);
	else if (from == NULL && t->points[0].easing != NULL)
		p = ease(t->points[0].easing, p, before);
	a = point_value(w, t->name, from);
	b = point_value(w, t->name, to);
	if (a == NULL || b == NULL) {
		value = p < 0.5 ? a : b;
		free(p < 0.5 ? b : a);
		return value;
	}
	value = mix_values(w->c, t->name, a, b, p, CSS_MIX_BETWEEN, w->size);
	if (value == NULL)
		value = strdup(choose_value(t->name, a, b, p));
	free(a);
	free(b);
	return value;
}

/** Add the end of an animation to a value once for each iteration that is
 * over. Takes the value and returns a text to free. */
static char *grow_value(struct work *w, const struct track *t, char *value,
		double iteration)
{
	char *last = point_value(w, t->name, &t->points[t->count - 1]);
	char *more;
	int i;

	for (i = 0; i < iteration && i < MAX_GROWTH && value != NULL &&
			last != NULL; i++) {
		more = mix_values(w->c, t->name, last, value, 0,
				CSS_MIX_ACCUMULATE, w->size);
		if (more == NULL)
			break;
		free(value);
		value = more;
	}
	free(last);
	return value;
}

/** Set a changed property. The value is given to this function. */
static void set_entry(struct overlay *o, const char *name, char *value,
		bool important)
{
	struct entry *entry = find_entry(o, name);

	if (value == NULL)
		return;
	if (entry == NULL) {
		entry = realloc(o->list, (o->count + 1) * sizeof(*entry));
		if (entry == NULL) {
			free(value);
			return;
		}
		o->list = entry;
		entry += o->count;
		entry->name = strdup(name);
		if (entry->name == NULL) {
			free(value);
			return;
		}
		o->count++;
	} else {
		free(entry->value);
	}
	entry->value = value;
	entry->important = important;
}

/** Write changed properties as declarations. */
static char *write_overlay(const struct overlay *o, bool custom, bool other)
{
	struct text t = { NULL, 0, 0 };
	bool ok = add_text(&t, ""), is_custom;
	int i;

	for (i = 0; ok && i < o->count; i++) {
		is_custom = strncmp(o->list[i].name, "--", 2) == 0;
		if (is_custom ? custom == false : other == false)
			continue;
		ok = add_text(&t, o->list[i].name) && add_text(&t, ":") &&
				add_text(&t, o->list[i].value) && add_text(&t,
				o->list[i].important ? " !important;" : ";");
	}
	if (ok)
		return t.data;
	free(t.data);
	return NULL;
}

/** Get the size of the border box of an element. */
static void get_size(dom_node *node, double size[2])
{
	struct box *box = box_for_node(node);

	size[0] = size[1] = 0;
	if (box == NULL || box->width < 0 || box->height < 0)
		return;
	size[0] = box->border[LEFT].width + box->padding[LEFT] + box->width +
			box->padding[RIGHT] + box->border[RIGHT].width;
	size[1] = box->border[TOP].width + box->padding[TOP] + box->height +
			box->padding[BOTTOM] + box->border[BOTTOM].width;
}

/**
 * Compute what the animations of an element or a pseudo element change.
 *
 * \param c    the page
 * \param e    the element, whose style without animations is known
 * \param j    number of the pseudo element, 0 for the element
 * \param p    what is needed to make tracks, or NULL to use those that exist
 * \param out  updated to the changes
 * \return false if tracks are missing
 */
static bool compute(html_content *c, struct element *e, int j,
		const struct place *p, struct overlay *out)
{
	struct work w = { c, out, e->base->styles[pseudos[j]], &c->unit_len_ctx,
			NULL, { 0, 0 } };
	struct animation *a;
	struct moment m;
	char *custom = NULL;
	bool ready = true, has_custom = false, is_custom;
	int pass, i;

	out->list = NULL;
	out->count = 0;
	if (w.style == NULL)
		return true;
	if (j == 0)
		get_size(e->node, w.size);
	for (a = e->list; a != NULL; a = a->next)
		has_custom |= a->pseudo == j && a->frames != NULL &&
				a->frames->custom;
	for (pass = has_custom ? 0 : 1; pass < 2; pass++) {
		if (pass == 1)
			custom = write_overlay(out, true, false);
		for (a = e->list; a != NULL; a = a->next) {
			if (a->pseudo != j)
				continue;
			m = get_moment(a, c->animations->now);
			if (m.applies == false)
				continue;
			if (p != NULL)
				make_tracks(p, e, a, pass == 1 && custom !=
						NULL ? custom : a->made_custom
						!= NULL ? a->made_custom : "");
			ready &= a->frames == NULL || a->made_custom != NULL;
			for (i = 0; i < a->track_count; i++) {
				struct track *t = &a->tracks[i];
				char *value;

				is_custom = strncmp(t->name, "--", 2) == 0;
				if (is_custom != (pass == 0) && has_custom)
					continue;
				value = track_value(&w, t, m.progress,
						m.phase == PHASE_BEFORE);
				if (a->numbers[HTML_ANIMATION_GROWS] != 0)
					value = grow_value(&w, t, value,
							m.iteration);
				set_entry(out, t->name, value, a->kind ==
						HTML_ANIMATION_TRANSITION);
			}
		}
	}
	free(custom);
	css_snapshot_free(w.base);
	return ready;
}

/** Free remembered styles. */
static void drop_changed(struct changed_styles *m)
{
	if (m->styles == NULL)
		return;
	css_select_results_destroy(m->styles);
	css_select_results_destroy(m->base);
	if (m->parent != NULL)
		css_computed_style_destroy(m->parent);
	if (m->root != NULL)
		css_computed_style_destroy(m->root);
	free(m->text);
	memset(m, 0, sizeof(*m));
}

/** Get the place for the styles that some changes give. */
static struct changed_styles *find_changed(const struct place *p,
		const struct element *e, const char *text)
{
	uintptr_t hash = (uintptr_t) e->base->styles[0] >> 4 ^
			(uintptr_t) p->parent >> 6;

	for (; *text != '\0'; text++)
		hash = hash * 31 + (unsigned char) *text;
	return &p->c->animations->changed[hash % CHANGED];
}

/** Whether changes win from all rules, as only transitions do. */
static bool is_above_rules(const struct overlay *o)
{
	int i;

	for (i = 0; i < o->count; i++)
		if (o->list[i].important == false)
			return false;
	return true;
}

/** Whether remembered styles are for the same element style and changes. */
static bool is_changed_alike(const struct changed_styles *m,
		const struct place *p, const struct element *e,
		const char *text)
{
	return m->styles != NULL && m->selection == p->c->selections &&
			m->styles_changed == p->c->styles_changed &&
			m->parent == p->parent && m->root == p->root &&
			memcmp(m->base->styles, e->base->styles,
			sizeof(m->base->styles)) == 0 &&
			strcmp(m->text, text) == 0;
}

/**
 * Select the styles of an element with the changes.
 *
 * Transitions win from all rules, so their result is the same for elements that
 * had the same styles before. It is remembered if only the element itself
 * changes, and not its pseudo elements.
 */
static css_select_results *apply(const struct place *p, struct element *e)
{
	char *text[3];
	const char *more[3];
	css_select_results *styles;
	struct changed_styles *m = NULL;
	int i;

	for (i = 0; i < 3; i++) {
		text[i] = e->applied[i].count > 0 ?
				write_overlay(&e->applied[i], true, true) :
				NULL;
		more[i] = text[i];
	}
	if (text[0] != NULL && text[1] == NULL && text[2] == NULL &&
			p->length == 0 && is_above_rules(&e->applied[0]))
		m = find_changed(p, e, text[0]);
	if (m != NULL && is_changed_alike(m, p, e, text[0])) {
		free(text[0]);
		return css_select_results_copy(m->styles);
	}
	styles = select_styles(p, more);
	if (m != NULL && styles != NULL) {
		drop_changed(m);
		m->styles = css_select_results_copy(styles);
		m->base = css_select_results_copy(e->base);
		if (m->styles == NULL || m->base == NULL) {
			css_select_results_destroy(m->styles);
			css_select_results_destroy(m->base);
			m->styles = NULL;
			m = NULL;
		}
	}
	if (m != NULL && styles != NULL) {
		m->parent = css_computed_style_ref(p->parent);
		m->root = css_computed_style_ref(p->root);
		m->selection = p->c->selections;
		m->styles_changed = p->c->styles_changed;
		m->text = text[0];
		text[0] = NULL;
	}
	for (i = 0; i < 3; i++)
		free(text[i]);
	return styles;
}

/* Transitions */

/** The transitions of an element or a pseudo element while they are updated */
struct change {
	const struct place *p;
	struct element *e; /**< NULL if it has no animations yet */
	int pseudo;
	const css_computed_style *style; /**< new style */
	const char *properties; /**< value of transition-property */
	int count; /**< number of properties */
	double size[2];
};

/** Data to compare the longhands of a property with a name */
struct wanted {
	const char *name;
	bool found;
};

/** Compare a longhand. */
static void compare_name(void *pw, const char *name)
{
	struct wanted *w = pw;

	w->found |= strcmp(w->name, name) == 0;
}

/** Number of places for answers about names */
#define PAIRS 256

/** Whether an item of transition-property has a longhand in it */
struct pair {
	char item[40];
	char name[40];
	bool found;
};

static struct pair pairs[PAIRS];

/** Whether an item of transition-property has a longhand in it. */
static bool has_longhand(html_content *c, const char *item, const char *name)
{
	struct wanted w = { name, false };
	css_stylesheet *sheet;
	char text[128];
	size_t length = strcspn(item, "-");
	struct pair *pair;
	const char *at;
	uint32_t hash = 0;

	if (strcmp(item, name) == 0)
		return true;
	if (strcmp(item, "all") == 0)
		return true;
	if (strncmp(name, "--", 2) == 0 || *item == '-' || (strncmp(item, name,
			length) != 0 && strncmp(item, "inset", 5) != 0 &&
			strncmp(item, "gap", 3) != 0) || strlen(item) >
			sizeof(text) - 10)
		return false;
	for (at = item; *at != '\0'; at++)
		hash = hash * 31 + (unsigned char) *at;
	for (at = name; *at != '\0'; at++)
		hash = hash * 31 + (unsigned char) *at;
	pair = &pairs[hash % PAIRS];
	if (strcmp(pair->item, item) == 0 && strcmp(pair->name, name) == 0)
		return pair->found;
	snprintf(text, sizeof(text), "%s:inherit", item);
	sheet = make_sheet(c, text, strlen(text));
	if (sheet == NULL)
		return false;
	css_select_declared(c->select_ctx, sheet, compare_name, &w);
	css_stylesheet_destroy(sheet);
	if (strlen(item) < sizeof(pair->item) &&
			strlen(name) < sizeof(pair->name)) {
		strcpy(pair->item, item);
		strcpy(pair->name, name);
		pair->found = w.found;
	}
	return w.found;
}

/** Find the last item of transition-property for a longhand, or -1. */
static int find_property(const struct change *g, const char *name)
{
	char item[128];
	int i;

	for (i = g->count - 1; i >= 0; i--) {
		get_item(g->properties, i, item, sizeof(item));
		if (has_longhand(g->p->c, item, name))
			return i;
	}
	return -1;
}

/** Whether an element or, for inherited properties, one above it animates a
 * property. */
static bool is_animated(const struct change *g, const char *name)
{
	dom_node *node = g->p->node;
	struct element *e;
	struct animation *a;
	int i, j = g->pseudo;

	if (g->p->c->animations == NULL)
		return false;
	for (; node != NULL; node = dom_script_shown_parent(node), j = 0) {
		e = find_element(g->p->c, node);
		for (a = e != NULL ? e->list : NULL; a != NULL; a = a->next) {
			if (a->pseudo != j || (node == g->p->node && j ==
					g->pseudo && a->kind !=
					HTML_ANIMATION_CSS))
				continue;
			for (i = 0; i < a->track_count; i++)
				if (strcmp(a->tracks[i].name, name) == 0 &&
						(a->phase == PHASE_ACTIVE ||
						node == g->p->node))
					return true;
		}
		if (css_is_inherited(name) == false)
			return false;
	}
	return false;
}

/** Find the transition of a property. */
static struct animation *find_transition(const struct change *g,
		const char *name)
{
	struct animation *a;

	for (a = g->e != NULL ? g->e->list : NULL; a != NULL; a = a->next)
		if (a->kind == HTML_ANIMATION_TRANSITION && a->pseudo ==
				g->pseudo && strcmp(a->name, name) == 0)
			return a;
	return NULL;
}

/** Start a transition if the properties of the element ask for it. */
static void start_transition(struct change *g, const char *name,
		const char *from, const char *to, struct animation *old)
{
	int index = find_property(g, name);
	double duration, delay, factor = 1, at;
	struct frame f = { .offset = 0 };
	struct animation *a;
	char item[128], *middle;
	const char *back = from;

	if (index < 0 || strcmp(from, to) == 0)
		return;
	duration = fmax(0, own_time(g->style, "transition-duration", index));
	delay = own_time(g->style, "transition-delay", index);
	if (duration + delay <= 0 || is_animated(g, name))
		return;
	middle = mix_values(g->p->c, name, from, to, 0.5, CSS_MIX_BETWEEN,
			g->size);
	own_item(g->style, "transition-behavior", "normal", index, item,
			sizeof(item));
	if (middle == NULL && strcmp(item, "allow-discrete") != 0)
		return;
	free(middle);
	if (old != NULL && old->reverse_from != NULL && strcmp(
			old->reverse_from, to) == 0) {
		at = get_moment(old, g->p->c->animations->now).progress;
		factor = fabs(at * old->reverse_factor + 1 -
				old->reverse_factor);
		factor = fmax(0, fmin(1, factor));
		duration *= factor;
		if (delay < 0)
			delay *= factor;
		back = old->tracks[0].points[1].text;
	}
	if (g->e == NULL)
		g->e = need_element(g->p->c, g->p->node);
	if (g->e == NULL)
		return;
	a = new_animation(g->p->c, g->e, HTML_ANIMATION_TRANSITION, g->pseudo,
			name, g->p->c->animations->last_id);
	if (a == NULL)
		return;
	own_item(g->style, "transition-timing-function", "ease", index, item,
			sizeof(item));
	set_easing(a, item);
	a->numbers[HTML_ANIMATION_DURATION] = duration;
	a->numbers[HTML_ANIMATION_DELAY] = delay;
	a->numbers[HTML_ANIMATION_FILL] = 2;
	a->reverse_from = strdup(back);
	a->reverse_factor = factor;
	add_point(a, &f, name, from);
	f.offset = 1;
	add_point(a, &f, name, to);
	if (a->track_count != 1 || a->tracks[0].count != 2 ||
			a->tracks[0].points[0].text == NULL ||
			a->tracks[0].points[1].text == NULL)
		drop_animation(g->p->c, g->e, a, false);
}

/** Receive a property that changed. */
static void property_changed(void *pw, const char *name, const char *from,
		const char *to)
{
	struct change *g = pw;

	if (find_transition(g, name) == NULL)
		start_transition(g, name, from, to, NULL);
}

/** Update the transitions that run. */
static void update_running(struct change *g, struct css_snapshot *after)
{
	html_content *c = g->p->c;
	struct animation *a, *next;
	struct overlay now = { NULL, 0 };
	struct entry *entry;
	const char *to;
	char *from;
	bool known = false;

	for (a = g->e != NULL ? g->e->list : NULL; a != NULL; a = next) {
		next = a->next;
		if (a->kind != HTML_ANIMATION_TRANSITION || a->pseudo !=
				g->pseudo)
			continue;
		to = css_snapshot_get(after, a->name);
		if (to == NULL || find_property(g, a->name) < 0) {
			drop_animation(c, g->e, a, true);
			continue;
		}
		if (strcmp(to, a->tracks[0].points[1].text) == 0)
			continue;
		if (known == false)
			compute(c, g->e, g->pseudo, NULL, &now);
		known = true;
		entry = find_entry(&now, a->name);
		from = strdup(entry != NULL ? entry->value :
				a->tracks[0].points[0].text);
		if (from != NULL)
			start_transition(g, a->name, from, to, a);
		free(from);
		drop_animation(c, g->e, a, true);
	}
	free_overlay(&now);
}

/** Start the transition of a custom property if it changed. */
static void change_typed(struct change *g, struct css_snapshot *before,
		struct css_snapshot *after, const char *name)
{
	const char *from = css_snapshot_get(before, name);
	const char *to = css_snapshot_get(after, name);

	if (from != NULL && to != NULL && strcmp(from, to) != 0)
		property_changed(g, name, from, to);
}

/** Start transitions of custom properties that are named, or of those with a
 * type if all properties are. */
static void change_custom(struct change *g, struct css_snapshot *before,
		struct css_snapshot *after)
{
	lwc_string *name, *syntax;
	char item[128];
	uint32_t k;
	int i;

	for (i = 0; i < g->count; i++) {
		get_item(g->properties, i, item, sizeof(item));
		if (strncmp(item, "--", 2) == 0)
			change_typed(g, before, after, item);
		if (strcmp(item, "all") != 0)
			continue;
		for (k = 0; css_select_ctx_typed_property(g->p->c->select_ctx,
				k, &name, &syntax); k++)
			change_typed(g, before, after, lwc_string_data(name));
	}
}

/** Forget the snapshots of the current task. */
static void forget_known(struct html_animations *an)
{
	int i;

	for (i = 0; i < KNOWN; i++) {
		if (an->known[i].style == NULL)
			continue;
		css_snapshot_free(an->known[i].values);
		css_computed_style_destroy(an->known[i].style);
		an->known[i].style = NULL;
	}
}

/**
 * Get the computed values of a style. Many elements share a style.
 *
 * The caller gives them back with css_snapshot_free().
 */
static struct css_snapshot *get_known(html_content *c,
		const css_computed_style *style)
{
	struct html_animations *an = c->animations;
	struct known *k = &an->known[((uintptr_t) style >> 4) % KNOWN];
	struct css_snapshot *values;

	if (memcmp(&an->units, &c->unit_len_ctx, sizeof(an->units)) != 0) {
		forget_known(an);
		an->units = c->unit_len_ctx;
	}
	if (k->style == style)
		return css_snapshot_ref(k->values);
	values = css_snapshot_make(style, &c->unit_len_ctx);
	if (values == NULL)
		return NULL;
	if (k->style != NULL) {
		css_snapshot_free(k->values);
		css_computed_style_destroy(k->style);
	}
	k->style = css_computed_style_ref(style);
	k->values = css_snapshot_ref(values);
	return values;
}

/**
 * Start transitions if all properties that can have one are simple to compare.
 *
 * \return false if nothing was done as snapshots are needed
 */
static bool compare_simple(struct change *g, const css_computed_style *old)
{
	char item[128], from[4][CSS_VALUE_ROOM], to[4][CSS_VALUE_ROOM];
	int i, change[4];

	if (g->count > 4)
		return false;
	for (i = 0; i < g->count; i++) {
		get_item(g->properties, i, item, sizeof(item));
		change[i] = css_compare_value(item, old, g->style, from[i],
				to[i]);
		if (change[i] < 0)
			return false;
	}
	for (i = 0; i < g->count; i++) {
		get_item(g->properties, i, item, sizeof(item));
		if (change[i] > 0)
			property_changed(g, item, from[i], to[i]);
	}
	return true;
}

/**
 * Start and end the transitions of an element or a pseudo element.
 *
 * \param g    what changes
 * \param old  style without animations before the change, or NULL if it could
 *             not be seen
 */
static void update_transitions(struct change *g, const css_computed_style *old)
{
	lwc_string *list = css_computed_animation(g->style,
			"transition-property");
	lwc_string *duration = css_computed_animation(g->style,
			"transition-duration");
	struct css_snapshot *before, *after;
	struct animation *a;
	bool running = false;

	for (a = g->e != NULL ? g->e->list : NULL; a != NULL; a = a->next)
		running |= a->kind == HTML_ANIMATION_TRANSITION && a->pseudo ==
				g->pseudo;
	if (duration == NULL && css_computed_animation(g->style,
			"transition-delay") == NULL)
		old = NULL;
	if (running == false && (old == NULL || old == g->style))
		return;
	g->properties = list != NULL ? lwc_string_data(list) : "all";
	g->count = strcmp(g->properties, "none") == 0 ? 0 :
			count_items(g->properties);
	if (running == false && compare_simple(g, old))
		return;
	after = get_known(g->p->c, g->style);
	if (after == NULL)
		return;
	if (running)
		update_running(g, after);
	before = old != NULL && old != g->style ? get_known(g->p->c, old) :
			NULL;
	if (before != NULL) {
		css_snapshot_diff(before, after, property_changed, g);
		change_custom(g, before, after);
	}
	css_snapshot_free(before);
	css_snapshot_free(after);
}

/* CSS animations */

/** Set what the properties of an element say about an animation. */
static void set_timing(html_content *c, struct element *e, struct animation *a,
		const css_computed_style *style, int index)
{
	double now = c->animations->now, *n = a->numbers;
	double old[HTML_ANIMATION_NUMBERS];
	char item[512];
	bool paused;
	int i;

	memcpy(old, n, sizeof(old));
	n[HTML_ANIMATION_DELAY] = own_time(style, "animation-delay", index);
	n[HTML_ANIMATION_DURATION] = own_time(style, "animation-duration",
			index);
	own_item(style, "animation-iteration-count", "1", index, item,
			sizeof(item));
	n[HTML_ANIMATION_ITERATIONS] = *item == 'i' ? INFINITY :
			strtod(item, NULL);
	own_item(style, "animation-direction", "normal", index, item,
			sizeof(item));
	n[HTML_ANIMATION_DIRECTION] = (strstr(item, "reverse") != NULL) |
			(strstr(item, "alternate") != NULL) << 1;
	own_item(style, "animation-fill-mode", "none", index, item,
			sizeof(item));
	n[HTML_ANIMATION_FILL] = (*item == 'f' || strcmp(item, "both") == 0) |
			(*item == 'b') << 1;
	own_item(style, "animation-timing-function", "ease", index, item,
			sizeof(item));
	if (a->own_easing == false)
		set_easing(a, item);
	for (i = 0; i < HTML_ANIMATION_NUMBERS; i++)
		if (a->own_numbers & 1u << i)
			n[i] = old[i];
	own_item(style, "animation-play-state", "running", index, item,
			sizeof(item));
	paused = *item == 'p';
	if (a->own_state) {
		paused = a->paused;
	} else if (paused && a->paused == false) {
		n[HTML_ANIMATION_HOLD] = local_time(a, now);
		n[HTML_ANIMATION_START] = NAN;
		a->waiting = false;
	} else if (paused == false && a->paused) {
		n[HTML_ANIMATION_START] = now - n[HTML_ANIMATION_HOLD] /
				(n[HTML_ANIMATION_RATE] == 0 ? 1 :
				n[HTML_ANIMATION_RATE]);
		n[HTML_ANIMATION_HOLD] = NAN;
	}
	a->paused = paused;
	if (memcmp(old, n, sizeof(old)) != 0) {
		a->finished = false;
		e->stale = c->animations->stale = true;
	}
}

/** Start, change and end the CSS animations of an element or a pseudo
 * element. Returns the element if it has animations. */
static struct element *update_animations(const struct place *p,
		struct element *e, int pseudo, const css_computed_style *style)
{
	html_content *c = p->c;
	lwc_string *list = css_computed_animation(style, "animation-name");
	const char *names = list != NULL ? lwc_string_data(list) : "none";
	int i, count = strcmp(names, "none") == 0 ? 0 : count_items(names);
	struct animation *a, *next, *sorted = NULL;
	struct frames *frames;
	char item[256];

	if (count == 0 && e == NULL)
		return NULL;
	if (need_animations(c) == NULL)
		return e;
	for (a = e != NULL ? e->list : NULL; a != NULL; a = a->next)
		a->claimed = a->kind != HTML_ANIMATION_CSS || a->pseudo !=
				pseudo;
	for (i = 0; i < count; i++) {
		get_item(names, i, item, sizeof(item));
		if (strcmp(item, "none") == 0)
			continue;
		frames = find_frames(c, item);
		for (a = e != NULL ? e->list : NULL; a != NULL; a = a->next)
			if (a->claimed == false && strcmp(a->name, item) == 0)
				break;
		if (frames == NULL)
			continue;
		if (a == NULL) {
			if (e == NULL)
				e = need_element(c, p->node);
			if (e == NULL)
				return NULL;
			a = new_animation(c, e, HTML_ANIMATION_CSS, pseudo,
					item, i);
			if (a == NULL)
				continue;
			if (c->had_initial_layout == false) {
				a->waiting = true;
				a->numbers[HTML_ANIMATION_HOLD] = 0;
				a->numbers[HTML_ANIMATION_START] = NAN;
			}
		}
		a->claimed = true;
		a->order = i;
		if (a->frames != frames && a->own_frames == false) {
			frames->refs++;
			frames_unref(a->frames);
			a->frames = frames;
			free_tracks(a);
		}
		set_timing(c, e, a, style, i);
	}
	for (a = e != NULL ? e->list : NULL; a != NULL; a = next) {
		next = a->next;
		if (a->claimed == false)
			drop_animation(c, e, a, true);
	}
	if (e != NULL) {
		sorted = e->list;
		e->list = NULL;
		for (a = sorted; a != NULL; a = next) {
			next = a->next;
			place_animation(e, a);
		}
	}
	return e;
}

/** Whether a transition shows an element that the styles hide. */
static bool is_kept_shown(const struct element *e)
{
	const struct animation *a;

	for (a = e != NULL ? e->list : NULL; a != NULL; a = a->next)
		if (a->kind == HTML_ANIMATION_TRANSITION &&
				strcmp(a->name, "display") == 0)
			return true;
	return false;
}

/* exported function documented in html/animation.h */
css_select_results *html_animate(html_content *c, dom_node *n,
		const css_computed_style *parent,
		const css_computed_style *root, const char *attr,
		size_t length, css_select_results *styles)
{
	struct place p = { c, n, parent, root, attr, attr != NULL ? length : 0 };
	struct element *e = find_element(c, n);
	css_select_results *old, *changed;
	const css_computed_style *style = styles->styles[
			CSS_PSEUDO_ELEMENT_NONE];
	struct animation *a, *next;
	dom_node *above = dom_script_shown_parent(n);
	bool own = false, shown;
	int j, total = 0;

	for (j = 0; j < 3; j++)
		own |= styles->styles[pseudos[j]] != NULL &&
				css_computed_has_animation(
				styles->styles[pseudos[j]]);
	if (e == NULL && own == false)
		return styles;
	shown = above != NULL && (dom_script_type(above) == DOM_DOCUMENT_NODE ||
			html_shown_style(c, above, NULL) != NULL);
	if (shown == false && e == NULL)
		return styles;
	if (need_animations(c) == NULL)
		return styles;
	html_animation_now(c);
	old = e != NULL && e->base != NULL ? e->base : html_last_styles(n);
	for (j = 0; j < 3; j++) {
		struct change g = { .p = &p, .e = e, .pseudo = j,
				.style = styles->styles[pseudos[j]] };

		if (g.style == NULL || shown == false || (j == 0 &&
				css_computed_display_static(g.style) ==
				CSS_DISPLAY_NONE)) {
			for (a = e != NULL ? e->list : NULL; a != NULL;
					a = next) {
				next = a->next;
				if (a->kind != HTML_ANIMATION_SCRIPT &&
						(a->pseudo == j || shown ==
						false) && (g.style == NULL ||
						a->kind == HTML_ANIMATION_CSS))
					drop_animation(c, e, a, true);
			}
			if (g.style == NULL || shown == false)
				continue;
		}
		get_size(n, g.size);
		if (j != 0)
			g.size[0] = g.size[1] = 0;
		update_transitions(&g, old != NULL ? old->styles[pseudos[j]] :
				NULL);
		e = g.e;
		if (j == 0 && css_computed_display_static(style) ==
				CSS_DISPLAY_NONE && is_kept_shown(e) == false)
			for (a = e != NULL ? e->list : NULL; a != NULL;
					a = next) {
				next = a->next;
				if (a->kind == HTML_ANIMATION_TRANSITION)
					drop_animation(c, e, a, true);
			}
		if (j != 0 || css_computed_display_static(style) !=
				CSS_DISPLAY_NONE)
			e = update_animations(&p, e, j, g.style);
		else
			break;
	}
	if (e == NULL)
		return styles;
	if (e->list == NULL) {
		drop_element(c, e);
		return styles;
	}
	changed = css_select_results_copy(styles);
	if (changed != NULL) {
		if (e->base != NULL)
			css_select_results_destroy(e->base);
		e->base = changed;
	}
	if (e->base == NULL)
		return styles;
	for (a = e->list; a != NULL; a = a->next)
		if (a->frames != NULL && a->made_for !=
				e->base->styles[pseudos[a->pseudo]])
			free_tracks(a);
	for (j = 0; j < 3; j++) {
		free_overlay(&e->applied[j]);
		compute(c, e, j, &p, &e->applied[j]);
		total += e->applied[j].count;
	}
	e->stale = false;
	e->advanced = c->animations->now;
	if (total == 0)
		return styles;
	changed = apply(&p, e);
	if (changed == NULL)
		return styles;
	css_select_results_destroy(styles);
	return changed;
}

/* Time */

/** Let the time move again after the current task. */
static void release_time(void *pw)
{
	struct html_animations *an = pw;

	an->fixed = false;
}

/** Read the clock in milliseconds. */
static double read_clock(void)
{
	uint64_t ms = 0;

	nsu_getmonotonic_ms(&ms);
	return ms;
}

/* exported function documented in html/animation.h */
double html_animation_now(html_content *c)
{
	struct html_animations *an = c->animations;

	if (an == NULL) {
		an = need_animations(c);
		return an != NULL ? an->now : read_clock();
	}
	if (an->fixed == false) {
		an->now = read_clock();
		an->fixed = true;
		guit->misc->schedule(0, release_time, an);
	}
	return an->now;
}

/** Whether two lists of changed properties are the same. If not, tell if the
 * difference is only in how the element is painted. */
static bool same_overlay(const struct overlay *a, const struct overlay *b,
		bool *painted)
{
	static const char list[] = " opacity transform translate rotate scale "
			"transform-origin background-color outline-color "
			"border-top-color border-right-color box-shadow "
			"border-bottom-color border-left-color color "
			"background-position ";
	const struct overlay *from = a, *with = b;
	const struct entry *other;
	const char *at;
	bool same = true;
	int i, k;

	for (k = 0; k < 2; k++, from = b, with = a) {
		for (i = 0; i < from->count; i++) {
			other = find_entry(with, from->list[i].name);
			if (other != NULL && strcmp(other->value,
					from->list[i].value) == 0)
				continue;
			same = false;
			at = strstr(list, from->list[i].name);
			if (at == NULL || at[-1] != ' ' || at[strlen(
					from->list[i].name)] != ' ')
				*painted = false;
			else if (strcmp(from->list[i].name, "color") == 0)
				*painted = *painted && a->list != NULL;
		}
	}
	return same;
}

/** Give the boxes of an element another style. */
static void swap_style(struct box *box, dom_node *node,
		const css_select_results *old, css_select_results *styles)
{
	int i;

	for (; box != NULL; box = box->next) {
		if (box->node != NULL && box->node != node)
			continue;
		for (i = 0; i < CSS_PSEUDO_ELEMENT_COUNT; i++) {
			if (box->style != NULL && box->style ==
					old->styles[i] && styles->styles[i] !=
					NULL) {
				box->style = styles->styles[i];
				break;
			}
		}
		if (box->list_marker != NULL)
			swap_style(box->list_marker, node, old, styles);
		swap_style(box->children, node, old, styles);
	}
}

/** Get the sides of a box and of what is in it on the page. */
static void get_sides(struct box *box, double side[4])
{
	int x, y;

	box_coords(box, &x, &y);
	side[0] = x + min(-box->border[LEFT].width, box->descendant_x0);
	side[1] = y + min(-box->border[TOP].width, box->descendant_y0);
	side[2] = x + max(box->padding[LEFT] + box->width +
			box->padding[RIGHT] + box->border[RIGHT].width,
			box->descendant_x1);
	side[3] = y + max(box->padding[TOP] + box->height +
			box->padding[BOTTOM] + box->border[BOTTOM].width,
			box->descendant_y1);
	html_transform_bounds(box, side);
}

/** Ask for a box and what is in it to be painted. */
static void request_paint(html_content *c, struct box *box)
{
	int more = html_box_reach(box) + 2;
	double side[4];
	int i;

	get_sides(box, side);
	if (c->has_space && box->transform != NULL) {
		side[0] = side[1] = -1e6;
		side[2] = side[3] = 1e6;
	}
	for (i = 0; i < 4; i++) {
		if (isfinite(side[i]) == false)
			return;
		side[i] = fmax(-1e6, fmin(1e6, side[i]));
	}
	content__request_redraw(&c->base, floor(side[0]) - more,
			floor(side[1]) - more,
			ceil(side[2]) - floor(side[0]) + 2 * more,
			ceil(side[3]) - floor(side[1]) + 2 * more);
}

/** Make the boxes above a box that moved reach it. */
static void widen_above(html_content *c, struct box *box)
{
	struct box *b, *parent;
	double side[4];
	bool seen = true;
	int i;

	for (b = box; b->parent != NULL; b = parent) {
		parent = b->parent;
		side[0] = min(-b->border[LEFT].width, b->descendant_x0);
		side[1] = min(-b->border[TOP].width, b->descendant_y0);
		side[2] = max(b->padding[LEFT] + b->width + b->padding[RIGHT] +
				b->border[RIGHT].width, b->descendant_x1);
		side[3] = max(b->padding[TOP] + b->height + b->padding[BOTTOM] +
				b->border[BOTTOM].width, b->descendant_y1);
		html_space_reach(b, &c->unit_len_ctx, side);
		if (isfinite(side[0]) == false || isfinite(side[1]) == false ||
				isfinite(side[2]) == false ||
				isfinite(side[3]) == false)
			return;
		parent->descendant_x0 = fmax(-1e6, fmin(parent->descendant_x0,
				b->x + floor(side[0])));
		parent->descendant_y0 = fmax(-1e6, fmin(parent->descendant_y0,
				b->y + floor(side[1])));
		parent->descendant_x1 = fmin(1e6, fmax(parent->descendant_x1,
				b->x + ceil(side[2])));
		parent->descendant_y1 = fmin(1e6, fmax(parent->descendant_y1,
				b->y + ceil(side[3])));
		if (seen == false)
			continue;
		side[0] = min(-b->border[LEFT].width, b->extent.x0);
		side[1] = min(-b->border[TOP].width, b->extent.y0);
		side[2] = max(b->padding[LEFT] + b->width + b->padding[RIGHT] +
				b->border[RIGHT].width, b->extent.x1);
		side[3] = max(b->padding[TOP] + b->height + b->padding[BOTTOM] +
				b->border[BOTTOM].width, b->extent.y1);
		html_space_reach(b, &c->unit_len_ctx, side);
		for (i = 0; i < 4; i++)
			side[i] = fmax(-1e6, fmin(1e6, side[i]));
		parent->extent.x1 = max(parent->extent.x1, b->x +
				lround(side[2]));
		parent->extent.y1 = max(parent->extent.y1, b->y +
				lround(side[3]));
		seen = parent->style == NULL || (box_overflow_x(parent) ==
				CSS_OVERFLOW_VISIBLE && box_overflow_y(parent)
				== CSS_OVERFLOW_VISIBLE);
		if (seen == false)
			continue;
		parent->extent.x0 = min(parent->extent.x0, b->x +
				lround(side[0]));
		parent->extent.y0 = min(parent->extent.y0, b->y +
				lround(side[1]));
	}
}

/** Whether an element has child elements. */
static bool has_elements(dom_node *node)
{
	dom_node *n;

	for (n = dom_script_shown_first(node); n != NULL; n = dom_script_shown_next(n))
		if (dom_script_type(n) == DOM_ELEMENT_NODE)
			return true;
	return false;
}

/**
 * Show new values of an element without a layout.
 *
 * \return false if that is not possible
 */
static bool repaint(html_content *c, struct element *e)
{
	struct box *box = box_for_node(e->node);
	dom_node *parent = dom_script_shown_parent(e->node);
	css_select_results *styles, *old;
	const css_computed_style *parent_style, *root_style;
	dom_node *root = e->node, *n;
	struct place p = { c, e->node, NULL, NULL, NULL, 0 };
	dom_string *attr = NULL;
	bool ok;
	int i;

	if (box == NULL || box->styles == NULL || box->parent == NULL ||
			box->type == BOX_INLINE || c->layout == NULL ||
			parent == NULL)
		return false;
	for (i = 0; i < 3; i++)
		if (find_entry(&e->applied[i], "color") != NULL &&
				has_elements(e->node))
			return false;
	while ((n = dom_script_shown_parent(root)) != NULL && dom_script_type(n) ==
			DOM_ELEMENT_NODE)
		root = n;
	parent_style = html_shown_style(c, parent, NULL);
	root_style = html_shown_style(c, root, NULL);
	if (parent_style == NULL || root_style == NULL)
		return false;
	p.parent = parent_style;
	p.root = root_style;
	if (dom_element_get_attribute(e->node, corestring_dom_style, &attr) !=
			DOM_NO_ERR)
		attr = NULL;
	if (attr != NULL) {
		p.attr = dom_string_data(attr);
		p.length = dom_string_byte_length(attr);
	}
	styles = apply(&p, e);
	if (attr != NULL)
		dom_string_unref(attr);
	if (styles == NULL)
		return false;
	old = box->styles;
	ok = html_last_styles(e->node) != NULL && memcmp(
			html_last_styles(e->node)->styles, old->styles,
			sizeof(old->styles)) == 0;
	for (i = 0; i < CSS_PSEUDO_ELEMENT_COUNT && ok; i++)
		ok = (old->styles[i] == NULL) == (styles->styles[i] == NULL) &&
				(old->styles[i] == NULL ||
				html_style_has_transform(old->styles[i]) ==
				html_style_has_transform(styles->styles[i]));
	if (ok == false) {
		css_select_results_destroy(styles);
		return false;
	}
	request_paint(c, box);
	for (i = 0; i < CSS_PSEUDO_ELEMENT_COUNT; i++)
		if (box->style == old->styles[i])
			break;
	if (i < CSS_PSEUDO_ELEMENT_COUNT)
		box->style = styles->styles[i];
	if (box->list_marker != NULL)
		swap_style(box->list_marker, e->node, old, styles);
	swap_style(box->children, e->node, old, styles);
	box->styles = styles;
	c->layers_stale = true;
	html_replace_styles(e->node, styles);
	css_select_results_destroy(old);
	return true;
}

/** Give a box and the boxes of its pseudo elements their new places. */
static void move_boxes(html_content *c, struct box *box, dom_node *node)
{
	struct box *b;

	if (html_box_has_transform(box) || box->transform != NULL) {
		if (box->transform != NULL) {
			box->x -= box->transform->x;
			box->y -= box->transform->y;
		}
		html_transform_box(box, &c->unit_len_ctx);
		html_moved();
	}
	for (b = box->children; b != NULL; b = b->next)
		if (b->node == NULL || b->node == node)
			move_boxes(c, b, node);
}

/** Bring the pictures of an element up to date after its style changed. */
static void finish_repaint(html_content *c, struct element *e)
{
	struct box *box = box_for_node(e->node);

	move_boxes(c, box, e->node);
	widen_above(c, box);
	html_layers_update(c);
	request_paint(c, box);
}

/** Get the time in milliseconds between two layouts for animations without an
 * end. */
static double layout_wait(const html_content *c)
{
	return fmax(1000, c->rebuild_ms * 30.0);
}

/** Whether an animation has no end that is worth waiting for. */
static bool is_endless(const struct animation *a, const struct moment *m)
{
	double rate = fabs(a->numbers[HTML_ANIMATION_RATE]);

	return isinf(m->last) || (m->last - m->first) > rate * 60000;
}

/** Whether an element is in the visible part of the page. */
static bool is_visible(html_content *c, struct element *e)
{
	struct box *box = box_for_node(e->node);
	double side[4];
	int x = 0, y = 0, more;

	if (box == NULL || c->bw == NULL || c->had_initial_layout == false)
		return false;
	more = html_box_reach(box);
	get_sides(box, side);
	browser_window_scroll_position(c->bw, &x, &y);
	return side[2] + more >= x && side[3] + more >= y && side[0] - more <=
			x + FIXTOINT(c->unit_len_ctx.viewport_width) &&
			side[1] - more <= y +
			FIXTOINT(c->unit_len_ctx.viewport_height);
}

/**
 * Bring the values of one element up to date.
 *
 * \param timer  called by the timer, not for a script
 */
static void advance_element(html_content *c, struct element *e, bool timer)
{
	struct overlay now[3];
	struct animation *a;
	struct moment m;
	bool same = true, painted = true, ready = true, moves = false;
	double now_ms = c->animations->now;
	int j;

	if (e->base == NULL || c->dirty) {
		html_style_attribute_changed(e->node);
		c->dirty = true;
		return;
	}
	for (j = 0; j < 3; j++) {
		ready &= compute(c, e, j, NULL, &now[j]);
		same &= same_overlay(&e->applied[j], &now[j], &painted);
	}
	for (a = e->list; a != NULL; a = a->next) {
		m = get_moment(a, now_ms);
		if (is_running(a) && (timer ? is_endless(a, &m) :
				isinf(m.last)) == false)
			moves = true;
	}
	if (painted == false && moves == false && e->stale == false &&
			now_ms - e->advanced < layout_wait(c))
		same = ready = true;
	else
		e->advanced = now_ms;
	if (same && ready) {
		for (j = 0; j < 3; j++)
			free_overlay(&now[j]);
		e->stale = false;
		return;
	}
	if (ready && painted) {
		for (j = 0; j < 3; j++) {
			free_overlay(&e->applied[j]);
			e->applied[j] = now[j];
		}
		if (repaint(c, e)) {
			finish_repaint(c, e);
			e->stale = false;
			return;
		}
	} else {
		for (j = 0; j < 3; j++)
			free_overlay(&now[j]);
	}
	html_style_attribute_changed(e->node);
	c->dirty = true;
}

/** Bring all values up to date. */
static void advance(html_content *c, bool timer)
{
	struct html_animations *an = c->animations;
	struct animation *a;
	struct element *e;
	bool moves;
	int i;

	an->stale = false;
	for (i = 0; i < BINS; i++) {
		for (e = an->bins[i]; e != NULL; e = e->next) {
			moves = e->stale;
			for (a = e->list; a != NULL && moves == false;
					a = a->next)
				moves = is_running(a) && (timer == false ||
						is_visible(c, e));
			if (moves)
				advance_element(c, e, timer);
		}
	}
}

/** Set a time from which the animation runs. */
static void start_waiting(html_content *c)
{
	struct html_animations *an = c->animations;
	struct animation *a;
	struct element *e;
	int i;

	if (c->had_initial_layout == false)
		return;
	for (i = 0; i < BINS; i++) {
		for (e = an->bins[i]; e != NULL; e = e->next) {
			for (a = e->list; a != NULL; a = a->next) {
				if (a->waiting == false)
					continue;
				a->waiting = false;
				a->numbers[HTML_ANIMATION_START] = an->now;
				a->numbers[HTML_ANIMATION_HOLD] = NAN;
			}
		}
	}
}

/** Remove the animations of scripts that a new one that ended covers. */
static void drop_covered(html_content *c, struct element *e,
		struct animation *top)
{
	struct animation *a, *next;
	int i, k;

	for (a = e->list; a != NULL && a != top; a = next) {
		next = a->next;
		if (a->kind != HTML_ANIMATION_SCRIPT || a->pseudo !=
				top->pseudo || a->finished == false ||
				top->tracks == NULL || a->tracks == NULL)
			continue;
		for (i = 0; i < a->track_count; i++) {
			for (k = 0; k < top->track_count; k++)
				if (strcmp(a->tracks[i].name,
						top->tracks[k].name) == 0 &&
						top->tracks[k].points[0].mix ==
						CSS_MIX_BETWEEN)
					break;
			if (k == top->track_count)
				break;
		}
		if (i == a->track_count)
			drop_animation(c, e, a, false);
	}
}

/** Look at an animation: tell scripts about it, and end it if it is over. */
static void look(html_content *c, struct element *e, struct animation *a)
{
	struct moment m = get_moment(a, c->animations->now);
	double *n = a->numbers;
	bool over;

	if (a->phase != m.phase)
		e->stale = c->animations->stale = true;
	note_phase(c, e, a, &m);
	over = is_running(a) && (n[HTML_ANIMATION_RATE] > 0 ? m.local >= m.end :
			m.local <= 0);
	if (over && a->finished == false) {
		a->finished = true;
		if (a->told)
			add_event(c, e, a, "finish",
					n[HTML_ANIMATION_RATE] > 0 ? m.end : 0);
		if (a->kind == HTML_ANIMATION_SCRIPT && m.applies)
			drop_covered(c, e, a);
	}
	if (over && m.applies == false && a->kind != HTML_ANIMATION_CSS)
		drop_animation(c, e, a, false);
}

/** Look at all animations. */
static void look_at_all(html_content *c)
{
	struct animation *a, *next;
	struct element *e;
	int i;

	for (i = 0; i < BINS; i++) {
		for (e = c->animations->bins[i]; e != NULL; e = e->next) {
			for (a = e->list; a != NULL; a = next) {
				next = a->next;
				look(c, e, a);
			}
		}
	}
}

/** Give the events to scripts. The page may change or go away. */
static void send_events(html_content *c)
{
	struct html_animations *an = c->animations;
	struct html_animation_event *events = an->events;
	int count = an->event_count, i;

	an->events = NULL;
	an->event_count = an->event_size = 0;
	if (count > 0 && c->jsthread != NULL)
		js_animation_events(c->jsthread, events, count);
	for (i = 0; i < count; i++) {
		dom_node_unref(events[i].node);
		free(events[i].name);
	}
	free(events);
}

/** Take the time that a step needed. */
static void measure(void *pw)
{
	struct html_animations *an = pw;
	double cost = read_clock() - an->tick_start - 1;

	an->measuring = false;
	an->cost = an->cost * 0.7 + fmax(0, cost) * 0.3;
}

/** Make a step: tell scripts what happened and show new values. */
static void tick(void *pw)
{
	html_content *c = pw;
	struct html_animations *an = c->animations;

	if (an == NULL || c->base.status == CONTENT_STATUS_ERROR)
		return;
	if (c->rebuilding || c->reflowing) {
		guit->misc->schedule(20, tick, c);
		return;
	}
	an->now = an->tick_start = read_clock();
	an->fixed = true;
	guit->misc->schedule(0, release_time, an);
	start_waiting(c);
	if (c->dirty == false)
		html_animations_check(c);
	look_at_all(c);
	advance(c, true);
	if (an->measuring == false) {
		an->measuring = true;
		guit->misc->schedule(1, measure, an);
	}
	if (c->dirty)
		html_dirty(c);
	html_animations_plan(c);
	send_events(c);
}

/** Get the wait in milliseconds until the next picture of an animation, or
 * infinity if it needs none. */
static double frame_wait(html_content *c, struct element *e,
		struct animation *a, const struct moment *m)
{
	static const char painted[] = " opacity transform translate rotate "
			"scale background-color color box-shadow "
			"outline-color background-position "
			"border-top-color border-right-color "
			"border-bottom-color border-left-color ";
	double cost = c->animations->cost, left;
	bool layout = box_for_node(e->node) == NULL;
	const char *at;
	int i;

	if (a->track_count == 0 && a->made_custom != NULL)
		return INFINITY;
	if (is_visible(c, e) == false)
		return 1000;
	for (i = 0; i < a->track_count; i++) {
		at = strstr(painted, a->tracks[i].name);
		if (at == NULL || at[-1] != ' ' || at[strlen(
				a->tracks[i].name)] != ' ')
			layout = true;
	}
	if (is_endless(a, m))
		return layout ? layout_wait(c) : fmax(125, fmin(cost * 10, 2000));
	if (layout)
		cost += c->rebuild_ms;
	left = (m->last - m->first) / fabs(a->numbers[HTML_ANIMATION_RATE]);
	return fmax(left > SHORT ? 33 : 16, fmin(cost * (left > SHORT ? 5 : 2),
			1000));
}

/* exported function documented in html/animation.h */
void html_animations_plan(html_content *c)
{
	struct html_animations *an = c->animations;
	double wait = INFINITY, now, rate, next;
	struct animation *a;
	struct element *e;
	struct moment m;
	int i;

	if (an == NULL)
		return;
	if (an->event_count > 0)
		wait = 0;
	now = an->now;
	for (i = 0; i < BINS; i++) {
		for (e = an->bins[i]; e != NULL; e = e->next) {
			if (e->stale)
				wait = fmin(wait, 0);
			for (a = e->list; a != NULL; a = a->next) {
				if (a->waiting)
					wait = fmin(wait,
							c->had_initial_layout ?
							0 : 50);
				m = get_moment(a, now);
				if (a->phase != m.phase)
					wait = 0;
				if (is_running(a) == false)
					continue;
				rate = a->numbers[HTML_ANIMATION_RATE];
				if (rate > 0)
					next = m.local < m.first ? m.first :
							m.local < m.last ?
							m.last : m.end;
				else
					next = m.local > m.last ? m.last :
							m.local > m.first ?
							m.first : 0;
				next = (next - m.local) / rate;
				if (isnan(next))
					continue;
				if (next > 0)
					wait = fmin(wait, ceil(next));
				else if (a->finished == false)
					wait = 0;
				if (m.phase == PHASE_ACTIVE)
					wait = fmin(wait, frame_wait(c, e, a,
							&m));
			}
		}
	}
	if (isinf(wait) == false)
		guit->misc->schedule(fmin(wait, LONGEST_WAIT), tick, c);
	else
		guit->misc->schedule(-1, tick, c);
}

/* exported function documented in html/animation.h */
void html_animations_sync(html_content *c)
{
	struct html_animations *an = c->animations;
	double before;

	if (an == NULL || an->busy)
		return;
	before = an->now;
	html_animation_now(c);
	if (an->now == before && an->stale == false)
		return;
	an->busy = true;
	advance(c, false);
	an->busy = false;
	html_animations_plan(c);
}

/* exported function documented in html/animation.h */
void html_animations_check(html_content *c)
{
	struct html_animations *an = c->animations;
	struct animation *a, *next_a;
	struct element *e, *next;
	dom_node *n;
	bool all;
	int i;

	if (an == NULL)
		return;
	for (i = 0; i < BINS; i++) {
		for (e = an->bins[i]; e != NULL; e = next) {
			next = e->next;
			for (n = e->node; n != NULL && n != (dom_node *)
					c->document; n = dom_script_shown_parent(n))
				;
			if (n != NULL && (dom_script_shown_parent(e->node) == n ||
					html_shown_style(c, dom_script_shown_parent(
					e->node), NULL) != NULL)) {
				if (e->list == NULL && e->stale == false)
					drop_element(c, e);
				continue;
			}
			all = true;
			for (a = e->list; a != NULL; a = next_a) {
				next_a = a->next;
				if (a->kind == HTML_ANIMATION_SCRIPT && (n !=
						NULL || (is_running(a) &&
						a->finished == false)))
					all = false;
				else
					drop_animation(c, e, a, true);
			}
			if (all)
				drop_element(c, e);
		}
	}
}

/* exported function documented in html/animation.h */
void html_animations_destroy(html_content *c)
{
	struct html_animations *an = c->animations;
	struct named *n;
	int i;

	if (an == NULL)
		return;
	guit->misc->schedule(-1, tick, c);
	guit->misc->schedule(-1, release_time, an);
	guit->misc->schedule(-1, measure, an);
	forget_known(an);
	for (i = 0; i < CHANGED; i++)
		drop_changed(&an->changed[i]);
	for (i = 0; i < BINS; i++)
		while (an->bins[i] != NULL)
			drop_element(c, an->bins[i]);
	while ((n = an->named) != NULL) {
		an->named = n->next;
		frames_unref(n->frames);
		free(n->name);
		free(n);
	}
	for (i = 0; i < an->event_count; i++) {
		dom_node_unref(an->events[i].node);
		free(an->events[i].name);
	}
	free(an->events);
	free(an);
	c->animations = NULL;
}

/* For scripts */

/** Find an animation by its number. */
static struct animation *find_animation(html_content *c, int id,
		struct element **element)
{
	struct animation *a;
	struct element *e;
	int i;

	if (c == NULL || c->animations == NULL || id == 0)
		return NULL;
	for (i = 0; i < BINS; i++) {
		for (e = c->animations->bins[i]; e != NULL; e = e->next) {
			for (a = e->list; a != NULL; a = a->next) {
				if (a->id != id)
					continue;
				*element = e;
				return a;
			}
		}
	}
	return NULL;
}

/** Note that a script changed something about an element. */
static void changed(html_content *c, struct element *e)
{
	e->stale = c->animations->stale = true;
	html_animations_plan(c);
}

/* exported function documented in html/animation.h */
int html_animation_new(html_content *c, dom_node *node, int pseudo,
		const char *frames, const double *numbers, const char *easing)
{
	struct animation *a;
	struct element *e;

	if (c == NULL || pseudo < 0 || pseudo > 2 || need_animations(c) == NULL)
		return 0;
	html_animation_now(c);
	e = need_element(c, node);
	if (e == NULL)
		return 0;
	a = new_animation(c, e, HTML_ANIMATION_SCRIPT, pseudo, "",
			c->animations->last_id);
	if (a == NULL)
		return 0;
	a->told = true;
	memcpy(a->numbers, numbers, sizeof(a->numbers));
	set_easing(a, easing);
	a->frames = make_frames(frames);
	html_style_attribute_changed(node);
	html_dirty(c);
	changed(c, e);
	return a->id;
}

/** Tell what is known about an animation. */
static struct html_animation_info describe(html_content *c,
		const struct element *e, const struct animation *a)
{
	struct moment m = get_moment(a, c->animations->now);
	struct html_animation_info info = { a->id, a->kind, a->name, e->node,
			a->pseudo, a->numbers, a->easing_text != NULL ?
			a->easing_text : "linear", m.applies ? m.progress : NAN,
			m.applies ? m.iteration : NAN, a->waiting, a->order };

	return info;
}

/* exported function documented in html/animation.h */
bool html_animation_get(html_content *c, int id,
		struct html_animation_info *info)
{
	struct element *e;
	struct animation *a = find_animation(c, id, &e);

	if (a == NULL)
		return false;
	html_animation_now(c);
	*info = describe(c, e, a);
	return true;
}

/* exported function documented in html/animation.h */
bool html_animation_set(html_content *c, int id, const double *numbers,
		const char *easing, const char *frames, bool played)
{
	struct element *e;
	struct animation *a = find_animation(c, id, &e);
	int i;

	if (a == NULL)
		return false;
	html_animation_now(c);
	for (i = HTML_ANIMATION_DELAY; i < HTML_ANIMATION_NUMBERS; i++)
		if (a->numbers[i] != numbers[i])
			a->own_numbers |= 1u << i;
	a->own_state |= played;
	if (a->phase == PHASE_ACTIVE && a->kind == HTML_ANIMATION_CSS &&
			isnan(numbers[HTML_ANIMATION_START]) &&
			isnan(numbers[HTML_ANIMATION_HOLD])) {
		add_event(c, e, a, "animationcancel", get_moment(a,
				c->animations->now).active_time / 1000);
		a->phase = PHASE_IDLE;
	}
	a->own_easing |= easing != NULL;
	a->own_frames |= frames != NULL;
	memcpy(a->numbers, numbers, sizeof(a->numbers));
	a->waiting = false;
	a->finished = false;
	if (easing != NULL)
		set_easing(a, easing);
	if (frames != NULL && a->kind != HTML_ANIMATION_TRANSITION) {
		free_tracks(a);
		frames_unref(a->frames);
		a->frames = make_frames(frames);
	}
	changed(c, e);
	return true;
}

/* exported function documented in html/animation.h */
void html_animation_cancel(html_content *c, int id)
{
	struct element *e;
	struct animation *a = find_animation(c, id, &e);

	if (a == NULL)
		return;
	drop_animation(c, e, a, true);
	changed(c, e);
}

/* exported function documented in html/animation.h */
char *html_animation_frames(html_content *c, int id)
{
	struct element *e;
	struct animation *a = find_animation(c, id, &e);
	struct text t = { NULL, 0, 0 };
	struct point *p;

	if (a == NULL)
		return NULL;
	if (a->frames != NULL)
		return strdup(a->frames->source);
	if (a->track_count != 1)
		return NULL;
	p = a->tracks[0].points;
	if (add_text(&t, "0%{") && add_text(&t, a->name) && add_text(&t, ":") &&
			add_text(&t, p[0].text) && add_text(&t, ";}100%{") &&
			add_text(&t, a->name) && add_text(&t, ":") &&
			add_text(&t, p[1].text) && add_text(&t, ";}"))
		return t.data;
	free(t.data);
	return NULL;
}

/* exported function documented in html/animation.h */
void html_animation_each(html_content *c, void (*cb)(void *pw,
		const struct html_animation_info *info), void *pw)
{
	struct html_animation_info info;
	struct animation *a;
	struct element *e;
	struct moment m;
	int i;

	if (c == NULL || c->animations == NULL)
		return;
	html_animation_now(c);
	for (i = 0; i < BINS; i++) {
		for (e = c->animations->bins[i]; e != NULL; e = e->next) {
			for (a = e->list; a != NULL; a = a->next) {
				m = get_moment(a, c->animations->now);
				if (m.phase == PHASE_IDLE || (m.applies == false
						&& m.phase == PHASE_AFTER &&
						m.local >= m.end))
					continue;
				a->told = true;
				info = describe(c, e, a);
				cb(pw, &info);
			}
		}
	}
}
