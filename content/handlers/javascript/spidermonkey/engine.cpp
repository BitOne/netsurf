/*
 * This file is part of NetSurf, http://www.netsurf-browser.org/
 *
 * NetSurf is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; version 2 of the License.
 */

/**
 * \file
 * Script engine built on SpiderMonkey, the engine of Firefox.
 *
 * There is one context. Each document has a global object. All global objects
 * share a compartment, so frames can use each other directly.
 *
 * A node has at most one wrapper object. The wrapper holds a reference to the
 * node. The node points to the wrapper without keeping it alive. A wrapper
 * that carries script state lives as long as any wrapper of the same tree.
 */

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <string>
#include <algorithm>
#include <unordered_set>
#include <vector>
#include <sys/random.h>

#include <jsapi.h>
#include <jsfriendapi.h>
#include <js/Array.h>
#include <js/ArrayBuffer.h>
#include <js/CharacterEncoding.h>
#include <js/CompilationAndEvaluation.h>
#include <js/ContextOptions.h>
#include <js/Conversions.h>
#include <js/Exception.h>
#include <js/experimental/JSStencil.h>
#include <js/experimental/TypedData.h>
#include <js/GCAPI.h>
#include <js/GlobalObject.h>
#include <js/Initialization.h>
#include <js/Modules.h>
#include <js/Object.h>
#include <js/Promise.h>
#include <js/PropertyAndElement.h>
#include <js/SourceText.h>
#include <js/String.h>
#include <js/TracingAPI.h>
#include <js/StructuredClone.h>
#include <js/Warnings.h>

#include "canvas_script.h"
#include "media_script.h"
#include "host.h"
#include "script_cache.h"
#include "selectors.h"

extern "C" {
#include <nsutils/time.h>
#include "content/quiet.h"
#include "utils/errors.h"
#include "javascript/js.h"
#include "javascript/content.h"
}

#include "crypto_script.h"

#include "prelude.js.inc"

using JS::CallArgs;
using JS::HandleObject;
using JS::HandleValue;
using JS::RootedObject;
using JS::RootedString;
using JS::RootedValue;

enum { NODE_SLOT, DATA_SLOT, KEEP_SLOT, XML_SLOT, NODE_SLOTS };

struct request_state;

/** The script side of a document. */
/** The prototype for a kind of node, found before. */
struct known_proto {
	char key[23];
	unsigned char length = 0;
	JS::Heap<JSObject *> proto;
};

#define KNOWN_PROTOS 64

struct jsthread {
	JS::PersistentRootedObject global;
	JS::Heap<JSObject *> handlers;
	JS::Heap<JSObject *> protos;
	known_proto known_protos[KNOWN_PROTOS];
	browser_window *bw = nullptr;
	html_content *content = nullptr;
	host_node *document = nullptr;
	std::unordered_set<request_state *> requests;
	int in_use = 0;
	int watch = 0;
	bool closed = false;
	bool destroy = false;
	bool sheets_pending = false;
	bool inner = false;
	jsthread *owner = nullptr;
	std::unordered_set<jsthread *> workers;
	uint32_t id = 0;	/**< stands for the window on other sites */
	std::string origin;	/**< as in MessageEvent, or "null" */
};

struct jsheap {
	int timeout;
};

/** A request that waits for its answer. */
struct request_state {
	jsthread *thread;
	JS::PersistentRootedObject callback;
	void *handle = nullptr;
};

static JSContext *context;
static std::unordered_set<jsthread *> live_threads;
static JS::PersistentRootedObject *first_global;
static RefPtr<JS::Stencil> *prelude_stencil;
static script_cache_entry prelude_entry;
static bool prelude_learns;	/**< the first page collects its functions */
static std::unordered_set<host_node *> *traced_roots;
static int depth;
static uint32_t version;
static bool collect_planned;

/** How often a function runs before the engine optimises it. With the usual
 * 1500 the work for functions that only run while a page loads is lost. */
#define ION_USES 3000

/* Wrappers */

static void node_finalize(JS::GCContext *gc, JSObject *o);
static void node_trace(JSTracer *trc, JSObject *o);
static bool node_add(JSContext *cx, HandleObject o, JS::HandleId id,
		HandleValue v);

static const JSClassOps node_ops = {
	node_add, nullptr, nullptr, nullptr, nullptr, nullptr, node_finalize,
	nullptr, nullptr, node_trace
};

static const JSClass node_class = {
	"Node", JSCLASS_HAS_RESERVED_SLOTS(NODE_SLOTS) |
			JSCLASS_IS_DOMJSCLASS | JSCLASS_FOREGROUND_FINALIZE,
	&node_ops
};

static void global_finalize(JS::GCContext *gc, JSObject *o);
static void global_trace(JSTracer *trc, JSObject *o);

static const JSClassOps global_ops = {
	nullptr, nullptr, nullptr, JS_NewEnumerateStandardClasses,
	JS_ResolveStandardClass, JS_MayResolveStandardClass, global_finalize,
	nullptr, nullptr, global_trace
};

static const JSClass global_class = {
	"Window", JSCLASS_GLOBAL_FLAGS | JSCLASS_FOREGROUND_FINALIZE,
	&global_ops
};

/** Get the node of a wrapper, or NULL if the value is something else. */
static host_node *node_of(const JS::Value &v)
{
	if (!v.isObject() || JS::GetClass(&v.toObject()) != &node_class)
		return nullptr;
	return (host_node *)JS::GetReservedSlot(&v.toObject(), NODE_SLOT)
			.toPrivate();
}

/** Drop the node of a wrapper that goes away. */
static void node_finalize(JS::GCContext *gc, JSObject *o)
{
	JS::Value v = JS::GetReservedSlot(o, NODE_SLOT);

	if (v.isUndefined())
		return;
	host_node *n = (host_node *)v.toPrivate();
	if (n == nullptr)
		return;
	if (host_object(n) == o)
		host_set_object(n, nullptr);
	host_unref(n);
}

/** Note that a script added a property to a wrapper. */
static bool node_add(JSContext *cx, HandleObject o, JS::HandleId id,
		HandleValue v)
{
	JS::SetReservedSlot(o, KEEP_SLOT, JS::TrueValue());
	return true;
}

/** Keep a wrapper that is used as a key. */
static bool preserve_wrapper(JSContext *cx, HandleObject o)
{
	if (JS::GetClass(o) == &node_class)
		JS::SetReservedSlot(o, KEEP_SLOT, JS::TrueValue());
	return true;
}

/** Tell that no wrapper was released early. */
static bool wrapper_released(HandleObject o)
{
	return false;
}

/** Mark the wrapper of a node. */
static void trace_wrapper(JSTracer *trc, host_node *n, bool always)
{
	JSObject *o = (JSObject *)host_object(n);

	if (o == nullptr)
		return;
	if (always || !JS::GetReservedSlot(o, DATA_SLOT).isUndefined() ||
			JS::GetReservedSlot(o, KEEP_SLOT).isTrue())
		js::UnsafeTraceManuallyBarrieredEdge(trc, &o, "tree");
}

/** Get the parent of a node, or the element of a shadow root. */
static host_node *outer_node(host_node *n)
{
	host_node *parent = host_parent(n);

	return parent != nullptr ? parent : host_shadow_host(n);
}

/** Get the next node below a root. A shadow root comes before the children of
 * its element. */
static host_node *next_with_shadows(host_node *n, host_node *root)
{
	host_node *next = host_shadow(n), *host;

	if (next == nullptr)
		next = host_first(n);
	while (next == nullptr && n != nullptr && n != root) {
		host = host_shadow_host(n);
		next = host != nullptr ? host_first(host) : host_next(n);
		if (next == nullptr)
			n = outer_node(n);
	}
	return next;
}

/** Keep the wrappers of a tree that carry state. */
static void node_trace(JSTracer *trc, JSObject *o)
{
	JS::Value v = JS::GetReservedSlot(o, NODE_SLOT);

	if (!trc->isMarkingTracer() || v.isUndefined() ||
			v.toPrivate() == nullptr)
		return;
	host_node *root = (host_node *)v.toPrivate(), *next;
	while ((next = outer_node(root)) != nullptr)
		root = next;
	if (host_type(root) != 9 && host_document(root) != nullptr)
		trace_wrapper(trc, host_document(root), true);
	if (!traced_roots->insert(root).second)
		return;
	trace_wrapper(trc, root, true);
	for (host_node *n = next_with_shadows(root, root); n != nullptr;
			n = next_with_shadows(n, root))
		trace_wrapper(trc, n, false);
}

/** Forget the trees seen by the last collection. */
static void on_gc(JSContext *cx, JSGCStatus status, JS::GCReason reason,
		void *data)
{
	traced_roots->clear();
}

/** Get the document state of a global object. */
static jsthread *thread_of(JSObject *global)
{
	JS::Value v = JS::GetReservedSlot(global, 0);

	return v.isUndefined() ? nullptr : (jsthread *)v.toPrivate();
}

/** Free the state of a document with its global object. */
static void global_finalize(JS::GCContext *gc, JSObject *o)
{
	delete thread_of(o);
}

/** Mark the objects that the state of a document holds. */
static void global_trace(JSTracer *trc, JSObject *o)
{
	jsthread *t = thread_of(o);

	JS_GlobalObjectTraceHook(trc, o);
	if (t != nullptr) {
		JS::TraceEdge(trc, &t->handlers, "handlers");
		JS::TraceEdge(trc, &t->protos, "protos");
		for (known_proto &k : t->known_protos)
			JS::TraceEdge(trc, &k.proto, "proto");
	}
}

/** Get the document state of the running script. */
static jsthread *current(JSContext *cx)
{
	return thread_of(JS::CurrentGlobalOrNull(cx));
}

/** Write the key of the prototype for a node, return its length. */
static size_t proto_key(host_node *n, char *key, size_t space,
		const char **other)
{
	host_text name = {}, ns = {};
	size_t length = 0;
	int type = host_type(n);

	*other = "?";
	if (type == 11 && host_shadow_host(n) != nullptr)
		return snprintf(key, space, "#shadow");
	if (type != 1)
		return snprintf(key, space, "#%d", type);
	host_name(n, 'n', &name);
	if (!host_name(n, 's', &ns)) {
		host_text_free(&name);
		return 0;
	}
	if (ns.length == 28 && memcmp(ns.data,
			"http://www.w3.org/1999/xhtml", 28) == 0) {
		*other = memchr(name.data, '-', name.length) != nullptr ?
				"?custom" : "?html";
		for (size_t i = 0; i < name.length && length < space - 1; i++) {
			char c = name.data[i];
			key[length++] = c >= 'a' && c <= 'z' ? c - 32 : c;
		}
	} else if (ns.length == 26 && memcmp(ns.data,
			"http://www.w3.org/2000/svg", 26) == 0) {
		*other = "?svg";
		memcpy(key, "svg:", 4);
		length = 4;
		for (size_t i = 0; i < name.length && length < space - 1; i++)
			key[length++] = name.data[i];
	}
	key[length] = 0;
	host_text_free(&name);
	host_text_free(&ns);
	return length;
}

/** Find the prototype for a node. */
static bool find_proto(JSContext *cx, jsthread *t, host_node *n,
		JS::MutableHandleObject out)
{
	RootedObject protos(cx, t->protos);
	RootedValue v(cx);
	char key[64];
	const char *other;
	known_proto *known = nullptr;
	size_t length;

	if (host_type(n) == 3) {
		strcpy(key, "#3");
		length = 2;
		other = "?";
	} else {
		length = proto_key(n, key, sizeof(key), &other);
	}
	if (length > 0 && length <= sizeof(known->key)) {
		known = &t->known_protos[(length * 7 + key[0] +
				key[length - 1] * 5 + key[length / 2] * 3) %
				KNOWN_PROTOS];
		if (known->length == length &&
				memcmp(known->key, key, length) == 0) {
			out.set(known->proto);
			return true;
		}
	}
	if (length > 0 && !JS_GetProperty(cx, protos, key, &v))
		return false;
	if (!v.isObject() && !JS_GetProperty(cx, protos, other, &v))
		return false;
	out.set(v.isObject() ? &v.toObject() : nullptr);
	if (known != nullptr && v.isObject()) {
		memcpy(known->key, key, length);
		known->length = length;
		known->proto = &v.toObject();
	}
	return true;
}

/** Get or make the wrapper of a node. */
static bool wrap(JSContext *cx, host_node *n, JS::MutableHandleValue out)
{
	if (n == nullptr) {
		out.setNull();
		return true;
	}
	JSObject *have = (JSObject *)host_object(n);
	if (have != nullptr) {
		out.setObject(*have);
		return true;
	}
	host_node *doc = host_document(n);
	RootedObject realm(cx, doc != nullptr ? (JSObject *)host_object(doc) :
			nullptr);
	if (realm == nullptr)
		realm = JS::CurrentGlobalOrNull(cx);
	JSAutoRealm in(cx, realm);
	RootedObject proto(cx);
	jsthread *t = current(cx);
	if (t == nullptr || t->protos == nullptr)
		t = nullptr;
	if (t != nullptr && !find_proto(cx, t, n, &proto))
		return false;
	JSObject *o = JS_NewObjectWithGivenProto(cx, &node_class, proto);
	if (o == nullptr)
		return false;
	host_ref(n);
	JS::SetReservedSlot(o, NODE_SLOT, JS::PrivateValue(n));
	JS::SetReservedSlot(o, KEEP_SLOT, JS::FalseValue());
	host_set_object(n, o);
	out.setObject(*o);
	return true;
}

/** Wrap a node and drop the reference that came with it. */
static bool wrap_new(JSContext *cx, host_node *n, JS::MutableHandleValue out)
{
	bool ok = wrap(cx, n, out);

	if (n != nullptr)
		host_unref(n);
	return ok;
}

/* Text */

/** Make a script string of UTF-8 text. */
static bool new_string(JSContext *cx, const char *s, size_t length,
		JS::MutableHandleValue out, bool atom = false)
{
	JSString *result;
	size_t i = 0;

	while (i < length && (signed char)s[i] >= 0)
		i++;
	if (i == length) {
		result = atom ? JS_AtomizeStringN(cx, s, length) :
				JS_NewStringCopyN(cx, s, length);
	} else {
		size_t units;
		JS::TwoByteCharsZ chars = JS::LossyUTF8CharsToNewTwoByteCharsZ(
				cx, JS::UTF8Chars(s, length), &units,
				js::MallocArena);
		if (!chars)
			return false;
		result = JS_NewUCStringCopyN(cx, chars.get(), units);
		js_free(chars.get());
	}
	if (result == nullptr)
		return false;
	out.setString(result);
	return true;
}

/** Make a script string of a text and free the text. */
static bool give_text(JSContext *cx, host_text *t, JS::MutableHandleValue out,
		bool atom = false)
{
	bool ok = new_string(cx, t->data, t->length, out, atom);

	host_text_free(t);
	return ok;
}

/** UTF-8 copy of a script value. */
class utf8 {
	char small[256];
	char *large = nullptr;

public:
	const char *s = nullptr;
	size_t n = 0;

	utf8() = default;
	utf8(const utf8 &) = delete;

	~utf8()
	{
		free(large);
	}

	bool get(JSContext *cx, HandleValue v)
	{
		RootedString str(cx, v.isString() ? v.toString() :
				JS::ToString(cx, v));
		if (str == nullptr)
			return false;
		size_t space = JS::GetStringLength(str) * 3 + 1;
		char *to = small;
		if (space > sizeof(small)) {
			to = large = (char *)malloc(space);
			if (to == nullptr) {
				JS_ReportOutOfMemory(cx);
				return false;
			}
		}
		auto done = JS_EncodeStringToUTF8BufferPartial(cx, str,
				mozilla::Span<char>(to, space - 1));
		if (done.isNothing())
			return false;
		n = std::get<1>(*done);
		to[n] = 0;
		s = to;
		return true;
	}

	bool optional(JSContext *cx, HandleValue v)
	{
		return v.isNullOrUndefined() || get(cx, v);
	}
};

/* Errors and calls */

/** Call a function of the prelude. */
static bool call_handler(JSContext *cx, jsthread *t, const char *name,
		const JS::HandleValueArray &args, JS::MutableHandleValue out)
{
	RootedObject handlers(cx, t->handlers);

	return JS_CallFunctionName(cx, handlers, name, args, out);
}

/** Throw a DOM error. */
static bool dom_error(JSContext *cx, int code)
{
	JS::RootedValueArray<1> args(cx);
	RootedValue error(cx);

	args[0].setInt32(code);
	if (call_handler(cx, current(cx), "error", args, &error))
		JS_SetPendingException(cx, error);
	return false;
}

/** Give the pending error to the page. */
static void report(JSContext *cx)
{
	JS::ExceptionStack stack(cx);

	if (!JS_IsExceptionPending(cx) ||
			!JS::StealPendingExceptionStack(cx, &stack))
		return;
	JS::ErrorReportBuilder builder(cx);
	if (!builder.init(cx, stack, JS::ErrorReportBuilder::NoSideEffects)) {
		JS_ClearPendingException(cx);
		return;
	}
	JSErrorReport *r = builder.report();
	std::string line = std::string(builder.toStringResult().c_str()) +
			" (" + (r->filename ? r->filename.c_str() : "") + ":" +
			std::to_string(r->lineno) + ")";
	JS::RootedObject frames(cx, stack.stack());
	JS::RootedString trace(cx);
	if (frames && JS::BuildStackString(cx, nullptr, frames, &trace)) {
		JS::UniqueChars text = JS_EncodeStringToUTF8(cx, trace);
		if (text)
			line += std::string("\n") + text.get();
	}
	host_log(line.c_str());
	jsthread *t = current(cx);
	if (t == nullptr || t->handlers == nullptr)
		return;
	JS::RootedValueArray<5> args(cx);
	RootedValue unused(cx);
	args[0].set(stack.exception());
	new_string(cx, builder.toStringResult().c_str(),
			strlen(builder.toStringResult().c_str()), args[1]);
	new_string(cx, r->filename ? r->filename.c_str() : "", r->filename ?
			strlen(r->filename.c_str()) : 0, args[2]);
	args[3].setInt32(r->lineno);
	args[4].setInt32(r->column.oneOriginValue());
	if (!call_handler(cx, t, "report", args, &unused))
		JS_ClearPendingException(cx);
}

/** Note a promise that failed without a reader, or that got one later. */
static void on_rejection(JSContext *cx, bool, JS::HandleObject promise,
		JS::PromiseRejectionHandlingState state, void *)
{
	jsthread *t = current(cx);

	if (t == nullptr || t->handlers == nullptr || t->closed)
		return;
	JS::RootedValueArray<3> args(cx);
	RootedValue unused(cx);
	args[0].setObject(*promise);
	args[1].setUndefined();
	args[2].setBoolean(state == JS::PromiseRejectionHandlingState::Handled);
	{
		JS::RootedObject inner(cx, promise);
		if (JS::GetPromiseState(inner) == JS::PromiseState::Rejected)
			args[1].set(JS::GetPromiseResult(inner));
	}
	if (!JS_WrapValue(cx, args[0]) || !JS_WrapValue(cx, args[1]) ||
			!call_handler(cx, t, "rejection", args, &unused))
		JS_ClearPendingException(cx);
}

static void free_thread(jsthread *t);

/** Work in a document for the length of a block. */
class enter {
	jsthread *t;
	JSAutoRealm realm;
	uint64_t start;

public:
	explicit enter(jsthread *thread) : t(thread),
			realm(context, thread->global)
	{
		t->in_use++;
		if (depth == 0)
			nsu_getmonotonic_ms(&start);
		depth++;
		version++;
	}

	~enter()
	{
		if (JS_IsExceptionPending(context))
			report(context);
		if (depth == 1) {
			uint64_t end;
			js::RunJobs(context);
			nsu_getmonotonic_ms(&end);
			quiet_scripts(end - start);
		}
		depth--;
		t->in_use--;
	}
};

/** Free a document state that nobody uses any more. */
static void leave(jsthread *t)
{
	if (t->destroy && t->in_use == 0)
		free_thread(t);
}

/** Get the node of "this" or throw. */
static host_node *self(JSContext *cx, const CallArgs &args)
{
	host_node *n = node_of(args.thisv());

	if (n == nullptr)
		JS_ReportErrorASCII(cx, "Illegal invocation");
	return n;
}

/** Tell the prelude about a change if it asked for that. */
static bool changed(JSContext *cx, int kind, HandleValue target,
		HandleValue node, HandleValue old)
{
	jsthread *t = current(cx);

	version++;
	if ((t->watch & (kind <= 2 ? 1 : kind == 3 ? 2 : 4)) == 0)
		return true;
	JS::RootedValueArray<4> args(cx);
	RootedValue unused(cx);
	args[0].setInt32(kind);
	args[1].set(target);
	args[2].set(node);
	args[3].set(old);
	return call_handler(cx, t, "changed", args, &unused);
}

/* Members of nodes. They work on "this". */

/** Make a getter that follows a link of the tree. */
template <host_node *(*link)(host_node *), bool elements>
static bool get_link(JSContext *cx, unsigned argc, JS::Value *vp)
{
	CallArgs args = JS::CallArgsFromVp(argc, vp);
	host_node *n = self(cx, args);

	if (n == nullptr)
		return false;
	n = link(n);
	if (elements) {
		auto next = link == host_first ? host_next : link ==
				host_last ? host_previous : link;
		while (n != nullptr && host_type(n) != 1)
			n = next == host_parent ? nullptr : next(n);
	}
	return wrap(cx, n, args.rval());
}

/** Get ownerDocument. */
static bool get_owner(JSContext *cx, unsigned argc, JS::Value *vp)
{
	CallArgs args = JS::CallArgsFromVp(argc, vp);
	host_node *n = self(cx, args);

	if (n == nullptr)
		return false;
	return wrap(cx, host_type(n) == 9 ? nullptr : host_document(n),
			args.rval());
}

/** Get nodeType. */
static bool get_type(JSContext *cx, unsigned argc, JS::Value *vp)
{
	CallArgs args = JS::CallArgsFromVp(argc, vp);
	host_node *n = self(cx, args);

	if (n == nullptr)
		return false;
	args.rval().setInt32(host_type(n));
	return true;
}

/** Tell if an element is an HTML element. */
static bool is_html(host_node *n)
{
	host_text ns = {};
	bool result = host_type(n) == 1 && host_name(n, 's', &ns) &&
			ns.length == 28 && memcmp(ns.data,
			"http://www.w3.org/1999/xhtml", 28) == 0;

	host_text_free(&ns);
	return result;
}

/** Get a name. The part is n, l, p, s or t for the tag name. */
template <char part>
static bool get_name(JSContext *cx, unsigned argc, JS::Value *vp)
{
	CallArgs args = JS::CallArgsFromVp(argc, vp);
	host_node *n = self(cx, args);
	host_text t = {};

	if (n == nullptr)
		return false;
	if (!host_name(n, part == 'p' || part == 's' ? part : 'n', &t)) {
		args.rval().setNull();
		return true;
	}
	if (part == 'p' || part == 's' || host_type(n) != 1)
		return give_text(cx, &t, args.rval(), true);
	std::string s(t.data, t.length);
	host_text_free(&t);
	bool html = is_html(n);
	if (part == 't' && s.find(':') == std::string::npos &&
			host_name(n, 'p', &t)) {
		s = std::string(t.data, t.length) + ":" + s;
		host_text_free(&t);
	}
	if (part == 'l') {
		size_t colon = s.find(':');
		if (colon != std::string::npos && host_name(n, 'p', &t)) {
			host_text_free(&t);
			s = s.substr(colon + 1);
		}
		if (html)
			for (char &c : s)
				c = tolower((unsigned char)c);
	} else if (html) {
		RootedValue doc(cx);
		if (!wrap(cx, host_document(n), &doc))
			return false;
		bool xml = JS::GetReservedSlot(&doc.toObject(), XML_SLOT)
				.isTrue();
		for (char &c : s)
			c = xml ? tolower((unsigned char)c) :
					toupper((unsigned char)c);
	}
	return new_string(cx, s.data(), s.size(), args.rval(), true);
}

/** Get nodeValue. */
static bool get_value(JSContext *cx, unsigned argc, JS::Value *vp)
{
	CallArgs args = JS::CallArgsFromVp(argc, vp);
	host_node *n = self(cx, args);
	host_text t = {};

	if (n == nullptr)
		return false;
	int type = host_type(n);
	if (type == 1 || type >= 9) {
		args.rval().setNull();
		return true;
	}
	if (!host_value(n, &t))
		return new_string(cx, "", 0, args.rval());
	return give_text(cx, &t, args.rval());
}

/** Set nodeValue. */
static bool set_value(JSContext *cx, unsigned argc, JS::Value *vp)
{
	CallArgs args = JS::CallArgsFromVp(argc, vp);
	host_node *n = self(cx, args);
	utf8 s;

	if (n == nullptr || !s.optional(cx, args.get(0)))
		return false;
	int type = host_type(n);
	args.rval().setUndefined();
	if (type == 1 || type >= 9)
		return true;
	if (current(cx)->watch & 4) {
		RootedValue old(cx);
		host_text t = {};
		if (host_value(n, &t) && !give_text(cx, &t, &old))
			return false;
		if (!changed(cx, 4, args.thisv(), JS::NullHandleValue, old))
			return false;
	}
	version++;
	int code = host_set_value(n, s.s != nullptr ? s.s : "", s.n);
	return code == 0 || dom_error(cx, code);
}

/** Get textContent. */
static bool get_text(JSContext *cx, unsigned argc, JS::Value *vp)
{
	CallArgs args = JS::CallArgsFromVp(argc, vp);
	host_node *n = self(cx, args);
	host_text t = {};

	if (n == nullptr)
		return false;
	int type = host_type(n);
	if (type == 9 || type == 10) {
		args.rval().setNull();
		return true;
	}
	if (type != 1 && type != 11)
		return get_value(cx, argc, vp);
	host_node *first = host_first(n);
	if (first != nullptr && host_next(first) == nullptr &&
			host_type(first) == 3 && host_value(first, &t))
		return give_text(cx, &t, args.rval());
	std::string s;
	for (host_node *d = next_in_tree(n, n); d != nullptr;
			d = next_in_tree(d, n)) {
		if ((host_type(d) == 3 || host_type(d) == 4) &&
				host_value(d, &t)) {
			s.append(t.data, t.length);
			host_text_free(&t);
		}
	}
	return new_string(cx, s.data(), s.size(), args.rval());
}

/** Let custom elements react to a change before the script goes on. */
static bool settle(JSContext *cx)
{
	jsthread *t = current(cx);
	JS::RootedValueArray<1> args(cx);
	RootedValue unused(cx);

	return (t->watch & 8) == 0 ||
			call_handler(cx, t, "settle", args, &unused);
}

/** Remove all children and tell the prelude about each if needed. */
static bool clear(JSContext *cx, HandleValue parent)
{
	host_node *n = node_of(parent), *child;
	RootedValue v(cx);

	while ((child = host_first(n)) != nullptr) {
		bool told = (current(cx)->watch & 1) != 0;
		if ((told || host_first(child) != nullptr ||
				host_object(child) != nullptr) &&
				!wrap(cx, child, &v))
			return false;
		if (told && !changed(cx, 2, parent, v, JS::NullHandleValue))
			return false;
		if (host_parent(child) != n)
			continue;
		int code = host_remove(n, child);
		if (code != 0)
			return dom_error(cx, code);
	}
	version++;
	return settle(cx);
}

/** Insert a node and tell the prelude. */
static bool insert(JSContext *cx, HandleValue parent, HandleValue child,
		host_node *before)
{
	host_node *p = node_of(parent), *c = node_of(child);
	bool told = (current(cx)->watch & 1) != 0;
	std::vector<host_node *> added;
	RootedValue v(cx);

	version++;
	if (told && host_parent(c) != nullptr) {
		RootedValue old(cx);
		if (!wrap(cx, host_parent(c), &old) || !changed(cx, 2, old,
				child, JS::NullHandleValue))
			return false;
	}
	if (told && host_type(c) == 11) {
		for (host_node *n = host_first(c); n != nullptr;
				n = host_next(n))
			added.push_back(n);
	} else if (told) {
		added.push_back(c);
	}
	int code = host_insert(p, c, before);
	if (code != 0)
		return dom_error(cx, code);
	for (host_node *n : added)
		if (!wrap(cx, n, &v) || !changed(cx, 1, parent, v,
				JS::NullHandleValue))
			return false;
	return settle(cx);
}

/** Set textContent. */
static bool set_text(JSContext *cx, unsigned argc, JS::Value *vp)
{
	CallArgs args = JS::CallArgsFromVp(argc, vp);
	host_node *n = self(cx, args), *text = nullptr;
	RootedValue child(cx);
	utf8 s;

	if (n == nullptr)
		return false;
	int type = host_type(n);
	if (type != 1 && type != 11)
		return type >= 9 ? true : set_value(cx, argc, vp);
	if (!s.optional(cx, args.get(0)))
		return false;
	args.rval().setUndefined();
	if (!clear(cx, args.thisv()))
		return false;
	if (s.n == 0)
		return true;
	int code = host_create(host_document(n), 't', nullptr, 0, s.s, s.n,
			&text);
	if (code != 0)
		return dom_error(cx, code);
	return wrap_new(cx, text, &child) && insert(cx, args.thisv(), child,
			nullptr);
}

/** Read a node argument or throw. */
static host_node *node_argument(JSContext *cx, HandleValue v)
{
	host_node *n = node_of(v);

	if (n == nullptr)
		JS_ReportErrorASCII(cx, "Argument is not a Node");
	return n;
}

/* exported function documented in canvas_script.h */
host_node *engine_node(JSContext *cx, HandleValue v)
{
	return node_argument(cx, v);
}

/** Implement appendChild. */
static bool append_child(JSContext *cx, unsigned argc, JS::Value *vp)
{
	CallArgs args = JS::CallArgsFromVp(argc, vp);

	if (self(cx, args) == nullptr ||
			node_argument(cx, args.get(0)) == nullptr)
		return false;
	if (!insert(cx, args.thisv(), args.get(0), nullptr))
		return false;
	args.rval().set(args.get(0));
	return true;
}

/** Implement insertBefore. */
static bool insert_before(JSContext *cx, unsigned argc, JS::Value *vp)
{
	CallArgs args = JS::CallArgsFromVp(argc, vp);
	host_node *n = self(cx, args), *child, *before = nullptr;

	if (n == nullptr)
		return false;
	child = node_argument(cx, args.get(0));
	if (child == nullptr)
		return false;
	if (!args.get(1).isNullOrUndefined()) {
		before = node_argument(cx, args.get(1));
		if (before == nullptr)
			return false;
		if (host_parent(before) != n)
			return dom_error(cx, 8);
		if (before == child)
			before = host_next(child);
	}
	if (!insert(cx, args.thisv(), args.get(0), before))
		return false;
	args.rval().set(args.get(0));
	return true;
}

/** Implement removeChild. */
static bool remove_child(JSContext *cx, unsigned argc, JS::Value *vp)
{
	CallArgs args = JS::CallArgsFromVp(argc, vp);
	host_node *n = self(cx, args), *child;

	if (n == nullptr)
		return false;
	child = node_argument(cx, args.get(0));
	if (child == nullptr)
		return false;
	if (host_parent(child) != n)
		return dom_error(cx, 8);
	if (!changed(cx, 2, args.thisv(), args.get(0), JS::NullHandleValue))
		return false;
	int code = host_remove(n, child);
	if (code != 0)
		return dom_error(cx, code);
	args.rval().set(args.get(0));
	return settle(cx);
}

/** Implement cloneNode without the state that scripts added. */
static bool clone_node(JSContext *cx, unsigned argc, JS::Value *vp)
{
	CallArgs args = JS::CallArgsFromVp(argc, vp);
	host_node *n = self(cx, args);

	return n != nullptr && wrap_new(cx, host_clone(n,
			JS::ToBoolean(args.get(0))), args.rval());
}

/** Implement contains. */
static bool contains(JSContext *cx, unsigned argc, JS::Value *vp)
{
	CallArgs args = JS::CallArgsFromVp(argc, vp);
	host_node *n = self(cx, args), *other = node_of(args.get(0));

	if (n == nullptr)
		return false;
	while (other != nullptr && other != n)
		other = host_parent(other);
	args.rval().setBoolean(other != nullptr);
	return true;
}

/** Read an attribute name, in lower case for HTML elements. */
static bool attribute_name(JSContext *cx, host_node *n, HandleValue v,
		std::string &out)
{
	utf8 s;

	if (!s.get(cx, v))
		return false;
	out.assign(s.s, s.n);
	if (is_html(n))
		for (char &c : out)
			c = tolower((unsigned char)c);
	return true;
}

/** Implement getAttribute. */
static bool get_attribute(JSContext *cx, unsigned argc, JS::Value *vp)
{
	CallArgs args = JS::CallArgsFromVp(argc, vp);
	host_node *n = self(cx, args);
	std::string name;
	host_text t = {};

	if (n == nullptr || !attribute_name(cx, n, args.get(0), name))
		return false;
	if (host_type(n) != 1 || !host_attribute(n, name.data(), name.size(),
			&t)) {
		args.rval().setNull();
		return true;
	}
	return give_text(cx, &t, args.rval());
}

/** Implement hasAttribute. */
static bool has_attribute(JSContext *cx, unsigned argc, JS::Value *vp)
{
	CallArgs args = JS::CallArgsFromVp(argc, vp);
	host_node *n = self(cx, args);
	std::string name;
	host_text t = {};

	if (n == nullptr || !attribute_name(cx, n, args.get(0), name))
		return false;
	bool has = host_type(n) == 1 && host_attribute(n, name.data(),
			name.size(), &t);
	host_text_free(&t);
	args.rval().setBoolean(has);
	return true;
}

/** Tell the prelude about an attribute that will change. */
static bool attribute_changes(JSContext *cx, host_node *n, HandleValue target,
		const std::string &name)
{
	RootedValue key(cx), old(cx, JS::NullValue());
	host_text t = {};

	version++;
	if ((current(cx)->watch & 2) == 0)
		return true;
	if (!new_string(cx, name.data(), name.size(), &key))
		return false;
	if (host_attribute(n, name.data(), name.size(), &t) &&
			!give_text(cx, &t, &old))
		return false;
	return changed(cx, 3, target, key, old);
}

/** Implement setAttribute. */
static bool set_attribute(JSContext *cx, unsigned argc, JS::Value *vp)
{
	CallArgs args = JS::CallArgsFromVp(argc, vp);
	host_node *n = self(cx, args);
	std::string name;
	utf8 value;

	if (n == nullptr || !attribute_name(cx, n, args.get(0), name) ||
			!value.get(cx, args.get(1)))
		return false;
	if (name.empty() || name.find_first_of(" \t\r\n\f/>=") !=
			std::string::npos)
		return dom_error(cx, 5);
	if (!attribute_changes(cx, n, args.thisv(), name))
		return false;
	int code = host_set_attribute(n, nullptr, 0, name.data(), name.size(),
			value.s, value.n);
	args.rval().setUndefined();
	return code == 0 ? settle(cx) : dom_error(cx, code);
}

/** Implement removeAttribute. */
static bool remove_attribute(JSContext *cx, unsigned argc, JS::Value *vp)
{
	CallArgs args = JS::CallArgsFromVp(argc, vp);
	host_node *n = self(cx, args);
	std::string name;
	host_text t = {};

	if (n == nullptr || !attribute_name(cx, n, args.get(0), name))
		return false;
	args.rval().setUndefined();
	if (host_type(n) == 1 && host_attribute(n, name.data(), name.size(),
			&t) == false)
		return true;
	host_text_free(&t);
	if (!attribute_changes(cx, n, args.thisv(), name))
		return false;
	int code = host_remove_attribute(n, nullptr, 0, name.data(),
			name.size());
	args.rval().setUndefined();
	return code == 0 ? settle(cx) : dom_error(cx, code);
}

/** Compile a selector argument or throw. */
static const selector_list *selector(JSContext *cx, HandleValue v)
{
	utf8 s;

	if (!s.get(cx, v))
		return nullptr;
	const selector_list *list = selector_compile(std::string(s.s, s.n));
	if (list == nullptr)
		dom_error(cx, 12);
	return list;
}

/** Implement matches. */
static bool matches(JSContext *cx, unsigned argc, JS::Value *vp)
{
	CallArgs args = JS::CallArgsFromVp(argc, vp);
	host_node *n = self(cx, args);
	const selector_list *list;

	if (n == nullptr || (list = selector(cx, args.get(0))) == nullptr)
		return false;
	args.rval().setBoolean(selector_match(list, n, n,
			selector_quirks(n)));
	return true;
}

/** Implement closest. */
static bool closest(JSContext *cx, unsigned argc, JS::Value *vp)
{
	CallArgs args = JS::CallArgsFromVp(argc, vp);
	host_node *n = self(cx, args), *scope = n;
	const selector_list *list;

	if (n == nullptr || (list = selector(cx, args.get(0))) == nullptr)
		return false;
	bool quirks = selector_quirks(n);
	while (n != nullptr && (host_type(n) != 1 ||
			!selector_match(list, n, scope, quirks)))
		n = host_parent(n);
	return wrap(cx, n, args.rval());
}

/** Implement querySelector. */
static bool query_one(JSContext *cx, unsigned argc, JS::Value *vp)
{
	CallArgs args = JS::CallArgsFromVp(argc, vp);
	host_node *root = self(cx, args), *n;
	const selector_list *list;

	if (root == nullptr || (list = selector(cx, args.get(0))) == nullptr)
		return false;
	bool quirks = selector_quirks(root);
	if (!selector_possible(list)) {
		args.rval().setNull();
		return true;
	}
	for (n = next_in_tree(root, root); n != nullptr;
			n = next_in_tree(n, root))
		if (host_type(n) == 1 && selector_match(list, n, root, quirks))
			break;
	return wrap(cx, n, args.rval());
}

/** Whether some element ever had a value of the attribute "name". */
static bool name_used(JSContext *cx, unsigned argc, JS::Value *vp)
{
	CallArgs args = JS::CallArgsFromVp(argc, vp);
	utf8 name;

	if (!name.get(cx, args.get(0)))
		return false;
	args.rval().setBoolean(host_name_used(true, name.s, name.n));
	return true;
}

/** Make an array of nodes. */
static bool node_array(JSContext *cx, const std::vector<host_node *> &found,
		JS::MutableHandleValue out)
{
	RootedValue v(cx);
	RootedObject array(cx, JS::NewArrayObject(cx, found.size()));

	if (array == nullptr)
		return false;
	for (size_t i = 0; i < found.size(); i++)
		if (!wrap(cx, found[i], &v) || !JS_DefineElement(cx, array, i,
				v, JSPROP_ENUMERATE))
			return false;
	out.setObject(*array);
	return true;
}

/**
 * Get a node and what is below it, also in shadow roots, as far as the elements
 * are or could become custom elements: root, name or undefined for all names.
 */
static bool customs(JSContext *cx, unsigned argc, JS::Value *vp)
{
	CallArgs args = JS::CallArgsFromVp(argc, vp);
	host_node *root = node_argument(cx, args.get(0));
	std::vector<host_node *> found;
	utf8 name;

	if (root == nullptr || !name.optional(cx, args.get(1)))
		return false;
	for (host_node *n = root; n != nullptr; n = next_with_shadows(n, root))
		if (host_may_be_custom(n, name.s, name.n))
			found.push_back(n);
	return node_array(cx, found, args.rval());
}

/** Get all elements that match a selector, as an array. */
static bool query_all(JSContext *cx, unsigned argc, JS::Value *vp)
{
	CallArgs args = JS::CallArgsFromVp(argc, vp);
	host_node *root = node_argument(cx, args.get(0));
	const selector_list *list;
	std::vector<host_node *> found;

	if (root == nullptr || (list = selector(cx, args.get(1))) == nullptr)
		return false;
	bool quirks = selector_quirks(root);
	if (!selector_possible(list))
		return node_array(cx, found, args.rval());
	for (host_node *n = next_in_tree(root, root); n != nullptr;
			n = next_in_tree(n, root))
		if (host_type(n) == 1 && selector_match(list, n, root, quirks))
			found.push_back(n);
	return node_array(cx, found, args.rval());
}

/* Services for the prelude. They work on their arguments. */

/** Get the elements below a node with a name, "*" for all. */
static bool by_tag(JSContext *cx, unsigned argc, JS::Value *vp)
{
	CallArgs args = JS::CallArgsFromVp(argc, vp);
	host_node *root = node_argument(cx, args.get(0));
	std::vector<host_node *> found;
	utf8 name, ns;

	if (root == nullptr || !name.get(cx, args.get(1)) ||
			!ns.optional(cx, args.get(2)))
		return false;
	bool all = strcmp(name.s, "*") == 0;
	bool any_ns = args.get(2).isUndefined() || (ns.s != nullptr &&
			strcmp(ns.s, "*") == 0);
	if (!all && strchr(name.s, ':') == nullptr &&
			!host_name_used(false, name.s, name.n))
		return node_array(cx, found, args.rval());
	for (host_node *n = next_in_tree(root, root); n != nullptr;
			n = next_in_tree(n, root)) {
		host_text t = {};
		if (host_type(n) != 1)
			continue;
		if (!all) {
			host_name(n, 'n', &t);
			const char *s = t.data;
			size_t length = t.length;
			const char *colon = any_ns && args.get(2).isUndefined()
					? nullptr : (const char *)memchr(s,
					':', length);
			if (colon != nullptr) {
				length -= colon + 1 - s;
				s = colon + 1;
			}
			bool same = length == name.n && (is_html(n) ?
					strncasecmp(s, name.s, length) :
					memcmp(s, name.s, length)) == 0;
			host_text_free(&t);
			if (!same)
				continue;
		}
		if (!any_ns) {
			t = {};
			bool has = host_name(n, 's', &t);
			bool same = has ? ns.s != nullptr && t.length == ns.n
					&& memcmp(t.data, ns.s, ns.n) == 0 :
					ns.n == 0;
			host_text_free(&t);
			if (!same)
				continue;
		}
		found.push_back(n);
	}
	return node_array(cx, found, args.rval());
}

/** Get the child nodes or the child elements as an array. */
static bool children(JSContext *cx, unsigned argc, JS::Value *vp)
{
	CallArgs args = JS::CallArgsFromVp(argc, vp);
	host_node *root = node_argument(cx, args.get(0));
	bool elements = args.get(1).isTrue();
	std::vector<host_node *> found;

	if (root == nullptr)
		return false;
	for (host_node *n = host_first(root); n != nullptr; n = host_next(n))
		if (!elements || host_type(n) == 1)
			found.push_back(n);
	return node_array(cx, found, args.rval());
}

/** Find an element by its id. */
static bool by_id(JSContext *cx, unsigned argc, JS::Value *vp)
{
	CallArgs args = JS::CallArgsFromVp(argc, vp);
	host_node *root = node_argument(cx, args.get(0));
	utf8 id;

	return root != nullptr && id.get(cx, args.get(1)) &&
			wrap(cx, host_by_id(root, id.s, id.n), args.rval());
}

/** Create a node: document, kind, namespace, name. */
static bool create(JSContext *cx, unsigned argc, JS::Value *vp)
{
	CallArgs args = JS::CallArgsFromVp(argc, vp);
	host_node *doc = node_argument(cx, args.get(0)), *out = nullptr;
	utf8 kind, ns, name;

	if (doc == nullptr || !kind.get(cx, args.get(1)) ||
			!ns.optional(cx, args.get(2)) ||
			!name.optional(cx, args.get(3)))
		return false;
	int code = host_create(doc, kind.s[0], ns.s, ns.n, name.s, name.n,
			&out);
	if (code != 0)
		return dom_error(cx, code);
	return wrap_new(cx, out, args.rval());
}

/** Create a document or a document type. */
static bool new_document(JSContext *cx, unsigned argc, JS::Value *vp)
{
	CallArgs args = JS::CallArgsFromVp(argc, vp);
	utf8 name, public_id, system_id;

	if (argc == 0)
		return wrap_new(cx, host_new_document(), args.rval());
	return name.get(cx, args.get(0)) && public_id.get(cx, args.get(1)) &&
			system_id.get(cx, args.get(2)) && wrap_new(cx,
			host_new_doctype(name.s, public_id.s, system_id.s),
			args.rval());
}

/** Mark a document as an XML document. */
static bool set_xml(JSContext *cx, unsigned argc, JS::Value *vp)
{
	CallArgs args = JS::CallArgsFromVp(argc, vp);

	if (node_argument(cx, args.get(0)) == nullptr)
		return false;
	JS::SetReservedSlot(&args[0].toObject(), XML_SLOT, JS::TrueValue());
	args.rval().setUndefined();
	return true;
}

/** Parse a document: text, and true for XML. */
static bool parse_document(JSContext *cx, unsigned argc, JS::Value *vp)
{
	CallArgs args = JS::CallArgsFromVp(argc, vp);
	utf8 s;

	return s.get(cx, args.get(0)) && wrap_new(cx, host_parse_document(s.s,
			s.n, JS::ToBoolean(args.get(1))), args.rval());
}

/** Replace the children of a node by parsed HTML: node, text, element that the
 * text is written for. */
static bool set_html(JSContext *cx, unsigned argc, JS::Value *vp)
{
	CallArgs args = JS::CallArgsFromVp(argc, vp);
	host_node *n = node_argument(cx, args.get(0)), *fragment, *from, *next;
	host_node *about = n, *holder = nullptr;
	RootedValue v(cx);
	host_text t = {};
	utf8 s;

	if (n == nullptr || !s.optional(cx, args.get(1)) ||
			!clear(cx, args[0]))
		return false;
	args.rval().setUndefined();
	if (s.n == 0)
		return true;
	if (args.get(2).isObject())
		about = node_argument(cx, args[2]);
	if (about == nullptr)
		return false;
	fragment = host_parse_fragment(host_document(n), s.s, s.n, about,
			&holder);
	if (fragment == nullptr)
		return true;
	for (from = host_first(fragment); from != nullptr; from = next) {
		next = next_in_tree(from, fragment);
		if (host_type(from) == 1 && host_name(from, 'n', &t)) {
			bool script = t.length == 6 && strncasecmp(t.data,
					"script", 6) == 0;
			host_text_free(&t);
			if (script)
				host_no_script(from);
		}
	}
	bool ok = true;
	while (ok && holder != nullptr && (next = host_first(holder)) !=
			nullptr)
		ok = wrap(cx, next, &v) && insert(cx, args[0], v, nullptr);
	host_unref(fragment);
	return ok;
}

/** Get the attributes of an element as an array of nodes. */
static bool attributes(JSContext *cx, unsigned argc, JS::Value *vp)
{
	CallArgs args = JS::CallArgsFromVp(argc, vp);
	host_node *n = node_argument(cx, args.get(0)), *attr;
	RootedObject array(cx, JS::NewArrayObject(cx, 0));
	RootedValue v(cx);

	if (n == nullptr || array == nullptr)
		return false;
	for (int i = 0; (attr = host_attribute_node(n, i)) != nullptr; i++)
		if (!wrap_new(cx, attr, &v) || !JS_DefineElement(cx, array, i,
				v, JSPROP_ENUMERATE))
			return false;
	args.rval().setObject(*array);
	return true;
}

/** Set an attribute with a namespace: node, namespace, name, value. */
static bool set_attribute_ns(JSContext *cx, unsigned argc, JS::Value *vp)
{
	CallArgs args = JS::CallArgsFromVp(argc, vp);
	host_node *n = node_argument(cx, args.get(0));
	utf8 ns, name, value;
	int code;

	if (n == nullptr || !ns.optional(cx, args.get(1)) ||
			!name.get(cx, args.get(2)) || !value.optional(cx,
			args.get(3)) || !attribute_changes(cx, n, args[0],
			std::string(name.s, name.n)))
		return false;
	if (args.get(3).isNull())
		code = host_remove_attribute(n, ns.s, ns.n, name.s, name.n);
	else
		code = host_set_attribute(n, ns.s, ns.n, name.s, name.n,
				value.s, value.n);
	args.rval().setUndefined();
	return code == 0 ? settle(cx) : dom_error(cx, code);
}

/** Get the hidden data object of a node, made when first needed. */
static bool data(JSContext *cx, unsigned argc, JS::Value *vp)
{
	CallArgs args = JS::CallArgsFromVp(argc, vp);

	if (node_argument(cx, args.get(0)) == nullptr)
		return false;
	args.rval().set(JS::GetReservedSlot(&args[0].toObject(), DATA_SLOT));
	if (args.rval().isUndefined() && !args.get(1).isTrue()) {
		JSObject *o = JS_NewPlainObject(cx);
		if (o == nullptr)
			return false;
		args.rval().setObject(*o);
		JS::SetReservedSlot(&args[0].toObject(), DATA_SLOT,
				args.rval());
	}
	return true;
}

/** Tell if a value is a node. */
static bool is_node(JSContext *cx, unsigned argc, JS::Value *vp)
{
	CallArgs args = JS::CallArgsFromVp(argc, vp);

	args.rval().setBoolean(node_of(args.get(0)) != nullptr);
	return true;
}

/** Get the ids of a document type. */
static bool doctype_ids(JSContext *cx, unsigned argc, JS::Value *vp)
{
	CallArgs args = JS::CallArgsFromVp(argc, vp);
	host_node *n = node_argument(cx, args.get(0));
	host_text p = {}, s = {};
	JS::RootedValueArray<2> v(cx);

	if (n == nullptr)
		return false;
	host_doctype_ids(n, &p, &s);
	if (!new_string(cx, p.data, p.length, v[0]) ||
			!new_string(cx, s.data, s.length, v[1]))
		return false;
	host_text_free(&p);
	host_text_free(&s);
	JSObject *array = JS::NewArrayObject(cx, v);
	if (array == nullptr)
		return false;
	args.rval().setObject(*array);
	return true;
}

/** Get a form value: node, "v" for text or "c" for a choice. */
static bool form_get(JSContext *cx, unsigned argc, JS::Value *vp)
{
	CallArgs args = JS::CallArgsFromVp(argc, vp);
	host_node *n = node_argument(cx, args.get(0));
	host_text t = {};
	utf8 what;

	if (n == nullptr || !what.get(cx, args.get(1)))
		return false;
	bool ok = host_form_get(n, what.s[0], &t);
	if (what.s[0] != 'v') {
		args.rval().setBoolean(ok);
		return true;
	}
	if (!ok)
		return new_string(cx, "", 0, args.rval());
	return give_text(cx, &t, args.rval());
}

/** Set a form value: node, "v" or "c", value. */
static bool form_set(JSContext *cx, unsigned argc, JS::Value *vp)
{
	CallArgs args = JS::CallArgsFromVp(argc, vp);
	host_node *n = node_argument(cx, args.get(0));
	utf8 what, value;

	if (n == nullptr || !what.get(cx, args.get(1)))
		return false;
	if (what.s[0] == 'v') {
		if (!args.get(2).isUndefined() &&
				!value.get(cx, args.get(2)))
			return false;
	} else {
		value.n = JS::ToBoolean(args.get(2));
	}
	version++;
	host_form_set(n, what.s[0], value.s, value.n);
	args.rval().setUndefined();
	return true;
}

/** Tell if content-visibility on an element above a node hides the node. */
static bool skipped(JSContext *cx, unsigned argc, JS::Value *vp)
{
	CallArgs args = JS::CallArgsFromVp(argc, vp);
	host_node *n = node_argument(cx, args.get(0));

	if (n == nullptr)
		return false;
	args.rval().setBoolean(host_is_skipped(n));
	return true;
}

/** Get the place of a box as an array of 24 numbers, or null. */
static bool rect(JSContext *cx, unsigned argc, JS::Value *vp)
{
	CallArgs args = JS::CallArgsFromVp(argc, vp);
	host_node *n = node_argument(cx, args.get(0));
	JS::RootedValueArray<24> v(cx);
	int r[24];

	if (n == nullptr)
		return false;
	if (!host_rect(n, r)) {
		args.rval().setNull();
		return true;
	}
	for (int i = 0; i < 24; i++)
		v[i].setInt32(r[i]);
	JSObject *array = JS::NewArrayObject(cx, v);
	if (array == nullptr)
		return false;
	args.rval().setObject(*array);
	return true;
}

/** Get a number that stays the same while nothing on the page moves. */
static bool moves(JSContext *cx, unsigned argc, JS::Value *vp)
{
	jsthread *t = current(cx);

	JS::CallArgsFromVp(argc, vp).rval().setNumber(
			host_moves(t->closed ? nullptr : t->content));
	return true;
}

/** Tell if the page is an app that comes with the browser. */
static bool is_app(JSContext *cx, unsigned argc, JS::Value *vp)
{
	CallArgs args = JS::CallArgsFromVp(argc, vp);
	jsthread *t = current(cx);

	args.rval().setBoolean(!t->closed && host_is_app(t->content));
	return true;
}

/** Begin or end to look at boxes without new layouts. Tells if the last layout
 * is out of date. */
static bool observe_boxes(JSContext *cx, unsigned argc, JS::Value *vp)
{
	CallArgs args = JS::CallArgsFromVp(argc, vp);
	jsthread *t = current(cx);

	args.rval().setBoolean(host_observe(t->closed ? nullptr : t->content,
			args.get(0).isTrue()));
	return true;
}

/** Tell if a node is in a document, also below a shadow root. */
static bool connected(JSContext *cx, unsigned argc, JS::Value *vp)
{
	CallArgs args = JS::CallArgsFromVp(argc, vp);
	host_node *n = node_argument(cx, args.get(0));

	if (n == nullptr)
		return false;
	args.rval().setBoolean(host_is_connected(n));
	return true;
}

/** Get the rectangle around a box after transforms as an array, or null. */
static bool bounds(JSContext *cx, unsigned argc, JS::Value *vp)
{
	CallArgs args = JS::CallArgsFromVp(argc, vp);
	host_node *n = node_argument(cx, args.get(0));
	JS::RootedValueArray<4> v(cx);
	double r[4];

	if (n == nullptr)
		return false;
	if (!host_bounds(n, r)) {
		args.rval().setNull();
		return true;
	}
	for (int i = 0; i < 4; i++)
		v[i].setNumber(r[i]);
	JSObject *array = JS::NewArrayObject(cx, v);
	if (array == nullptr)
		return false;
	args.rval().setObject(*array);
	return true;
}

/** Get the rectangles of the parts of a box as a list of numbers. */
static bool parts(JSContext *cx, unsigned argc, JS::Value *vp)
{
	CallArgs args = JS::CallArgsFromVp(argc, vp);
	host_node *n = node_argument(cx, args.get(0));
	static double r[256][4];
	int count;

	if (n == nullptr)
		return false;
	count = host_parts(n, r, 256);
	JS::RootedValueVector v(cx);
	if (!v.reserve(count * 4))
		return false;
	for (int i = 0; i < count * 4; i++)
		v.infallibleAppend(JS::NumberValue(r[i / 4][i % 4]));
	JSObject *array = JS::NewArrayObject(cx, v);
	if (array == nullptr)
		return false;
	args.rval().setObject(*array);
	return true;
}

/**
 * Get the usual form of a value of a grid or transform property: name, value.
 * Gives null for a wrong value, and undefined for other properties.
 */
static bool check_value(JSContext *cx, unsigned argc, JS::Value *vp)
{
	CallArgs args = JS::CallArgsFromVp(argc, vp);
	host_text t = {};
	utf8 name, value;

	if (!name.optional(cx, args.get(0)) || !value.optional(cx, args.get(1)))
		return false;
	int ok = name.s == nullptr || value.s == nullptr ? 0 :
			host_check_value(name.s, value.s, &t);
	if (ok == 1)
		return give_text(cx, &t, args.rval());
	if (ok == 0)
		args.rval().setNull();
	else
		args.rval().setUndefined();
	return true;
}

/** Get the computed style of an element as text. */
static bool style(JSContext *cx, unsigned argc, JS::Value *vp)
{
	CallArgs args = JS::CallArgsFromVp(argc, vp);
	host_node *n = node_argument(cx, args.get(0));
	host_text t = {};
	utf8 pseudo;

	if (n == nullptr || !pseudo.optional(cx, args.get(1)))
		return false;
	if (!host_style(n, pseudo.s, &t))
		return new_string(cx, "", 0, args.rval());
	return give_text(cx, &t, args.rval());
}

/** Get a computed value that is one word, or null: node, name. */
static bool style_word(JSContext *cx, unsigned argc, JS::Value *vp)
{
	CallArgs args = JS::CallArgsFromVp(argc, vp);
	host_node *n = node_argument(cx, args.get(0));
	char word[32];
	utf8 name;

	if (n == nullptr || !name.get(cx, args.get(1)))
		return false;
	args.rval().setNull();
	return !host_style_word(n, name.s, word, sizeof(word)) ||
			new_string(cx, word, strlen(word), args.rval());
}

/** Get the parts of a text: node, start, end. Gives numbers, four a part. */
static bool text_rects(JSContext *cx, unsigned argc, JS::Value *vp)
{
	CallArgs args = JS::CallArgsFromVp(argc, vp);
	host_node *n = node_argument(cx, args.get(0));
	static int r[256][4];
	int count;

	if (n == nullptr)
		return false;
	count = host_text_rects(n, args.get(1).toNumber(),
			args.get(2).toNumber(), r, 256);
	JS::RootedValueVector v(cx);
	if (!v.reserve(count * 4))
		return false;
	for (int i = 0; i < count * 4; i++)
		v.infallibleAppend(JS::NumberValue(r[i / 4][i % 4]));
	JSObject *array = JS::NewArrayObject(cx, v);
	if (array == nullptr)
		return false;
	args.rval().setObject(*array);
	return true;
}

/** Find the text at a place: element, x, y. Gives node and offset, or null. */
static bool text_at(JSContext *cx, unsigned argc, JS::Value *vp)
{
	CallArgs args = JS::CallArgsFromVp(argc, vp);
	host_node *n = node_argument(cx, args.get(0));
	JS::RootedValueArray<2> v(cx);
	unsigned int at = 0;

	if (n == nullptr)
		return false;
	n = host_text_at(n, args.get(1).toNumber(), args.get(2).toNumber(),
			&at);
	args.rval().setNull();
	if (n == nullptr)
		return true;
	if (!wrap(cx, n, v[0]))
		return false;
	v[1].setNumber(at);
	JSObject *array = JS::NewArrayObject(cx, v);
	if (array == nullptr)
		return false;
	args.rval().setObject(*array);
	return true;
}

/** Show the caret: node or null, offset. */
static bool caret(JSContext *cx, unsigned argc, JS::Value *vp)
{
	CallArgs args = JS::CallArgsFromVp(argc, vp);
	jsthread *t = current(cx);

	if (t != nullptr && t->content != nullptr)
		host_caret(t->content, args.get(0).isObject() ?
				node_argument(cx, args.get(0)) : nullptr,
				args.get(1).isNumber() ?
				args.get(1).toNumber() : 0);
	args.rval().setUndefined();
	return true;
}

/** Give the text of the clipboard, or replace it: nothing or text. */
static bool clipboard(JSContext *cx, unsigned argc, JS::Value *vp)
{
	CallArgs args = JS::CallArgsFromVp(argc, vp);
	size_t length = 0;
	char *data;
	bool ok;
	utf8 text;

	args.rval().setUndefined();
	if (args.get(0).isString()) {
		if (!text.get(cx, args.get(0)))
			return false;
		length = strlen(text.s);
		host_clipboard(text.s, &length);
		return true;
	}
	data = host_clipboard(nullptr, &length);
	ok = new_string(cx, data != nullptr ? data : "", length, args.rval());
	free(data);
	return ok;
}

/** Get the element that offsets count from, or null: node, body. */
static bool offset_parent(JSContext *cx, unsigned argc, JS::Value *vp)
{
	CallArgs args = JS::CallArgsFromVp(argc, vp);
	host_node *n = node_argument(cx, args.get(0));

	if (n == nullptr)
		return false;
	return wrap(cx, host_offset_parent(n, args.get(1).isObject() ?
			node_argument(cx, args.get(1)) : nullptr), args.rval());
}

/** Get a custom property: node, pseudo element or null, name. */
static bool custom_property(JSContext *cx, unsigned argc, JS::Value *vp)
{
	CallArgs args = JS::CallArgsFromVp(argc, vp);
	host_node *n = node_argument(cx, args.get(0));
	host_text t = {};
	utf8 pseudo, name;

	if (n == nullptr || !pseudo.optional(cx, args.get(1)) ||
			!name.optional(cx, args.get(2)))
		return false;
	args.rval().setNull();
	if (name.s == nullptr || !host_custom_property(n, pseudo.s, name.s,
			name.n, &t))
		return true;
	return give_text(cx, &t, args.rval());
}

/** Test if a text can be the value of a custom property. */
static bool valid_value(JSContext *cx, unsigned argc, JS::Value *vp)
{
	CallArgs args = JS::CallArgsFromVp(argc, vp);
	utf8 value;

	if (!value.get(cx, args.get(0)))
		return false;
	args.rval().setBoolean(host_valid_value(value.s, value.n));
	return true;
}

/** Write a selector in the usual form, or get null if it is not valid. */
static bool write_selector(JSContext *cx, unsigned argc, JS::Value *vp)
{
	CallArgs args = JS::CallArgsFromVp(argc, vp);
	utf8 text;
	std::string out;

	if (!text.get(cx, args.get(0)))
		return false;
	if (!selector_write(std::string(text.s, text.n),
			JS::ToBoolean(args.get(1)), out)) {
		args.rval().setNull();
		return true;
	}
	return new_string(cx, out.data(), out.size(), args.rval());
}

/** Set a state of an element that selectors ask for. */
static bool set_state(JSContext *cx, unsigned argc, JS::Value *vp)
{
	CallArgs args = JS::CallArgsFromVp(argc, vp);
	host_node *n = node_argument(cx, args.get(0));
	int32_t state;

	if (n == nullptr || !JS::ToInt32(cx, args.get(1), &state))
		return false;
	version++;
	host_set_state(n, state, JS::ToBoolean(args.get(2)));
	args.rval().setUndefined();
	return true;
}

/** Test a media query: 0 if it does not fit, 1 if it does, 2 if it is not
 * valid. */
static bool media(JSContext *cx, unsigned argc, JS::Value *vp)
{
	CallArgs args = JS::CallArgsFromVp(argc, vp);
	utf8 query;

	if (!query.get(cx, args.get(0)))
		return false;
	args.rval().setInt32(host_media(current(cx)->content, query.s,
			query.n));
	return true;
}

/** Check the types of a custom property, and an initial value if given. */
static bool check_type(JSContext *cx, unsigned argc, JS::Value *vp)
{
	CallArgs args = JS::CallArgsFromVp(argc, vp);
	utf8 syntax, value;
	bool has_value = args.get(1).isString();

	if (!syntax.get(cx, args.get(0)) || (has_value &&
			!value.get(cx, args.get(1))))
		return false;
	args.rval().setInt32(host_check_type(syntax.s, syntax.n,
			has_value ? value.s : nullptr, has_value ? value.n : 0));
	return true;
}

/** Evaluate a condition of the supports rule. */
static bool supports(JSContext *cx, unsigned argc, JS::Value *vp)
{
	CallArgs args = JS::CallArgsFromVp(argc, vp);
	utf8 condition;

	if (!condition.get(cx, args.get(0)))
		return false;
	args.rval().setBoolean(host_supports(condition.s, condition.n));
	return true;
}

/** Set the text of a style sheet, or null to use the element's text. */
static bool set_sheet(JSContext *cx, unsigned argc, JS::Value *vp)
{
	CallArgs args = JS::CallArgsFromVp(argc, vp);
	host_node *n = node_argument(cx, args.get(0));
	utf8 css;

	if (n == nullptr || !css.optional(cx, args.get(1)))
		return false;
	host_set_sheet(n, css.s, css.n);
	args.rval().setUndefined();
	return true;
}

/** Get the number of the last load of an element's style sheet, or 0. */
static bool sheet_serial(JSContext *cx, unsigned argc, JS::Value *vp)
{
	CallArgs args = JS::CallArgsFromVp(argc, vp);
	host_node *n = node_argument(cx, args.get(0));

	if (n == nullptr)
		return false;
	args.rval().setNumber(host_sheet_serial(n));
	return true;
}

/** Get the source of an element's style sheet. The numbers after the element
 * say which import to follow in each sheet. With "url" as last argument it
 * gives the address of the sheet. */
static bool sheet_text(JSContext *cx, unsigned argc, JS::Value *vp)
{
	CallArgs args = JS::CallArgsFromVp(argc, vp);
	host_node *n = node_argument(cx, args.get(0));
	std::vector<unsigned int> path;
	const char *text, *url = nullptr;
	size_t size = 0;

	if (n == nullptr)
		return false;
	for (unsigned int i = 1; i < argc && args[i].isNumber(); i++)
		path.push_back(static_cast<unsigned int>(args[i].toNumber()));
	text = host_sheet_text(n, path.data(), path.size(), &size, &url);
	if (text == nullptr && url == nullptr) {
		args.rval().setNull();
		return true;
	}
	if (args.get(path.size() + 1).isString())
		return new_string(cx, url, strlen(url), args.rval());
	return new_string(cx, text != nullptr ? text : "", size, args.rval());
}

/** Set one of the sheets that a script made for a tree: root, place, number of
 * the text or 0, text or nothing. False if the text is needed. */
static bool adopt_sheet(JSContext *cx, unsigned argc, JS::Value *vp)
{
	CallArgs args = JS::CallArgsFromVp(argc, vp);
	host_node *n = node_argument(cx, args.get(0));
	uint32_t index, id;
	utf8 css;

	if (n == nullptr || !JS::ToUint32(cx, args.get(1), &index) ||
			!JS::ToUint32(cx, args.get(2), &id) ||
			!css.optional(cx, args.get(3)))
		return false;
	args.rval().setBoolean(host_adopt_sheet(n, index, id, css.s, css.n));
	return true;
}

/** Make a fragment the shadow root of an element. */
static bool attach_shadow(JSContext *cx, unsigned argc, JS::Value *vp)
{
	CallArgs args = JS::CallArgsFromVp(argc, vp);
	host_node *n = node_argument(cx, args.get(0));
	host_node *root = n == nullptr ? nullptr :
			node_argument(cx, args.get(1));

	if (root == nullptr)
		return false;
	host_set_shadow(n, root, args.get(2).isInt32() ?
			args.get(2).toInt32() : 0);
	args.rval().setUndefined();
	return true;
}

/** Give a node its slot: the node and the slot or null. */
static bool assign_slot(JSContext *cx, unsigned argc, JS::Value *vp)
{
	CallArgs args = JS::CallArgsFromVp(argc, vp);
	host_node *n = node_argument(cx, args.get(0));

	if (n == nullptr)
		return false;
	host_assign_slot(n, node_of(args.get(1)));
	args.rval().setUndefined();
	return true;
}

/** Get a node that belongs to another one. */
template <host_node *(*get)(host_node *)>
static bool related_node(JSContext *cx, unsigned argc, JS::Value *vp)
{
	CallArgs args = JS::CallArgsFromVp(argc, vp);
	host_node *n = node_argument(cx, args.get(0));

	return n != nullptr && wrap(cx, get(n), args.rval());
}

/** Note that a script has changed style sheets. */
static bool sheets_pending(JSContext *cx, unsigned argc, JS::Value *vp)
{
	jsthread *t = current(cx);

	t->sheets_pending = true;
	if (t->content != nullptr)
		host_dirty(t->content);
	JS::CallArgsFromVp(argc, vp).rval().setUndefined();
	return true;
}

/** Scroll a box or the window: node or null, x, y. */
static bool scroll_to(JSContext *cx, unsigned argc, JS::Value *vp)
{
	CallArgs args = JS::CallArgsFromVp(argc, vp);
	int32_t x = 0, y = 0;

	if (!JS::ToInt32(cx, args.get(1), &x) ||
			!JS::ToInt32(cx, args.get(2), &y))
		return false;
	jsthread *t = current(cx);
	host_scroll_to(node_of(args.get(0)), t->closed ? nullptr : t->content,
			t->closed ? nullptr : t->bw, x, y);
	args.rval().setUndefined();
	return true;
}

/** Find the elements at a point of the window: x, y, how many at most. */
static bool hits(JSContext *cx, unsigned argc, JS::Value *vp)
{
	CallArgs args = JS::CallArgsFromVp(argc, vp);
	jsthread *t = current(cx);
	int32_t x = 0, y = 0, most = 0;
	host_node *found[256];

	if (!JS::ToInt32(cx, args.get(0), &x) ||
			!JS::ToInt32(cx, args.get(1), &y) ||
			!JS::ToInt32(cx, args.get(2), &most))
		return false;
	int count = t->closed ? 0 : host_hits(t->content, x, y, found,
			std::max(0, std::min(most, 256)));
	return node_array(cx, std::vector<host_node *>(found, found + count),
			args.rval());
}

/**
 * Get where an element and its view are: the element, the view or null.
 * The result has the state of host_seen() and 12 numbers after it.
 */
static bool seen(JSContext *cx, unsigned argc, JS::Value *vp)
{
	CallArgs args = JS::CallArgsFromVp(argc, vp);
	host_node *n = node_argument(cx, args.get(0));
	JS::RootedValueArray<13> v(cx);
	double r[12] = { 0 }, margin[8] = { 0 };

	if (n == nullptr)
		return false;
	for (int i = 0; i < 8; i++) {
		JS::RootedValue one(cx);

		if (!args.get(2 + i / 4).isObject())
			continue;
		JS::RootedObject list(cx, &args.get(2 + i / 4).toObject());
		if (!JS_GetElement(cx, list, i % 4, &one) ||
				!JS::ToNumber(cx, one, &margin[i]))
			return false;
	}
	v[0].setInt32(host_seen(n, node_of(args.get(1)), margin, r));
	for (int i = 0; i < 12; i++)
		v[i + 1].setNumber(r[i]);
	JSObject *array = JS::NewArrayObject(cx, v);
	if (array == nullptr)
		return false;
	args.rval().setObject(*array);
	return true;
}

/** Get the size and scroll position of the window. */
static bool window_size(JSContext *cx, unsigned argc, JS::Value *vp)
{
	CallArgs args = JS::CallArgsFromVp(argc, vp);
	jsthread *t = current(cx);
	JS::RootedValueArray<7> v(cx);
	int r[7];

	if (!t->closed && t->document != nullptr && args.get(0).isTrue())
		host_flush(t->document);
	host_window_size(t->closed ? nullptr : t->content,
			t->closed ? nullptr : t->bw, r, r + 1, r + 2, r + 3);
	host_page_size(t->closed ? nullptr : t->content, r + 4);
	r[6] = host_bar_size(t->closed ? nullptr : t->bw);
	for (int i = 0; i < 7; i++)
		v[i].setInt32(r[i]);
	JSObject *array = JS::NewArrayObject(cx, v);
	if (array == nullptr)
		return false;
	args.rval().setObject(*array);
	return true;
}

/** Services that take a word and up to two texts. */
static bool page(JSContext *cx, unsigned argc, JS::Value *vp)
{
	CallArgs args = JS::CallArgsFromVp(argc, vp);
	jsthread *t = current(cx);
	html_content *c = t->closed ? nullptr : t->content;
	browser_window *bw = t->closed ? nullptr : t->bw;
	host_text out = {};
	utf8 what, a, b;

	if (!what.get(cx, args.get(0)) || !a.optional(cx, args.get(1)) ||
			!b.optional(cx, args.get(2)))
		return false;
	std::string w(what.s);
	args.rval().setNull();
	if (w == "url") {
		return host_url(c, bw, &out) ? give_text(cx, &out, args.rval()) :
				new_string(cx, "about:blank", 11, args.rval());
	} else if (w == "join") {
		return !host_join(c, b.s, a.s, &out) || give_text(cx, &out,
				args.rval());
	} else if (w == "mobile") {
		args.rval().setBoolean(host_is_mobile() &&
				(a.s == NULL || host_try_mobile(a.s)));
	} else if (w == "cookies") {
		return host_cookies(c, &out) ? give_text(cx, &out,
				args.rval()) : new_string(cx, "", 0,
				args.rval());
	} else if (w == "set-cookie") {
		host_set_cookie(c, a.s);
	} else if (w == "go") {
		host_navigate(bw, c, a.s, b.s);
	} else if (w == "reload") {
		host_reload(bw);
	} else if (w == "history") {
		host_history(bw, atoi(a.s));
	} else if (w == "visits") {
		host_set_visits(bw, c, atoi(a.s), atoi(b.s));
	} else if (w == "set-url") {
		host_set_url(bw, c, a.s);
	} else if (w == "log") {
		host_log(a.s);
	} else if (w == "write") {
		args.rval().setBoolean(c != nullptr && host_write(c, a.s,
				a.n));
	} else if (w == "type") {
		const char *type = host_content_type(c);
		return new_string(cx, type, strlen(type), args.rval());
	} else if (w == "modules") {
		host_modules_loading(c, a.n != 0);
	} else if (w == "templates") {
		args.rval().setBoolean(host_has_templates(c));
	} else if (w == "parsing") {
		args.rval().setBoolean(host_parsing(c));
	} else if (w == "fonts") {
		args.rval().setBoolean(host_fonts_loading(c));
	} else if (w == "font") {
		args.rval().setInt32(host_font_state(c, a.s));
	} else if (w == "quirks") {
		args.rval().setBoolean(!t->closed && host_quirks(
				t->document));
	} else if (w == "jobs") {
		js::RunJobs(cx);
	} else if (w == "gc") {
		JS_GC(cx);
	}
	return true;
}

/** Give the focus to an element. */
static bool focus(JSContext *cx, unsigned argc, JS::Value *vp)
{
	CallArgs args = JS::CallArgsFromVp(argc, vp);
	host_node *n = node_argument(cx, args.get(0));

	if (n == nullptr)
		return false;
	host_focus(n);
	args.rval().setUndefined();
	return true;
}

/** Note the element that has the focus, or null. */
static bool focused(JSContext *cx, unsigned argc, JS::Value *vp)
{
	CallArgs args = JS::CallArgsFromVp(argc, vp);
	jsthread *t = current(cx);

	if (t != nullptr && t->content != nullptr)
		host_note_focus(t->content, args.get(0).isObject() ?
				node_argument(cx, args.get(0)) : nullptr);
	args.rval().setUndefined();
	return true;
}

/** Whether the scripts of two pages may use each other. */
static bool same_origin(jsthread *a, jsthread *b)
{
	if (a == b)
		return true;
	return a->origin != "null" && a->origin == b->origin;
}

/**
 * Give a window to a script: the window itself when it has the same origin,
 * else only a number. All pages share one compartment, so an object of another
 * site would give a script all of that site.
 */
static void set_window(jsthread *me, jsthread *other, JS::MutableHandleValue out)
{
	if (other == nullptr || other->closed)
		out.setNull();
	else if (same_origin(me, other))
		out.setObject(*other->global);
	else
		out.setNumber(other->id);
}

/** Get the thread around one, or the outermost. */
static jsthread *thread_around(jsthread *t, bool top)
{
	jsthread *found = nullptr, *next = t;

	while (next != nullptr && !next->closed &&
			(next = host_parent_thread(next->bw)) != nullptr) {
		found = next;
		if (!top)
			break;
	}
	return found;
}

/** Find a window of another site by its number. */
static jsthread *thread_by_id(HandleValue id)
{
	for (jsthread *t : live_threads)
		if (id.isNumber() && t->id == id.toNumber())
			return t->closed ? nullptr : t;
	return nullptr;
}

/** Find the window around this one: "top" for the outermost, true for the
 * element that shows this one. */
static bool window_parent(JSContext *cx, unsigned argc, JS::Value *vp)
{
	CallArgs args = JS::CallArgsFromVp(argc, vp);
	jsthread *t = current(cx);
	jsthread *parent = thread_around(t, args.get(0).isString());

	args.rval().setNull();
	if (args.get(0).isTrue() && parent != nullptr)
		return !same_origin(t, parent) || wrap(cx,
				host_frame_element(t->bw), args.rval());
	set_window(t, parent, args.rval());
	return true;
}

/** Ask for what every site may know of a window: number, question, place. */
static bool window_ask(JSContext *cx, unsigned argc, JS::Value *vp)
{
	CallArgs args = JS::CallArgsFromVp(argc, vp);
	jsthread *t = current(cx), *other = thread_by_id(args.get(0));
	utf8 what;

	if (!what.get(cx, args.get(1)))
		return false;
	std::string w(what.s, what.n);
	args.rval().setNull();
	if (w == "closed")
		args.rval().setBoolean(other == nullptr);
	else if (w == "length")
		args.rval().setInt32(other != nullptr ?
				host_child_count(other->bw) : 0);
	else if (w == "frame" && other != nullptr && args.get(2).isInt32())
		set_window(t, host_child_thread(other->bw,
				args.get(2).toInt32()), args.rval());
	else if ((w == "parent" || w == "top") && other != nullptr)
		set_window(t, thread_around(other, w == "top"), args.rval());
	return true;
}

/** Load a page in a window of another site: number, address, form data. */
static bool window_go(JSContext *cx, unsigned argc, JS::Value *vp)
{
	CallArgs args = JS::CallArgsFromVp(argc, vp);
	jsthread *t = current(cx), *other = thread_by_id(args.get(0));
	utf8 url, post;

	if (!url.get(cx, args.get(1)) || (!args.get(2).isUndefined() &&
			!post.get(cx, args.get(2))))
		return false;
	if (other != nullptr && !t->closed)
		host_navigate(other->bw, t->content, url.s, post.s);
	args.rval().setUndefined();
	return true;
}

/**
 * Send a message to a window of another site: number, data, origin that the
 * window must have or "*", ports. The window makes its own copy of the data.
 */
static bool window_post(JSContext *cx, unsigned argc, JS::Value *vp)
{
	CallArgs args = JS::CallArgsFromVp(argc, vp);
	jsthread *t = current(cx), *other = thread_by_id(args.get(0));
	utf8 wanted;

	if (!wanted.get(cx, args.get(2)))
		return false;
	args.rval().setUndefined();
	if (other == nullptr || t->closed || other->handlers == nullptr)
		return true;
	std::string w(wanted.s, wanted.n);
	if (w != "*" && w != other->origin)
		return true;
	const std::string &from = t->origin;
	{
		enter in(other);
		JS::RootedValueArray<4> message(cx);
		RootedValue unused(cx);
		JSString *origin = JS_NewStringCopyN(cx, from.data(),
				from.size());
		if (origin != nullptr) {
			message[0].set(args.get(1));
			message[1].setString(origin);
			set_window(other, t, message[2]);
			message[3].set(args.get(3));
			call_handler(cx, other, "posted", message, &unused);
		}
		JS_ClearPendingException(cx);
	}
	leave(other);
	return true;
}

/** Get the window of a frame element, or null. */
static bool frame_window(JSContext *cx, unsigned argc, JS::Value *vp)
{
	CallArgs args = JS::CallArgsFromVp(argc, vp);
	host_node *n = node_argument(cx, args.get(0)), *doc;

	if (n == nullptr)
		return false;
	jsthread *t = host_frame_thread(n, &doc);
	set_window(current(cx), t, args.rval());
	return true;
}

/** Run the timers of a document. */
static void on_wake(void *pw)
{
	jsthread *t = (jsthread *)pw;

	if (depth > 0) {
		host_schedule(1, on_wake, t);
		return;
	}
	{
		enter in(t);
		RootedValue unused(context);
		call_handler(context, t, "wake",
				JS::HandleValueArray::empty(), &unused);
	}
	leave(t);
}

/** Ask for a call of the timers, a negative time cancels it. */
static bool wake(JSContext *cx, unsigned argc, JS::Value *vp)
{
	CallArgs args = JS::CallArgsFromVp(argc, vp);
	jsthread *t = current(cx);
	int32_t ms = 0;

	if (!JS::ToInt32(cx, args.get(0), &ms))
		return false;
	if (!t->closed)
		host_schedule(ms, on_wake, t);
	args.rval().setUndefined();
	return true;
}

/** Get a time in milliseconds: true for the time since the start. */
static bool now(JSContext *cx, unsigned argc, JS::Value *vp)
{
	CallArgs args = JS::CallArgsFromVp(argc, vp);
	struct timespec ts;

	clock_gettime(CLOCK_MONOTONIC, &ts);
	args.rval().setDouble(ts.tv_sec * 1000.0 + ts.tv_nsec / 1000 / 1000.0);
	return true;
}

/* Animations */

/** Make an array of what is known about an animation. */
static bool animation_array(JSContext *cx, const host_animation *a,
		JS::MutableHandleValue out)
{
	JS::RootedValueArray<10 + HOST_ANIMATION_NUMBERS> v(cx);

	v[0].setInt32(a->id);
	v[1].setInt32(a->kind);
	v[4].setInt32(a->pseudo);
	v[5].setNumber(a->progress);
	v[6].setNumber(a->iteration);
	for (int i = 0; i < HOST_ANIMATION_NUMBERS; i++)
		v[8 + i].setNumber(a->numbers[i]);
	v[8 + HOST_ANIMATION_NUMBERS].setBoolean(a->waiting);
	v[9 + HOST_ANIMATION_NUMBERS].setInt32(a->order);
	if (!new_string(cx, a->name, strlen(a->name), v[2]) ||
			!wrap(cx, a->node, v[3]) || !new_string(cx, a->easing,
			strlen(a->easing), v[7]))
		return false;
	JSObject *array = JS::NewArrayObject(cx, v);
	if (array == nullptr)
		return false;
	out.setObject(*array);
	return true;
}

/** Read the numbers of an animation from an array. */
static bool animation_numbers(JSContext *cx, HandleValue from,
		double out[HOST_ANIMATION_NUMBERS])
{
	RootedValue v(cx);

	if (!from.isObject())
		return false;
	RootedObject array(cx, &from.toObject());
	for (int i = 0; i < HOST_ANIMATION_NUMBERS; i++)
		if (!JS_GetElement(cx, array, i, &v) ||
				!JS::ToNumber(cx, v, &out[i]))
			return false;
	return true;
}

/** Get the time of the animations: document. */
static bool animation_now(JSContext *cx, unsigned argc, JS::Value *vp)
{
	CallArgs args = JS::CallArgsFromVp(argc, vp);
	host_node *doc = node_argument(cx, args.get(0));

	if (doc == nullptr)
		return false;
	args.rval().setNumber(host_animation_now(doc));
	return true;
}

/** Start an animation: document, element, pseudo element, keyframes, numbers,
 * easing. Gives its number or 0. */
static bool animation_new(JSContext *cx, unsigned argc, JS::Value *vp)
{
	CallArgs args = JS::CallArgsFromVp(argc, vp);
	host_node *doc = node_argument(cx, args.get(0));
	host_node *n = doc != nullptr ? node_argument(cx, args.get(1)) :
			nullptr;
	double numbers[HOST_ANIMATION_NUMBERS];
	utf8 frames, easing;

	if (n == nullptr || !frames.get(cx, args.get(3)) ||
			!animation_numbers(cx, args.get(4), numbers) ||
			!easing.get(cx, args.get(5)))
		return false;
	version++;
	args.rval().setInt32(host_animation_new(doc, n, args.get(2).isInt32() ?
			args.get(2).toInt32() : 0, frames.s, numbers,
			easing.s));
	return true;
}

/** Get what is known about an animation: document, number. */
static bool animation_get(JSContext *cx, unsigned argc, JS::Value *vp)
{
	CallArgs args = JS::CallArgsFromVp(argc, vp);
	host_node *doc = node_argument(cx, args.get(0));
	host_animation a;

	if (doc == nullptr)
		return false;
	if (JS::ToBoolean(args.get(2)))
		host_flush(doc);
	args.rval().setNull();
	return !args.get(1).isInt32() || !host_animation_get(doc,
			args.get(1).toInt32(), &a) || animation_array(cx, &a,
			args.rval());
}

/** Note that a script enabled a link to a style sheet. */
static bool enable_link(JSContext *cx, unsigned argc, JS::Value *vp)
{
	CallArgs args = JS::CallArgsFromVp(argc, vp);
	host_node *n = node_argument(cx, args.get(0));

	if (n == nullptr)
		return false;
	host_enable_link(n);
	args.rval().setUndefined();
	return true;
}

/** Change an animation: document, number, numbers, easing, keyframes, whether
 * it was played or paused. */
static bool animation_set(JSContext *cx, unsigned argc, JS::Value *vp)
{
	CallArgs args = JS::CallArgsFromVp(argc, vp);
	host_node *doc = node_argument(cx, args.get(0));
	double numbers[HOST_ANIMATION_NUMBERS];
	utf8 easing, frames;

	if (doc == nullptr || !animation_numbers(cx, args.get(2), numbers) ||
			!easing.optional(cx, args.get(3)) ||
			!frames.optional(cx, args.get(4)))
		return false;
	version++;
	args.rval().setBoolean(args.get(1).isInt32() && host_animation_set(doc,
			args.get(1).toInt32(), numbers, easing.s, frames.s,
			JS::ToBoolean(args.get(5))));
	return true;
}

/** End an animation: document, number. */
static bool animation_cancel(JSContext *cx, unsigned argc, JS::Value *vp)
{
	CallArgs args = JS::CallArgsFromVp(argc, vp);
	host_node *doc = node_argument(cx, args.get(0));

	if (doc == nullptr)
		return false;
	version++;
	if (args.get(1).isInt32())
		host_animation_cancel(doc, args.get(1).toInt32());
	args.rval().setUndefined();
	return true;
}

/** Get the keyframes of an animation as text: document, number. */
static bool animation_frames(JSContext *cx, unsigned argc, JS::Value *vp)
{
	CallArgs args = JS::CallArgsFromVp(argc, vp);
	host_node *doc = node_argument(cx, args.get(0));
	host_text t = {};

	if (doc == nullptr)
		return false;
	args.rval().setNull();
	return !args.get(1).isInt32() || !host_animation_frames(doc,
			args.get(1).toInt32(), &t) || give_text(cx, &t,
			args.rval());
}

/** The array that gets the animations of a document */
struct animation_list {
	JSContext *cx;
	RootedObject array;
	uint32_t count;
	bool ok;
};

/** Add an animation to an array. */
static void add_animation(void *pw, const host_animation *a)
{
	auto *list = static_cast<animation_list *>(pw);
	RootedValue v(list->cx);

	list->ok = list->ok && animation_array(list->cx, a, &v) &&
			JS_SetElement(list->cx, list->array, list->count++, v);
}

/** Get all animations of a document. */
static bool animation_all(JSContext *cx, unsigned argc, JS::Value *vp)
{
	CallArgs args = JS::CallArgsFromVp(argc, vp);
	host_node *doc = node_argument(cx, args.get(0));
	animation_list list = { cx, RootedObject(cx, JS::NewArrayObject(cx,
			0)), 0, true };

	if (doc == nullptr || !list.array)
		return false;
	host_flush(doc);
	host_animation_each(doc, add_animation, &list);
	args.rval().setObject(*list.array);
	return list.ok;
}

/** Get the usual form of a timing function, or null. */
static bool easing_form(JSContext *cx, unsigned argc, JS::Value *vp)
{
	CallArgs args = JS::CallArgsFromVp(argc, vp);
	host_text t = {};
	utf8 text;

	if (!text.get(cx, args.get(0)))
		return false;
	args.rval().setNull();
	return !host_easing(text.s, text.n, &t) || give_text(cx, &t,
			args.rval());
}

/** Get the number of changes to any tree. */
static bool get_version(JSContext *cx, unsigned argc, JS::Value *vp)
{
	CallArgs args = JS::CallArgsFromVp(argc, vp);

	args.rval().setInt32(version & 0x7fffffff);
	return true;
}

/** Choose the changes that the prelude wants to hear about. */
static bool watch(JSContext *cx, unsigned argc, JS::Value *vp)
{
	CallArgs args = JS::CallArgsFromVp(argc, vp);
	int32_t mask = 0;

	if (!JS::ToInt32(cx, args.get(0), &mask))
		return false;
	current(cx)->watch = mask;
	args.rval().setUndefined();
	return true;
}

/** Make an array buffer with a copy of some bytes. */
static JSObject *new_buffer(JSContext *cx, const char *s, size_t length)
{
	RootedObject buffer(cx, JS::NewArrayBuffer(cx, length));

	if (buffer != nullptr && length > 0) {
		JS::AutoCheckCannotGC nogc;
		bool shared;
		memcpy(JS::GetArrayBufferData(buffer, &shared, nogc), s,
				length);
	}
	return buffer;
}

/** Give the answer to a request to the prelude. */
static void on_answer(void *pw, int status, const char *url,
		const char *headers, const char *body, size_t length)
{
	request_state *r = (request_state *)pw;
	jsthread *t = r->thread;

	r->handle = nullptr;
	t->requests.erase(r);
	{
		enter in(t);
		JS::RootedValueArray<4> args(context);
		RootedValue unused(context);
		RootedValue callback(context, JS::ObjectValue(*r->callback));
		JSObject *buffer = new_buffer(context, body, length);
		args[0].setInt32(status);
		if (buffer != nullptr && new_string(context, url, strlen(url),
				args[1]) && new_string(context, headers,
				strlen(headers), args[2])) {
			args[3].setObject(*buffer);
			JS_CallFunctionValue(context, nullptr, callback, args,
					&unused);
		}
	}
	delete r;
	leave(t);
}

/** Free a request that nobody waits for. */
static void drop_request(request_state *r)
{
	if (r->handle != nullptr)
		host_abort(r->handle);
	r->thread->requests.erase(r);
	delete r;
}

/**
 * Send a request: method, address, headers, body, callback, and true to wait.
 */
static bool send(JSContext *cx, unsigned argc, JS::Value *vp)
{
	CallArgs args = JS::CallArgsFromVp(argc, vp);
	jsthread *t = current(cx);
	utf8 method, url, headers, body;

	if (!method.get(cx, args.get(0)) || !url.get(cx, args.get(1)) ||
			!headers.get(cx, args.get(2)) ||
			!body.optional(cx, args.get(3)))
		return false;
	args.rval().setNull();
	if (t->closed || !args.get(4).isObject())
		return true;
	request_state *r = new request_state;
	r->thread = t;
	r->callback.init(cx, &args[4].toObject());
	r->handle = host_request(t->content, method.s, url.s, headers.s,
			body.s, body.n, on_answer, r);
	if (r->handle == nullptr) {
		delete r;
		return true;
	}
	t->requests.insert(r);
	if (JS::ToBoolean(args.get(5))) {
		host_wait(r->handle);
		return !JS_IsExceptionPending(cx);
	}
	args.rval().setNumber((double)(uintptr_t)r);
	return true;
}

/** Stop a request. */
static bool abort_request(JSContext *cx, unsigned argc, JS::Value *vp)
{
	CallArgs args = JS::CallArgsFromVp(argc, vp);
	jsthread *t = current(cx);
	double id = 0;

	if (!JS::ToNumber(cx, args.get(0), &id))
		return false;
	request_state *r = (request_state *)(uintptr_t)id;
	if (t->requests.count(r) != 0)
		drop_request(r);
	args.rval().setUndefined();
	return true;
}

/** Turn text into UTF-8 bytes. */
static bool encode(JSContext *cx, unsigned argc, JS::Value *vp)
{
	CallArgs args = JS::CallArgsFromVp(argc, vp);
	utf8 s;

	if (!s.get(cx, args.get(0)))
		return false;
	JSObject *buffer = new_buffer(cx, s.s, s.n);
	if (buffer == nullptr)
		return false;
	args.rval().setObject(*buffer);
	return true;
}

/** Turn the bytes of an array buffer into text: buffer, start, length. */
static bool decode(JSContext *cx, unsigned argc, JS::Value *vp)
{
	CallArgs args = JS::CallArgsFromVp(argc, vp);
	int32_t start = 0, length = 0;
	std::string copy;

	if (!args.get(0).isObject() || !JS::IsArrayBufferObject(
			&args[0].toObject())) {
		JS_ReportErrorASCII(cx, "Not an ArrayBuffer");
		return false;
	}
	if (!JS::ToInt32(cx, args.get(1), &start) ||
			!JS::ToInt32(cx, args.get(2), &length))
		return false;
	{
		JS::AutoCheckCannotGC nogc;
		bool shared;
		size_t size = JS::GetArrayBufferByteLength(
				&args[0].toObject());
		const char *p = (const char *)JS::GetArrayBufferData(
				&args[0].toObject(), &shared, nogc);
		if (start >= 0 && length >= 0 && (size_t)start + length <=
				size)
			copy.assign(p + start, length);
	}
	return new_string(cx, copy.data(), copy.size(), args.rval());
}

/** Get some random bytes. */
static bool random_bytes(JSContext *cx, unsigned argc, JS::Value *vp)
{
	CallArgs args = JS::CallArgsFromVp(argc, vp);
	int32_t length = 0;

	if (!JS::ToInt32(cx, args.get(0), &length))
		return false;
	std::string bytes(length < 0 || length > 65536 ? 0 : length, 0);
	for (size_t at = 0; at < bytes.size(); at += 256)
		if (getentropy(&bytes[at], std::min<size_t>(256,
				bytes.size() - at)) != 0) {
			JS_ReportErrorASCII(cx, "No random numbers");
			return false;
		}
	JSObject *buffer = new_buffer(cx, bytes.data(), bytes.size());
	if (buffer == nullptr)
		return false;
	args.rval().setObject(*buffer);
	return true;
}

/** Copy a value with all that it contains. */
static bool structured_clone(JSContext *cx, unsigned argc, JS::Value *vp)
{
	CallArgs args = JS::CallArgsFromVp(argc, vp);

	return JS_StructuredClone(cx, args.get(0), args.rval(), nullptr,
			nullptr);
}

/** Run a script text: text, name. */
static bool run_text(JSContext *cx, unsigned argc, JS::Value *vp)
{
	CallArgs args = JS::CallArgsFromVp(argc, vp);
	utf8 s, name;

	if (!s.get(cx, args.get(0)) || !name.get(cx, args.get(1)))
		return false;
	JS::CompileOptions options(cx);
	options.setFileAndLine(name.s, 1);
	JS::SourceText<mozilla::Utf8Unit> source;
	return source.init(cx, s.s, s.n, JS::SourceOwnership::Borrowed) &&
			JS::Evaluate(cx, options, source, args.rval());
}

/** Compile a module: text, address. */
static bool module_compile(JSContext *cx, unsigned argc, JS::Value *vp)
{
	CallArgs args = JS::CallArgsFromVp(argc, vp);
	utf8 s, name;

	if (!s.get(cx, args.get(0)) || !name.get(cx, args.get(1)))
		return false;
	JS::CompileOptions options(cx);
	options.setFileAndLine(name.s, 1);
	JS::SourceText<mozilla::Utf8Unit> source;
	if (!source.init(cx, s.s, s.n, JS::SourceOwnership::Borrowed))
		return false;
	RootedObject module(cx, JS::CompileModule(cx, options, source));
	if (module == nullptr)
		return false;
	RootedString url(cx, JS::ToString(cx, args.get(1)));
	if (url == nullptr)
		return false;
	JS::SetModulePrivate(module, JS::StringValue(url));
	args.rval().setObject(*module);
	return true;
}

/** Get the names that a module imports. */
static bool module_imports(JSContext *cx, unsigned argc, JS::Value *vp)
{
	CallArgs args = JS::CallArgsFromVp(argc, vp);
	RootedObject module(cx, &args.get(0).toObject());
	uint32_t count = JS::GetRequestedModulesCount(cx, module);
	RootedObject array(cx, JS::NewArrayObject(cx, count));
	RootedString name(cx);

	if (array == nullptr)
		return false;
	for (uint32_t i = 0; i < count; i++) {
		name = JS::GetRequestedModuleSpecifier(cx, module, i);
		if (name == nullptr || !JS_DefineElement(cx, array, i, name,
				JSPROP_ENUMERATE))
			return false;
	}
	args.rval().setObject(*array);
	return true;
}

/** Link and run a module, gives the promise of its end. */
static bool module_run(JSContext *cx, unsigned argc, JS::Value *vp)
{
	CallArgs args = JS::CallArgsFromVp(argc, vp);
	RootedObject module(cx, &args.get(0).toObject());

	return JS::ModuleLink(cx, module) && JS::ModuleEvaluate(cx, module,
			args.rval());
}

/** Get the exports of a module. */
static bool module_exports(JSContext *cx, unsigned argc, JS::Value *vp)
{
	CallArgs args = JS::CallArgsFromVp(argc, vp);
	RootedObject module(cx, &args.get(0).toObject());
	JSObject *exports = JS::GetModuleNamespace(cx, module);

	if (exports == nullptr)
		return false;
	args.rval().setObject(*exports);
	return true;
}

/** Find a module for an import. */
static JSObject *resolve_module(JSContext *cx, HandleValue from,
		HandleObject request)
{
	JS::RootedValueArray<2> args(cx);
	RootedValue found(cx);
	JSString *name = JS::GetModuleRequestSpecifier(cx, request);

	if (name == nullptr)
		return nullptr;
	args[0].setString(name);
	args[1].set(from);
	if (!call_handler(cx, current(cx), "module", args, &found))
		return nullptr;
	if (!found.isObject()) {
		JS_ReportErrorASCII(cx, "Module not found");
		return nullptr;
	}
	return &found.toObject();
}

/** Start an import() of a script. */
static bool dynamic_import(JSContext *cx, HandleValue from,
		HandleObject request, HandleObject promise)
{
	JS::RootedValueArray<3> args(cx);
	RootedValue unused(cx);
	JSString *name = JS::GetModuleRequestSpecifier(cx, request);

	if (name == nullptr)
		return false;
	args[0].setString(name);
	args[1].set(from);
	args[2].setObject(*promise);
	return call_handler(cx, current(cx), "dynamic", args, &unused);
}

/** Settle the promise of an import: promise, value, true if it failed. */
static bool settle(JSContext *cx, unsigned argc, JS::Value *vp)
{
	CallArgs args = JS::CallArgsFromVp(argc, vp);
	RootedObject promise(cx, &args.get(0).toObject());

	args.rval().setUndefined();
	return JS::ToBoolean(args.get(2)) ? JS::RejectPromise(cx, promise,
			args.get(1)) : JS::ResolvePromise(cx, promise,
			args.get(1));
}

/** Fill import.meta. */
static bool module_meta(JSContext *cx, HandleValue url, HandleObject meta)
{
	return JS_DefineProperty(cx, meta, "url", url, JSPROP_ENUMERATE);
}

/** Take the prototypes and the functions of the prelude. */
static bool setup(JSContext *cx, unsigned argc, JS::Value *vp)
{
	CallArgs args = JS::CallArgsFromVp(argc, vp);
	jsthread *t = current(cx);

	t->protos = &args.get(0).toObject();
	t->handlers = &args.get(1).toObject();
	return wrap(cx, t->document, args.rval());
}

static const JSPropertySpec node_getters[] = {
	JS_PSG("parentNode", (get_link<host_parent, false>), JSPROP_ENUMERATE),
	JS_PSG("parentElement", (get_link<host_parent, true>),
			JSPROP_ENUMERATE),
	JS_PSG("firstChild", (get_link<host_first, false>), JSPROP_ENUMERATE),
	JS_PSG("lastChild", (get_link<host_last, false>), JSPROP_ENUMERATE),
	JS_PSG("previousSibling", (get_link<host_previous, false>),
			JSPROP_ENUMERATE),
	JS_PSG("nextSibling", (get_link<host_next, false>), JSPROP_ENUMERATE),
	JS_PSG("ownerDocument", get_owner, JSPROP_ENUMERATE),
	JS_PSG("nodeType", get_type, JSPROP_ENUMERATE),
	JS_PSG("nodeName", get_name<'t'>, JSPROP_ENUMERATE),
	JS_PSGS("nodeValue", get_value, set_value, JSPROP_ENUMERATE),
	JS_PSGS("textContent", get_text, set_text, JSPROP_ENUMERATE),
	JS_PS_END
};

static const JSFunctionSpec node_functions[] = {
	JS_FN("appendChild", append_child, 1, JSPROP_ENUMERATE),
	JS_FN("insertBefore", insert_before, 2, JSPROP_ENUMERATE),
	JS_FN("removeChild", remove_child, 1, JSPROP_ENUMERATE),
	JS_FN("contains", contains, 1, JSPROP_ENUMERATE),
	JS_FN("cloneNode", clone_node, 0, JSPROP_ENUMERATE),
	JS_FS_END
};

static const JSPropertySpec parent_getters[] = {
	JS_PSG("firstElementChild", (get_link<host_first, true>),
			JSPROP_ENUMERATE),
	JS_PSG("lastElementChild", (get_link<host_last, true>),
			JSPROP_ENUMERATE),
	JS_PS_END
};

static const JSFunctionSpec parent_functions[] = {
	JS_FN("querySelector", query_one, 1, JSPROP_ENUMERATE),
	JS_FS_END
};

static const JSPropertySpec element_getters[] = {
	JS_PSG("previousElementSibling", (get_link<host_previous, true>),
			JSPROP_ENUMERATE),
	JS_PSG("nextElementSibling", (get_link<host_next, true>),
			JSPROP_ENUMERATE),
	JS_PSG("tagName", get_name<'t'>, JSPROP_ENUMERATE),
	JS_PSG("localName", get_name<'l'>, JSPROP_ENUMERATE),
	JS_PSG("prefix", get_name<'p'>, JSPROP_ENUMERATE),
	JS_PSG("namespaceURI", get_name<'s'>, JSPROP_ENUMERATE),
	JS_PS_END
};

static const JSFunctionSpec element_functions[] = {
	JS_FN("getAttribute", get_attribute, 1, JSPROP_ENUMERATE),
	JS_FN("setAttribute", set_attribute, 2, JSPROP_ENUMERATE),
	JS_FN("hasAttribute", has_attribute, 1, JSPROP_ENUMERATE),
	JS_FN("removeAttribute", remove_attribute, 1, JSPROP_ENUMERATE),
	JS_FN("matches", matches, 1, JSPROP_ENUMERATE),
	JS_FN("closest", closest, 1, JSPROP_ENUMERATE),
	JS_FS_END
};

static const JSPropertySpec data_getters[] = {
	JS_PSGS("data", get_value, set_value, JSPROP_ENUMERATE),
	JS_PSG("previousElementSibling", (get_link<host_previous, true>),
			JSPROP_ENUMERATE),
	JS_PSG("nextElementSibling", (get_link<host_next, true>),
			JSPROP_ENUMERATE),
	JS_PS_END
};

/** Put the native members on a prototype: object, kind. */
static bool members(JSContext *cx, unsigned argc, JS::Value *vp)
{
	CallArgs args = JS::CallArgsFromVp(argc, vp);
	RootedObject o(cx, &args.get(0).toObject());
	utf8 kind;

	if (!kind.get(cx, args.get(1)))
		return false;
	args.rval().setUndefined();
	switch (kind.s[0]) {
	case 'n':
		return JS_DefineProperties(cx, o, node_getters) &&
				JS_DefineFunctions(cx, o, node_functions);
	case 'p':
		return JS_DefineProperties(cx, o, parent_getters) &&
				JS_DefineFunctions(cx, o, parent_functions);
	case 'e':
		return JS_DefineProperties(cx, o, element_getters) &&
				JS_DefineFunctions(cx, o, element_functions);
	case 'd':
		return JS_DefineProperties(cx, o, data_getters);
	}
	return true;
}

/** Make the global object of a worker, the result has its handlers. */
static bool new_worker(JSContext *cx, unsigned argc, JS::Value *vp);

/** End a worker: its handlers. */
static bool end_worker(JSContext *cx, unsigned argc, JS::Value *vp)
{
	CallArgs args = JS::CallArgsFromVp(argc, vp);
	jsthread *t = current(cx);

	args.rval().setUndefined();
	for (jsthread *w : t->workers)
		if (args.get(0).isObject() && w->handlers ==
				&args[0].toObject()) {
			js_destroythread(w);
			break;
		}
	return true;
}

static const JSFunctionSpec services[] = {
	JS_FN("worker", new_worker, 0, 0),
	JS_FN("endWorker", end_worker, 1, 0),
	JS_FN("abort", abort_request, 1, 0),
	JS_FN("animationCancel", animation_cancel, 2, 0),
	JS_FN("animationFrames", animation_frames, 2, 0),
	JS_FN("animationGet", animation_get, 3, 0),
	JS_FN("animationNew", animation_new, 6, 0),
	JS_FN("animationNow", animation_now, 1, 0),
	JS_FN("animationSet", animation_set, 6, 0),
	JS_FN("animations", animation_all, 1, 0),
	JS_FN("attributes", attributes, 1, 0),
	JS_FN("byId", by_id, 2, 0),
	JS_FN("byTag", by_tag, 3, 0),
	JS_FN("children", children, 2, 0),
	JS_FN("connected", connected, 1, 0),
	JS_FN("customs", customs, 2, 0),
	JS_FN("create", create, 4, 0),
	JS_FN("data", data, 2, 0),
	JS_FN("decode", decode, 3, 0),
	JS_FN("doctypeIds", doctype_ids, 1, 0),
	JS_FN("easing", easing_form, 1, 0),
	JS_FN("encode", encode, 1, 0),
	JS_FN("focus", focus, 1, 0),
	JS_FN("focused", focused, 1, 0),
	JS_FN("formGet", form_get, 2, 0),
	JS_FN("formSet", form_set, 3, 0),
	JS_FN("frameWindow", frame_window, 1, 0),
	JS_FN("hits", hits, 3, 0),
	JS_FN("seen", seen, 4, 0),
	JS_FN("isNode", is_node, 1, 0),
	JS_FN("members", members, 2, 0),
	JS_FN("moduleCompile", module_compile, 2, 0),
	JS_FN("moduleExports", module_exports, 1, 0),
	JS_FN("moduleImports", module_imports, 1, 0),
	JS_FN("moduleRun", module_run, 1, 0),
	JS_FN("newDocument", new_document, 0, 0),
	JS_FN("now", now, 0, 0),
	JS_FN("page", page, 3, 0),
	JS_FN("parse", parse_document, 2, 0),
	JS_FN("nameUsed", name_used, 1, 0),
	JS_FN("queryAll", query_all, 2, 0),
	JS_FN("random", random_bytes, 1, 0),
	JS_FN("rect", rect, 1, 0),
	JS_FN("moves", moves, 0, 0),
	JS_FN("observeBoxes", observe_boxes, 1, 0),
	JS_FN("skipped", skipped, 1, 0),
	JS_FN("run", run_text, 2, 0),
	JS_FN("scrollTo", scroll_to, 3, 0),
	JS_FN("send", send, 6, 0),
	JS_FN("setAttributeNS", set_attribute_ns, 4, 0),
	JS_FN("setHTML", set_html, 2, 0),
	JS_FN("setSheet", set_sheet, 2, 0),
	JS_FN("enableLink", enable_link, 1, 0),
	JS_FN("sheetSerial", sheet_serial, 1, 0),
	JS_FN("sheetText", sheet_text, 1, 0),
	JS_FN("adoptSheet", adopt_sheet, 4, 0),
	JS_FN("assignSlot", assign_slot, 2, 0),
	JS_FN("attachShadow", attach_shadow, 3, 0),
	JS_FN("shadow", related_node<host_shadow>, 1, 0),
	JS_FN("host", related_node<host_shadow_host>, 1, 0),
	JS_FN("slot", related_node<host_slot>, 1, 0),
	JS_FN("sheetsPending", sheets_pending, 0, 0),
	JS_FN("setXML", set_xml, 1, 0),
	JS_FN("settle", settle, 3, 0),
	JS_FN("setup", setup, 2, 0),
	JS_FN("structuredClone", structured_clone, 1, 0),
	JS_FN("style", style, 2, 0),
	JS_FN("styleWord", style_word, 2, 0),
	JS_FN("offsetParent", offset_parent, 2, 0),
	JS_FN("textRects", text_rects, 3, 0),
	JS_FN("textAt", text_at, 3, 0),
	JS_FN("caret", caret, 2, 0),
	JS_FN("clipboard", clipboard, 1, 0),
	JS_FN("customProperty", custom_property, 3, 0),
	JS_FN("supports", supports, 1, 0),
	JS_FN("checkType", check_type, 2, 0),
	JS_FN("media", media, 1, 0),
	JS_FN("selector", write_selector, 2, 0),
	JS_FN("setState", set_state, 3, 0),
	JS_FN("validValue", valid_value, 1, 0),
	JS_FN("bounds", bounds, 1, 0),
	JS_FN("parts", parts, 1, 0),
	JS_FN("checkValue", check_value, 2, 0),
	JS_FN("version", get_version, 0, 0),
	JS_FN("isApp", is_app, 0, 0),
	JS_FN("wake", wake, 1, 0),
	JS_FN("watch", watch, 1, 0),
	JS_FN("windowParent", window_parent, 1, 0),
	JS_FN("windowAsk", window_ask, 3, 0),
	JS_FN("windowGo", window_go, 3, 0),
	JS_FN("windowPost", window_post, 4, 0),
	JS_FN("windowSize", window_size, 1, 0),
	JS_FS_END
};

/* Interface to the browser */

void js_initialise(void)
{
	const char *problem = JS_InitWithFailureDiagnostic();

	if (problem != nullptr) {
		host_log(problem);
		return;
	}
	context = JS_NewContext(JS::DefaultHeapMaxBytes);
	if (context == nullptr) {
		host_log("No memory for the script engine");
		return;
	}
	JSContext *cx = context;
	JS_SetGCParameter(cx, JSGC_MAX_BYTES, 0xffffffff);
	JS_SetGCParameter(cx, JSGC_INCREMENTAL_GC_ENABLED, 0);
	JS_SetGCParameter(cx, JSGC_COMPACTING_ENABLED, 0);
	JS_SetGCParameter(cx, JSGC_ALLOCATION_THRESHOLD, 64);
	JS_SetGlobalJitCompilerOption(cx, JSJITCOMPILER_WRITE_PROTECT_CODE, 0);
	JS_SetGlobalJitCompilerOption(cx, JSJITCOMPILER_ION_NORMAL_WARMUP_TRIGGER,
			ION_USES);
	JS::ContextOptionsRef(cx).setAsyncStack(false);
	JS_SetNativeStackQuota(cx, 1024 * 1024);
	js::UseInternalJobQueues(cx);
	JS::SetPromiseRejectionTrackerCallback(cx, on_rejection);
	if (!JS::InitSelfHostedCode(cx)) {
		host_log("The script engine did not start");
		context = nullptr;
		return;
	}
	script_cache_init(cx);
	traced_roots = new std::unordered_set<host_node *>;
	JS_SetGCCallback(cx, on_gc, nullptr);
	js::SetPreserveWrapperCallbacks(cx, preserve_wrapper,
			wrapper_released);
	JSRuntime *rt = JS_GetRuntime(cx);
	JS::SetModuleResolveHook(rt, resolve_module);
	JS::SetModuleMetadataHook(rt, module_meta);
	JS::SetModuleDynamicImportHook(rt, dynamic_import);

	javascript_init();
	JS::RealmOptions options;
	options.creationOptions().setNewCompartmentAndZone();
	first_global = new JS::PersistentRootedObject(cx, JS_NewGlobalObject(
			cx, &global_class, nullptr, JS::FireOnNewGlobalHook,
			options));
	JSAutoRealm in(cx, *first_global);
	JS::CompileOptions compile(cx);
	compile.setFileAndLine("prelude.js", 1);
	prelude_stencil = new RefPtr<JS::Stencil>(script_cache_stencil(cx,
			compile, (const char *)prelude_js, prelude_js_len,
			"prelude.js", &prelude_entry));
	prelude_learns = true;
	if (JS_IsExceptionPending(cx))
		report(cx);
}

void js_finalise(void)
{
	if (context == nullptr)
		return;
	script_cache_finish();
	delete prelude_stencil;
	delete first_global;
	JS_DestroyContext(context);
	JS_ShutDown();
	delete traced_roots;
	context = nullptr;
}

nserror js_newheap(int timeout, jsheap **heap)
{
	*heap = new jsheap { timeout };
	return NSERROR_OK;
}

void js_destroyheap(jsheap *heap)
{
	delete heap;
}

/** Collect the memory of pages that went away. Frames and workers come and go
 * while a page runs, their memory waits for the next usual collection. */
static void collect(void *pw)
{
	collect_planned = false;
	JS_GC(context);
}

/** Let go of a document. Other pages may still use its objects. */
static void free_thread(jsthread *t)
{
	t->global.reset();
	if (!t->inner && !collect_planned) {
		host_schedule(1000, collect, nullptr);
		collect_planned = true;
	}
}

/** Make a global object and run the prelude in it. A worker has an owner. */
static nserror make_thread(browser_window *bw, html_content *content,
		jsthread *owner, jsthread **thread)
{
	JSContext *cx = context;

	if (cx == nullptr || prelude_stencil == nullptr ||
			*prelude_stencil == nullptr)
		return NSERROR_INIT_FAILED;
	JS::RealmOptions options;
	options.creationOptions().setExistingCompartment(*first_global);
	jsthread *t = new jsthread;
	RootedObject global(cx, JS_NewGlobalObject(cx, &global_class, nullptr,
			JS::FireOnNewGlobalHook, options));
	if (global == nullptr) {
		delete t;
		return NSERROR_NOMEM;
	}
	t->global.init(cx, global);
	t->bw = bw;
	static uint32_t last_id;
	t->id = ++last_id;
	live_threads.insert(t);
	t->content = content;
	if (owner != nullptr) {
		t->origin = owner->origin;
	} else {
		char origin[512];

		host_origin(bw, content, origin, sizeof(origin));
		t->origin = origin;
	}
	t->owner = owner;
	t->inner = owner != nullptr || host_is_frame(bw);
	if (owner == nullptr)
		t->document = host_content_document(content);
	else
		owner->workers.insert(t);
	JS::SetReservedSlot(global, 0, JS::PrivateValue(t));
	*thread = t;

	enter in(t);
	RootedObject natives(cx, JS_NewPlainObject(cx));
	JS::InstantiateOptions instantiate;
	JS::RootedScript script(cx, JS::InstantiateGlobalStencil(cx,
			instantiate, *prelude_stencil));
	if (script != nullptr && prelude_learns)
		script_cache_learn(cx, script, *prelude_stencil, prelude_entry);
	prelude_learns = false;
	RootedValue function(cx), unused(cx);
	JS::RootedValueArray<2> args(cx);
	if (natives != nullptr && script != nullptr &&
			JS_DefineProperty(cx, natives, "inWorker", JS::HandleValue(
			owner != nullptr ? JS::TrueHandleValue :
			JS::FalseHandleValue), 0) &&
			JS_DefineFunctions(cx, natives, crypto_functions) &&
			JS_DefineFunctions(cx, natives, services) &&
			JS_DefineFunctions(cx, natives, canvas_functions) &&
			JS_DefineFunctions(cx, natives, media_functions) &&
			JS_ExecuteScript(cx, script, &function)) {
		args[0].setObject(*natives);
		args[1].setObject(*global);
		JS_CallFunctionValue(cx, nullptr, function, args, &unused);
	}
	return NSERROR_OK;
}

nserror js_newthread(jsheap *heap, void *win_priv, void *doc_priv,
		jsthread **thread)
{
	return make_thread((browser_window *)win_priv, (html_content *)doc_priv,
			nullptr, thread);
}

static bool new_worker(JSContext *cx, unsigned argc, JS::Value *vp)
{
	CallArgs args = JS::CallArgsFromVp(argc, vp);
	jsthread *t = current(cx), *w = nullptr;

	if (t->closed || make_thread(nullptr, t->content, t, &w) !=
			NSERROR_OK || w->handlers == nullptr) {
		JS_ReportErrorASCII(cx, "Cannot make a worker");
		return false;
	}
	args.rval().setObject(*w->handlers);
	return true;
}

nserror js_closethread(jsthread *t)
{
	if (t->closed)
		return NSERROR_OK;
	while (!t->workers.empty())
		js_destroythread(*t->workers.begin());
	if (t->owner != nullptr)
		t->owner->workers.erase(t);
	t->owner = nullptr;
	if (t->handlers != nullptr) {
		enter in(t);
		RootedValue unused(context);
		call_handler(context, t, "close",
				JS::HandleValueArray::empty(), &unused);
	}
	t->closed = true;
	host_schedule(-1, on_wake, t);
	while (!t->requests.empty())
		drop_request(*t->requests.begin());
	return NSERROR_OK;
}

void js_destroythread(jsthread *t)
{
	js_closethread(t);
	live_threads.erase(t);
	t->bw = nullptr;
	t->content = nullptr;
	t->destroy = true;
	leave(t);
}

bool js_exec(jsthread *t, const uint8_t *txt, size_t length, const char *name)
{
	bool ok = false;

	if (t == nullptr || t->closed || length == 0)
		return false;
	{
		enter in(t);
		RootedValue unused(context);
		JS::RootedValueArray<1> script(context), before(context);
		call_handler(context, t, "parsed", before, &unused);
		if (wrap(context, host_running_script(t->content), script[0]))
			call_handler(context, t, "script", script, before[0]);
		JS::RootedScript code(context, script_cache_compile(context,
				(const char *)txt, length, name != nullptr ?
				name : "script"));
		ok = code != nullptr && JS_ExecuteScript(context, code);
		if (!ok)
			report(context);
		call_handler(context, t, "script", before, &unused);
	}
	leave(t);
	return ok;
}

bool js_fire_event(jsthread *t, const char *type, dom_document *doc,
		dom_node *target)
{
	engine_event(t, type, (host_node *)target, false, false, nullptr,
			nullptr);
	return true;
}

bool js_user_event(jsthread *t, const char *type, dom_node *target,
		const char *key, const int mouse[4])
{
	return engine_event(t, type, (host_node *)target, true, true, key,
			mouse);
}

void js_animation_events(jsthread *t, const html_animation_event *events,
		int count)
{
	const char *type, *name;
	int pseudo, id;
	double time;
	host_node *n;

	if (t == nullptr)
		return;
	t->in_use++;
	for (int i = 0; i < count && !t->closed && t->handlers != nullptr;
			i++) {
		enter in(t);
		JS::RootedValueArray<6> args(context);
		RootedValue unused(context);
		host_animation_event(events, i, &type, &n, &pseudo, &name,
				&time, &id);
		args[2].setInt32(pseudo);
		args[4].setNumber(time);
		args[5].setInt32(id);
		if (new_string(context, type, strlen(type), args[0], true) &&
				wrap(context, n, args[1]) &&
				new_string(context, name, strlen(name),
				args[3]))
			call_handler(context, t, "animation", args, &unused);
	}
	t->in_use--;
	leave(t);
}

void js_go_back(jsthread *t, int count)
{
	if (t == nullptr || t->closed || t->handlers == nullptr)
		return;
	enter in(t);
	JS::RootedValueArray<1> args(context);
	RootedValue unused(context);
	args[0].setInt32(-count);
	if (!call_handler(context, t, "visit", args, &unused))
		JS_ClearPendingException(context);
}

struct browser_window *js_thread_window(jsthread *t)
{
	return t == nullptr || t->closed ? nullptr : t->bw;
}

void js_flush_sheets(jsthread *t)
{
	if (t == nullptr || t->closed || !t->sheets_pending)
		return;
	t->sheets_pending = false;
	enter in(t);
	RootedValue unused(context);
	if (!call_handler(context, t, "sheets",
			JS::HandleValueArray::empty(), &unused))
		JS_ClearPendingException(context);
}

void js_forget_window(browser_window *bw)
{
	host_forget_window(bw);
}

void js_close_window(browser_window *bw)
{
	auto of_window = [bw](jsthread *t) { return t->bw == bw; };

	for (;;) {
		auto found = std::find_if(live_threads.begin(),
				live_threads.end(), of_window);
		if (found == live_threads.end())
			break;
		jsthread *t = *found;
		js_closethread(t);
		t->bw = nullptr;
	}
}

bool engine_event(jsthread *t, const char *type, host_node *target,
		bool bubbles, bool cancelable, const char *key,
		const int *mouse)
{
	bool stopped = false;

	if (t == nullptr || t->closed || t->handlers == nullptr)
		return false;
	{
		enter in(t);
		JS::RootedValueArray<9> args(context);
		RootedValue result(context);
		args[4].setNull();
		for (int i = 0; i < 4; i++)
			args[5 + i].setInt32(mouse != nullptr ? mouse[i] : 0);
		args[2].setBoolean(bubbles);
		args[3].setBoolean(cancelable);
		if (new_string(context, type, strlen(type), args[0], true) &&
				wrap(context, target, args[1]) &&
				(key == nullptr || new_string(context, key,
				strlen(key), args[4])) && call_handler(context,
				t, "event", args, &result))
			stopped = JS::ToBoolean(result);
	}
	leave(t);
	return stopped;
}

bool js_dom_event_add_listener(jsthread *thread, dom_document *document,
		dom_node *node, dom_string *type, void *function)
{
	return false;
}

void js_handle_new_element(jsthread *thread, dom_element *node)
{
}

void js_event_cleanup(jsthread *thread, dom_event *evt)
{
}
