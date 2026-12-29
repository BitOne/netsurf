/*
 * This file is part of NetSurf, http://www.netsurf-browser.org/
 *
 * NetSurf is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; version 2 of the License.
 */


/* Streams, and the interfaces that need a server or a disk */

/** Make a promise with its two ends. A failure may stay without a reader. */
function deferred() {
	const d = { done: false };
	d.promise = new Promise((resolve, reject) => {
		d.resolve = v => { d.done = true; resolve(v); };
		d.reject = e => { d.done = true; reject(e); };
	});
	d.promise.catch(() => {});
	return d;
}

/** Read the size and the limit of a queue. */
function queueRule(strategy, limit) {
	const high = strategy && strategy.highWaterMark !== undefined ?
		Number(strategy.highWaterMark) : limit;
	const size = strategy && strategy.size;
	if (Number.isNaN(high) || high < 0)
		throw new RangeError("Invalid highWaterMark");
	if (size !== undefined && typeof size !== "function")
		throw new TypeError("size is not a function");
	return { high, size: size === undefined ? () => 1 : v => size(v) };
}

/** Call a method of what a page gave, as a promise. */
function callSource(source, name, ...args) {
	return new Promise(resolve => {
		const f = source[name];
		resolve(f === undefined || f === null ? undefined :
			f.apply(source, args));
	});
}

const readableState = new WeakMap();
const writableState = new WeakMap();

/** Close a readable stream for its readers. */
function endReadable(s) {
	s.state = "closed";
	if (s.reader === null)
		return;
	for (const r of s.reader.waiting.splice(0))
		r.resolve({ done: true, value: undefined });
	s.reader.closed.resolve();
}

/** Make a readable stream fail. */
function failReadable(s, error) {
	if (s.state !== "readable")
		return;
	s.state = "errored";
	s.error = error;
	s.queue = [];
	s.total = 0;
	if (s.reader === null)
		return;
	for (const r of s.reader.waiting.splice(0))
		r.reject(error);
	s.reader.closed.reject(error);
}

/** Ask the source for more if the queue has room. */
function pullReadable(s) {
	if (!s.started || s.state !== "readable" || s.closing || (s.total >=
			s.high && (s.reader === null ||
			s.reader.waiting.length === 0)))
		return;
	if (s.pulling) {
		s.again = true;
		return;
	}
	s.pulling = true;
	callSource(s.source, "pull", s.controller).then(() => {
		s.pulling = false;
		if (s.again) {
			s.again = false;
			pullReadable(s);
		}
	}, e => failReadable(s, e));
}

/** Take the next piece of a readable stream. */
function readChunk(s) {
	s.disturbed = true;
	if (s.state === "errored")
		return Promise.reject(s.error);
	if (s.queue.length > 0) {
		const [value, size] = s.queue.shift();
		s.total = Math.max(0, s.total - size);
		if (s.closing && s.queue.length === 0)
			endReadable(s);
		else
			pullReadable(s);
		return Promise.resolve({ done: false, value });
	}
	if (s.state === "closed")
		return Promise.resolve({ done: true, value: undefined });
	const d = deferred();
	s.reader.waiting.push(d);
	pullReadable(s);
	return d.promise;
}

/** Stop a readable stream. */
function cancelReadable(s, reason) {
	s.disturbed = true;
	if (s.state === "closed")
		return Promise.resolve();
	if (s.state === "errored")
		return Promise.reject(s.error);
	s.queue = [];
	s.total = 0;
	endReadable(s);
	return callSource(s.source, "cancel", reason).then(() => undefined);
}

class ReadableStreamDefaultController {
	#s;
	constructor(s) { this.#s = s; }
	get desiredSize() {
		const s = this.#s;
		return s.state === "errored" ? null : s.state === "closed" ? 0 :
			s.high - s.total;
	}
	get byobRequest() { return null; }
	enqueue(value) {
		const s = this.#s;
		if (s.closing || s.state !== "readable")
			throw new TypeError("The stream is closed");
		if (s.reader !== null && s.reader.waiting.length > 0) {
			s.reader.waiting.shift().resolve({ done: false, value });
		} else {
			let size;
			try {
				size = s.bytes ? value.byteLength :
					Number(s.size(value));
				if (!(size >= 0) || size === Infinity)
					throw new RangeError("Invalid size");
			} catch (e) {
				failReadable(s, e);
				throw e;
			}
			s.queue.push([value, size]);
			s.total += size;
		}
		pullReadable(s);
	}
	close() {
		const s = this.#s;
		if (s.closing || s.state !== "readable")
			throw new TypeError("The stream is closed");
		s.closing = true;
		if (s.queue.length === 0)
			endReadable(s);
	}
	error(e) { failReadable(this.#s, e); }
}
class ReadableByteStreamController extends ReadableStreamDefaultController {}

class ReadableStreamDefaultReader {
	#s;
	#mine;
	constructor(stream) {
		const s = readableState.get(stream);
		if (s === undefined)
			throw new TypeError("Not a ReadableStream");
		if (s.reader !== null)
			throw new TypeError("The stream is locked");
		this.#s = s;
		this.#mine = s.reader = { waiting: [], closed: deferred() };
		if (s.state === "closed")
			s.reader.closed.resolve();
		else if (s.state === "errored")
			s.reader.closed.reject(s.error);
	}
	get closed() { return this.#mine.closed.promise; }
	read(view) {
		if (this.#s === null)
			return Promise.reject(new TypeError("Released"));
		const next = readChunk(this.#s);
		if (view === undefined || !(this instanceof
				ReadableStreamBYOBReader))
			return next;
		return next.then(r => this.#fill(view, r));
	}
	#fill(view, { done, value }) {
		const Kind = view.constructor;
		if (done)
			return { done, value: new Kind(view.buffer,
				view.byteOffset, 0) };
		const from = bytesOf(value), to = bytesOf(view);
		const n = Math.min(from.length, to.length), s = this.#s;
		to.set(from.subarray(0, n));
		if (n < from.length) {
			s.queue.unshift([from.subarray(n), from.length - n]);
			s.total += from.length - n;
			if (s.state === "closed")
				s.state = "readable";
		}
		return { done: false, value: new Kind(view.buffer,
			view.byteOffset, n / (Kind.BYTES_PER_ELEMENT || 1)) };
	}
	cancel(reason) {
		return this.#s === null ? Promise.reject(new TypeError(
			"Released")) : cancelReadable(this.#s, reason);
	}
	releaseLock() {
		if (this.#s === null)
			return;
		const e = new TypeError("The reader was released");
		for (const r of this.#mine.waiting.splice(0))
			r.reject(e);
		if (this.#mine.closed.done)
			this.#mine.closed = deferred();
		this.#mine.closed.reject(e);
		this.#s.reader = null;
		this.#s = null;
	}
}
class ReadableStreamBYOBReader extends ReadableStreamDefaultReader {}

class ReadableStream {
	constructor(source = {}, strategy = {}) {
		if (source === null || typeof source !== "object")
			throw new TypeError("Invalid source");
		const bytes = source.type !== undefined;
		if (bytes && String(source.type) !== "bytes")
			throw new TypeError("Invalid type of source");
		const rule = queueRule(strategy, bytes ? 0 : 1);
		const s = { source, state: "readable", queue: [], total: 0,
			reader: null, started: false, closing: false, pulling:
			false, again: false, disturbed: false, bytes, ...rule };
		s.controller = new (bytes ? ReadableByteStreamController :
			ReadableStreamDefaultController)(s);
		readableState.set(this, s);
		const first = source.start === undefined ? undefined :
			source.start(s.controller);
		Promise.resolve(first).then(() => {
			s.started = true;
			pullReadable(s);
		}, e => failReadable(s, e));
	}
	static from(list) {
		const make = list[Symbol.asyncIterator] || list[Symbol.iterator];
		if (typeof make !== "function")
			throw new TypeError("Not iterable");
		const it = make.call(list);
		return new ReadableStream({
			async pull(c) {
				const r = await it.next();
				if (r.done)
					c.close();
				else
					c.enqueue(await r.value);
			},
			async cancel(reason) {
				if (it.return)
					await it.return(reason);
			}
		}, { highWaterMark: 0 });
	}
	get locked() { return readableState.get(this).reader !== null; }
	cancel(reason) {
		return this.locked ? Promise.reject(new TypeError(
			"The stream is locked")) :
			cancelReadable(readableState.get(this), reason);
	}
	getReader(options = {}) {
		if (options.mode === undefined)
			return new ReadableStreamDefaultReader(this);
		if (options.mode !== "byob" || !readableState.get(this).bytes)
			throw new TypeError("Invalid mode");
		return new ReadableStreamBYOBReader(this);
	}
	pipeThrough(pair, options) {
		if (this.locked || pair.writable.locked)
			throw new TypeError("The stream is locked");
		this.pipeTo(pair.writable, options).catch(() => {});
		return pair.readable;
	}
	async pipeTo(to, { preventClose, preventAbort, preventCancel,
			signal } = {}) {
		if (this.locked || to.locked)
			throw new TypeError("The stream is locked");
		const reader = this.getReader(), writer = to.getWriter();
		const stop = deferred();
		const abort = () => stop.reject(signal.reason);
		if (signal && signal.aborted)
			abort();
		else if (signal)
			signal.addEventListener("abort", abort);
		let reading = false;
		try {
			for (;;) {
				await Promise.race([writer.ready, stop.promise]);
				reading = true;
				const { done, value } = await Promise.race([
					reader.read(), stop.promise,
					writer.closed.then(() => {
						reading = false;
						throw new TypeError("Closed");
					}, e => {
						reading = false;
						throw e;
					})]);
				if (done)
					break;
				reading = false;
				writer.write(value).catch(() => {});
			}
			if (!preventClose)
				await writer.close();
		} catch (e) {
			const cut = signal && signal.aborted;
			if (!preventAbort && (cut || reading))
				await writer.abort(e).catch(() => {});
			if (!preventCancel && (cut || !reading))
				await reader.cancel(e).catch(() => {});
			throw e;
		} finally {
			if (signal)
				signal.removeEventListener("abort", abort);
			reader.releaseLock();
			writer.releaseLock();
		}
	}
	tee() {
		const reader = this.getReader(), ends = [], reasons = [];
		const gone = [false, false], all = deferred();
		let busy = false;
		const branch = i => new ReadableStream({
			start(c) { ends[i] = c; },
			pull() {
				if (busy)
					return undefined;
				busy = true;
				return reader.read().then(({ done, value }) => {
					busy = false;
					ends.forEach((c, k) => {
						if (gone[k])
							return;
						if (done)
							c.close();
						else
							c.enqueue(value);
					});
					if (done)
						all.resolve();
				}, e => ends.forEach(c => c.error(e)));
			},
			cancel(reason) {
				gone[i] = true;
				reasons[i] = reason;
				if (gone[0] && gone[1])
					all.resolve(reader.cancel(reasons));
				return all.promise;
			}
		});
		return [branch(0), branch(1)];
	}
	values({ preventCancel = false } = {}) {
		const reader = this.getReader();
		return {
			async next() {
				const r = await reader.read();
				if (r.done)
					reader.releaseLock();
				return r;
			},
			async return(value) {
				if (!preventCancel)
					await reader.cancel(value);
				reader.releaseLock();
				return { done: true, value };
			},
			[Symbol.asyncIterator]() { return this; }
		};
	}
	[Symbol.asyncIterator](options) { return this.values(options); }
}

/** Make a writable stream fail. */
function failWritable(s, error) {
	if (s.state !== "writable" && s.state !== "closing")
		return;
	s.state = "errored";
	s.error = error;
	for (const w of s.queue.splice(0))
		w.d.reject(error);
	s.total = 0;
	if (s.ready.done)
		s.ready = deferred();
	s.ready.reject(error);
	s.closed.reject(error);
}

/** Give the next piece to the place where a writable stream ends. */
function pushWritable(s) {
	if (!s.started || s.busy || s.queue.length === 0)
		return;
	const w = s.queue[0];
	s.busy = true;
	(w.close ? callSource(s.sink, "close") : callSource(s.sink, "write",
			w.value, s.controller)).then(() => {
		s.busy = false;
		if (s.queue[0] === w)
			s.queue.shift();
		s.total = Math.max(0, s.total - w.size);
		w.d.resolve();
		if (w.close) {
			s.state = "closed";
			s.closed.resolve();
			return;
		}
		if (s.state === "writable" && s.total < s.high)
			s.ready.resolve();
		pushWritable(s);
	}, e => {
		s.busy = false;
		w.d.reject(e);
		failWritable(s, e);
	});
}

/** Put a piece, or the end, in the queue of a writable stream. */
function queueWritable(s, value, close) {
	if (s.state !== "writable")
		return Promise.reject(s.state === "errored" ? s.error :
			new TypeError("The stream is closed"));
	const w = { value, close, size: 0, d: deferred() };
	if (close) {
		s.state = "closing";
		s.ready.resolve();
	} else {
		try {
			w.size = Number(s.size(value));
		} catch (e) {
			failWritable(s, e);
			return Promise.reject(e);
		}
		s.total += w.size;
		if (s.total >= s.high && s.ready.done)
			s.ready = deferred();
	}
	s.queue.push(w);
	pushWritable(s);
	return w.d.promise;
}

/** Stop a writable stream at once. */
function abortWritable(s, reason) {
	if (s.state === "closed" || s.state === "errored")
		return Promise.resolve();
	s.stop.abort(reason);
	failWritable(s, reason);
	return callSource(s.sink, "abort", reason).then(() => undefined);
}

class WritableStreamDefaultController {
	#s;
	constructor(s) { this.#s = s; }
	get signal() { return this.#s.stop.signal; }
	error(e) { failWritable(this.#s, e); }
}
class WritableStreamDefaultWriter {
	#s;
	constructor(stream) {
		const s = writableState.get(stream);
		if (s === undefined)
			throw new TypeError("Not a WritableStream");
		if (s.writer !== null)
			throw new TypeError("The stream is locked");
		this.#s = s;
		s.writer = this;
	}
	#own() {
		if (this.#s === null)
			throw new TypeError("The writer was released");
		return this.#s;
	}
	get closed() {
		return this.#s === null ? Promise.reject(new TypeError(
			"Released")) : this.#s.closed.promise;
	}
	get ready() {
		return this.#s === null ? Promise.reject(new TypeError(
			"Released")) : this.#s.ready.promise;
	}
	get desiredSize() {
		const s = this.#own();
		return s.state === "errored" ? null : s.state === "closed" ? 0 :
			s.high - s.total;
	}
	async write(value) { return queueWritable(this.#own(), value, false); }
	async close() { return queueWritable(this.#own(), undefined, true); }
	async abort(reason) { return abortWritable(this.#own(), reason); }
	releaseLock() {
		if (this.#s !== null)
			this.#s.writer = null;
		this.#s = null;
	}
}
class WritableStream {
	constructor(sink = {}, strategy = {}) {
		const s = { sink, state: "writable", queue: [], total: 0,
			writer: null, started: false, busy: false, ready:
			deferred(), closed: deferred(), stop:
			new AbortController(), ...queueRule(strategy, 1) };
		s.controller = new WritableStreamDefaultController(s);
		writableState.set(this, s);
		if (s.high > 0)
			s.ready.resolve();
		const first = sink.start === undefined ? undefined :
			sink.start(s.controller);
		Promise.resolve(first).then(() => {
			s.started = true;
			pushWritable(s);
		}, e => failWritable(s, e));
	}
	get locked() { return writableState.get(this).writer !== null; }
	getWriter() { return new WritableStreamDefaultWriter(this); }
	abort(reason) {
		return this.locked ? Promise.reject(new TypeError(
			"The stream is locked")) :
			abortWritable(writableState.get(this), reason);
	}
	close() {
		return this.locked ? Promise.reject(new TypeError(
			"The stream is locked")) :
			queueWritable(writableState.get(this), undefined, true);
	}
}

class TransformStreamDefaultController {
	#out;
	#fail;
	#end;
	constructor(out, fail, end) {
		this.#out = out;
		this.#fail = fail;
		this.#end = end;
	}
	get desiredSize() { return this.#out.desiredSize; }
	enqueue(value) { this.#out.enqueue(value); }
	error(e) { this.#fail(e); }
	terminate() { this.#end(); }
}
class TransformStream {
	constructor(change = {}, inside = {}, outside = {}) {
		let out, input, open = false, room = deferred();
		const make = () => {
			open = true;
			room.resolve();
		};
		const readable = new ReadableStream({
			start(c) { out = c; },
			pull: make,
			cancel(reason) {
				input.error(reason);
				make();
				return callSource(change, "cancel", reason);
			}
		}, { highWaterMark: 0, ...outside });
		const fail = e => {
			out.error(e);
			input.error(e);
			make();
		};
		const controller = new TransformStreamDefaultController({
			get desiredSize() { return out.desiredSize; },
			enqueue(value) {
				open = out.desiredSize > 1;
				out.enqueue(value);
			}
		},
			fail, () => {
				out.close();
				input.error(new TypeError("Terminated"));
			});
		const started = deferred();
		const writable = new WritableStream({
			start(c) {
				input = c;
				return started.promise;
			},
			async write(value) {
				if (!open) {
					room = deferred();
					await room.promise;
				}
				try {
					if (change.transform === undefined)
						controller.enqueue(value);
					else
						await change.transform(value,
							controller);
				} catch (e) {
					fail(e);
					throw e;
				}
			},
			async close() {
				try {
					await callSource(change, "flush",
						controller);
				} catch (e) {
					fail(e);
					throw e;
				}
				if (readableState.get(readable).state ===
						"readable" && !readableState
						.get(readable).closing)
					out.close();
			},
			abort(reason) {
				out.error(reason);
				return callSource(change, "cancel", reason);
			}
		}, inside);
		hide(this, "readable", readable);
		hide(this, "writable", writable);
		started.resolve(change.start === undefined ? undefined :
			change.start(controller));
	}
}

class CountQueuingStrategy {
	constructor({ highWaterMark }) { this.highWaterMark = highWaterMark; }
	get size() { return () => 1; }
}
class ByteLengthQueuingStrategy {
	constructor({ highWaterMark }) { this.highWaterMark = highWaterMark; }
	get size() { return v => v.byteLength; }
}

class TextDecoderStream {
	constructor(label, options) {
		const d = new TextDecoder(label, options);
		const pair = new TransformStream({
			transform(v, c) {
				const text = d.decode(v, { stream: true });
				if (text !== "")
					c.enqueue(text);
			},
			flush(c) {
				const text = d.decode();
				if (text !== "")
					c.enqueue(text);
			}
		});
		hide(this, "encoding", d.encoding);
		hide(this, "readable", pair.readable);
		hide(this, "writable", pair.writable);
	}
}
class TextEncoderStream {
	constructor() {
		const e = new TextEncoder();
		const pair = new TransformStream({
			transform(v, c) {
				if (String(v) !== "")
					c.enqueue(e.encode(v));
			}
		});
		hide(this, "encoding", "utf-8");
		hide(this, "readable", pair.readable);
		hide(this, "writable", pair.writable);
	}
}

/** Make a stream that gives some bytes. */
function streamOfBytes(bytes) {
	return new ReadableStream({
		type: "bytes",
		pull(c) {
			if (bytes.length > 0)
				c.enqueue(bytes.slice());
			c.close();
		}
	});
}

/** Tell if somebody read from a stream. */
function streamUsed(stream) {
	return readableState.get(stream).disturbed;
}

/** Read all bytes of a stream. */
async function readStream(stream) {
	const parts = [];
	for await (const p of stream) {
		if (!ArrayBuffer.isView(p) && !(p instanceof ArrayBuffer))
			throw new TypeError("The stream does not give bytes");
		parts.push(bytesOf(p).slice());
	}
	return joinBytes(parts);
}

class EventSource extends EventTarget {
	#state = 0;
	#stop = null;
	#timer = 0;
	#last = "";
	#wait = 3000;
	constructor(url, { withCredentials = false } = {}) {
		super();
		hide(this, "url", new URL(url, baseURL()).href);
		hide(this, "withCredentials", !!withCredentials);
		this.#open();
	}
	get readyState() { return this.#state; }
	#open() {
		this.#stop = new AbortController();
		const headers = { accept: "text/event-stream" };
		if (this.#last !== "")
			headers["last-event-id"] = this.#last;
		fetch(this.url, { headers, signal: this.#stop.signal, cache:
				"no-store" }).then(async r => {
			if (!r.ok || !/^text\/event-stream/.test(r.headers.get(
					"content-type")))
				return this.#fail();
			this.#state = 1;
			fire(this, "open");
			this.#read(await r.text());
			return this.#again();
		}).catch(() => this.#again());
	}
	#fail() {
		this.#state = 2;
		fire(this, "error");
	}
	#again() {
		if (this.#state === 2)
			return;
		this.#state = 0;
		fire(this, "error");
		this.#timer = window.setTimeout(() => this.#open(), this.#wait);
	}
	#read(text) {
		let data = [], type = "message";
		for (const line of text.split(/\r\n|\r|\n/)) {
			const m = /^([^:]*)(?:: ?(.*))?$/s.exec(line);
			const value = m[2] || "";
			if (line === "") {
				if (data.length > 0 && this.#state === 1)
					fire(this, type, { data: data.join("\n"),
						lastEventId: this.#last, origin:
						new URL(this.url).origin },
						MessageEvent);
				data = [];
				type = "message";
			} else if (m[1] === "data") {
				data.push(value);
			} else if (m[1] === "event") {
				type = value || "message";
			} else if (m[1] === "id") {
				this.#last = value;
			} else if (m[1] === "retry" && /^\d+$/.test(value)) {
				this.#wait = Number(value);
			}
		}
	}
	close() {
		this.#state = 2;
		window.clearTimeout(this.#timer);
		this.#stop.abort();
	}
}
constants(EventSource, { CONNECTING: 0, OPEN: 1, CLOSED: 2 });
defineHandlers(EventSource.prototype, ["open", "message", "error"]);

class WebSocket extends EventTarget {
	#state = 0;
	binaryType = "blob";
	constructor(url, protocols = []) {
		super();
		const at = new URL(url, baseURL());
		at.protocol = at.protocol.replace(/^http/, "ws");
		if (!/^wss?:$/.test(at.protocol) || at.hash !== "" ||
				new Set([protocols].flat()).size !==
				[protocols].flat().length)
			throw domError(12);
		hide(this, "url", at.href);
		window.setTimeout(() => this.#end(), 0);
	}
	get readyState() { return this.#state; }
	get bufferedAmount() { return 0; }
	get extensions() { return ""; }
	get protocol() { return ""; }
	#end() {
		this.#state = 3;
		fire(this, "error");
		fire(this, "close", { code: 1006 }, CloseEvent);
	}
	send() {
		if (this.#state === 0)
			throw domError(11);
	}
	close(code) {
		if (code !== undefined && code !== 1000 && !(code >= 3000 &&
				code <= 4999))
			throw domError(15);
		if (this.#state === 0)
			this.#state = 2;
	}
}
constants(WebSocket, { CONNECTING: 0, OPEN: 1, CLOSING: 2, CLOSED: 3 });
defineHandlers(WebSocket.prototype, ["open", "message", "error", "close"]);

class IDBRequest extends EventTarget {
	#error = null;
	get readyState() { return this.#error === null ? "pending" : "done"; }
	get error() { return this.#error; }
	get result() { throw domError(11); }
	get source() { return null; }
	get transaction() { return null; }
	static refuse(request) {
		window.setTimeout(() => {
			request.#error = domError(11,
				"This browser does not keep databases");
			fire(request, "error", { bubbles: true, cancelable:
				true });
		}, 0);
		return request;
	}
}
const refuseRequest = IDBRequest.refuse;
delete IDBRequest.refuse;
defineHandlers(IDBRequest.prototype, ["success", "error"]);
class IDBOpenDBRequest extends IDBRequest {}
defineHandlers(IDBOpenDBRequest.prototype, ["blocked", "upgradeneeded"]);
class IDBFactory {
	open() { return refuseRequest(new IDBOpenDBRequest()); }
	deleteDatabase() { return refuseRequest(new IDBOpenDBRequest()); }
	databases() { return Promise.resolve([]); }
	cmp(a, b) { return a < b ? -1 : a > b ? 1 : 0; }
}
class IDBKeyRange {}
class IDBDatabase extends EventTarget {}
class IDBTransaction extends EventTarget {}
class IDBObjectStore {}
class IDBIndex {}
class IDBCursor {}

const STREAM_CLASSES = { ReadableStream, ReadableStreamDefaultReader,
	ReadableStreamBYOBReader, ReadableStreamDefaultController,
	ReadableByteStreamController, WritableStream,
	WritableStreamDefaultWriter, WritableStreamDefaultController,
	TransformStream, TransformStreamDefaultController,
	CountQueuingStrategy, ByteLengthQueuingStrategy, TextDecoderStream,
	TextEncoderStream, EventSource, WebSocket, IDBRequest,
	IDBOpenDBRequest, IDBFactory, IDBKeyRange, IDBDatabase, IDBTransaction,
	IDBObjectStore, IDBIndex, IDBCursor };
tag(...Object.values(STREAM_CLASSES));
expose({ ...STREAM_CLASSES, indexedDB: new IDBFactory() });

/* Promises that fail without anybody to know */

let lostPromises = [];

/** Tell the page about promises that failed and still have no reader. */
function tellLost() {
	const list = lostPromises;
	lostPromises = null;
	for (const [promise, reason] of list) {
		if (fire(window, "unhandledrejection", { cancelable: true,
				promise, reason }, PromiseRejectionEvent))
			$.page("log", "Unhandled rejection: " + String(reason) +
				(reason && reason.stack ? "\n" + reason.stack :
				""));
	}
	lostPromises = [];
}
handlers.rejection = (promise, reason, handled) => {
	if (lostPromises === null)
		return;
	if (handled) {
		lostPromises = lostPromises.filter(p => p[0] !== promise);
		return;
	}
	if (lostPromises.push([promise, reason]) === 1)
		window.setTimeout(tellLost, 0);
};
