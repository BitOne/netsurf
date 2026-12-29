/*
 * This file is part of NetSurf, http://www.netsurf-browser.org/
 *
 * NetSurf is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; version 2 of the License.
 */

/* Workers. A worker has its own global object and runs between the scripts of the
 * page. */

class Worker extends EventTarget {
	#handlers = null;
	#post = null;
	#ended = false;
	#waiting = [];
	constructor(url, options = {}) {
		super();
		const at = new URL(String(url), baseURL()).href;
		if (!readable(at, new Headers()))
			throw domError(18);
		fetch(at).then(r => {
			if (!r.ok)
				throw new TypeError("Cannot load " + at);
			return r.text();
		}).then(text => this.#start(at, text, options || {}), () => {
			if (!this.#ended)
				fire(this, "error", { cancelable: true });
		});
	}
	#start(url, text, options) {
		if (this.#ended)
			return;
		this.#handlers = $.worker();
		const later = f => addTimer(() => {
			if (!this.#ended)
				f();
		}, 0, [], false);
		this.#post = this.#handlers.worker({ url, text, base: baseURL(),
			secure: window.isSecureContext,
			name: String(options.name || ""), module: options.type
			=== "module", readBlob, clone: $.structuredClone,
			message: (data, ports) => later(() => fire(this,
				"message", { data, ports }, MessageEvent)),
			failed: error => later(() => {
				if (fire(this, "error", { ...error, cancelable:
						true }, ErrorEvent))
					fire(window, "error", { ...error,
						cancelable: true }, ErrorEvent);
			}),
			close: () => later(() => this.terminate()) });
		for (const [data, ports] of this.#waiting.splice(0))
			this.#post.message(cloneMessage(data,
				this.#post.clone), ports);
	}
	postMessage(data, options) {
		if (this.#ended)
			return;
		const ports = portsOf(options);
		if (this.#post === null)
			this.#waiting.push([cloneMessage(data,
				$.structuredClone), ports]);
		else
			this.#post.message(cloneMessage(data,
				this.#post.clone), ports);
	}
	terminate() {
		this.#ended = true;
		if (this.#handlers !== null)
			$.endWorker(this.#handlers);
		this.#handlers = null;
	}
}
defineHandlers(Worker.prototype, ["message", "messageerror", "error"]);
tag(Worker);
expose({ Worker });

const PAGE_ONLY = new RegExp("^(HTML|SVG|CSS|Style|Document|Element|Node|" +
	"Attr$|Text$|Comment|Character|CDATA|Processing|Shadow|Range$|" +
	"StaticRange|AbstractRange|Selection|Mutation|Resize|Intersection|" +
	"Window|History|Screen|Storage|Media|Named|Mouse|Keyboard|Pointer|" +
	"Touch|Wheel|Focus|Input|UIEvent|Composition|CustomElement|XML(Ser|Doc)|" +
	"XPath|Tree|Animation|KeyframeEffect|Image$|Option$|Audio$|Location|" +
	"Navigator|DOM(Impl|Token|Parser|String|RectList)|on|inner|outer|" +
	"scroll|page|screen|move|resize|capture|release)");
const PAGE_NAMES = ["window", "document", "top", "parent", "frames",
	"frameElement", "length", "history", "localStorage", "sessionStorage",
	"devicePixelRatio", "visualViewport", "alert", "confirm", "prompt",
	"print", "stop", "focus", "blur", "open", "matchMedia",
	"getComputedStyle", "getSelection", "customElements", "opener",
	"closed", "status", "event", "requestIdleCallback",
	"cancelIdleCallback", "clientInformation", "postMessage", "close",
	"location", "name"];

class WorkerGlobalScope extends EventTarget {
	constructor() { super(); illegal(); }
}
class DedicatedWorkerGlobalScope extends WorkerGlobalScope {}
class WorkerLocation {
	#url;
	constructor(key, url) {
		if (key !== STATE)
			illegal();
		this.#url = new URL(url);
	}
	toString() { return this.#url.href; }
	static {
		for (const name of ["href", "origin", "protocol", "host",
				"hostname", "port", "pathname", "search",
				"hash"])
			Object.defineProperty(this.prototype, name, {
				get() { return this.#url[name]; },
				enumerable: true, configurable: true });
	}
}
tag(WorkerGlobalScope, DedicatedWorkerGlobalScope, WorkerLocation);

/** Load scripts and run them before anything else goes on. */
function importScripts(...urls) {
	for (const u of urls) {
		const url = new URL(String(u), baseURL()).href;
		let text = null;
		send("GET", url, new Headers({ accept: "*/*" }), null,
			(status, at, headers, bytes) => {
				if (status >= 200 && status < 300)
					text = textOf(bytes);
			}, true);
		if (text === null)
			throw domError(19, "Cannot load " + url);
		$.run(text, url);
	}
}

/** Turn this global object into the one of a worker and run its script. */
handlers.worker = link => {
	const names = Object.getOwnPropertyNames(window);
	for (const name of names)
		if (PAGE_ONLY.test(name) || PAGE_NAMES.includes(name))
			Reflect.deleteProperty(window, name);
	const at = new WorkerLocation(STATE, link.url);
	const own = readBlob;
	readBlob = url => {
		const found = own(url) || link.readBlob(url);
		return found && [found[0], new Uint8Array(found[1])];
	};
	baseURL = () => /^(blob|data):/.test(link.url) ? link.base : link.url;
	hide(window, "location", at);
	hide(window, "name", link.name);
	hide(window, "isSecureContext", link.secure);
	hide(window, "importScripts", importScripts);
	hide(window, "postMessage", (data, options) => link.message(
		cloneMessage(data, link.clone), portsOf(options)));
	hide(window, "close", () => link.close());
	defineHandlers(DedicatedWorkerGlobalScope.prototype, ["message",
		"messageerror", "error", "rejectionhandled",
		"unhandledrejection", "languagechange", "online", "offline"]);
	expose({ WorkerGlobalScope, DedicatedWorkerGlobalScope,
		WorkerLocation, WorkerNavigator: Navigator });
	Object.setPrototypeOf(window, DedicatedWorkerGlobalScope.prototype);
	window.addEventListener("error", e => {
		if (!e.defaultPrevented)
			link.failed({ message: e.message, filename: e.filename,
				lineno: e.lineno, colno: e.colno });
	});
	addTimer(() => {
		if (link.module)
			moduleTree(link.url, link.text).then(m =>
				$.moduleRun(m)).catch(reportError);
		else
			$.run(link.text, link.url);
	}, 0, [], false);
	return { clone: $.structuredClone, message: (data, ports) =>
		addTimer(() => fire(window, "message", { data, ports },
			MessageEvent), 0, [], false) };
};
