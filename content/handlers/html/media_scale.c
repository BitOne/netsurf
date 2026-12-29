/*
 * Copyright 2026 The NetSurf Browser Project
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
 * Implementation of the pictures of videos for the screen.
 *
 * Each row of a picture gets its new width once, and then two of them are
 * mixed for each row on the screen. The loops for the pixels are in
 * media_rows.asm.
 */

#include <stddef.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "utils/log.h"
#include "utils/utils.h"
#include "html/media_scale.h"

/** Samples that the loops work on at once */
#define PART 8

/** What eight samples of a new row are made of, see media_rows.asm */
struct step {
	uint32_t place[PART];
	int16_t weight[PART];
};

/** Numbers for a row of pixels, see media_rows.asm */
struct media_row {
	int16_t weight[PART];
	int16_t black[PART];
	int16_t factor[5][PART];
	const uint8_t *from[4];
};

/** A row with its new width */
struct wide_row {
	uint8_t *p;
	int y;		/**< which row it is, or -1 */
};

struct media_scaler {
	struct media_row *row;	/**< start of the memory for all of this */
	struct step *luma, *chroma;
	uint32_t *spare;	/**< a row of pixels */
	struct wide_row wide[4];	/**< two of brightness, U and V */
	int from_w, w;
};

void media_row_stretch(uint8_t *out, const uint8_t *in,
		const struct step *steps, int count);
void media_row_rgb(uint32_t *out, const struct media_row *row, int count);

/** Round a number of samples up to what the loops work on. */
static int round_up(int count)
{
	return (count + PART * 2 - 1) & ~(PART * 2 - 1);
}

/** Find a place in the old samples and the weight of the one after it. */
static int find_place(int i, int from, int to, int *weight)
{
	int64_t at = ((2 * (int64_t) i + 1) * from * 128 / to - 128) / 2;

	at = max(at, 0);
	at = min(at, (int64_t) (from - 1) * 128);
	*weight = at & 127;
	if (from > 1 && at >> 7 == from - 1) {
		*weight = 128;
		return from - 2;
	}
	return at >> 7;
}

/** Find what the samples of a row are made of. */
static void find_steps(struct step *s, int from, int to)
{
	int i, weight, count = round_up(to);

	for (i = 0; i < count; i++) {
		s[i / PART].place[i % PART] = find_place(min(i, to - 1), from,
				to, &weight);
		s[i / PART].weight[i % PART] = weight;
	}
}

/** Make a scaler for two widths. */
static struct media_scaler *create(int from_w, int w)
{
	struct media_scaler *s = calloc(1, sizeof(*s));
	size_t room = round_up(w) + 16;
	uint8_t *p;
	int i;

	if (s == NULL)
		return NULL;
	if (posix_memalign((void **) &s->row, 16, sizeof(*s->row) + room /
			PART * 2 * sizeof(struct step) + room * 8) != 0) {
		free(s);
		return NULL;
	}
	s->luma = (struct step *) (s->row + 1);
	s->chroma = s->luma + room / PART;
	s->spare = (uint32_t *) (s->chroma + room / PART);
	p = (uint8_t *) (s->spare + room);
	for (i = 0; i < 4; i++)
		s->wide[i].p = p + room * i;
	s->from_w = from_w;
	s->w = w;
	find_steps(s->luma, from_w, w);
	find_steps(s->chroma, (from_w + 1) / 2, (w + 1) / 2);

	return s;
}

/** Get a time in microseconds. */
static int64_t micros(void)
{
	struct timespec t;

	clock_gettime(CLOCK_MONOTONIC, &t);
	return t.tv_sec * INT64_C(1000000) + t.tv_nsec / 1000;
}

/** Measure the microseconds to change a picture of 640x360 to 800x450. */
static int64_t measure(void)
{
	struct media_scaler *s = NULL;
	uint8_t *grey = malloc(640 * 360);
	uint32_t *out = NULL;
	int64_t best = INT64_MAX, start;
	int i;
	const struct media_planes in = {
		.p = { grey, grey, grey }, .stride = { 640, 320, 320 },
		.w = 640, .h = 360
	};

	if (grey != NULL && posix_memalign((void **) &out, 16,
			800 * 450 * 4) == 0) {
		memset(grey, 128, 640 * 360);
		for (i = 0; i < 4; i++) {
			start = micros();
			media_scale(&s, &in, out, 800, 450);
			best = min(best, micros() - start);
		}
	}
	media_scaler_destroy(s);
	free(out);
	free(grey);
	return best;
}

/* exported function documented in html/media_scale.h */
int media_scale_lines(void)
{
	static int lines;
	int64_t time;

	if (lines == 0) {
		time = measure();
		lines = time < 5000 ? 480 : time < 8000 ? 360 :
				time < 14000 ? 240 : 144;
		NSLOG(netsurf, INFO, "picture in %d us, videos to %d lines",
				(int) time, lines);
	}
	return lines;
}

/* exported function documented in html/media_scale.h */
void media_scaler_destroy(struct media_scaler *s)
{
	if (s != NULL)
		free(s->row);
	free(s);
}

/** Set the numbers for the colours of a picture. */
static void set_colours(struct media_row *row, bool hd, bool full)
{
	static const double factors[2][5] = {
		{ 1, 1.402, 0.344136, 0.714136, 1.772 },
		{ 1, 1.5748, 0.187324, 0.468124, 1.8556 }
	};
	int i, k;

	for (k = 0; k < PART; k++) {
		row->black[k] = full ? 0 : 16;
		for (i = 0; i < 5; i++)
			row->factor[i][k] = factors[hd][i] * 8192 * (full ? 1 :
					i == 0 ? 255. / 219 : 255. / 224) + 0.5;
	}
}

/** Get a row of a picture with its new width, or the row itself. */
static const uint8_t *wide_row(struct wide_row *wide, const uint8_t *in, int y,
		const struct step *steps, int count, bool same)
{
	if (same)
		return in;
	if (wide->y != y)
		media_row_stretch(wide->p, in, steps, count);
	wide->y = y;
	return wide->p;
}

/** Get a row of the brightness, from one of the two that are kept. */
static const uint8_t *luma_row(struct media_scaler *s,
		const struct media_planes *in, int y)
{
	return wide_row(&s->wide[y & 1], in->p[0] + (ptrdiff_t) y *
			in->stride[0], y, s->luma, round_up(s->w),
			s->w == in->w && in->stride[0] >= round_up(s->w));
}

/* exported function documented in html/media_scale.h */
bool media_scale(struct media_scaler **scaler, const struct media_planes *in,
		uint32_t *out, int w, int h)
{
	struct media_scaler *s = *scaler;
	int i, k, y, at, weight, count = round_up(w);
	uint32_t *row;

	if (s == NULL || s->from_w != in->w || s->w != w) {
		media_scaler_destroy(s);
		s = *scaler = create(in->w, w);
		if (s == NULL)
			return false;
	}
	set_colours(s->row, in->hd, in->full);
	for (i = 0; i < 4; i++)
		s->wide[i].y = -1;
	for (y = 0; y < h; y++) {
		at = find_place(y, in->h, h, &weight);
		if (weight == 128) {
			at++;
			weight = 0;
		}
		s->row->from[0] = s->row->from[1] = luma_row(s, in, at);
		if (weight > 0)
			s->row->from[1] = luma_row(s, in, at + 1);
		for (k = 0; k < PART; k++)
			s->row->weight[k] = weight;
		at = min((int64_t) y * in->h / h, in->h - 1) / 2;
		for (i = 1; i < 3; i++)
			s->row->from[i + 1] = wide_row(&s->wide[i + 1],
					in->p[i] + (ptrdiff_t) at *
					in->stride[i], at, s->chroma,
					count / 2, w == in->w &&
					in->stride[i] >= count / 2);
		row = out + (size_t) y * w;
		if (w % 4 == 0 && (size_t) y * w + count <= (size_t) h * w) {
			media_row_rgb(row, s->row, count);
			continue;
		}
		media_row_rgb(s->spare, s->row, count);
		memcpy(row, s->spare, (size_t) w * 4);
	}

	return true;
}
