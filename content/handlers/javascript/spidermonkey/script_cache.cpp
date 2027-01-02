/*
 * This file is part of NetSurf, http://www.netsurf-browser.org/
 *
 * NetSurf is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; version 2 of the License.
 */

/**
 * \file
 * Cache on the disk for the compiled form of large scripts.
 */

#include <dirent.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include <algorithm>
#include <list>
#include <string>
#include <vector>

#include <jsapi.h>
#include <js/BuildId.h>
#include <js/CompilationAndEvaluation.h>
#include <js/Initialization.h>
#include <js/SourceText.h>
#include <js/Transcoding.h>
#include <js/experimental/CompileScript.h>
#include <js/experimental/JSStencil.h>

#include "script_cache.h"

extern "C" {
#include <nsutils/time.h>
#include "content/quiet.h"
#include "host.h"
}

/** Smaller scripts are compiled faster than a file is opened. */
#define LEAST_SIZE (64 * 1024)
/** A page runs this long before its scripts are written, in milliseconds. */
#define SETTLE_TIME 45000
/** Most bytes that are written at once. Each call costs several slow writes on
 * some disks, whatever its size. */
#define PART (512 * 1024)
/** Shortest wait between two writes, in milliseconds. */
#define PART_TIME 30
/** The wait is at least this many times as long as the last write. */
#define PART_REST 4
/** Longest time for writing when the browser closes, in milliseconds. */
#define CLOSE_TIME 10000
/** Most bytes of files in the cache. */
#define MOST_BYTES (96 * 1024 * 1024)
/** How many visits add the functions that they used. */
#define MOST_ROUNDS 4
#define MAGIC 0x3143534eu

/** Start of a file. The compiled script comes after it. */
struct cache_header {
	uint32_t magic;
	uint32_t rounds;	/**< visits that added functions */
	uint32_t size;		/**< bytes after the header */
	uint32_t check;		/**< sum over these bytes */
};

/** A script whose functions are collected while the page runs. */
struct collected {
	JS::PersistentRootedScript script;
	std::string file;
	uint32_t rounds;
	uint32_t size;
};

/** A file that is written in parts. */
struct written {
	std::string file;
	int fd;
	size_t done;
	std::string data;	/**< the header and the compiled script */
};

static std::string folder;
static JSContext *context;
static std::list<collected *> collecting;
static std::list<written *> writing;
static bool write_planned;
static struct quiet write_pause;	/**< when the next part is written */
static struct quiet settle_pause;	/**< when the next script is taken */

/** Compute a sum over bytes that tells two texts apart. */
static uint64_t sum_of(const void *data, size_t size, uint64_t sum)
{
	const uint8_t *p = (const uint8_t *)data;
	uint32_t a = (uint32_t)sum, b = (uint32_t)(sum >> 32), v;

	for (; size >= 4; size -= 4, p += 4) {
		memcpy(&v, p, 4);
		a = (a ^ v) * 0x01000193u;
		b = ((b << 5 | b >> 27) ^ v) * 0x9e3779b1u;
	}
	for (; size > 0; size--, p++) {
		a = (a ^ *p) * 0x01000193u;
		b = ((b << 5 | b >> 27) ^ *p) * 0x9e3779b1u;
	}
	return (uint64_t)(b ^ b >> 15) << 32 | (a ^ a >> 13);
}

/** Tell the engine which version made the files. */
static bool build_id(JS::BuildIdCharVector *id)
{
	const char *version = JS_GetImplementationVersion();

	return id->append(version, strlen(version));
}

/** Delete the oldest files until there is room for a new one. */
static void make_room(size_t size)
{
	struct entry {
		std::string file;
		time_t time;
		size_t size;
	};
	std::vector<entry> list;
	size_t total = size;
	DIR *d = opendir(folder.c_str());

	if (d == nullptr)
		return;
	for (struct dirent *e = readdir(d); e != nullptr; e = readdir(d)) {
		std::string file = folder + "/" + e->d_name;
		struct stat s;
		size_t n = strlen(e->d_name);
		if (n < 4 || strcmp(e->d_name + n - 4, ".jsc") != 0 ||
				stat(file.c_str(), &s) != 0)
			continue;
		list.push_back({ file, s.st_mtime, (size_t)s.st_size });
		total += s.st_size;
	}
	closedir(d);
	std::sort(list.begin(), list.end(), [](const entry &a, const entry &b) {
		return a.time < b.time;
	});
	for (const entry &e : list) {
		if (total <= MOST_BYTES)
			break;
		unlink(e.file.c_str());
		total -= e.size;
	}
}

/** Write a part of a file. Returns false when the file is done. The sum in the
 * header tells when a file was cut off. */
static bool write_part(written *w)
{
	size_t part = std::min((size_t)PART, w->data.size() - w->done);

	if (w->fd < 0) {
		make_room(w->data.size());
		w->fd = open(w->file.c_str(), O_CREAT | O_TRUNC | O_WRONLY,
				0600);
	}
	if (w->fd < 0 || write(w->fd, w->data.data() + w->done, part) !=
			(ssize_t)part) {
		host_log("The script cache is not writable");
		return false;
	}
	w->done += part;
	return w->done < w->data.size();
}

/** Write a part of the next file from the main loop. */
static void write_timer(void *pw)
{
	uint64_t start, end;

	if (!quiet_now(&write_pause, write_timer))
		return;
	write_planned = false;
	if (writing.empty())
		return;
	nsu_getmonotonic_ms(&start);
	written *w = writing.front();
	if (write_part(w) == false) {
		if (w->fd >= 0)
			close(w->fd);
		writing.pop_front();
		delete w;
	}
	nsu_getmonotonic_ms(&end);
	if (!writing.empty()) {
		write_planned = true;
		quiet_plan(&write_pause, std::max(PART_TIME,
				(int)(end - start) * PART_REST), write_timer);
	}
}

/** Take the compiled form of a script and plan to write it. */
static void encode(collected *c)
{
	JSAutoRealm in(context, c->script);
	JS::TranscodeBuffer data;
	cache_header h;
	bool ok = JS::FinishCollectingDelazifications(context, c->script, data);

	JS_ClearPendingException(context);
	if (ok && data.length() > c->size + c->size / 50) {
		written *w = new written { c->file, -1, 0, {} };
		h.magic = MAGIC;
		h.rounds = c->rounds + 1;
		h.size = data.length();
		h.check = (uint32_t)sum_of(data.begin(), h.size, 0);
		w->data.reserve(sizeof(h) + h.size);
		w->data.append((const char *)&h, sizeof(h));
		w->data.append((const char *)data.begin(), h.size);
		writing.push_back(w);
		if (!write_planned)
			quiet_plan(&write_pause, PART_TIME, write_timer);
		write_planned = true;
	}
	delete c;
}

/** Take the scripts of pages that ran for a while. */
static void settle_timer(void *pw)
{
	if (collecting.empty() || !quiet_now(&settle_pause, settle_timer))
		return;
	collected *c = collecting.front();
	collecting.pop_front();
	encode(c);
	if (!collecting.empty())
		quiet_plan(&settle_pause, 1000, settle_timer);
}

/** Load the compiled form of a script, or return false. */
static bool load(JSContext *cx, const std::string &file,
		const JS::ReadOnlyCompileOptions &options, cache_header *h,
		RefPtr<JS::Stencil> &stencil)
{
	int fd = open(file.c_str(), O_RDONLY);
	struct stat s;
	JS::TranscodeBuffer data;
	bool ok;

	if (fd < 0)
		return false;
	ok = fstat(fd, &s) == 0 && read(fd, h, sizeof(*h)) ==
			(ssize_t)sizeof(*h) && h->magic == MAGIC &&
			s.st_size == (off_t)(sizeof(*h) + h->size) &&
			data.growByUninitialized(h->size) &&
			read(fd, data.begin(), h->size) == (ssize_t)h->size &&
			(uint32_t)sum_of(data.begin(), h->size, 0) == h->check;
	close(fd);
	if (!ok)
		return false;
	JS::DecodeOptions decode(options);
	JS::TranscodeRange range(data.begin(), data.length());
	ok = JS::DecodeStencil(cx, decode, range, getter_AddRefs(stencil)) ==
			JS::TranscodeResult::Ok;
	JS_ClearPendingException(cx);
	return ok && stencil != nullptr;
}

/* exported function documented in script_cache.h */
RefPtr<JS::Stencil> script_cache_stencil(JSContext *cx,
		const JS::ReadOnlyCompileOptions &options, const char *text,
		size_t length, const char *name, script_cache_entry *entry)
{
	JS::SourceText<mozilla::Utf8Unit> source;
	RefPtr<JS::Stencil> stencil;
	cache_header h = {};
	char part[64];

	*entry = {};
	if (!folder.empty() && length >= LEAST_SIZE) {
		uint64_t sum = sum_of(name, strlen(name),
				sum_of(text, length, length));
		snprintf(part, sizeof(part), "/%08x%08x.jsc",
				(unsigned int)(sum >> 32), (unsigned int)sum);
		entry->file = folder + part;
		if (load(cx, entry->file, options, &h, stencil)) {
			entry->rounds = h.rounds;
			entry->size = h.size;
			return stencil;
		}
	}
	if (!source.init(cx, text, length, JS::SourceOwnership::Borrowed))
		return nullptr;
	return JS::CompileGlobalScriptToStencil(cx, options, source);
}

/* exported function documented in script_cache.h */
void script_cache_learn(JSContext *cx, JS::HandleScript script,
		JS::Stencil *stencil, const script_cache_entry &entry)
{
	bool started = false;

	if (entry.file.empty() || entry.rounds >= MOST_ROUNDS)
		return;
	if (!JS::StartCollectingDelazifications(cx, script, stencil, started)) {
		JS_ClearPendingException(cx);
		return;
	}
	if (started)
		return;
	if (collecting.empty())
		quiet_plan(&settle_pause, SETTLE_TIME, settle_timer);
	collecting.push_back(new collected {
			JS::PersistentRootedScript(cx, script), entry.file,
			entry.rounds, entry.size });
}

/* exported function documented in script_cache.h */
JSScript *script_cache_compile(JSContext *cx, const char *text, size_t length,
		const char *name)
{
	JS::CompileOptions options(cx);
	script_cache_entry entry;

	options.setFileAndLine(name, 1);
	options.setIsRunOnce(true);
	options.setNoScriptRval(true);
	RefPtr<JS::Stencil> stencil = script_cache_stencil(cx, options, text,
			length, name, &entry);
	if (stencil == nullptr)
		return nullptr;
	JS::InstantiateOptions instantiate(options);
	JS::RootedScript script(cx, JS::InstantiateGlobalStencil(cx,
			instantiate, stencil));
	if (script != nullptr)
		script_cache_learn(cx, script, stencil, entry);
	return script;
}

/* exported function documented in script_cache.h */
void script_cache_init(JSContext *cx)
{
	const char *path = host_cache_folder();

	context = cx;
	JS::SetProcessBuildIdOp(build_id);
	if (path == nullptr)
		return;
	folder = path;
	mkdir(path, 0700);
}

/** Write what was learned and not written yet, as long as there is time. */
static void write_rest(void)
{
	uint64_t start, now;

	nsu_getmonotonic_ms(&start);
	now = start;
	write_planned = true;
	while (now - start < CLOSE_TIME &&
			(!writing.empty() || !collecting.empty())) {
		if (writing.empty()) {
			collected *c = collecting.front();
			collecting.pop_front();
			encode(c);
		} else if (!write_part(writing.front())) {
			if (writing.front()->fd >= 0)
				close(writing.front()->fd);
			delete writing.front();
			writing.pop_front();
		}
		nsu_getmonotonic_ms(&now);
	}
}

/* exported function documented in script_cache.h */
void script_cache_finish(void)
{
	write_rest();
	for (collected *c : collecting)
		delete c;
	collecting.clear();
	for (written *w : writing) {
		if (w->fd >= 0) {
			close(w->fd);
			unlink(w->file.c_str());
		}
		delete w;
	}
	writing.clear();
	folder.clear();
}
