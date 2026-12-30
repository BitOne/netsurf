/* Animations: the engine keeps the time and the values, see html/animation.h */

const START = 0, HOLD = 1, RATE = 2, DELAY = 3, END_DELAY = 4, DURATION = 5,
	ITERATIONS = 6, ITERATION_START = 7, DIRECTION = 8, FILL = 9,
	GROWS = 10;
const DIRECTIONS = ["normal", "reverse", "alternate", "alternate-reverse"];
const FILLS = ["none", "forwards", "backwards", "both"];
const COMPOSITES = ["replace", "add", "accumulate"];
const animations = new Map();

/** Get the usual form of a timing function or throw. */
function easingOf(text) {
	const v = $.easing(String(text));
	if (v === null)
		throw new TypeError("Wrong easing: " + text);
	return v;
}

/** Find a word in a list or throw. */
function wordIndex(list, word, what) {
	const i = list.indexOf(String(word));
	if (i < 0)
		throw new TypeError("Wrong " + what + ": " + word);
	return i;
}

/** Read timing options into the numbers of an animation. */
function readTiming(s, o) {
	const n = s.numbers.slice();
	const finite = (value, what) => {
		value = Number(value);
		if (!Number.isFinite(value))
			throw new TypeError("Wrong " + what);
		return value;
	};
	if (o.delay !== undefined)
		n[DELAY] = finite(o.delay, "delay");
	if (o.endDelay !== undefined)
		n[END_DELAY] = finite(o.endDelay, "endDelay");
	if (o.duration !== undefined) {
		if (typeof o.duration === "string" && o.duration !== "auto")
			throw new TypeError("Wrong duration");
		s.auto = o.duration === "auto";
		n[DURATION] = s.auto ? 0 : Number(o.duration);
		if (!(n[DURATION] >= 0))
			throw new TypeError("Wrong duration");
	}
	if (o.iterations !== undefined) {
		n[ITERATIONS] = Number(o.iterations);
		if (!(n[ITERATIONS] >= 0))
			throw new TypeError("Wrong iterations");
	}
	if (o.iterationStart !== undefined) {
		n[ITERATION_START] = finite(o.iterationStart, "iterationStart");
		if (n[ITERATION_START] < 0)
			throw new TypeError("Wrong iterationStart");
	}
	if (o.direction !== undefined)
		n[DIRECTION] = wordIndex(DIRECTIONS, o.direction, "direction");
	if (o.fill !== undefined)
		n[FILL] = o.fill === "auto" ? 0 :
			wordIndex(FILLS, o.fill, "fill");
	const easing = o.easing === undefined ? s.easing : easingOf(o.easing);
	s.numbers = n;
	s.easing = easing;
}

/** Names of properties that keyframes leave out. */
const NOT_ANIMATED = /^(animation|transition)(?=$|[A-Z])/;

/** Turn the keyframes of a script into a list with one object per place. */
function readKeyframes(input) {
	if (input === null || input === undefined)
		return [];
	if (typeof input !== "object")
		throw new TypeError("Keyframes are not an object");
	const list = [];
	if (typeof input[Symbol.iterator] === "function") {
		for (const k of input) {
			const copy = {};
			for (const name of Object.keys(k ?? {}))
				if (!NOT_ANIMATED.test(name))
					copy[name] = k[name];
			list.push(copy);
		}
	} else {
		const places = new Map();
		for (const name of Object.keys(input)) {
			if (/^(offset|easing|composite)$/.test(name) ||
					NOT_ANIMATED.test(name))
				continue;
			const values = Array.isArray(input[name]) ? input[name] :
				[input[name]];
			values.forEach((v, i) => {
				const at = values.length === 1 ? 1 :
					i / (values.length - 1);
				if (!places.has(at))
					places.set(at, { computed: at });
				places.get(at)[name] = v;
			});
		}
		list.push(...[...places.values()].sort((a, b) =>
			a.computed - b.computed));
		const spread = name => input[name] === undefined ? [] :
			Array.isArray(input[name]) ? input[name] : [input[name]];
		const easing = spread("easing"), composite = spread("composite");
		const offset = spread("offset");
		list.forEach((k, i) => {
			if (easing.length > 0)
				k.easing = easing[i % easing.length];
			if (composite.length > 0)
				k.composite = composite[i % composite.length];
			if (i < offset.length)
				k.offset = offset[i];
			else if (offset.length === 0)
				k.offset = k.computed;
			delete k.computed;
		});
	}
	let last = 0;
	const frames = list.map(k => {
		const f = { offset: null, easing: "linear", composite: "auto",
			values: [] };
		if (k.offset !== undefined && k.offset !== null) {
			f.offset = Number(k.offset);
			if (!(f.offset >= last && f.offset <= 1))
				throw new TypeError("Wrong offset");
			last = f.offset;
		}
		if (k.easing !== undefined)
			f.easing = easingOf(k.easing);
		if (k.composite !== undefined && k.composite !== "auto")
			f.composite = COMPOSITES[wordIndex(COMPOSITES,
				k.composite, "composite")];
		for (const key of Object.keys(k)) {
			if (/^(offset|easing|composite)$/.test(key))
				continue;
			const name = key === "cssFloat" ? "float" : key ===
				"cssOffset" ? "offset" : key.startsWith("--") ?
				key : key.replace(/[A-Z]/g, "-$&").toLowerCase();
			const value = String(k[key]).trim();
			if (known(name) && acceptable(name, value))
				f.values.push([key, name, value]);
		}
		return f;
	});
	const n = frames.length;
	const at = frames.map(f => f.offset);
	if (n > 0 && at[n - 1] === null)
		at[n - 1] = 1;
	if (n > 1 && at[0] === null)
		at[0] = 0;
	for (let i = 1, from = 0; i < n; i++) {
		if (at[i] === null)
			continue;
		for (let j = from + 1; j < i; j++)
			at[j] = at[from] + (at[i] - at[from]) * (j - from) /
				(i - from);
		from = i;
	}
	frames.forEach((f, i) => { f.computedOffset = at[i]; });
	return frames;
}

/** Write keyframes for the engine. */
function writeKeyframes(s) {
	return s.frames.map(f => f.computedOffset * 100 +
		"%{animation-timing-function:" + f.easing +
		";animation-composition:" + (f.composite === "auto" ?
		s.composite : f.composite) + ";" + f.values.map(v => v[1] +
		":" + v[2] + ";").join("") + "}").join("");
}

/** Get the keyframes of an animation that a style sheet made. */
function framesOfEngine(id) {
	const frames = [];
	const own = $.animationGet(document, id);
	const usual = own !== null && own[1] === 1 ? own[7] : "linear";
	for (const [head, body] of parseRules($.animationFrames(document, id) || ""))
		for (const place of head.split(",")) {
			const p = place.trim();
			const at = p === "from" ? 0 : p === "to" ? 1 :
				parseFloat(p) / 100;
			const f = { offset: at, computedOffset: at,
				easing: usual, composite: "auto", values: [] };
			for (const [n, d] of parseDeclarations(body || ""))
				if (n === "animation-timing-function")
					f.easing = d.value;
				else if (n === "animation-composition")
					f.composite = d.value;
				else
					f.values.push([n.startsWith("--") ? n :
						n.replace(/-([a-z])/g, (_, c) =>
						c.toUpperCase()), n, d.value]);
			frames.push(f);
		}
	return frames.sort((a, b) => a.offset - b.offset);
}

/** Get the length of an animation. */
function endOf(n) {
	const active = n[DURATION] === 0 || n[ITERATIONS] === 0 ? 0 :
		n[DURATION] * n[ITERATIONS];
	return Math.max(0, n[DELAY] + active + n[END_DELAY]);
}

/** Get the time in milliseconds that does not change while a script runs. */
function steadyTime() {
	return $.animationNow(document);
}

/** Get the numbers of an animation from the engine if it has newer ones. */
function refresh(s) {
	if (s.id === 0 || s.kind === 2)
		return;
	const a = animations.get(s.id);
	const v = $.animationGet(document, s.id, true);
	if (v === null) {
		animations.delete(s.id);
		s.id = 0;
		s.first = false;
		if (s.kind === 0 && playState(s) === "finished") {
			if (a !== undefined)
				settle(a);
			return;
		}
		s.numbers[START] = s.numbers[HOLD] = NaN;
		if (a !== undefined)
			cancelled(a);
	} else {
		const old = s.numbers;
		s.numbers = v.slice(8, 19);
		s.first = v[19];
		if (a !== undefined && !s.first && Number.isNaN(old[START]) !==
				Number.isNaN(v[8]) && !(Number.isNaN(v[8]) &&
				Number.isNaN(v[9])))
			beginWait(a, Number.isNaN(v[8]) ? "pause" : "play");
	}
}

/** Get the time of an animation, or null. */
function timeOf(s) {
	const n = s.numbers;
	if (!Number.isNaN(n[HOLD]))
		return n[HOLD];
	if (Number.isNaN(n[START]) || s.timeline === null)
		return null;
	const t = (steadyTime() - n[START]) * n[RATE];
	return n[RATE] > 0 ? Math.min(t, Math.max(endOf(n), s.beyond)) :
		n[RATE] < 0 ? Math.max(t, 0) : t;
}

/** Get the play state of an animation. */
function playState(s) {
	const n = s.numbers, t = timeOf(s);
	if (t === null)
		return "idle";
	if (s.first)
		return "running";
	if (Number.isNaN(n[START]) && !s.ended)
		return "paused";
	return (n[RATE] > 0 && t >= endOf(n)) || (n[RATE] < 0 && t <= 0) ?
		"finished" : Number.isNaN(n[START]) ? "paused" : "running";
}

/** Let an animation wait for the next frame, like a play or a pause does. */
function beginWait(a, kind) {
	const s = a[STATE];
	if (s.waiting === null) {
		s.ready = null;
		s.isReady = null;
	}
	s.waiting = kind;
	const turn = s.turn = {};
	if (s.timeline !== null)
		window.requestAnimationFrame(() => {
			if (a[STATE].turn === turn)
				endWait(a);
		});
}

/** Tell the page that an animation does not wait any more. */
function endWait(a) {
	const s = a[STATE];
	if (s.waiting === null)
		return;
	s.waiting = s.shownRate = s.turn = null;
	if (s.isReady !== null)
		s.isReady(a);
}

/** Stop the wait of an animation that is cancelled. */
function dropWait(s) {
	if (s.waiting === null)
		return;
	s.waiting = s.shownRate = s.turn = null;
	if (s.isReady !== null)
		s.notReady(domError(20));
	s.ready = null;
}

/** Make the promise for the end of an animation again if it was used. */
function renew(s) {
	if (s.settled) {
		s.settled = false;
		s.finished = null;
	}
	if (s.finished === null) {
		s.finished = new Promise((resolve, reject) => {
			s.resolve = resolve;
			s.reject = reject;
		});
		s.finished.catch(() => {});
	}
}

/** Give an animation with its new numbers to the engine. */
function push(a, atOnce = false) {
	const s = a[STATE], e = s.effect && s.effect[STATE];
	const state = playState(s);
	if (s.id !== 0 && ((state === "idle" && s.kind !== 1) || !e ||
			e.target === null)) {
		$.animationCancel(document, s.id);
		animations.delete(s.id);
		s.id = 0;
	} else if (s.id !== 0) {
		if (!$.animationSet(document, s.id, s.numbers, s.kind === 1 &&
				s.easing === "linear" ? null : s.easing,
				s.changed ? writeKeyframes(s) : null,
				s.played)) {
			animations.delete(s.id);
			s.id = 0;
		}
	}
	s.changed = false;
	if (s.id === 0 && state !== "idle" && e && e.target !== null &&
			(state !== "finished" || s.numbers[FILL] & 1)) {
		if (s.frames === null)
			s.frames = [];
		s.kind = 2;
		s.id = $.animationNew(document, e.target, e.pseudo,
			writeKeyframes(s), s.numbers, s.easing);
		if (s.id !== 0)
			animations.set(s.id, a);
	}
	settle(a, atOnce);
}

/** Tell the page about the end of an animation if it is there, with the promise
 * at once or after the script. */
function settle(a, atOnce = false) {
	const s = a[STATE];
	if (playState(s) !== "finished") {
		if (s.settled)
			renew(s);
		s.ending = false;
		if (s.id === 0 && playState(s) === "running")
			waitForEnd(a);
		return;
	}
	if (s.settled || s.ending)
		return;
	s.ending = true;
	if (atOnce) {
		renew(s);
		s.settled = true;
		s.resolve(a);
	}
	resolved.then(() => {
		if (!s.ending || playState(s) !== "finished")
			return;
		s.ending = false;
		if (!s.settled) {
			renew(s);
			s.settled = true;
			s.resolve(a);
		}
		const times = { currentTime: timeOf(s),
			timelineTime: steadyTime() - startTime };
		addTimer(() => fire(a, "finish", times,
			AnimationPlaybackEvent), 0, [], false);
	});
}

/** Wait for the end of an animation that the engine does not have. */
function waitForEnd(a) {
	const s = a[STATE], n = s.numbers;
	const left = ((n[RATE] > 0 ? endOf(n) : 0) - timeOf(s)) / n[RATE];
	timers.delete(s.timer);
	if (Number.isFinite(left))
		s.timer = addTimer(() => settle(a), Math.max(left, 0) + 1, [],
			false);
}

/** Take the numbers of an animation, change them and give them back. */
function change(a, f, atOnce = false) {
	const s = a[STATE];
	refresh(s);
	if (s.frames === null && s.id !== 0) {
		s.frames = framesOfEngine(s.id);
		if (s.kind !== 1)
			s.easing = $.animationGet(document, s.id)[7];
	}
	f(s, s.numbers);
	s.first = false;
	push(a, atOnce);
}

const AnimationPlaybackEvent = eventClass("AnimationPlaybackEvent", Event, {
	currentTime: null, timelineTime: null });

class AnimationTimeline {
	constructor(key) {
		if (key !== STATE)
			illegal();
	}
	get currentTime() { return steadyTime() - startTime; }
	get duration() { return null; }
}
class DocumentTimeline extends AnimationTimeline {
	#origin;
	constructor(options) {
		super(STATE);
		this.#origin = +(options?.originTime ?? 0);
		if (!Number.isFinite(this.#origin))
			throw new TypeError("Wrong originTime");
	}
	get currentTime() { return super.currentTime - this.#origin; }
}
const timeline = new DocumentTimeline();

class AnimationEffect {
	constructor(key) {
		if (key !== STATE)
			illegal();
	}
	getTiming() {
		const s = this[STATE].animation;
		refresh(s);
		const n = s.numbers;
		return { delay: n[DELAY], endDelay: n[END_DELAY],
			fill: FILLS[n[FILL]], iterationStart: n[ITERATION_START],
			iterations: n[ITERATIONS], duration: s.auto ? "auto" :
			n[DURATION],
			direction: DIRECTIONS[n[DIRECTION]],
			easing: s.easing };
	}
	getComputedTiming() {
		const s = this[STATE].animation, t = this.getTiming();
		const v = s.id === 0 ? null : $.animationGet(document, s.id);
		const n = s.numbers;
		return { ...t, duration: n[DURATION], localTime: timeOf(s), endTime: endOf(n),
			activeDuration: n[DURATION] === 0 ||
				n[ITERATIONS] === 0 ? 0 :
				n[DURATION] * n[ITERATIONS],
			progress: v === null || Number.isNaN(v[5]) ? null : v[5],
			currentIteration: v === null || Number.isNaN(v[6]) ?
				null : v[6] };
	}
	updateTiming(o = {}) {
		const s = this[STATE];
		if (s.owner === null)
			readTiming(s.animation, o);
		else
			change(s.owner, x => readTiming(x, o));
	}
}

class KeyframeEffect extends AnimationEffect {
	constructor(target, keyframes, options) {
		super(STATE);
		if (target instanceof KeyframeEffect) {
			const from = target[STATE];
			this[STATE] = { ...from, owner: null, animation: {
				...from.animation, id: 0, effect: null } };
			return;
		}
		const o = typeof options === "object" && options !== null ?
			options : { duration: options };
		const s = { id: 0, kind: 2, frames: null, easing: "linear",
			auto: true, composite: "replace", changed: false, beyond: 0,
			timeline, numbers: [NaN, NaN, 1, 0, 0, 0, 1, 0, 0, 0,
			0] };
		this[STATE] = { target, pseudo: 0, owner: null, animation: s };
		if (o.pseudoElement !== undefined)
			this.pseudoElement = o.pseudoElement;
		if (o.composite !== undefined)
			this.composite = o.composite;
		if (o.iterationComposite !== undefined)
			this.iterationComposite = o.iterationComposite;
		readTiming(s, o);
		s.frames = readKeyframes(keyframes);
	}
	get target() { return this[STATE].target; }
	set target(v) {
		const s = this[STATE];
		if (s.owner === null) {
			s.target = v;
			return;
		}
		change(s.owner, x => {
			if (x.id !== 0) {
				$.animationCancel(document, x.id);
				animations.delete(x.id);
				x.id = 0;
			}
			s.target = v;
		});
	}
	get pseudoElement() {
		return [null, "::before", "::after"][this[STATE].pseudo];
	}
	set pseudoElement(v) {
		const i = v === null ? 0 : ["::before", "::after", ":before",
			":after"].indexOf(String(v));
		if (i < 0)
			throw domError(12);
		this[STATE].pseudo = v === null ? 0 : i % 2 + 1;
	}
	get composite() { return this[STATE].animation.composite; }
	set composite(v) {
		this[STATE].animation.composite =
			COMPOSITES[wordIndex(COMPOSITES, v, "composite")];
	}
	get iterationComposite() {
		return this[STATE].animation.numbers[GROWS] ? "accumulate" :
			"replace";
	}
	set iterationComposite(v) {
		const s = this[STATE];
		const on = wordIndex(["replace", "accumulate"], v,
			"iterationComposite");
		if (s.owner === null)
			s.animation.numbers[GROWS] = on;
		else
			change(s.owner, (x, n) => { n[GROWS] = on; });
	}
	getKeyframes() {
		const s = this[STATE].animation;
		const list = s.frames || framesOfEngine(s.id);
		return list.map(f => {
			const k = { offset: f.offset,
				computedOffset: f.computedOffset,
				easing: f.easing,
				composite: f.composite };
			for (const [key, , value] of f.values)
				k[key] = value;
			return k;
		});
	}
	setKeyframes(keyframes) {
		const s = this[STATE], list = readKeyframes(keyframes);
		s.animation.frames = list;
		if (s.owner !== null)
			change(s.owner, x => {
				x.frames = list;
				x.changed = true;
			});
	}
}

class Animation extends EventTarget {
	constructor(effect = null, line = timeline) {
		super();
		const s = effect !== null ? effect[STATE].animation : { id: 0,
			kind: 2, frames: [], easing: "linear", composite:
			"replace", numbers: [NaN, NaN, 1, 0, 0, 0, 1, 0, 0, 0,
			0] };
		Object.assign(s, { effect, timeline: line, finished: null,
			settled: false, ending: false, ended: false, beyond: 0,
			timer: 0, name: "", played: false, first: false,
			waiting: null, turn: null,
			ready: null, isReady: null, shownRate: null,
			before: NaN });
		this[STATE] = s;
		if (effect !== null)
			effect[STATE].owner = this;
		this.id = "";
	}
	get effect() { return this[STATE].effect; }
	set effect(v) {
		const old = this[STATE], t = this.currentTime;
		if (old.id !== 0) {
			$.animationCancel(document, old.id);
			animations.delete(old.id);
			old.id = 0;
		}
		if (old.effect !== null)
			old.effect[STATE].owner = null;
		const from = v === null ? { ...old, frames: [] } :
			v[STATE].animation;
		from.numbers = [old.numbers[START], old.numbers[HOLD],
			old.numbers[RATE], ...from.numbers.slice(3)];
		this[STATE] = Object.assign(from, { effect: v,
			timeline: old.timeline, finished: old.finished,
			resolve: old.resolve, reject: old.reject,
			settled: old.settled, ending: false, ended: old.ended,
			beyond: 0, timer: old.timer, name: old.name,
			played: true, first: false,
			waiting: old.waiting, turn: old.turn, ready: old.ready,
			isReady: old.isReady, notReady: old.notReady,
			shownRate: old.shownRate, before: old.before });
		if (v === null)
			for (const i of [DELAY, END_DELAY, DURATION])
				from.numbers[i] = 0;
		if (v !== null)
			v[STATE].owner = this;
		if (t !== null)
			push(this);
	}
	get timeline() { return this[STATE].timeline; }
	set timeline(v) {
		if (v !== null && !(v instanceof AnimationTimeline))
			throw new TypeError("Not a timeline");
		if (v === this.timeline)
			return;
		change(this, (s, n) => {
			s.timeline = v;
			if (!Number.isNaN(n[START]))
				n[HOLD] = NaN;
			if (s.waiting !== null)
				beginWait(this, s.waiting);
		});
	}
	get startTime() {
		refresh(this[STATE]);
		const s = this[STATE];
		const v = s.waiting === "play" ? NaN : s.waiting === "pause" ?
			s.before : s.numbers[START];
		return Number.isNaN(v) ? null : v - startTime;
	}
	set startTime(v) {
		change(this, (s, n) => {
			const t = timeOf(s);
			s.ended = false;
			s.beyond = 0;
			s.played = true;
			n[START] = v === null ? NaN : Number(v) + startTime;
			n[HOLD] = v === null && t !== null ? t : NaN;
			endWait(this);
		});
	}
	get currentTime() {
		refresh(this[STATE]);
		return timeOf(this[STATE]);
	}
	set currentTime(v) {
		if (v === null) {
			if (this.currentTime !== null)
				throw new TypeError("Wrong time");
			return;
		}
		v = Number(v);
		if (!Number.isFinite(v))
			throw new TypeError("Wrong time");
		change(this, (s, n) => {
			s.ended = false;
			s.beyond = v;
			if (s.waiting === "pause")
				endWait(this);
			if (Number.isNaN(n[START]) || n[RATE] === 0) {
				n[HOLD] = v;
			} else {
				n[START] = steadyTime() - v / n[RATE];
				n[HOLD] = NaN;
			}
		});
	}
	get playbackRate() {
		const s = this[STATE];
		return s.shownRate ?? s.numbers[RATE];
	}
	set playbackRate(v) {
		v = Number(v);
		if (!Number.isFinite(v))
			throw new TypeError("Wrong playbackRate");
		change(this, (s, n) => {
			const t = timeOf(s);
			n[RATE] = v;
			if (t !== null && !Number.isNaN(n[START]))
				if (v === 0)
					n[HOLD] = t;
				else {
					n[START] = steadyTime() - t / v;
					n[HOLD] = NaN;
				}
		});
	}
	updatePlaybackRate(v) {
		const s = this[STATE], before = this.playbackRate;
		const runs = this.playState === "running";
		this.playbackRate = v;
		if (runs || s.waiting !== null) {
			beginWait(this, s.waiting ?? "play");
			s.shownRate = before;
		}
	}
	get playState() {
		refresh(this[STATE]);
		return playState(this[STATE]);
	}
	get replaceState() { return "active"; }
	get pending() { return this[STATE].waiting !== null; }
	get ready() {
		const s = this[STATE];
		if (s.ready === null) {
			s.ready = s.waiting === null ? Promise.resolve(this) :
				new Promise((resolve, reject) => {
					s.isReady = resolve;
					s.notReady = reject;
				});
			s.ready.catch(() => {});
		}
		return s.ready;
	}
	get finished() {
		const s = this[STATE];
		if (s.finished === null) {
			renew(s);
			settle(this);
		}
		return s.finished;
	}
	play() {
		change(this, (s, n) => {
			const end = endOf(n);
			let t = timeOf(s);
			if (!Number.isNaN(n[START]) && Number.isNaN(n[HOLD]) &&
					t !== null && (n[RATE] >= 0 ? t >= 0 &&
					t < end : t > 0 && t <= end))
				return;
			if (n[RATE] >= 0 && (t === null || t < 0 || t >= end))
				t = 0;
			else if (n[RATE] < 0 && (t === null || t <= 0 ||
					t > end)) {
				if (end === Infinity)
					throw domError(11);
				t = end;
			}
			s.ended = false;
			s.beyond = 0;
			s.played = true;
			n[START] = steadyTime() - (n[RATE] === 0 ? 0 :
				t / n[RATE]);
			n[HOLD] = n[RATE] === 0 ? t : NaN;
			beginWait(this, "play");
		});
	}
	pause() {
		change(this, (s, n) => {
			s.played = true;
			if (s.waiting !== "play" && !s.first && Number.isNaN(n[START]) &&
					!Number.isNaN(n[HOLD]) && !s.ended)
				return;
			let t = timeOf(s);
			if (t === null)
				t = n[RATE] >= 0 ? 0 : endOf(n);
			if (t === Infinity)
				throw domError(11);
			s.ended = false;
			s.before = s.waiting === "play" ? NaN : n[START];
			n[HOLD] = t;
			n[START] = NaN;
			beginWait(this, "pause");
		});
	}
	finish() {
		change(this, (s, n) => {
			const end = endOf(n);
			if (n[RATE] === 0 || (n[RATE] > 0 && end === Infinity))
				throw domError(11);
			s.beyond = 0;
			s.played = true;
			n[START] = steadyTime() - (n[RATE] > 0 ? end /
				n[RATE] : 0);
			n[HOLD] = NaN;
			endWait(this);
		}, true);
	}
	cancel() {
		const s = this[STATE];
		refresh(s);
		dropWait(s);
		if (playState(s) === "idle")
			return;
		if (s.frames === null && s.id !== 0)
			s.frames = framesOfEngine(s.id);
		s.numbers[START] = s.numbers[HOLD] = NaN;
		s.played = true;
		s.first = false;
		push(this);
		cancelled(this);
	}
	reverse() {
		change(this, (s, n) => {
			const end = endOf(n);
			let t = timeOf(s);
			const rate = this.playbackRate;
			if (s.timeline === null)
				throw domError(11);
			n[RATE] = 0 - n[RATE];
			if (n[RATE] < 0 && (t === null || t <= 0 || t > end)) {
				if (end === Infinity) {
					n[RATE] = -n[RATE];
					throw domError(11);
				}
				t = end;
			} else if (n[RATE] >= 0 && (t === null || t < 0 ||
					t >= end)) {
				t = 0;
			}
			s.ended = false;
			s.beyond = 0;
			s.played ||= Number.isNaN(n[START]);
			n[HOLD] = NaN;
			n[START] = steadyTime() - (n[RATE] === 0 ? 0 :
				t / n[RATE]);
			beginWait(this, "play");
			s.shownRate = rate;
		});
	}
	persist() {}
	commitStyles() {
		const e = this[STATE].effect;
		if (e === null || e.target === null || !e.target.isConnected)
			throw domError(11);
		const now = getComputedStyle(e.target);
		const names = new Set();
		for (const f of this[STATE].frames || [])
			for (const v of f.values)
				names.add(v[1]);
		for (const n of names)
			styleOf(e.target).setProperty(n,
				now.getPropertyValue(n));
	}
}
defineHandlers(Animation.prototype, ["finish", "cancel", "remove"]);

class CSSAnimation extends Animation {
	get animationName() { return this[STATE].name; }
}
class CSSTransition extends Animation {
	get transitionProperty() { return this[STATE].name; }
}

/** Tell the page that an animation was cancelled. */
function cancelled(a) {
	const s = a[STATE];
	dropWait(s);
	s.ending = false;
	if (s.finished !== null && !s.settled)
		s.reject(domError(20));
	s.finished = null;
	s.settled = false;
	timers.delete(s.timer);
	const times = { timelineTime: steadyTime() - startTime };
	addTimer(() => fire(a, "cancel", times, AnimationPlaybackEvent), 0, [],
		false);
}

/** Get the object for an animation of the engine. */
function animationOf(v) {
	const have = animations.get(v[0]);
	if (have !== undefined)
		return have;
	const effect = new KeyframeEffect(v[3], null, {});
	const a = new [CSSTransition, CSSAnimation, Animation][v[1]](effect);
	Object.assign(a[STATE], { id: v[0], kind: v[1], name: v[2],
		easing: v[1] === 1 ? "linear" : v[7], frames: null,
		numbers: v.slice(8, 19), first: v[19] });
	effect[STATE].pseudo = v[4];
	a[STATE].auto = false;
	animations.set(v[0], a);
	if (v[19] || v[8] >= steadyTime())
		beginWait(a, "play");
	else if (v[1] === 1 && v[9] === 0)
		beginWait(a, "pause");
	return a;
}

/** Compare the places of two elements in the page. */
function treeOrder(a, b) {
	return a === b ? 0 : a.compareDocumentPosition(b) & 4 ? -1 : 1;
}

/** Get the animations of a page, of an element or of a tree. */
function animationsOf(root, subtree) {
	return $.animations(document).filter(v => root === null ||
		(v[3] === root && (subtree || v[4] === 0)) ||
		(subtree && root.contains(v[3]))).sort((a, b) => a[1] - b[1] ||
		(a[1] === 2 ? 0 : treeOrder(a[3], b[3]) || a[4] - b[4] ||
		a[20] - b[20]) || a[0] - b[0]).map(animationOf);
}

/** Handle what happened to an animation in the engine. */
handlers.animation = (type, node, pseudo, name, time, id) => {
	const a = animations.get(id);
	if (type === "finish") {
		if (a !== undefined) {
			refresh(a[STATE]);
			settle(a);
		}
	} else if (type === "gone" || type === "removed") {
		if (a === undefined)
			return;
		animations.delete(id);
		a[STATE].id = 0;
		if (type === "removed") {
			settle(a);
		} else {
			a[STATE].numbers[START] = a[STATE].numbers[HOLD] = NaN;
			cancelled(a);
		}
	} else {
		let animation = a ?? null;
		if (animation === null) {
			const v = $.animationGet(document, id);
			animation = v === null ? null : animationOf(v);
		}
		const init = { bubbles: true, elapsedTime: time, animation,
			pseudoElement: ["", "::before", "::after"][pseudo] };
		if (type.startsWith("a"))
			fire(node, type, { ...init, animationName: name },
				AnimationEvent);
		else
			fire(node, type, { ...init, propertyName: name,
				cancelable: type === "transitionend" },
				TransitionEvent);
	}
};

extend(Element, {
	animate(keyframes, options) {
		const a = new Animation(new KeyframeEffect(this, keyframes,
			options));
		if (typeof options === "object" && options !== null &&
				options.id !== undefined)
			a.id = String(options.id);
		a.play();
		return a;
	},
	getAnimations(options) {
		return animationsOf(this, !!(options && options.subtree));
	}
});
extend(Document, {
	getAnimations() { return animationsOf(null, true); },
	get timeline() { return timeline; }
});
tag(AnimationTimeline, DocumentTimeline, AnimationEffect, KeyframeEffect,
	Animation, CSSAnimation, CSSTransition, AnimationPlaybackEvent);
expose({ AnimationTimeline, DocumentTimeline, AnimationEffect, KeyframeEffect,
	Animation, CSSAnimation, CSSTransition, AnimationPlaybackEvent });
