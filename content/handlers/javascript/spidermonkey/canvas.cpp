/*
 * This file is part of NetSurf, http://www.netsurf-browser.org/
 *
 * NetSurf is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; version 2 of the License.
 */

/**
 * \file
 * Drawing functions for the scripts of the browser.
 *
 * The prelude keeps the state of a drawing context. It gives everything that a
 * drawing needs in one list of numbers and some arrays.
 */

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

#include <jsapi.h>
#include <js/Array.h>
#include <js/ArrayBuffer.h>
#include <js/CharacterEncoding.h>
#include <js/Conversions.h>
#include <js/experimental/TypedData.h>
#include <js/PropertyAndElement.h>

#include "canvas_script.h"

extern "C" {
#include "netsurf/plot_style.h"
#include "html/canvas.h"
#include "utils/nsurl.h"
#include "html/loose_image.h"
}

using JS::CallArgs;
using JS::HandleValue;
using JS::RootedObject;
using JS::RootedValue;

/** Places in the list of numbers. The prelude has the same list. */
enum {
	N_STROKE, N_EVEN_ODD, N_OPERATOR, N_ALPHA, N_COLOUR, N_MATRIX,
	N_WIDTH = N_MATRIX + 6, N_CAP, N_JOIN, N_MITER, N_DASH_START, N_LENGTH,
	N_SHADOW, N_BLUR, N_SHADOW_X, N_SHADOW_Y, N_PAINT, N_PAINT_MATRIX,
	N_X1 = N_PAINT_MATRIX + 6, N_Y1, N_X2, N_Y2, N_R, N_FOCUS_R, N_EDGE_X,
	N_EDGE_Y, N_SHARP, N_FROM_X, N_FROM_Y, N_FROM_W, N_FROM_H, N_SOURCE_W, N_SOURCE_H,
	N_COUNT
};

/** Numbers of a typed array. They can move when a script runs. */
template <typename T> struct numbers {
	T *p = nullptr;
	size_t n = 0;

	bool read(const JS::Value &v)
	{
		uint8_t *data = nullptr;
		bool shared;

		if (!v.isObject() || JS_GetObjectAsArrayBufferView(
				&v.toObject(), &n, &shared, &data) == nullptr)
			return false;
		n /= sizeof(T);
		p = (T *)data;
		return true;
	}
};

/** Everything that a drawing needs. */
struct drawing {
	canvas_draw d = {};
	plot_paint paint = {};
	std::vector<plot_stop> stops;
	std::vector<canvas_path> clips;
	std::vector<std::vector<float>> shapes;
	std::vector<float> path, dash;
	std::vector<uint32_t> part;
	canvas_pixels source = {};
	double v[N_COUNT];

	~drawing()
	{
		free(source.own);
	}
};

/** Read the path, the matrix and the line of a drawing. */
static bool read_drawing(CallArgs &args, unsigned at, drawing &out)
{
	numbers<double> list;
	numbers<float> path, dash;
	canvas_draw &d = out.d;
	const double *v = out.v;

	if (!list.read(args.get(at)) || list.n < N_COUNT ||
			!path.read(args.get(at + 1)))
		return false;
	memcpy(out.v, list.p, sizeof(out.v));
	d.path.n = std::min<double>(v[N_LENGTH], path.n);
	out.path.assign(path.p, path.p + d.path.n);
	d.path.p = out.path.data();
	d.path.even_odd = v[N_EVEN_ODD] != 0;
	memcpy(d.matrix, v + N_MATRIX, sizeof(d.matrix));
	d.stroke = v[N_STROKE] != 0;
	d.op = (canvas_operator)(int)v[N_OPERATOR];
	d.alpha = v[N_ALPHA];
	d.colour = (uint32_t)v[N_COLOUR];
	d.line_width = v[N_WIDTH];
	d.cap = v[N_CAP];
	d.join = v[N_JOIN];
	d.miter = v[N_MITER];
	d.dash_start = v[N_DASH_START];
	d.shadow = (uint32_t)v[N_SHADOW];
	d.shadow_blur = v[N_BLUR];
	d.shadow_x = v[N_SHADOW_X];
	d.shadow_y = v[N_SHADOW_Y];
	if (dash.read(args.get(at + 2)) && dash.n > 0) {
		out.dash.assign(dash.p, dash.p + dash.n);
		d.dash = out.dash.data();
		d.dash_count = dash.n;
	}
	return true;
}

/** Read the shapes that clip a drawing: a path, its length and its rule. */
static bool read_clips(JSContext *cx, HandleValue list, drawing &out)
{
	uint32_t count = 0;
	numbers<float> path;

	if (!list.isObject())
		return true;
	RootedObject o(cx, &list.toObject());
	RootedValue v(cx), n(cx), rule(cx);
	if (!JS::GetArrayLength(cx, o, &count))
		return false;
	for (uint32_t i = 0; i + 2 < count; i += 3) {
		if (!JS_GetElement(cx, o, i, &v) ||
				!JS_GetElement(cx, o, i + 1, &n) ||
				!JS_GetElement(cx, o, i + 2, &rule))
			return false;
		if (!path.read(v) || !n.isNumber())
			continue;
		path.n = std::min<double>(n.toNumber(), path.n);
		out.shapes.emplace_back(path.p, path.p + path.n);
		out.clips.push_back({ nullptr, (unsigned)path.n,
				rule.isTrue() });
	}
	for (size_t i = 0; i < out.clips.size(); i++)
		out.clips[i].p = out.shapes[i].data();
	out.d.clip = out.clips.data();
	out.d.clip_count = out.clips.size();
	return true;
}

/** Take a part of a picture, smaller if it is painted much smaller. A canvas
 * that is drawn on itself has to be copied. */
static void take_part(drawing &out, bool copy, int x, int y, int w, int h)
{
	plot_paint &t = out.paint;
	const canvas_pixels &s = out.source;
	const double *m = out.d.matrix;
	double wide = std::hypot(m[0], m[1]) * std::hypot(t.matrix[0],
			t.matrix[1]) * t.width;
	double high = std::hypot(m[2], m[3]) * std::hypot(t.matrix[2],
			t.matrix[3]) * t.height;

	if (!copy && x == 0 && w == s.w && s.stride == s.w && (t.sharp ||
			(wide * 2 > w && high * 2 > h))) {
		t.pixels = s.p + (size_t)y * s.stride;
		t.columns = w;
		t.rows = h;
		return;
	}
	out.part.resize((size_t)w * h);
	for (int i = 0; i < h; i++)
		memcpy(&out.part[(size_t)i * w], s.p + (size_t)(y + i) *
				s.stride + x, w * sizeof(uint32_t));
	while (!t.sharp && ((w > 1 && wide * 2 <= w) ||
			(h > 1 && high * 2 <= h))) {
		int a = w > 1 && wide * 2 <= w ? 2 : 1;
		int b = h > 1 && high * 2 <= h ? 2 : 1;
		int nw = w / a, nh = h / b;

		for (int j = 0; j < nh; j++)
			for (int i = 0; i < nw; i++) {
				uint32_t sum[4] = { 0, 0, 0, 0 };
				for (int k = 0; k < a * b; k++) {
					uint32_t p = out.part[(size_t)(j * b +
							k / a) * w + i * a +
							k % a];
					uint32_t q = p >> 24;
					for (int c = 0; c < 3; c++)
						sum[c] += (p >> c * 8 & 255) *
								q;
					sum[3] += q;
				}
				uint32_t p = 0, q = sum[3];
				for (int c = 0; c < 3 && q > 0; c++)
					p |= (sum[c] + q / 2) / q << c * 8;
				out.part[(size_t)j * nw + i] = p |
						(q + a * b / 2) / (a * b) <<
						24;
			}
		w = nw;
		h = nh;
	}
	t.pixels = out.part.data();
	t.columns = w;
	t.rows = h;
}

/** Read a gradient or a picture. Returns 0 if there is nothing to draw. */
static int read_paint(JSContext *cx, host_node *onto, HandleValue data,
		drawing &out)
{
	const double *v = out.v;
	plot_paint &t = out.paint;
	int kind = v[N_PAINT];

	if (kind < 0)
		return 1;
	t.type = (plot_paint_type)kind;
	for (int i = 0; i < 6; i++)
		t.matrix[i] = v[N_PAINT_MATRIX + i];
	t.x1 = v[N_X1];
	t.y1 = v[N_Y1];
	t.x2 = v[N_X2];
	t.y2 = v[N_Y2];
	t.r = v[N_R];
	t.focus_r = v[N_FOCUS_R];
	t.edge_x = (plot_edge)(int)v[N_EDGE_X];
	t.edge_y = (plot_edge)(int)v[N_EDGE_Y];
	t.sharp = v[N_SHARP] != 0;
	out.d.paint = &t;
	if (t.type != PLOT_PAINT_TILE) {
		numbers<float> stops;
		if (!stops.read(data) || stops.n < 5)
			return 0;
		for (size_t i = 0; i + 4 < stops.n; i += 5) {
			const float *s = stops.p + i;
			out.stops.push_back({ s[0], { s[1], s[2], s[3],
					s[4] } });
		}
		t.stop = out.stops.data();
		t.stop_count = out.stops.size();
		return 1;
	}
	host_node *n = engine_node(cx, data);
	if (n == nullptr)
		return -1;
	if (html_canvas_source((dom_node *)n, &out.source) != 1)
		return 0;
	double kx = v[N_SOURCE_W] > 0 ? out.source.w / v[N_SOURCE_W] : 1;
	double ky = v[N_SOURCE_H] > 0 ? out.source.h / v[N_SOURCE_H] : 1;
	int x = std::max(std::floor(v[N_FROM_X] * kx + 1e-4), 0.);
	int y = std::max(std::floor(v[N_FROM_Y] * ky + 1e-4), 0.);
	int w = std::min(std::ceil((v[N_FROM_X] + v[N_FROM_W]) * kx - 1e-4),
			(double)out.source.w) - x;
	int h = std::min(std::ceil((v[N_FROM_Y] + v[N_FROM_H]) * ky - 1e-4),
			(double)out.source.h) - y;
	if (w <= 0 || h <= 0)
		return 0;
	t.matrix[4] += t.matrix[0] * (x / kx) + t.matrix[2] * (y / ky);
	t.matrix[5] += t.matrix[1] * (x / kx) + t.matrix[3] * (y / ky);
	t.width = w / kx;
	t.height = h / ky;
	take_part(out, n == onto, x, y, w, h);
	return 1;
}

/** Draw: the element, the numbers, the path, dashes, the data of the paint and
 * the clipping shapes. */
static bool draw(JSContext *cx, unsigned argc, JS::Value *vp)
{
	CallArgs args = JS::CallArgsFromVp(argc, vp);
	host_node *n = engine_node(cx, args.get(0));
	drawing out;

	args.rval().setUndefined();
	if (n == nullptr || !read_drawing(args, 1, out) ||
			!read_clips(cx, args.get(5), out))
		return n != nullptr && !JS_IsExceptionPending(cx);
	int found = read_paint(cx, n, args.get(4), out);
	if (found < 1)
		return found == 0;
	if (!html_canvas_draw((dom_node *)n, &out.d)) {
		JS_ReportOutOfMemory(cx);
		return false;
	}
	return true;
}

/** Tell if a path covers a point: the numbers, the path, dashes, x and y. */
static bool covers(JSContext *cx, unsigned argc, JS::Value *vp)
{
	CallArgs args = JS::CallArgsFromVp(argc, vp);
	drawing out;

	args.rval().setBoolean(read_drawing(args, 0, out) &&
			html_canvas_hit(&out.d, args.get(3).toNumber(),
			args.get(4).toNumber()));
	return true;
}

/** Give an element a new canvas: the element, the width and the height. */
static bool resize(JSContext *cx, unsigned argc, JS::Value *vp)
{
	CallArgs args = JS::CallArgsFromVp(argc, vp);
	host_node *n = engine_node(cx, args.get(0));
	double w, h;

	if (n == nullptr || !JS::ToNumber(cx, args.get(1), &w) ||
			!JS::ToNumber(cx, args.get(2), &h))
		return false;
	args.rval().setBoolean(html_canvas_create((dom_node *)n,
			(int)std::min(w, 1e6), (int)std::min(h, 1e6)));
	return true;
}

/** Copy pixels to an array: the element, the array, x, y and the width. */
static bool get_pixels(JSContext *cx, unsigned argc, JS::Value *vp)
{
	CallArgs args = JS::CallArgsFromVp(argc, vp);
	host_node *n = engine_node(cx, args.get(0));
	numbers<uint32_t> to;
	int32_t w = args.get(4).isInt32() ? args.get(4).toInt32() : 0;

	if (n == nullptr)
		return false;
	if (to.read(args.get(1)) && w > 0)
		html_canvas_get((dom_node *)n, JS::ToInt32(
				args.get(2).toNumber()), JS::ToInt32(
				args.get(3).toNumber()), w, to.n / w, to.p);
	args.rval().setUndefined();
	return true;
}

/** Copy pixels from an array: the element, the array, its width, x, y and the
 * area of the array. */
static bool put_pixels(JSContext *cx, unsigned argc, JS::Value *vp)
{
	CallArgs args = JS::CallArgsFromVp(argc, vp);
	host_node *n = engine_node(cx, args.get(0));
	numbers<uint32_t> from;
	int32_t v[7];

	if (n == nullptr)
		return false;
	for (int i = 0; i < 7; i++)
		if (!JS::ToInt32(cx, args.get(i + 2), &v[i]))
			return false;
	args.rval().setUndefined();
	if (!from.read(args.get(1)) || v[0] <= 0 || v[3] < 0 || v[4] < 0 ||
			v[5] < 0 || v[6] < 0 || v[3] + v[5] > v[0] ||
			(size_t)(v[4] + v[6]) * v[0] > from.n)
		return true;
	html_canvas_put((dom_node *)n, from.p + (size_t)v[4] * v[0] + v[3],
			v[0], v[1] + v[3], v[2] + v[4], v[5], v[6]);
	return true;
}

/** Get the picture of an element: its state, width, height, and whether scripts
 * may not read its pixels. */
static bool picture(JSContext *cx, unsigned argc, JS::Value *vp)
{
	CallArgs args = JS::CallArgsFromVp(argc, vp);
	host_node *n = engine_node(cx, args.get(0));
	JS::RootedValueArray<4> v(cx);
	int size[2];

	if (n == nullptr)
		return false;
	v[0].setInt32(html_image_state((dom_node *)n, size));
	v[1].setInt32(size[0]);
	v[2].setInt32(size[1]);
	v[3].setBoolean(!html_image_readable((dom_node *)n));
	JSObject *array = JS::NewArrayObject(cx, v);
	if (array == nullptr)
		return false;
	args.rval().setObject(*array);
	return true;
}

/** Get the full address of the picture of an element, or an empty string. */
static bool picture_address(JSContext *cx, unsigned argc, JS::Value *vp)
{
	CallArgs args = JS::CallArgsFromVp(argc, vp);
	host_node *n = engine_node(cx, args.get(0));

	if (n == nullptr)
		return false;
	nsurl *url = html_image_address((dom_node *)n);
	JSString *s = JS_NewStringCopyZ(cx, url != nullptr ?
			nsurl_access(url) : "");
	if (url != nullptr)
		nsurl_unref(url);
	if (s == nullptr)
		return false;
	args.rval().setString(s);
	return true;
}

/** Make an array buffer of some memory. */
static bool give(JSContext *cx, CallArgs &args, const void *p, size_t size)
{
	RootedObject buffer(cx, JS::NewArrayBuffer(cx, size));

	if (buffer == nullptr)
		return false;
	if (size > 0) {
		JS::AutoCheckCannotGC nogc;
		bool shared;
		memcpy(JS::GetArrayBufferData(buffer, &shared, nogc), p, size);
	}
	args.rval().setObject(*buffer);
	return true;
}

/** Make a PNG file of a canvas. */
static bool png(JSContext *cx, unsigned argc, JS::Value *vp)
{
	CallArgs args = JS::CallArgsFromVp(argc, vp);
	host_node *n = engine_node(cx, args.get(0));
	size_t size = 0;

	if (n == nullptr)
		return false;
	unsigned char *data = html_canvas_png((dom_node *)n, &size);
	if (data == nullptr) {
		args.rval().setNull();
		return true;
	}
	bool ok = give(cx, args, data, size);
	free(data);
	return ok;
}

/** Read a string as UTF-8. */
static bool read_text(JSContext *cx, HandleValue v, std::string &out)
{
	JS::RootedString s(cx, JS::ToString(cx, v));

	if (s == nullptr)
		return false;
	JSLinearString *line = JS_EnsureLinearString(cx, s);
	if (line == nullptr)
		return false;
	out.resize(JS::GetDeflatedUTF8StringLength(line));
	JS::DeflateStringToUTF8Buffer(line, out);
	return true;
}

/** Read the font of a drawing context: the families with a line for each, the
 * size, the weight, the slant, the space of letters and words, and whether the
 * text goes from right to left. */
static bool read_font(JSContext *cx, CallArgs &args, std::string &families,
		std::string &text, host_font &font)
{
	double v[6];

	if (!read_text(cx, args.get(1), families) ||
			!read_text(cx, args.get(8), text))
		return false;
	for (int i = 0; i < 6; i++)
		if (!JS::ToNumber(cx, args.get(i + 2), &v[i]))
			return false;
	font = { families.c_str(), v[0], (int)v[1], (int)v[2], v[3], v[4],
			v[5] != 0 };
	return true;
}

/** Get the outline of a text as a path. */
static bool outline(JSContext *cx, unsigned argc, JS::Value *vp)
{
	CallArgs args = JS::CallArgsFromVp(argc, vp);
	host_node *n = engine_node(cx, args.get(0));
	std::string families, text;
	unsigned int count = 0;
	host_font font;

	if (n == nullptr || !read_font(cx, args, families, text, font))
		return false;
	float *path = host_outline(n, &font, text.data(), text.size(),
			&count);
	bool ok = give(cx, args, path, count * sizeof(float));
	free(path);
	return ok;
}

/** Measure a text: its width, and the ascent and descent of the font. */
static bool measure(JSContext *cx, unsigned argc, JS::Value *vp)
{
	CallArgs args = JS::CallArgsFromVp(argc, vp);
	host_node *n = engine_node(cx, args.get(0));
	JS::RootedValueArray<5> v(cx);
	std::string families, text;
	host_font font;
	double out[5];

	if (n == nullptr || !read_font(cx, args, families, text, font))
		return false;
	host_measure(n, &font, text.data(), text.size(), out);
	for (int i = 0; i < 5; i++)
		v[i].setNumber(out[i]);
	JSObject *array = JS::NewArrayObject(cx, v);
	if (array == nullptr)
		return false;
	args.rval().setObject(*array);
	return true;
}

/** Give a picture a name: the document, the name and the data address. */
static bool name_blob(JSContext *cx, unsigned argc, JS::Value *vp)
{
	CallArgs args = JS::CallArgsFromVp(argc, vp);
	host_node *n = engine_node(cx, args.get(0));
	std::string name, address;

	if (n == nullptr || !read_text(cx, args.get(1), name) ||
			!read_text(cx, args.get(2), address))
		return false;
	host_name_blob(n, name.data(), name.size(), address.data(),
			address.size());
	args.rval().setUndefined();
	return true;
}

/** Get a colour as a number with red in the lowest byte, -1 if it is wrong, or
 * -2 if it depends on the colour of the text. */
static bool read_colour(JSContext *cx, unsigned argc, JS::Value *vp)
{
	CallArgs args = JS::CallArgsFromVp(argc, vp);
	std::string text;
	uint32_t c = 0;

	if (!read_text(cx, args.get(0), text))
		return false;
	int kind = host_colour(text.c_str(), &c);
	args.rval().setNumber(kind == 1 ? (double)c : kind == 0 ? -1. : -2.);
	return true;
}

const JSFunctionSpec canvas_functions[] = {
	JS_FN("canvasColour", read_colour, 1, 0),
	JS_FN("canvasCovers", covers, 5, 0),
	JS_FN("canvasDraw", draw, 6, 0),
	JS_FN("canvasGet", get_pixels, 5, 0),
	JS_FN("canvasMeasure", measure, 9, 0),
	JS_FN("canvasOutline", outline, 9, 0),
	JS_FN("canvasPNG", png, 1, 0),
	JS_FN("canvasPut", put_pixels, 9, 0),
	JS_FN("canvasSize", resize, 3, 0),
	JS_FN("nameBlob", name_blob, 3, 0),
	JS_FN("picture", picture, 1, 0),
	JS_FN("pictureAddress", picture_address, 1, 0),
	JS_FS_END
};
