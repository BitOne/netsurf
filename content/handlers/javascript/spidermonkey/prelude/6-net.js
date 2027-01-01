class URLSearchParams {
	#list = [];
	#changed = null;
	constructor(from = "") {
		if (typeof from === "object" && from !== null) {
			if (typeof from[Symbol.iterator] === "function")
				for (const pair of from) {
					const [n, v] = [...pair];
					this.#list.push([String(n), String(v)]);
				}
			else
				for (const n of Object.keys(from))
					this.#list.push([n, String(from[n])]);
		} else {
			this.#list = URLSearchParams.#parse(String(from)
				.replace(/^\?/, ""));
		}
	}
	static #parse(text) {
		const read = s => {
			s = s.replace(/\+/g, " ");
			try {
				return decodeURIComponent(s);
			} catch {
				return s.replace(/(%[0-9a-f]{2})+/gi, x => {
					try {
						return decodeURIComponent(x);
					} catch {
						return x;
					}
				});
			}
		};
		return text.split("&").filter(Boolean).map(p => {
			const at = p.indexOf("=");
			return at < 0 ? [read(p), ""] : [read(p.slice(0, at)),
				read(p.slice(at + 1))];
		});
	}
	#save() {
		if (this.#changed !== null)
			this.#changed(this.toString());
	}
	static link(params, text, changed) {
		params.#list = URLSearchParams.#parse(text);
		params.#changed = changed;
	}
	get size() { return this.#list.length; }
	append(n, v) {
		this.#list.push([String(n), String(v)]);
		this.#save();
	}
	delete(n, v) {
		this.#list = this.#list.filter(p => p[0] !== String(n) ||
			(v !== undefined && p[1] !== String(v)));
		this.#save();
	}
	get(n) {
		const p = this.#list.find(x => x[0] === String(n));
		return p ? p[1] : null;
	}
	getAll(n) {
		return this.#list.filter(p => p[0] === String(n))
			.map(p => p[1]);
	}
	has(n, v) {
		return this.#list.some(p => p[0] === String(n) &&
			(v === undefined || p[1] === String(v)));
	}
	set(n, v) {
		const p = this.#list.find(x => x[0] === String(n));
		if (p === undefined)
			return this.append(n, v);
		p[1] = String(v);
		this.#list = this.#list.filter(x => x === p ||
			x[0] !== p[0]);
		this.#save();
	}
	sort() {
		this.#list.sort((a, b) => a[0] < b[0] ? -1 : a[0] > b[0] ? 1 :
			0);
		this.#save();
	}
	forEach(callback, self) {
		for (const [n, v] of this.#list.slice())
			callback.call(self, v, n, this);
	}
	keys() { return this.#list.map(p => p[0]).values(); }
	values() { return this.#list.map(p => p[1]).values(); }
	entries() { return this.#list.map(p => p.slice()).values(); }
	[Symbol.iterator]() { return this.entries(); }
	toString() {
		const write = s => encodeURIComponent(s).replace(/%20/g, "+")
			.replace(/[!'()~]/g, c => "%" + c.charCodeAt(0)
			.toString(16).toUpperCase());
		return this.#list.map(p => write(p[0]) + "=" + write(p[1]))
			.join("&");
	}
}
const linkParams = URLSearchParams.link;
delete URLSearchParams.link;

const PORTS = { "http:": "80", "https:": "443", "ftp:": "21", "ws:": "80",
	"wss:": "443" };
const blobs = new Map();

/** Get the type and bytes of a blob address. Workers replace this. */
let readBlob = url => {
	const blob = blobs.get(url);
	return blob instanceof Blob ? [blob.type, blobBytes(blob)] : null;
};

class URL {
	#parts;
	#params = null;
	constructor(url, base) {
		if (base !== undefined)
			base = new URL(base).href;
		this.#parts = URL.#parse(String(url).trim(), base);
	}
	static #parse(url, base) {
		if (base === undefined && !/^[a-z][a-z0-9+.-]*:/i.test(url))
			throw new TypeError("Invalid URL: " + url);
		const special = /^(https?|ftp|wss?):/i;
		const own = /^([a-z][a-z0-9+.-]*:)/i.exec(url);
		if (own !== null && !special.test(url) &&
				!/^file:/i.test(url)) {
			const m = /^([^:]+:)([^?#]*)(\?[^#]*)?(#.*)?$/s
				.exec(url);
			return { protocol: m[1].toLowerCase(), username: "",
				password: "", hostname: "", port: "",
				pathname: m[2], search: m[3] === "?" ? "" :
				m[3] || "", hash: m[4] === "#" ? "" : m[4] ||
				"", opaque: true };
		}
		const full = $.page("join", url.replace(/[\t\r\n]/g, ""),
			base || "about:blank");
		const m = /^([a-z][a-z0-9+.-]*:)\/\/(?:([^:@\/?#]*)(?::([^@\/?#]*))?@)?(\[[^\]]*\]|[^:\/?#]*)(?::(\d*))?([^?#]*)(\?[^#]*)?(#.*)?$/si
			.exec(full || "");
		if (m === null || (m[4] === "" && !/^file:/i.test(m[1]))) {
			if (full !== null && base !== undefined &&
					!special.test(full))
				return URL.#parse(full, undefined);
			throw new TypeError("Invalid URL: " + url);
		}
		const protocol = m[1].toLowerCase();
		const clean = s => s.replace(/[\s"<>`{}\x80-\uffff]+/g,
			encodeURI);
		return { protocol, username: m[2] || "", password: m[3] || "",
			hostname: m[4].toLowerCase(), port: m[5] ===
			PORTS[protocol] ? "" : m[5] || "", pathname:
			clean(m[6] || "/"), search: !m[7] || m[7] === "?" ?
			"" : clean(m[7]).replace(/'/g, "%27"), hash: !m[8] ||
			m[8] === "#" ? "" : clean(m[8]) };
	}
	get href() {
		const p = this.#parts;
		if (p.opaque)
			return p.protocol + p.pathname + p.search + p.hash;
		const user = p.username === "" ? "" : p.username +
			(p.password === "" ? "" : ":" + p.password) + "@";
		return p.protocol + "//" + user + this.host + p.pathname +
			p.search + p.hash;
	}
	set href(v) { this.#parts = URL.#parse(String(v)); this.#link(); }
	get origin() {
		const p = this.#parts;
		if (p.protocol === "blob:")
			return new URL(p.pathname).origin;
		return PORTS[p.protocol] ? p.protocol + "//" + this.host :
			"null";
	}
	get protocol() { return this.#parts.protocol; }
	set protocol(v) {
		this.#parts.protocol = String(v).replace(/:.*$/, "")
			.toLowerCase() + ":";
	}
	get username() { return this.#parts.username; }
	set username(v) { this.#parts.username = encodeURIComponent(v); }
	get password() { return this.#parts.password; }
	set password(v) { this.#parts.password = encodeURIComponent(v); }
	get host() {
		const p = this.#parts;
		return p.hostname + (p.port === "" ? "" : ":" + p.port);
	}
	set host(v) {
		const m = /^(\[[^\]]*\]|[^:\/?#]*)(?::(\d+))?/.exec(v);
		this.#parts.hostname = m[1];
		if (m[2] !== undefined)
			this.port = m[2];
	}
	get hostname() { return this.#parts.hostname; }
	set hostname(v) { this.#parts.hostname = String(v); }
	get port() { return this.#parts.port; }
	set port(v) {
		v = String(v);
		this.#parts.port = v === PORTS[this.#parts.protocol] ? "" : v;
	}
	get pathname() { return this.#parts.pathname; }
	set pathname(v) {
		v = encodeURI(String(v)).replace(/%25/g, "%")
			.replace(/\?/g, "%3F").replace(/#/g, "%23");
		this.#parts.pathname = v.startsWith("/") ? v : "/" + v;
	}
	get search() { return this.#parts.search; }
	set search(v) {
		v = String(v).replace(/^\?/, "").replace(/#/g, "%23");
		this.#parts.search = v === "" ? "" : "?" +
			v.replace(/[\s"<>\x80-\uffff]+/g, encodeURI);
		this.#link();
	}
	get searchParams() {
		if (this.#params === null) {
			this.#params = new URLSearchParams();
			this.#link();
		}
		return this.#params;
	}
	#link() {
		if (this.#params !== null)
			linkParams(this.#params, this.#parts.search.slice(1),
				text => {
				this.#parts.search = text === "" ? "" :
					"?" + text;
			});
	}
	get hash() { return this.#parts.hash; }
	set hash(v) {
		v = String(v).replace(/^#/, "");
		this.#parts.hash = v === "" ? "" : "#" +
			v.replace(/[\s"<>`\x80-\uffff]+/g, encodeURI);
	}
	toString() { return this.href; }
	toJSON() { return this.href; }
	static canParse(url, base) {
		try {
			return !!new URL(url, base);
		} catch {
			return false;
		}
	}
	static parse(url, base) {
		try {
			return new URL(url, base);
		} catch {
			return null;
		}
	}
	static createObjectURL(blob) {
		const url = "blob:" + window.location.origin + "/" +
			crypto.randomUUID();
		blobs.set(url, blob);
		if (blob instanceof MediaSource)
			return url;
		if (blob.type.startsWith("image/") && document !== null)
			$.nameBlob(document.documentElement, url,
				`data:${blob.type};base64,` +
				window.btoa(binaryOf(blobBytes(blob))));
		return url;
	}
	static revokeObjectURL(url) { blobs.delete(url); }
}

/** Get the bytes of a value as a Uint8Array. */
function bytesOf(v) {
	if (v instanceof ArrayBuffer)
		return new Uint8Array(v);
	if (ArrayBuffer.isView(v))
		return new Uint8Array(v.buffer, v.byteOffset, v.byteLength);
	return new Uint8Array($.encode(String(v)));
}

/** Join pieces of bytes. */
function joinBytes(parts) {
	const out = new Uint8Array(parts.reduce((n, p) => n + p.length, 0));
	let at = 0;
	for (const p of parts) {
		out.set(p, at);
		at += p.length;
	}
	return out;
}

/** Turn UTF-8 bytes into text. */
function textOf(bytes) {
	const skip = bytes[0] === 0xef && bytes[1] === 0xbb &&
		bytes[2] === 0xbf ? 3 : 0;
	return $.decode(bytes.buffer, bytes.byteOffset + skip,
		bytes.byteLength - skip);
}

class Blob {
	#bytes;
	#type;
	constructor(parts = [], options = {}) {
		this.#bytes = joinBytes([...parts].map(p => p instanceof Blob ?
			p.#bytes : bytesOf(p)));
		this.#type = String(options.type || "").toLowerCase();
	}
	get size() { return this.#bytes.length; }
	get type() { return this.#type; }
	slice(from, to, type = "") {
		return new Blob([this.#bytes.slice(from, to)], { type });
	}
	arrayBuffer() { return Promise.resolve(this.#bytes.slice().buffer); }
	bytes() { return Promise.resolve(this.#bytes.slice()); }
	text() { return Promise.resolve(textOf(this.#bytes)); }
	static read(blob) { return blob.#bytes; }
}
const blobBytes = Blob.read;
delete Blob.read;
class File extends Blob {
	constructor(parts, name, options = {}) {
		super(parts, options);
		hide(this, "name", String(name));
		hide(this, "lastModified", options.lastModified || Date.now());
	}
}

class FileReader extends EventTarget {
	readyState = 0;
	result = null;
	error = null;
	#read(blob, make) {
		this.readyState = 1;
		window.setTimeout(() => {
			this.result = make(blobBytes(blob));
			this.readyState = 2;
			fire(this, "load", {}, ProgressEvent);
			fire(this, "loadend", {}, ProgressEvent);
		}, 0);
	}
	readAsText(blob) { this.#read(blob, textOf); }
	readAsArrayBuffer(blob) { this.#read(blob, b => b.slice().buffer); }
	readAsDataURL(blob) {
		this.#read(blob, b => "data:" + (blob.type ||
			"application/octet-stream") + ";base64," +
			window.btoa(binaryOf(b)));
	}
	readAsBinaryString(blob) { this.#read(blob, binaryOf); }
	abort() {}
}
constants(FileReader, { EMPTY: 0, LOADING: 1, DONE: 2 });
defineHandlers(FileReader.prototype, ["loadstart", "progress", "load", "abort",
	"error", "loadend"]);

/** Turn bytes into a string with one character for each. */
function binaryOf(bytes) {
	let out = "";
	for (let i = 0; i < bytes.length; i += 8192)
		out += String.fromCharCode.apply(null,
			bytes.subarray(i, i + 8192));
	return out;
}

class FormData {
	#list = [];
	constructor(form, submitter = null) {
		if (form !== undefined)
			this.#list = formEntries(form, submitter);
	}
	append(n, v, file) { this.#list.push([String(n), FormData.#value(v,
		file)]); }
	static #value(v, file) {
		return v instanceof File && file === undefined ? v :
			v instanceof Blob ? new File([v], file || "blob",
			{ type: v.type }) : String(v);
	}
	delete(n) { this.#list = this.#list.filter(p => p[0] !== String(n)); }
	get(n) {
		const p = this.#list.find(x => x[0] === String(n));
		return p ? p[1] : null;
	}
	getAll(n) {
		return this.#list.filter(p => p[0] === String(n))
			.map(p => p[1]);
	}
	has(n) { return this.#list.some(p => p[0] === String(n)); }
	set(n, v, file) {
		const p = this.#list.find(x => x[0] === String(n));
		if (p === undefined)
			return this.append(n, v, file);
		p[1] = FormData.#value(v, file);
		this.#list = this.#list.filter(x => x === p || x[0] !== p[0]);
	}
	forEach(callback, self) {
		for (const [n, v] of this.#list.slice())
			callback.call(self, v, n, this);
	}
	keys() { return this.#list.map(p => p[0]).values(); }
	values() { return this.#list.map(p => p[1]).values(); }
	entries() { return this.#list.map(p => p.slice()).values(); }
	[Symbol.iterator]() { return this.entries(); }
}

class Headers {
	#map = new Map();
	constructor(from) {
		if (from === undefined || from === null)
			return;
		const pairs = typeof from[Symbol.iterator] === "function" ?
			from : Object.entries(from);
		for (const [n, v] of pairs)
			this.append(n, v);
	}
	static #name(n) {
		n = String(n).toLowerCase();
		if (!/^[!#$%&'*+.^_`|~\w-]+$/.test(n))
			throw new TypeError("Invalid header name");
		return n;
	}
	append(n, v) {
		n = Headers.#name(n);
		v = String(v).trim();
		this.#map.set(n, this.#map.has(n) ? this.#map.get(n) + ", " +
			v : v);
	}
	delete(n) { this.#map.delete(Headers.#name(n)); }
	get(n) {
		const v = this.#map.get(Headers.#name(n));
		return v === undefined ? null : v;
	}
	has(n) { return this.#map.has(Headers.#name(n)); }
	set(n, v) { this.#map.set(Headers.#name(n), String(v).trim()); }
	getSetCookie() { return []; }
	forEach(callback, self) {
		for (const [n, v] of this)
			callback.call(self, v, n, this);
	}
	entries() { return [...this.#map].sort((a, b) => a[0] < b[0] ? -1 : 1)
		.values(); }
	keys() { return [...this.entries()].map(p => p[0]).values(); }
	values() { return [...this.entries()].map(p => p[1]).values(); }
	[Symbol.iterator]() { return this.entries(); }
}

/** Read the header lines of an answer. */
function parseHeaders(text) {
	const h = new Headers();
	for (const line of text.split(/\r?\n/)) {
		const at = line.indexOf(":");
		if (at > 0 && /^[!#$%&'*+.^_`|~\w-]+$/.test(line.slice(0, at)))
			h.append(line.slice(0, at), line.slice(at + 1));
	}
	return h;
}

/** Keep a stream as it is and turn all other data into bytes. */
function bodyData(data) {
	return data instanceof ReadableStream ? data : bytesOf(data);
}

/** Write what is sent as text, or as digits if it can not be a text. */
function wireBody(data) {
	if (data === null || typeof data === "string" || data.every(b =>
			b > 1 && b < 128))
		return data === null || typeof data === "string" ? data :
			textOf(data);
	return "\x01" + Array.from(data, b => b.toString(16).padStart(2, "0"))
		.join("");
}

/** Turn what a page wants to send into text or bytes and a type. */
function requestBody(body) {
	if (body === null || body === undefined)
		return [null, null];
	if (body instanceof ReadableStream)
		return [body, null];
	if (typeof body === "string")
		return [body, "text/plain;charset=UTF-8"];
	if (body instanceof URLSearchParams)
		return [String(body),
			"application/x-www-form-urlencoded;charset=UTF-8"];
	if (body instanceof Blob)
		return [blobBytes(body), body.type || null];
	if (body instanceof ArrayBuffer || ArrayBuffer.isView(body))
		return [bytesOf(body).slice(), null];
	if (body instanceof FormData) {
		const mark = "----form" + crypto.randomUUID();
		const parts = [];
		let out = "";
		for (const [n, v] of body) {
			out += "--" + mark + "\r\nContent-Disposition: " +
				'form-data; name="' + n.replace(/"/g, "%22") +
				'"';
			if (v instanceof File) {
				out += '; filename="' + v.name + '"\r\n' +
					"Content-Type: " + (v.type ||
					"application/octet-stream") +
					"\r\n\r\n";
				parts.push(bytesOf(out), blobBytes(v));
				out = "";
			} else {
				out += "\r\n\r\n" + v;
			}
			out += "\r\n";
		}
		parts.push(bytesOf(out + "--" + mark + "--\r\n"));
		return [joinBytes(parts),
			"multipart/form-data; boundary=" + mark];
	}
	if ($.isNode(body))
		return [new XMLSerializer().serializeToString(body),
			"application/xml;charset=UTF-8"];
	return [String(body), "text/plain;charset=UTF-8"];
}

/** Read a data: address. */
function readDataURL(url) {
	const m = /^data:([^,]*?)(;base64)?,(.*)$/is.exec(url);
	if (m === null)
		return null;
	const raw = m[3].replace(/%([0-9a-f]{2})/gi, (_, h) =>
		String.fromCharCode(parseInt(h, 16)));
	const text = m[2] ? window.atob(raw) : raw;
	return [m[1] || "text/plain;charset=US-ASCII",
		Uint8Array.from(text, c => c.charCodeAt(0) & 255)];
}

/** Send a request and call back with status, address, headers and bytes. */
function send(method, url, headers, body, done, sync) {
	let local = null;
	if (url.startsWith("blob:")) {
		local = readBlob(url);
	} else if (url.startsWith("data:")) {
		local = readDataURL(url);
	} else {
		const lines = [...headers].map(([n, v]) => n + ": " + v)
			.join("\n");
		return $.send(method, url, lines, wireBody(body), (status, at, text,
				buffer) => done(status, at, parseHeaders(text),
				new Uint8Array(buffer)), !!sync);
	}
	const answer = () => local === null ? done(0, url, new Headers(),
		new Uint8Array()) : done(200, url, new Headers({
		"content-type": local[0] }), local[1]);
	if (sync)
		answer();
	else
		window.setTimeout(answer, 0);
	return null;
}

/** Tell if a script may read what an address gives. */
function readable(url, headers) {
	if (/^(data|blob):/.test(url))
		return true;
	const own = window.location.origin;
	if ($.isApp() || new URL(url).origin === own)
		return true;
	const allowed = headers.get("access-control-allow-origin");
	return allowed === "*" || allowed === own;
}

const FORBIDDEN = /^(accept-(charset|encoding)|connection|content-length|cookie2?|date|expect|host|keep-alive|origin|referer|te|trailer|transfer-encoding|upgrade|via|proxy-.*|sec-.*)$/i;

/** Members of objects that hold data from the network. */
class Body {
	#bytes;
	#stream = null;
	#used = false;
	constructor(data) {
		this.#bytes = data;
		if (data instanceof ReadableStream)
			this.#stream = data;
	}
	get bodyUsed() {
		return this.#used || (this.#stream !== null &&
			streamUsed(this.#stream));
	}
	get body() {
		if (this.#stream === null && this.#bytes !== null)
			this.#stream = streamOfBytes(this.#used ?
				new Uint8Array() : this.#bytes);
		return this.#stream;
	}
	#take() {
		if (this.bodyUsed || (this.#stream !== null &&
				this.#stream.locked))
			return Promise.reject(new TypeError(
				"Body was already read"));
		this.#used = this.#bytes !== null;
		if (this.#stream !== null)
			return readStream(this.#stream);
		return Promise.resolve(this.#bytes || new Uint8Array());
	}
	arrayBuffer() { return this.#take().then(b => b.slice().buffer); }
	bytes() { return this.#take().then(b => b.slice()); }
	text() { return this.#take().then(textOf); }
	json() { return this.text().then(JSON.parse); }
	blob() {
		return this.#take().then(b => new Blob([b], {
			type: this.headers.get("content-type") || "" }));
	}
	formData() {
		return this.text().then(t => {
			const f = new FormData();
			for (const [n, v] of new URLSearchParams(t))
				f.append(n, v);
			return f;
		});
	}
	static raw(body) {
		if (body.#stream !== body.#bytes || body.#bytes === null)
			return body.#bytes;
		const [mine, other] = body.#stream.tee();
		body.#stream = body.#bytes = mine;
		return other;
	}
}
const rawBody = Body.raw;

class Request extends Body {
	constructor(from, init = {}) {
		const old = from instanceof Request ? from : null;
		const [text, type] = requestBody(init.body);
		super(text !== null ? bodyData(text) : old ? rawBody(old) :
			null);
		const headers = new Headers(init.headers ||
			(old ? old.headers : undefined));
		if (type !== null && !headers.has("content-type"))
			headers.set("content-type", type);
		const method = String(init.method || (old ? old.method :
			"GET"));
		Object.assign(this, { headers, method: /^(get|post|put|delete|head|options)$/i
			.test(method) ? method.toUpperCase() : method,
			url: old ? old.url : new URL(from, baseURL())
			.href, signal: init.signal || (old ? old.signal :
			new AbortSignal()), credentials: init.credentials ||
			"same-origin", mode: init.mode || "cors", cache:
			init.cache || "default", redirect: init.redirect ||
			"follow", referrer: "about:client", integrity: "",
			keepalive: false, destination: "" });
		if (text !== null && /^(GET|HEAD)$/.test(this.method))
			throw new TypeError("This method has no body");
	}
	clone() { return new Request(this); }
}
class Response extends Body {
	constructor(body = null, init = {}) {
		const [text, type] = body instanceof Uint8Array ? [body, null] :
			requestBody(body);
		super(text === null ? null : bodyData(text));
		const status = init.status === undefined ? 200 : init.status;
		const headers = new Headers(init.headers);
		if (type !== null && !headers.has("content-type"))
			headers.set("content-type", type);
		Object.assign(this, { status, statusText: init.statusText || "",
			headers, ok: status >= 200 && status < 300, url:
			init.url || "", redirected: !!init.redirected, type:
			init.type || "default" });
	}
	clone() {
		return new Response(rawBody(this), { status: this.status,
			statusText: this.statusText, headers: this.headers,
			url: this.url, redirected: this.redirected,
			type: this.type });
	}
	static json(v, init = {}) {
		const r = new Response(JSON.stringify(v), init);
		r.headers.set("content-type", "application/json");
		return r;
	}
	static error() {
		return Object.assign(new Response(), { status: 0, ok: false,
			type: "error" });
	}
	static redirect(url, status = 302) {
		return new Response(null, { status, headers: { location:
			url } });
	}
}
delete Body.raw;

/** Set the headers that tell a server which page sends a request. */
function nameSender(method, url, headers) {
	if ($.isApp())
		return;
	const page = window.location, there = new URL(url);
	const own = there.origin === page.origin;
	if (!own || !/^(GET|HEAD)$/.test(method))
		headers.set("origin", page.origin);
	if (/^http/.test(page.protocol) && (page.protocol === "http:" ||
			there.protocol === "https:"))
		headers.set("referer", own ? page.href.split("#")[0] :
			page.origin + "/");
}

/** Load something. */
function fetch(from, init) {
	return new Promise((resolve, reject) => {
		const r = new Request(from, init);
		if (r.signal.aborted)
			return reject(r.signal.reason);
		const headers = new Headers([...r.headers].filter(h =>
			!FORBIDDEN.test(h[0])));
		if (!headers.has("accept"))
			headers.set("accept", "*/*");
		nameSender(r.method, r.url, headers);
		let id = null;
		const start = bytes => send(r.method, r.url, headers, bytes,
				(status, url, h, data) => {
			const open = readable(url, h);
			if (status === 0 || (r.mode !== "no-cors" && !open))
				return reject(new TypeError(
					"NetworkError: " + r.url));
			if (!open)
				return resolve(Object.assign(new Response(),
					{ status: 0, ok: false, type:
					"opaque" }));
			resolve(new Response(/^(204|205|304)$/.test(status) ?
				null : data, { status, headers: h, url,
				redirected: url !== r.url, type: "basic" }));
		});
		const data = rawBody(r);
		if (data instanceof ReadableStream)
			readStream(data).then(b => {
				if (!r.signal.aborted)
					id = start(b);
			}).catch(reject);
		else
			id = start(data);
		r.signal.addEventListener("abort", () => {
			if (id !== null)
				$.abort(id);
			reject(r.signal.reason);
		});
	});
}

class XMLHttpRequestEventTarget extends EventTarget {}
class XMLHttpRequestUpload extends XMLHttpRequestEventTarget {}
const XHR_EVENTS = ["loadstart", "progress", "abort", "error", "load",
	"timeout", "loadend"];
defineHandlers(XMLHttpRequestEventTarget.prototype, XHR_EVENTS);

class XMLHttpRequest extends XMLHttpRequestEventTarget {
	#state = 0;
	#method = "GET";
	#url = "";
	#async = true;
	#headers = new Headers();
	#status = 0;
	#answer = new Headers();
	#bytes = null;
	#at = "";
	#id = null;
	#sent = false;
	#type = "";
	#mime = null;
	#cache = undefined;
	#timer = 0;
	upload = new XMLHttpRequestUpload();
	timeout = 0;
	withCredentials = false;
	get readyState() { return this.#state; }
	get status() { return this.#status; }
	get statusText() {
		return { 200: "OK", 201: "Created", 204: "No Content",
			304: "Not Modified", 400: "Bad Request",
			401: "Unauthorized", 403: "Forbidden",
			404: "Not Found", 500: "Internal Server Error" }[
			this.#status] || "";
	}
	get responseURL() { return this.#at; }
	get responseType() { return this.#type; }
	set responseType(v) { this.#type = String(v); }
	get responseText() {
		if (this.#type !== "" && this.#type !== "text")
			throw domError(11);
		return this.#bytes === null ? "" : textOf(this.#bytes);
	}
	get responseXML() {
		if (this.#state !== 4 || this.#bytes === null)
			return null;
		const type = this.#mime || this.#answer.get("content-type") ||
			"";
		if (!/xml/.test(type))
			return null;
		if (this.#cache === undefined)
			this.#cache = new DOMParser().parseFromString(
				textOf(this.#bytes), "application/xml");
		return this.#cache;
	}
	get response() {
		if (this.#type === "" || this.#type === "text")
			return this.responseText;
		if (this.#state !== 4 || this.#bytes === null)
			return null;
		if (this.#cache !== undefined)
			return this.#cache;
		const b = this.#bytes;
		switch (this.#type) {
		case "json":
			try {
				this.#cache = JSON.parse(textOf(b));
			} catch {
				this.#cache = null;
			}
			break;
		case "arraybuffer":
			this.#cache = b.slice().buffer;
			break;
		case "blob":
			this.#cache = new Blob([b], { type: this.#answer
				.get("content-type") || "" });
			break;
		case "document":
			this.#cache = new DOMParser().parseFromString(
				textOf(b), /xml/.test(this.#answer.get(
				"content-type")) ? "application/xml" :
				"text/html");
			break;
		default:
			return null;
		}
		return this.#cache;
	}
	#set(state) {
		this.#state = state;
		fire(this, "readystatechange");
	}
	open(method, url, async = true) {
		this.abort();
		this.#method = String(method).toUpperCase();
		this.#url = new URL(url, baseURL()).href;
		this.#async = !!async;
		this.#headers = new Headers();
		this.#answer = new Headers();
		this.#bytes = null;
		this.#cache = undefined;
		this.#status = 0;
		this.#sent = false;
		this.#set(1);
	}
	setRequestHeader(n, v) {
		if (this.#state !== 1 || this.#sent)
			throw domError(11);
		if (!FORBIDDEN.test(n))
			this.#headers.append(n, v);
	}
	overrideMimeType(type) { this.#mime = String(type); }
	getResponseHeader(n) { return this.#answer.get(n); }
	getAllResponseHeaders() {
		return [...this.#answer].map(([n, v]) => n + ": " + v +
			"\r\n").join("");
	}
	send(body = null) {
		if (this.#state !== 1 || this.#sent)
			throw domError(11);
		const [data, type] = /^(GET|HEAD)$/.test(this.#method) ?
			[null, null] : requestBody(body instanceof
			ReadableStream ? String(body) : body);
		if (type !== null && !this.#headers.has("content-type"))
			this.#headers.set("content-type", type);
		if (!this.#headers.has("accept"))
			this.#headers.set("accept", "*/*");
		nameSender(this.#method, this.#url, this.#headers);
		this.#sent = true;
		if (this.#async)
			fire(this, "loadstart", {}, ProgressEvent);
		if (this.timeout > 0)
			this.#timer = window.setTimeout(() => {
				this.#stop("timeout");
			}, this.timeout);
		this.#id = send(this.#method, this.#url, this.#headers, data,
			(status, url, headers, bytes) => this.#done(status,
			url, headers, bytes), !this.#async);
		if (!this.#async && this.#status === 0)
			throw domError(19);
	}
	#done(status, url, headers, bytes) {
		this.#id = null;
		window.clearTimeout(this.#timer);
		if (status === 0 || !readable(url, headers))
			return this.#stop("error");
		this.#status = status;
		this.#at = url;
		this.#answer = headers;
		if (this.#async) {
			this.#set(2);
			this.#bytes = bytes;
			this.#set(3);
		}
		this.#bytes = bytes;
		this.#sent = false;
		this.#set(4);
		const size = { loaded: bytes.length, total: bytes.length,
			lengthComputable: true };
		if (this.#async)
			fire(this, "progress", size, ProgressEvent);
		fire(this, "load", size, ProgressEvent);
		fire(this, "loadend", size, ProgressEvent);
	}
	#stop(event) {
		if (this.#id !== null)
			$.abort(this.#id);
		this.#id = null;
		window.clearTimeout(this.#timer);
		this.#status = 0;
		this.#bytes = null;
		this.#answer = new Headers();
		this.#sent = false;
		this.#set(4);
		fire(this, event, {}, ProgressEvent);
		fire(this, "loadend", {}, ProgressEvent);
	}
	abort() {
		if (this.#sent)
			this.#stop("abort");
		this.#state = 0;
	}
}
constants(XMLHttpRequest, { UNSENT: 0, OPENED: 1, HEADERS_RECEIVED: 2,
	LOADING: 3, DONE: 4 });
defineHandlers(XMLHttpRequest.prototype, ["readystatechange"]);

class DOMParser {
	parseFromString(text, type) {
		const xml = type !== "text/html";
		if (xml && !/^(text|application)\/(xml|xhtml\+xml)$|^image\/svg\+xml$/
				.test(type))
			throw new TypeError("Unknown type");
		let doc = $.parse(String(text), xml);
		if (doc === null) {
			doc = $.newDocument();
			makeXML(doc, type);
			doc.appendChild(doc.createElementNS(
				"http://www.mozilla.org/newlayout/xml/" +
				"parsererror.xml", "parsererror"));
		} else if (xml) {
			makeXML(doc, type);
		}
		return doc;
	}
}
class XMLSerializer {
	serializeToString(n) {
		const out = [];
		serialize(n, n.nodeType !== 9 || !isHTML(n), out);
		return out.join("");
	}
}

class TextEncoder {
	get encoding() { return "utf-8"; }
	encode(text = "") { return new Uint8Array($.encode(String(text))); }
	encodeInto(text, to) {
		let read = 0, written = 0;
		for (const c of String(text)) {
			const b = new Uint8Array($.encode(c));
			if (written + b.length > to.length)
				break;
			to.set(b, written);
			written += b.length;
			read += c.length;
		}
		return { read, written };
	}
}
class TextDecoder {
	#label;
	#rest = new Uint8Array();
	#keep;
	constructor(label = "utf-8", options = {}) {
		this.#label = String(label).trim().toLowerCase();
		this.#keep = !!options.ignoreBOM;
		hide(this, "fatal", !!options.fatal);
		if (!/^(utf-?8|latin1|iso-8859-1|ascii|us-ascii|windows-1252|utf-16(le)?|unicode-1-1-utf-8)$/
				.test(this.#label))
			throw new RangeError("Unknown encoding");
	}
	get encoding() {
		return /^(utf-?8|unicode-1-1-utf-8)$/.test(this.#label) ?
			"utf-8" : /^utf-16/.test(this.#label) ? "utf-16le" :
			"windows-1252";
	}
	get ignoreBOM() { return this.#keep; }
	decode(data, options = {}) {
		let b = joinBytes([this.#rest, data === undefined ?
			new Uint8Array() : bytesOf(data)]);
		this.#rest = new Uint8Array();
		if (this.encoding === "windows-1252")
			return binaryOf(b);
		if (this.encoding === "utf-16le") {
			const even = b.length & ~1;
			let out = "";
			for (let i = 0; i < even; i += 2)
				out += String.fromCharCode(b[i] |
					b[i + 1] << 8);
			return out;
		}
		if (options.stream) {
			let cut = b.length;
			for (let i = 1; i <= 3 && i <= b.length; i++) {
				const c = b[b.length - i];
				if (c >= 0xc0) {
					const need = c >= 0xf0 ? 4 : c >= 0xe0 ?
						3 : 2;
					if (need > i)
						cut = b.length - i;
					break;
				}
				if (c < 0x80)
					break;
			}
			this.#rest = b.slice(cut);
			b = b.slice(0, cut);
		}
		const text = this.#keep ? $.decode(b.buffer, 0, b.length) :
			textOf(b);
		if (this.fatal && text.includes("\ufffd") &&
				!binaryOf(b).includes("\xef\xbf\xbd"))
			throw new TypeError("Invalid text");
		return text;
	}
}

const crypto = {
	getRandomValues(view) {
		if (view.byteLength > 65536)
			throw domError(22);
		bytesOf(view).set(new Uint8Array($.random(view.byteLength)));
		return view;
	},
	randomUUID() {
		const b = new Uint8Array($.random(16));
		b[6] = b[6] & 15 | 64;
		b[8] = b[8] & 63 | 128;
		const h = Array.from(b, x => x.toString(16).padStart(2, "0"))
			.join("");
		return [h.slice(0, 8), h.slice(8, 12), h.slice(12, 16),
			h.slice(16, 20), h.slice(20)].join("-");
	}
};

const NET_CLASSES = { URLSearchParams, URL, Blob, File, FileReader, FormData,
	Headers, Request, Response, XMLHttpRequestEventTarget,
	XMLHttpRequestUpload, XMLHttpRequest, DOMParser, XMLSerializer,
	TextEncoder, TextDecoder };
tag(...Object.values(NET_CLASSES));
expose({ ...NET_CLASSES, fetch, crypto, webkitURL: URL });
