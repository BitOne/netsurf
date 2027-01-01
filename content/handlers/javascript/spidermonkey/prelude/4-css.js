const PROPERTIES = ("align-content align-items align-self all animation " +
	"animation-composition animation-delay animation-direction animation-duration " +
	"animation-fill-mode animation-iteration-count animation-name " +
	"animation-play-state animation-timing-function appearance " +
	"aspect-ratio backdrop-filter backface-visibility background background-attachment " +
	"background-blend-mode background-clip background-color background-image background-origin " +
	"background-position background-position-x background-position-y " +
	"background-repeat background-size border border-bottom " +
	"border-bottom-color border-bottom-left-radius " +
	"border-bottom-right-radius border-bottom-style border-bottom-width " +
	"border-collapse border-color border-image border-left " +
	"border-left-color border-left-style border-left-width border-radius " +
	"border-right border-right-color border-right-style " +
	"border-right-width border-spacing border-style border-top " +
	"border-top-color border-top-left-radius border-top-right-radius " +
	"border-top-style border-top-width border-width bottom box-shadow " +
	"box-sizing caption-side clear clip clip-path clip-rule color color-interpolation-filters column-count " +
	"column-fill column-gap column-rule column-rule-color column-rule-style column-rule-width column-span column-width columns contain contain-intrinsic-height contain-intrinsic-size contain-intrinsic-width container container-name container-type content " +
	"counter-increment counter-reset counter-set cursor direction display " +
	"empty-cells fill fill-opacity fill-rule filter flex flex-basis " +
	"flex-direction flex-flow flex-grow flex-shrink flex-wrap float flood-color flood-opacity font " +
	"font-family font-feature-settings font-kerning font-size " +
	"font-language-override font-optical-sizing font-palette font-size-adjust " +
	"font-synthesis font-synthesis-position font-synthesis-small-caps " +
	"font-synthesis-style font-synthesis-weight font-variation-settings " +
	"font-stretch font-style font-variant font-weight font-width gap grid grid-area " +
	"grid-auto-columns grid-auto-flow grid-auto-rows grid-column " +
	"grid-column-end grid-column-gap grid-column-start grid-gap grid-row " +
	"grid-row-end grid-row-gap " +
	"grid-row-start grid-template grid-template-areas " +
	"grid-template-columns grid-template-rows height hyphenate-character hyphens inset " +
	"isolation justify-content justify-items justify-self left " +
	"letter-spacing lighting-color line-break line-height list-style list-style-image " +
	"list-style-position list-style-type margin margin-bottom " +
	"margin-left margin-right margin-top mask mask-clip mask-composite mask-image mask-mode mask-origin mask-position " +
	"mask-repeat mask-size mask-type max-height max-width " +
	"min-height min-width mix-blend-mode object-fit object-position " +
	"opacity order orphans outline outline-color outline-offset " +
	"outline-style outline-width overflow overflow-wrap overflow-x " +
	"overflow-block overflow-inline overflow-y paint-order padding padding-bottom padding-left padding-right " +
	"padding-top page-break-after page-break-before page-break-inside " +
	"perspective perspective-origin place-content place-items place-self " +
	"pointer-events position quotes resize text-box-trim text-box-edge content-visibility right rotate row-gap scale " +
	"scroll-behavior scroll-snap-type overflow-clip-margin scrollbar-gutter scrollbar-width caret-color accent-color baseline-source field-sizing image-orientation stop-color stop-opacity stroke " +
	"stroke-dasharray stroke-dashoffset stroke-linecap stroke-linejoin " +
	"stroke-miterlimit stroke-opacity stroke-width tab-size " +
	"table-layout text-align text-align-last text-anchor text-decoration " +
	"text-decoration-color text-decoration-line " +
	"text-decoration-skip-ink text-decoration-style " +
	"text-decoration-inset text-decoration-thickness text-emphasis text-emphasis-color " +
	"text-emphasis-position text-emphasis-style " +
	"text-indent text-justify text-orientation text-overflow text-rendering text-shadow " +
	"text-transform text-underline-offset text-underline-position " +
	"text-wrap text-wrap-mode text-wrap-style top touch-action transform transform-box transform-origin " +
	"transform-style translate transition transition-behavior " +
	"transition-delay transition-duration " +
	"transition-property transition-timing-function unicode-bidi " +
	"text-fill-color line-clamp user-select vector-effect vertical-align visibility white-space " +
	"white-space-collapse widows width " +
	"will-change word-break word-spacing word-wrap writing-mode z-index " +
	"zoom").split(" ");
for (const name of [...Object.keys(PARTS), ...PARTS["font-variant"],
		...PHYSICAL.keys()])
	if (!PROPERTIES.includes(name))
		PROPERTIES.push(name);

/** Split text at a character that is not inside brackets or quotes. */
function splitOutside(text, separator) {
	const parts = [];
	let depth = 0, quote = "", from = 0;
	for (let i = 0; i < text.length; i++) {
		const c = text[i];
		if (c === "\\") {
			i++;
		} else if (quote !== "") {
			if (c === quote)
				quote = "";
		} else if (c === "/" && text[i + 1] === "*") {
			i = text.indexOf("*/", i + 2) + 1 || text.length;
		} else if (c === '"' || c === "'") {
			quote = c;
		} else if (c === "(" || c === "[" || c === "{") {
			depth++;
		} else if (c === ")" || c === "]" || c === "}") {
			depth--;
		} else if (c === separator && depth === 0) {
			parts.push(text.slice(from, i));
			from = i + 1;
		}
	}
	parts.push(text.slice(from));
	return parts;
}

/** Remove the comments of a style sheet. */
function withoutComments(text) {
	return text.includes("/*") ? text.replace(
		/("(?:[^"\\]|\\[^])*"|'(?:[^'\\]|\\[^])*')|\/\*[^]*?(?:\*\/|$)/g,
		(all, string) => string || " ") : text;
}

const CUSTOM_NAME = /^--(?:[\w-]|[^\0-\x7f]|\\.)+$/;
const REFERENCE = /(^|[^\w-])(var|env)\(/i;

/** Test if a text can be the value of a custom property. */
function validText(value) {
	return !/[^\w\s.,#%-]/.test(value) ||
		$.validValue(value);
}

const KNOWN = new Map();

/** Test if a property has a meaning for the browser. */
function known(name) {
	if (name.startsWith("--"))
		return true;
	if (!KNOWN.has(name))
		KNOWN.set(name, PROPERTIES.includes(name) ||
			$.supports("(" + name + ":unset)"));
	return KNOWN.get(name);
}

/** Read declarations into a map from names to value and priority. */
function parseDeclarations(text) {
	const map = new Map();
	for (const part of splitOutside(text, ";")) {
		const clean = withoutComments(part);
		let at = clean.indexOf(":");
		if (at < 0)
			continue;
		const raw = clean.slice(0, at).trim();
		const custom = raw.startsWith("--");
		const name = custom ? raw : raw.toLowerCase();
		const source = custom || REFERENCE.test(part) ? part : clean;
		at = splitOutside(source, ":")[0].length;
		let value = source.slice(at + 1).trim();
		let priority = "";
		const important = /\s*!\s*important$/i.exec(value);
		if (important) {
			priority = "important";
			value = value.slice(0, important.index);
		}
		if (custom ? CUSTOM_NAME.test(name) && validText(value) :
				/^-?[a-z_][\w-]*$/i.test(name) &&
				value !== "" && (!REFERENCE.test(value) ||
				validText(value))) {
			if (value === "")
				value = " ";
			if (!known(name) || (!custom && !acceptable(name,
					value)))
				continue;
			for (const [n, v] of declarations(name, value) || []) {
				if (!priority && map.get(n)?.priority)
					continue;
				map.delete(n);
				map.set(n, { value: v, priority });
			}
		}
	}
	return map;
}

/** Groups of properties that say the same in a logical and a physical way. */
const GROUP = new Map();
for (const [name, names] of PHYSICAL)
	for (const n of [name, ...names])
		GROUP.set(n, name.replace(/-?(inline|block|start|end)(?=-|$)/g, ""));

const WEBKIT = /^(text-decoration|text-emphasis|line-break|hyphen|transform|transition|animation|user-select|appearance|box-|mask|filter|backdrop-filter|clip-path|background-(clip|origin|size)|text-fill|line-clamp|flex|align|justify|order|perspective|border-.*radius|backface)/;

/** Get the name of a property the way it is stored. */
function propertyName(name) {
	name = String(name);
	return name.startsWith("--") ? name : name.toLowerCase();
}

/** Properties whose computed value is one word of the style engine. */
const ONE_WORD = new Set(["position", "visibility", "float", "clear",
	"overflow-x", "overflow-y", "box-sizing", "direction",
	"pointer-events", "display", "opacity", "z-index", "cursor",
	"text-align", "scroll-behavior", "content-visibility",
	"flex-direction"]);

/** Get a value of one word of an element without reading its whole style, or
 * null if that is not possible. */
function wordOfStyle(e, name) {
	const word = $.styleWord(e, name);
	if (word === null)
		return null;
	if (name === "opacity")
		return /^[\d.]+$/.test(word) ? String(+word) : null;
	if (name === "display" && /^(inline|table-cell|table-row)/.test(word) &&
			($.styleWord(e, "float") !== "none" || /absolute|fixed/
			.test($.styleWord(e, "position"))))
		return "block";
	return word;
}

class CSSStyleDeclaration {
	#map = null;
	#read;
	#write;
	#text = null;
	#rule;
	#custom;
	#parse;
	#word;
	constructor(key, read, write, rule = null, custom = null, word = null) {
		if (key !== STATE)
			illegal();
		this.#read = read;
		this.#write = write;
		this.#rule = rule;
		this.#custom = custom;
		this.#word = word;
		this.#parse = rule instanceof CSSFontFaceRule && rule.type ===
			5 ? parseDescriptors : parseDeclarations;
	}
	#get() {
		const text = this.#read();
		if (this.#map === null || text !== this.#text) {
			this.#text = text;
			this.#map = typeof text === "object" && text !== null ?
				text :
				this.#parse(text);
		}
		return this.#map;
	}
	#save() {
		const text = this.#serialize();
		this.#text = text;
		this.#write(text);
	}
	#serialize() {
		const out = [], done = new Set();
		for (const [part, d] of this.#map) {
			let name = part, value = d.value;
			if (done.has(part))
				continue;
			for (const whole of PART_OF.get(part) || []) {
				const w = PARTS[whole].some(n => done.has(n)) ?
					undefined : this.#entry(whole);
				if (w !== undefined && w.value !== "" &&
						!REFERENCE.test(w.value)) {
					PARTS[whole].forEach(n => done.add(n));
					name = whole;
					value = w.value;
					break;
				}
			}
			out.push(name + (value === " " ? ":" : ": ") + value +
				(d.priority ? " !important" : "") + ";");
		}
		return out.join(" ");
	}
	#entry(name) {
		const map = this.#get();
		name = realName(name);
		if (this.#custom !== null && PHYSICAL.has(name))
			name = physicalName(name, map);
		const d = map.get(name);
		if (d !== undefined)
			return d;
		for (const whole of PART_OF.get(name) || [])
			if (map.has(whole))
				return { value: "",
					priority: map.get(whole).priority };
		if (PARTS[name] === undefined)
			return undefined;
		const all = PARTS[name].map(n => this.#custom !== null ?
			this.#entry(n) || { value: "normal", priority: "" } :
			map.get(n) || (name === "font-variant" &&
				map.has("font") ? { value: "normal",
				priority: map.get("font").priority } :
				undefined));
		if (name === "font" && this.#custom !== null &&
				all[2].value === "400")
			all[2] = { value: "normal", priority: "" };
		if (name === "text-decoration" && this.#custom !== null &&
				all[3]?.value === map.get("color")?.value)
			all[3] = { value: "currentcolor", priority: "" };
		if (name === "mask" && this.#custom !== null) {
			const count = splitOutside(all[0].value, ",").length;
			all.forEach((x, i) => {
				const list = splitOutside(x.value, ",");
				all[i] = { value: Array.from({ length: count },
					(_, k) => list[k % list.length].trim())
					.join(", "), priority: "" };
			});
		}
		return all.every(x => x !== undefined &&
			x.priority === all[0].priority) ? {
			value: joinParts(name, this.#custom !== null &&
				name === "background" ? evenLists(all.map(
				x => x.value)) : all.map(x => x.value)),
			priority: all[0].priority } : undefined;
	}
	/** The names of the longhands, in order for a computed style. */
	#names() {
		const map = this.#get();
		return this.#custom === null ? [...map.keys()] :
			map.size === 0 ? [] : computedNames(map);
	}
	get cssText() {
		return this.#custom !== null ? "" : (this.#get(),
			this.#serialize());
	}
	set cssText(v) {
		if (this.#write === null)
			throw domError(7);
		this.#get();
		this.#map = this.#parse(String(v));
		this.#save();
	}
	get length() {
		return this.#custom === null ? this.#get().size :
			this.#names().length;
	}
	get parentRule() { return this.#rule; }
	item(i) { return this.#names()[i] || ""; }
	getPropertyValue(name) {
		name = propertyName(name);
		if (this.#custom !== null && name.startsWith("--")) {
			const v = this.#custom(name);
			return v === "" ? " " : v || "";
		}
		const word = this.#word !== null && ONE_WORD.has(name) ?
			this.#word(name) : null;
		if (word !== null)
			return word;
		const d = this.#entry(name);
		return d === undefined ? "" : d.value;
	}
	getPropertyPriority(name) {
		const d = this.#entry(propertyName(name));
		return d === undefined ? "" : d.priority;
	}
	getPropertyCSSValue() { return null; }
	setProperty(name, value, priority = "") {
		if (this.#write === null)
			throw domError(7);
		name = propertyName(name);
		priority = priority === null ? "" :
			String(priority).toLowerCase();
		if (priority !== "" && priority !== "important")
			return;
		value = value === null ? "" : String(value).trim() || (name.startsWith("--") &&
			value !== "" ? " " : "");
		if (value === "")
			return void this.removeProperty(name);
		value = closeBrackets(value);
		if (this.#parse === parseDescriptors) {
			const d = fontDescriptor(name, value);
			if (d !== null) {
				this.#get().set(d[0], { value: d[1],
					priority: "" });
				this.#save();
			}
			return;
		}
		if (!acceptable(name, value))
			return;
		const list = declarations(name, value);
		if (list === null)
			return;
		const map = this.#get();
		if (list.length > 1) {
			map.delete(realName(name));
			for (const [n, v] of list) {
				this.#yield(map, n);
				map.set(n, { value: v, priority });
			}
			this.#save();
			return;
		}
		[name, value] = list[0];
		const d = map.get(name);
		if (d !== undefined && d.value === value &&
				d.priority === priority)
			return;
		if (d === undefined)
			for (const other of PARTS[name] || map.keys())
				if (PARTS[name] !== undefined ||
						other.startsWith(name + "-"))
					map.delete(other);
		this.#yield(map, name);
		map.set(name, { value, priority });
		this.#save();
	}
	#yield(map, name) {
		const group = GROUP.get(name);
		if (group === undefined || !map.has(name))
			return;
		let after = false;
		for (const n of map.keys()) {
			if (n === name)
				after = true;
			else if (after && GROUP.get(n) === group &&
					PHYSICAL.has(n) !== PHYSICAL.has(name))
				return void map.delete(name);
		}
	}
	removeProperty(name) {
		if (this.#write === null)
			throw domError(7);
		name = propertyName(name);
		const old = this.getPropertyValue(name);
		const map = this.#get();
		name = realName(name);
		if (PARTS[name] !== undefined) {
			for (const n of [name, ...PARTS[name]])
				map.delete(n);
			this.#save();
			return old;
		}
		let done = map.delete(name);
		for (const other of map.keys())
			if (other.startsWith(name + "-") && /^text-decoration$/
					.test(name))
				done = map.delete(other) || done;
		if (done)
			this.#save();
		return old;
	}
	[Symbol.iterator]() { return this.#names().values(); }
}
for (const name of PROPERTIES) {
	const d = {
		get() { return this.getPropertyValue(name); },
		set(v) { this.setProperty(name, v); },
		enumerable: true, configurable: true
	};
	const camel = name.replace(/-([a-z])/g, (_, c) => c.toUpperCase());
	Object.defineProperty(CSSStyleDeclaration.prototype, camel, d);
	if (camel !== name)
		Object.defineProperty(CSSStyleDeclaration.prototype, name, {
			...d, enumerable: false });
	if (WEBKIT.test(name))
		for (const prefixed of ["webkit" + camel[0].toUpperCase() +
				camel.slice(1), "Webkit" + camel[0].toUpperCase() +
				camel.slice(1), "-webkit-" + name])
			Object.defineProperty(CSSStyleDeclaration.prototype,
				prefixed, { ...d, enumerable: false });
}
Object.defineProperty(CSSStyleDeclaration.prototype, "cssFloat", {
	get() { return this.getPropertyValue("float"); },
	set(v) { this.setProperty("float", v); },
	enumerable: true, configurable: true
});
for (let i = 0; i < PROPERTIES.length; i++)
	Object.defineProperty(CSSStyleDeclaration.prototype, i, {
		get() { return this.item(i) || undefined; }, configurable: true
	});

/** Repeat the values of short lists up to the length of the first one. */
function evenLists(values) {
	const count = splitOutside(values[0], ",").length;
	return values.map((v, i) => {
		const list = splitOutside(v, ",").map(x => x.trim());
		return i === values.length - 1 ? v : Array.from({ length: count },
			(_, j) => list[j % list.length]).join(", ");
	});
}

let computedList = null;

/** Get the names of the longhands of a computed style in their order. */
function computedNames(map) {
	if (computedList === null || computedList[0] !== map.size) {
		const names = new Set(map.keys());
		for (const [name, [real]] of PHYSICAL)
			if (map.has(real))
				names.add(name);
		const list = [...names].filter(n => !PARTS[n] && !ALIASES[n]);
		computedList = [map.size, list.sort((a, b) =>
			(a[0] === "-") - (b[0] === "-") || (a < b ? -1 : 1))];
	}
	return computedList[1];
}

const PSEUDO = /^(::?(before|after|first-line|first-letter)|::(marker|placeholder|selection|backdrop|file-selector-button|cue|target-text|spelling-error|grammar-error|search-text|details-content|view-transition|slider-(thumb|track|fill)|-webkit-[a-z-]+|(highlight|view-transition-(group|image-pair|old|new))\(\s*(-?([a-z_]|[^\0-\x7f]|\\.)([\w-]|[^\0-\x7f]|\\.)*)\s*\)?))$/i;

const LENGTH_ONLY = /^((min-|max-)?(width|height|inline-size|block-size)|top|right|bottom|left|(margin|padding|inset)-(top|right|bottom|left|(inline|block)-(start|end))|font-size|letter-spacing|word-spacing)$/;
const LENGTH_VALUE = /^([-+]?(\d+\.?\d*|\.\d+)(e[-+]?\d+)?([a-z]+|%)|[-+]?0(\.0*)?|[a-z-]+|[a-z-]+\(.*\))$/i;

const VALID = new Map();

/** Ask the style engine if it takes a value. It takes what it does not know. */
function engineTakes(name, value) {
	const key = name + ":" + value;
	let ok = VALID.get(key);
	if (ok === undefined) {
		ok = $.supports("(" + key + ")") ||
			!$.supports("(" + name + ":unset)");
		if (VALID.size > 5000)
			VALID.clear();
		VALID.set(key, ok);
	}
	return ok;
}

/** Check a value, so that wrong values are ignored. */
function acceptable(name, value) {
	if (name.startsWith("--"))
		return CUSTOM_NAME.test(name) && validText(value);
	if (REFERENCE.test(value))
		return validText(value);
	if (/[;{}]/.test(value) && !/["'(]/.test(value))
		return false;
	return (!LENGTH_ONLY.test(name) || LENGTH_VALUE.test(value)) &&
		engineTakes(name, value);
}

/** Get the inline style of an element. */
function styleOf(e) {
	const d = $.data(e);
	return d.style || (d.style = new CSSStyleDeclaration(STATE,
		() => e.getAttribute("style") || "",
		text => e.setAttribute("style", text)));
}

/** Write a colour the way computed styles do. */
function computedColor(v) {
	const m = /^#([0-9a-f]{2})([0-9a-f]{2})([0-9a-f]{2})([0-9a-f]{2})?$/i
		.exec(v);
	if (m === null)
		return v;
	const n = m.slice(1).map(x => parseInt(x, 16));
	let alpha = m[4] === undefined || n[3] === 255 ? null :
		+(n[3] / 255).toFixed(2);
	if (alpha !== null && Math.round(alpha * 255) !== n[3])
		alpha = +(n[3] / 255).toFixed(3);
	return alpha === null ? `rgb(${n[0]}, ${n[1]}, ${n[2]})` :
		`rgba(${n[0]}, ${n[1]}, ${n[2]}, ${alpha})`;
}

/** Initial values for what the style engine does not list. */
const INITIAL = { transform: "none",
	"transition-duration": "0s", "transition-delay": "0s",
	"transition-property": "all", "animation-name": "none",
	"animation-duration": "0s", "animation-delay": "0s",
	"animation-timing-function": "ease", "animation-iteration-count": "1",
	"animation-direction": "normal", "animation-fill-mode": "none",
	"animation-play-state": "running", "animation-composition": "replace",
	"transition-timing-function": "ease", "transition-behavior": "normal",
	"box-shadow": "none", filter: "none", "backdrop-filter": "none",
	"background-blend-mode": "normal", "mask-image": "none",
	"mask-position": "0% 0%", "mask-size": "auto",
	"mask-repeat": "repeat", "mask-origin": "border-box",
	"mask-clip": "border-box", "mask-composite": "add",
	"mask-mode": "match-source", "flood-color": "rgb(0, 0, 0)",
	"flood-opacity": "1", "lighting-color": "rgb(255, 255, 255)",
	"color-interpolation-filters": "linearrgb",
	"pointer-events": "auto", "user-select": "auto",
	"box-sizing": "content-box",
	cursor: "auto", "flex-direction": "row", "flex-wrap": "nowrap",
	"flex-grow": "0", "flex-shrink": "1", "flex-basis": "auto",
	"align-items": "normal", "justify-content": "normal", order: "0",
	resize: "none", "will-change": "auto", "background-size": "auto",
	"background-origin": "padding-box", "background-clip": "border-box",
	"background-attachment": "scroll",
	"border-top-left-radius": "0px", "border-top-right-radius": "0px",
	"border-bottom-right-radius": "0px",
	"border-bottom-left-radius": "0px",
	fill: "rgb(0, 0, 0)", "fill-opacity": "1", "fill-rule": "nonzero",
	stroke: "none", "stroke-opacity": "1", "stroke-width": "1px",
	"stroke-linecap": "butt", "stroke-linejoin": "miter",
	"stroke-miterlimit": "4", "stroke-dasharray": "none",
	"stroke-dashoffset": "0px", "stop-color": "rgb(0, 0, 0)",
	"stop-opacity": "1", "clip-path": "none", "clip-rule": "nonzero",
	"transform-box": "view-box", "vector-effect": "none",
	"paint-order": "normal", "text-anchor": "start",
	"mask-type": "luminance", "font-kerning": "auto",
	"font-feature-settings": "normal",
	"font-variation-settings": "normal", "font-optical-sizing": "auto",
	"font-variant-ligatures": "normal", "font-variant-caps": "normal",
	"font-variant-alternates": "normal", "font-variant-numeric": "normal",
	"font-variant-east-asian": "normal", "font-variant-position": "normal",
	"font-variant-emoji": "normal", "font-stretch": "100%",
	"font-size-adjust": "none", "font-language-override": "normal",
	"font-synthesis-weight": "auto", "font-synthesis-style": "auto",
	"font-synthesis-small-caps": "auto",
	"font-synthesis-position": "auto", "font-palette": "normal" };

const parsedStyles = new Map();

/** Turn the text of the style engine into declarations. */
function computedMap(e, pseudo) {
	const text = $.style(e, pseudo);
	const key = [pseudo || "", $.rootSize, ...$.windowSize(true), text]
		.join(" ");
	let known = parsedStyles.get(key);
	if (known === undefined) {
		known = parseStyle(text, pseudo);
		if (parsedStyles.size >= 96)
			parsedStyles.clear();
		parsedStyles.set(key, known);
	}
	const map = new Map(known);
	placedValues(e, pseudo, map);
	return map;
}

/** Turn text of the style engine into declarations with their used values. */
function parseStyle(text, pseudo) {
	const map = new Map();
	const pattern = /(?:^|\s)([a-z][a-z-]*): /g;
	let name = null, from = 0, m;
	const put = to => {
		if (name === null)
			return;
		const v = text.slice(from, to).replace(/[{}\s]+$/, "").trim()
			.replace(/\x01/g, ":");
		map.set(name, { value: /^#[0-9a-f]{8}$/.test(v) ? computedColor("#" +
			v.slice(3) + v.slice(1, 3)) :
			v.replace(/"(?:[^"\\]|\\[^])*"|'[^']*'|(\d+)\.(\d*?)0+(?=\D|$)/g,
			(all, a, b) => a === undefined ? all : b === "" ? a :
			a + "." + b), priority: "" });
	};
	for (const n in INITIAL)
		map.set(n, { value: INITIAL[n], priority: "" });
	while ((m = pattern.exec(text)) !== null) {
		put(m.index);
		name = m[1];
		from = pattern.lastIndex;
	}
	put(text.length);
	usedValues(pseudo, map);
	const gap = words(map.get("border-spacing")?.value || "");
	if (gap.length === 2 && gap[0] === gap[1])
		map.set("border-spacing", { value: gap[0], priority: "" });
	return map;
}

const UNITS = { px: 1, pt: 4 / 3, pc: 16, in: 96, cm: 96 / 2.54,
	mm: 96 / 25.4, q: 96 / 101.6 };

const CORNERS = ["top-left", "top-right", "bottom-right", "bottom-left"]
	.map(c => "border-" + c + "-radius");
const DRAWN = ["background-image", "background-position", "background-repeat",
	"background-size", "box-shadow", "mask-image", "mask-position", "mask-repeat",
	"mask-size", "filter", "backdrop-filter", "list-style-image", "border-image-source", "text-shadow", ...CORNERS];

/** Write the first words of a gradient without what is usual. */
function plainGradient(text) {
	const m = /^((?:repeating-)?(linear|radial|conic)-gradient\()(?:(in [^,]*), )?([^]*)$/
		.exec(text);
	if (m === null)
		return text;
	const list = splitOutside(m[4].replace(/\)$/, ""), ",")
		.map(x => x.trim());
	let first = /^(to |from |at |-?[\d.]+(deg|px|%)|circle|ellipse|(closest|farthest)-)/
		.test(list[0]) && (m[2] !== "linear" ||
		/^(to |.*deg$)/.test(list[0])) ? list.shift() : "";
	first = first.replace(/ +/g, " ")
		.replace(/^to (top|bottom) (left|right)$/, "to $2 $1")
		.replace(/^to bottom$|^180deg$/, "")
		.replace(/^from 0deg ?/, "")
		.replace(/ ?at 50% 50%$/, "")
		.replace(/^ellipse ?/, "")
		.replace(/^(circle )?farthest-corner ?/, "$1")
		.replace(/^circle (?=[\d.])/, "").trim();
	return m[1] + [[first, m[3] || ""].filter(x => x !== "").join(" "),
		...list].filter(x => x !== "").join(", ") + ")";
}

/** Write a drawing property the way that scripts expect. */
function drawnValue(name, text, map) {
	const size = u => u === "em" ? parseFloat(map.get("font-size").value) :
		u === "rem" ? parseFloat($.rootSize || 16) :
		u === "lh" ? parseFloat(map.get("line-height").value) :
		u === "vw" ? $.windowSize(true)[0] / 100 : u === "vh" ? innerHeight / 100 :
		UNITS[u];
	const plain = part => part.replace(/#[0-9a-f]{8}\b/g, c =>
			computedColor("#" + c.slice(3) + c.slice(1, 3)))
		.replace(/\bcurrentcolor\b/g, map.get("color")?.value || "rgb(0, 0, 0)")
		.replace(/(-?\d+(?:\.\d+)?)(em|rem|lh|pt|pc|in|cm|mm|vw|vh)\b/g,
			(_, v, u) => +(v * size(u)).toFixed(4) + "px");
	const item = part => {
		if (/^url\(/.test(part) && !name.endsWith("filter"))
			return part.replace(/^url\('([^']*)'\)$/, 'url("$1")');
		part = plain(part);
		if (name.endsWith("-image"))
			return plainGradient(part);
		if (name === "background-repeat" || name === "mask-repeat") {
			const [x, y] = part.split(" ");
			return y === undefined || x === y ? x :
				x === "repeat" && y === "no-repeat" ? "repeat-x" :
				x === "no-repeat" && y === "repeat" ? "repeat-y" :
				part;
		}
		if (name === "background-size" || name === "mask-size")
			return part === "auto auto" ? "auto" : part;
		if (name === "background-position" || name === "mask-position")
			return part.replace(/(?:right|bottom) (-?)([\d.]+)(%|px)/g,
				(_, sign, v, u) => u === "%" ?
				+(100 - (sign + v)).toFixed(4) + "%" :
				+v === 0 ? "100%" :
				`calc(100% ${sign ? "+" : "-"} ${v}px)`);
		if (name === "box-shadow") {
			const m = /^(.*?) (rgba?\([^)]*\)|#\w+)(.*)$/.exec(part);
			return m === null ? part : m[2] + " " + m[1] + m[3];
		}
		if (CORNERS.includes(name)) {
			const [x, y] = part.split(" ");
			return x === y || y === undefined ? x : part;
		}
		return part;
	};
	return splitOutside(text, ",").map(x => item(x.trim())).join(", ");
}

/** Get the place and size of what the insets of an element refer to. */
function containingArea(e, position) {
	const size = $.windowSize(true);
	for (let p = e.parentElement; p !== null; p = p.parentElement) {
		const own = computedMap(p, "");
		const r = $.rect(p);
		if (r === null || position !== "relative" &&
				position !== "sticky" &&
				own.get("transform").value === "none" &&
				(position === "fixed" ||
				own.get("position").value === "static"))
			continue;
		const area = [r[0] + r[7], r[1] + r[4], r[2] - r[5] - r[7] -
			r[22], r[3] - r[4] - r[6] - r[23]];
		if (position === "relative" || position === "sticky") {
			area[2] -= r[9] + r[11];
			area[3] -= r[8] + r[10];
		}
		return area;
	}
	return position === "fixed" ? [0, 0, size[0], size[1]] :
		[-size[2], -size[3], size[0], size[1]];
}

/** Put the insets of a positioned element in pixels. */
function usedInsets(e, r, map) {
	const position = map.get("position").value;
	const text = SIDES.map(s => map.get(s)?.value || "auto");
	const auto = v => v === "auto";
	if (position === "static" || !text.some(v => v.includes("%")) &&
			(position === "sticky" || !text.some(auto)))
		return;
	const area = containingArea(e, position);
	const px = v => +v.toFixed(4) + "px";
	const used = text.map((v, i) => {
		const whole = area[i % 2 === 0 ? 3 : 2];
		const m = /^(?:calc\()?(-?[\d.]+)%(?: ([+-]) ([\d.]+)px\))?$/
			.exec(v);
		return m === null ? v : px(whole * m[1] / 100 +
			(m[2] ? Number(m[2] + m[3]) : 0));
	});
	used.forEach((v, i) => {
		if (auto(v) && position === "relative")
			v = auto(used[(i + 2) % 4]) ? "0px" :
				px(-parseFloat(used[(i + 2) % 4]));
		else if (auto(v) && position !== "sticky")
			v = px(i === 0 ? r[1] - r[18] - area[1] :
				i === 3 ? r[0] - r[21] - area[0] :
				i === 1 ? area[0] + area[2] - r[0] - r[2] -
				r[19] : area[1] + area[3] - r[1] - r[3] - r[20]);
		map.set(SIDES[i], { value: v === "-0px" ? "0px" : v,
			priority: "" });
	});
}

/** Put sizes in pixels where the layout knows them. */
function usedValues(pseudo, map) {
	const value = n => map.has(n) ? map.get(n).value : "";
	const set = (n, v) => map.set(n, { value: v, priority: "" });
	for (const [n, d] of map) {
		const m = /^(-?[\d.]+)(px|pt|pc|in|cm|mm|q)$/.exec(d.value);
		if (m !== null && m[2] !== "px")
			set(n, +(m[1] * UNITS[m[2]]).toFixed(4) + "px");
	}
	if (value("float") !== "none" && value("float") !== "" ||
			/absolute|fixed/.test(value("position")))
		if (/^(inline|table-cell|table-row)/.test(value("display")))
			set("display", "block");
	const size = parseFloat(value("font-size"));
	for (const [n, d] of map) {
		const m = /^(-?[\d.]+)em$/.exec(d.value);
		if (m !== null)
			set(n, +(m[1] * size).toFixed(4) + "px");
	}
	for (const s of SIDES) {
		const width = "border-" + s + "-width";
		const style = value("border-" + s + "-style");
		if (style === "none" || style === "hidden" || style === "")
			set(width, "0px");
	}
	for (const n of DRAWN)
		if (map.has(n) && value(n) !== "none")
			set(n, drawnValue(n, value(n), map));
	set("list-style", [value("list-style-position"),
		value("list-style-image"), value("list-style-type")].filter(
		x => !/^(outside|disc|none)$/.test(x)).join(" ") ||
		(value("list-style-type") === "none" ? "none" : "outside"));
	if (pseudo && !/marker/.test(pseudo) && value("content") === "normal")
		set("content", "none");
	const line = /^([\d.]+)(%?)$/.exec(value("line-height"));
	if (line !== null)
		set("line-height", +(line[1] * size / (line[2] ? 100 : 1))
			.toFixed(4) + "px");
	const weight = value("font-weight");
	if (weight === "normal" || weight === "bold")
		set("font-weight", weight === "bold" ? "700" : "400");
	if (Object.hasOwn(WIDTHS, value("font-stretch")))
		set("font-stretch", WIDTHS[value("font-stretch")] + "%");
	for (const n of ["font-feature-settings", "font-variation-settings"])
		if (value(n).includes(","))
			set(n, sortedSettings(value(n)));
}

/** Put values in a map that depend on the place and size of an element. */
function placedValues(e, pseudo, map) {
	const value = n => map.has(n) ? map.get(n).value : "";
	const set = (n, v) => map.set(n, { value: v, priority: "" });
	const r = pseudo ? null : $.rect(e);
	if (r !== null && value("display") !== "inline") {
		const whole = value("box-sizing") === "border-box";
		set("width", r[2] - (whole ? 0 : r[5] + r[7] + r[9] + r[11]) +
			"px");
		set("height", r[3] - (whole ? 0 : r[4] + r[6] + r[8] + r[10]) +
			"px");
		SIDES.forEach((s, i) => {
			set("padding-" + s, r[8 + i] + "px");
			set("border-" + s + "-width", r[4 + i] + "px");
			if (!value("margin-" + s).endsWith("px"))
				set("margin-" + s, r[18 + i] + "px");
		});
	}
	if (r !== null)
		usedInsets(e, r, map);
}

/* Style sheets */

/**
 * Cut style sheet text into rules.
 *
 * Each one is a pair of what is before the block and the block. The block is
 * null if there is none. Inside of a style rule, declarations are pairs of null
 * and their text.
 */
function parseRules(text, nested = false) {
	const rules = [];
	let i = 0;
	text = withoutComments(text).replace(/<!--|-->/g, "");
	while (i < text.length) {
		let depth = 0, quote = "", brace = -1, j = i;
		const custom = nested && /^\s*--/.test(text.slice(i, i + 99));
		for (; j < text.length; j++) {
			const c = text[j];
			if (c === "\\") {
				j++;
			} else if (quote !== "") {
				if (c === quote || c === "\n")
					quote = "";
			} else if (c === '"' || c === "'") {
				quote = c;
			} else if (c === "(" || c === "[") {
				depth++;
			} else if (c === ")" || c === "]") {
				depth = Math.max(0, depth - 1);
			} else if (c === "{") {
				if (depth++ === 0 && !custom)
					brace = j;
			} else if (c === "}") {
				if (--depth <= 0 && !custom)
					break;
			} else if (c === ";" && depth === 0) {
				break;
			}
		}
		const head = text.slice(i, brace < 0 ? j : brace).trim();
		if (brace >= 0)
			rules.push([head, text.slice(brace + 1, j)]);
		else if (nested && head !== "" && !head.startsWith("@"))
			rules.push([null, head]);
		else if (head !== "" && (text[j] === ";" || /^@layer/i
				.test(head)))
			rules.push([head, null]);
		i = j + 1;
	}
	return rules;
}

/** Join the declarations of a style rule that follow each other. */
function joinDeclarations(rules) {
	const out = [];
	for (const r of rules) {
		const last = out[out.length - 1];
		if (r[0] === null && last && last[0] === null)
			last[1] += ";" + r[1];
		else
			out.push(r.slice());
	}
	return out;
}

class CSSRule {
	constructor(key) {
		if (key !== STATE)
			illegal();
	}
	get type() { return 0; }
	get parentStyleSheet() { return this[STATE].sheet; }
	get parentRule() { return this[STATE].parent; }
	get cssText() { return this[STATE].text; }
	set cssText(v) {}
}
constants(CSSRule, { STYLE_RULE: 1, CHARSET_RULE: 2, IMPORT_RULE: 3,
	MEDIA_RULE: 4, FONT_FACE_RULE: 5, PAGE_RULE: 6, KEYFRAMES_RULE: 7,
	KEYFRAME_RULE: 8, NAMESPACE_RULE: 10, COUNTER_STYLE_RULE: 11,
	SUPPORTS_RULE: 12 });
class CSSGroupingRule extends CSSRule {
	get cssRules() { return ruleList(this[STATE]); }
	insertRule(text, at = 0) { return insertRule(this[STATE], text, at); }
	deleteRule(at) { deleteRule(this[STATE], at); }
	get cssText() {
		return this[STATE].head + " {\n" + rulesOf(this[STATE])
			.map(r => "  " + r.cssText + "\n").join("") + "}";
	}
}

class CSSFontFaceDescriptors extends CSSStyleDeclaration {}
for (const name of ["src", "unicode-range", "ascent-override",
		"descent-override", "line-gap-override", "size-adjust"]) {
	const d = {
		get() { return this.getPropertyValue(name); },
		set(v) { this.setProperty(name, v); },
		enumerable: true, configurable: true
	};
	Object.defineProperty(CSSFontFaceDescriptors.prototype, name, d);
	Object.defineProperty(CSSFontFaceDescriptors.prototype,
		name.replace(/-([a-z])/g, (_, c) => c.toUpperCase()), d);
}

/** Get the object for the declarations of a rule. */
function ruleStyle(rule, s) {
	const Class = rule instanceof CSSFontFaceRule && rule.type === 5 ?
		CSSFontFaceDescriptors : CSSStyleDeclaration;
	return s.style || (s.style = new Class(STATE,
		() => declarationsOf(s), text => {
			rulesOf(s);
			s.declarations = text;
			s.changed();
		}, rule));
}
class CSSStyleRule extends CSSGroupingRule {
	get type() { return 1; }
	get selectorText() { return this[STATE].head; }
	set selectorText(v) {
		const text = checkSelector(String(v), isNested(this[STATE]
			.parent));
		if (text === null)
			return;
		this[STATE].head = text;
		this[STATE].changed();
	}
	get style() { return ruleStyle(this, this[STATE]); }
	set style(v) { this.style.cssText = v; }
	get cssText() {
		const text = this.style.cssText, rules = rulesOf(this[STATE]);
		if (rules.length === 0)
			return this.selectorText + " { " + text +
				(text === "" ? "" : " ") + "}";
		return this.selectorText + " {\n" + (text === "" ? "" :
			"  " + text + "\n") + rules.map(r => "  " +
			r.cssText + "\n").join("") + "}";
	}
}
class CSSNestedDeclarations extends CSSRule {
	get style() { return ruleStyle(this, this[STATE]); }
	set style(v) { this.style.cssText = v; }
	get cssText() { return this.style.cssText; }
}
class CSSFontFaceRule extends CSSRule {
	get type() { return 5; }
	get style() { return ruleStyle(this, this[STATE]); }
	set style(v) { this.style.cssText = v; }
	get cssText() {
		return this[STATE].head + " { " + this.style.cssText + " }";
	}
}
/** Get the text that a name or a string with escapes stands for. */
function readEscapes(text) {
	return text.replace(/\\(?:([0-9a-f]{1,6})\s?|\n|([^]))/gi,
		(all, code, c) => code === undefined ? c || "" :
			String.fromCodePoint(Number.parseInt(code, 16) ||
			0xfffd));
}

/** Read the declarations of an @property rule. */
function propertyParts(body) {
	const parts = { syntax: "*", inherits: true, initial: null };
	for (const text of splitOutside(body || "", ";")) {
		const m = /^\s*([\w-]+)\s*:\s*([^]*?)\s*$/.exec(text);
		if (m === null)
			continue;
		const name = m[1].toLowerCase();
		if (name === "inherits" && /^(true|false)$/i.test(m[2]))
			parts.inherits = m[2].toLowerCase() === "true";
		else if (name === "initial-value" && $.checkType("*", m[2]) === 0)
			parts.initial = m[2];
		else if (name === "syntax" && /^("([^"\\]|\\[^])*"|'([^'\\]|\\[^])*')$/
				.test(m[2]) && $.checkType(readEscapes(m[2]
				.slice(1, -1))) === 0)
			parts.syntax = readEscapes(m[2].slice(1, -1));
	}
	return parts;
}
class CSSPropertyRule extends CSSRule {
	get type() { return 0; }
	get name() { return readEscapes(this[STATE].head.slice(9).trim()); }
	get syntax() { return propertyParts(this[STATE].body).syntax; }
	get inherits() { return propertyParts(this[STATE].body).inherits; }
	get initialValue() { return propertyParts(this[STATE].body).initial; }
	get cssText() {
		const p = propertyParts(this[STATE].body);
		return "@property " + CSS.escape(this.name) + " { syntax: " +
			cssString(p.syntax) + "; inherits: " + p.inherits +
			"; " + (p.initial === null ? "" : "initial-value: " +
			p.initial + "; ") + "}";
	}
}

/** Give a custom property a type. */
function registerProperty(doc, definition) {
	if (definition === null || typeof definition !== "object" ||
			definition.name === undefined)
		throw new TypeError("a property needs a name");
	const name = String(definition.name);
	const syntax = definition.syntax === undefined ? "*" :
		String(definition.syntax);
	const inherits = definition.inherits === undefined ? true :
		Boolean(definition.inherits);
	const initial = definition.initialValue === undefined ? null :
		String(definition.initialValue).trim();
	if (!/^--[^]/.test(name) || $.checkType(syntax) !== 0 ||
			(initial !== null && $.checkType(syntax, initial) !==
			0))
		throw domError(12);
	const d = $.data(doc);
	if (!d.propertySheet) {
		d.propertySheet = new CSSStyleSheet();
		d.propertySheet[STATE].users.add(doc);
		d.properties = new Map();
		adoptedSheets(doc);
	}
	if (d.properties.has(name))
		throw domError(13);
	d.properties.set(name, "@property " + CSS.escape(name) + "{syntax:" +
		cssString(syntax) + ";inherits:" + inherits + (initial === null ?
		"" : ";initial-value:" + initial) + "}");
	replaceText(d.propertySheet[STATE], [...d.properties.values()]
		.join("\n"));
}
class CSSCounterStyleRule extends CSSRule {
	get type() { return 11; }
	get name() { return this[STATE].head.replace(/^\S+\s+/, ""); }
	set name(v) {
		v = String(v);
		if (!/^-?(?:[a-z_\u0080-\uffff]|\\.|-(?=[\w-]))(?:[\w\u0080-\uffff-]|\\.)*$/i
				.test(v) || WIDE.test(v) || /^none$/i.test(v))
			return;
		this[STATE].head = "@counter-style " + v;
		this[STATE].changed();
	}
	get cssText() {
		return this[STATE].head + " { " + counterParts(this[STATE].body)
			.map(([name, value]) => name + ": " + value + "; ")
			.join("") + "}";
	}
}

/** Read the descriptors of an @counter-style rule. */
function counterParts(body) {
	return splitOutside(withoutComments(body || ""), ";").map(text =>
		/^\s*([\w-]+)\s*:\s*([^]*?)\s*$/.exec(text)).filter(m =>
		m !== null && COUNTER_PARTS.includes(m[1].toLowerCase()))
		.map(m => [m[1].toLowerCase(), m[2].replace(/\s+/g, " ")]);
}
const COUNTER_PARTS = ["system", "symbols", "additive-symbols", "negative",
	"prefix", "suffix", "range", "pad", "speak-as", "fallback"];
for (const part of COUNTER_PARTS)
	Object.defineProperty(CSSCounterStyleRule.prototype, part.replace(
		/-([a-z])/g, (_, c) => c.toUpperCase()), {
		get() {
			return counterParts(this[STATE].body).findLast(d =>
				d[0] === part)?.[1] ?? "";
		},
		set(v) {
			const s = this[STATE];
			v = String(v).trim();
			if (v === "" || /[;{}]/.test(v))
				return;
			s.body = [...counterParts(s.body).filter(d =>
				d[0] !== part), [part, v]].map(d =>
				d.join(":")).join(";");
			s.changed();
		},
		enumerable: true, configurable: true
	});
class CSSPageRule extends CSSFontFaceRule {
	get type() { return 6; }
	get selectorText() { return this[STATE].head.slice(5).trim(); }
}
class CSSImportRule extends CSSRule {
	get type() { return 3; }
	get href() {
		const m = /url\(\s*["']?(.*?)["']?\s*\)|["'](.*?)["']/
			.exec(this[STATE].head);
		return m === null ? "" : m[1] || m[2];
	}
	get media() {
		const s = this[STATE];
		return s.media || (s.media = mediaList(() => importParts(s.head)
			.media, v => {
				const old = importParts(s.head).media;
				s.head = s.head.slice(0, s.head.length -
					old.length).trim() + " " + v;
				s.changed();
			}));
	}
	set media(v) { this.media.mediaText = v; }
	get styleSheet() { return importedSheet(this); }
	get layerName() {
		const m = importParts(this[STATE].head).layer;
		return m === undefined ? null : m;
	}
	get supportsText() {
		const m = importParts(this[STATE].head).supports;
		return m === undefined ? null : m;
	}
	get cssText() {
		const p = importParts(this[STATE].head);
		return "@import url(" + cssString(this.href) + ")" +
			(p.layer === undefined ? "" : p.layer === "" ?
			" layer" : " layer(" + p.layer + ")") +
			(p.supports === undefined ? "" : " supports(" +
			p.supports + ")") + (p.media === "" ? "" : " " +
			p.media) + ";";
	}
}

/** Take the parts of an @import rule after the address. */
function importParts(head) {
	const parts = {};
	let rest = head.replace(
		/^@import\s*(url\(\s*("[^"]*"|'[^']*'|[^)]*)\s*\)|"[^"]*"|'[^']*')\s*/i,
		"");
	const m = /^layer(?:\(\s*([^()]*?)\s*\)|(?![\w(-]))\s*/i.exec(rest);
	if (m !== null && (m[1] === undefined || layerNames(m[1]) !== null)) {
		parts.layer = m[1] || "";
		rest = rest.slice(m[0].length);
	}
	if (/^supports\(/i.test(rest)) {
		let depth = 0, i = 8;
		do {
			depth += rest[i] === "(" ? 1 : rest[i] === ")" ? -1 : 0;
			i++;
		} while (i < rest.length && depth > 0);
		parts.supports = rest.slice(9, i - 1).trim();
		rest = rest.slice(i).trim();
	}
	parts.media = rest;
	return parts;
}

/** Get the name at the start of a container condition, or "". */
function containerName(text) {
	const m = /^(?!not(?:\s|$))(?:[\w\u0080-\uffff-]|\\.)+(?!\()(?=\s|$)/i
		.exec(text);
	return m === null ? "" : m[0];
}

/** Write a condition of a group in its usual form. */
function plainCondition(text) {
	return text.replace(/("[^"]*"|'[^']*')|\s*(<=|>=|[<>=:,]|(?<=[\d)]\s*)\/)\s*|(\()\s+|\s+(\))|(--[\w-]+)|\b(and|or|not|style|scroll-state|selector|only)\b(?=[\s(])|([a-z-]+)(?=\s*(?:[:<>=)]))/gi,
		(all, string, sign, open, close, custom, word, name) =>
			string || custom || open || close ||
			(sign === ":" || sign === "," ? sign + " " :
			sign !== undefined ? " " + sign + " " :
			(word || name).toLowerCase()));
}

/** Get the names in an @layer rule, or null if they are not valid. */
function layerNames(text) {
	const names = text.split(",").map(n => n.trim());
	const part = /^-?(?:[a-z_\u0080-\uffff]|\\.|-(?=[\w-]))(?:[\w\u0080-\uffff-]|\\.)*$/i;
	return names.every(n => n.split(".").every(p => part.test(p) &&
		!WIDE.test(p) && !/^default$/i.test(p))) ? names : null;
}
/** Get the prefix and the address of an @namespace rule, or null. */
function namespaceParts(head) {
	const m = /^@namespace\s*(?:([\w\u0080-\uffff-]+)\s*(?=["'\s])|(?=["'\s]|url\())\s*(?:url\(\s*(["']?)(.*?)\2\s*\)|"([^"]*)"|'([^']*)')\s*$/i
		.exec(head);
	return m === null ? null : [m[1] || "", m[3] ?? m[4] ?? m[5]];
}

/** Write a text as a string of a style sheet. */
function cssString(text) {
	return '"' + text.replace(/["\\]/g, "\\$&").replace(/[\0-\x1f\x7f]/g,
		c => c === "\0" ? "\ufffd" : "\\" + c.charCodeAt(0)
		.toString(16) + " ") + '"';
}

class CSSCharsetRule extends CSSRule {
	get type() { return 2; }
	get encoding() { return this[STATE].head.replace(/^.*?"|"$/g, ""); }
	get cssText() { return this[STATE].head + ";"; }
}
class CSSNamespaceRule extends CSSRule {
	#parts() { return namespaceParts(this[STATE].head); }
	get type() { return 10; }
	get prefix() { return this.#parts()[0]; }
	get namespaceURI() { return this.#parts()[1]; }
	get cssText() {
		const [prefix, uri] = this.#parts();
		return "@namespace " + (prefix === "" ? "" : prefix + " ") +
			"url(" + cssString(uri) + ");";
	}
}
class CSSConditionRule extends CSSGroupingRule {
	get conditionText() { return ""; }
}
class CSSMediaRule extends CSSConditionRule {
	get type() { return 4; }
	get conditionText() { return this[STATE].head.slice(6).trim(); }
	get media() {
		const s = this[STATE];
		return s.media || (s.media = mediaList(() =>
			s.head.slice(6).trim(), text => {
				s.head = "@media " + text;
				s.changed();
			}));
	}
	set media(v) { this.media.mediaText = v; }
}
class CSSSupportsRule extends CSSConditionRule {
	get type() { return 12; }
	get conditionText() { return this[STATE].head.slice(9).trim(); }
}
class CSSContainerRule extends CSSConditionRule {
	get conditionText() { return this[STATE].head.slice(10).trim(); }
	get conditions() {
		return Object.freeze(splitOutside(this.conditionText, ",")
			.map(text => {
				const name = containerName(text.trim());
				return Object.freeze({ name, query: text.trim()
					.slice(name.length).trim() });
			}));
	}
	get containerName() {
		const all = this.conditions;
		return all.length === 1 ? all[0].name : "";
	}
	get containerQuery() {
		const all = this.conditions;
		return all.length === 1 ? all[0].query : "";
	}
}
class CSSLayerBlockRule extends CSSGroupingRule {
	get name() { return this[STATE].head.slice(6).trim(); }
	get cssText() {
		const rules = rulesOf(this[STATE]);
		return this[STATE].head + " {\n" + rules.map(r => "  " +
			r.cssText + "\n").join("") + "}";
	}
}
/** Get the selectors of an @scope rule in the usual form, null if wrong. */
function scopeParts(text, kind) {
	const m = /^(?:\(((?:[^()]|\((?:[^()]|\((?:[^()]|\([^()]*\))*\))*\))*)\)\s*)?(?:to\s*\(([^]*)\))?$/i
		.exec(text);
	if (m === null)
		return null;
	const [start, end] = [m[1], m[2]].map((part, i) => {
		if (part === undefined)
			return null;
		const list = checkSelector(part, i === 0 && kind !== "scope" ?
			"" : "scope");
		return list === null || /::|:(before|after|first-l)/i.test(
			list.replace(/"[^"]*"/g, "")) ? undefined : list;
	});
	return start === undefined || end === undefined ? null :
		{ start, end };
}
class CSSScopeRule extends CSSGroupingRule {
	get cssText() {
		return this[STATE].head + " {\n" + rulesOf(this[STATE])
			.map(r => "  " + r.cssText + "\n").join("") + "}";
	}
	get start() { return scopeParts(this[STATE].head.slice(6).trim(),
		"scope").start; }
	get end() { return scopeParts(this[STATE].head.slice(6).trim(),
		"scope").end; }
}
class CSSLayerStatementRule extends CSSRule {
	get nameList() {
		return Object.freeze(layerNames(this[STATE].head.slice(6)));
	}
	get cssText() { return "@layer " + this.nameList.join(", ") + ";"; }
}
class CSSStartingStyleRule extends CSSGroupingRule {}
class CSSKeyframeRule extends CSSRule {
	get type() { return 8; }
	get keyText() { return this[STATE].head; }
	set keyText(v) {
		const text = keyPlaces(String(v));
		if (text === null)
			throw domError(12);
		this[STATE].head = text;
		this[STATE].changed();
	}
	get style() { return ruleStyle(this, this[STATE]); }
	set style(v) { this.style.cssText = v; }
	get cssText() {
		const text = this.style.cssText;
		return this.keyText + " { " + text + (text === "" ? "" :
			" ") + "}";
	}
}
class CSSKeyframesRule extends CSSRule {
	get type() { return 7; }
	get name() { return this[STATE].head.replace(/^\S+\s+/, ""); }
	set name(v) {
		this[STATE].head = "@keyframes " + v;
		this[STATE].changed();
	}
	get cssRules() { return ruleList(this[STATE]); }
	get length() { return rulesOf(this[STATE]).length; }
	appendRule(text) {
		const parsed = parseRules(String(text) + ";");
		const rule = parsed.length === 1 && !/\}\s*[^\s}]/.test(text) ?
			checkRule(parsed[0], this[STATE]) : null;
		if (rule) {
			rulesOf(this[STATE]).push(makeRule(rule,
				this[STATE].sheet, this, this[STATE].changed));
			this[STATE].changed();
		}
	}
	findRule(text) {
		const places = keyPlaces(String(text));
		return rulesOf(this[STATE]).filter(r => r.keyText === places)
			.pop() || null;
	}
	deleteRule(text) {
		const rules = rulesOf(this[STATE]);
		const at = rules.indexOf(this.findRule(text));
		if (at >= 0) {
			detachRules(rules.splice(at, 1));
			this[STATE].changed();
		}
	}
	get cssText() {
		return this[STATE].head + " { \n" + rulesOf(this[STATE])
			.map(r => "  " + r.cssText + "\n").join("") + "}";
	}
}

for (let i = 0; i < 100; i++)
	Object.defineProperty(CSSKeyframesRule.prototype, i, {
		get() { return rulesOf(this[STATE])[i]; }, configurable: true
	});

/** Write the places of a block of @keyframes, or null if not valid. */
function keyPlaces(text) {
	const places = text.split(",").map(p => p.trim().toLowerCase())
		.map(p => p === "from" ? "0%" : p === "to" ? "100%" : p);
	return places.every(p => /^\+?(\d+\.?\d*|\.\d+)(e[-+]?\d+)?%$/.test(p) &&
		parseFloat(p) <= 100) ? places.map(p => parseFloat(p) + "%")
		.join(", ") : null;
}
class CSSRuleList {
	get length() { return listItems(this).length; }
	item(i) { return listItems(this)[i] || null; }
}
hide(CSSRuleList.prototype, Symbol.iterator, Array.prototype[Symbol.iterator]);

/** Make a rule object from its two parts. */
function makeRule([head, body], sheet, parent, changed) {
	const kind = head === null ? null : /^@(-[a-z]+-)?([a-z-]+)/i
		.exec(head);
	const name = kind === null ? "" : kind[2].toLowerCase();
	const Class = head === null ? CSSNestedDeclarations :
		parent instanceof CSSKeyframesRule ? CSSKeyframeRule :
		kind === null ? CSSStyleRule : {
		"font-face": CSSFontFaceRule, page: CSSPageRule,
		property: CSSPropertyRule, "counter-style": CSSCounterStyleRule,
		import: CSSImportRule, charset: CSSCharsetRule,
		namespace: CSSNamespaceRule, media: CSSMediaRule,
		supports: CSSSupportsRule, keyframes: CSSKeyframesRule,
		layer: body === null ? CSSLayerStatementRule :
		CSSLayerBlockRule, container: CSSContainerRule,
		scope: CSSScopeRule,
		"starting-style": CSSStartingStyleRule }[name] || CSSRule;
	const rule = new Class(STATE);
	const state = { head, body, sheet, parent, changed, rules: null, rule,
		declarations: null,
		text: body === null ? head + ";" : head + " {" + body + "}" };
	Object.defineProperty(rule, STATE, { value: state });
	return rule;
}

/** Tell what the selectors in a rule are relative to: "style" for a style
 * rule, "scope" for the root of a scope, or "". */
function isNested(rule) {
	for (; rule; rule = rule[STATE].parent) {
		if (rule instanceof CSSStyleRule)
			return "style";
		if (rule instanceof CSSScopeRule)
			return "scope";
	}
	return "";
}

/** Cut a list at the commas that are not in brackets. */
function cutList(text) {
	const parts = [""];
	let depth = 0;
	for (const c of text) {
		depth += "([".includes(c) ? 1 : ")]".includes(c) ? -1 : 0;
		if (c === "," && depth === 0)
			parts.push("");
		else
			parts[parts.length - 1] += c;
	}
	return parts;
}

/** Write a selector in the usual form. Returns null if it is not valid. */
function checkSelector(text, nested) {
	if (nested !== "style" && !/&|(^|,)\s*[>+~]/.test(text))
		return $.selector(text);
	const parts = cutList(text).map(part => {
		const m = /^\s*([>+~]?)\s*([^]*)$/.exec(part);
		let rest = $.selector(m[2].replace(/&([\w-]+)/g, "$1&")
			.replace(/&/g, ":state(nesting)"));
		if (rest === null || (m[1] !== "" && !nested))
			return null;
		rest = rest.replace(/([\w-]*):state\(nesting\)/g, "&$1");
		if (m[1] !== "")
			return (nested === "scope" ? "" : "& ") + m[1] + " " +
				rest;
		return nested === "style" && !rest.includes("&") ?
			"& " + rest : rest;
	});
	return parts.includes(null) ? null : parts.join(", ");
}

/** Write the start of a rule in the usual form. Returns null if the rule is
 * not valid in the sheet or group. */
function checkRule([head, body], s) {
	if (head === null)
		return isNested(s.rule) ? [head, body] : null;
	if (s.rule instanceof CSSKeyframesRule) {
		head = keyPlaces(head);
		return head === null || body === null ? null : [head, body];
	}
	if (!head.startsWith("@")) {
		if (body === null)
			return null;
		const text = checkSelector(head, isNested(s.rule));
		return text === null ? null : [text, body];
	}
	const m = /^(@[a-z-]+)\s*([^]*)$/i.exec(head);
	if (m === null)
		return null;
	const name = m[1].toLowerCase();
	const rest = m[2].replace(/\s+/g, " ").trim();
	if (name === "@layer") {
		const names = rest === "" ? [] : layerNames(rest);
		if (names === null || (body === null ? names.length === 0 :
				names.length > 1))
			return null;
		return [names.length === 0 ? name : name + " " +
			names.join(", "), body];
	}
	if (/^@(-webkit-)?keyframes$/.test(name) && (body === null ||
			!/^("([^"\\]|\\[^])+"|'([^'\\]|\\[^])+'|-?([a-z_]|[^\0-\x7f]|\\[^])([\w-]|[^\0-\x7f]|\\[^])*|--([\w-]|[^\0-\x7f]|\\[^])*)$/i
			.test(rest) || WIDE.test(rest) ||
			/^(none|default)$/i.test(rest)))
		return null;
	if (name === "@starting-style" && rest !== "")
		return null;
	if (/^@(media|supports|container|starting-style)$/.test(name)) {
		if (body === null)
			return null;
		const text = name === "@supports" || rest === "" ? rest :
			plainCondition(rest);
		if (name === "@container" && !$.supports("at-rule(@container " +
				text + ")"))
			return null;
		return [text === "" ? name : name + " " + text, body];
	}
	if (name === "@scope") {
		const parts = body === null ? null : scopeParts(rest,
			isNested(s.rule));
		return parts === null ? null : [name +
			(parts.start === null ? "" : " (" + parts.start + ")") +
			(parts.end === null ? "" : " to (" + parts.end + ")"),
			body];
	}
	if (isNested(s.rule))
		return null;
	if (name === "@charset")
		return null;
	if (name === "@property") {
		const p = propertyParts(body);
		if (body === null || !/^--(?:[\w\u0080-\uffff-]|\\[^])+$/
				.test(rest.replace(/(\\[0-9a-f]{1,6}) /gi,
				"$1")) || (p.initial !== null &&
				$.checkType(p.syntax, p.initial) !== 0))
			return null;
	}
	if (name === "@namespace" && (s.rule || body !== null ||
			namespaceParts(head) === null))
		return null;
	if (name === "@import" && (s.rule || body !== null || 
			!/^@import\s*(url\(\s*("[^"]*"|'[^']*'|[^)]*)\s*\)|"[^"]*"|'[^']*')/i
			.test(head)))
		return null;
	return [head, body];
}

/** Read the rules and declarations in a sheet or a group. */
function readRules(s) {
	const style = s.rule instanceof CSSStyleRule;
	const leaf = s.head === null || s.rule instanceof CSSFontFaceRule ||
		s.rule instanceof CSSKeyframeRule;
	let list;
	if (leaf) {
		s.declarations = s.body || "";
		s.rules = [];
		return;
	}
	list = parseRules(s.body || "", isNested(s.rule) !== "");
	if (isNested(s.rule))
		list = joinDeclarations(list);
	if (style)
		s.declarations = list.length > 0 && list[0][0] === null ?
			list.shift()[1] : "";
	s.rules = list.map(r => checkRule(r, s)).filter(Boolean)
		.map(r => makeRule(r, s.sheet, s.rule || null, s.changed))
		.filter(r => r[STATE].head !== null || r.style.length > 0);
}

/** Get the rules of a sheet or a group. */
function rulesOf(s) {
	if (s.rules === null)
		readRules(s);
	return s.rules;
}

/** Get the text of the declarations of a rule. */
function declarationsOf(s) {
	if (s.rules === null)
		readRules(s);
	return s.declarations;
}

/** Get the list object for the rules of a sheet or a group. */
function ruleList(s) {
	if (!s.list) {
		const list = Object.create(CSSRuleList.prototype);
		Object.defineProperty(list, STATE, { value: {
			get version() { return -1; }, set version(v) {},
			items: [], find: () => rulesOf(s) } });
		s.list = new Proxy(list, LIST_HANDLER);
	}
	return s.list;
}

/** Add a rule to a sheet or a group. */
function insertRule(s, text, at) {
	const rules = rulesOf(s);
	const nested = isNested(s.rule);
	let parsed = parseRules(String(text));
	at >>>= 0;
	if (at > rules.length)
		throw domError(1);
	if (parseRules(text + ";").length > Math.max(parsed.length, 1))
		throw domError(12);
	if (nested && (parsed.length === 0 || (parsed.length === 1 &&
			parsed[0][1] === null && parsed[0][0][0] !== "@")))
		parsed = joinDeclarations(parseRules(String(text), true));
	if (parsed.length !== 1)
		throw domError(12);
	const checked = checkRule(parsed[0], s);
	if (checked === null)
		throw domError(12);
	const rule = makeRule(checked, s.sheet, s.rule || null, s.changed);
	if (checked[0] === null && rule.style.length === 0)
		throw domError(12);
	const layer = r => r instanceof CSSLayerStatementRule;
	const early = r => r.type === 3 || r.type === 2 || layer(r);
	if (rule.type === 3 && (s.rule || !rules.slice(0, at).every(early)))
		throw domError(3);
	if (rule.type === 3 && s.made)
		throw domError(12);
	if (rule.type === 10 && (s.rule || !rules.slice(0, at).every(r =>
			early(r) || r.type === 10) || rules.slice(at)
			.some(r => r.type === 3)))
		throw domError(3);
	if (rule.type === 10 && rules.some(r => !early(r) && r.type !== 10))
		throw domError(11);
	if (rule.type !== 3 && !layer(rule) && rules.slice(at).some(r =>
			r.type === 3 || r.type === 10 && rule.type !== 10))
		throw domError(3);
	rules.splice(at, 0, rule);
	s.changed();
	return at;
}

/** Remove a rule from a sheet or a group. */
function deleteRule(s, at) {
	const rules = rulesOf(s);
	at >>>= 0;
	if (at >= rules.length)
		throw domError(1);
	if (rules[at].type === 10 && rules.some(r => r.type !== 3 &&
			r.type !== 10))
		throw domError(11);
	detachRules(rules.splice(at, 1));
	s.changed();
}

/** Forget the sheet and the group of rules that were removed. */
function detachRules(rules) {
	for (const r of rules || []) {
		r[STATE].sheet = null;
		r[STATE].parent = null;
		r[STATE].changed = () => {};
	}
}

class MediaList {
	get mediaText() { return this[STATE].find().join(", "); }
	set mediaText(v) { this[STATE].write(v === null ? "" : String(v)); }
	get length() { return this[STATE].find().length; }
	item(i) { return this[STATE].find()[i >>> 0] ?? null; }
	appendMedium(m) {
		needArguments(arguments, 1);
		m = plainCondition(String(m).trim());
		const list = this[STATE].find();
		if (!list.includes(m))
			this[STATE].write([...list, m].join(", "));
	}
	deleteMedium(m) {
		needArguments(arguments, 1);
		m = plainCondition(String(m).trim());
		const list = this[STATE].find();
		if (!list.includes(m))
			throw domError(8);
		this[STATE].write(list.filter(x => x !== m).join(", "));
	}
	toString() { return this.mediaText; }
}

/** Throw if a function was called with too few arguments. */
function needArguments(all, count) {
	if (all.length < count)
		throw new TypeError(count + " argument" + (count > 1 ? "s" :
			"") + " required, but only " + all.length +
			" present");
}

/** Make a list of media that reads and writes a text. */
function mediaList(read, write) {
	const list = Object.create(MediaList.prototype);
	Object.defineProperty(list, STATE, { value: {
		get version() { return -1; }, set version(v) {}, items: [],
		write, find: () => splitOutside(read(), ",").map(m =>
			plainCondition(m.trim())).filter(Boolean) } });
	return new Proxy(list, LIST_HANDLER);
}

class StyleSheet {
	get type() { return "text/css"; }
	get ownerNode() { return this[STATE].node; }
	get parentStyleSheet() {
		const rule = this[STATE].owner;
		return rule ? rule.parentStyleSheet : null;
	}
	get href() {
		const s = this[STATE];
		return s.href || (s.node !== null && s.node.localName ===
			"link" ? s.node.href : null);
	}
	get title() {
		const s = this[STATE];
		return s.node === null || s.node.localName === "link" &&
			!s.node.isConnected ? null :
			s.node.getAttribute("title") || null;
	}
	get media() {
		const s = this[STATE];
		if (s.owner)
			return s.owner.media;
		if (s.list2 === undefined)
			s.list2 = mediaList(() => s.node === null ? s.media :
				s.node.getAttribute("media") || "", v => {
				if (s.node !== null)
					s.node.setAttribute("media", v);
				s.media = v;
				s.changed();
			});
		return s.list2;
	}
	set media(v) { this.media.mediaText = v; }
	get disabled() { return this[STATE].disabled; }
	set disabled(v) {
		this[STATE].disabled = !!v;
		this[STATE].changed();
	}
}

/** Throw if a script of this page may not read the rules of a sheet. */
function checkOrigin(s) {
	if (s.foreign)
		throw domError(18);
	return s;
}

/** Get the state of a sheet that a script made, or throw. */
function ownSheet(sheet) {
	const s = sheet[STATE];
	if (!s.made || s.busy)
		throw new DOMException("The sheet can not be replaced",
			"NotAllowedError");
	return s;
}

/** Give a sheet that a script made a new text. */
function replaceText(s, text) {
	detachRules(s.rules);
	s.body = text;
	s.rules = null;
	const rules = rulesOf(s);
	s.rules = rules.filter(r => r.type !== 3);
	s.changed();
}

class CSSStyleSheet extends StyleSheet {
	constructor(options = {}) {
		super();
		const s = makeSheet(this, null, "")[STATE];
		const media = options.media;
		s.made = true;
		s.media = media === undefined ? "" : media instanceof MediaList ?
			media.mediaText : String(media);
		s.disabled = !!options.disabled;
	}
	get ownerRule() { return this[STATE].owner || null; }
	get cssRules() { return ruleList(checkOrigin(this[STATE])); }
	get rules() { return this.cssRules; }
	insertRule(text, at = 0) {
		needArguments(arguments, 1);
		const s = checkOrigin(this[STATE]);
		if (s.busy)
			ownSheet(this);
		return insertRule(s, text, at);
	}
	deleteRule(at) {
		needArguments(arguments, 1);
		const s = checkOrigin(this[STATE]);
		if (s.busy)
			ownSheet(this);
		deleteRule(s, at);
	}
	addRule(selector, style, at = this.cssRules.length) {
		this.insertRule(selector + "{" + style + "}", at);
		return -1;
	}
	removeRule(at = 0) { this.deleteRule(at); }
	replaceSync(text) {
		needArguments(arguments, 1);
		replaceText(ownSheet(this), String(text));
	}
	replace(text) {
		if (arguments.length === 0)
			return Promise.reject(new TypeError(
				"1 argument required"));
		try {
			const s = ownSheet(this);
			text = String(text);
			s.busy = true;
			return Promise.resolve().then(() => {
				s.busy = false;
				replaceText(s, text);
				return this;
			});
		} catch (e) {
			return Promise.reject(e);
		}
	}
}

const pendingSheets = new Set();
const adoptingDocuments = new Set();

/** Ask the browser to read the changed sheets before the next layout. */
function notePending(set, value) {
	if (pendingSheets.size + adoptingDocuments.size === 0)
		$.sheetsPending();
	set.add(value);
}

/** Write the rules of a sheet as the browser has to read them. */
function sheetSource(s) {
	return s.disabled ? "" : rulesOf(s).map(r => r.type === 3 &&
		r[STATE].child && r[STATE].child[STATE].touched ?
		r.cssText.replace(/url\("(?:[^"\\]|\\.)*"\)/, () => "url(" +
		'"data:text/css,' + encodeURIComponent(sheetSource(r[STATE]
		.child[STATE])) + '")') : r.cssText).join("\n");
}

let sheetKeys = 0;

/** Give the changed sheets to the browser. */
handlers.sheets = () => {
	const states = [...pendingSheets], docs = [...adoptingDocuments];
	pendingSheets.clear();
	adoptingDocuments.clear();
	for (const s of states)
		$.setSheet(s.node, sheetSource(s));
	for (const doc of docs) {
		const d = $.data(doc);
		const list = d.adopted.concat(d.fontSheet || [],
			d.propertySheet || []).map(sheet =>
			sheet[STATE]);
		const last = d.adoptedLast || [];
		list.forEach((s, i) => {
			if (last[i] && last[i][0] === s && last[i][1] ===
					s.version)
				return;
			if (s.keyOf !== s.version) {
				s.keyOf = s.version;
				s.key = ++sheetKeys;
			}
			if ($.adoptSheet(doc, i, s.key))
				return;
			const text = sheetSource(s);
			$.adoptSheet(doc, i, s.key, s.media === "" ? text :
				"@media " + s.media + "{" + text + "}");
		});
		if (last.length > list.length)
			$.adoptSheet(doc, list.length, 0);
		d.adoptedLast = list.map(s => [s, s.version]);
	}
};

/** Fill the state of a sheet object. */
function makeSheet(sheet, node, body) {
	const state = { node, body, sheet, rules: null, disabled: false,
		media: "", version: 0, users: new Set(),
		changed() {
			state.version++;
			state.touched = true;
			if (state.owner)
				state.owner[STATE].changed();
			for (const doc of state.users)
				notePending(adoptingDocuments, doc);
			if (node !== null)
				notePending(pendingSheets, state);
		} };
	Object.defineProperty(sheet, STATE, { value: state });
	return sheet;
}

/** Test if an address belongs to another site than the page. */
function isForeign(url) {
	try {
		const u = new URL(url);
		return u.protocol !== "data:" && u.origin !==
			window.location.origin;
	} catch (e) {
		return false;
	}
}

/** Get the sheet of an @import rule, or null. */
function importedSheet(rule) {
	const s = rule[STATE], path = [];
	let r = rule, node = null;
	if (s.child !== undefined)
		return s.child;
	while (r) {
		const top = r[STATE].sheet;
		if (!top)
			return null;
		path.unshift(rulesOf(top[STATE]).filter(x => x.type === 3)
			.indexOf(r));
		node = top[STATE].node;
		r = top[STATE].owner;
	}
	const text = node === null ? null : $.sheetText(node, ...path);
	if (text === null)
		return null;
	s.child = makeSheet(Object.create(CSSStyleSheet.prototype), null, text);
	s.child[STATE].owner = rule;
	s.child[STATE].href = $.sheetText(node, ...path, "url");
	s.child[STATE].foreign = isForeign(s.child[STATE].href);
	return s.child;
}

/** Take away the sheet that an element has. */
function dropSheet(d) {
	if (d.sheet) {
		d.sheet[STATE].node = null;
		pendingSheets.delete(d.sheet[STATE]);
	}
	d.sheet = null;
}

/** Get the style sheet of an element, or null. */
function sheetOf(e) {
	const d = $.data(e);
	if (!e.isConnected) {
		dropSheet(d);
		return null;
	}
	if (e.localName === "link") {
		const serial = /(^|\s)stylesheet(\s|$)/i.test(e.rel) &&
			!e.disabled ? $.sheetSerial(e) : 0;
		if (serial === 0) {
			dropSheet(d);
			return null;
		}
		if (!d.sheet || d.sheetSerial !== serial) {
			dropSheet(d);
			d.sheetSerial = serial;
			d.sheet = makeSheet(Object.create(
				CSSStyleSheet.prototype), e,
				$.sheetText(e) || "");
			d.sheet[STATE].foreign = isForeign(e.href) &&
				e.crossOrigin === null;
		}
		return d.sheet;
	}
	if (!/^(text\/css)?$/i.test(e.getAttribute("type") || ""))
		return null;
	const text = e.textContent;
	if (!d.sheet || d.sheetText !== text) {
		dropSheet(d);
		d.sheetText = text;
		d.sheet = makeSheet(Object.create(CSSStyleSheet.prototype), e,
			text);
	}
	return d.sheet;
}

/** Get the list of sheets that scripts gave to a document. */
function adoptedSheets(doc) {
	const d = $.data(doc);
	if (d.adoptedProxy)
		return d.adoptedProxy;
	d.adopted = [];
	d.adoptedProxy = new Proxy(d.adopted, {
		defineProperty(list, name, what) {
			if (toIndex(name) >= 0) {
				const sheet = what.value;
				if (!(sheet instanceof CSSStyleSheet))
					throw new TypeError(
						"Not a CSSStyleSheet");
				ownSheetOnly(sheet);
				if (toIndex(name) > list.length)
					return false;
				sheet[STATE].users.add(doc);
			}
			notePending(adoptingDocuments, doc);
			return Reflect.defineProperty(list, name, what);
		},
		deleteProperty(list, name) {
			notePending(adoptingDocuments, doc);
			return toIndex(name) === list.length - 1 ?
				(list.length--, true) :
				Reflect.deleteProperty(list, name);
		}
	});
	return d.adoptedProxy;
}

/** Throw if a sheet was not made by a script. */
function ownSheetOnly(sheet) {
	if (!sheet[STATE].made)
		throw new DOMException("The sheet was not made by a script",
			"NotAllowedError");
}

/** Replace the list of sheets that scripts gave to a document. */
function adoptSheets(doc, sheets) {
	const all = [...sheets], list = adoptedSheets(doc);
	for (const s of all) {
		if (!(s instanceof CSSStyleSheet))
			throw new TypeError("Not a CSSStyleSheet");
		ownSheetOnly(s);
	}
	for (const s of $.data(doc).adopted)
		s[STATE].users.delete(doc);
	list.length = 0;
	list.push(...all);
}

class StyleSheetList {
	get length() { return listItems(this).length; }
	item(i) { return listItems(this)[i] || null; }
}
hide(StyleSheetList.prototype, Symbol.iterator,
	Array.prototype[Symbol.iterator]);

/** Get the list of the style sheets of a document. */
function sheetList(doc) {
	const d = $.data(doc);
	return d.sheets || (d.sheets = liveList(StyleSheetList, () =>
		$.queryAll(doc, "style,link").map(sheetOf).filter(Boolean)));
}

const CSS = {
	registerProperty(definition) {
		registerProperty(document, definition);
	},
	escape(v) {
		if (arguments.length === 0)
			throw new TypeError("An argument is missing");
		v = String(v);
		let out = "";
		for (let i = 0; i < v.length; i++) {
			const c = v.charCodeAt(i);
			if (c === 0)
				out += "\ufffd";
			else if (c < 32 || c === 127 || (c >= 48 && c <= 57 &&
					(i === 0 || (i === 1 &&
					v[0] === "-"))))
				out += "\\" + c.toString(16) + " ";
			else if (c >= 128 || /[\w-]/.test(v[i]) &&
					!(v === "-"))
				out += v[i];
			else
				out += "\\" + v[i];
		}
		return out;
	},
	supports(name, value) {
		needArguments(arguments, 1);
		if (value === undefined) {
			const s = /^\s*selector\(([^]*)\)\s*$/i.exec(name);
			if (s !== null && $.selector(s[1], false) !== null)
				return $.selector(s[1], true) !== null;
			const m = /^\s*\(?\s*([\w-]+)\s*:\s*(.*?)\)?\s*$/
				.exec(name);
			if (m === null || /[()]\s*(and|or)\s*\(/i.test(name))
				return $.supports(String(name)) ||
					$.supports("(" + name + ")");
			return CSS.supports(m[1], m[2]);
		}
		name = propertyName(name);
		value = String(value);
		if (/[^\w-]/.test(name) && !name.startsWith("--"))
			return false;
		if (name.startsWith("--"))
			return CUSTOM_NAME.test(name) && validText(value);
		if (REFERENCE.test(value))
			return known(name) && validText(value);
		return $.supports("(" + name + ":" + value + ")");
	}
};
Object.defineProperty(CSS, Symbol.toStringTag, { value: "CSS",
	configurable: true });

const CSS_CLASSES = { CSSStyleDeclaration, CSSRule, CSSStyleRule,
	CSSFontFaceRule, CSSCounterStyleRule, CSSFontFaceDescriptors, CSSPageRule, CSSImportRule, CSSCharsetRule,
	CSSNamespaceRule, CSSGroupingRule, CSSMediaRule, CSSSupportsRule,
	CSSConditionRule, CSSContainerRule, CSSLayerBlockRule, CSSScopeRule,
	CSSPropertyRule,
	CSSLayerStatementRule, CSSStartingStyleRule, CSSNestedDeclarations,
	CSSKeyframeRule,
	CSSKeyframesRule, CSSRuleList, MediaList, StyleSheet, CSSStyleSheet,
	StyleSheetList };
tag(...Object.values(CSS_CLASSES));
expose({ ...CSS_CLASSES, CSS });
hide(window, "getComputedStyle", function getComputedStyle(e, pseudo) {
	if (!$.isNode(e) || e.nodeType !== 1)
		throw new TypeError("Argument is not an Element");
	pseudo = pseudo === null || pseudo === undefined ? "" :
		String(pseudo);
	if (pseudo[0] !== ":")
		pseudo = "";
	else if (!PSEUDO.test(pseudo))
		return new CSSStyleDeclaration(STATE, () => new Map(), null,
			null, () => "");
	let version = -1, map = null;
	return new CSSStyleDeclaration(STATE, () => {
		if (map === null || version !== $.version()) {
			map = computedMap(e, pseudo || null);
			version = $.version();
		}
		return map;
	}, null, null, name => $.customProperty(e, pseudo || null, name),
		pseudo === "" ? name => map !== null && version ===
		$.version() ? null : wordOfStyle(e, name) : null);
});
