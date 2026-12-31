/*
 * This file is part of NetSurf, http://www.netsurf-browser.org/
 *
 * NetSurf is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; version 2 of the License.
 */

/**
 * The script side of the web page interfaces. The files of this directory are
 * joined to one function that runs once for each document.
 *
 * @param $ services of the engine
 * @param window the global object
 */
(function ($, window) {
"use strict";

const HTML_NS = "http://www.w3.org/1999/xhtml";
const SVG_NS = "http://www.w3.org/2000/svg";
const XML_NS = "http://www.w3.org/XML/1998/namespace";
const XMLNS_NS = "http://www.w3.org/2000/xmlns/";
const STATE = Symbol.for("browser.state");
const DISPATCH = Symbol.for("browser.dispatch");
const COMPILE = Symbol.for("browser.compile");
const handlers = {};
const protos = Object.create(null);
let document = null;
let closed = false;

/** Get the address that relative addresses are relative to. */
let baseURL = () => document.baseURI;

/** Add a value that does not show up in loops. */
function hide(object, name, value) {
	Object.defineProperty(object, name, {
		value, writable: true, configurable: true, enumerable: false
	});
}

/** Make classes visible to the page. */
function expose(classes) {
	for (const name in classes)
		hide(window, name, classes[name]);
}

/** Add members to a prototype from an object with the same members. */
function extend(Class, members) {
	const from = Object.getOwnPropertyDescriptors(members);
	for (const name of Reflect.ownKeys(from)) {
		from[name].enumerable = typeof name === "string";
		from[name].configurable = true;
	}
	Object.defineProperties(Class.prototype, from);
}

/** Add constants to a class and its prototype. */
function constants(Class, values) {
	for (const name in values) {
		const d = { value: values[name], enumerable: true };
		Object.defineProperty(Class, name, d);
		Object.defineProperty(Class.prototype, name, d);
	}
}

/** Give a class its name for Object.prototype.toString. */
function tag(...classes) {
	for (const Class of classes)
		Object.defineProperty(Class.prototype, Symbol.toStringTag, {
			value: Class.name, configurable: true
		});
}

const EXCEPTIONS = [, "IndexSizeError", , "HierarchyRequestError",
	"WrongDocumentError", "InvalidCharacterError", ,
	"NoModificationAllowedError", "NotFoundError", "NotSupportedError",
	"InUseAttributeError", "InvalidStateError", "SyntaxError",
	"InvalidModificationError", "NamespaceError", "InvalidAccessError", ,
	"TypeMismatchError", "SecurityError", "NetworkError", "AbortError",
	"URLMismatchError", "QuotaExceededError", "TimeoutError",
	"InvalidNodeTypeError", "DataCloneError"];

class DOMException extends Error {
	#name;
	constructor(message = "", name = "Error") {
		super(message);
		this.#name = String(name);
	}
	get name() { return this.#name; }
	get code() {
		const at = EXCEPTIONS.indexOf(this.#name);
		return at < 0 ? 0 : at;
	}
}
constants(DOMException, {
	INDEX_SIZE_ERR: 1, DOMSTRING_SIZE_ERR: 2, HIERARCHY_REQUEST_ERR: 3,
	WRONG_DOCUMENT_ERR: 4, INVALID_CHARACTER_ERR: 5,
	NO_DATA_ALLOWED_ERR: 6, NO_MODIFICATION_ALLOWED_ERR: 7,
	NOT_FOUND_ERR: 8, NOT_SUPPORTED_ERR: 9, INUSE_ATTRIBUTE_ERR: 10,
	INVALID_STATE_ERR: 11, SYNTAX_ERR: 12, INVALID_MODIFICATION_ERR: 13,
	NAMESPACE_ERR: 14, INVALID_ACCESS_ERR: 15, VALIDATION_ERR: 16,
	TYPE_MISMATCH_ERR: 17, SECURITY_ERR: 18, NETWORK_ERR: 19,
	ABORT_ERR: 20, URL_MISMATCH_ERR: 21, QUOTA_EXCEEDED_ERR: 22,
	TIMEOUT_ERR: 23, INVALID_NODE_TYPE_ERR: 24, DATA_CLONE_ERR: 25
});

/** Make a DOM error from its code. */
function domError(code, message) {
	const name = EXCEPTIONS[code] || "InvalidStateError";
	return new DOMException(message || name, name);
}

handlers.error = code => domError(code);

let dispatchEvent;
let shadowUsed = false;

/** Tell if the tree of a node is the tree of another one or is around it. */
function isTreeAround(root, node) {
	for (let n = node; n !== null; n = $.host(n)) {
		n = n.getRootNode();
		if (n === root)
			return true;
	}
	return false;
}

/** Get what a node looks like from another one: itself or the element whose
 * shadow root it is in. */
function retarget(node, from) {
	for (;;) {
		const root = node.getRootNode();
		const host = $.host(root);
		if (host === null || ($.isNode(from) &&
				isTreeAround(root, from)))
			return node;
		node = host;
	}
}

/** Tell if no closed shadow root hides an object from another one. */
function isOpenFrom(object, from) {
	while (shadowUsed && $.isNode(object)) {
		const root = object.getRootNode();
		if ($.host(root) === null || ($.isNode(from) &&
				isTreeAround(root, from)))
			return true;
		if ($.data(root).mode === "closed")
			return false;
		object = $.host(root);
	}
	return true;
}
let trustedEvent, fieldsOf, setFields;

class Event {
	#type = "";
	#target = null;
	#current = null;
	#phase = 0;
	#bubbles = false;
	#cancelable = false;
	#composed = false;
	#prevented = false;
	#stopped = false;
	#stoppedNow = false;
	#passive = false;
	#dispatching = false;
	#ready = true;
	#trusted = false;
	#time = $.now();
	#path = [];
	#fields = null;

	constructor(type, init) {
		if (arguments.length === 0)
			throw new TypeError("Event needs a type");
		this.#type = String(type);
		if (init != null) {
			if (typeof init !== "object" && typeof init !== "function")
				throw new TypeError("The options are not an object");
			this.#bubbles = !!init.bubbles;
			this.#cancelable = !!init.cancelable;
			this.#composed = !!init.composed;
		}
	}
	get type() { return this.#type; }
	get target() { return this.#target; }
	get srcElement() { return this.#target; }
	get currentTarget() { return this.#current; }
	get eventPhase() { return this.#phase; }
	get bubbles() { return this.#bubbles; }
	get cancelable() { return this.#cancelable; }
	get composed() { return this.#composed; }
	get defaultPrevented() { return this.#prevented; }
	get isTrusted() { return this.#trusted; }
	get timeStamp() {
		return Math.round((this.#time - startTime) * 200) / 200;
	}
	get cancelBubble() { return this.#stopped; }
	set cancelBubble(v) { if (v) this.#stopped = true; }
	get returnValue() { return !this.#prevented; }
	set returnValue(v) { if (!v) this.preventDefault(); }
	stopPropagation() { this.#stopped = true; }
	stopImmediatePropagation() { this.#stopped = this.#stoppedNow = true; }
	preventDefault() {
		if (this.#cancelable && !this.#passive)
			this.#prevented = true;
	}
	composedPath() {
		return this.#path.filter(o => isOpenFrom(o, this.#current));
	}
	initEvent(type, bubbles, cancelable) {
		if (arguments.length === 0 || type === STATE)
			throw new TypeError("Event needs a type");
		if (this.#dispatching)
			return;
		this.#ready = true;
		this.#type = String(type);
		this.#bubbles = !!bubbles;
		this.#cancelable = !!cancelable;
		this.#prevented = this.#stopped = this.#stoppedNow = false;
		this.#target = null;
	}

	/** Call the listeners of one object. */
	static #invoke(e, object, capture) {
		const lists = listenersOf(object);
		const type = e.#type;
		const list = lists && lists[type];
		e.#current = object;
		if (!capture && HANDLER_TARGET(object, type))
			attributeHandler(object, type);
		const found = list || (listenersOf(object) || {})[type];
		if (found === undefined) {
			if (e.#trusted && OLD_NAMES[type] !== undefined) {
				e.#type = OLD_NAMES[type];
				Event.#invoke(e, object, capture);
				e.#type = type;
			}
			return;
		}
		const hidden = shadowUsed && $.isNode(object) &&
			$.host(object.getRootNode()) !== null;
		for (const l of found.slice()) {
			if (l.removed || l.capture !== capture)
				continue;
			if (l.once)
				removeListener(object, type, l);
			e.#passive = l.passive;
			const before = window.event;
			currentEvent = hidden ? undefined : e;
			try {
				if (l.handler) {
					runHandler(l, object, e);
				} else if (typeof l.callback === "function") {
					l.callback.call(object, e);
				} else {
					l.callback.handleEvent(e);
				}
			} catch (error) {
				reportError(error);
			}
			currentEvent = before;
			e.#passive = false;
			if (e.#trusted && running === 1)
				$.page("jobs");
			if (e.#stoppedNow)
				return;
		}
	}

	/** Get the objects that see an event, with the target for each. */
	static #composedPath(target, e) {
		const related = $.isNode(e.relatedTarget) ? e.relatedTarget :
			null;
		const path = [], root = target.getRootNode();
		let seen = target, p;
		for (let t = target; t !== null; t = p) {
			const other = related && retarget(related, t);
			if (seen === other && target !== related)
				break;
			path.push({ object: t, seen, other });
			if ((p = $.slot(t)) !== null)
				continue;
			if ((p = t.parentNode) !== null)
				continue;
			if (t === root && !e.#composed)
				break;
			p = $.host(t);
			if (p !== null)
				seen = retarget(seen, p);
		}
		const top = path[path.length - 1];
		if (top && e.#type !== "load" && top.object.nodeType === 9 &&
				top.object.defaultView)
			path.push({ object: top.object.defaultView,
				seen: top.seen, other: top.other });
		return path;
	}

	/** Send an event through shadow trees. */
	static #dispatchComposed(target, e) {
		const path = Event.#composedPath(target, e);
		const show = (x, phase) => {
			e.#target = x.seen;
			e.#phase = x.object === x.seen ? 2 : phase;
			if (x.other)
				Object.defineProperty(e, "relatedTarget", {
					value: x.other, configurable: true,
					enumerable: true });
		};
		e.#dispatching = true;
		e.#path = path.map(x => x.object);
		for (let i = path.length - 1; i >= 0 && !e.#stopped; i--) {
			show(path[i], 1);
			Event.#invoke(e, path[i].object, true);
		}
		for (let i = 0; i < path.length && !e.#stopped; i++) {
			show(path[i], 3);
			if (e.#phase === 3 && !e.#bubbles)
				continue;
			Event.#invoke(e, path[i].object, false);
		}
		const last = path[path.length - 1];
		const inShadow = n => $.isNode(n) &&
			$.host(n.getRootNode()) !== null;
		if (last) {
			const clear = inShadow(last.seen) || inShadow(last.other);
			e.#target = clear ? null : last.seen;
			if (clear && last.other)
				Object.defineProperty(e, "relatedTarget", {
					value: null, configurable: true,
					enumerable: true });
		}
		e.#phase = 0;
		e.#current = null;
		e.#path = [];
		e.#dispatching = e.#stopped = e.#stoppedNow = false;
	}

	static {
		dispatchEvent = (target, e) => {
			if (e === null || typeof e !== "object")
				throw new TypeError("Not an Event");
			if (!(#type in e)) {
				if (typeof e[DISPATCH] !== "function" ||
						e[DISPATCH] ===
						Event.prototype[DISPATCH])
					throw new TypeError("Not an Event");
				return e[DISPATCH](target, shadowUsed);
			}
			if (e.#dispatching || !e.#ready)
				throw domError(11);
			if (shadowUsed && $.isNode(target)) {
				Event.#dispatchComposed(target, e);
				return !e.#prevented;
			}
			const path = [target];
			let t = target;
			if ($.isNode(t)) {
				let p;
				while ((p = t.parentNode) !== null)
					path.push(t = p);
				if (e.#type !== "load" && t.nodeType === 9 &&
						t.defaultView)
					path.push(t.defaultView);
			}
			e.#dispatching = true;
			e.#target = target;
			e.#path = path;
			for (let i = path.length - 1; i >= 0 && !e.#stopped; i--) {
				e.#phase = i === 0 ? 2 : 1;
				Event.#invoke(e, path[i], true);
			}
			for (let i = 0; i < path.length && !e.#stopped; i++) {
				if (i > 0 && !e.#bubbles)
					break;
				e.#phase = i === 0 ? 2 : 3;
				Event.#invoke(e, path[i], false);
			}
			e.#phase = 0;
			e.#current = null;
			e.#path = [];
			e.#dispatching = e.#stopped = e.#stoppedNow = false;
			return !e.#prevented;
		};
		trustedEvent = e => {
			e.#trusted = true;
			return e;
		};
		fieldsOf = e => e.#fields;
		setFields = (e, v) => { e.#fields = v; };
		handlers.blankEvent = Class => {
			const e = new Class("");
			e.#ready = false;
			return e;
		};
	}
}
hide(Event.prototype, DISPATCH, function (target, shadow) {
	shadowUsed ||= shadow === true;
	return dispatchEvent(target, this);
});
constants(Event, { NONE: 0, CAPTURING_PHASE: 1, AT_TARGET: 2,
	BUBBLING_PHASE: 3 });

/** Older names of events, for listeners that only know these. */
const OLD_NAMES = { animationend: "webkitAnimationEnd",
	animationiteration: "webkitAnimationIteration",
	animationstart: "webkitAnimationStart",
	transitionend: "webkitTransitionEnd" };
const OLD_HANDLERS = Object.fromEntries(Object.values(OLD_NAMES).map(n =>
	[n.toLowerCase(), n]));

let currentEvent;
let running = 0;
Object.defineProperty(window, "event", {
	get: () => currentEvent, set: v => { hide(window, "event", v); },
	configurable: true
});

/** Get the listeners of an object, or undefined. */
function listenersOf(object) {
	if ($.isNode(object)) {
		const d = $.data(object, true);
		return d && d.listeners;
	}
	return object[STATE];
}

/** Get the listeners of an object and make the table if needed. */
function makeListeners(object) {
	if ($.isNode(object)) {
		const d = $.data(object);
		return d.listeners || (d.listeners = Object.create(null));
	}
	if (!Object.hasOwn(object, STATE))
		hide(object, STATE, Object.create(null));
	return object[STATE];
}

/** Take a listener away. */
function removeListener(object, type, l) {
	const lists = listenersOf(object);
	l.removed = true;
	if (lists && lists[type]) {
		lists[type] = lists[type].filter(x => x !== l);
		if (lists[type].length === 0)
			delete lists[type];
	}
}

class EventTarget {
	addEventListener(type, callback, options) {
		const target = this === undefined || this === null ? window :
			this;
		const o = typeof options === "object" && options !== null ?
			options : { capture: options };
		const capture = !!o.capture;
		if (callback == null)
			return;
		type = String(type);
		if (o.signal && o.signal.aborted)
			return;
		const lists = makeListeners(target);
		const list = lists[type] || (lists[type] = []);
		for (const l of list)
			if (l.callback === callback && l.capture === capture)
				return;
		const l = { callback, capture, once: !!o.once,
			passive: !!o.passive, removed: false, handler: false };
		list.push(l);
		if (o.signal)
			o.signal.addEventListener("abort", () =>
				removeListener(target, type, l));
	}
	removeEventListener(type, callback, options) {
		const target = this === undefined || this === null ? window :
			this;
		const capture = typeof options === "object" &&
			options !== null ? !!options.capture : !!options;
		const lists = listenersOf(target);
		type = String(type);
		for (const l of lists && lists[type] || [])
			if (l.callback === callback && l.capture === capture)
				return removeListener(target, type, l);
	}
	dispatchEvent(e) {
		if (e instanceof MouseEvent && e.type === "click" &&
				$.isNode(this) && this.nodeType !== 9)
			return clickElement(this, e);
		return dispatchEvent(this === undefined || this === null ?
			window : this, e);
	}
}

/** Call a handler that was set as a property or an attribute. */
function runHandler(l, object, e) {
	let result;
	if (e.type === "error" && object === window && e instanceof ErrorEvent) {
		result = l.callback.call(object, e.message, e.filename,
			e.lineno, e.colno, e.error);
		if (result === true)
			e.preventDefault();
		return;
	}
	result = l.callback.call(object, e);
	if (e.type === "beforeunload") {
		if (result != null)
			e.preventDefault();
	} else if (result === false) {
		e.preventDefault();
	}
}

/** Set or clear the handler of an object for an event. */
function setHandler(object, type, callback) {
	const lists = makeListeners(object);
	const list = lists[type] || (lists[type] = []);
	const old = list.find(l => l.handler);
	if (typeof callback !== "function" && (typeof callback !== "object" ||
			callback === null)) {
		if (old)
			removeListener(object, type, old);
		else if (list.length === 0)
			delete lists[type];
	} else if (old) {
		old.callback = callback;
	} else {
		list.push({ callback, capture: false, once: false,
			passive: false, removed: false, handler: true });
	}
}

/** Get the handler of an object for an event. */
function getHandler(object, type) {
	attributeHandler(object, type);
	const lists = listenersOf(object);
	const l = lists && lists[type] && lists[type].find(x => x.handler);
	return l && typeof l.callback === "function" ? l.callback : null;
}

const WINDOW_EVENTS = new Set(["load", "error", "blur", "focus", "resize",
	"scroll", "unload", "beforeunload", "hashchange", "popstate",
	"message", "storage", "online", "offline", "pageshow", "pagehide",
	"languagechange", "afterprint", "beforeprint", "messageerror",
	"rejectionhandled", "unhandledrejection"]);

/** Tell if an object can have a handler in an attribute. */
function HANDLER_TARGET(object, type) {
	return $.isNode(object) ? object.nodeType === 1 : object === window &&
		WINDOW_EVENTS.has(type);
}

/** Compile the handler that an attribute of an element holds. */
function attributeHandler(object, type) {
	let element = object;
	const owner = $.isNode(object) ? object.nodeType === 1 &&
		object.ownerDocument !== document ?
		object.ownerDocument.defaultView : null : object;
	if (owner !== null && owner !== window && owner[COMPILE])
		return owner[COMPILE](object, type);
	if (object === window) {
		if (!WINDOW_EVENTS.has(type) || document === null)
			return;
		element = document.body;
		if (element === null)
			return;
	} else if (!$.isNode(object) || object.nodeType !== 1 ||
			(object.localName === "body" && WINDOW_EVENTS.has(type))) {
		return;
	}
	const text = element.getAttribute("on" + type.toLowerCase());
	let known = $.data(element, true);
	known = known && known.attributes;
	if (text === (known && known[type] !== undefined ? known[type] : null))
		return;
	known = $.data(element);
	known = known.attributes || (known.attributes = Object.create(null));
	known[type] = text === null ? undefined : text;
	if (text === null)
		return setHandler(object, type, null);
	try {
		const make = window.Function("$document", "$form", "$element",
			"with($document){with($form){with($element){" +
			"return function on" + type.replace(/\W/g, "") + "(" +
			(object === window && type === "error" ?
			"event,source,lineno,colno,error" : "event") + "){" +
			text + "\n}}}}");
		setHandler(object, type, make(element.ownerDocument,
			element.form || {}, object === window ? {} : element));
	} catch (error) {
		reportError(error);
	}
}

hide(window, COMPILE, attributeHandler);

const HANDLERS = ("abort animationcancel animationend animationiteration " +
	"animationstart auxclick beforeinput blur cancel canplay " +
	"canplaythrough change click close contextmenu copy cuechange cut " +
	"dblclick drag dragend dragenter dragleave dragover dragstart drop " +
	"durationchange emptied ended error focus focusin focusout formdata " +
	"gotpointercapture input invalid keydown keypress keyup load " +
	"loadeddata loadedmetadata loadstart lostpointercapture mousedown " +
	"mouseenter mouseleave mousemove mouseout mouseover mouseup paste " +
	"pause play playing pointercancel pointerdown pointerenter " +
	"pointerleave pointermove pointerout pointerover pointerup progress " +
	"ratechange readystatechange reset resize scroll scrollend " +
	"securitypolicyviolation seeked seeking select selectionchange " +
	"selectstart slotchange stalled submit suspend timeupdate toggle " +
	"touchcancel touchend touchmove touchstart transitioncancel " +
	"transitionend transitionrun transitionstart volumechange waiting " +
	"webkitanimationend webkitanimationiteration webkitanimationstart " +
	"webkittransitionend wheel").split(" ");

/** Get the object that keeps a handler: the window for some of the body. */
function handlerOwner(object, type) {
	if (object === undefined || object === null)
		return window;
	return WINDOW_EVENTS.has(type) && $.isNode(object) &&
		object.nodeType === 1 && /^(body|frameset)$/.test(
		object.localName) && object.ownerDocument.defaultView || object;
}

/** Add "on..." properties to an object. */
function defineHandlers(object, types) {
	for (const name of types) {
		const type = OLD_HANDLERS[name] ?? name;
		Object.defineProperty(object, "on" + name, {
			get() {
				return getHandler(handlerOwner(this, type),
					type);
			},
			set(v) {
				const owner = handlerOwner(this, type);
				attributeHandler(owner, type);
				setHandler(owner, type, v);
			},
			enumerable: true, configurable: true
		});
	}
}

/** Make an event class with more fields. */
function eventClass(name, Parent, fields) {
	const names = Object.keys(fields);
	const Class = { [name]: class extends Parent {
		constructor(type, init = undefined) {
			if (arguments.length === 0)
				throw new TypeError(name + " needs a type");
			super(type, init);
			if (init === undefined || init === null)
				return;
			const v = fieldsOf(this) ?? {};
			setFields(this, v);
			for (const f of names)
				v[f] = init[f] === undefined ? fields[f] :
					fieldValue(f, init[f], fields[f]);
		}
		static {
			for (const f of names)
				Object.defineProperty(this.prototype, f, {
					get() {
						return (fieldsOf(this) ??
							fields)[f];
					},
					enumerable: true, configurable: true
				});
		}
	} }[name];
	return Class;
}

/** Convert the value for a field of an event to the kind of its usual one. */
function fieldValue(name, value, usual) {
	switch (typeof usual) {
	case "string":
		return String(value);
	case "boolean":
		return !!value;
	case "number":
		value = +value;
		if (Number.isFinite(value))
			return value;
		if (name === "elapsedTime")
			throw new TypeError(name + " is not a number");
		return 0;
	}
	if (name === "view" && value !== null && value.window !== value)
		throw new TypeError("The view is not a window");
	return value;
}

/** Set the fields of an event again, unless it is on its way. */
function initFields(e, fields) {
	if (e.eventPhase !== 0)
		return;
	for (const f in fields)
		Object.defineProperty(e, f, { value: fields[f],
			configurable: true, enumerable: true });
}

const MODIFIERS = { ctrlKey: false, shiftKey: false, altKey: false,
	metaKey: false };
const UIEvent = eventClass("UIEvent", Event, { view: null, detail: 0 });
const MouseEvent = eventClass("MouseEvent", UIEvent, { screenX: 0, screenY: 0,
	clientX: 0, clientY: 0, button: 0, buttons: 0, relatedTarget: null,
	movementX: 0, movementY: 0, ...MODIFIERS });
const PointerEvent = eventClass("PointerEvent", MouseEvent, { pointerId: 0,
	width: 1, height: 1, pressure: 0, tangentialPressure: 0, tiltX: 0,
	tiltY: 0, twist: 0, pointerType: "", isPrimary: false });
const WheelEvent = eventClass("WheelEvent", MouseEvent, { deltaX: 0,
	deltaY: 0, deltaZ: 0, deltaMode: 0 });
const KeyboardEvent = eventClass("KeyboardEvent", UIEvent, { key: "",
	code: "", location: 0, repeat: false, isComposing: false, charCode: 0,
	keyCode: 0, which: 0, ...MODIFIERS });
const FocusEvent = eventClass("FocusEvent", UIEvent, { relatedTarget: null });
const InputEvent = eventClass("InputEvent", UIEvent, { data: null,
	isComposing: false, inputType: "", dataTransfer: null });
hide(InputEvent.prototype, "getTargetRanges", function getTargetRanges() {
	return this.ranges || [];
});
const CompositionEvent = eventClass("CompositionEvent", UIEvent, { data: "" });
const TouchEvent = eventClass("TouchEvent", UIEvent, { touches: [],
	targetTouches: [], changedTouches: [], ...MODIFIERS });
const CustomEvent = eventClass("CustomEvent", Event, { detail: null });
const ErrorEvent = eventClass("ErrorEvent", Event, { message: "",
	filename: "", lineno: 0, colno: 0, error: undefined });
const MessageEvent = eventClass("MessageEvent", Event, { data: null,
	origin: "", lastEventId: "", source: null, ports: [] });
const ProgressEvent = eventClass("ProgressEvent", Event, {
	lengthComputable: false, loaded: 0, total: 0 });
const PopStateEvent = eventClass("PopStateEvent", Event, { state: null });
const HashChangeEvent = eventClass("HashChangeEvent", Event, { oldURL: "",
	newURL: "" });
const PageTransitionEvent = eventClass("PageTransitionEvent", Event, {
	persisted: false });
const StorageEvent = eventClass("StorageEvent", Event, { key: null,
	oldValue: null, newValue: null, url: "", storageArea: null });
const SubmitEvent = eventClass("SubmitEvent", Event, { submitter: null });
const FormDataEvent = eventClass("FormDataEvent", Event, { formData: null });
const AnimationEvent = eventClass("AnimationEvent", Event, {
	animationName: "", elapsedTime: 0, pseudoElement: "",
	animation: null });
const TransitionEvent = eventClass("TransitionEvent", Event, {
	propertyName: "", elapsedTime: 0, pseudoElement: "",
	animation: null });
const PromiseRejectionEvent = eventClass("PromiseRejectionEvent", Event, {
	promise: null, reason: undefined });
const CloseEvent = eventClass("CloseEvent", Event, { wasClean: false,
	code: 0, reason: "" });
const MediaQueryListEvent = eventClass("MediaQueryListEvent", Event, {
	media: "", matches: false });
const ToggleEvent = eventClass("ToggleEvent", Event, { oldState: "",
	newState: "" });

extend(UIEvent, {
	initUIEvent(type = STATE, bubbles, cancelable, view = null, detail = 0) {
		this.initEvent(type, bubbles, cancelable);
		initFields(this, { view, detail });
	}
});
extend(MouseEvent, {
	get x() { return this.clientX; },
	get y() { return this.clientY; },
	get pageX() { return this.clientX + $.windowSize()[2]; },
	get pageY() { return this.clientY + $.windowSize()[3]; },
	get offsetX() { return eventOffset(this, 0); },
	get offsetY() { return eventOffset(this, 1); },
	get which() { return this.type === "mousemove" ? 0 : this.button + 1; },
	getModifierState(key) { return modifierState(this, key); },
	initMouseEvent(type = STATE, bubbles, cancelable, view = null, detail = 0,
			screenX = 0, screenY = 0, clientX = 0, clientY = 0,
			ctrlKey = false, altKey = false, shiftKey = false,
			metaKey = false, button = 0, relatedTarget = null) {
		this.initEvent(type, bubbles, cancelable);
		initFields(this, { view, detail, screenX, screenY, clientX,
			clientY, ctrlKey, altKey, shiftKey, metaKey, button,
			relatedTarget });
	}
});
extend(KeyboardEvent, {
	getModifierState(key) { return modifierState(this, key); },
	initKeyboardEvent(type = STATE, bubbles, cancelable, view = null, key = "",
			location = 0, ctrlKey = false, altKey = false,
			shiftKey = false, metaKey = false) {
		this.initEvent(type, bubbles, cancelable);
		initFields(this, { view, key, location, ctrlKey, altKey,
			shiftKey, metaKey });
	}
});
extend(CustomEvent, {
	initCustomEvent(type = STATE, bubbles, cancelable, detail = null) {
		this.initEvent(type, bubbles, cancelable);
		initFields(this, { detail });
	}
});
constants(WheelEvent, { DOM_DELTA_PIXEL: 0, DOM_DELTA_LINE: 1,
	DOM_DELTA_PAGE: 2 });
constants(KeyboardEvent, { DOM_KEY_LOCATION_STANDARD: 0,
	DOM_KEY_LOCATION_LEFT: 1, DOM_KEY_LOCATION_RIGHT: 2,
	DOM_KEY_LOCATION_NUMPAD: 3 });

/** Get the place of a mouse event in its target. */
function eventOffset(e, axis) {
	const r = $.isNode(e.target) && e.target.nodeType === 1 ?
		$.rect(e.target) : null;
	const at = axis === 0 ? e.clientX : e.clientY;
	return r === null ? at : at - r[axis] - r[axis === 0 ? 7 : 4];
}

/** Tell if a modifier key was held. */
function modifierState(e, key) {
	return key === "Control" ? e.ctrlKey : key === "Shift" ? e.shiftKey :
		key === "Alt" ? e.altKey : key === "Meta" ? e.metaKey : false;
}

const EVENT_CLASSES = { Event, UIEvent, MouseEvent, PointerEvent, WheelEvent,
	KeyboardEvent, FocusEvent, InputEvent, CompositionEvent, TouchEvent,
	CustomEvent, ErrorEvent, MessageEvent, ProgressEvent, PopStateEvent,
	HashChangeEvent, PageTransitionEvent, StorageEvent, SubmitEvent,
	FormDataEvent, AnimationEvent, TransitionEvent, PromiseRejectionEvent,
	CloseEvent, MediaQueryListEvent, ToggleEvent };
tag(...Object.values(EVENT_CLASSES), EventTarget);
expose({ EventTarget, ...EVENT_CLASSES });
tag(DOMException);
expose({ DOMException });

/** Make and send an event of the browser itself. */
function fire(target, type, init, Class = Event) {
	if (shadowUsed && (Class === UIEvent || Class.prototype instanceof
			UIEvent) && !/^(mouse|pointer)(enter|leave)$/
			.test(type))
		init = { composed: true, ...init };
	return dispatchEvent(target, trustedEvent(new Class(type, init)));
}

let reporting = false;

/** Tell the page about an error that nobody caught. */
function reportError(error, message, filename, lineno, colno) {
	if (message === undefined) {
		message = String(error);
		filename = error && error.fileName || "";
		lineno = error && error.lineNumber || 0;
		colno = error && error.columnNumber || 0;
		$.page("log", message + " (" + filename + ":" + lineno + ")" +
			(error && error.stack ? "\n" + error.stack : ""));
	}
	if (reporting)
		return;
	reporting = true;
	try {
		fire(window, "error", { cancelable: true, message, filename,
			lineno, colno, error }, ErrorEvent);
	} finally {
		reporting = false;
	}
}
handlers.report = reportError;

class AbortSignal extends EventTarget {
	aborted = false;
	reason = undefined;
	throwIfAborted() {
		if (this.aborted)
			throw this.reason;
	}
	static abort(reason) {
		const s = new AbortSignal();
		abortSignal(s, reason);
		return s;
	}
	static timeout(ms) {
		const s = new AbortSignal();
		window.setTimeout(() => abortSignal(s, domError(23)), ms);
		return s;
	}
	static any(signals) {
		const s = new AbortSignal();
		for (const other of signals) {
			if (other.aborted) {
				abortSignal(s, other.reason);
				break;
			}
			other.addEventListener("abort", () =>
				abortSignal(s, other.reason));
		}
		return s;
	}
}
defineHandlers(AbortSignal.prototype, ["abort"]);

/** Set a signal to the aborted state. */
function abortSignal(s, reason) {
	if (s.aborted)
		return;
	s.aborted = true;
	s.reason = reason === undefined ? domError(20) : reason;
	fire(s, "abort");
}

class AbortController {
	signal = new AbortSignal();
	abort(reason) { abortSignal(this.signal, reason); }
}
tag(AbortSignal, AbortController);
expose({ AbortSignal, AbortController });
