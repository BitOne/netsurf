const SIDES = ["top", "right", "bottom", "left"];
const LINE = ["width", "style", "color"];

/** Get the four side properties of a name. */
function sides(name, end = "") {
	return SIDES.map(s => name + "-" + s + end);
}

/** Get the start and end properties of a name. */
function ends(name, end = "") {
	return [name + "-start" + end, name + "-end" + end];
}

/** Longhands of the shorthands. A shorthand is always kept in these parts. */
const PARTS = {
	"grid-row": ["grid-row-start", "grid-row-end"],
	"grid-column": ["grid-column-start", "grid-column-end"],
	"grid-area": ["grid-row-start", "grid-column-start", "grid-row-end",
		"grid-column-end"],
	"grid-template": ["grid-template-rows", "grid-template-columns",
		"grid-template-areas"],
	"grid": ["grid-template-rows", "grid-template-columns",
		"grid-template-areas", "grid-auto-rows", "grid-auto-columns",
		"grid-auto-flow"],
	"place-content": ["align-content", "justify-content"],
	"place-items": ["align-items", "justify-items"],
	"place-self": ["align-self", "justify-self"],
	"flex": ["flex-grow", "flex-shrink", "flex-basis"],
	"flex-flow": ["flex-direction", "flex-wrap"],
	"gap": ["row-gap", "column-gap"],
	"container": ["container-name", "container-type"],
	"margin": sides("margin"),
	"padding": sides("padding"),
	"inset": SIDES,
	"contain-intrinsic-size": ["contain-intrinsic-width",
		"contain-intrinsic-height"],
	"scroll-margin": sides("scroll-margin"),
	"scroll-padding": sides("scroll-padding"),
	"overflow": ["overflow-x", "overflow-y"],
	"list-style": ["list-style-position", "list-style-image",
		"list-style-type"],
	"columns": ["column-width", "column-count"],
	"outline": ["outline-color", "outline-style", "outline-width"],
	"column-rule": LINE.map(l => "column-rule-" + l),
	"border-radius": ["border-top-left-radius", "border-top-right-radius",
		"border-bottom-right-radius", "border-bottom-left-radius"],
	"background": ["background-image", "background-position",
		"background-size", "background-repeat",
		"background-attachment", "background-origin",
		"background-clip", "background-color"],
	"mask": ["mask-image", "mask-position", "mask-size", "mask-repeat",
		"mask-origin", "mask-clip", "mask-composite", "mask-mode"],
	"font-variant": ["font-variant-ligatures", "font-variant-caps",
		"font-variant-alternates", "font-variant-numeric",
		"font-variant-east-asian", "font-variant-position",
		"font-variant-emoji"],
	"font-synthesis": ["font-synthesis-weight", "font-synthesis-style",
		"font-synthesis-small-caps", "font-synthesis-position"],
	"font": ["font-style", "font-variant-caps", "font-weight",
		"font-stretch", "font-size", "line-height", "font-family",
		"font-size-adjust", "font-kerning", "font-optical-sizing",
		"font-variant-ligatures", "font-variant-alternates",
		"font-variant-numeric", "font-variant-east-asian",
		"font-variant-position", "font-variant-emoji",
		"font-feature-settings", "font-language-override",
		"font-variation-settings"],
	"white-space": ["white-space-collapse", "text-wrap-mode"],
	"text-wrap": ["text-wrap-mode", "text-wrap-style"],
	"text-decoration": ["text-decoration-line",
		"text-decoration-thickness", "text-decoration-style",
		"text-decoration-color"],
	"text-emphasis": ["text-emphasis-style", "text-emphasis-color"],
	"transition": ["transition-property", "transition-duration",
		"transition-timing-function", "transition-delay",
		"transition-behavior"],
	"animation": ["animation-duration", "animation-timing-function",
		"animation-delay", "animation-iteration-count",
		"animation-direction", "animation-fill-mode",
		"animation-play-state", "animation-name"]
};
/** What the shorthand font sets the properties to that it does not name. */
const FONT_RESET = ["none", "auto", "auto", ...Array(9).fill("normal")];
for (const axis of ["inline", "block"]) {
	for (const name of ["margin", "padding", "inset", "scroll-margin",
			"scroll-padding"])
		PARTS[name + "-" + axis] = ends(name + "-" + axis);
	const edges = ends("border-" + axis);
	for (const l of LINE)
		PARTS["border-" + axis + "-" + l] = edges.map(x => x + "-" + l);
	for (const x of edges)
		PARTS[x] = LINE.map(l => x + "-" + l);
	PARTS["border-" + axis] = edges.flatMap(x => PARTS[x]);
}
for (const l of LINE)
	PARTS["border-" + l] = sides("border", "-" + l);
for (const s of SIDES)
	PARTS["border-" + s] = LINE.map(l => "border-" + s + "-" + l);
PARTS["border-image"] = ["source", "slice", "width", "outset", "repeat"]
	.map(l => "border-image-" + l);
PARTS.border = [...LINE.flatMap(l => PARTS["border-" + l]),
	...PARTS["border-image"]];

/** Shorthands that a property can be a part of, the longest first. */
const PART_OF = new Map();
for (const name of Object.keys(PARTS).sort((a, b) =>
		PARTS[b].length - PARTS[a].length))
	for (const part of PARTS[name])
		PART_OF.set(part, [...PART_OF.get(part) || [], name]);

/** Physical names for the logical ones, for text from left and from right. */
const PHYSICAL = new Map();
/** Start of the lines, end of a line, end of the lines and start of a line. */
const WAYS = { "horizontal-tb": ["top", "right", "bottom", "left"],
	"vertical-rl": ["right", "bottom", "left", "top"],
	"vertical-lr": ["left", "bottom", "right", "top"],
	"sideways-rl": ["right", "bottom", "left", "top"],
	"sideways-lr": ["left", "top", "right", "bottom"] };

/** Note the physical names of a logical one, for each way of the text. */
function logical(name, make) {
	PHYSICAL.set(name, Object.values(WAYS).flatMap(([a, b, c, d]) =>
		[make(a, b, c, d), make(a, d, c, b)]));
}
for (const m of ["", "min-", "max-"]) {
	logical(m + "inline-size", a => m + (a === "top" ? "width" : "height"));
	logical(m + "block-size", a => m + (a === "top" ? "height" : "width"));
}
logical("overflow-inline", a => a === "top" ? "overflow-x" : "overflow-y");
logical("overflow-block", a => a === "top" ? "overflow-y" : "overflow-x");
for (const [name, to, end] of [["margin", "margin-", ""],
		["padding", "padding-", ""], ["inset", "", ""],
		["scroll-margin", "scroll-margin-", ""],
		["scroll-padding", "scroll-padding-", ""],
		...LINE.map(l => ["border", "border-", "-" + l])]) {
	logical(name + "-block-start" + end, a => to + a + end);
	logical(name + "-block-end" + end, (a, b, c) => to + c + end);
	logical(name + "-inline-start" + end, (a, b, c, d) => to + d + end);
	logical(name + "-inline-end" + end, (a, b) => to + b + end);
}
for (const y of ["start", "end"])
	for (const x of ["start", "end"])
		logical(`border-${y}-${x}-radius`, (a, b, c, d) => {
			const v = y === "start" ? a : c, h = x === "start" ? d : b;
			return /top|bottom/.test(v) ? `border-${v}-${h}-radius` :
				`border-${h}-${v}-radius`;
		});

/** Get the physical name of a logical one for a computed style. */
function physicalName(name, map) {
	const way = Object.keys(WAYS).indexOf(map.get("writing-mode")?.value);
	return PHYSICAL.get(name)[Math.max(way, 0) * 2 +
		(map.get("direction")?.value === "rtl")];
}

const NUMBER_START = /^[-+.\d]|^(calc|min|max|clamp)\(/i;
const NUMBER = /^[-+]?(\d+\.?\d*|\.\d+)(e[-+]?\d+)?$/i;
const COLOR_NAME = /(^|-)color$/;
const KEEPS_CASE = /^(animation|transition|font-family|will-change|counter|content|quotes|page|view-transition|list-style|container|grid-(area|row|column|template))/;
const CHECKED = /^(font-(kerning|feature-settings|variation-settings|optical-sizing|variant(-.*)?|stretch|size-adjust|language-override|palette|synthesis(-.*)?)|grid(-(area|auto-|column|row|template).*)?|transform|transform-origin|translate|rotate|scale|aspect-ratio|object-fit|text-overflow|overflow-clip-margin|overflow-wrap|word-break|pointer-events|mix-blend-mode|background-blend-mode|isolation|(backdrop-)?filter|mask-(origin|clip|composite|mode)|appearance|line-clamp|clip-path|container(-name|-type)?|white-space(-collapse)?|text-(orientation|wrap(-mode|-style)?|align(-last)?|justify|indent|transform|decoration.*|underline-(offset|position)|emphasis.*|shadow)|tab-size|line-break|hyphens|hyphenate-character|contain(-intrinsic-(width|height|size))?|column-(count|width|fill|span|rule-.*)|break-(before|after|inside)|orphans|widows|scroll-(behavior|(margin|padding).*)|perspective(-origin)?|backface-visibility|transform-(style|box)|scrollbar-.*|caret-color|image-orientation|user-select|resize|content-visibility|text-box-(trim|edge)|border-image-(slice|width|outset|repeat)|outline-(color|offset|style)|accent-color|field-sizing|baseline-source)$/;
const ALIGNED = /^(align|justify)-(content|items|self)$/;
const WIDE = /^(inherit|initial|unset|revert|revert-layer)$/i;
const ALIASES = { "grid-gap": "gap", "grid-row-gap": "row-gap",
	"grid-column-gap": "column-gap", "word-wrap": "overflow-wrap",
	"font-width": "font-stretch" };
const BORDER_STYLES =
	/^(none|hidden|dotted|dashed|solid|double|groove|ridge|inset|outset)$/i;
/** Properties in which a number without unit is a length. */
const ZERO_IS_LENGTH = /^((min-|max-)?(width|height|inline-size|block-size)|top|right|bottom|left|(margin|padding|inset|scroll)-.*|border-.*(width|radius|spacing)|outline-(width|offset)|column-(width|gap)|column-rule-width|row-gap|flex-basis|(background|object|mask|perspective)-(position|origin|size)|font-size|text-indent|(letter|word)-spacing|stroke-(width|dashoffset)|perspective|(box|text)-shadow)$/;

/** Get the name that a property is kept under. */
function realName(name) {
	if (name.startsWith("-webkit-"))
		name = name.slice(8);
	return ALIASES[name] || name;
}

/** Close the brackets that a value leaves open. */
function closeBrackets(value) {
	if (!value.includes("("))
		return value;
	const open = [];
	let quote = "";
	for (let i = 0; i < value.length; i++) {
		const c = value[i];
		if (c === "\\")
			i++;
		else if (quote !== "")
			quote = c === quote ? "" : quote;
		else if (c === '"' || c === "'")
			quote = c;
		else if (c === "(" || c === "[")
			open.push(c === "(" ? ")" : "]");
		else if (c === open[open.length - 1])
			open.pop();
	}
	return quote !== "" ? value : value + open.reverse().join("");
}

/** Split a value into its words. */
function words(value) {
	return splitOutside(value.trim().replace(/\s+/g, " "), " ")
		.filter(w => w !== "");
}

/** Get the usual form of a value of an alignment property, or null. */
function alignment(name, value) {
	const v = value.toLowerCase().replace(/\s+/g, " ")
		.replace(/^first baseline$|^baseline first$/, "baseline")
		.replace(/^baseline last$/, "last baseline");
	const content = name.endsWith("content"), justify = name[0] === "j";
	if (v === "normal" || v === "stretch" || (v === "auto" &&
			name.endsWith("self")))
		return v;
	if (/^(last )?baseline$/.test(v))
		return content && justify ? null : v;
	if (content && /^space-(between|around|evenly)$/.test(v))
		return v;
	if (name === "justify-items" &&
			/^legacy( (left|right|center))?$|^(left|right|center) legacy$/
			.test(v))
		return v === "legacy" ? v : "legacy " +
			v.replace(/ ?legacy ?/, "");
	const m = /^((?:un)?safe )?(center|start|end|flex-start|flex-end|self-start|self-end|left|right)$/
		.exec(v);
	return m === null || (content && m[2].startsWith("self")) ||
		(!justify && /left|right/.test(m[2])) ? null : v;
}

const CALC_UNITS = { px: ["px", 1], pt: ["px", 4 / 3], pc: ["px", 16],
	in: ["px", 96], cm: ["px", 96 / 2.54], mm: ["px", 96 / 25.4],
	q: ["px", 96 / 101.6], ms: ["s", 0.001], s: ["s", 1], deg: ["deg", 1],
	grad: ["deg", 0.9], rad: ["deg", 180 / Math.PI], turn: ["deg", 360] };

/**
 * Work out what is in a calc() as far as this is possible.
 *
 * Gives a map from units to numbers, or null if there are other functions.
 */
function calcSum(text) {
	const tokens = text.match(/(?:\d+\.?\d*|\.\d+)(?:e[-+]?\d+)?(?:[a-z]+|%)?|[-+*\/()]|[a-z-]+|\S/gi) || [];
	let i = 0;
	const only = m => m.size === 0 ? 0 : m.size === 1 && m.has("") ?
		m.get("") : null;
	const scale = (m, n) => new Map([...m].map(([u, v]) => [u, v * n]));
	const value = () => {
		const t = tokens[i++];
		if (t === "-" || t === "+") {
			const v = value();
			return v === null || t === "+" ? v : scale(v, -1);
		}
		if (/^calc$/i.test(t))
			return value();
		if (t === "(") {
			const v = sum();
			return tokens[i++] === ")" ? v : null;
		}
		const m = /^([\d.]+(?:e[-+]?\d+)?)([a-z]+|%)?$/i.exec(t);
		if (m === null)
			return null;
		const unit = (m[2] || "").toLowerCase();
		const [u, n] = CALC_UNITS[unit] || [unit, 1];
		return new Map([[u, m[1] * n]]);
	};
	const product = () => {
		let v = value();
		while (v !== null && /^[*\/]$/.test(tokens[i])) {
			const op = tokens[i++], w = value();
			if (w === null)
				return null;
			const a = only(v), b = only(w);
			if (op === "/")
				v = b ? scale(v, 1 / b) : null;
			else
				v = b !== null ? scale(v, b) : a !== null ?
					scale(w, a) : null;
		}
		return v;
	};
	const sum = () => {
		const v = product();
		while (v !== null && /^[-+]$/.test(tokens[i])) {
			const sign = tokens[i++] === "-" ? -1 : 1;
			const w = product();
			if (w === null)
				return null;
			for (const [u, n] of w)
				v.set(u, (v.get(u) || 0) + sign * n);
		}
		return v;
	};
	const v = sum();
	return i < tokens.length ? null : v;
}

/** Write a calc() in its usual form. */
function plainCalc(text) {
	const v = calcSum(text);
	if (v === null || v.size === 0)
		return text.replace(/\s+/g, " ");
	const order = u => u === "" ? "0" : u === "%" ? "1" : "2" + u;
	const terms = [...v].sort((a, b) => order(a[0]) < order(b[0]) ? -1 : 1);
	let out = "";
	for (const [u, n] of terms) {
		const x = +n.toFixed(6);
		out += out === "" ? x + u : (x < 0 ? " - " : " + ") +
			Math.abs(x) + u;
	}
	return "calc(" + out + ")";
}

const MATH = /(^|[^\w-])((?:-webkit-)?calc|min|max|clamp|round|mod|rem|abs|sign|a?(?:sin|cos|tan)|atan2|pow|sqrt|hypot|log|exp)\(/i;

/** Rewrite every calc() and function like it of a value. */
function plainCalcs(value) {
	let out = "", from = 0;
	for (;;) {
		const m = MATH.exec(value.slice(from));
		if (m === null)
			return out + value.slice(from);
		const start = from + m.index + m[1].length;
		let depth = 0, end = start + m[2].length;
		for (; end < value.length; end++)
			if (value[end] === "(")
				depth++;
			else if (value[end] === ")" && --depth === 0)
				break;
		const text = value.slice(start, end + 1);
		const known = $.checkValue("math", text);
		if (known !== null && value.length === text.length)
			return known;
		out += value.slice(from, start) + (known ||
			(/calc$/i.test(m[2]) ? plainCalc(text) : text));
		from = end + 1;
	}
}

/** Get the usual form of a number, or of a length if it has a unit. */
function plainNumber(text, unit = "") {
	const m = /^([-+]?(?:\d+\.?\d*|\.\d+)(?:e[-+]?\d+)?)([a-z]*|%)$/i
		.exec(text);
	return m === null ? text : +(+m[1]).toFixed(6) + (m[2].toLowerCase() ||
		unit);
}

const VALUE_TOKEN = /("(?:[^"\\]|\\.)*"|'(?:[^'\\]|\\.)*'|url\([^)"']*\))|((?:rgb|hsl|hwb)a?\([^()]*\)|#[0-9a-f]{3,8}(?![\w-]))|(?<![\w.#-])([-+]?(?:\d+\.?\d*|\.\d+)(?:e[-+]?\d+)?(?:[a-z]+|%)?)(?![\w.])|(-?[a-z_][\w-]*)|\s*(,)\s*/gi;

/** Get the usual form of the names, strings and functions in a value. */
function plainWords(value) {
	const list = value.match(
		/"(?:[^"\\]|\\[^])*"|'(?:[^'\\]|\\[^])*'|(?:[^\s"'(),\/\\]|\\[^])+\(?|[(),\/]/g);
	let out = "";
	for (let w of list || []) {
		if (w[0] === "'")
			w = '"' + w.slice(1, -1).replace(/\\'/g, "'")
				.replace(/(^|[^\\])"/g, '$1\\"') + '"';
		out += out === "" || /[(]$/.test(out) || /^[),]/.test(w) ?
			w : " " + w;
	}
	return out;
}

/** Get the usual form of a value of the counter properties. */
function plainCounters(name, value) {
	const usual = name === "counter-increment" ? " 1" : " 0";
	const w = words(plainWords(value));
	return w.map((x, i) => /^[-+]?\d+$/.test(x) || x === "none" ||
		/^calc/i.test(x) || /^[-+]?\d|^calc/i.test(w[i + 1]) ||
		/^reversed\(/i.test(x) ? x : x + usual).join(" ");
}

const STYLE_NAME = /^(none|disc|circle|square|disclosure-(open|closed)|decimal(-leading-zero)?|cjk-decimal|(lower|upper)-(roman|latin|alpha|armenian|greek|hexadecimal)|armenian|georgian|hebrew|(hiragana|katakana)(-iroha)?|(simp|trad)-chinese-(in)?formal|japanese-(in)?formal|korean-(hangul|hanja)-(in)?formal|cjk-(earthly-branch|heavenly-stem|ideographic)|arabic-indic|bengali|cambodian|devanagari|gujarati|gurmukhi|kannada|khmer|lao|malayalam|mongolian|myanmar|oriya|persian|tamil|telugu|thai|tibetan|binary|octal)$/i;

/** Get the usual form of a counter style. */
function plainStyle(value) {
	return STYLE_NAME.test(value) ? value.toLowerCase() :
		value.replace(/^symbols\(symbolic /i, "symbols(");
}

/** Get the usual form of list-style. */
function plainListStyle(value) {
	const w = words(plainWords(value));
	const position = w.find(x => /^(in|out)side$/i.test(x)) || "outside";
	const image = w.find(x => /^url\(|gradient\(|^image-set\(/i.test(x));
	const type = w.find(x => x !== position && x !== image &&
		x !== "none") || (w.includes("none") ? "none" : "disc");
	return [position.toLowerCase() === "outside" ? "" : "inside",
		image || "", type === "disc" ? "" : plainStyle(type)]
		.filter(x => x !== "").join(" ") || "outside";
}

/** Get the usual form of the places of backgrounds and of other things. */
function plainPlaces(value) {
	return splitOutside(value, ",").map(place => {
		const w = words(place).map(x => plainValue("top", x));
		if (w.length === 1)
			return /^(top|bottom)$/.test(w[0]) ? "center " + w[0] :
				w[0] + " center";
		if (w.length === 2 && (/^(top|bottom)$/.test(w[0]) ||
				/^(left|right)$/.test(w[1])))
			w.reverse();
		else if (w.length > 2 && /^(top|bottom)$/.test(w[0]) ||
				w.length > 2 && w[0] === "center" &&
				/^(left|right)$/.test(w[1])) {
			const at = NUMBER_START.test(w[1]) ? 2 : 1;
			w.push(...w.splice(0, at));
		}
		return w.join(" ");
	}).join(", ");
}

/** Get the usual form of box-shadow: the colour, the lengths, inset. */
function plainShadows(value) {
	return splitOutside(value, ",").map(shadow => {
		const lengths = [], rest = [];
		let inset = false;
		for (const w of words(shadow))
			if (/^inset$/i.test(w))
				inset = true;
			else if (NUMBER_START.test(w))
				lengths.push(plainValue("top", w));
			else
				rest.push(plainValue("color", w));
		return [...rest, ...lengths, ...inset ? ["inset"] : []]
			.join(" ");
	}).join(", ");
}

/** Get the usual form of the name of an animation, a string as a name. */
function plainName(value) {
	if (/^none$/i.test(value))
		return "none";
	const m = /^(["'])([^]*)\1$/.exec(value);
	if (m === null)
		return value;
	const text = m[2].replace(/\\([0-9a-f]{1,6})\s?/gi, (_, x) =>
		String.fromCodePoint(parseInt(x, 16))).replace(/\\([^])/g, "$1");
	return text === "" || WIDE.test(text) || /^(none|default)$/i.test(text) ?
		'"' + text + '"' : CSS.escape(text);
}

/** Get the usual form of an easing function. */
function plainEasing(value) {
	const v = value.toLowerCase();
	if (v === "step-start")
		return "steps(1, start)";
	if (v === "step-end")
		return "steps(1)";
	return plainWords(v.replace(/,\s*(jump-)?end\s*\)/, ")"));
}

/** Get the usual form of a value of a longhand. */
function plainValue(name, value) {
	if (/^(background|object|perspective)-(position|origin)$/.test(name) &&
			name !== "background-origin" && !WIDE.test(value))
		return plainPlaces(value);
	if (name === "animation-name" && !WIDE.test(value))
		return splitOutside(value, ",").map(x => plainName(x.trim()))
			.join(", ");
	if (name === "transition-property" && !WIDE.test(value))
		return splitOutside(value, ",").map(x => x.trim()
			.replace(/^all$/i, "all")).join(", ");
	if (/-timing-function$/.test(name) && !WIDE.test(value))
		return splitOutside(value, ",").map(x => plainEasing(x.trim()))
			.join(", ");
	if (name === "box-shadow" && !WIDE.test(value))
		return plainShadows(value);
	if (name === "background-size")
		return splitOutside(value, ",").map(x => words(x))
			.map(w => w.length === 2 && /^auto$/i.test(w[0]) &&
			/^auto$/i.test(w[1]) ? "auto" : w.map(x =>
			plainValue("top", x)).join(" ") + (w.length === 1 &&
			NUMBER_START.test(w[0]) ? " auto" : "")).join(", ");
	if (name === "background-repeat")
		value = value.replace(/\b(repeat|space|round|no-repeat) \1(?=\s*(,|$))/gi,
			"$1").replace(/\brepeat no-repeat\b/gi, "repeat-x")
			.replace(/\bno-repeat repeat\b/gi, "repeat-y");
	if (/^counter-/.test(name) && !WIDE.test(value))
		return plainCounters(name, value);
	if ((name === "content" || name === "quotes") &&
			!/gradient|image-set/.test(value))
		return /^[a-z-]+$/i.test(value) ? value.toLowerCase() :
			plainWords(value).replace(/, decimal\)/gi, ")")
			.replace(/symbols\(symbolic /gi, "symbols(");
	if (name === "list-style" && !WIDE.test(value))
		return plainListStyle(value);
	if (name === "list-style-type")
		return plainStyle(plainWords(value));
	if (name === "list-style-image" && /^[a-z-]+$/i.test(value))
		return value.toLowerCase();
	if (/^[a-z-]+$/i.test(value))
		return KEEPS_CASE.test(name) ? value : value.toLowerCase();
	const unit = ZERO_IS_LENGTH.test(name) ? "px" : "";
	if (/^[-+]?[\d.]+([a-z]+|%)?$/i.test(value))
		return plainNumber(value, unit);
	if (MATH.test(value)) {
		value = plainCalcs(value);
		if (/^calc\([^()]*\)$/.test(value))
			return value;
	}
	const keep = KEEPS_CASE.test(name);
	return value.replace(/\s+/g, " ").replace(VALUE_TOKEN,
		(all, text, color, number, word, comma) => {
			if (text !== undefined)
				return text[0] === "'" ? '"' + text.slice(1, -1)
					.replace(/"/g, '\\"') + '"' :
					text.replace(/^url\(\s*(.*?)\s*\)$/i,
					'url("$1")');
			if (color !== undefined)
				return $.checkValue("color", color) || color;
			if (number !== undefined)
				return plainNumber(number, unit);
			if (comma !== undefined)
				return ", ";
			return keep ? word : word.toLowerCase();
		});
}

/** Fill the sides that are left out. */
function fourSides(w) {
	return w.length < 1 || w.length > 4 ? null : [w[0], w[1] ?? w[0],
		w[2] ?? w[0], w[3] ?? w[1] ?? w[0]];
}

/** Leave out the sides that follow from the others. */
function fewestSides(v) {
	v = [...v];
	if (v[3] === v[1]) {
		v.pop();
		if (v[2] === v[0]) {
			v.pop();
			if (v[1] === v[0])
				v.pop();
		}
	}
	return v.join(" ");
}

/** Split width, style and colour of a line. */
function splitLine(value) {
	let width, style, color;
	for (const w of words(value))
		if (style === undefined && BORDER_STYLES.test(w) ||
				/^auto$/i.test(w))
			style = w.toLowerCase();
		else if (width === undefined && /^([-+.\d]|thin$|medium$|thick$|(calc|min|max|clamp)\()/i
				.test(w))
			width = plainValue("border-width", w);
		else if (color === undefined)
			color = plainValue("color", w);
		else
			return null;
	return { width: width ?? "medium", style: style ?? "none",
		color: color ?? "currentcolor" };
}

/** Write a line from its parts, without what is not needed. */
function joinLine({ width, style, color }) {
	const v = [];
	if (width !== "medium")
		v.push(width);
	if (style !== "none")
		v.push(style);
	if (color !== "currentcolor")
		v.push(color);
	return v.length === 0 ? "none" : v.join(" ");
}

const LAYER = { image: "none", position: "0% 0%", size: "auto",
	repeat: "repeat", attachment: "scroll", origin: "padding-box",
	clip: "border-box" };

/** Split background into its longhands. */
function splitBackground(value) {
	const layers = splitOutside(value, ",").map(text => {
		const at = splitOutside(text, "/"), boxes = [];
		const layer = { ...LAYER, position: [], size: [], repeat: [] };
		const read = (w, size) => {
			const x = w.toLowerCase();
			if (/^(url|image|image-set|cross-fade|element|(-webkit-)?(repeating-)?(linear|radial|conic)-gradient|-webkit-gradient)\(/
					.test(x) || x === "none")
				layer.image = plainValue("background-image", w);
			else if (/^(repeat(-[xy])?|no-repeat|space|round)$/.test(x))
				layer.repeat.push(x);
			else if (/^(scroll|fixed|local)$/.test(x))
				layer.attachment = x;
			else if (/-box$/.test(x) || x === "text")
				boxes.push(x);
			else if (size && layer.size.length < 2 &&
					/^(auto|cover|contain|[-+.\d].*|(calc|min|max|clamp)\(.*)$/.test(x))
				layer.size.push(plainValue("top", w));
			else if (/^(left|right|top|bottom|center|[-+.\d].*|(calc|min|max|clamp)\(.*)$/
					.test(x))
				layer.position.push(w);
			else
				layer.color = plainValue("background-color", w);
		};
		words(at[0]).forEach(w => read(w, false));
		words(at[1] || "").forEach(w => read(w, true));
		if (boxes.length > 0)
			[layer.origin, layer.clip] = [boxes[0],
				boxes[1] || boxes[0]];
		if (layer.position.length > 0)
			layer.position = [plainPlaces(layer.position.join(" "))];
		if (layer.size.length > 0)
			layer.size = [plainValue("background-size",
				layer.size.join(" "))];
		for (const k of ["position", "size", "repeat"])
			layer[k] = layer[k].join(" ") || LAYER[k];
		return layer;
	});
	return [...Object.keys(LAYER).map(k => layers.map(l => l[k])
		.join(", ")), layers[layers.length - 1].color || "transparent"];
}

/** Write background from its longhands, or "" if it can not be written. */
function joinBackground(v) {
	const color = v[v.length - 1], keys = Object.keys(LAYER);
	const lists = v.slice(0, -1).map(x => splitOutside(x, ",")
		.map(y => y.trim()));
	const count = lists[0].length;
	if (lists.some(l => l.length !== count))
		return "";
	const out = [];
	for (let i = 0; i < count; i++) {
		const l = {}, w = [];
		keys.forEach((k, j) => l[k] = lists[j][i]);
		if (l.image !== LAYER.image)
			w.push(l.image);
		if (l.position !== LAYER.position || l.size !== LAYER.size)
			w.push(l.position);
		if (l.size !== LAYER.size)
			w.push("/", l.size);
		if (l.repeat !== LAYER.repeat)
			w.push(l.repeat);
		if (l.attachment !== LAYER.attachment)
			w.push(l.attachment);
		if (l.origin !== LAYER.origin || l.clip !== LAYER.clip)
			w.push(...l.origin === l.clip ? [l.origin] :
				[l.origin, l.clip]);
		if (i === count - 1 && !/^(transparent|rgba\(0, 0, 0, 0\))$/
				.test(color))
			w.push(color);
		out.push(w.join(" ") || "none");
	}
	return out.join(", ");
}

const WIDTHS = { "ultra-condensed": 50, "extra-condensed": 62.5,
	condensed: 75, "semi-condensed": 87.5, normal: 100,
	"semi-expanded": 112.5, expanded: 125, "extra-expanded": 150,
	"ultra-expanded": 200 };

/** Get the keyword for a value of font-stretch, or null. */
function widthName(value) {
	if (Object.hasOwn(WIDTHS, value))
		return value;
	const n = parseFloat(value.replace(/^calc\(/, ""));
	const name = Object.keys(WIDTHS).find(k => WIDTHS[k] === n);
	return /^(calc\([\d.]+%\)|[\d.]+%)$/.test(value) && name || null;
}

/** Sort the settings of a font by their names and keep the last of each. */
function sortedSettings(value) {
	const map = new Map();
	for (const part of splitOutside(value, ","))
		map.set(part.trim().slice(0, 6), part.trim());
	return [...map.keys()].sort().map(k => map.get(k)).join(", ");
}

/** Split font into its longhands. */
function splitFont(value) {
	const w = splitOutside(value.trim().replace(/\s*\/\s*/g, "/")
		.replace(/\s+/g, " "), " ");
	const v = ["normal", "normal", "normal", "normal"];
	let i = 0;
	if (/^(caption|icon|menu|message-box|small-caption|status-bar)$/i
			.test(value.trim()))
		return [...v, "13px", "normal", "sans-serif", ...FONT_RESET];
	for (; i < w.length; i++) {
		const x = w[i].toLowerCase();
		if (x === "normal")
			continue;
		if (/^(italic|oblique)$/.test(x))
			v[0] = plainValue("font-style", x === "oblique" &&
				/^[-+.\d]+(deg|rad|grad|turn)$|^calc\(.*(deg|rad|grad|turn)/i
				.test(w[i + 1]) ? x + " " + w[++i] : x);
		else if (x === "small-caps")
			v[1] = x;
		else if (/^(bold|bolder|lighter|\d+(\.\d+)?)$/.test(x) ||
				/^calc\(/.test(x) && v[2] === "normal" &&
				acceptable("font-weight", x))
			v[2] = plainValue("font-weight", x);
		else if (/^(ultra-|extra-|semi-)?(condensed|expanded)$/.test(x))
			v[3] = x;
		else
			break;
	}
	if (i >= w.length - 1)
		return null;
	const [size, height] = splitOutside(w[i], "/");
	return [...v, plainValue("font-size", size), plainValue("line-height",
		height || "normal"), plainValue("font-family",
		w.slice(i + 1).join(" ")), ...FONT_RESET];
}

/** Split the flex, flex-flow and gap shorthands, null if they are wrong. */
function flexParts(name, value) {
	const w = words(value.toLowerCase());
	if (name === "gap")
		return w.length > 2 ? null : [w[0], w[1] || w[0]]
			.map(x => plainValue("row-gap", x));
	if (name === "flex-flow") {
		const wrap = w.find(x => /wrap/.test(x)) || "nowrap";
		return [w.find(x => /^(row|column)/.test(x)) || "row", wrap];
	}
	if (w[0] === "none")
		return ["0", "0", "auto"];
	const numbers = [];
	let basis = null, closed = false;
	for (const x of w)
		if (NUMBER.test(x) && numbers.length < 2 && !closed)
			numbers.push(plainNumber(x));
		else if (basis === null)
			[basis, closed] = [plainValue("flex-basis", x),
				numbers.length > 0];
		else
			return null;
	return [numbers[0] || "1", numbers[1] || "1", basis ||
		"0%"];
}

const TIMING = {
	transition: { usual: ["all", "0s", "ease", "0s", "normal"],
		time: 1, words: { 4: /^(normal|allow-discrete)$/ }, name: 0 },
	animation: { usual: ["0s", "ease", "0s", "1", "normal", "none",
		"running", "none"], time: 0, words: {
		3: /^(infinite|\+?(\d+\.?\d*|\.\d+)(e[-+]?\d+)?)$/,
		4: /^(normal|(alternate-)?reverse|alternate)$/,
		5: /^(none|forwards|backwards|both)$/,
		6: /^(running|paused)$/ }, name: 7 }
};
const EASING = /^(linear|ease(-in)?(-out)?|step-(start|end))$|^(cubic-bezier|steps|linear)\(/;

/** Split transition or animation into its longhands. */
function splitTiming(name, value) {
	const { usual, time, words: known, name: last } = TIMING[name];
	const items = splitOutside(value, ",").map(item => {
		const v = [...usual], seen = new Set();
		const put = (i, x) => {
			if (seen.has(i))
				return false;
			seen.add(i);
			v[i] = x;
			return true;
		};
		for (const w of words(item)) {
			const x = w.toLowerCase();
			const at = Object.keys(known).find(i => !seen.has(+i) &&
				known[i].test(x));
			if (/^[-+.\d].*s$|^(calc|min|max|clamp)\(/.test(x)) {
				const t = plainValue("transition-delay", w);
				if (!put(time, t) && !put(time + 2, t))
					return null;
			} else if (EASING.test(x) && !seen.has(time + 1)) {
				put(time + 1, plainValue(
					"transition-timing-function", x));
			} else if (at !== undefined) {
				put(+at, plainNumber(x));
			} else if (!put(last, x === "none" || name ===
					"transition" && !x.startsWith("--") ?
					x : plainWords(w))) {
				return null;
			}
		}
		return v;
	});
	return items.includes(null) ? null : usual.map((_, i) =>
		items.map(v => v[i]).join(", "));
}

/** Write transition or animation from its longhands, or "". */
function joinTiming(name, v) {
	const { usual, time, words: known, name: last } = TIMING[name];
	const lists = v.map(x => splitOutside(x, ",").map(y => y.trim()));
	const count = lists[last].length;
	if (lists.some(l => l.length !== count))
		return "";
	return lists[0].map((_, i) => {
		const w = lists.map(l => l[i]);
		const id = w[last].toLowerCase();
		const clash = name === "animation" && (EASING.test(id) ||
			Object.values(known).some(k => k.test(id)));
		return w.filter((x, j) => x !== usual[j] || j === time &&
			w[time + 2] !== usual[time + 2] || clash && id !==
			"none" && (j === time + 1 && EASING.test(id) ||
			known[j]?.test(id))).join(" ") || usual[last];
	}).join(", ");
}

const MASK = { image: "none", position: "0% 0%", size: "auto",
	repeat: "repeat", origin: "border-box", clip: "border-box",
	composite: "add", mode: "match-source" };
const PLACE = /^(left|right|top|bottom|center|[-+.\d].*|(calc|min|max|clamp)\(.*)$/i;

/** Get the usual form of one position, null if it is wrong. */
function plainPlace(text) {
	const w = words(text).map(x => plainValue("mask-position", x));
	const across = /^(left|right)$/, down = /^(top|bottom)$/;
	if (w.length === 0 || w.length > 4 || !w.every(x => PLACE.test(x)))
		return null;
	if (w.length === 1)
		return down.test(w[0]) ? "center " + w[0] : w[0] + " center";
	if (w.length === 2) {
		if (down.test(w[0]) || across.test(w[1]))
			w.reverse();
		return down.test(w[0]) || across.test(w[1]) ? null :
			w.join(" ");
	}
	const sides = [];
	for (const x of w)
		if (/^[a-z]+$/.test(x))
			sides.push([x]);
		else if (sides.length === 0 || sides.at(-1).length === 2)
			return null;
		else
			sides.at(-1).push(x);
	if (w.length === 3 || sides.length !== 2)
		return null;
	if (down.test(sides[0][0]))
		sides.reverse();
	return across.test(sides[0][0]) && down.test(sides[1][0]) ?
		sides.flat().join(" ") : null;
}

/** Get the usual form of one size, null if it is wrong. */
function plainSize(text) {
	const w = words(text).map(x => plainValue("mask-size", x));
	if (w.length === 1 && /^(auto|cover|contain)$/.test(w[0]))
		return w[0];
	if (w.length === 0 || w.length > 2 || !w.every(x =>
			/^(auto|[+.\d].*|(calc|min|max|clamp)\(.*)$/.test(x)))
		return null;
	return w.every(x => x === "auto") ? "auto" : w[0] + " " +
		(w[1] || "auto");
}

/** Get the usual form of one repetition, null if it is wrong. */
function plainRepeat(text) {
	const w = words(text.toLowerCase());
	if (w.length === 1 && /^repeat-[xy]$/.test(w[0]))
		return w[0];
	if (w.length === 0 || w.length > 2 || !w.every(x =>
			/^(repeat|no-repeat|space|round)$/.test(x)))
		return null;
	return w.length === 1 || w[0] === w[1] ? w[0] :
		w.join(" ") === "repeat no-repeat" ? "repeat-x" :
		w.join(" ") === "no-repeat repeat" ? "repeat-y" : w.join(" ");
}

const MASK_LISTS = { "mask-position": plainPlace, "mask-size": plainSize,
	"mask-repeat": plainRepeat };

/** Get the usual form of a list for the layers of a mask, or null. */
function plainMaskList(name, value) {
	const list = splitOutside(value, ",").map(MASK_LISTS[name]);
	return list.includes(null) ? null : list.join(", ");
}

/** Split mask into its longhands. */
function splitMask(value) {
	const layers = splitOutside(value, ",").map(text => {
		const l = { ...MASK }, at = splitOutside(text, "/");
		const place = [], size = [], repeat = [], boxes = [];
		const read = (w, sized) => {
			const x = w.toLowerCase();
			if (sized && size.length < 2 &&
					/^(auto|cover|contain|[-+.\d].*|(calc|min|max|clamp)\(.*)$/.test(x))
				size.push(w);
			else if (/^(repeat(-[xy])?|no-repeat|space|round)$/.test(x))
				repeat.push(x);
			else if (/^(add|subtract|intersect|exclude)$/.test(x))
				l.composite = x;
			else if (/^(alpha|luminance|match-source)$/.test(x))
				l.mode = x;
			else if (/-box$/.test(x))
				boxes.push(x);
			else if (x === "no-clip")
				l.clip = x;
			else if (PLACE.test(x))
				place.push(w);
			else
				l.image = plainValue("mask-image", w);
		};
		words(at[0]).forEach(w => read(w, false));
		words(at[1] || "").forEach(w => read(w, true));
		if (boxes.length > 0) {
			l.origin = boxes[0];
			l.clip = l.clip === "no-clip" ? l.clip : boxes.at(-1);
		}
		if (place.length > 0)
			l.position = plainPlace(place.join(" "));
		if (size.length > 0)
			l.size = plainSize(size.join(" "));
		if (repeat.length > 0)
			l.repeat = plainRepeat(repeat.join(" "));
		return l;
	});
	return layers.some(l => Object.values(l).includes(null)) ? null :
		Object.keys(MASK).map(k => layers.map(l => l[k]).join(", "));
}

/** Write mask from its longhands, or "" if it can not be written. */
function joinMask(v) {
	const keys = Object.keys(MASK);
	const lists = v.map(x => splitOutside(x, ",").map(y => y.trim()));
	const count = lists[0].length, out = [];
	if (lists.some(l => l.length !== count))
		return "";
	for (let i = 0; i < count; i++) {
		const l = {};
		keys.forEach((k, j) => l[k] = lists[j][i]);
		const sized = l.size !== MASK.size;
		out.push([l.image === "none" ? "" : l.image,
			sized || l.position !== MASK.position ? l.position : "",
			sized ? "/ " + l.size : "",
			l.repeat === MASK.repeat ? "" : l.repeat,
			l.clip === "no-clip" && l.origin === MASK.origin ||
			l.origin === l.clip && l.origin === MASK.origin ? "" :
			l.origin,
			l.origin === l.clip ? "" : l.clip,
			l.composite === MASK.composite ? "" : l.composite,
			l.mode === MASK.mode ? "" : l.mode]
			.filter(x => x !== "").join(" ") || "none");
	}
	return out.join(", ");
}

const BORDER_IMAGE = ["none", "100%", "1", "0", "stretch"];

/** Split border-image into its longhands, null if it is wrong. */
function splitBorderImage(value) {
	const at = splitOutside(value, "/"), repeat = [];
	const v = [...BORDER_IMAGE];
	if (at.length > 3)
		return null;
	for (let i = 0; i < at.length; i++) {
		const sides = [];
		for (const w of words(at[i]))
			if (/^(stretch|repeat|round|space)$/i.test(w))
				repeat.push(w);
			else if (/^none$|^url\(|gradient\(|^image-set\(/i.test(w))
				v[0] = plainValue("background-image", w);
			else
				sides.push(w);
		if (sides.length > 0)
			v[i + 1] = $.checkValue(["border-image-slice",
				"border-image-width", "border-image-outset"][i],
				sides.join(" ")) ?? null;
	}
	if (repeat.length > 0)
		v[4] = $.checkValue("border-image-repeat", repeat.join(" ")) ??
			null;
	return v.includes(null) ? null : v;
}

/** Write border-image from its longhands, without what is usual. */
function joinBorderImage(v) {
	const usual = BORDER_IMAGE.map((x, i) => v[i] === x);
	const out = usual[0] ? [] : [v[0]];
	if (!usual[1] || !usual[2] || !usual[3])
		out.push(v[1]);
	if (!usual[2] || !usual[3])
		out.push("/", usual[2] ? "" : v[2]);
	if (!usual[3])
		out.push("/", v[3]);
	if (!usual[4])
		out.push(v[4]);
	return out.filter(x => x !== "").join(" ") || "none";
}

/** Split a shorthand into the values of its parts, or null if it is wrong. */
function splitParts(name, value) {
	const parts = PARTS[name];
	const each = v => v && v.map((x, i) => plainValue(parts[i], x));
	const w = words(value);
	if (name === "border") {
		const l = splitLine(value);
		return l && [...LINE.flatMap(k => Array(4).fill(l[k])),
			...BORDER_IMAGE];
	}
	if (name === "border-image")
		return splitBorderImage(value);
	if (name === "border-radius") {
		const [x, y, more] = splitOutside(value, "/")
			.map(v => fourSides(words(v)));
		return more !== undefined || !x || y === null ? null :
			x.map((v, i) => [v, (y || x)[i]].map(z =>
			plainValue("border-radius", z)))
			.map(([a, b]) => a === b ? a : a + " " + b);
	}
	if (/^border-(inline|block)$/.test(name)) {
		const l = splitLine(value);
		return l && [...LINE, ...LINE].map(k => l[k]);
	}
	if (/^(border-(top|right|bottom|left|(inline|block)-(start|end))|outline|column-rule)$/
			.test(name)) {
		const l = splitLine(value);
		return l && parts.map(p => l[/[a-z]+$/.exec(p)[0]]);
	}
	if (name === "background")
		return splitBackground(value);
	if (TIMING[name] !== undefined)
		return splitTiming(name, value);
	if (name === "mask")
		return splitMask(value);
	if (name === "font")
		return splitFont(value);
	if (name === "list-style") {
		const v = ["outside", "none", "disc"];
		let nones = 0, image = false, type = false;
		for (const x of w)
			if (/^(in|out)side$/i.test(x))
				v[0] = x.toLowerCase();
			else if (/^none$/i.test(x))
				nones++;
			else if (/\(/.test(x) && !/^symbols\(/i.test(x))
				v[image = 1] = plainValue("list-style-image", x);
			else
				v[type = 2] = plainValue("list-style-type", x);
		if (nones > 0 && !type)
			v[2] = "none";
		return w.length > 3 ? null : v;
	}
	if (name === "columns") {
		const v = ["auto", "auto"];
		for (const x of w)
			if (!/^auto$/i.test(x))
				v[+NUMBER.test(x)] = NUMBER.test(x) ?
					plainNumber(x) :
					plainValue("column-width", x);
		return w.length > 2 ? null : v;
	}
	if (parts.length === 4)
		return each(fourSides(w));
	return w.length > 2 ? null : each([w[0], w[1] ?? w[0]]);
}

/**
 * Get the declarations that a value stands for, as pairs of name and value.
 * Gives null for a value that is wrong.
 */
function declarations(name, value) {
	name = realName(name);
	const parts = PARTS[name];
	if (name.startsWith("--") || REFERENCE.test(value))
		return [[name, value]];
	if (WIDE.test(value)) {
		value = value.toLowerCase();
		return (parts || [name]).map(n => [n, value]);
	}
	if (CHECKED.test(name)) {
		const v = $.checkValue(name, value);
		if (v === undefined)
			return [[name, value]];
		if (v === null)
			return null;
		return parts === undefined ? [[name, v]] :
			v.split("\n").map((x, i) => [parts[i], x]);
	}
	if (parts === undefined) {
		const v = ALIGNED.test(name) ? alignment(name, value) :
			MASK_LISTS[name] !== undefined ?
			plainMaskList(name, value) : plainValue(name, value);
		return v === null ? null : [[name, v]];
	}
	if (name === "font" && /^[a-z-]+$/i.test(value.trim()))
		return [[name, value.trim().toLowerCase()]];
	if (!name.startsWith("place-")) {
		const v = /^(flex|gap)/.test(name) ? flexParts(name, value) :
			splitParts(name, value);
		if (v !== null && /^column/.test(name) && (v.some((x, i) =>
				$.checkValue(parts[i], x) === null) ||
				words(value).length > parts.length))
			return null;
		return v === null ? null : v.map((x, i) => [parts[i], x]);
	}
	const w = words(value);
	for (let i = 1; i <= w.length; i++) {
		const a = alignment(parts[0], w.slice(0, i).join(" "));
		const rest = w.slice(i).join(" ") || (a !== null &&
			parts[1] === "justify-content" && /baseline/.test(a) ?
			"start" : w.slice(0, i).join(" "));
		const b = a === null ? null : alignment(parts[1], rest);
		if (b !== null)
			return [[parts[0], a], [parts[1], b]];
	}
	return null;
}

/** Get the end of a grid item that a shorthand leaves out. */
function defaultEnd(start) {
	return /^(auto$|[-+]?\d|span )/.test(start) ? "auto" : start;
}

/** Write grid-template from its parts, or "" if it can not be written. */
function joinTemplate([rows, columns, areas]) {
	if (areas === "none")
		return rows === "none" && columns === "none" ? "none" :
			rows + " / " + columns;
	const lines = areas.match(/"[^"]*"/g), out = [];
	if (/repeat\(/.test(rows + columns) || rows === "none")
		return "";
	let i = 0;
	for (const w of splitOutside(rows, " ")) {
		if (w[0] === "[") {
			out.push(w);
			continue;
		}
		if (i === lines.length)
			return "";
		out.push(lines[i++] + (w === "auto" ? "" : " " + w));
	}
	return i !== lines.length ? "" : out.join(" ") +
		(columns === "none" ? "" : " / " + columns);
}

/** Write grid from its parts, or "" if it can not be written. */
function joinGrid(v) {
	const [rows, columns, areas, autoRows, autoColumns, flow] = v;
	if (flow === "row" && autoRows === "auto" && autoColumns === "auto")
		return joinTemplate(v);
	if (areas !== "none")
		return "";
	const dense = flow.includes("dense") ? " dense" : "";
	if (flow.startsWith("column"))
		return columns !== "none" || autoRows !== "auto" ? "" :
			rows + " / auto-flow" + dense + (autoColumns === "auto" ?
			"" : " " + autoColumns);
	return rows !== "none" || autoColumns !== "auto" ? "" :
		"auto-flow" + dense + (autoRows === "auto" ? "" :
		" " + autoRows) + " / " + columns;
}

/** Write a grid placement without the ends that follow from the starts. */
function joinPlaces(v) {
	const out = [...v];
	if (out.length === 4 && out[3] === defaultEnd(out[1])) {
		out.pop();
		if (out[2] === defaultEnd(out[0])) {
			out.pop();
			if (out[1] === defaultEnd(out[0]))
				out.pop();
		}
	} else if (out.length === 2 && out[1] === defaultEnd(out[0])) {
		out.pop();
	}
	return out.join(" / ");
}

/** Write a shorthand from its parts, or "" if it can not be written. */
function joinParts(name, v) {
	const same = list => list.every(x => x === list[0]);
	const rest = (initial, none) => v.filter((x, i) => x !== initial[i])
		.join(" ") || none;
	if (v.some(x => WIDE.test(x)))
		return same(v) ? v[0] : "";
	if (name === "flex")
		return v.join(" ");
	if (name === "container")
		return v[1] === "normal" ? v[0] : v.join(" / ");
	if (name === "flex-flow")
		return v[1] === "nowrap" ? v[0] : v[0] === "row" ? v[1] :
			v.join(" ");
	if (name === "white-space") {
		const known = { "collapse wrap": "normal",
			"collapse nowrap": "nowrap", "preserve nowrap": "pre",
			"preserve wrap": "pre-wrap",
			"preserve-breaks wrap": "pre-line",
			"break-spaces wrap": "break-spaces" };
		return known[v.join(" ")] || v.join(" ");
	}
	if (name === "text-wrap")
		return v[1] === "auto" ? v[0] : v[0] === "wrap" ? v[1] :
			v.join(" ");
	if (name === "text-decoration")
		return rest(["none", "auto", "solid", "currentcolor"], "none");
	if (name === "text-emphasis")
		return v[1] === "currentcolor" ? v[0] : v.join(" ");
	if (name === "grid-template")
		return joinTemplate(v);
	if (name === "grid")
		return joinGrid(v);
	if (name.startsWith("grid-"))
		return joinPlaces(v);
	if (name === "background")
		return joinBackground(v);
	if (TIMING[name] !== undefined)
		return joinTiming(name, v);
	if (name === "mask")
		return joinMask(v);
	if (name === "list-style")
		return rest(["outside", "none", "disc"], "outside");
	if (name === "columns")
		return v[1] === "auto" ? v[0] : v[0] === "auto" ? v[1] :
			v.join(" ");
	if (name === "font-variant") {
		if (v[0] === "none")
			return same(v.slice(1)) && v[1] === "normal" ?
				"none" : "";
		return v.filter(x => x !== "normal").join(" ") || "normal";
	}
	if (name === "font-synthesis")
		return ["weight", "style", "small-caps", "position"].filter(
			(x, i) => v[i] === "auto").join(" ") || "none";
	if (name === "font") {
		const width = widthName(v[3]);
		if (!/^(normal|small-caps)$/.test(v[1]) || width === null ||
				FONT_RESET.some((x, i) => v[7 + i] !== x))
			return "";
		return [...[v[0], v[1], v[2], width].filter(x => x !== "normal"),
			v[4] + (v[5] === "normal" ? "" : " / " + v[5]), v[6]]
			.join(" ");
	}
	if (name === "border") {
		if (joinBorderImage(v.slice(12)) !== "none" || ![0, 4, 8].every(i =>
				same(v.slice(i, i + 4))))
			return "";
		return joinLine({ width: v[0], style: v[4], color: v[8] });
	}
	if (name === "border-image")
		return joinBorderImage(v);
	if (/^border-(inline|block)$/.test(name))
		return [0, 1, 2].every(i => v[i] === v[i + 3]) ? joinLine({
			width: v[0], style: v[1], color: v[2] }) : "";
	if (name === "border-radius") {
		const corner = i => v.map(x => words(x)).map(w => w[i] || w[0]);
		const x = fewestSides(corner(0)), y = fewestSides(corner(1));
		return x === y ? x : x + " / " + y;
	}
	if (PARTS[name].length === 3) {
		const line = {};
		PARTS[name].forEach((p, i) => line[/[a-z]+$/.exec(p)[0]] = v[i]);
		return joinLine(line);
	}
	return v.length === 4 ? fewestSides(v) : same(v) ? v[0] : v.join(" ");
}
