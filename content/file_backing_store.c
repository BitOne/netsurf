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
 * Store for the low level cache with one file for each object.
 *
 * All files are in the folder of the option disc_cache_path, without it nothing
 * is stored. Objects are written some time after they came, with pauses, so
 * that neither a page that loads nor the user waits for the disk. Each call to
 * the system can cost several slow writes on the disk, so a file is written in
 * as few calls as possible. Sums tell when a file was cut off.
 */

#include <dirent.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#include <nsutils/time.h>

#include "utils/errors.h"
#include "utils/log.h"
#include "utils/nsurl.h"
#include "utils/utils.h"
#include "netsurf/misc.h"
#include "desktop/gui_internal.h"
#include "content/backing_store.h"
#include "content/quiet.h"

/** First bytes of a file */
#define MAGIC 0x324a424fu
/** End of the names of the files */
#define ENDING ".obj"
/** Most bytes that are written at once */
#define PART (512 * 1024)
/** Wait before new objects are written, in milliseconds */
#define SETTLE_TIME 20000
/** Shortest wait between two writes, in milliseconds */
#define PART_TIME 30
/** The wait is at least this many times as long as the last write */
#define PART_REST 4
/** Objects that are larger than this part of the store are not stored */
#define LARGEST_SHARE 4
/** Most files, a folder with many more is slow on simple file systems */
#define FILES_MAX 1000

/** Start of a file, the data and the metadata come after it */
struct header {
	uint32_t magic;
	uint32_t data_length;
	uint32_t meta_length;
	uint32_t data_sum;
	uint32_t meta_sum;
};

/** A file */
struct file {
	uint64_t name;
	size_t size;
	time_t time;
};

/** Memory of an object that is in use or waits to be written */
struct object {
	struct object *next;
	uint64_t name;
	uint8_t *data, *meta;
	size_t data_length, meta_length;
	int data_users, meta_users;
	bool partial;		/**< its metadata did not come yet */
	bool waits;		/**< it is complete and not written yet */
};

static char *folder;
static size_t limit;
static struct file *files;
static int file_count;
static struct object *objects;

/** When the next part is written */
static struct quiet pause_state;

/** The object that is written, its file and how much is done */
static struct object *current;
static int current_fd = -1;
static uint8_t *current_file;
static size_t current_size, current_done;
/** Whether write_timer() will be called */
static bool timer_runs;

/** Get the name of the file for an address. */
static uint64_t name_of(nsurl *url, int flags)
{
	const unsigned char *s = (const unsigned char *) nsurl_access(url);
	uint32_t a = 0x811c9dc5u, b = 0x9e3779b9u;

	if ((flags & BACKING_STORE_PHONE) != 0)
		b = ~b;
	for (; *s != '\0'; s++) {
		a = (a ^ *s) * 0x01000193u;
		b = ((b << 5 | b >> 27) ^ *s) * 0x9e3779b1u;
	}
	return (uint64_t) a << 32 | (b ^ b >> 15);
}

/** Get the path of a file. */
static void path_of(uint64_t name, char *path, size_t size)
{
	snprintf(path, size, "%s/%08x%08x" ENDING, folder,
			(unsigned int) (name >> 32), (unsigned int) name);
}

/** Find the place of a file in the list, or -1. */
static int find_file(uint64_t name)
{
	int i;

	for (i = 0; i < file_count; i++)
		if (files[i].name == name)
			return i;
	return -1;
}

/** Delete a file. */
static void drop_file(int i)
{
	char path[1024];

	path_of(files[i].name, path, sizeof(path));
	unlink(path);
	files[i] = files[--file_count];
}

/** Delete the oldest files until there is room for a new one. */
static void make_room(size_t size)
{
	size_t total;
	int i, oldest;

	do {
		total = size;
		oldest = 0;
		for (i = 0; i < file_count; i++) {
			total += files[i].size;
			if (files[i].time < files[oldest].time)
				oldest = i;
		}
		if (file_count > 0 && (total > limit || file_count >=
				FILES_MAX))
			drop_file(oldest);
		else
			break;
	} while (true);
}

/** Add a file to the list. */
static void note_file(uint64_t name, size_t size, time_t time)
{
	struct file *more;

	if (file_count % 64 == 0) {
		more = realloc(files, (file_count + 64) * sizeof(*files));
		if (more == NULL)
			return;
		files = more;
	}
	files[file_count].name = name;
	files[file_count].size = size;
	files[file_count++].time = time;
}

/** Find the files in the folder. */
static void list_files(void)
{
	char path[1024];
	unsigned int high, low;
	struct dirent *e;
	struct stat s;
	DIR *d = opendir(folder);

	if (d == NULL)
		return;
	while ((e = readdir(d)) != NULL) {
		if (strlen(e->d_name) != 16 + strlen(ENDING) ||
				strcmp(e->d_name + 16, ENDING) != 0 ||
				sscanf(e->d_name, "%8x%8x", &high, &low) != 2)
			continue;
		snprintf(path, sizeof(path), "%s/%s", folder, e->d_name);
		if (stat(path, &s) == 0)
			note_file((uint64_t) high << 32 | low, s.st_size,
					s.st_mtime);
	}
	closedir(d);
}

/** Find the memory of an object. */
static struct object *find_object(uint64_t name)
{
	struct object *o = objects;

	while (o != NULL && o->name != name)
		o = o->next;
	return o;
}

/** Find the memory of an object or add it. */
static struct object *get_object(uint64_t name)
{
	struct object *o = find_object(name);

	if (o != NULL)
		return o;
	o = calloc(1, sizeof(*o));
	if (o == NULL)
		return NULL;
	o->name = name;
	o->next = objects;
	objects = o;
	return o;
}

/** Free what nobody needs of an object. */
static void tidy_object(struct object *o)
{
	struct object **at = &objects;

	if (o->waits || o == current)
		return;
	if (o->data_users == 0) {
		free(o->data);
		o->data = NULL;
	}
	if (o->meta_users == 0) {
		free(o->meta);
		o->meta = NULL;
	}
	if (o->data_users > 0 || o->meta_users > 0)
		return;
	while (*at != o)
		at = &(*at)->next;
	*at = o->next;
	free(o);
}

/** Compute a sum over bytes that shows damage. */
static uint32_t sum_of(const uint8_t *data, size_t length)
{
	uint32_t a = 0x811c9dc5u, b = 0x9e3779b9u, v;

	for (; length >= 4; length -= 4, data += 4) {
		memcpy(&v, data, 4);
		a = (a ^ v) * 0x01000193u;
		b = ((b << 5 | b >> 27) ^ v) * 0x9e3779b1u;
	}
	for (; length > 0; length--, data++) {
		a = (a ^ *data) * 0x01000193u;
		b = ((b << 5 | b >> 27) ^ *data) * 0x9e3779b1u;
	}
	return a ^ (b ^ b >> 15);
}

/** Put the file of an object together and create it. */
static bool start_file(struct object *o)
{
	struct header h = { MAGIC, o->data_length, o->meta_length,
			sum_of(o->data, o->data_length),
			sum_of(o->meta, o->meta_length) };
	char path[1024];
	int old = find_file(o->name);

	if (old >= 0)
		drop_file(old);
	current_done = 0;
	current_size = sizeof(h) + o->data_length + o->meta_length;
	current_file = malloc(current_size);
	if (current_file == NULL)
		return false;
	memcpy(current_file, &h, sizeof(h));
	if (o->data_length > 0)
		memcpy(current_file + sizeof(h), o->data, o->data_length);
	memcpy(current_file + sizeof(h) + o->data_length, o->meta,
			o->meta_length);
	make_room(current_size);
	path_of(o->name, path, sizeof(path));
	current_fd = open(path, O_CREAT | O_TRUNC | O_WRONLY, 0600);
	return current_fd >= 0;
}

/** Write the next part of the file. */
static bool write_part(void)
{
	size_t left = min(current_size - current_done, PART);
	bool ok = write(current_fd, current_file + current_done, left) ==
			(ssize_t) left;

	current_done += left;
	return ok;
}

/** Forget the file that is written. */
static void end_file(void)
{
	if (current_fd >= 0)
		close(current_fd);
	current_fd = -1;
	free(current_file);
	current_file = NULL;
	current = NULL;
}

/** Write objects from the main loop, a part each time. */
static void write_timer(void *pw)
{
	struct object *o;
	char path[1024];
	uint64_t start, end;
	bool ok;

	if (quiet_now(&pause_state, write_timer) == false)
		return;
	timer_runs = false;
	nsu_getmonotonic_ms(&start);
	if (current == NULL) {
		for (o = objects; o != NULL && o->waits == false; o = o->next)
			;
		if (o == NULL)
			return;
		current = o;
		o->waits = false;
		ok = start_file(o) && write_part();
	} else {
		o = current;
		ok = write_part();
	}
	if (ok == false || current_done == current_size) {
		end_file();
		if (ok) {
			note_file(o->name, current_size, time(NULL));
		} else {
			path_of(o->name, path, sizeof(path));
			unlink(path);
		}
		tidy_object(o);
	}
	nsu_getmonotonic_ms(&end);
	timer_runs = true;
	quiet_plan(&pause_state, max(PART_TIME, (int) (end - start) *
			PART_REST), write_timer);
}

/** Start the store. */
static nserror initialise(const struct llcache_store_parameters *parameters)
{
	if (parameters->path == NULL || parameters->path[0] == '\0')
		return NSERROR_OK;
	folder = strdup(parameters->path);
	if (folder == NULL)
		return NSERROR_NOMEM;
	limit = parameters->limit;
	mkdir(folder, 0700);
	list_files();
	return NSERROR_OK;
}

/** Stop the store. What was not written is lost. */
static nserror finalise(void)
{
	struct object *o, *next;
	char path[1024];

	if (folder == NULL)
		return NSERROR_OK;
	guit->misc->schedule(-1, write_timer, NULL);
	if (current_fd >= 0) {
		path_of(current->name, path, sizeof(path));
		end_file();
		unlink(path);
	}
	for (o = objects; o != NULL; o = next) {
		next = o->next;
		o->waits = false;
		tidy_object(o);
	}
	free(files);
	files = NULL;
	file_count = 0;
	free(folder);
	folder = NULL;
	return NSERROR_OK;
}

/** Take over the data or the metadata of an object. */
static nserror store(nsurl *url, enum backing_store_flags flags,
		uint8_t *data, const size_t length)
{
	struct object *o;

	if (folder == NULL || length > limit / LARGEST_SHARE)
		return NSERROR_SAVE_FAILED;
	o = get_object(name_of(url, flags));
	if (o == NULL)
		return NSERROR_NOMEM;
	if ((flags & BACKING_STORE_META) != 0) {
		if (o->meta != NULL)
			return NSERROR_SAVE_FAILED;
		o->meta = data;
		o->meta_length = length;
		o->meta_users = 1;
		o->partial = false;
		o->waits = true;
		if (timer_runs == false) {
			timer_runs = true;
			quiet_plan(&pause_state, SETTLE_TIME, write_timer);
		}
		return NSERROR_OK;
	}
	if (o->data != NULL || o->meta != NULL)
		return NSERROR_SAVE_FAILED;
	o->data = data;
	o->data_length = length;
	o->data_users = 1;
	o->partial = true;
	return NSERROR_OK;
}

/** Read a part of a file. */
static uint8_t *read_part(uint64_t name, bool meta, size_t *length)
{
	struct header h;
	uint8_t *data = NULL;
	char path[1024];
	int fd, i = find_file(name);
	bool ok;

	if (i < 0)
		return NULL;
	path_of(name, path, sizeof(path));
	fd = open(path, O_RDONLY);
	ok = fd >= 0 && read(fd, &h, sizeof(h)) == (ssize_t) sizeof(h) &&
			h.magic == MAGIC && files[i].size == sizeof(h) +
			(size_t) h.data_length + h.meta_length;
	if (ok) {
		*length = meta ? h.meta_length : h.data_length;
		data = malloc(*length + 1);
		ok = data != NULL && lseek(fd, sizeof(h) + (meta ?
				h.data_length : 0), SEEK_SET) >= 0 && read(fd,
				data, *length) == (ssize_t) *length &&
				sum_of(data, *length) == (meta ?
				h.meta_sum : h.data_sum);
	}
	if (fd >= 0)
		close(fd);
	if (ok) {
		data[*length] = '\0';
		return data;
	}
	free(data);
	drop_file(i);
	return NULL;
}

/** Get the data or the metadata of an object. */
static nserror fetch(nsurl *url, enum backing_store_flags flags,
		uint8_t **data_out, size_t *length_out)
{
	bool meta = (flags & BACKING_STORE_META) != 0;
	uint64_t name;
	struct object *o;

	if (folder == NULL)
		return NSERROR_NOT_FOUND;
	name = name_of(url, flags);
	o = find_object(name);
	if (o == NULL && find_file(name) < 0)
		return NSERROR_NOT_FOUND;
	o = get_object(name);
	if (o == NULL)
		return NSERROR_NOMEM;
	if (meta && o->meta == NULL)
		o->meta = read_part(name, true, &o->meta_length);
	else if (meta == false && o->data == NULL)
		o->data = read_part(name, false, &o->data_length);
	*data_out = meta ? o->meta : o->data;
	*length_out = meta ? o->meta_length : o->data_length;
	if (*data_out == NULL) {
		tidy_object(o);
		return NSERROR_NOT_FOUND;
	}
	if (meta)
		o->meta_users++;
	else
		o->data_users++;
	return NSERROR_OK;
}

/** Give back the data or the metadata of an object. */
static nserror release(nsurl *url, enum backing_store_flags flags)
{
	struct object *o = folder == NULL ? NULL : find_object(name_of(url,
			flags));
	int *users;

	if (o == NULL)
		return NSERROR_NOT_FOUND;
	users = (flags & BACKING_STORE_META) != 0 ? &o->meta_users :
			&o->data_users;
	if (*users > 0)
		--*users;
	tidy_object(o);
	return NSERROR_OK;
}

/** Forget a file. Its memory stays until all users gave it back. */
static void forget(uint64_t name)
{
	struct object *o = find_object(name);
	int i = find_file(name);

	if (i >= 0)
		drop_file(i);
	if (o != NULL) {
		o->waits = false;
		if (o->partial) {
			/* the caller keeps the data */
			o->data = NULL;
			o->data_users = 0;
		}
		tidy_object(o);
	}
}

/** Forget the objects of an address. */
static nserror invalidate(nsurl *url)
{
	if (folder == NULL)
		return NSERROR_NOT_FOUND;
	forget(name_of(url, BACKING_STORE_NONE));
	forget(name_of(url, BACKING_STORE_PHONE));
	return NSERROR_OK;
}

static struct gui_llcache_table table = {
	.initialise = initialise,
	.finalise = finalise,
	.store = store,
	.fetch = fetch,
	.invalidate = invalidate,
	.release = release,
};

struct gui_llcache_table *file_llcache_table = &table;
