/* Video and sound. The player in C decodes, this keeps the state for pages. */

const SECOND = 1e6;
const ROOM = { video: 24 << 20, audio: 5 << 20 };

const timeRanges = new WeakMap();

class TimeRanges {
	constructor() { illegal(); }
	get length() { return timeRanges.get(this).length; }
	start(i) { return rangeAt(this, i)[0]; }
	end(i) { return rangeAt(this, i)[1]; }
}

/** Get one range or throw. */
function rangeAt(r, i) {
	const list = timeRanges.get(r);
	if (!(i >= 0 && i < list.length))
		throw domError(1);
	return list[i | 0];
}

/** Make a list of ranges for a page. */
function makeRanges(list) {
	const r = Object.create(TimeRanges.prototype);
	timeRanges.set(r, list);
	return r;
}

/** Get what is in two lists of ranges. */
function crossRanges(a, b) {
	const out = [];
	for (const [from, to] of a)
		for (const [start, end] of b)
			if (Math.max(from, start) < Math.min(to, end))
				out.push([Math.max(from, start),
					Math.min(to, end)]);
	return out;
}

class MediaError {
	constructor() { illegal(); }
	get message() { return ""; }
}
constants(MediaError, { MEDIA_ERR_ABORTED: 1, MEDIA_ERR_NETWORK: 2,
	MEDIA_ERR_DECODE: 3, MEDIA_ERR_SRC_NOT_SUPPORTED: 4 });

/**
 * Tell if a kind of media can be played: 2 yes, 1 maybe, 0 no.
 * Pictures larger than the limit are too slow to decode on small machines.
 */
function canPlay(type) {
	const [name, ...rest] = String(type).toLowerCase().split(";")
		.map(s => s.trim());
	const values = {};
	for (const r of rest) {
		const at = r.indexOf("=");
		if (at > 0)
			values[r.slice(0, at).trim()] = r.slice(at + 1)
				.replace(/^\s*"?|"?\s*$/g, "");
	}
	if (!/^(video|audio)\/(mp4|x-m4a|x-m4v|m4a)$/.test(name))
		return 0;
	const lines = $.mediaLines();
	if (+values.height > lines || +values.width > lines * 16 / 9 + 2 ||
			+values.framerate > 31 || +values.channels > 2 ||
			(values.eotf && values.eotf !== "bt709") ||
			values.cryptoblockformat)
		return 0;
	if (values.codecs === undefined)
		return 1;
	return values.codecs.split(",").every(c => /^avc[13]\.(42|4d|58|64)/
		.test(c.trim()) || /^mp4a\.40\.(0?2|0?5|29)$/.test(c.trim())) ?
		2 : 0;
}

const mediaStates = new WeakMap();
const playing = new Set();

/** Get the state of a media element. */
function mediaState(e) {
	let s = mediaStates.get(e);
	if (s === undefined) {
		s = { source: null, object: null, address: "", ready: 0,
			network: 0, paused: true, seeking: false, ended: false,
			rate: 1, usual: 1, volume: 1, muted: undefined,
			error: null, duration: NaN, promises: [], stalled:
			false, load: 0, stop: null, w: 0, h: 0, told: 0,
			timer: 0, played: [], from: 0, shown: 0, dropped: 0 };
		mediaStates.set(e, s);
	}
	return s;
}

/** Send an event to a media element or a source after the current script. */
function announce(target, ...types) {
	window.queueMicrotask(() => window.setTimeout(() => {
		for (const type of types)
			fire(target, type);
	}, 0));
}

/** Whether an element makes no sound. */
function isMuted(e) {
	const s = mediaState(e);
	return s.muted === undefined ? e.hasAttribute("muted") : s.muted;
}

/** Give the player what the page wants. */
function steer(e) {
	const s = mediaState(e);
	$.mediaPlay(e, !s.paused && s.ready > 0 && !s.ended, s.rate || 1,
		isMuted(e) ? 0 : s.volume);
}

/** Get the times that an element can play now. */
function bufferedOf(e) {
	const s = mediaState(e);
	if (s.source === null)
		return s.ready > 0 ? $.mediaRanges(e, 0) : [];
	const lists = sourceState(s.source).buffers.filter(b =>
		bufferState(b).started).map(b => bufferRanges(b));
	if (lists.length === 0)
		return [];
	if (sourceState(s.source).ready === "ended") {
		const last = Math.max(...lists.map(l => l.length === 0 ? 0 :
			l.at(-1)[1]));
		for (const l of lists)
			if (l.length > 0)
				l.at(-1)[1] = last;
	}
	return lists.reduce(crossRanges);
}

/** Get the current time of an element. */
function mediaTime(e) {
	const s = mediaState(e);
	if (s.ready === 0)
		return s.told;
	const now = $.mediaState(e)[0] / SECOND;
	return s.duration >= 0 ? Math.min(now, s.duration) : now;
}

/** Set what an element is ready for and tell the page. */
function setReady(e, ready) {
	const s = mediaState(e), old = s.ready;
	if (ready === old)
		return;
	s.ready = ready;
	if (old < 1 && ready >= 1)
		announce(e, "loadedmetadata");
	if (old < 2 && ready >= 2 && !s.first) {
		s.first = true;
		announce(e, "loadeddata");
	}
	if (old >= 3 && ready < 3 && !s.paused && !s.ended && !s.seeking)
		announce(e, "timeupdate", "waiting");
	if (old < 3 && ready >= 3) {
		announce(e, "canplay");
		if (!s.paused) {
			announce(e, "playing");
			settlePlay(s);
		}
	}
	if (old < 4 && ready === 4)
		announce(e, "canplaythrough");
	if (ready >= 3 && s.paused && !s.touched && e.hasAttribute("autoplay"))
		startPlay(e);
}

/** Answer the promises of play(). */
function settlePlay(s, error) {
	const list = s.promises;
	s.promises = [];
	for (const [resolve, reject] of list)
		if (error === undefined)
			resolve();
		else
			reject(error);
}

/** Start to play. */
function startPlay(e) {
	const s = mediaState(e);
	if (s.ended)
		seekTo(e, 0);
	if (!s.paused)
		return;
	s.paused = false;
	s.touched = true;
	announce(e, "play");
	if (s.ready >= 3) {
		announce(e, "playing");
		settlePlay(s);
	} else {
		announce(e, "waiting");
	}
	steer(e);
	follow(e);
}

/** Set the length of an element. */
function setDuration(e, duration) {
	const s = mediaState(e);
	if (Object.is(s.duration, duration))
		return;
	s.duration = duration;
	announce(e, "durationchange");
	if (mediaTime(e) > duration)
		seekTo(e, duration);
}

/** Go to a time. */
function seekTo(e, time) {
	const s = mediaState(e);
	if (s.ready === 0) {
		s.told = Math.max(0, time);
		return;
	}
	notePlayed(e, s);
	time = Math.max(0, s.duration >= 0 ? Math.min(time, s.duration) : time);
	s.from = time;
	s.seeking = true;
	s.ended = false;
	$.mediaSeek(e, time * SECOND);
	steer(e);
	announce(e, "seeking");
	if (s.ready > 1 && !covers(bufferedOf(e), time))
		s.ready = 1;
	follow(e);
}

/** Whether a time is in a list of ranges. */
function covers(list, time) {
	return list.some(r => time >= r[0] - 0.12 && time < r[1]);
}

/** Remember which part was played. */
function notePlayed(e, s) {
	const now = mediaTime(e);
	const last = s.played.at(-1);
	if (now <= s.from)
		return;
	if (last !== undefined && s.from <= last[1] && s.from >= last[0])
		last[1] = Math.max(last[1], now);
	else
		s.played.push([s.from, now]);
}

/** Look what the player does, tell the page, and look again soon. */
function follow(e) {
	const s = mediaState(e);
	window.clearTimeout(s.timer);
	s.timer = 0;
	if (s.ready === 0 && (s.source === null || !hasStart(s.source)))
		return;
	const [time, ended, waiting, picture, w, h, shown, dropped] =
		$.mediaState(e);
	const now = time / SECOND, ranges = bufferedOf(e);
	const range = ranges.find(r => now >= r[0] - 0.12 && now < r[1]);
	const last = s.source === null || sourceState(s.source).ready ===
		"ended";
	s.shown = shown;
	s.dropped = dropped;
	if (w > 0 && (w !== s.w || h !== s.h)) {
		s.w = w;
		s.h = h;
		announce(e, "resize");
	}
	let ready = 1;
	if (range !== undefined && picture)
		ready = last && range[1] >= s.duration - 0.5 ? 4 :
			range[1] > now + 3 ? 4 : range[1] > now + 0.25 ? 3 : 2;
	else if (last && s.duration >= 0 && now >= s.duration - 0.1)
		ready = 2;
	if (s.ready === 0) {
		setReady(e, 1);
		if (s.told > 0)
			seekTo(e, s.told);
	}
	if (s.seeking && ready >= 2) {
		s.seeking = false;
		announce(e, "timeupdate", "seeked");
	}
	setReady(e, waiting && ready > 2 && s.ready < 3 && !s.paused ? s.ready :
		ready);
	if (ended && !s.ended) {
		notePlayed(e, s);
		s.ended = true;
		if (e.hasAttribute("loop")) {
			seekTo(e, 0);
		} else {
			s.paused = true;
			announce(e, "timeupdate", "pause", "ended");
		}
	}
	steer(e);
	if (!s.paused && !s.ended && s.ready >= 3) {
		s.beat = (s.beat || 0) + 1;
		if (s.beat % 2 === 0)
			fire(e, "timeupdate");
	}
	if (!s.paused || s.seeking || s.ready < 4)
		s.timer = window.setTimeout(() => follow(e), s.paused &&
			!s.seeking ? 300 : 120);
}

/** Note that something is wrong with the media. */
function failMedia(e, code) {
	const s = mediaState(e);
	s.error = Object.create(MediaError.prototype);
	Object.defineProperty(s.error, "code", { value: code });
	s.network = code === 4 ? 3 : 1;
	announce(e, "error");
	settlePlay(s, domError(code === 4 ? 9 : 20));
}

/** Leave the media that an element has. */
function clearMedia(e) {
	const s = mediaState(e);
	if (s.stop !== null)
		s.stop();
	window.clearTimeout(s.timer);
	if (s.source !== null)
		closeSource(s.source);
	for (let i = 0; i < 4; i++)
		$.mediaDrop(e, i);
	settlePlay(s, domError(20));
	if (s.network !== 0)
		announce(e, "abort", "emptied");
	Object.assign(s, { source: null, ready: 0, network: 0, seeking: false,
		ended: false, error: null, duration: NaN, stop: null, w: 0,
		h: 0, told: 0, timer: 0, played: [], from: 0, first: false,
		touched: false, address: "" });
	s.load++;
	$.mediaSeek(e, 0);
}

/** Start to load what an element names. */
function loadMedia(e) {
	const s = mediaState(e);
	const wanted = !s.paused;
	clearMedia(e);
	s.paused = true;
	s.rate = s.usual;
	const list = [];
	if (s.object === null) {
		if (e.hasAttribute("src"))
			list.push(e.getAttribute("src"));
		else
			for (const c of e.children)
				if (c.localName === "source" &&
						c.hasAttribute("src") &&
						(!c.hasAttribute("type") ||
						canPlay(c.getAttribute("type"))
						> 0))
					list.push(c.getAttribute("src"));
		if (list.length === 0) {
			if (e.querySelector("source") !== null)
				s.network = 3;
			return;
		}
	}
	s.network = 2;
	announce(e, "loadstart");
	if (wanted) {
		s.paused = false;
		s.touched = true;
	}
	if (s.object !== null)
		openSource(s.object, e);
	else
		tryMedia(e, list, s.load);
}

/** Load the first address of a list that works. */
function tryMedia(e, list, load) {
	const s = mediaState(e);
	if (list.length === 0) {
		failMedia(e, 4);
		return;
	}
	let url;
	try {
		url = new URL(list[0], e.baseURI).href;
	} catch {
		tryMedia(e, list.slice(1), load);
		return;
	}
	s.address = url;
	const blob = url.startsWith("blob:") ? blobs.get(url) : undefined;
	if (blob instanceof MediaSource) {
		openSource(blob, e);
		return;
	}
	const take = data => {
		if (s.load !== load)
			return;
		s.stop = null;
		const info = data !== null && $.mediaAdd(e, 0, new Uint8Array(
			data), 0) ? $.mediaSource(e, 0) : null;
		if (info === null) {
			$.mediaDrop(e, 0);
			tryMedia(e, list.slice(1), load);
			return;
		}
		$.mediaFinish(e, true);
		s.network = 1;
		s.w = info[0];
		s.h = info[1];
		const told = s.told, end = $.mediaRanges(e, 0).at(-1);
		s.ready = 1;
		setDuration(e, info[4] >= 0 ? info[4] / SECOND :
			end === undefined ? 0 : end[1]);
		announce(e, "progress", "loadedmetadata", "suspend");
		if (told > 0)
			seekTo(e, told);
		steer(e);
		follow(e);
	};
	if (blob !== undefined) {
		take(blobBytes(blob).slice().buffer);
		return;
	}
	const headers = new Headers({ accept: "video/mp4,audio/mp4,*/*;q=0.5" });
	nameSender("GET", url, headers);
	const id = send("GET", url, headers, null, (status, at, h, data) =>
		take(status >= 200 && status < 300 ? data : null));
	s.stop = () => { $.abort(id); };
}

/* Sources that scripts fill */

const sourceStates = new WeakMap();
const sourceState = s => sourceStates.get(s);
const bufferStates = new WeakMap();
const bufferState = b => bufferStates.get(b);
const BUFFER = {};

/** Whether all buffers of a source have the start of a file. */
function hasStart(source) {
	const s = sourceState(source);
	return s.buffers.length > 0 && s.buffers.every(b =>
		bufferState(b).started);
}

/** Get the times of a buffer. */
function bufferRanges(b) {
	const s = bufferState(b);
	return s.source === null ? [] :
		$.mediaRanges(sourceState(s.source).element, s.index);
}

/** Connect a source with an element. */
function openSource(source, e) {
	const s = sourceState(source);
	if (s.element !== null) {
		failMedia(e, 4);
		return;
	}
	s.element = e;
	mediaState(e).source = source;
	s.ready = "open";
	announce(source, "sourceopen");
}

/** Separate a source from its element. */
function closeSource(source) {
	const s = sourceState(source);
	for (const b of s.buffers) {
		const state = bufferState(b);
		window.clearTimeout(state.timer);
		state.source = null;
		state.updating = false;
	}
	s.buffers.length = 0;
	s.element = null;
	s.ready = "closed";
	s.duration = NaN;
	announce(source, "sourceclose");
}

/** Open a source again when its end was told but more comes. */
function reopen(source) {
	const s = sourceState(source);
	if (s.ready !== "ended")
		return;
	s.ready = "open";
	$.mediaFinish(s.element, false);
	announce(source, "sourceopen");
}

/** Get the state of a buffer that can be changed now. */
function idleBuffer(b) {
	const s = bufferState(b);
	if (s.source === null || s.updating)
		throw domError(11);
	return s;
}

/** Do some work for a buffer after the current script. */
function changeBuffer(b, work) {
	const s = bufferState(b);
	s.updating = true;
	announce(b, "updatestart");
	s.timer = window.setTimeout(() => {
		if (s.source === null)
			return;
		const { element } = sourceState(s.source);
		const ok = work(element);
		s.updating = false;
		if (ok) {
			fire(b, "update");
			fire(b, "updateend");
			if (s.source !== null)
				follow(element);
			return;
		}
		fire(b, "error");
		fire(b, "updateend");
		if (s.source !== null)
			failMedia(element, 3);
	}, 0);
}

/** Make room in a buffer. False if it stays full. */
function makeRoom(e, s, more) {
	const limit = ROOM[s.kind];
	const used = () => ($.mediaSource(e, s.index) || [0, 0, 0, 0, 0, 0])[5];
	if (used() + more <= limit)
		return true;
	const now = mediaTime(e);
	const first = ($.mediaRanges(e, s.index)[0] || [now])[0];
	for (const keep of [20, 10, 4]) {
		if (first < now - keep)
			$.mediaRemove(e, s.index, 0, (now - keep) * SECOND);
		if (used() + more <= limit)
			return true;
	}
	return used() === 0;
}

class SourceBuffer extends EventTarget {
	constructor(key) {
		if (key !== BUFFER)
			illegal();
		super();
	}
	get updating() { return bufferState(this).updating; }
	get buffered() {
		if (bufferState(this).source === null)
			throw domError(11);
		return makeRanges(bufferRanges(this));
	}
	get mode() { return "segments"; }
	set mode(v) {}
	get timestampOffset() { return bufferState(this).shift; }
	set timestampOffset(v) {
		idleBuffer(this).shift = +v;
		reopen(bufferState(this).source);
	}
	get appendWindowStart() { return bufferState(this).start; }
	set appendWindowStart(v) { idleBuffer(this).start = +v; }
	get appendWindowEnd() { return bufferState(this).end; }
	set appendWindowEnd(v) { idleBuffer(this).end = +v; }
	appendBuffer(data) {
		if (!(data instanceof ArrayBuffer) && !ArrayBuffer.isView(data))
			throw new TypeError("Wrong kind of data");
		const s = idleBuffer(this);
		const { element } = sourceState(s.source);
		if (mediaState(element).error !== null)
			throw domError(11);
		reopen(s.source);
		const bytes = bytesOf(data).slice();
		if (!makeRoom(element, s, bytes.length))
			throw domError(22);
		changeBuffer(this, e => {
			if (!$.mediaAdd(e, s.index, bytes, s.shift * SECOND))
				return false;
			const info = $.mediaSource(e, s.index);
			if (info !== null && !s.started) {
				s.started = true;
				const state = sourceState(s.source);
				if (isNaN(state.duration))
					setSourceDuration(s.source, info[4] >= 0 ?
						info[4] / SECOND : Infinity);
			}
			announce(e, "progress");
			return true;
		});
	}
	abort() {
		const s = bufferState(this);
		if (s.source === null || sourceState(s.source).ready !== "open")
			throw domError(11);
		if (s.updating) {
			window.clearTimeout(s.timer);
			s.updating = false;
			announce(this, "abort", "updateend");
		}
		$.mediaRestart(sourceState(s.source).element, s.index);
		s.start = 0;
		s.end = Infinity;
	}
	remove(from, to) {
		const s = idleBuffer(this);
		if (!(from >= 0 && to > from))
			throw new TypeError("Wrong range");
		reopen(s.source);
		changeBuffer(this, e => {
			$.mediaRemove(e, s.index, from * SECOND, Math.min(to *
				SECOND, Number.MAX_SAFE_INTEGER));
			return true;
		});
	}
	changeType(type) {
		if (canPlay(type) === 0)
			throw domError(9);
		$.mediaRestart(sourceState(idleBuffer(this).source).element,
			bufferState(this).index);
	}
}
defineHandlers(SourceBuffer.prototype, ["updatestart", "update", "updateend",
	"error", "abort"]);

class SourceBufferList extends EventTarget {
	constructor(key) {
		if (key !== BUFFER)
			illegal();
		super();
	}
}
defineHandlers(SourceBufferList.prototype, ["addsourcebuffer",
	"removesourcebuffer"]);

/** Put the buffers of a source in its lists. */
function fillLists(source) {
	const s = sourceState(source);
	for (const list of [s.all, s.active]) {
		const old = list.length || 0;
		for (let i = 0; i < Math.max(old, s.buffers.length); i++)
			if (i < s.buffers.length)
				Object.defineProperty(list, i, { value:
					s.buffers[i], configurable: true,
					enumerable: true });
			else
				delete list[i];
		Object.defineProperty(list, "length", { value: s.buffers.length,
			configurable: true });
	}
}
SourceBufferList.prototype[Symbol.iterator] = Array.prototype[Symbol.iterator];

/** Set the length of a source. */
function setSourceDuration(source, duration) {
	const s = sourceState(source);
	s.duration = duration;
	setDuration(s.element, duration);
}

class MediaSource extends EventTarget {
	constructor() {
		super();
		const s = { ready: "closed", element: null, buffers: [],
			duration: NaN, all: new SourceBufferList(BUFFER),
			active: new SourceBufferList(BUFFER) };
		sourceStates.set(this, s);
		fillLists(this);
	}
	static isTypeSupported(type) { return canPlay(type) === 2; }
	static get canConstructInDedicatedWorker() { return false; }
	get readyState() { return sourceState(this).ready; }
	get sourceBuffers() { return sourceState(this).all; }
	get activeSourceBuffers() { return sourceState(this).active; }
	get duration() { return sourceState(this).duration; }
	set duration(v) {
		const s = sourceState(this);
		v = +v;
		if (!(v >= 0))
			throw new TypeError("Wrong duration");
		if (s.ready !== "open" || s.buffers.some(b => b.updating))
			throw domError(11);
		if (v !== s.duration)
			setSourceDuration(this, v);
	}
	addSourceBuffer(type) {
		type = String(type);
		if (type === "")
			throw new TypeError("No type");
		if (canPlay(type) === 0)
			throw domError(9);
		const s = sourceState(this);
		if (s.ready !== "open")
			throw domError(11);
		const used = s.buffers.map(b => bufferState(b).index);
		const index = [0, 1, 2, 3].find(i => !used.includes(i));
		if (index === undefined)
			throw domError(22);
		const b = new SourceBuffer(BUFFER);
		bufferStates.set(b, { source: this, index, updating: false,
			started: false, shift: 0, start: 0, end: Infinity,
			timer: 0, kind: /^video/i.test(type) ? "video" :
			"audio" });
		s.buffers.push(b);
		fillLists(this);
		announce(s.all, "addsourcebuffer");
		return b;
	}
	removeSourceBuffer(b) {
		const s = sourceState(this), i = s.buffers.indexOf(b);
		if (i < 0)
			throw domError(8);
		const state = bufferState(b);
		window.clearTimeout(state.timer);
		state.updating = false;
		$.mediaDrop(s.element, state.index);
		state.source = null;
		s.buffers.splice(i, 1);
		fillLists(this);
		announce(s.all, "removesourcebuffer");
	}
	endOfStream(error) {
		const s = sourceState(this);
		if (s.ready !== "open" || s.buffers.some(b => b.updating))
			throw domError(11);
		s.ready = "ended";
		announce(this, "sourceended");
		if (error !== undefined) {
			failMedia(s.element, error === "network" ? 2 : 3);
			return;
		}
		$.mediaFinish(s.element, true);
		const end = Math.max(0, ...s.buffers.map(b =>
			(bufferRanges(b).at(-1) || [0, 0])[1]));
		setSourceDuration(this, end);
		follow(s.element);
	}
	setLiveSeekableRange() {}
	clearLiveSeekableRange() {}
}
defineHandlers(MediaSource.prototype, ["sourceopen", "sourceended",
	"sourceclose"]);

const mediaEvents = Object.getOwnPropertyDescriptor(
	HTMLMediaElement.prototype, "src");

extend(HTMLMediaElement, {
	canPlayType(type) { return ["", "maybe", "probably"][canPlay(type)]; },
	get src() { return mediaEvents.get.call(this); },
	set src(v) {
		mediaEvents.set.call(this, v);
		loadMedia(this);
	},
	get srcObject() { return mediaState(this).object; },
	set srcObject(v) {
		if (v !== null && !(v instanceof MediaSource))
			throw new TypeError("Wrong kind of object");
		mediaState(this).object = v;
		loadMedia(this);
	},
	get currentSrc() { return mediaState(this).address; },
	load() { loadMedia(this); },
	play() {
		const s = mediaState(this);
		if (s.error !== null && s.error.code === 4)
			return Promise.reject(domError(9));
		if (s.network === 0 || s.network === 3)
			loadMedia(this);
		if (s.network === 3)
			return Promise.reject(domError(9));
		return new Promise((resolve, reject) => {
			s.promises.push([resolve, reject]);
			if (s.paused)
				startPlay(this);
			else if (s.ready >= 3)
				settlePlay(s);
		});
	},
	pause() {
		const s = mediaState(this);
		s.touched = true;
		if (s.paused)
			return;
		s.paused = true;
		notePlayed(this, s);
		steer(this);
		announce(this, "timeupdate", "pause");
		settlePlay(s, domError(20));
	},
	fastSeek(v) { seekTo(this, +v); },
	get paused() { return mediaState(this).paused; },
	get ended() { return mediaState(this).ended; },
	get seeking() { return mediaState(this).seeking; },
	get readyState() { return mediaState(this).ready; },
	get networkState() { return mediaState(this).network; },
	get currentTime() { return mediaTime(this); },
	set currentTime(v) {
		v = +v;
		if (!isFinite(v))
			throw new TypeError("Wrong time");
		seekTo(this, v);
	},
	get duration() { return mediaState(this).duration; },
	get error() { return mediaState(this).error; },
	get buffered() { return makeRanges(bufferedOf(this)); },
	get played() {
		const s = mediaState(this);
		if (!s.paused)
			notePlayed(this, s);
		return makeRanges(s.played.map(r => [...r]));
	},
	get seekable() {
		const s = mediaState(this);
		return makeRanges(s.ready === 0 || !(s.duration > 0) ? [] :
			[[0, s.duration === Infinity ? (bufferedOf(this).at(-1)
			|| [0, 0])[1] : s.duration]]);
	},
	get volume() { return mediaState(this).volume; },
	set volume(v) {
		v = +v;
		if (!(v >= 0 && v <= 1))
			throw domError(1);
		if (v === mediaState(this).volume)
			return;
		mediaState(this).volume = v;
		steer(this);
		announce(this, "volumechange");
	},
	get muted() { return isMuted(this); },
	set muted(v) {
		if (!!v === isMuted(this))
			return;
		mediaState(this).muted = !!v;
		steer(this);
		announce(this, "volumechange");
	},
	get playbackRate() { return mediaState(this).rate; },
	set playbackRate(v) {
		v = +v;
		if (!(v >= 0 && v <= 16))
			throw domError(9);
		if (v === mediaState(this).rate)
			return;
		mediaState(this).rate = v;
		steer(this);
		announce(this, "ratechange");
	},
	get defaultPlaybackRate() { return mediaState(this).usual; },
	set defaultPlaybackRate(v) { mediaState(this).usual = +v; },
	get preservesPitch() { return true; },
	set preservesPitch(v) {},
	get mediaKeys() { return null; }
});
constants(HTMLMediaElement, { NETWORK_EMPTY: 0, NETWORK_IDLE: 1,
	NETWORK_LOADING: 2, NETWORK_NO_SOURCE: 3, HAVE_NOTHING: 0,
	HAVE_METADATA: 1, HAVE_CURRENT_DATA: 2, HAVE_FUTURE_DATA: 3,
	HAVE_ENOUGH_DATA: 4 });

extend(HTMLVideoElement, {
	get videoWidth() { return mediaState(this).w; },
	get videoHeight() { return mediaState(this).h; },
	getVideoPlaybackQuality() {
		const [, , , , , , shown, dropped] = $.mediaState(this);
		return { creationTime: performance.now(), droppedVideoFrames:
			dropped, totalVideoFrames: shown + dropped,
			corruptedVideoFrames: 0 };
	}
});

class MediaCapabilities {
	constructor() { illegal(); }
	async decodingInfo(c) {
		const parts = [c.video, c.audio].filter(Boolean);
		if (parts.length === 0 || !["file", "media-source"].includes(
				c.type))
			throw new TypeError("Wrong configuration");
		const ok = parts.every(p => canPlay(p.contentType) === 2) &&
			(!c.video || (c.video.height <= $.mediaLines() &&
			c.video.framerate <= 31)) && !c.keySystemConfiguration;
		return { supported: ok, smooth: ok, powerEfficient: ok,
			keySystemAccess: null, configuration: c };
	}
	async encodingInfo(c) {
		return { supported: false, smooth: false, powerEfficient: false,
			configuration: c };
	}
}
const mediaCapabilities = Object.create(MediaCapabilities.prototype);

/** Start the media that the text of the page has. */
function startMedia() {
	for (const e of $.queryAll(document, "video,audio"))
		if (mediaState(e).network === 0 && (e.hasAttribute("src") ||
				e.querySelector("source") !== null) &&
				(e.hasAttribute("autoplay") ||
				e.getAttribute("preload") !== "none"))
			loadMedia(e);
}

if (!$.inWorker)
	expose({ TimeRanges, MediaError, MediaSource, SourceBuffer,
		SourceBufferList, MediaCapabilities });
tag(TimeRanges, MediaError, MediaSource, SourceBuffer, SourceBufferList,
	MediaCapabilities);
