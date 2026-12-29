/*
 * This file is part of NetSurf, http://www.netsurf-browser.org/
 *
 * NetSurf is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; version 2 of the License.
 */

/**
 * \file
 * Functions for video and sound for the scripts of the browser.
 */

#include <algorithm>
#include <cmath>

#include <jsapi.h>
#include <js/Array.h>
#include <js/Conversions.h>
#include <js/experimental/TypedData.h>
#include <js/PropertyAndElement.h>

#include "canvas_script.h"
#include "media_script.h"

extern "C" {
#include "html/media.h"
#include "html/media_scale.h"
}

using JS::CallArgs;
using JS::RootedObject;
using JS::RootedValue;

/** Most ranges that a page gets */
#define RANGES_MAX 64

/** Largest time in microseconds */
#define TIME_MAX 9e15

/** Read a number as a time. What is no number is 0. */
static int64_t read_time(JS::HandleValue v)
{
	double t = v.isNumber() ? v.toNumber() : 0;

	return std::isnan(t) ? 0 : (int64_t)std::clamp(t, -TIME_MAX, TIME_MAX);
}

/** Read the element and the number of its source. */
static dom_node *read_source(JSContext *cx, const CallArgs &args,
		unsigned int *source)
{
	*source = args.get(1).isInt32() ? args.get(1).toInt32() : 0;
	return (dom_node *)engine_node(cx, args.get(0));
}

/** Return a list of numbers. */
static bool return_list(JSContext *cx, const CallArgs &args, const double *v,
		size_t count)
{
	JS::RootedValueVector list(cx);

	for (size_t i = 0; i < count; i++)
		if (!list.append(JS::NumberValue(v[i])))
			return false;
	RootedObject out(cx, JS::NewArrayObject(cx, list));
	if (out == nullptr)
		return false;
	args.rval().setObject(*out);
	return true;
}

/** Give bytes to a source: element, source, bytes, shift. */
static bool add(JSContext *cx, unsigned argc, JS::Value *vp)
{
	CallArgs args = JS::CallArgsFromVp(argc, vp);
	unsigned int source;
	dom_node *n = read_source(cx, args, &source);
	bool shared, ok = false;
	uint8_t *p = nullptr;
	size_t size = 0;

	if (n == nullptr)
		return false;
	if (args.get(2).isObject() && JS_GetObjectAsUint8Array(
			&args[2].toObject(), &size, &shared, &p) != nullptr)
		ok = html_media_add(n, source, p, size,
				read_time(args.get(3)));
	args.rval().setBoolean(ok);
	return true;
}

/** Get what a source has, or null. */
static bool get_source(JSContext *cx, unsigned argc, JS::Value *vp)
{
	CallArgs args = JS::CallArgsFromVp(argc, vp);
	unsigned int source;
	dom_node *n = read_source(cx, args, &source);
	struct media_source s;

	if (n == nullptr)
		return false;
	args.rval().setNull();
	if (!html_media_source(n, source, &s))
		return true;
	const double v[] = { (double)s.w, (double)s.h, (double)s.rate,
			(double)s.channels, (double)s.length, (double)s.size };
	return return_list(cx, args, v, std::size(v));
}

/** Get the times of a source in seconds as a list of pairs. */
static bool ranges(JSContext *cx, unsigned argc, JS::Value *vp)
{
	CallArgs args = JS::CallArgsFromVp(argc, vp);
	unsigned int source;
	dom_node *n = read_source(cx, args, &source);
	int64_t found[RANGES_MAX * 2];

	if (n == nullptr)
		return false;
	int count = html_media_ranges(n, source, found, RANGES_MAX);
	JS::RootedValueVector list(cx);
	for (int i = 0; i < count; i++) {
		JS::RootedValueArray<2> pair(cx);
		pair[0].setNumber(found[i * 2] / 1e6);
		pair[1].setNumber(found[i * 2 + 1] / 1e6);
		RootedObject o(cx, JS::NewArrayObject(cx, pair));
		if (o == nullptr || !list.append(JS::ObjectValue(*o)))
			return false;
	}
	RootedObject out(cx, JS::NewArrayObject(cx, list));
	if (out == nullptr)
		return false;
	args.rval().setObject(*out);
	return true;
}

/** Remove a part of a source: element, source, from, to. */
static bool remove(JSContext *cx, unsigned argc, JS::Value *vp)
{
	CallArgs args = JS::CallArgsFromVp(argc, vp);
	unsigned int source;
	dom_node *n = read_source(cx, args, &source);

	if (n == nullptr)
		return false;
	html_media_remove(n, source, read_time(args.get(2)),
			read_time(args.get(3)));
	args.rval().setUndefined();
	return true;
}

/** Remove a source. */
static bool drop(JSContext *cx, unsigned argc, JS::Value *vp)
{
	CallArgs args = JS::CallArgsFromVp(argc, vp);
	unsigned int source;
	dom_node *n = read_source(cx, args, &source);

	if (n == nullptr)
		return false;
	html_media_drop(n, source);
	args.rval().setUndefined();
	return true;
}

/** Forget the bytes of a source that are not complete. */
static bool restart(JSContext *cx, unsigned argc, JS::Value *vp)
{
	CallArgs args = JS::CallArgsFromVp(argc, vp);
	unsigned int source;
	dom_node *n = read_source(cx, args, &source);

	if (n == nullptr)
		return false;
	html_media_restart(n, source);
	args.rval().setUndefined();
	return true;
}

/** Play or stop: element, play, rate, volume. */
static bool play(JSContext *cx, unsigned argc, JS::Value *vp)
{
	CallArgs args = JS::CallArgsFromVp(argc, vp);
	host_node *n = engine_node(cx, args.get(0));

	if (n == nullptr)
		return false;
	html_media_play((dom_node *)n, JS::ToBoolean(args.get(1)),
			args.get(2).isNumber() ? args[2].toNumber() : 1,
			args.get(3).isNumber() ? args[3].toNumber() : 1);
	args.rval().setUndefined();
	return true;
}

/** Go to a time. */
static bool seek(JSContext *cx, unsigned argc, JS::Value *vp)
{
	CallArgs args = JS::CallArgsFromVp(argc, vp);
	host_node *n = engine_node(cx, args.get(0));

	if (n == nullptr)
		return false;
	html_media_seek((dom_node *)n, read_time(args.get(1)));
	args.rval().setUndefined();
	return true;
}

/** Tell if the last sample is there. */
static bool finish(JSContext *cx, unsigned argc, JS::Value *vp)
{
	CallArgs args = JS::CallArgsFromVp(argc, vp);
	host_node *n = engine_node(cx, args.get(0));

	if (n == nullptr)
		return false;
	html_media_finish((dom_node *)n, JS::ToBoolean(args.get(1)));
	args.rval().setUndefined();
	return true;
}

/** Get what the player does. */
static bool state(JSContext *cx, unsigned argc, JS::Value *vp)
{
	CallArgs args = JS::CallArgsFromVp(argc, vp);
	host_node *n = engine_node(cx, args.get(0));
	struct media_state s;

	if (n == nullptr)
		return false;
	html_media_state((dom_node *)n, &s);
	const double v[] = { (double)s.time, (double)s.ended,
			(double)s.waiting, (double)s.ready, (double)s.w,
			(double)s.h, (double)s.shown, (double)s.dropped };
	return return_list(cx, args, v, std::size(v));
}

/** Get how many lines a video can have on this computer. */
static bool lines(JSContext *cx, unsigned argc, JS::Value *vp)
{
	JS::CallArgsFromVp(argc, vp).rval().setInt32(media_scale_lines());
	return true;
}

const JSFunctionSpec media_functions[] = {
	JS_FN("mediaAdd", add, 4, 0),
	JS_FN("mediaDrop", drop, 2, 0),
	JS_FN("mediaFinish", finish, 2, 0),
	JS_FN("mediaLines", lines, 0, 0),
	JS_FN("mediaPlay", play, 4, 0),
	JS_FN("mediaRanges", ranges, 2, 0),
	JS_FN("mediaRemove", remove, 4, 0),
	JS_FN("mediaRestart", restart, 2, 0),
	JS_FN("mediaSeek", seek, 2, 0),
	JS_FN("mediaSource", get_source, 2, 0),
	JS_FN("mediaState", state, 1, 0),
	JS_FS_END
};
