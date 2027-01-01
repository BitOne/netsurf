const startTime = $.now();

/** Get the time since the page started. */
function now() {
	return $.now() - startTime;
}

/* Timers */

const timers = new Map();
let lastTimer = 0;
let frames = [];
let nextFrame = -1;
let planned = Infinity;

/** Ask the browser for a call when the next timer ends. */
function plan() {
	let next = nextFrame >= 0 ? nextFrame : Infinity;
	for (const t of timers.values())
		if (t.at < next)
			next = t.at;
	if (next === planned)
		return;
	planned = next;
	$.wake(next === Infinity ? -1 : Math.max(0, Math.ceil(next -
		$.now())));
}

/** Add a timer. */
function addTimer(callback, ms, args, every) {
	ms = Math.max(0, Number(ms) || 0);
	if (depthOfTimer > 5)
		ms = Math.max(4, ms);
	const id = ++lastTimer;
	timers.set(id, { id, callback, args, every: every ? Math.max(1, ms) :
		-1, at: $.now() + ms, depth: depthOfTimer + 1 });
	plan();
	return id;
}

/** Make sure that the next frame will come. */
function planFrame() {
	if (nextFrame < 0) {
		nextFrame = Math.max($.now(), lastFrame + 16);
		plan();
	}
}
let lastFrame = 0;
let depthOfTimer = 0;

/** Run code of the page and report its errors. */
function guarded(f, self, args) {
	try {
		if (typeof f === "function")
			f.apply(self, args);
		else
			$.run(String(f), "timer");
	} catch (error) {
		reportError(error);
	}
	$.page("jobs");
}

handlers.wake = () => {
	settleParsed(false);
	planned = Infinity;
	const time = $.now();
	const due = [...timers.values()].filter(t => t.at <= time)
		.sort((a, b) => a.at - b.at || a.id - b.id);
	for (const t of due) {
		if (timers.get(t.id) !== t)
			continue;
		if (t.every < 0)
			timers.delete(t.id);
		depthOfTimer = t.depth;
		guarded(t.callback, window, t.args);
		if (t.every >= 0)
			t.at = Math.max($.now(), t.at + t.every);
		if ($.now() - time > 50)
			break;
	}
	depthOfTimer = 0;
	if (nextFrame >= 0 && $.now() >= nextFrame) {
		nextFrame = -1;
		lastFrame = $.now();
		const list = frames;
		frames = [];
		const stamp = now();
		for (const f of list)
			if (!f.cancelled)
				guarded(f.callback, window, [stamp]);
		const moves = boxObservers.size > 0 ? $.moves() : -1;
		if (moves >= 0)
			for (const o of [...boxObservers])
				checkBoxes(o, moves);
		if (boxObservers.size > 0 && frames.length === 0)
			addTimer(planFrame, 200, [], false);
	}
	planned = Infinity;
	plan();
};

const WINDOW = {
	setTimeout(f, ms, ...args) { return addTimer(f, ms, args, false); },
	setInterval(f, ms, ...args) { return addTimer(f, ms, args, true); },
	clearTimeout(id) { timers.delete(Number(id)); },
	clearInterval(id) { timers.delete(Number(id)); },
	requestAnimationFrame(callback) {
		const f = { id: ++lastTimer, callback, cancelled: false };
		frames.push(f);
		planFrame();
		return f.id;
	},
	cancelAnimationFrame(id) {
		for (const f of frames)
			if (f.id === id)
				f.cancelled = true;
	},
	requestIdleCallback(callback) {
		return addTimer(() => callback({ didTimeout: false,
			timeRemaining: () => 10 }), 1, [], false);
	},
	cancelIdleCallback(id) { timers.delete(id); },
	queueMicrotask(callback) {
		if (typeof callback !== "function")
			throw new TypeError("Argument is not a function");
		resolved.then(() => {
			try {
				callback();
			} catch (error) {
				reportError(error);
			}
		});
	},
	structuredClone(v) { return cloneMessage(v, $.structuredClone); },
	reportError(e) { reportError(e); },
	atob(text) {
		text = String(text).replace(/[ \t\r\n\f]+/g, "");
		if (text.length % 4 === 0)
			text = text.replace(/==?$/, "");
		if (text.length % 4 === 1 || /[^A-Za-z0-9+\/]/.test(text))
			throw domError(5);
		let out = "", bits = 0, n = 0;
		for (let i = 0; i < text.length; i++) {
			bits = bits << 6 | BASE64.indexOf(text[i]);
			n += 6;
			if (n >= 8) {
				n -= 8;
				out += String.fromCharCode(bits >> n & 255);
			}
		}
		return out;
	},
	btoa(text) {
		text = String(text);
		let out = "";
		for (let i = 0; i < text.length; i += 3) {
			const a = text.charCodeAt(i);
			const b = text.charCodeAt(i + 1);
			const c = text.charCodeAt(i + 2);
			if (a > 255 || b > 255 || c > 255)
				throw domError(5);
			out += BASE64[a >> 2] + BASE64[(a & 3) << 4 | b >> 4] +
				(i + 1 < text.length ? BASE64[(b & 15) << 2 |
				c >> 6] : "=") + (i + 2 < text.length ?
				BASE64[c & 63] : "=");
		}
		return out;
	},
	alert(message = "") { $.page("log", "alert: " + message); },
	confirm(message = "") {
		$.page("log", "confirm: " + message);
		return true;
	},
	prompt(message = "", value = null) { return value; },
	print() {},
	stop() {},
	focus() {},
	blur() {},
	close() {},
	open(url = "", target = "") {
		const w = frameNamed(target) || window;
		if (url !== "")
			w.location.href = new URL(url, baseURL()).href;
		return w;
	},
	moveTo() {}, moveBy() {}, resizeTo() {}, resizeBy() {},
	captureEvents() {}, releaseEvents() {},
	scrollTo(x, y) {
		const s = $.windowSize(true);
		const to = scrollArgs(x, y, [s[2], s[3]]);
		scrollWith(null, to[0], to[1], x);
	},
	scroll(x, y) { WINDOW.scrollTo(x, y); },
	scrollBy(x, y) {
		const s = $.windowSize(true);
		const by = scrollArgs(x, y, [0, 0]);
		scrollWith(null, s[2] + by[0], s[3] + by[1], x);
	},
	matchMedia(query) { return new MediaQueryList(STATE, String(query)); },
	postMessage(data, options, transfer) {
		const origin = window.location.origin;
		const ports = portsOf(transfer || options);
		data = cloneMessage(data, $.structuredClone);
		addTimer(() => fire(window, "message", { data, origin, ports,
			source: window }, MessageEvent), 0, [], false);
	}
};
const BASE64 = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz" +
	"0123456789+/";
const resolved = Promise.resolve();

const mediaLists = new Set();

class MediaQueryList extends EventTarget {
	#queries;
	#matched;
	constructor(key, query) {
		if (key !== STATE)
			illegal();
		super();
		this.#queries = query.trim() === "" ? [] : splitOutside(query,
			",").map(q => $.media(q) === 2 ? "not all" :
			plainCondition(q.trim()));
		this.#matched = this.matches;
		mediaLists.add(new WeakRef(this));
	}
	get media() { return this.#queries.join(", "); }
	get matches() {
		return this.#queries.length === 0 ||
			this.#queries.some(q => $.media(q) === 1);
	}
	addListener(f) { this.addEventListener("change", f); }
	removeListener(f) { this.removeEventListener("change", f); }

	/** Send an event if the result is another one than before. */
	static check(list) {
		const matches = list.matches;
		if (list.#matched !== matches) {
			list.#matched = matches;
			fire(list, "change", { media: list.media, matches },
				MediaQueryListEvent);
		}
	}
}
defineHandlers(MediaQueryList.prototype, ["change"]);
const checkMedia = MediaQueryList.check;
delete MediaQueryList.check;

/** Look at all media queries again after a change of the window. */
function mediaChanged() {
	for (const ref of mediaLists) {
		const list = ref.deref();
		if (list === undefined)
			mediaLists.delete(ref);
		else
			checkMedia(list);
	}
}

/* Place, history, machine */

class Location {
	constructor() { illegal(); }
	get href() { return $.page("url"); }
	set href(v) { this[STATE](v); }
	assign(v) { this[STATE](v); }
	replace(v) { this[STATE](v); }
	reload() { $.page("reload"); }
	get origin() { return locationPart("origin"); }
	get ancestorOrigins() { return []; }
	toString() { return this.href; }
}
for (const part of ["protocol", "host", "hostname", "port", "pathname",
		"search", "hash"])
	Object.defineProperty(Location.prototype, part, {
		get() { return locationPart(part); },
		set(v) {
			const url = new URL(this.href);
			url[part] = v;
			this[STATE](url.href);
		},
		enumerable: true, configurable: true
	});

/** Get a part of the address of the page. */
function locationPart(part) {
	try {
		return new URL($.page("url"))[part];
	} catch {
		return part === "origin" ? "null" : "";
	}
}

/** Go to another address, or only to another place of this page. */
hide(Location.prototype, STATE, function (v, post) {
	const from = $.page("url");
	const to = $.page("join", String(v), document.baseURI);
	if (/^javascript:/i.test(v)) {
		addTimer(decodeURIComponent(String(v).slice(11)), 0, [], false);
		return;
	}
	if (to === null)
		throw domError(12);
	if (post === undefined && to.includes("#") &&
			to.split("#")[0] === from.split("#")[0]) {
		if (to === from)
			return;
		entries.length = ++entry;
		entries.push([null, to]);
		$.page("set-url", to);
		countVisits();
		scrollToHash();
		addTimer(() => fire(window, "hashchange", { oldURL: from,
			newURL: to }, HashChangeEvent), 0, [], false);
		return;
	}
	$.page("go", to, post);
});

/** Show the element that the address names. */
function scrollToHash() {
	const id = locationPart("hash").slice(1);
	if (id === "")
		return;
	const e = document.getElementById(id) ||
		document.getElementById(decodeURIComponent(id));
	if (e !== null)
		e.scrollIntoView();
}

const entries = [[null, $.page("url")]];
let entry = 0;

/** Change the state and the address of the page, in a new entry if asked. */
function putState(add, state, url) {
	const to = url === undefined || url === null ?
		$.page("url") : new URL(url, baseURL()).href;
	if (to !== $.page("url") && new URL(to).origin !==
			window.location.origin)
		throw domError(18);
	const visit = [$.structuredClone(state), to];
	if (add)
		entries.length = ++entry;
	entries[entry] = visit;
	$.page("set-url", to);
	countVisits();
}

/** Tell the browser how many entries are before and after this one. */
function countVisits() {
	$.page("visits", String(entry), String(entries.length - 1 - entry));
}

handlers.visit = n => goBy(n);

/** Go n pages forward, or back if n is negative. */
function goBy(n) {
	if (n === 0)
		return $.page("reload");
	if (entries[entry + n] === undefined)
		return $.page("history", n);
	addTimer(() => {
		const from = $.page("url");
		entry += n;
		const [state, to] = entries[entry];
		$.page("set-url", to);
		countVisits();
		fire(window, "popstate", { state }, PopStateEvent);
		if (to.split("#")[0] === from.split("#")[0] && to !== from)
			fire(window, "hashchange", { oldURL: from,
				newURL: to }, HashChangeEvent);
	}, 0, [], false);
}

/* The private functions are those of the page that owns the object. A page may
 * call the methods of a frame on its own history. */
class History {
	scrollRestoration = "auto";
	#length = () => entries.length;
	#state = () => entries[entry][0];
	#put = putState;
	#go = goBy;
	get length() { return this.#length(); }
	get state() { return this.#state(); }
	pushState(state, title, url) { this.#put(true, state, url); }
	replaceState(state, title, url) { this.#put(false, state, url); }
	go(n = 0) { this.#go(n); }
	back() { this.#go(-1); }
	forward() { this.#go(1); }
}

/** Limit a width for pages that have a layout for phones below 768 pixels. */
function seenWidth(width) {
	return $.page("mobile") ? Math.min(width, 767) : width;
}

class Navigator {
	get userAgent() {
		return $.page("mobile") ? "Mozilla/5.0 (Android 14; Mobile; " +
			"rv:140.0) Gecko/140.0 Firefox/140.0" :
			"Mozilla/5.0 (X11; Linux i686; rv:140.0) " +
			"Gecko/20100101 Firefox/140.0";
	}
	get appCodeName() { return "Mozilla"; }
	get appName() { return "Netscape"; }
	get appVersion() { return $.page("mobile") ?
		"5.0 (Android 14)" : "5.0 (X11)"; }
	get platform() { return $.page("mobile") ? "Linux armv81" :
		"Linux i686"; }
	get product() { return "Gecko"; }
	get productSub() { return "20100101"; }
	get vendor() { return ""; }
	get vendorSub() { return ""; }
	get language() { return "en-US"; }
	get languages() { return LANGUAGES; }
	get onLine() { return true; }
	get cookieEnabled() { return true; }
	get doNotTrack() { return "unspecified"; }
	get hardwareConcurrency() { return 1; }
	get maxTouchPoints() { return 0; }
	get webdriver() { return false; }
	get pdfViewerEnabled() { return false; }
	get plugins() { return []; }
	get mimeTypes() { return []; }
	javaEnabled() { return false; }
	sendBeacon(url, data = null) {
		const [body, type] = requestBody(data);
		send("POST", new URL(url, baseURL()).href,
			type === null ? [] : [["content-type", type]], body,
			() => {});
		return true;
	}
	registerProtocolHandler() {}
	vibrate() { return false; }
}
const LANGUAGES = Object.freeze(["en-US", "en"]);

class Screen {
	get width() {
		return seenWidth(Math.max(800, $.windowSize()[0]));
	}
	get height() { return Math.max(480, $.windowSize()[1]); }
	get availWidth() { return this.width; }
	get availHeight() { return this.height; }
	get availLeft() { return 0; }
	get availTop() { return 0; }
	get colorDepth() { return 24; }
	get pixelDepth() { return 24; }
	get orientation() {
		return { type: "landscape-primary", angle: 0,
			addEventListener() {} };
	}
}

/** A class whose constructor gives back its argument. Private fields of the
 * classes below it are then added to that object, which may be a proxy. */
class Given {
	constructor(o) { return o; }
}

/** Adds the map of a storage to an object. */
class Stored extends Given {
	#map;
	constructor(o, map) {
		super(o);
		this.#map = map;
	}
	static of(o) { return o.#map; }
}
const mapOf = Stored.of;

class Storage {
	get length() { return mapOf(this).size; }
	key(i) { return [...mapOf(this).keys()][i] ?? null; }
	getItem(n) { return mapOf(this).get(String(n)) ?? null; }
	setItem(n, v) { mapOf(this).set(String(n), String(v)); }
	removeItem(n) { mapOf(this).delete(String(n)); }
	clear() { mapOf(this).clear(); }
}

/** Make a storage object that also works with plain properties. */
function makeStorage() {
	const s = new Storage(), map = new Map();
	new Stored(s, map);
	const member = n => typeof n !== "string" || n in Storage.prototype;
	return new Stored(new Proxy(s, {
		get(t, n) {
			if (member(n))
				return Reflect.get(t, n, t);
			return t.getItem(n) ?? undefined;
		},
		set(t, n, v) { t.setItem(n, v); return true; },
		has(t, n) { return member(n) ? n in t :
			t.getItem(n) !== null; },
		deleteProperty(t, n) { t.removeItem(n); return true; },
		ownKeys: t => [...map.keys()],
		getOwnPropertyDescriptor(t, n) {
			const value = typeof n === "string" ? t.getItem(n) :
				null;
			return value === null ? undefined : { value, writable:
				true, enumerable: true, configurable: true };
		}
	}), map);
}

const TIMES = ["navigationStart", "unloadEventStart", "unloadEventEnd",
	"redirectStart", "redirectEnd", "fetchStart", "domainLookupStart",
	"domainLookupEnd", "connectStart", "connectEnd",
	"secureConnectionStart", "requestStart", "responseStart",
	"responseEnd", "domLoading", "domInteractive",
	"domContentLoadedEventStart", "domContentLoadedEventEnd",
	"domComplete", "loadEventStart", "loadEventEnd"];
const pageTimes = {};

/** Note when the page reached a point of its loading. */
function noteTime(...names) {
	for (const n of names)
		pageTimes[n] = now();
}
class PerformanceTiming {
	toJSON() {
		return Object.fromEntries(TIMES.map(n => [n, this[n]]));
	}
}
for (const n of TIMES)
	Object.defineProperty(PerformanceTiming.prototype, n, { get() {
		return /^(unload|redirect)/.test(n) || (pageTimes[n] ===
			undefined && /^(dom[CI]|load)/.test(n)) ? 0 :
			Math.round(timeOrigin + (pageTimes[n] || 0));
	}, enumerable: true, configurable: true });
class PerformanceNavigation {
	get type() { return 0; }
	get redirectCount() { return 0; }
	toJSON() { return { type: 0, redirectCount: 0 }; }
}
constants(PerformanceNavigation, { TYPE_NAVIGATE: 0, TYPE_RELOAD: 1,
	TYPE_BACK_FORWARD: 2, TYPE_RESERVED: 255 });

/** Describe the loading of the page like getEntriesByType does. */
function navigationEntry() {
	const e = { entryType: "navigation", name: window.location.href,
		startTime: 0, initiatorType: "navigation", type: "navigate",
		redirectCount: 0, workerStart: 0, transferSize: 0,
		encodedBodySize: 0, decodedBodySize: 0, nextHopProtocol:
		"http/1.1", serverTiming: [], responseStatus: 200,
		activationStart: 0,
		toJSON() { return { ...this }; } };
	for (const n of TIMES.slice(1))
		e[n] = pageTimes[n] || 0;
	e.duration = e.loadEventEnd;
	return e;
}

class Performance extends EventTarget {
	#entries = [];
	#files = 0;
	get timeOrigin() { return timeOrigin; }
	#timing = null;
	#navigation = new PerformanceNavigation();
	get timing() {
		return this.#timing || (this.#timing = new PerformanceTiming());
	}
	get navigation() { return this.#navigation; }
	toJSON() {
		return { timeOrigin, timing: this.timing.toJSON(),
			navigation: this.navigation.toJSON() };
	}
	#now = now;
	now() { return this.#now(); }
	#add(entryType, name, startTime, duration, detail = null) {
		const e = { entryType, name: String(name), startTime, duration,
			detail, toJSON() { return { ...this }; } };
		this.#entries.push(e);
		return e;
	}
	mark(name, o = {}) {
		return this.#add("mark", name, o.startTime ?? now(), 0,
			o.detail);
	}
	measure(name, from, to) {
		let detail = null;
		if (typeof from === "object" && from !== null) {
			to = from.end;
			detail = from.detail;
			from = from.start;
		}
		const at = (x, missing) => {
			if (x === undefined)
				return missing;
			if (typeof x === "number")
				return x;
			const e = this.#entries.findLast(m =>
				m.entryType === "mark" && m.name === x);
			if (e !== undefined)
				return e.startTime;
			if (typeof this.timing[x] !== "number")
				throw domError(12);
			return Math.max(0, this.timing[x] -
				this.timing.navigationStart);
		};
		const start = at(from, 0);
		return this.#add("measure", name, start, at(to, now()) - start,
			detail);
	}
	clearMarks(name) {
		this.#entries = this.#entries.filter(e => e.entryType !==
			"mark" || (name !== undefined && e.name !== name));
	}
	clearMeasures(name) {
		this.#entries = this.#entries.filter(e => e.entryType !==
			"measure" || (name !== undefined && e.name !== name));
	}
	/** Remember a file that an element of the page loaded. */
	static note(p, e) {
		const url = e.currentSrc || e.src || e.href;
		if (p.#files >= 250 || typeof url !== "string" ||
				!/^(https?|file):/.test(url) ||
				p.getEntriesByName(url, "resource")
				.length > 0)
			return;
		p.#files++;
		Object.assign(p.#add("resource", url, now(), 0), {
			initiatorType: e.localName, fetchStart: now(),
			responseEnd: now(), transferSize: 0,
			encodedBodySize: 0, decodedBodySize: 0 });
	}
	clearResourceTimings() {
		this.#files = 0;
		this.#entries = this.#entries.filter(e => e.entryType !==
			"resource");
	}
	setResourceTimingBufferSize() {}
	getEntries() { return [navigationEntry(), ...this.#entries]; }
	getEntriesByType(t) {
		return t === "navigation" ? [navigationEntry()] : this.#entries.filter(e => e.entryType === t);
	}
	getEntriesByName(n, t) {
		return this.#entries.filter(e => e.name === n &&
			(t === undefined || e.entryType === t));
	}
}
const timeOrigin = Date.now();
class PerformanceObserver {
	observe() {}
	disconnect() {}
	takeRecords() { return []; }
	static supportedEntryTypes = [];
}

/** Turn a value into text for the log. */
function inspect(v) {
	if (typeof v === "string")
		return v;
	if (v instanceof Error)
		return v + "\n" + v.stack;
	try {
		return typeof v === "object" && v !== null && !$.isNode(v) ?
			JSON.stringify(v) : String(v);
	} catch {
		return Object.prototype.toString.call(v);
	}
}
const console = {};
const counts = Object.create(null);
for (const name of ["log", "info", "warn", "error", "debug", "trace", "dir",
		"table", "group", "groupCollapsed"])
	console[name] = (...args) => {
		$.page("log", name + ": " + args.map(inspect).join(" "));
	};
Object.assign(console, {
	groupEnd() {}, clear() {}, timeStamp() {}, profile() {},
	profileEnd() {}, dirxml: console.dir,
	assert(ok, ...args) {
		if (!ok)
			console.error("Assertion failed", ...args);
	},
	count(name = "default") {
		counts[name] = (counts[name] || 0) + 1;
		console.log(name + ": " + counts[name]);
	},
	countReset(name = "default") { counts[name] = 0; },
	time(name = "default") { counts["time " + name] = now(); },
	timeLog(name = "default") {
		console.log(name + ": " + (now() - counts["time " + name]) +
			" ms");
	},
	timeEnd(name = "default") { console.timeLog(name); }
});

/** Get the message ports of a transfer list or of options with one. */
function portsOf(options) {
	const list = Array.isArray(options) ? options : options !== null &&
		typeof options === "object" && options.transfer || [];
	return [...list].filter(p => p instanceof MessagePort);
}

/**
 * Copy a message for another window or worker. Ports, blobs and pictures go
 * over as they are, because nothing changes them.
 */
function cloneMessage(value, clone) {
	const shared = [MessagePort, Blob, ImageData, ImageBitmap, CryptoKey];
	const found = new Set(), seen = new Set();
	const plain = v => {
		const p = Object.getPrototypeOf(v);
		return p === null || p === Object.prototype;
	};
	const look = v => {
		if (typeof v !== "object" || v === null || seen.has(v))
			return;
		seen.add(v);
		if (shared.some(C => v instanceof C))
			found.add(v);
		else if (Array.isArray(v) || plain(v))
			Object.values(v).forEach(look);
	};
	look(value);
	if (found.size === 0)
		return clone(value);
	const made = new Map();
	const copy = v => {
		if (typeof v !== "object" || v === null || found.has(v))
			return typeof v === "function" ? clone(v) : v;
		if (made.has(v))
			return made.get(v);
		if (!Array.isArray(v) && !plain(v))
			return clone(v);
		const to = clone(Array.isArray(v) ? [] : {});
		made.set(v, to);
		for (const [k, x] of Object.entries(v))
			to[k] = copy(x);
		return to;
	};
	return copy(value);
}

/** What tells the ports of this page from those of others */
const HERE = {};

/**
 * Make one end of a pair of ports. An end can move to another window, so that
 * the two ends belong to different sites. Nothing of it may get to a script of
 * the page: a change that a page made to the built-in objects must not see it.
 * That is why the lists below are linked by hand.
 */
function newEnd() {
	return { other: null, take: null, home: HERE, first: null, last: null };
}

/** Send a message to an end, which keeps it until its port is started. */
function handTo(end, data, ports) {
	const near = end.home === HERE;
	const m = { data, ports: near ? ports : releasePorts(ports), near,
		next: null };
	if (end.take !== null) {
		try {
			end.take(m);
		} catch {}
	} else if (end.last === null) {
		end.first = end.last = m;
	} else {
		end.last = end.last.next = m;
	}
}

class MessagePort extends EventTarget {
	#end = newEnd();
	static join(a, b) {
		a.#end.other = b.#end;
		b.#end.other = a.#end;
	}

	/** Take the ends out of ports that go to another window. */
	static #leave(ports) {
		let list = null;
		for (let i = ports.length - 1; i >= 0; i--) {
			const end = ports[i].#end;
			ports[i].#end = newEnd();
			end.take = end.home = null;
			for (let m = end.first; m !== null; m = m.next)
				if (m.near) {
					m.ports = MessagePort.#leave(m.ports);
					m.near = false;
				}
			list = { end, next: list };
		}
		return list;
	}

	static release(ports) { return MessagePort.#leave(ports); }

	/** Make ports of this page for ends that came from another window. */
	static adopt(list) {
		const ports = [];
		for (; list !== null; list = list.next) {
			const p = new MessagePort();
			p.#end = list.end;
			p.#end.home = HERE;
			ports.push(p);
		}
		return ports;
	}
	postMessage(data, options) {
		const ports = portsOf(options);
		data = cloneMessage(data, $.structuredClone);
		if (this.#end.other !== null)
			handTo(this.#end.other, data, ports);
	}
	#give(m) {
		const message = m.near ? { data: m.data, ports: m.ports } :
			{ data: $.structuredClone(m.data), ports:
			adoptPorts(m.ports) };
		addTimer(() => fire(this, "message", message, MessageEvent),
			0, [], false);
	}
	start() {
		const end = this.#end;
		if (end.take !== null)
			return;
		end.take = m => this.#give(m);
		for (let m = end.first; m !== null; m = m.next)
			this.#give(m);
		end.first = end.last = null;
	}
	close() { this.#end.other = null; }
	get onmessage() { return getHandler(this, "message"); }
	set onmessage(f) {
		setHandler(this, "message", f);
		this.start();
	}
}
const joinPorts = MessagePort.join, releasePorts = MessagePort.release,
	adoptPorts = MessagePort.adopt;
delete MessagePort.join;
delete MessagePort.release;
delete MessagePort.adopt;

/* Windows of other sites */

const outsiders = Object.create(null);
const OUTSIDE = { __proto__: null, window: 1, self: 1, frames: 1, parent: 1,
	top: 1, opener: 1, closed: 1, length: 1, location: 1, postMessage: 1,
	focus: 1, blur: 1, close: 1 };

/** Get a window from what the browser gave: itself, a number or null. */
function windowFor(w) {
	return typeof w !== "number" ? w : outsiders[w] ??= outsideWindow(w);
}

/** Refuse what only pages of the same site may do. */
function refuse() {
	throw domError(18);
}

/** Get what any object must answer without an error. */
function plainAnswer(name) {
	return typeof name === "symbol" || name === "then" ? undefined :
		refuse();
}

/** Make an object that stands for something of another site. */
function outsideObject(get, set, known) {
	return new Proxy(Object.create(null), {
		get: (target, name) => get(name),
		set: (target, name, v) => set(name, v),
		has: (target, name) => known(name) || plainAnswer(name) ===
			null,
		ownKeys: () => [],
		getOwnPropertyDescriptor: (target, name) => known(name) ? {
			value: get(name), writable: true, enumerable: false,
			configurable: true } : plainAnswer(name),
		defineProperty: refuse,
		deleteProperty: refuse,
		getPrototypeOf: () => null,
		setPrototypeOf: (target, to) => to === null,
		isExtensible: () => true,
		preventExtensions: refuse
	});
}

/** Make the location of a window of another site, it can only be changed. */
function outsideLocation(id) {
	const go = (v, post) => {
		const to = $.page("join", String(v), document.baseURI);
		if (to === null)
			throw domError(12);
		$.windowGo(id, to, post);
	};
	return outsideObject(name => name === "replace" || name === STATE ? go :
		plainAnswer(name), (name, v) => {
			if (name !== "href")
				refuse();
			go(v);
			return true;
		}, name => name === "replace");
}

/** Send a message to a window of another site. */
function postOutside(id, data, options, transfer) {
	let to = typeof options === "object" && options !== null ?
		options.targetOrigin : options;
	const ports = portsOf(transfer || options);
	to = to === undefined ? "/" : String(to);
	if (to !== "*" && to !== "/")
		try {
			to = new URL(to).origin;
		} catch {
			throw domError(12);
		}
	data = cloneMessage(data, $.structuredClone);
	$.windowPost(id, data, to, releasePorts(ports));
}

/** Make an object that stands for a window of another site. */
function outsideWindow(id) {
	const place = outsideLocation(id), nothing = () => {};
	const post = (data, options, transfer) => postOutside(id, data,
		options, transfer);
	const known = name => name in OUTSIDE || typeof name === "string" &&
		/^\d+$/.test(name) && +name < $.windowAsk(id, "length");
	const w = outsideObject(name => {
		switch (name) {
		case "window": case "self": case "frames":
			return w;
		case "parent": case "top":
			return windowFor($.windowAsk(id, name)) || w;
		case "opener":
			return null;
		case "closed": case "length":
			return $.windowAsk(id, name);
		case "location":
			return place;
		case "postMessage":
			return post;
		case "focus": case "blur": case "close":
			return nothing;
		}
		return known(name) ? windowFor($.windowAsk(id, "frame",
			+name)) : plainAnswer(name);
	}, (name, v) => {
		if (name !== "location")
			refuse();
		place.href = v;
		return true;
	}, known);
	return w;
}

/** Take a message from a window of another site. */
handlers.posted = (data, origin, source, ends) => {
	const message = { data: $.structuredClone(data), origin, ports:
		adoptPorts(ends), source: windowFor(source) };
	addTimer(() => fire(window, "message", message, MessageEvent), 0, [],
		false);
};

class MessageChannel {
	port1 = new MessagePort();
	port2 = new MessagePort();
	constructor() { joinPorts(this.port1, this.port2); }
}
class BroadcastChannel extends EventTarget {
	constructor(name) { super(); this.name = String(name); }
	postMessage() {}
	close() {}
}
defineHandlers(BroadcastChannel.prototype, ["message"]);

/* Modules */

const modules = new Map();

let importMaps = null;

/** Turn a name in an import map or an import into an address, or null. */
function plainURL(name, from) {
	try {
		return /^\.{0,2}\//.test(name) ? new URL(name, from).href :
			new URL(name).href;
	} catch {
		return null;
	}
}

/** Read one part of an import map, the longest names first. */
function readImports(list, base) {
	return Object.entries(list ?? {}).map(([k, v]) => [plainURL(k, base) ??
		k, typeof v === "string" ? plainURL(v, base) : null]).sort(
		(a, b) => b[0].length - a[0].length);
}

/** Get the import maps of the page. They are read again in the next task. */
function readImportMaps() {
	if (importMaps !== null)
		return importMaps;
	const base = baseURL();
	importMaps = { imports: [], scopes: [] };
	for (const s of document === null ? [] : $.queryAll(document,
			"script[type=importmap]")) {
		try {
			const map = JSON.parse(s.textContent);
			importMaps.imports.push(...readImports(map.imports,
				base));
			for (const [k, v] of Object.entries(map.scopes ?? {}))
				importMaps.scopes.push([plainURL(k, base),
					readImports(v, base)]);
		} catch (error) {
			reportError(error);
		}
	}
	importMaps.scopes.sort((a, b) => b[0].length - a[0].length);
	addTimer(() => { importMaps = null; }, 0, [], false);
	return importMaps;
}

/** Look for a name in one part of an import map. */
function findImport(list, name) {
	for (const [k, v] of list) {
		if (k !== name && !(k.endsWith("/") && name.startsWith(k)))
			continue;
		if (v === null)
			throw new TypeError("Blocked module: " + name);
		return k === name ? v : new URL(name.slice(k.length), v).href;
	}
	return null;
}

/** Get the address that an import means. */
function moduleURL(name, from) {
	const map = readImportMaps(), base = from || baseURL();
	const url = plainURL(name, base);
	for (const [scope, list] of map.scopes) {
		if (scope !== base && !(scope.endsWith("/") &&
				base.startsWith(scope)))
			continue;
		const found = findImport(list, url ?? name);
		if (found !== null)
			return found;
	}
	const found = findImport(map.imports, url ?? name) ?? url;
	if (found === null)
		throw new TypeError("Unknown module: " + name);
	return found;
}

/** Load a module and all that it imports. */
function loadModule(url, text) {
	let m = modules.get(url);
	if (m === undefined) {
		m = { module: null };
		modules.set(url, m);
		const source = text !== undefined ? Promise.resolve(text) :
			fetch(url).then(r => {
			if (!r.ok)
				throw new TypeError("Cannot load " + url);
			return r.text();
		});
		m.source = source.then(t => {
			m.module = $.moduleCompile(t, url);
			m.imports = $.moduleImports(m.module)
				.map(n => moduleURL(n, url));
		});
	}
	return m;
}

/** Wait until a module and its imports are there. */
async function moduleTree(url, text) {
	const seen = new Set();
	const visit = async (u, t) => {
		if (seen.has(u))
			return;
		seen.add(u);
		const m = loadModule(u, t);
		await m.source;
		await Promise.all(m.imports.map(i => visit(i)));
	};
	await visit(url, text);
	return modules.get(url).module;
}
handlers.module = (name, from) => {
	const m = modules.get(moduleURL(name, from));
	return m ? m.module : null;
};
handlers.dynamic = (name, from, promise) => {
	(async () => {
		const module = await moduleTree(moduleURL(name, from));
		await $.moduleRun(module);
		return $.moduleExports(module);
	})().then(v => $.settle(promise, v, false),
		e => $.settle(promise, e, true));
};

let inlineModules = 0;
let modulesOpen = 0;

/** Run one module script when it and its imports are there. */
async function runModule(s) {
	const data = $.data(s);
	if (data.ran || (s.src === "" && s.textContent === ""))
		return;
	data.ran = true;
	if (modulesOpen++ === 0)
		$.page("modules", "1");
	try {
		const url = s.src || document.baseURI + "#module" +
			++inlineModules;
		$.moduleRun(await moduleTree(url, s.src ? undefined :
			s.textContent)).catch(reportError);
		fire(s, "load");
	} catch (error) {
		reportError(error);
		fire(s, "error");
	}
	if (--modulesOpen === 0)
		$.page("modules", "");
}

/** Run the module scripts of the page in their order. */
async function runModules() {
	for (const s of $.queryAll(document, "script[type=module]"))
		await runModule(s);
}

/* Window */

expose({ ...WINDOW, Location, History, Navigator, Screen, Storage, Performance,
	PerformanceTiming, PerformanceNavigation,
	PerformanceObserver, MediaQueryList, MessagePort, MessageChannel,
	BroadcastChannel, console });
tag(Location, History, Navigator, Screen, Storage, Performance,
	PerformanceTiming, PerformanceNavigation,
	PerformanceObserver, MediaQueryList, MessagePort, MessageChannel,
	BroadcastChannel);

class Window extends EventTarget {
	constructor() { super(); illegal(); }
}
tag(Window);
const location = Object.create(Location.prototype);
Object.defineProperties(window, {
	window: { value: window, enumerable: true, configurable: $.inWorker },
	document: { get: () => document, enumerable: true, configurable:
		$.inWorker },
	location: { get: () => location, set: v => { location.href = v; },
		enumerable: true, configurable: $.inWorker },
	top: { get: () => windowFor($.windowParent("top")) || window,
		enumerable: true, configurable: $.inWorker }
});

/** Add a window property that a page can replace. */
function replaceable(name, get) {
	Object.defineProperty(window, name, {
		get, set(v) {
			Object.defineProperty(window, name, { value: v,
				writable: true, enumerable: true,
				configurable: true });
		}, enumerable: true, configurable: true
	});
}
const navigator = new Navigator();
const history = new History();
const screen = new Screen();
const performance = new Performance();
const noteFile = Performance.note;
delete Performance.note;
const localStorage = makeStorage();
const sessionStorage = makeStorage();
for (const [name, get] of Object.entries({
	self: () => window, frames: () => window,
	parent: () => windowFor($.windowParent()) || window,
	opener: () => null,
	frameElement: () => $.windowParent(true),
	length: () => document.querySelectorAll("iframe,frame").length,
	navigator: () => navigator, clientInformation: () => navigator,
	history: () => history, screen: () => screen,
	performance: () => performance, localStorage: () => localStorage,
	sessionStorage: () => sessionStorage,
	innerWidth: () => {
		const s = $.windowSize(true);
		return seenWidth(s[0] + s[6]);
	},
	innerHeight: () => $.windowSize(true)[1],
	outerWidth: () => seenWidth($.windowSize()[0]),
	outerHeight: () => $.windowSize()[1],
	scrollX: () => $.windowSize(true)[2],
	scrollY: () => $.windowSize(true)[3],
	pageXOffset: () => $.windowSize(true)[2],
	pageYOffset: () => $.windowSize(true)[3],
	screenX: () => 0, screenY: () => 0, screenLeft: () => 0,
	screenTop: () => 0, devicePixelRatio: () => 1,
	origin: () => window.location.origin,
	isSecureContext: () => /^(https:|blob:https:|file:)/.test(
		window.location.href) || /^(localhost|127\.0\.0\.1)$/.test(
		window.location.hostname),
	crossOriginIsolated: () => false, closed: () => closed,
	visualViewport: () => {
		const s = $.windowSize(true);
		return { width: s[0], height: s[1], offsetLeft: 0,
			offsetTop: 0, pageLeft: s[2], pageTop: s[3], scale: 1,
			addEventListener() {}, removeEventListener() {} };
	}
}))
	replaceable(name, get);
hide(window, "name", "");
hide(window, "status", "");
defineHandlers(window, [...HANDLERS, ...WINDOW_EVENTS, "rejectionhandled",
	"unhandledrejection"]);

/* Elements with an id or a name, and frames, are visible as globals. */

/** Make a prototype that also finds things by a function. */
function namedPrototype(parent, find) {
	return new Proxy(Object.create(parent), {
		has(target, name) {
			return name in target || find(name) !== undefined;
		},
		get(target, name, self) {
			return name in target ?
				Reflect.get(target, name, self) : find(name);
		}
	});
}

/** Find a form, image or frame by name for a document. */
function findInDocument(name) {
	if (typeof name !== "string" || document === null ||
			!/^[\w-]+$/.test(name))
		return undefined;
	if (!$.nameUsed(name)) {
		const e = $.byId(document, name);
		if (e === null)
			return undefined;
	}
	const list = $.queryAll(document, ["form", "img", "iframe", "embed",
		"object"].map(t => t + '[name="' + name + '"]').join() +
		',object[id="' + name + '"]');
	return list.length === 0 ? undefined : list.length === 1 ?
		list[0].contentWindow || list[0] : list;
}

/** Find what a page means by an unknown global name. */
function findNamed(name) {
	if (typeof name !== "string" || document === null || name === "")
		return undefined;
	const i = toIndex(name);
	if (i >= 0) {
		const frame = $.queryAll(document, "iframe,frame")[i];
		return frame ? frame.contentWindow : undefined;
	}
	if (!/^[\w-]+$/.test(name))
		return undefined;
	const e = $.byId(document, name) || $.nameUsed(name) &&
		$.queryAll(document,
		'a[name="' + name + '"],form[name="' + name +
		'"],img[name="' + name + '"],iframe[name="' + name +
		'"],embed[name="' + name + '"],object[name="' + name +
		'"]')[0];
	return !e ? undefined : /^i?frame$/.test(e.localName) &&
		e.getAttribute("name") === name ? e.contentWindow : e;
}
Object.setPrototypeOf(Window.prototype, namedPrototype(EventTarget.prototype,
	findNamed));
Object.setPrototypeOf(Document.prototype, namedPrototype(Node.prototype,
	findInDocument));
Object.setPrototypeOf(window, Window.prototype);
expose({ Window });

/* Events of the browser */

const CLASSES = { click: MouseEvent, dblclick: MouseEvent,
	mousedown: MouseEvent, mouseup: MouseEvent, mousemove: MouseEvent,
	mouseover: MouseEvent, mouseout: MouseEvent, contextmenu: MouseEvent,
	wheel: WheelEvent, keydown: KeyboardEvent, keyup: KeyboardEvent,
	keypress: KeyboardEvent, focus: FocusEvent, blur: FocusEvent,
	input: InputEvent, submit: SubmitEvent };
const KEYS = { Enter: 13, Tab: 9, Escape: 27, Backspace: 8, Delete: 46,
	ArrowLeft: 37, ArrowUp: 38, ArrowRight: 39, ArrowDown: 40, Home: 36,
	End: 35, PageUp: 33, PageDown: 34, " ": 32 };

/** Look at the elements that the parser made since the last script. */
handlers.parsed = () => {
	if (readyState !== "loading")
		return;
	declaredShadows(document);
	if (customWatch)
		for (const e of $.queryAll(document, ":not(:defined), [is]"))
			upgrade(e);
};

/** Go to the version for phones that a page names with a link element, if the
 * user wants it. A page that sends the user back is not opened again. */
function openMobileVersion() {
	if ($.windowParent() !== null || !$.page("mobile"))
		return;
	const link = document.querySelector(
		"link[rel~=alternate][media*='max-width'][href]");
	if (link !== null && /^https?:/.test(link.href) &&
			new URL(link.href).host !== location.host &&
			$.page("mobile", link.href))
		location.replace(link.href);
}

/** Handle an event of the browser. The result is true to cancel it. */
handlers.event = (type, target, bubbles, cancelable, key, x, y, button,
		held) => {
	const Class = CLASSES[type] || Event;
	const size = $.windowSize();
	const init = { bubbles, cancelable, view: window };
	if (type === "DOMContentLoaded") {
		declaredShadows(document);
		settleTemplates(document);
		openMobileVersion();
		startMedia();
		readyState = "interactive";
		noteTime("domInteractive", "domContentLoadedEventStart",
			"domContentLoadedEventEnd");
		fire(document, "readystatechange");
		if (customWatch)
			upgradeTree(document);
		if ($.queryAll(document, "script[type=module]").length === 0) {
			fire(document, type, { bubbles: true });
			return false;
		}
		if (modulesOpen++ === 0)
			$.page("modules", "1");
		runModules().then(() => {
			fire(document, type, { bubbles: true });
			if (--modulesOpen === 0)
				$.page("modules", "");
		});
		return false;
	}
	if (type === "load" && target === null) {
		readyState = "complete";
		noteTime("domComplete", "loadEventStart", "loadEventEnd");
		fire(document, "readystatechange");
		fire(window, "load");
		fire(window, "pageshow", {}, PageTransitionEvent);
		return false;
	}
	if (type === "resize") {
		const stopped = fire(window, type);
		mediaChanged();
		return !stopped;
	}
	if (type === "module") {
		runModule(target);
		return false;
	}
	if (type === "scroll" && boxObservers.size > 0)
		planFrame();
	if (type === "scroll" || type === "scrollend")
		return !fire(target ?? document, type,
			{ bubbles: target === null });
	if (Class === MouseEvent || type === "hover")
		return userMouse(type, target, mouseInit(x - size[2],
			y - size[3], button, held));
	if (type === "key")
		return userKey(key, held);
	if (type === "keyup")
		return !fire(keyTarget(), type, keyInit(key, held, false),
			KeyboardEvent);
	if (target === null)
		return false;
	if (type === "input") {
		fire(target, type, { bubbles: true, composed: true,
			inputType: "insertText" }, InputEvent);
		return false;
	}
	if (type === "changed") {
		fire(target, "input", { bubbles: true });
		fire(target, "change", { bubbles: true });
		return false;
	}
	if (type === "load" || type === "error")
		$.data(target).loaded = type === "load";
	if (type === "load")
		noteFile(performance, target);
	return !fire(target, type, init, Class);
};

/** Make the properties of a mouse event. */
function mouseInit(x, y, button, held) {
	return { bubbles: true, cancelable: true, composed: true, view: window,
		clientX: x, clientY: y, screenX: x, screenY: y, button,
		buttons: held & 8 ? 1 : 0, detail: 1, ctrlKey: !!(held & 1),
		shiftKey: !!(held & 2), altKey: !!(held & 4) };
}

const POINTER = { mousedown: "pointerdown", mouseup: "pointerup",
	mousemove: "pointermove", mouseover: "pointerover",
	mouseout: "pointerout", mouseenter: "pointerenter",
	mouseleave: "pointerleave" };

/** Send a mouse event after the pointer event that goes with it. */
function sendMouse(target, type, init) {
	const pointer = POINTER[type];
	if (pointer)
		fire(target, pointer, { ...init, pointerId: 1, isPrimary: true,
			pointerType: "mouse", detail: 0 }, PointerEvent);
	return !target.isConnected || fire(target, type, init, MouseEvent);
}

let hovered = null;

/** Note the element below the mouse and tell the page. */
function moveHover(e, init) {
	const old = hovered !== null && hovered.isConnected ? hovered : null;
	const quiet = { ...init, bubbles: false, cancelable: false };
	hovered = e;
	if (old === e)
		return;
	if (old !== null) {
		sendMouse(old, "mouseout", { ...init, relatedTarget: e });
		for (let n = old; n !== null && !(e !== null && n.contains(e));
				n = n.parentElement)
			sendMouse(n, "mouseleave", { ...quiet,
				relatedTarget: e });
	}
	if (e !== null) {
		const entered = [];
		sendMouse(e, "mouseover", { ...init, relatedTarget: old });
		for (let n = e; n !== null && !(old !== null &&
				n.contains(old)); n = n.parentElement)
			entered.unshift(n);
		for (const n of entered)
			sendMouse(n, "mouseenter", { ...quiet,
				relatedTarget: old });
	}
}

/** Handle a mouse action. The result is true to cancel it. */
function userMouse(type, target, init) {
	if (type === "hover") {
		moveHover(target, init);
		return false;
	}
	if (type === "mousedown" && popovers.length > 0) {
		checkTop();
		const button = target?.closest?.("[popovertarget]");
		closePopovers(button && popovers.find(e => e.id ===
			button.getAttribute("popovertarget")) || target);
	}
	if (target === null)
		return false;
	if (type === "click")
		return !clickElement(target, new PointerEvent(type,
			{ ...init, pointerId: 1, pointerType: "mouse" }));
	if (type === "dblclick")
		init.detail = 2;
	const ok = sendMouse(target, type, init);
	if (type === "mousedown" && ok) {
		const near = target.closest("a[href],button,input,select," +
			"textarea,[tabindex],[contenteditable]");
		const host = editHost(target);
		moveFocus(host !== null && (near === null ||
			host.contains(near)) && (near === null ||
			!FOCUSABLE.has(near.localName)) ? host :
			target.closest("a[href],button,input,select," +
			"textarea,[tabindex]"), true);
		pressInText(host, init);
	} else if (type === "mousemove" && ok && init.buttons === 1) {
		dragInText(init);
	}
	return !ok;
}

/** Make the properties of a keyboard event. */
function keyInit(key, held, press) {
	const char = key === "Enter" ? 13 : key.charCodeAt(0);
	const code = KEYS[key] || (key.length === 1 ?
		key.toUpperCase().charCodeAt(0) : 0);
	return { bubbles: true, cancelable: true, composed: true, view: window,
		key, keyCode: press ? char : code, which: press ? char : code,
		charCode: press ? char : 0, code: /^[a-z]$/i.test(key) ?
		"Key" + key.toUpperCase() : /^\d$/.test(key) ? "Digit" + key :
		key === " " ? "Space" : key, ctrlKey: !!(held & 1),
		shiftKey: !!(held & 2) || (key.length === 1 &&
		key !== key.toLowerCase()), altKey: !!(held & 4) };
}

/** Find the element that gets the keys. */
function keyTarget() {
	return document.activeElement || document.documentElement || document;
}

/** Handle a key press. The result is true when nothing is left to do. */
function userKey(key, held) {
	if (!fire(keyTarget(), "keydown", keyInit(key, held, false),
			KeyboardEvent))
		return true;
	if ((key.length === 1 || key === "Enter") && !(held & 1) &&
			!fire(keyTarget(), "keypress", keyInit(key, held,
			true), KeyboardEvent))
		return true;
	if (key === "Escape" && popovers.length + modals.length > 0) {
		checkTop();
		if (closeTop())
			return true;
	}
	const e = keyTarget();
	if (editKey(e, key, held))
		return true;
	if (key === "Tab")
		return stepFocus(!!(held & 2));
	if (key !== "Enter" && key !== " ")
		return false;
	if (isTextField(e)) {
		if (key === " " || e.localName === "textarea")
			return false;
		submitFrom(e);
		return true;
	}
	if (e.localName === "button" || e.localName === "summary" ||
			e.localName === "input" || (key === "Enter" &&
			e.localName === "a")) {
		e.click();
		return true;
	}
	return false;
}

/** Note the script element that runs and give the one before. */
handlers.script = e => {
	const before = currentScript;
	settleParsed(true);
	currentScript = e;
	return before;
};

handlers.close = () => {
	fire(window, "pagehide", {}, PageTransitionEvent);
	fire(window, "unload");
	closed = true;
	timers.clear();
	frames = [];
	boxObservers.clear();
};
