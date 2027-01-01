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
 * Implementation of the player for video and audio elements.
 *
 * Each player has one thread. It decodes the next samples, gives the sound to
 * the output and keeps a few pictures ready. The main thread shows a picture
 * when its time has come. The clock follows the sound that is heard.
 */

#include <errno.h>
#include <pthread.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include <dom/dom.h>
#include <dom/core/script.h>
#include <libavcodec/avcodec.h>
#include <libswresample/swresample.h>

#include "utils/corestrings.h"
#include "utils/utils.h"
#include "netsurf/bitmap.h"
#include "netsurf/content.h"
#include "netsurf/misc.h"
#include "desktop/gui_internal.h"

#include "html/box.h"
#include "html/box_construct.h"
#include "html/media.h"
#include "html/media_file.h"
#include "html/media_scale.h"
#include "html/media_sound.h"
#include "html/private.h"
#include "html/rebuild.h"

/** Pictures that wait for their time */
#define PICTURES 4

/** Largest sides of a picture on the screen */
#define SIDE_MAX 2048

/** Part of a second of sound that is decoded in advance */
#define SOUND_PART 2

/** Gap between samples that is still played, in microseconds */
#define GAP 120000

/** Difference between the clock and the sound that is corrected at once */
#define JUMP 60000

/** How late a picture is when the decoder starts to leave some out */
#define LATE 80000

/** Samples that a decoder can take before it gives the picture of the first */
#define REORDER 32

/** Size of the stack of the thread */
#define STACK (1024 * 1024)

/** Samples of one kind in the order of decoding */
struct samples {
	struct media_sample **s;
	int count, room;
	int next;		/**< the next one to decode */
	int source;		/**< where they come from, or -1 */
	bool again;		/**< the next one does not follow the last */
	int64_t *range;		/**< start and end of each part without a gap */
	int ranges;		/**< count of these parts, -1 if not known */
};

/** A decoder for one kind of samples */
struct decoder {
	AVCodecContext *context;
	struct media_format *format;	/**< what it was opened for */
	bool drained;		/**< it was told that there is no more */
};

/** A picture with its time */
struct picture {
	int64_t pts;
	int w, h;
	uint32_t *p;
};

/** A source of samples */
struct source {
	struct media_reader *reader;
	int64_t shift;
	bool filled[MEDIA_KINDS];	/**< samples came since the last reset */
	int64_t last[MEDIA_KINDS];	/**< place of the last of them */
};

/** The player of an element */
struct media {
	struct dom_node *node;
	struct html_content *c;	/**< only to compare */
	struct media *next;
	pthread_t thread;
	pthread_mutex_t lock;	/**< for all that follows */
	pthread_cond_t wake;
	bool quit;

	struct source sources[MEDIA_SOURCES];
	struct samples samples[MEDIA_KINDS];
	size_t size[MEDIA_KINDS];
	bool changed;		/**< the limit has to be found again */
	bool finished;

	bool playing;
	double rate, volume;
	bool moving;		/**< the clock moves */
	int64_t base, since;	/**< time of the media at a time of the clock */
	int64_t limit;		/**< there are samples up to this time */
	bool ended;
	unsigned int seeks;	/**< changes with each jump */

	struct picture pictures[PICTURES];
	int first, count;
	int want_w, want_h;	/**< size on the screen, or 0 */
	bool showed;		/**< a picture was shown since the last jump */
	unsigned int shown, dropped;

	struct media_sound sound;
	bool sounding;		/**< the output is open */
	int16_t *pcm;		/**< decoded sound */
	int pcm_count, pcm_room;	/**< in samples */
	int64_t pcm_pts;

	/* only for the main thread */
	struct bitmap *bitmap;
	int w, h;		/**< size of the bitmap */
	struct rect place;	/**< where the picture was on the screen */
	bool see_below;		/**< it does not hide what is below */
	bool planned;
};

/** All players */
static struct media *players;

/** Get the player of an element, or NULL. */
static struct media *media_of(dom_node *n)
{
	void *found = NULL;

	if (n == NULL || dom_node_get_user_data(n,
			corestring_dom___ns_key_media_node_data, &found) !=
			DOM_NO_ERR)
		return NULL;
	return found;
}

/* The clock. All of this needs the lock. */

/** Get the place in the media. */
static int64_t place_of(const struct media *m)
{
	int64_t t = m->base;

	if (m->moving)
		t += (media_now() - m->since) * m->rate;
	return m->moving ? min(t, max(m->limit, m->base)) : t;
}

/** Set the place in the media. */
static void set_place(struct media *m, int64_t t)
{
	m->base = t;
	m->since = media_now();
}

/** Start or stop the clock. */
static void set_moving(struct media *m, bool moving)
{
	if (m->moving == moving)
		return;
	set_place(m, place_of(m));
	m->moving = moving;
}

/** Find the end of the samples of a kind around a time, or -1. */
static int64_t find_end(const struct samples *l, int64_t t)
{
	int64_t from = 0, end = 0;
	int i;

	for (i = 0; i < l->count; i++) {
		const struct media_sample *s = l->s[i];

		if (i == 0 || s->dts > l->s[i - 1]->dts +
				l->s[i - 1]->length + GAP) {
			if (i > 0 && t >= from - GAP && t < end)
				return end;
			from = s->pts;
			end = s->pts + s->length;
		}
		from = min(from, s->pts);
		end = max(end, s->pts + s->length);
	}
	return l->count > 0 && t >= from - GAP && t < end ? end : -1;
}

/** Find how far the media can be played from here. */
static void find_limit(struct media *m)
{
	int64_t now = place_of(m), end, last = 0;
	const struct media_sample *s;
	int i;

	m->limit = INT64_MAX;
	for (i = 0; i < MEDIA_KINDS; i++) {
		if (m->samples[i].source < 0)
			continue;
		end = find_end(&m->samples[i], now);
		last = max(last, end);
		if (end < 0 && m->finished && m->samples[i].count > 0 && now >=
				m->samples[i].s[m->samples[i].count - 1]->pts)
			continue;
		m->limit = min(m->limit, end);
	}
	if (m->limit == INT64_MAX)
		m->limit = -1;
	if (m->finished == false || m->limit < 0)
		return;
	for (i = 0; i < MEDIA_KINDS; i++) {
		if (m->samples[i].count == 0)
			continue;
		s = m->samples[i].s[m->samples[i].count - 1];
		if (last < s->pts + s->length - 1000000)
			return;
	}
	m->limit = last;
}

/** Forget the pictures that wait. Needs the lock. */
static void drop_pictures(struct media *m)
{
	while (m->count > 0) {
		av_freep(&m->pictures[m->first].p);
		m->first = (m->first + 1) % PICTURES;
		m->count--;
	}
}

/* Samples. All of this needs the lock. */

/** Remove the samples from one place up to another. */
static void cut_samples(struct media *m, enum media_kind kind, int from, int to)
{
	struct samples *l = &m->samples[kind];
	int i;

	if (to <= from)
		return;
	for (i = from; i < to; i++) {
		m->size[kind] -= l->s[i]->size;
		media_sample_free(l->s[i]);
	}
	memmove(l->s + from, l->s + to, (l->count - to) * sizeof(*l->s));
	l->count -= to - from;
	l->ranges = -1;
	if (l->next >= to)
		l->next -= to - from;
	else if (l->next > from)
		l->next = from;
	m->changed = true;
}

/** Find the first sample at a time or later in the order of decoding. */
static int find_sample(const struct samples *l, int64_t dts)
{
	int low = 0, high = l->count, i;

	while (low < high) {
		i = (low + high) / 2;
		if (l->s[i]->dts < dts)
			low = i + 1;
		else
			high = i;
	}
	return low;
}

/** Find the end of the pictures that need the one at a place. */
static int find_key(const struct samples *l, int i)
{
	while (i < l->count && l->s[i]->key == false)
		i++;
	return i;
}

/** Where samples go */
struct target {
	struct media *m;
	unsigned int source;
};

/** Take a sample from the reader. */
static void take_sample(void *pw, struct media_sample *s)
{
	const struct target *t = pw;
	struct media *m = t->m;
	struct source *source = &m->sources[t->source];
	enum media_kind kind = s->format->kind;
	struct samples *l = &m->samples[kind];
	struct media_sample **more;
	int at, end, room;
	bool behind;

	s->pts += source->shift;
	s->dts += source->shift;
	if ((l->source >= 0 && l->source != (int) t->source) || s->pts +
			s->length <= 0 || (source->filled[kind] == false &&
			s->key == false)) {
		media_sample_free(s);
		return;
	}
	l->source = t->source;
	if (l->count == l->room) {
		room = max(256, l->room * 2);
		more = realloc(l->s, room * sizeof(*more));
		if (more == NULL) {
			media_sample_free(s);
			return;
		}
		l->s = more;
		l->room = room;
	}
	at = find_sample(l, source->filled[kind] && source->last[kind] <
			s->dts && s->dts - source->last[kind] < GAP * 8 ?
			source->last[kind] + 1 : s->dts);
	end = find_sample(l, s->dts + max(s->length, 1));
	if (end > at)
		end = find_key(l, end);
	behind = at < l->next && l->next <= end;
	if (end > at)
		cut_samples(m, kind, at, end);
	memmove(l->s + at + 1, l->s + at, (l->count - at) * sizeof(*l->s));
	l->s[at] = s;
	l->count++;
	l->ranges = -1;
	if (behind) {
		l->next = at;
		while (l->next > 0 && l->s[l->next]->key == false)
			l->next--;
		l->again = true;
	} else if (l->next > at) {
		l->next++;
	}
	m->size[kind] += s->size;
	source->filled[kind] = true;
	source->last[kind] = s->dts;
	m->changed = true;
}

/** Find the picture that is still on the screen when the one at a place comes
 * after a time. Gives the same place if there is none. */
static int find_shown(const struct samples *l, int at, int64_t t)
{
	int64_t last = INT64_MIN;
	int i, found = at;

	if (at >= l->count || l->s[at]->pts <= t)
		return at;
	for (i = at - 1; i >= max(at - REORDER, 0) && l->s[i + 1]->dts <=
			l->s[i]->dts + l->s[i]->length + GAP; i--) {
		if (l->s[i]->pts <= t && l->s[i]->pts > last) {
			last = l->s[i]->pts;
			found = i;
		}
	}
	return found;
}

/** Set the next samples to decode for a time. */
static void aim(struct media *m, int64_t t)
{
	struct samples *l;
	int i, kind;

	for (kind = 0; kind < MEDIA_KINDS; kind++) {
		l = &m->samples[kind];
		l->next = l->count;
		for (i = 0; i < l->count; i++) {
			if (l->s[i]->key)
				l->next = i;
			if (l->s[i]->pts + l->s[i]->length > t &&
					l->next < l->count)
				break;
		}
		if (i == l->count)
			l->next = l->count;
		if (kind != MEDIA_VIDEO)
			continue;
		i = find_shown(l, i, t);
		if (i >= l->next)
			continue;
		while (i > 0 && l->s[i]->key == false)
			i--;
		l->next = i;
	}
}

/* The thread */

/** What only the thread uses */
struct worker {
	struct decoder decoders[MEDIA_KINDS];
	AVPacket *packet;
	AVFrame *frame;
	struct media_scaler *scaler;
	struct SwrContext *mixer;
	int mixer_rate, mixer_format, mixer_channels;
	int64_t from[MEDIA_KINDS];	/**< what is earlier is left out */
	unsigned int seeks;
	int64_t last_dts[MEDIA_KINDS];	/**< to find jumps in the samples */
};

/** Close a decoder. Needs the lock. */
static void close_decoder(struct decoder *d)
{
	avcodec_free_context(&d->context);
	if (d->format != NULL)
		media_format_drop(d->format);
	d->format = NULL;
}

/** Open the closed decoder for a format. Needs no lock, it keeps the format. */
static bool open_decoder(struct decoder *d, struct media_format *f)
{
	const AVCodec *codec = avcodec_find_decoder(f->kind == MEDIA_VIDEO ?
			AV_CODEC_ID_H264 : AV_CODEC_ID_AAC);

	d->format = f;
	d->context = codec == NULL ? NULL : avcodec_alloc_context3(codec);
	if (d->context == NULL)
		return false;
	d->context->extradata = av_mallocz(f->size +
			AV_INPUT_BUFFER_PADDING_SIZE);
	if (d->context->extradata == NULL)
		return false;
	memcpy(d->context->extradata, f->data, f->size);
	d->context->extradata_size = f->size;
	d->context->thread_count = 1;
	d->context->flags2 |= AV_CODEC_FLAG2_FAST;
	if (f->kind == MEDIA_SOUND) {
		d->context->sample_rate = f->rate;
		av_channel_layout_default(&d->context->ch_layout, f->channels);
	}
	if (avcodec_open2(d->context, codec, NULL) < 0) {
		avcodec_free_context(&d->context);
		return false;
	}
	d->drained = false;
	return true;
}

/** Give the next sample of a kind to its decoder. Takes and returns the lock,
 * which it leaves while it works. False if there is none. */
static bool feed(struct media *m, struct worker *w, enum media_kind kind)
{
	struct samples *l = &m->samples[kind];
	struct decoder *d = &w->decoders[kind];
	struct media_format *format;
	struct media_sample *s;
	bool open, late, jump, again = l->again;
	int64_t behind;

	if (l->next >= l->count) {
		if (m->finished == false || d->drained || d->context == NULL ||
				l->count == 0)
			return false;
		d->drained = true;
		pthread_mutex_unlock(&m->lock);
		avcodec_send_packet(d->context, NULL);
		pthread_mutex_lock(&m->lock);
		return true;
	}
	s = l->s[l->next];
	if (again) {
		l->again = false;
		w->last_dts[kind] = INT64_MIN;
		behind = m->count == 0 ? 0 : m->pictures[(m->first + m->count -
				1) % PICTURES].pts + 1;
		w->from[kind] = max(w->from[kind], max(place_of(m), behind));
	}
	jump = s->dts > w->last_dts[kind] + GAP * 8 ||
			s->dts < w->last_dts[kind];
	if (jump && w->last_dts[kind] != INT64_MIN) {
		if (s->dts > place_of(m) + GAP * 8 && s->dts >
				w->last_dts[kind])
			return false;
		l->next = find_key(l, l->next);
		w->last_dts[kind] = INT64_MIN;
		return l->next < l->count;
	}
	if (av_new_packet(w->packet, s->size) < 0)
		return false;
	memcpy(w->packet->data, s->data, s->size);
	w->packet->pts = s->pts;
	w->packet->dts = s->dts;
	w->last_dts[kind] = s->dts;
	format = s->format;
	open = d->format == format;
	if (open == false) {
		close_decoder(d);
		format->users++;
	}
	l->next++;
	behind = place_of(m) - s->pts;
	late = m->moving && kind == MEDIA_VIDEO && s->pts > w->from[kind] &&
			behind > LATE;
	pthread_mutex_unlock(&m->lock);

	if (open == false)
		open_decoder(d, format);
	open = d->context != NULL;
	if (open && (d->drained || again)) {
		avcodec_flush_buffers(d->context);
		d->drained = false;
	}
	if (open) {
		d->context->skip_frame = late ? AVDISCARD_NONREF :
				AVDISCARD_DEFAULT;
		d->context->skip_loop_filter = late ? AVDISCARD_ALL :
				AVDISCARD_DEFAULT;
		avcodec_send_packet(d->context, w->packet);
	}
	av_packet_unref(w->packet);

	pthread_mutex_lock(&m->lock);
	return true;
}

/** Get the size that a picture is made for. */
static void get_size(const struct media *m, const AVFrame *f, int *w, int *h)
{
	double ratio = f->sample_aspect_ratio.num > 0 &&
			f->sample_aspect_ratio.den > 0 ? av_q2d(
			f->sample_aspect_ratio) : 1;
	double own = f->width * ratio;

	*w = own + 0.5;
	*h = f->height;
	if (m->want_w > 0 && m->want_h > 0) {
		*w = m->want_w;
		*h = m->want_h;
	}
	*w = min(max(*w, 2), SIDE_MAX);
	*h = min(max(*h, 2), SIDE_MAX);
}

/** Make a picture for the screen from what the decoder gave. */
static bool make_picture(struct worker *w, struct picture *p, int width,
		int height)
{
	const AVFrame *f = w->frame;
	struct media_planes in = { .w = f->width, .h = f->height };
	int i;

	if (f->format != AV_PIX_FMT_YUV420P && f->format != AV_PIX_FMT_YUVJ420P)
		return false;
	for (i = 0; i < 3; i++) {
		in.p[i] = f->data[i];
		in.stride[i] = f->linesize[i];
	}
	in.full = f->color_range == AVCOL_RANGE_JPEG;
	in.hd = f->colorspace == AVCOL_SPC_BT709 || (f->colorspace ==
			AVCOL_SPC_UNSPECIFIED && f->height >= 720);
	p->p = av_malloc((size_t) width * height * 4 + 64);
	if (p->p == NULL)
		return false;
	if (!media_scale(&w->scaler, &in, (uint32_t *) p->p, width, height)) {
		av_free(p->p);
		p->p = NULL;
		return false;
	}
	p->w = width;
	p->h = height;
	p->pts = f->pts;
	return true;
}

/** Tell if there is a later picture than this one for a time. Needs the lock. */
static bool is_early(const struct samples *l, int64_t pts, int64_t time)
{
	int i;

	if (pts >= time)
		return false;
	for (i = max(l->next - REORDER, 0); i < l->count &&
			l->s[i]->dts <= time + GAP; i++)
		if (l->s[i]->pts > pts && l->s[i]->pts <= time + 1000)
			return true;
	return false;
}

/** Take a picture from the decoder. Needs the lock like feed(). */
static bool take_picture(struct media *m, struct worker *w)
{
	struct decoder *d = &w->decoders[MEDIA_VIDEO];
	struct picture p = { .p = NULL };
	unsigned int seeks = m->seeks;
	int width, height, result;
	int64_t now;
	bool early;

	if (d->context == NULL)
		return false;
	pthread_mutex_unlock(&m->lock);
	result = avcodec_receive_frame(d->context, w->frame);
	pthread_mutex_lock(&m->lock);
	if (result < 0)
		return false;
	now = place_of(m);
	early = is_early(&m->samples[MEDIA_VIDEO], w->frame->pts,
			w->from[MEDIA_VIDEO]);
	if (early || (m->moving && m->showed &&
			w->frame->pts < now - LATE && m->dropped % 8 != 7)) {
		if (early == false)
			m->dropped++;
		av_frame_unref(w->frame);
		return true;
	}
	get_size(m, w->frame, &width, &height);
	pthread_mutex_unlock(&m->lock);
	make_picture(w, &p, width, height);
	av_frame_unref(w->frame);
	pthread_mutex_lock(&m->lock);
	if (p.p == NULL || seeks != m->seeks || m->count == PICTURES) {
		av_free(p.p);
		return true;
	}
	m->pictures[(m->first + m->count++) % PICTURES] = p;
	return true;
}

/** Change the sound from the decoder to two channels of 16 bits. Returns the
 * number of samples, which replace those in the worker's frame. */
static int mix(struct worker *w, int16_t *out, int room)
{
	const AVFrame *f = w->frame;
	AVChannelLayout stereo = AV_CHANNEL_LAYOUT_STEREO;
	uint8_t *to[1] = { (uint8_t *) out };

	if (w->mixer == NULL || w->mixer_rate != f->sample_rate ||
			w->mixer_format != f->format || w->mixer_channels !=
			f->ch_layout.nb_channels) {
		swr_free(&w->mixer);
		if (swr_alloc_set_opts2(&w->mixer, &stereo, AV_SAMPLE_FMT_S16,
				f->sample_rate, &f->ch_layout, f->format,
				f->sample_rate, 0, NULL) < 0 ||
				swr_init(w->mixer) < 0) {
			swr_free(&w->mixer);
			return 0;
		}
		w->mixer_rate = f->sample_rate;
		w->mixer_format = f->format;
		w->mixer_channels = f->ch_layout.nb_channels;
	}
	return max(0, swr_convert(w->mixer, to, room, (const uint8_t **)
			f->extended_data, f->nb_samples));
}

/** Take sound from the decoder. Needs the lock like feed(). */
static bool take_sound(struct media *m, struct worker *w)
{
	struct decoder *d = &w->decoders[MEDIA_SOUND];
	unsigned int seeks = m->seeks;
	int count = 0, cut, room, result, rate;
	int16_t *p, *more;
	int64_t pts;

	if (d->context == NULL)
		return false;
	pthread_mutex_unlock(&m->lock);
	result = avcodec_receive_frame(d->context, w->frame);
	p = result < 0 ? NULL : malloc((size_t) w->frame->nb_samples * 4 + 64);
	if (p != NULL)
		count = mix(w, p, w->frame->nb_samples);
	rate = w->frame->sample_rate;
	pts = w->frame->pts;
	av_frame_unref(w->frame);
	pthread_mutex_lock(&m->lock);
	if (p == NULL || rate <= 0 || seeks != m->seeks) {
		free(p);
		return result >= 0;
	}
	if (m->sounding && m->sound.rate != rate) {
		media_sound_close(&m->sound);
		m->sounding = false;
		m->pcm_count = 0;
	}
	if (m->sounding == false) {
		media_sound_open(&m->sound, rate);
		m->sounding = true;
	}
	cut = pts >= w->from[MEDIA_SOUND] ? 0 : min((w->from[MEDIA_SOUND] - pts) *
			rate / 1000000, count);
	count -= cut;
	pts += (int64_t) cut * 1000000 / rate;
	room = m->pcm_count + count;
	if (room > m->pcm_room) {
		more = realloc(m->pcm, (size_t) room * 4);
		if (more == NULL) {
			free(p);
			return true;
		}
		m->pcm = more;
		m->pcm_room = room;
	}
	if (m->pcm_count == 0)
		m->pcm_pts = pts;
	memcpy(m->pcm + (size_t) m->pcm_count * 2, p + (size_t) cut * 2,
			(size_t) count * 4);
	m->pcm_count += count;
	free(p);
	return true;
}

/** Write decoded sound to the output and set the clock by it. */
static void play_sound(struct media *m)
{
	int16_t part[2048];
	int64_t heard, now;
	int count, i, volume = m->volume * 256 + 0.5, waiting;

	while (m->pcm_count > 0) {
		count = min(m->pcm_count, (int) NOF_ELEMENTS(part) / 2);
		if (m->rate != 1) {
			now = place_of(m);
			count = (now - m->pcm_pts) * m->sound.rate / 1000000;
			count = min(count, m->pcm_count);
			if (count <= 0)
				break;
		} else {
			for (i = 0; i < count * 2; i++)
				part[i] = m->pcm[i] * volume / 256;
			count = media_sound_write(&m->sound, part, count);
			if (count <= 0)
				break;
		}
		m->pcm_count -= count;
		m->pcm_pts += (int64_t) count * 1000000 / m->sound.rate;
		memmove(m->pcm, m->pcm + (size_t) count * 2,
				(size_t) m->pcm_count * 4);
	}
	if (m->rate != 1)
		return;
	waiting = media_sound_waiting(&m->sound);
	if (waiting == 0)
		return;
	now = place_of(m);
	heard = m->pcm_pts - (int64_t) waiting * 1000000 / m->sound.rate;
	if (heard > now + JUMP || heard < now - JUMP)
		set_place(m, max(heard, 0));
	else
		set_place(m, now + (heard - now) / 16);
}

/** Tell if there is more of a kind to decode. */
static bool has_more(const struct media *m, const struct worker *w,
		enum media_kind kind)
{
	const struct samples *l = &m->samples[kind];

	return l->next < l->count || (m->finished && l->count > 0 &&
			w->decoders[kind].context != NULL &&
			w->decoders[kind].drained == false);
}

/** Start or stop the clock for what is ready. */
static void run_clock(struct media *m, const struct worker *w)
{
	const struct samples *sound = &m->samples[MEDIA_SOUND];
	int64_t now;
	bool ready;

	if (m->changed) {
		m->changed = false;
		find_limit(m);
	}
	now = place_of(m);
	if (m->moving && now >= m->limit) {
		set_moving(m, false);
		m->changed = true;
		if (m->finished && m->limit >= 0) {
			m->ended = true;
			m->playing = false;
		}
		return;
	}
	if (m->playing == false) {
		if (m->moving && m->sounding)
			media_sound_reset(&m->sound);
		set_moving(m, false);
		return;
	}
	if (m->moving)
		return;
	ready = m->limit > now + 1000 && (m->finished || m->limit > now +
			200000) && (m->count > 0 || has_more(m, w,
			MEDIA_VIDEO) == false) && (sound->source < 0 ||
			has_more(m, w, MEDIA_SOUND) == false ||
			(m->sounding && m->pcm_count > m->sound.rate / 5));
	if (ready)
		set_moving(m, true);
}

/** Decode the last picture after a jump to the end. Needs the lock. */
static void aim_at_last(struct media *m, struct worker *w)
{
	struct samples *l = &m->samples[MEDIA_VIDEO];
	int64_t last = INT64_MIN;
	int i;

	if (m->finished == false || l->next < l->count)
		return;
	for (i = l->count - 1; i >= 0; i--) {
		last = max(last, l->s[i]->pts);
		if (l->s[i]->key) {
			l->next = i;
			w->from[MEDIA_VIDEO] = min(m->base, last);
			return;
		}
	}
}

/** Forget what was decoded, for a jump. */
static void start_again(struct media *m, struct worker *w)
{
	int kind;

	w->seeks = m->seeks;
	for (kind = 0; kind < MEDIA_KINDS; kind++) {
		w->from[kind] = m->base;
		m->samples[kind].again = false;
		w->last_dts[kind] = INT64_MIN;
		if (w->decoders[kind].context != NULL)
			avcodec_flush_buffers(w->decoders[kind].context);
		w->decoders[kind].drained = false;
	}
	drop_pictures(m);
	m->pcm_count = 0;
	if (m->sounding)
		media_sound_reset(&m->sound);
	aim(m, m->base);
	aim_at_last(m, w);
}

/** Wait for a change, but not longer than some milliseconds. */
static void rest(struct media *m, int ms)
{
	struct timespec t;

	clock_gettime(CLOCK_MONOTONIC, &t);
	t.tv_nsec += ms * 1000000L;
	t.tv_sec += t.tv_nsec / 1000000000;
	t.tv_nsec %= 1000000000;
	pthread_cond_timedwait(&m->wake, &m->lock, &t);
}

/** Decode and play until the element is gone. */
static void *work(void *pw)
{
	struct media *m = pw;
	struct worker w = { .packet = av_packet_alloc(),
			.frame = av_frame_alloc(), .seeks = 1 };
	bool busy;
	int kind;

	av_log_set_level(AV_LOG_QUIET);
	pthread_mutex_lock(&m->lock);
	while (m->quit == false && w.packet != NULL && w.frame != NULL) {
		if (w.seeks != m->seeks)
			start_again(m, &w);
		run_clock(m, &w);
		if (m->moving && m->sounding)
			play_sound(m);
		busy = false;
		if (m->sounding == false || m->pcm_count < m->sound.rate /
				SOUND_PART)
			busy = take_sound(m, &w) || feed(m, &w, MEDIA_SOUND);
		if (m->quit == false && w.seeks == m->seeks &&
				m->count < PICTURES)
			busy |= take_picture(m, &w) || feed(m, &w,
					MEDIA_VIDEO);
		if (busy || m->quit || w.seeks != m->seeks)
			continue;
		if (m->playing)
			rest(m, 10);
		else
			pthread_cond_wait(&m->wake, &m->lock);
	}
	if (m->sounding)
		media_sound_close(&m->sound);
	for (kind = 0; kind < MEDIA_KINDS; kind++)
		close_decoder(&w.decoders[kind]);
	pthread_mutex_unlock(&m->lock);
	av_packet_free(&w.packet);
	av_frame_free(&w.frame);
	media_scaler_destroy(w.scaler);
	swr_free(&w.mixer);
	return NULL;
}

/* The main thread */

/** Get the page of a player if its element has a box, or NULL. */
static html_content *page_of(struct media *m)
{
	void *c = NULL;
	dom_document *document = NULL;

	if (dom_node_get_owner_document(m->node, &document) != DOM_NO_ERR ||
			document == NULL)
		return NULL;
	dom_node_get_user_data(document,
			corestring_dom___ns_key_html_content_data, &c);
	dom_node_unref(document);
	return c;
}

/** Copy a picture to the bitmap. */
static bool fill_bitmap(struct media *m, const struct picture *p)
{
	uint8_t *to;
	size_t stride;
	int y;

	if (m->bitmap == NULL || m->w != p->w || m->h != p->h) {
		if (m->bitmap != NULL)
			guit->bitmap->destroy(m->bitmap);
		m->bitmap = guit->bitmap->create(p->w, p->h, BITMAP_OPAQUE);
		m->w = p->w;
		m->h = p->h;
	}
	if (m->bitmap == NULL)
		return false;
	to = guit->bitmap->get_buffer(m->bitmap);
	stride = guit->bitmap->get_rowstride(m->bitmap);
	for (y = 0; y < p->h; y++)
		memcpy(to + y * stride, p->p + (size_t) y * p->w,
				(size_t) p->w * 4);
	guit->bitmap->modified(m->bitmap);
	return true;
}

/** Show the picture whose time has come, and plan the next one. */
static void show(void *pw)
{
	struct media *m = pw;
	struct picture p = { .p = NULL };
	html_content *c;
	struct box *box;
	int64_t now, wait = 40000;
	bool more;

	m->planned = false;
	pthread_mutex_lock(&m->lock);
	now = place_of(m);
	while (m->count > 0 && (m->showed == false ||
			m->pictures[m->first].pts <= now + 2000)) {
		if (p.p != NULL)
			m->dropped++;
		av_free(p.p);
		p = m->pictures[m->first];
		m->first = (m->first + 1) % PICTURES;
		m->count--;
		m->showed = true;
	}
	if (p.p != NULL)
		m->shown++;
	if (m->count > 0)
		wait = (m->pictures[m->first].pts - now) / max(m->rate, 0.1);
	else if (p.p == NULL && m->moving)
		wait = 10000;
	more = m->samples[MEDIA_VIDEO].source >= 0 && (m->playing ||
			m->showed == false);
	pthread_cond_signal(&m->wake);
	pthread_mutex_unlock(&m->lock);
	if (p.p != NULL && fill_bitmap(m, &p)) {
		c = page_of(m);
		box = box_for_node(m->node);
		if (c != NULL && box != NULL && c->had_initial_layout)
			html__redraw_a_box(c, box);
	}
	av_free(p.p);
	if (more)
		m->planned = guit->misc->schedule(min(max(wait / 1000, 1), 40),
				show, m) == NSERROR_OK;
}

/** Look for pictures soon. */
static void plan(struct media *m)
{
	if (m->planned == false)
		m->planned = guit->misc->schedule(0, show, m) == NSERROR_OK;
}

/** End a player. */
static void destroy(struct media *m)
{
	struct media **link = &players;
	int i;

	while (*link != m)
		link = &(*link)->next;
	*link = m->next;
	guit->misc->schedule(-1, show, m);
	pthread_mutex_lock(&m->lock);
	m->quit = true;
	pthread_cond_signal(&m->wake);
	pthread_mutex_unlock(&m->lock);
	pthread_join(m->thread, NULL);
	for (i = 0; i < MEDIA_KINDS; i++) {
		cut_samples(m, i, 0, m->samples[i].count);
		free(m->samples[i].s);
		free(m->samples[i].range);
	}
	for (i = 0; i < MEDIA_SOURCES; i++)
		media_reader_destroy(m->sources[i].reader);
	for (i = 0; i < m->count; i++)
		av_free(m->pictures[(m->first + i) % PICTURES].p);
	if (m->bitmap != NULL)
		guit->bitmap->destroy(m->bitmap);
	pthread_cond_destroy(&m->wake);
	pthread_mutex_destroy(&m->lock);
	free(m->pcm);
	free(m);
}

/** End a player with its element. */
static void on_node(dom_node_operation operation, dom_string *key, void *data,
		struct dom_node *src, struct dom_node *dst)
{
	if (operation == DOM_NODE_DELETED && data != NULL)
		destroy(data);
}

/** Get the player of an element and make it if needed. */
static struct media *need_media(dom_node *n)
{
	struct media *m = media_of(n);
	pthread_condattr_t clock;
	pthread_attr_t stack;
	void *old = NULL;
	int failed;

	if (m != NULL)
		return m;
	m = calloc(1, sizeof(*m));
	if (m == NULL)
		return NULL;
	m->node = n;
	m->rate = m->volume = 1;
	m->limit = -1;
	m->samples[0].source = m->samples[1].source = -1;
	m->c = page_of(m);
	pthread_mutex_init(&m->lock, NULL);
	pthread_condattr_init(&clock);
	pthread_condattr_setclock(&clock, CLOCK_MONOTONIC);
	pthread_cond_init(&m->wake, &clock);
	pthread_condattr_destroy(&clock);
	pthread_attr_init(&stack);
	pthread_attr_setstacksize(&stack, STACK);
	failed = pthread_create(&m->thread, &stack, work, m);
	pthread_attr_destroy(&stack);
	if (failed != 0) {
		free(m);
		return NULL;
	}
	m->next = players;
	players = m;
	if (dom_node_set_user_data(n, corestring_dom___ns_key_media_node_data,
			m, on_node, &old) != DOM_NO_ERR) {
		destroy(m);
		return NULL;
	}
	return m;
}

/* exported function documented in html/media.h */
bool html_media_add(dom_node *n, unsigned int source, const uint8_t *p,
		size_t size, int64_t shift)
{
	struct media *m = need_media(n);
	struct target target = { m, source };
	const struct media_format *f;
	struct source *s;
	int w = 0;
	bool ok;

	if (m == NULL || source >= MEDIA_SOURCES)
		return false;
	s = &m->sources[source];
	pthread_mutex_lock(&m->lock);
	if (s->reader == NULL)
		s->reader = media_reader_create();
	f = s->reader == NULL ? NULL : media_reader_format(s->reader,
			MEDIA_VIDEO);
	if (f != NULL)
		w = f->w;
	s->shift = shift;
	ok = s->reader != NULL && media_reader_add(s->reader, p, size,
			take_sample, &target);
	f = s->reader == NULL ? NULL : media_reader_format(s->reader,
			MEDIA_VIDEO);
	pthread_cond_signal(&m->wake);
	pthread_mutex_unlock(&m->lock);
	if (f != NULL && f->w != w && page_of(m) != NULL) {
		dom_script_change(n);
		html_dirty(page_of(m));
	}
	plan(m);
	return ok;
}

/* exported function documented in html/media.h */
void html_media_restart(dom_node *n, unsigned int source)
{
	struct media *m = media_of(n);
	struct source *s;

	if (m == NULL || source >= MEDIA_SOURCES)
		return;
	s = &m->sources[source];
	pthread_mutex_lock(&m->lock);
	if (s->reader != NULL)
		media_reader_reset(s->reader);
	s->filled[0] = s->filled[1] = false;
	pthread_mutex_unlock(&m->lock);
}

/* exported function documented in html/media.h */
bool html_media_source(dom_node *n, unsigned int source,
		struct media_source *out)
{
	struct media *m = media_of(n);
	const struct media_format *f;
	int i;

	memset(out, 0, sizeof(*out));
	out->length = -1;
	if (m == NULL || source >= MEDIA_SOURCES ||
			m->sources[source].reader == NULL)
		return false;
	pthread_mutex_lock(&m->lock);
	f = media_reader_format(m->sources[source].reader, MEDIA_VIDEO);
	if (f != NULL) {
		out->w = f->w;
		out->h = f->h;
	}
	f = media_reader_format(m->sources[source].reader, MEDIA_SOUND);
	if (f != NULL) {
		out->rate = f->rate;
		out->channels = f->channels;
	}
	out->length = media_reader_length(m->sources[source].reader);
	for (i = 0; i < MEDIA_KINDS; i++)
		if (m->samples[i].source == (int) source)
			out->size += m->size[i];
	pthread_mutex_unlock(&m->lock);
	return out->w > 0 || out->rate > 0;
}

/* exported function documented in html/media.h */
void html_media_remove(dom_node *n, unsigned int source, int64_t from,
		int64_t to)
{
	struct media *m = media_of(n);
	struct samples *l;
	int kind, i, end;

	if (m == NULL)
		return;
	pthread_mutex_lock(&m->lock);
	for (kind = 0; kind < MEDIA_KINDS; kind++) {
		l = &m->samples[kind];
		if (l->source != (int) source)
			continue;
		for (i = 0; i < l->count && l->s[i]->pts < from; i++)
			;
		for (end = i; end < l->count && l->s[end]->pts < to; end++)
			;
		if (end > i)
			cut_samples(m, kind, i, find_key(l, end));
	}
	pthread_cond_signal(&m->wake);
	pthread_mutex_unlock(&m->lock);
}

/* exported function documented in html/media.h */
void html_media_drop(dom_node *n, unsigned int source)
{
	struct media *m = media_of(n);
	int kind;

	if (m == NULL || source >= MEDIA_SOURCES)
		return;
	pthread_mutex_lock(&m->lock);
	for (kind = 0; kind < MEDIA_KINDS; kind++) {
		if (m->samples[kind].source != (int) source)
			continue;
		cut_samples(m, kind, 0, m->samples[kind].count);
		m->samples[kind].source = -1;
	}
	media_reader_destroy(m->sources[source].reader);
	memset(&m->sources[source], 0, sizeof(m->sources[source]));
	m->finished = false;
	m->changed = true;
	m->seeks++;
	drop_pictures(m);
	pthread_cond_signal(&m->wake);
	pthread_mutex_unlock(&m->lock);
}

/** Find the parts of the samples that have no gap. */
static void find_ranges(struct samples *l)
{
	const struct media_sample *s;
	int64_t *more, *r = l->range;
	int i, found = 0;

	for (i = 0; i < l->count; i++) {
		s = l->s[i];
		if (i == 0 || s->dts > l->s[i - 1]->dts +
				l->s[i - 1]->length + GAP) {
			if (found % 16 == 0) {
				more = realloc(l->range, (found + 16) * 2 *
						sizeof(*more));
				if (more == NULL)
					break;
				l->range = more;
			}
			r = l->range + found++ * 2;
			r[0] = max(s->pts, 0);
			r[1] = s->pts;
		}
		r[0] = max(0, min(r[0], s->pts));
		r[1] = max(r[1], s->pts + s->length);
	}
	l->ranges = found;
}

/* exported function documented in html/media.h */
int html_media_ranges(dom_node *n, unsigned int source, int64_t *out, int count)
{
	struct media *m = media_of(n);
	struct samples *l = NULL;
	int found = 0, kind;

	if (m == NULL)
		return 0;
	pthread_mutex_lock(&m->lock);
	for (kind = 0; kind < MEDIA_KINDS && l == NULL; kind++)
		if (m->samples[kind].source == (int) source)
			l = &m->samples[kind];
	if (l != NULL && l->count > 0) {
		if (l->ranges < 0)
			find_ranges(l);
		found = min(l->ranges, count);
		memcpy(out, l->range, found * 2 * sizeof(*out));
	}
	pthread_mutex_unlock(&m->lock);
	return found;
}

/* exported function documented in html/media.h */
void html_media_play(dom_node *n, bool play, double rate, double volume)
{
	struct media *m = need_media(n);

	if (m == NULL)
		return;
	pthread_mutex_lock(&m->lock);
	set_place(m, place_of(m));
	if (rate != m->rate && m->sounding)
		media_sound_reset(&m->sound);
	m->rate = rate;
	m->volume = volume;
	m->playing = play;
	if (play)
		m->ended = false;
	pthread_cond_signal(&m->wake);
	pthread_mutex_unlock(&m->lock);
	plan(m);
}

/* exported function documented in html/media.h */
void html_media_seek(dom_node *n, int64_t time)
{
	struct media *m = need_media(n);

	if (m == NULL)
		return;
	pthread_mutex_lock(&m->lock);
	set_moving(m, false);
	set_place(m, time);
	m->seeks++;
	drop_pictures(m);
	m->showed = m->ended = false;
	m->changed = true;
	pthread_cond_signal(&m->wake);
	pthread_mutex_unlock(&m->lock);
	plan(m);
}

/* exported function documented in html/media.h */
void html_media_finish(dom_node *n, bool finished)
{
	struct media *m = need_media(n);

	if (m == NULL)
		return;
	pthread_mutex_lock(&m->lock);
	m->finished = finished;
	m->changed = true;
	pthread_cond_signal(&m->wake);
	pthread_mutex_unlock(&m->lock);
}

/* exported function documented in html/media.h */
void html_media_state(dom_node *n, struct media_state *out)
{
	struct media *m = media_of(n);
	const struct samples *l;

	memset(out, 0, sizeof(*out));
	if (m == NULL)
		return;
	pthread_mutex_lock(&m->lock);
	l = &m->samples[MEDIA_VIDEO];
	out->time = place_of(m);
	out->ended = m->ended;
	out->waiting = m->playing && m->moving == false;
	out->ready = l->source < 0 || m->showed || m->count > 0;
	out->shown = m->shown;
	out->dropped = m->dropped;
	if (l->count > 0) {
		out->w = l->s[min(l->next, l->count - 1)]->format->w;
		out->h = l->s[min(l->next, l->count - 1)]->format->h;
	}
	pthread_mutex_unlock(&m->lock);
}

/* exported function documented in html/media.h */
struct bitmap *html_media_bitmap(dom_node *n)
{
	struct media *m = media_of(n);

	return m == NULL ? NULL : m->bitmap;
}

/* exported function documented in html/media.h */
void html_media_place(dom_node *n, const struct rect *r)
{
	struct media *m = media_of(n);

	if (m == NULL || memcmp(&m->place, r, sizeof(*r)) == 0)
		return;
	m->place = *r;
	m->see_below = false;
	pthread_mutex_lock(&m->lock);
	m->want_w = r->x1 - r->x0;
	m->want_h = r->y1 - r->y0;
	pthread_mutex_unlock(&m->lock);
}

/* exported function documented in html/media.h */
struct box *html_media_cover(const struct rect *area)
{
	const struct media *m;

	for (m = players; m != NULL; m = m->next)
		if (m->bitmap != NULL && m->see_below == false &&
				m->place.x0 <= area->x0 &&
				m->place.y0 <= area->y0 &&
				m->place.x1 >= area->x1 &&
				m->place.y1 >= area->y1)
			return box_for_node(m->node);
	return NULL;
}

/* exported function documented in html/media.h */
void html_media_show_below(dom_node *n)
{
	struct media *m = media_of(n);

	if (m != NULL)
		m->see_below = true;
}

/* exported function documented in html/media.h */
void html_media_close(html_content *c)
{
	struct media *m;

	for (m = players; m != NULL; m = m->next)
		if (m->c == c) {
			html_media_play(m->node, false, 1, 1);
			m->place = (struct rect) { 0 };
		}
}
