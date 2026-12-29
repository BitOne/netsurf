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
 * Implementation of the reader for MP4 files.
 *
 * A file is a list of boxes with a size and a name. The box "moov" tells what
 * is in the file. A file for streaming has the samples in pairs of "moof", which
 * is a table, and "mdat" with the bytes. Other files have one table in "moov".
 * Every size comes from the network, so each read checks its place.
 */

#include <stdlib.h>
#include <string.h>

#include "html/media_file.h"

/** Largest number of bytes that wait for the end of a box */
#define PENDING_MAX (96u * 1024 * 1024)

/** Largest sample */
#define SAMPLE_MAX (16u * 1024 * 1024)

/** Tracks that are looked at */
#define TRACKS_MAX 8

/** Name of a box as a number */
#define NAME(a, b, c, d) ((uint32_t)(a) << 24 | (b) << 16 | (c) << 8 | (d))

/** Bytes to read. A read behind the end gives 0 and sets bad. */
struct bytes {
	const uint8_t *p;
	size_t n;
	bool bad;
};

/** A track of the file */
struct track {
	uint32_t id;
	uint32_t scale;		/**< units of time in a second */
	uint32_t length, size, flags;	/**< for samples that do not tell */
	int64_t shift;		/**< time where the track starts */
	struct media_format *format;	/**< NULL if it is not played */
	struct bytes stbl;	/**< tables in "moov", used at once */
};

struct media_reader {
	uint8_t *data;
	size_t size, room;
	uint64_t offset;	/**< place of the data in the file */
	struct track tracks[TRACKS_MAX];
	int count;
	uint32_t scale;		/**< units of time in a second of the file */
	int64_t length;
	bool started;		/**< "moov" was read */
	bool whole;		/**< its tables have the samples */
};

/** What a caller of the reader wants to get */
struct taker {
	media_take take;
	void *pw;
};

/** Read a number of up to eight bytes. */
static uint64_t get(struct bytes *b, unsigned int count)
{
	uint64_t v = 0;

	if (b->n < count) {
		b->n = 0;
		b->bad = true;
		return 0;
	}
	b->n -= count;
	while (count-- > 0)
		v = v << 8 | *b->p++;
	return v;
}

/** Leave some bytes out. */
static void skip(struct bytes *b, size_t count)
{
	if (b->n < count) {
		b->n = 0;
		b->bad = true;
		return;
	}
	b->p += count;
	b->n -= count;
}

/** Take the next box from a list. False at the end. */
static bool next_box(struct bytes *b, uint32_t *name, struct bytes *content)
{
	uint64_t size;
	size_t head = 8;

	if (b->n < 8)
		return false;
	size = get(b, 4);
	*name = get(b, 4);
	if (size == 1) {
		size = get(b, 8);
		head = 16;
	} else if (size == 0) {
		size = b->n + head;
	}
	if (b->bad || size < head || size - head > b->n)
		return false;
	content->p = b->p;
	content->n = size - head;
	content->bad = false;
	skip(b, size - head);
	return true;
}

/** Find a box in a list. */
static bool find_box(struct bytes list, uint32_t wanted, struct bytes *content)
{
	uint32_t name;

	while (next_box(&list, &name, content))
		if (name == wanted)
			return true;
	return false;
}

/** Change units of time to microseconds. */
static int64_t to_time(int64_t v, uint32_t scale)
{
	return v / scale * 1000000 + v % scale * 1000000 / scale;
}

/* exported function documented in html/media_file.h */
void media_format_drop(struct media_format *f)
{
	if (f != NULL && --f->users == 0)
		free(f);
}

/* exported function documented in html/media_file.h */
void media_sample_free(struct media_sample *s)
{
	if (s == NULL)
		return;
	media_format_drop(s->format);
	free(s);
}

/** Make a format with settings for the decoder. */
static struct media_format *new_format(enum media_kind kind,
		const struct bytes *settings)
{
	struct media_format *f = calloc(1, sizeof(*f) + settings->n + 64);

	if (f == NULL)
		return NULL;
	f->users = 1;
	f->kind = kind;
	f->size = settings->n;
	memcpy(f->data, settings->p, settings->n);
	return f;
}

/** Read the length of a part of "esds". */
static size_t get_length(struct bytes *b)
{
	size_t n = 0;
	unsigned int i, v = 0x80;

	for (i = 0; i < 4 && (v & 0x80) != 0; i++) {
		v = get(b, 1);
		n = n << 7 | (v & 0x7f);
	}
	return n;
}

/** Find the settings of an AAC decoder in "esds". */
static bool read_esds(struct bytes b, struct bytes *settings)
{
	unsigned int flags, kind;

	skip(&b, 4);
	if (get(&b, 1) != 3)
		return false;
	get_length(&b);
	skip(&b, 2);
	flags = get(&b, 1);
	if ((flags & 0x80) != 0)
		skip(&b, 2);
	if ((flags & 0x40) != 0)
		skip(&b, get(&b, 1));
	if ((flags & 0x20) != 0)
		skip(&b, 2);
	if (get(&b, 1) != 4)
		return false;
	get_length(&b);
	kind = get(&b, 1);
	skip(&b, 12);
	if (kind != 0x40 || get(&b, 1) != 5)
		return false;
	settings->n = get_length(&b);
	settings->p = b.p;
	settings->bad = false;
	return b.bad == false && settings->n > 0 && settings->n <= b.n;
}

/** Read what kind of samples a track has. NULL if they cannot be played. */
static struct media_format *read_format(struct bytes stsd)
{
	struct media_format *f = NULL;
	struct bytes entry, settings;
	uint32_t name;
	int a, b;

	skip(&stsd, 8);
	if (next_box(&stsd, &name, &entry) == false)
		return NULL;
	if (name == NAME('a', 'v', 'c', '1') ||
			name == NAME('a', 'v', 'c', '3')) {
		skip(&entry, 24);
		a = get(&entry, 2);
		b = get(&entry, 2);
		skip(&entry, 50);
		if (entry.bad || a == 0 || b == 0 || find_box(entry,
				NAME('a', 'v', 'c', 'C'), &settings) == false)
			return NULL;
		f = new_format(MEDIA_VIDEO, &settings);
		if (f != NULL) {
			f->w = a;
			f->h = b;
		}
	} else if (name == NAME('m', 'p', '4', 'a')) {
		skip(&entry, 8);
		if (get(&entry, 2) != 0)
			return NULL;
		skip(&entry, 6);
		a = get(&entry, 2);
		skip(&entry, 6);
		b = get(&entry, 4) >> 16;
		if (entry.bad || find_box(entry, NAME('e', 's', 'd', 's'),
				&settings) == false ||
				read_esds(settings, &settings) == false)
			return NULL;
		f = new_format(MEDIA_SOUND, &settings);
		if (f != NULL) {
			f->channels = a;
			f->rate = b;
		}
	}
	return f;
}

/** Read where a track starts from its list of edits. */
static int64_t read_edits(struct bytes elst, uint32_t file_scale,
		uint32_t scale)
{
	bool wide = get(&elst, 1) == 1;
	int64_t shift = 0, length, start;
	uint32_t count;

	skip(&elst, 3);
	for (count = get(&elst, 4); count > 0 && elst.bad == false; count--) {
		length = get(&elst, wide ? 8 : 4);
		start = wide ? (int64_t) get(&elst, 8) :
				(int32_t) get(&elst, 4);
		skip(&elst, 4);
		if (elst.bad)
			return 0;
		if (start >= 0)
			return shift - to_time(start, scale);
		if (file_scale != 0)
			shift += to_time(length, file_scale);
	}
	return shift;
}

/** Read a track of "moov". */
static void read_track(struct media_reader *r, struct bytes trak)
{
	struct track *t = &r->tracks[r->count];
	struct bytes mdia, b, minf;
	unsigned int version;

	if (r->count == TRACKS_MAX || find_box(trak, NAME('t', 'k', 'h', 'd'),
			&b) == false)
		return;
	memset(t, 0, sizeof(*t));
	version = get(&b, 4) >> 24;
	skip(&b, version == 1 ? 16 : 8);
	t->id = get(&b, 4);
	if (b.bad || find_box(trak, NAME('m', 'd', 'i', 'a'), &mdia) == false ||
			find_box(mdia, NAME('m', 'd', 'h', 'd'), &b) == false)
		return;
	version = get(&b, 4) >> 24;
	skip(&b, version == 1 ? 16 : 8);
	t->scale = get(&b, 4);
	if (b.bad || t->scale == 0 || find_box(mdia,
			NAME('m', 'i', 'n', 'f'), &minf) == false ||
			find_box(minf, NAME('s', 't', 'b', 'l'), &t->stbl) ==
			false || find_box(t->stbl, NAME('s', 't', 's', 'd'),
			&b) == false)
		return;
	t->format = read_format(b);
	if (find_box(trak, NAME('e', 'd', 't', 's'), &b) &&
			find_box(b, NAME('e', 'l', 's', 't'), &b))
		t->shift = read_edits(b, r->scale, t->scale);
	r->count++;
}

/** Read what samples have if they do not tell. */
static void read_defaults(struct media_reader *r, struct bytes trex)
{
	uint32_t id;
	int i;

	skip(&trex, 4);
	id = get(&trex, 4);
	skip(&trex, 4);
	for (i = 0; i < r->count; i++) {
		if (r->tracks[i].id != id)
			continue;
		r->tracks[i].length = get(&trex, 4);
		r->tracks[i].size = get(&trex, 4);
		r->tracks[i].flags = get(&trex, 4);
	}
}

/** Forget the tracks. */
static void drop_tracks(struct media_reader *r)
{
	while (r->count > 0)
		media_format_drop(r->tracks[--r->count].format);
	r->started = false;
}

/** Read the start of the file. */
static bool read_start(struct media_reader *r, struct bytes moov)
{
	struct bytes b, list = moov;
	uint32_t name;
	bool wide;
	int i;

	drop_tracks(r);
	r->scale = 0;
	r->length = -1;
	r->whole = true;
	if (find_box(moov, NAME('m', 'v', 'h', 'd'), &b)) {
		wide = get(&b, 4) >> 24 == 1;
		skip(&b, wide ? 16 : 8);
		r->scale = get(&b, 4);
		r->length = get(&b, wide ? 8 : 4);
		if (b.bad || r->scale == 0 || r->length <= 0 || r->length ==
				(wide ? INT64_MAX : (int64_t) UINT32_MAX))
			r->length = -1;
		else
			r->length = to_time(r->length, r->scale);
	}
	while (next_box(&list, &name, &b))
		if (name == NAME('t', 'r', 'a', 'k'))
			read_track(r, b);
	if (find_box(moov, NAME('m', 'v', 'e', 'x'), &list)) {
		r->whole = false;
		if (r->length < 0 && r->scale != 0 && find_box(list,
				NAME('m', 'e', 'h', 'd'), &b)) {
			wide = get(&b, 4) >> 24 == 1;
			r->length = to_time(get(&b, wide ? 8 : 4), r->scale);
		}
		while (next_box(&list, &name, &b))
			if (name == NAME('t', 'r', 'e', 'x'))
				read_defaults(r, b);
	}
	for (i = 0; i < r->count; i++)
		if (r->tracks[i].format != NULL)
			r->started = true;
	return r->started;
}

/** Give a sample away. False without memory or if its bytes are missing. */
static bool give(struct media_reader *r, struct track *t, uint64_t place,
		uint32_t size, int64_t dts, int64_t later, uint32_t length,
		bool key, const struct taker *to)
{
	struct media_sample *s;
	uint64_t at = place - r->offset;

	if (place < r->offset || size > SAMPLE_MAX || at > r->size ||
			size > r->size - at)
		return false;
	s = malloc(sizeof(*s) + size + 64);
	if (s == NULL)
		return false;
	s->pts = to_time(dts + later, t->scale) + t->shift;
	s->dts = to_time(dts, t->scale) + t->shift;
	s->length = to_time(length, t->scale);
	s->key = key || t->format->kind == MEDIA_SOUND;
	s->format = t->format;
	s->format->users++;
	s->size = size;
	memcpy(s->data, r->data + at, size);
	memset(s->data + size, 0, 64);
	to->take(to->pw, s);
	return true;
}

/** Read the samples of one track in "moof". */
static bool read_part(struct media_reader *r, struct bytes traf, uint64_t start,
		const struct taker *to)
{
	struct bytes b;
	struct track *t = NULL;
	uint32_t name, flags, id, count, length, size, own, first, i;
	uint32_t usual_length, usual_size, usual_flags;
	int64_t dts = 0, later;
	uint64_t base = start, place;
	bool wide;

	if (find_box(traf, NAME('t', 'f', 'h', 'd'), &b) == false)
		return false;
	flags = get(&b, 4);
	id = get(&b, 4);
	for (i = 0; i < (uint32_t) r->count; i++)
		if (r->tracks[i].id == id)
			t = &r->tracks[i];
	if (t == NULL || t->format == NULL)
		return b.bad == false;
	if ((flags & 1) != 0)
		base = get(&b, 8);
	if ((flags & 2) != 0)
		skip(&b, 4);
	usual_length = (flags & 8) != 0 ? get(&b, 4) : t->length;
	usual_size = (flags & 16) != 0 ? get(&b, 4) : t->size;
	usual_flags = (flags & 32) != 0 ? get(&b, 4) : t->flags;
	if (b.bad)
		return false;
	if (find_box(traf, NAME('t', 'f', 'd', 't'), &b)) {
		wide = get(&b, 4) >> 24 == 1;
		dts = get(&b, wide ? 8 : 4);
	}
	place = base;
	while (next_box(&traf, &name, &b)) {
		if (name != NAME('t', 'r', 'u', 'n'))
			continue;
		flags = get(&b, 4);
		count = get(&b, 4);
		if ((flags & 1) != 0)
			place = base + (int32_t) get(&b, 4);
		first = (flags & 4) != 0 ? get(&b, 4) : usual_flags;
		for (i = 0; i < count && b.bad == false; i++) {
			length = (flags & 0x100) != 0 ? get(&b, 4) :
					usual_length;
			size = (flags & 0x200) != 0 ? get(&b, 4) : usual_size;
			own = (flags & 0x400) != 0 ? get(&b, 4) : i == 0 ?
					first : usual_flags;
			later = (flags & 0x800) != 0 ?
					(int32_t) get(&b, 4) : 0;
			if (b.bad || give(r, t, place, size, dts, later,
					length, (own & 0x10000) == 0, to) ==
					false)
				return false;
			place += size;
			dts += length;
		}
	}
	return true;
}

/** A table where a row can stand for several samples */
struct rows {
	struct bytes b;
	uint32_t left, value;
	bool there;
};

/** Open a table of rows. */
static void open_rows(struct rows *t, struct bytes stbl, uint32_t name)
{
	memset(t, 0, sizeof(*t));
	t->there = find_box(stbl, name, &t->b);
	skip(&t->b, 8);
}

/** Get the value for the next sample. */
static uint32_t next_row(struct rows *t)
{
	while (t->there && t->left == 0 && t->b.bad == false) {
		t->left = get(&t->b, 4);
		t->value = get(&t->b, 4);
	}
	if (t->there == false || t->b.bad)
		return 0;
	t->left--;
	return t->value;
}

/** Read all samples of a track from the tables in "moov". */
static bool read_tables(struct media_reader *r, struct track *t,
		const struct taker *to)
{
	struct rows lengths, laters;
	struct bytes sizes, chunks, groups, keys;
	uint32_t usual, count, i, chunk = 0, left = 0, per = 0;
	uint32_t next_group = 0, next_per = 0, next_key = 0, size, length;
	int64_t dts = 0;
	uint64_t place = 0;
	bool wide, has_keys;
	int32_t later;

	if (find_box(t->stbl, NAME('s', 't', 's', 'z'), &sizes) == false ||
			find_box(t->stbl, NAME('s', 't', 's', 'c'), &groups) ==
			false)
		return false;
	wide = find_box(t->stbl, NAME('c', 'o', '6', '4'), &chunks);
	if (wide == false && find_box(t->stbl, NAME('s', 't', 'c', 'o'),
			&chunks) == false)
		return false;
	open_rows(&lengths, t->stbl, NAME('s', 't', 't', 's'));
	open_rows(&laters, t->stbl, NAME('c', 't', 't', 's'));
	has_keys = find_box(t->stbl, NAME('s', 't', 's', 's'), &keys);
	if (has_keys) {
		skip(&keys, 8);
		next_key = get(&keys, 4);
	}
	skip(&sizes, 4);
	usual = get(&sizes, 4);
	count = get(&sizes, 4);
	skip(&chunks, 8);
	skip(&groups, 8);
	if (groups.n >= 12) {
		next_group = get(&groups, 4);
		next_per = get(&groups, 4);
		skip(&groups, 4);
	}
	for (i = 1; i <= count; i++) {
		while (left == 0) {
			chunk++;
			if (chunk == next_group) {
				per = next_per;
				next_group = 0;
				if (groups.n >= 12) {
					next_group = get(&groups, 4);
					next_per = get(&groups, 4);
					skip(&groups, 4);
				}
			}
			place = get(&chunks, wide ? 8 : 4);
			if (chunks.bad)
				return false;
			left = per;
		}
		size = usual != 0 ? usual : get(&sizes, 4);
		length = next_row(&lengths);
		later = next_row(&laters);
		if (sizes.bad || give(r, t, place, size, dts, later, length,
				has_keys == false || i == next_key, to) ==
				false)
			return false;
		if (has_keys && i == next_key)
			next_key = get(&keys, 4);
		place += size;
		dts += length;
		left--;
	}
	return true;
}

/** Forget the first bytes. */
static void drop_bytes(struct media_reader *r, size_t count)
{
	r->size -= count;
	r->offset += count;
	memmove(r->data, r->data + count, r->size);
}

/** Read a file with one table. All its bytes have to be there, so this waits
 * until no sample is missing. */
static bool read_whole(struct media_reader *r, const struct taker *to,
		size_t end)
{
	struct bytes all = { r->data, end, false }, b;
	uint32_t name;
	bool has_data = false;
	int i;

	while (next_box(&all, &name, &b))
		has_data |= name == NAME('m', 'd', 'a', 't');
	if (has_data == false)
		return true;
	all = (struct bytes) { r->data, end, false };
	if (find_box(all, NAME('m', 'o', 'o', 'v'), &b) == false ||
			read_start(r, b) == false)
		return false;
	for (i = 0; i < r->count; i++)
		if (r->tracks[i].format != NULL &&
				read_tables(r, &r->tracks[i], to) == false)
			return false;
	drop_bytes(r, end);
	return true;
}

/** Read "moof" and the bytes behind it. */
static bool read_pair(struct media_reader *r, struct bytes moof,
		uint64_t start, const struct taker *to)
{
	struct bytes b;
	uint32_t name;

	while (next_box(&moof, &name, &b))
		if (name == NAME('t', 'r', 'a', 'f') &&
				read_part(r, b, start, to) == false)
			return false;
	return true;
}

/** Get the size of the box at a place, or 0 if it is not complete. */
static uint64_t complete_box(const struct media_reader *r, size_t at,
		uint32_t *name)
{
	struct bytes b = { r->data + at, r->size - at, false };
	uint64_t size;

	if (b.n < 8)
		return 0;
	size = get(&b, 4);
	*name = get(&b, 4);
	if (size == 1)
		size = get(&b, 8);
	return b.bad || size < 8 || size > r->size - at ? 0 : size;
}

/** Tell if the next bytes cannot be the start of a box of a file. */
static bool is_wrong(const struct media_reader *r)
{
	int i;

	if (r->started || r->size < 8)
		return false;
	for (i = 4; i < 8; i++)
		if (r->data[i] < ' ' || r->data[i] > '~')
			return true;
	return false;
}

/* exported function documented in html/media_file.h */
bool media_reader_add(struct media_reader *r, const uint8_t *p, size_t size,
		media_take take, void *pw)
{
	const struct taker to = { take, pw };
	uint8_t *more;
	uint64_t n, next;
	uint32_t name = 0, after = 0;
	size_t at = 0, room;
	struct bytes b, content;

	if (size > PENDING_MAX || r->size > PENDING_MAX - size)
		return false;
	if (r->size + size > r->room) {
		room = r->size + size + (r->size > 0 ? r->size / 2 : 0);
		more = realloc(r->data, room);
		if (more == NULL)
			return false;
		r->data = more;
		r->room = room;
	}
	if (size > 0)
		memcpy(r->data + r->size, p, size);
	r->size += size;
	if (is_wrong(r))
		return false;
	while ((n = complete_box(r, at, &name)) != 0) {
		b = (struct bytes) { r->data + at, n, false };
		if (name == NAME('m', 'o', 'o', 'v')) {
			next_box(&b, &name, &content);
			if (read_start(r, content) == false)
				return false;
		} else if (name == NAME('m', 'o', 'o', 'f') && r->started) {
			next = complete_box(r, at + n, &after);
			if (next == 0)
				break;
			next_box(&b, &name, &content);
			if (read_pair(r, content, r->offset + at,
					&to) == false)
				return false;
			n += next;
		}
		at += n;
		if (r->started && r->whole == false) {
			drop_bytes(r, at);
			at = 0;
		}
	}
	if (r->started && r->whole)
		return read_whole(r, &to, at);
	return true;
}

/* exported function documented in html/media_file.h */
void media_reader_reset(struct media_reader *r)
{
	r->offset += r->size;
	r->size = 0;
}

/* exported function documented in html/media_file.h */
struct media_reader *media_reader_create(void)
{
	struct media_reader *r = calloc(1, sizeof(*r));

	if (r != NULL)
		r->length = -1;
	return r;
}

/* exported function documented in html/media_file.h */
void media_reader_destroy(struct media_reader *r)
{
	if (r == NULL)
		return;
	drop_tracks(r);
	free(r->data);
	free(r);
}

/* exported function documented in html/media_file.h */
const struct media_format *media_reader_format(const struct media_reader *r,
		enum media_kind kind)
{
	int i;

	for (i = 0; i < r->count; i++)
		if (r->tracks[i].format != NULL &&
				r->tracks[i].format->kind == kind)
			return r->tracks[i].format;
	return NULL;
}

/* exported function documented in html/media_file.h */
int64_t media_reader_length(const struct media_reader *r)
{
	return r->length;
}
