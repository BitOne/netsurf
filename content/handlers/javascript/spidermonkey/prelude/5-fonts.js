/* Fonts for scripts. An added font is a rule in a sheet of the document. */

const FONT_NAMES = { style: "font-style", weight: "font-weight",
	stretch: "font-stretch", unicodeRange: "unicode-range",
	variant: "font-variant", featureSettings: "font-feature-settings",
	variationSettings: "font-variation-settings",
	display: "font-display", ascentOverride: "ascent-override",
	descentOverride: "descent-override",
	lineGapOverride: "line-gap-override", sizeAdjust: "size-adjust" };
const FONT_VALUES = { style: "normal", weight: "normal", stretch: "normal",
	unicodeRange: "U+0-10FFFF", variant: "normal",
	featureSettings: "normal", variationSettings: "normal",
	display: "auto", ascentOverride: "normal", descentOverride: "normal",
	lineGapOverride: "normal", sizeAdjust: "100%" };
const PERCENTAGE = /^\+?(\d+(\.\d+)?|\.\d+)%$/;
const FONT_CHECKS = {
	style: /^(auto|normal|italic|oblique(\s+-?[\d.]+(deg|rad|grad|turn)){0,2})$/i,
	weight: /^(auto|((normal|bold|\+?(\d+(\.\d+)?|\.\d+))(\s+|$)){1,2})$/i,
	stretch: /^(auto|((ultra-|extra-|semi-)?(condensed|expanded)|normal|[\d.]+%)(\s+|$)){1,2}$/i,
	unicodeRange: /^(\s*u\+([0-9a-f]{1,6}(-[0-9a-f]{1,6})?|[0-9a-f]{0,5}\?{1,6})\s*(,(?!\s*$)|$))+$/i,
	display: /^(auto|block|swap|fallback|optional)$/i,
	variationSettings: /^(normal|(\s*(["'])[ -~]{4}\3\s+[-+\d.]+\s*(,(?!\s*$)|$))+)$/,
	featureSettings: /^(normal|(\s*(["'])[ -~]{4}\3(\s+(\d+|on|off))?\s*(,(?!\s*$)|$))+)$/i
};
const FONT_URL = /^url\(\s*("(?:[^"\\]|\\[^])*"|'(?:[^'\\]|\\[^])*'|[^"'()\s]+)\s*\)(?:\s*format\(\s*(?:(["'])([^"']*)\2|(collection|embedded-opentype|opentype|svg|truetype|woff2?))\s*\))?(?:\s*(tech\(\s*(?:(?:features-(?:opentype|aat|graphite)|color-(?:colrv0|colrv1|svg|sbix|cbdt)|variations|palettes|incremental)\s*(?:,(?!\s*\))\s*)?)+\)))?$/i;
const FONT_LOCAL = /^local\(\s*("[^"]+"|'[^']+'|(?!(?:inherit|initial|unset|default|revert|revert-layer)\s*\))-?[a-z_\u0080-\uffff][-\w\u0080-\uffff]*(?:\s+-?[a-z_\u0080-\uffff][-\w\u0080-\uffff]*)*)\s*\)$/i;

/** Read the addresses and names of src, each as [address, format, text]. */
function fontSources(text) {
	return cutList(withoutComments(text)).map(part => {
		part = part.trim();
		let m = FONT_URL.exec(part);
		if (m !== null) {
			const url = m[1].replace(/^(["'])([^]*)\1$/, "$2");
			const format = m[3] || m[4] || "";
			return [url.replace(/\\([^])/g, "$1"), format,
				'url("' + url + '")' + (format === "" ? "" :
				' format("' + format + '")') + (m[5] ? " " +
				m[5].toLowerCase() : "")];
		}
		m = FONT_LOCAL.exec(part);
		return m === null ? null : [null, "", "local(" + m[1]
			.replace(/\s+/g, " ") + ")"];
	}).filter(x => x !== null);
}

/** Names of descriptors to the names in a FontFace */
const DESCRIPTORS = { "font-width": "stretch" };
for (const name in FONT_NAMES)
	DESCRIPTORS[FONT_NAMES[name]] = name;

/** Read a descriptor into a name and a value, or null if it is wrong. */
function fontDescriptor(name, value) {
	name = String(name).toLowerCase();
	value = withoutComments(String(value)).trim();
	if (name === "src") {
		const all = fontSources(value);
		return all.length === 0 ? null : [name, all.map(x => x[2])
			.join(", ")];
	}
	if (name === "font-family")
		return cutList(value).length === 1 && acceptable(name, value) ?
			declarations(name, value)[0] : null;
	if (!Object.hasOwn(DESCRIPTORS, name))
		return null;
	try {
		return [FONT_NAMES[DESCRIPTORS[name]], fontValue(
			DESCRIPTORS[name], value)];
	} catch (e) {
		return null;
	}
}

/** Read the descriptors of a font rule. */
function parseDescriptors(text) {
	const map = new Map();
	for (const part of splitOutside(withoutComments(text), ";")) {
		const at = part.indexOf(":");
		const d = at < 0 ? null : fontDescriptor(part.slice(0, at).trim(),
			part.slice(at + 1));
		if (d !== null) {
			map.delete(d[0]);
			map.set(d[0], { value: d[1], priority: "" });
		}
	}
	return map;
}

/** Get the numbers of a unicode-range. */
function fontRanges(text) {
	return text.split(",").map(part => {
		const [a, b] = part.trim().slice(2).split("-");
		return [parseInt(a.replace(/\?/g, "0"), 16),
			parseInt(b || a.replace(/\?/g, "f"), 16)];
	});
}

/** Get the one number of a calc() with a unit, or NaN. */
function calcNumber(text, unit) {
	const v = calcSum(text);
	return v !== null && (v.size === 0 || v.size === 1 && v.has(unit)) ?
		v.get(unit) || 0 : NaN;
}

/** Get the smallest and largest weight that a text stands for. */
function weightRange(text) {
	const all = splitOutside(text.trim().toLowerCase(), " ").map(w =>
		w === "normal" || w === "auto" ? 400 : w === "bold" ? 700 :
		/^calc/.test(w) ? Math.max(1, Math.min(1000, calcNumber(w,
		""))) : Number(w));
	return [Math.min(...all), Math.max(...all)];
}

/** Get the smallest and largest width that a text stands for. */
function widthRange(text) {
	const all = splitOutside(text.trim().toLowerCase(), " ").map(w =>
		w === "auto" ? 100 : WIDTHS[w] || parseFloat(w) || 0);
	return [Math.min(...all), Math.max(...all)];
}

/** Get the smallest and largest angle of a style, or null for italic. */
function slantRange(text) {
	const all = text.trim().toLowerCase().split(/\s+/);
	if (all[0] === "italic")
		return null;
	const angles = all.slice(1).map(a => calcNumber(a, "deg"));
	if (angles.length === 0)
		angles.push(all[0] === "oblique" ? 14 : 0);
	return [Math.min(...angles), Math.max(...angles)];
}

/** Tell how far a range is from a value, one side of it first. */
function rangeMisfit([low, high], value, above) {
	if (value >= low && value <= high)
		return 0;
	return value < low ? (low - value) * 8 + (above ? 1 : 16384) :
		(value - high) * 8 + (above ? 16384 : 1);
}

/** Tell how badly the slant of a font fits. */
function slantMisfit(face, want) {
	const range = slantRange(face.style), italic = want === null;
	const angle = italic ? 14 : want[0];
	if (range === null)
		return italic ? 0 : angle === 0 ? 100000 : 250000;
	if (angle === 0)
		return rangeMisfit(range, 0, true);
	if (range[0] === 0 && range[1] === 0)
		return 200000;
	if (angle < 0)
		return 1 + rangeMisfit([-range[1], -range[0]], -angle,
			angle <= -11);
	return 1 + rangeMisfit(range, angle, angle >= 11) + (range[1] < 0 ?
		50000 : 0);
}

/** Tell how badly a font fits, like plot_font_misfit(). */
function fontMisfit(face, weight, slant, width) {
	const [low, high] = weightRange(face.weight);
	const extra = rangeMisfit(widthRange(face.stretch), width, width >
		100) * 2 ** 32 + slantMisfit(face, slant) * 2 ** 13;
	const below = weight - high, above = low - weight;
	if (below <= 0 && above <= 0)
		return extra;
	if (weight >= 400 && weight <= 500)
		return extra + (above > 0 && low <= 500 ? above : below > 0 ?
			1000 + below : 3000 + above);
	if (weight < 400)
		return extra + (below > 0 ? below : 2000 + above);
	return extra + (above > 0 ? above : 2000 + below);
}

/** Tell if the numbers of a descriptor are in the range that it has. */
function goodRange(name, text) {
	if (name === "weight")
		return weightRange(text).every(w => w >= 1 && w <= 1000);
	return name !== "style" || (slantRange(text) || []).every(a =>
		a >= -90 && a <= 90);
}

/** Check the value of a descriptor or throw. */
function fontValue(name, value) {
	const text = plainCalcs(String(value).trim());
	const plain = name !== "weight" && name !== "stretch" ? text :
		text.replace(/calc\(-?[\d.]+(%?)\)/gi, (m, unit) =>
		unit === "" ? "400" : "1%");
	const good = name.endsWith("Override") ? text === "normal" ||
		PERCENTAGE.test(text) : name === "sizeAdjust" ?
		PERCENTAGE.test(text) : text !== "" && (!FONT_CHECKS[name] ||
		FONT_CHECKS[name].test(plain)) && goodRange(name, text);
	if (!good || name === "unicodeRange" && fontRanges(text).some(
			([a, b]) => a > b || b > 0x10ffff))
		throw new DOMException("Wrong value: " + text, "SyntaxError");
	if (name.endsWith("Settings"))
		return text.replace(/'/g, '"').replace(/\s+on\b|\s+1(?=\s*(,|$))/gi,
			name === "featureSettings" ? "" : "$&")
			.replace(/\s+off\b/gi, " 0");
	if (name === "unicodeRange")
		return fontRanges(text).map(([a, b]) => "U+" + a.toString(16)
			.toUpperCase() + (a === b ? "" : "-" + b.toString(16)
			.toUpperCase())).join(", ");
	return name === "style" && /^oblique\s+0deg$/i.test(text) ? "normal" :
		text;
}

/** Tell if data starts like a font. */
function isFontData(bytes) {
	const head = String.fromCharCode(...bytes.slice(0, 4));
	return bytes.length > 12 && ["wOFF", "wOF2", "OTTO", "true", "ttcf",
		"\0\x01\0\0"].includes(head);
}

/** Write a font as a rule. */
function fontRule(s) {
	let text = "@font-face { font-family: " + JSON.stringify(s.family) +
		"; src: " + s.source + ";";
	for (const name in s.values)
		text += " " + FONT_NAMES[name] + ": " + s.values[name] + ";";
	return text + " }";
}

/** Write the sheet with the fonts that scripts added to a document. */
function writeFonts(doc) {
	const d = $.data(doc);
	if (!d.fontSheet) {
		d.fontSheet = new CSSStyleSheet();
		d.fontSheet[STATE].users.add(doc);
		adoptedSheets(doc);
	}
	replaceText(d.fontSheet[STATE], [...d.fontsAdded].map(f =>
		f[STATE].source === null ? "" : fontRule(f[STATE]))
		.join("\n"));
}

/** Get the addresses of a font. */
function fontAddresses(s) {
	const base = s.rule && s.rule.parentStyleSheet &&
		s.rule.parentStyleSheet.href || document.baseURI;
	const out = [];
	for (const [url, format] of fontSources(s.source)) {
		if (url === null || !/^((woff2?|truetype|opentype|collection)(-variations)?)?$/i
				.test(format))
			continue;
		try {
			out.push(new URL(url, base).href);
		} catch (e) {}
	}
	return out;
}

/** Make the promise of a font. */
function fontPromise(s) {
	s.loaded = new Promise((done, fail) => {
		s.done = done;
		s.fail = fail;
	});
	s.loaded.catch(() => {});
}

/** Tell the documents of a font that a load began or ended. */
function fontMoved(face, begins) {
	const s = face[STATE];
	if (s.rule !== null)
		s.users.add(document);
	for (const doc of s.users) {
		const f = $.data(doc).fonts[STATE];
		if (begins) {
			if (f.busy.size === 0) {
				f.came = [];
				f.failed = [];
				fontEvent(f, "loading", []);
			}
			f.busy.add(face);
		} else if (f.busy.delete(face)) {
			(s.status === "error" ? f.failed : f.came).push(face);
			if (f.busy.size === 0)
				fontsSettled(f);
		}
	}
}

/** Tell a document that all its fonts have arrived or failed. */
function fontsSettled(f) {
	const { came, failed } = f;
	window.setTimeout(() => {
		fontEvent(f, "loadingdone", came);
		if (failed.length > 0)
			fontEvent(f, "loadingerror", failed);
	}, 0);
}

/** Fire an event at the fonts of a document. */
function fontEvent(f, type, fontfaces) {
	Promise.resolve().then(() => f.set.dispatchEvent(
		new FontFaceSetLoadEvent(type, { fontfaces })));
}

/** End the load of a font. */
function fontEnds(face, error) {
	const s = face[STATE];
	s.status = error === null ? "loaded" : "error";
	if (error === null)
		s.done(face);
	else
		s.fail(error);
	fontMoved(face, false);
}

/** Wait while the page itself loads a font, then get its state. */
async function engineLoads(url) {
	let state;
	while ((state = $.page("font", url)) === 1)
		await new Promise(done => window.setTimeout(done, 5));
	return state;
}

/** Note the fonts that the page has loaded itself. */
function watchFonts(f, count) {
	const now = fontsOf(f).filter(x => x[STATE].status === "unloaded" &&
		!f.seen.has(x) && x.status !== "unloaded");
	for (const font of now) {
		f.seen.add(font);
		font.load();
	}
	if (now.length > 0)
		count = 40;
	if (count > 0)
		window.setTimeout(() => watchFonts(f, count - 1), 25);
	else
		f.watched = false;
}

/** Begin to look for fonts that the page loads. */
function startWatch(f) {
	if (f.watched)
		return;
	f.watched = true;
	window.setTimeout(() => watchFonts(f, 40), 0);
}

/** Look for the first address of a font that has one. */
async function fetchFont(face) {
	for (const url of fontAddresses(face[STATE])) {
		if (await engineLoads(url) === 2)
			return fontEnds(face, null);
		try {
			const r = await window.fetch(url);
			if (r.ok && isFontData(new Uint8Array(
					await r.arrayBuffer()))) {
				await engineLoads(url);
				return fontEnds(face, null);
			}
		} catch (e) {}
	}
	fontEnds(face, new DOMException("The font did not load",
		"NetworkError"));
}

class FontFace {
	constructor(family, source, descriptors = {}) {
		needArguments(arguments, 2);
		const buffer = source instanceof ArrayBuffer ||
			ArrayBuffer.isView(source);
		const s = { family: String(family), source: null, values: {},
			status: "unloaded", users: new Set(), rule: null };
		Object.defineProperty(this, STATE, { value: s });
		fontPromise(s);
		const values = {};
		for (const name in FONT_NAMES)
			if (descriptors[name] !== undefined)
				values[name] = String(descriptors[name]);
		if (descriptors.width !== undefined)
			values.stretch = String(descriptors.width);
		const text = buffer ? null : String(source);
		try {
			for (const name in values)
				values[name] = fontValue(name, values[name]);
			s.values = values;
			if (buffer) {
				const bytes = ArrayBuffer.isView(source) ?
					new Uint8Array(source.buffer,
					source.byteOffset, source.byteLength) :
					new Uint8Array(source);
				if (!isFontData(bytes))
					throw new DOMException("Not a font",
						"SyntaxError");
				s.source = 'url("data:font/ttf;base64,' +
					window.btoa(binaryOf(bytes)) + '")';
				s.status = "loaded";
				s.done(this);
			} else {
				if (fontSources(text).length === 0)
					throw new DOMException("Wrong source: "
						+ text, "SyntaxError");
				s.source = text;
			}
		} catch (e) {
			s.status = "error";
			s.fail(e);
		}
	}
	get family() { return this[STATE].family; }
	set family(v) {
		this[STATE].family = String(v);
		for (const doc of this[STATE].users)
			writeFonts(doc);
	}
	get status() {
		const s = this[STATE];
		if (s.status === "unloaded" && s.source !== null &&
				s.users.size > 0) {
			const state = fontAddresses(s).map(url =>
				$.page("font", url));
			return state.includes(2) ? "loaded" :
				state.includes(1) ? "loading" : state.length > 0 &&
				state.every(x => x === 3) ? "error" : "unloaded";
		}
		return s.status;
	}
	get loaded() {
		const s = this[STATE];
		if (s.status !== "unloaded")
			return s.loaded;
		if (this.status !== "unloaded" || s.users.size > 0 &&
				s.source !== null &&
				fontAddresses(s).length === 0)
			this.load();
		else
			for (const doc of s.users)
				startWatch($.data(doc).fonts[STATE]);
		return s.loaded;
	}
	load() {
		const s = this[STATE];
		if (s.status === "unloaded" && s.source !== null) {
			s.status = "loading";
			fontMoved(this, true);
			fetchFont(this);
		}
		return s.loaded;
	}
}
for (const name in FONT_NAMES)
	Object.defineProperty(FontFace.prototype, name, {
		get() {
			const v = this[STATE].values[name];
			return v === undefined ? FONT_VALUES[name] : v;
		},
		set(v) {
			this[STATE].values[name] = fontValue(name, v);
			if (this[STATE].rule)
				this[STATE].rule.style.setProperty(
					FONT_NAMES[name], this[STATE]
					.values[name]);
			for (const doc of this[STATE].users)
				writeFonts(doc);
		},
		enumerable: true, configurable: true
	});
Object.defineProperty(FontFace.prototype, "width", Object
	.getOwnPropertyDescriptor(FontFace.prototype, "stretch"));

/** Get the font object of a rule, or null if the rule has no source. */
function ruleFont(rule) {
	const s = rule[STATE], text = rule.cssText;
	if (s.font && s.fontText === text)
		return s.font;
	const get = name => rule.style.getPropertyValue(name).trim();
	const family = get("font-family").replace(/^(["'])([^]*)\1$/, "$2");
	const source = get("src");
	if (family === "" || source === "")
		return null;
	const values = {};
	for (const name in FONT_NAMES) {
		const v = get(FONT_NAMES[name]);
		try {
			if (v !== "")
				values[name] = fontValue(name, v);
		} catch (e) {}
	}
	s.fontText = text;
	if (s.font) {
		Object.assign(s.font[STATE], { family, source, values });
		return s.font;
	}
	s.font = Object.create(FontFace.prototype);
	Object.defineProperty(s.font, STATE, { value: { family, source, values,
		status: "unloaded", users: new Set(), rule } });
	fontPromise(s.font[STATE]);
	return s.font;
}

/** Collect the fonts of some rules. */
function rulesFonts(rules, out) {
	for (const rule of rules) {
		if (rule instanceof CSSFontFaceRule) {
			const font = rule.type === 5 ? ruleFont(rule) : null;
			if (font !== null)
				out.push(font);
		} else if (rule instanceof CSSImportRule) {
			if (rule.styleSheet)
				sheetFonts(rule.styleSheet, out);
		} else if (rule instanceof CSSMediaRule) {
			if (window.matchMedia(rule.conditionText).matches)
				rulesFonts(rule.cssRules, out);
		} else if (rule instanceof CSSGroupingRule &&
				!(rule instanceof CSSStyleRule)) {
			rulesFonts(rule.cssRules, out);
		}
	}
}

/** Collect the fonts of a sheet. */
function sheetFonts(sheet, out) {
	const media = sheet.media ? sheet.media.mediaText : "";
	if (sheet.disabled || media !== "" &&
			!window.matchMedia(media).matches)
		return;
	try {
		rulesFonts(sheet.cssRules, out);
	} catch (e) {}
}

/** Get all fonts of a document, those of its style sheets first. */
function fontsOf(f) {
	const out = [];
	for (const sheet of [...f.doc.styleSheets,
			...f.doc.adoptedStyleSheets])
		sheetFonts(sheet, out);
	for (const font of out)
		font[STATE].users.add(f.doc);
	return out.concat([...$.data(f.doc).fontsAdded]);
}

/** Find the fonts that a text in a font needs. */
function neededFonts(f, font, text) {
	const style = document.createElement("span").style;
	style.font = font;
	if (style.fontFamily === "" || /\bvar\(/.test(font) ||
			/^\s*(inherit|initial|unset|revert|revert-layer)\s*$/i
			.test(font))
		throw new DOMException("Wrong font: " + font, "SyntaxError");
	const all = fontsOf(f), out = [];
	const weight = weightRange(style.fontWeight || "400")[0] || 400;
	const slant = slantRange(style.fontStyle || "normal");
	const width = widthRange(style.fontStretch || "normal")[0];
	const chars = [...String(text)].map(c => c.codePointAt(0));
	for (let name of cutList(style.fontFamily)) {
		name = name.trim().replace(/^(["'])([^]*)\1$/, "$2")
			.toLowerCase();
		const family = all.filter(x => x.family.toLowerCase() === name);
		const best = Math.min(...family.map(x => fontMisfit(x, weight,
			slant, width)));
		out.push(...family.filter(x => {
			const ranges = fontRanges(x.unicodeRange);
			return fontMisfit(x, weight, slant, width) === best &&
				chars.some(c => ranges.some(([a, b]) => c >= a &&
				c <= b));
		}));
	}
	return out;
}

class FontFaceSetLoadEvent extends Event {
	constructor(type, options = {}) {
		super(type, options);
		Object.defineProperty(this, STATE, { value: Object.freeze(
			[...options.fontfaces || []]) });
	}
	get fontfaces() { return this[STATE]; }
}

class FontFaceSet extends EventTarget {
	constructor(key, doc) {
		if (key !== STATE)
			illegal();
		super();
		Object.defineProperty(this, STATE, { value: { doc, set: this,
			busy: new Set(), came: [], failed: [], ready: null,
			waits: false, seen: new WeakSet(), watched: false } });
		$.data(doc).fontsAdded = new Set();
	}
	addEventListener(type, ...rest) {
		const f = this[STATE];
		super.addEventListener(type, ...rest);
		if (/^loading/.test(type))
			startWatch(f);
	}
	get ready() {
		const f = this[STATE];
		if (f.ready === null || !f.waits && this.status === "loading") {
			f.waits = true;
			f.ready = fontsReady(f.doc).then(() => {
				f.waits = false;
				return this;
			});
		}
		return f.ready;
	}
	get status() {
		return this[STATE].busy.size > 0 || $.page("fonts") ?
			"loading" : "loaded";
	}
	get size() { return fontsOf(this[STATE]).length; }
	has(font) { return fontsOf(this[STATE]).includes(font); }
	add(font) {
		const f = this[STATE];
		if (!(font instanceof FontFace))
			throw new TypeError("Not a FontFace");
		if (font[STATE].rule)
			throw new DOMException("The font belongs to a sheet",
				"InvalidModificationError");
		const added = $.data(f.doc).fontsAdded;
		if (!added.has(font)) {
			added.add(font);
			font[STATE].users.add(f.doc);
			writeFonts(f.doc);
			if (font[STATE].status === "loading")
				fontMoved(font, true);
		}
		return this;
	}
	delete(font) {
		const f = this[STATE], s = font[STATE];
		if (s.rule || !$.data(f.doc).fontsAdded.delete(font))
			return false;
		fontMoved(font, false);
		s.users.delete(f.doc);
		writeFonts(f.doc);
		return true;
	}
	clear() {
		for (const font of [...$.data(this[STATE].doc).fontsAdded])
			this.delete(font);
	}
	forEach(call, self) {
		for (const font of fontsOf(this[STATE]))
			call.call(self, font, font, this);
	}
	keys() { return fontsOf(this[STATE])[Symbol.iterator](); }
	values() { return this.keys(); }
	entries() {
		return fontsOf(this[STATE]).map(x => [x, x])[Symbol.iterator]();
	}
	check(font, text = " ") {
		needArguments(arguments, 1);
		return neededFonts(this[STATE], String(font), text).every(x =>
			x.status === "loaded");
	}
	load(font, text = " ") {
		try {
			needArguments(arguments, 1);
			return Promise.all(neededFonts(this[STATE],
				String(font), text).map(x => x.load()));
		} catch (e) {
			return Promise.reject(e);
		}
	}
}
hide(FontFaceSet.prototype, Symbol.iterator, FontFaceSet.prototype.values);
defineHandlers(FontFaceSet.prototype, ["loading", "loadingdone",
	"loadingerror"]);
tag(FontFace, FontFaceSet, FontFaceSetLoadEvent);
expose({ FontFace, FontFaceSet, FontFaceSetLoadEvent });
