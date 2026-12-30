/* The canvas element and what draws on it */

const CANVAS_MADE = Symbol();
const CANVAS_OPERATORS = ("source-over source-in source-out source-atop " +
	"destination-over destination-in destination-out destination-atop " +
	"lighter copy xor clear multiply screen overlay darken lighten color-dodge " +
	"color-burn hard-light soft-light difference exclusion hue " +
	"saturation color luminosity").split(" ");
const CANVAS_ERASE = 6;
const CANVAS_CAPS = ["butt", "round", "square"];
const CANVAS_JOINS = ["miter", "round", "bevel"];
const CANVAS_EDGES = { "repeat": [0, 0], "repeat-x": [0, 2],
	"repeat-y": [2, 0], "no-repeat": [2, 2] };
const CANVAS_SIZES = { "xx-small": 9, "x-small": 10, small: 13, medium: 16,
	large: 18, "x-large": 24, "xx-large": 32, "xxx-large": 48 };

/** Places in the list of numbers for a drawing, the same as in canvas.cpp. */
const N_STROKE = 0, N_EVEN_ODD = 1, N_OPERATOR = 2, N_ALPHA = 3, N_COLOUR = 4,
	N_MATRIX = 5, N_WIDTH = 11, N_CAP = 12, N_JOIN = 13, N_MITER = 14,
	N_DASH_START = 15, N_LENGTH = 16, N_SHADOW = 17, N_BLUR = 18,
	N_SHADOW_X = 19, N_SHADOW_Y = 20, N_PAINT = 21, N_PAINT_MATRIX = 22,
	N_X1 = 28, N_Y1 = 29, N_X2 = 30, N_Y2 = 31, N_R = 32, N_FOCUS_R = 33,
	N_EDGE_X = 34, N_EDGE_Y = 35, N_SHARP = 36, N_FROM_X = 37,
	N_FROM_Y = 38, N_FROM_W = 39, N_FROM_H = 40, N_SOURCE_W = 41,
	N_SOURCE_H = 42, N_COUNT = 43;
const canvasNumbers = new Float64Array(N_COUNT);
const FLAT = [1, 0, 0, 1, 0, 0];
const NO_DASH = new Float32Array(0);

/** Multiply two matrices of six numbers. */
const flatProduct = (a, b) => [a[0] * b[0] + a[2] * b[1],
	a[1] * b[0] + a[3] * b[1], a[0] * b[2] + a[2] * b[3],
	a[1] * b[2] + a[3] * b[3], a[0] * b[4] + a[2] * b[5] + a[4],
	a[1] * b[4] + a[3] * b[5] + a[5]];

/** Get the inverse of a matrix of six numbers, or null. */
function flatInverse(m) {
	const d = m[0] * m[3] - m[1] * m[2];
	if (!(Math.abs(d) > 1e-300) || !isFinite(d))
		return null;
	return [m[3] / d, -m[1] / d, -m[2] / d, m[0] / d,
		(m[2] * m[5] - m[3] * m[4]) / d,
		(m[1] * m[4] - m[0] * m[5]) / d];
}

/** Get the six numbers of a dictionary with a matrix. */
function flatFromDict(o) {
	const m = matrixFromDict(o)[0];
	return [m[0], m[1], m[4], m[5], m[12], m[13]];
}

/** Read the first numbers of a call. False if one is not finite. */
function readNumbers(args, count) {
	if (args.length < count)
		throw new TypeError(`${count} arguments are needed`);
	let ok = true;
	for (let i = 0; i < count; i++) {
		args[i] = +args[i];
		ok = ok && isFinite(args[i]);
	}
	return ok;
}

/** Points and commands of a path, moved by a matrix when they are added. */
class PathData {
	constructor(from) {
		this.p = from === undefined ? new Float32Array(64) :
			from.p.slice(0, Math.max(from.n, 64));
		this.n = from === undefined ? 0 : from.n;
		this.startX = from === undefined ? 0 : from.startX;
		this.startY = from === undefined ? 0 : from.startY;
		this.x = from === undefined ? 0 : from.x;
		this.y = from === undefined ? 0 : from.y;
		this.open = from !== undefined && from.open;
	}
	/** Make room for some more numbers. */
	room(count) {
		if (this.n + count <= this.p.length)
			return;
		const p = new Float32Array((this.n + count) * 2);
		p.set(this.p.subarray(0, this.n));
		this.p = p;
	}
	move(m, x, y) {
		this.room(3);
		this.startX = this.x = m[0] * x + m[2] * y + m[4];
		this.startY = this.y = m[1] * x + m[3] * y + m[5];
		this.p[this.n++] = 0;
		this.p[this.n++] = this.x;
		this.p[this.n++] = this.y;
		this.open = true;
	}
	line(m, x, y) {
		if (!this.open)
			return this.move(m, x, y);
		this.room(3);
		this.x = m[0] * x + m[2] * y + m[4];
		this.y = m[1] * x + m[3] * y + m[5];
		this.p[this.n++] = 2;
		this.p[this.n++] = this.x;
		this.p[this.n++] = this.y;
	}
	curve(m, a, b, c, d, x, y) {
		if (!this.open)
			this.move(m, a, b);
		this.room(7);
		this.x = m[0] * x + m[2] * y + m[4];
		this.y = m[1] * x + m[3] * y + m[5];
		const p = this.p;
		p[this.n++] = 3;
		p[this.n++] = m[0] * a + m[2] * b + m[4];
		p[this.n++] = m[1] * a + m[3] * b + m[5];
		p[this.n++] = m[0] * c + m[2] * d + m[4];
		p[this.n++] = m[1] * c + m[3] * d + m[5];
		p[this.n++] = this.x;
		p[this.n++] = this.y;
	}
	close() {
		if (!this.open || this.n === 0 || this.p[this.n - 1] === 1 &&
				this.closed === this.n)
			return;
		this.room(4);
		this.p[this.n++] = 1;
		this.closed = this.n;
		this.x = this.startX;
		this.y = this.startY;
		this.p[this.n++] = 0;
		this.p[this.n++] = this.x;
		this.p[this.n++] = this.y;
	}
	quadratic(m, a, b, x, y) {
		if (!this.open)
			this.move(m, a, b);
		const back = flatInverse(m);
		if (back === null)
			return this.line(m, x, y);
		const x0 = back[0] * this.x + back[2] * this.y + back[4];
		const y0 = back[1] * this.x + back[3] * this.y + back[5];
		this.curve(m, x0 + (a - x0) * 2 / 3, y0 + (b - y0) * 2 / 3,
			x + (a - x) * 2 / 3, y + (b - y) * 2 / 3, x, y);
	}
	ellipse(m, x, y, rx, ry, turn, from, to, back) {
		const full = Math.PI * 2;
		let sweep = to - from;
		if (!back && sweep >= full || back && sweep <= -full)
			sweep = back ? -full : full;
		else {
			sweep %= full;
			if (!back && sweep < 0)
				sweep += full;
			else if (back && sweep > 0)
				sweep -= full;
		}
		const c = Math.cos(turn), s = Math.sin(turn);
		const e = flatProduct(m, [c * rx, s * rx, -s * ry, c * ry, x,
			y]);
		this.line(e, Math.cos(from), Math.sin(from));
		if (rx === 0 && ry === 0)
			return;
		const parts = Math.ceil(Math.abs(sweep) / (Math.PI / 2) -
			1e-9);
		const step = sweep / parts, k = 4 / 3 * Math.tan(step / 4);
		for (let i = 0; i < parts; i++) {
			const a = from + i * step, b = a + step;
			const ca = Math.cos(a), sa = Math.sin(a);
			const cb = Math.cos(b), sb = Math.sin(b);
			this.curve(e, ca - k * sa, sa + k * ca, cb + k * sb,
				sb - k * cb, cb, sb);
		}
	}
	arcTo(m, x1, y1, x2, y2, r) {
		if (!this.open)
			this.move(m, x1, y1);
		const back = flatInverse(m);
		if (back === null)
			return;
		const x0 = back[0] * this.x + back[2] * this.y + back[4];
		const y0 = back[1] * this.x + back[3] * this.y + back[5];
		const ax = x0 - x1, ay = y0 - y1, bx = x2 - x1, by = y2 - y1;
		const la = Math.hypot(ax, ay), lb = Math.hypot(bx, by);
		const cross = (ax * by - ay * bx) / (la * lb);
		if (!(la > 1e-5 && lb > 1e-5) || r === 0 ||
				Math.abs(cross) < 1e-6)
			return this.line(m, x1, y1);
		const angle = Math.acos(Math.min(Math.max((ax * bx + ay * by) /
			(la * lb), -1), 1));
		const far = r / Math.tan(angle / 2);
		const px = x1 + ax / la * far, py = y1 + ay / la * far;
		const qx = x1 + bx / lb * far, qy = y1 + by / lb * far;
		const mid = r / Math.sin(angle / 2);
		const dx = ax / la + bx / lb, dy = ay / la + by / lb;
		const l = Math.hypot(dx, dy);
		const cx = x1 + dx / l * mid, cy = y1 + dy / l * mid;
		this.line(m, px, py);
		this.ellipse(m, cx, cy, r, r, 0, Math.atan2(py - cy, px - cx),
			Math.atan2(qy - cy, qx - cx), cross > 0);
	}
	rect(m, x, y, w, h) {
		this.move(m, x, y);
		this.line(m, x + w, y);
		this.line(m, x + w, y + h);
		this.line(m, x, y + h);
		this.close();
	}
	roundRect(m, x, y, w, h, radii) {
		const r = cornerRadii(radii);
		if (r === null)
			return;
		if (w < 0) {
			x += w;
			w = -w;
			[r[0], r[1], r[2], r[3]] = [r[1], r[0], r[3], r[2]];
		}
		if (h < 0) {
			y += h;
			h = -h;
			[r[0], r[1], r[2], r[3]] = [r[3], r[2], r[1], r[0]];
		}
		const fit = Math.min(1, w / (r[0][0] + r[1][0]), h / (r[1][1] +
			r[2][1]), w / (r[2][0] + r[3][0]), h / (r[3][1] +
			r[0][1]));
		if (fit < 1)
			for (let i = 0; i < 4; i++)
				r[i] = [r[i][0] * fit, r[i][1] * fit];
		const q = Math.PI / 2;
		this.move(m, x + r[0][0], y);
		this.line(m, x + w - r[1][0], y);
		this.ellipse(m, x + w - r[1][0], y + r[1][1], ...r[1], 0, -q,
			0, false);
		this.line(m, x + w, y + h - r[2][1]);
		this.ellipse(m, x + w - r[2][0], y + h - r[2][1], ...r[2], 0,
			0, q, false);
		this.line(m, x + r[3][0], y + h);
		this.ellipse(m, x + r[3][0], y + h - r[3][1], ...r[3], 0, q,
			2 * q, false);
		this.line(m, x, y + r[0][1]);
		this.ellipse(m, x + r[0][0], y + r[0][1], ...r[0], 0, 2 * q,
			3 * q, false);
		this.close();
		this.move(m, x, y);
	}
	/** Add another path. */
	add(m, other) {
		this.room(other.n + 3);
		const p = this.p, q = other.p;
		for (let i = 0; i < other.n;) {
			const kind = q[i++];
			p[this.n++] = kind;
			for (let k = kind === 1 ? 0 : kind === 3 ? 3 : 1;
					k > 0; k--, i += 2) {
				p[this.n++] = m[0] * q[i] + m[2] * q[i + 1] +
					m[4];
				p[this.n++] = m[1] * q[i] + m[3] * q[i + 1] +
					m[5];
			}
		}
		if (other.n > 0)
			this.move(m, other.x, other.y);
	}
	/** Get this path moved by a matrix. */
	moved(m) {
		const out = new PathData();
		out.room(this.n + 3);
		out.add(m, this);
		return out;
	}
}

/** Read the radii of the corners of a rectangle, or null if one is not a
 * finite number. */
function cornerRadii(radii) {
	const list = radii !== null && typeof radii === "object" &&
		typeof radii[Symbol.iterator] === "function" ? [...radii] :
		[radii];
	if (list.length < 1 || list.length > 4)
		throw new RangeError("One to four radii are needed");
	const all = list.map(r => r !== null && typeof r === "object" ?
		[dictNumber(r, "x", 0), dictNumber(r, "y", 0)] : [+r, +r]);
	if (all.some(r => !isFinite(r[0]) || !isFinite(r[1])))
		return null;
	if (all.some(r => r[0] < 0 || r[1] < 0))
		throw new RangeError("A radius is negative");
	const [a, b = a, c = a, d = b] = all;
	return [[...a], [...b], [...c], [...d]];
}

/** Get the path and the matrix of an object that has a path. */
let pathOf;

/** Members that add to a path. */
const PATH = {
	closePath() { pathOf(this).path.close(); },
	moveTo(...v) {
		if (readNumbers(v, 2)) {
			const { path, m } = pathOf(this);
			path.move(m, v[0], v[1]);
		}
	},
	lineTo(...v) {
		if (readNumbers(v, 2)) {
			const { path, m } = pathOf(this);
			path.line(m, v[0], v[1]);
		}
	},
	quadraticCurveTo(...v) {
		if (readNumbers(v, 4)) {
			const { path, m } = pathOf(this);
			path.quadratic(m, v[0], v[1], v[2], v[3]);
		}
	},
	bezierCurveTo(...v) {
		if (readNumbers(v, 6)) {
			const { path, m } = pathOf(this);
			path.curve(m, v[0], v[1], v[2], v[3], v[4], v[5]);
		}
	},
	arcTo(...v) {
		if (!readNumbers(v, 5))
			return;
		if (v[4] < 0)
			throw domError(1);
		const { path, m } = pathOf(this);
		path.arcTo(m, v[0], v[1], v[2], v[3], v[4]);
	},
	rect(...v) {
		if (readNumbers(v, 4)) {
			const { path, m } = pathOf(this);
			path.rect(m, v[0], v[1], v[2], v[3]);
		}
	},
	roundRect(...v) {
		if (!readNumbers(v, 4))
			return;
		const { path, m } = pathOf(this);
		path.roundRect(m, v[0], v[1], v[2], v[3], v[4] ?? 0);
	},
	arc(...v) {
		if (!readNumbers(v, 5))
			return;
		if (v[2] < 0)
			throw domError(1);
		const { path, m } = pathOf(this);
		path.ellipse(m, v[0], v[1], v[2], v[2], 0, v[3], v[4], !!v[5]);
	},
	ellipse(...v) {
		if (!readNumbers(v, 7))
			return;
		if (v[2] < 0 || v[3] < 0)
			throw domError(1);
		const { path, m } = pathOf(this);
		path.ellipse(m, v[0], v[1], v[2], v[3], v[4], v[5], v[6],
			!!v[7]);
	}
};

/** Add the shapes of an SVG path to a path. */
function addSvgPath(path, text) {
	const token = /\s*,?\s*(?:([a-zA-Z])|([-+]?(?:\d+\.?\d*|\.\d+)(?:[eE][-+]?\d+)?))/y;
	const flag = /\s*,?\s*([01])/y;
	let at = 0, command = "", last = "", x = 0, y = 0, sx = 0, sy = 0;
	let cx = 0, cy = 0;
	const number = how => {
		how.lastIndex = at;
		const found = how.exec(text);
		const v = found === null ? undefined : how === flag ? found[1] :
			found[2];
		if (v === undefined)
			return NaN;
		at = how.lastIndex;
		return +v;
	};
	for (;;) {
		token.lastIndex = at;
		const found = token.exec(text);
		if (found === null)
			return;
		if (found[1] !== undefined) {
			command = found[1];
			at = token.lastIndex;
		} else if (command === "" || command === "z" || command === "Z")
			return;
		const upper = command.toUpperCase();
		if (path.n === 0 && upper !== "M")
			return;
		if (upper === "Z") {
			path.close();
			x = sx;
			y = sy;
			last = upper;
			continue;
		}
		const count = { M: 2, L: 2, H: 1, V: 1, C: 6, S: 4, Q: 4, T: 2,
			A: 7 }[upper];
		if (count === undefined)
			return;
		const v = [];
		for (let i = 0; i < count; i++)
			v.push(number(upper === "A" && (i === 3 || i === 4) ?
				flag : token));
		if (v.some(n => n !== n))
			return;
		if (command !== upper) {
			if (upper === "H")
				v[0] += x;
			else if (upper === "V")
				v[0] += y;
			else for (let i = upper === "A" ? 5 : 0; i < count;
					i += 2) {
				v[i] += x;
				v[i + 1] += y;
			}
		}
		const ox = x, oy = y;
		if (upper === "H")
			x = v[0];
		else if (upper === "V")
			y = v[0];
		else {
			x = v[count - 2];
			y = v[count - 1];
		}
		if (upper === "M") {
			path.move(FLAT, x, y);
			sx = x;
			sy = y;
			command = command === "M" ? "L" : "l";
		} else if (upper === "C") {
			path.curve(FLAT, ...v);
			[cx, cy] = [v[2], v[3]];
		} else if (upper === "S") {
			const same = last === "C" || last === "S";
			path.curve(FLAT, same ? 2 * ox - cx : ox, same ?
				2 * oy - cy : oy, ...v);
			[cx, cy] = [v[0], v[1]];
		} else if (upper === "Q") {
			path.quadratic(FLAT, ...v);
			[cx, cy] = [v[0], v[1]];
		} else if (upper === "T") {
			const same = last === "Q" || last === "T";
			cx = same ? 2 * ox - cx : ox;
			cy = same ? 2 * oy - cy : oy;
			path.quadratic(FLAT, cx, cy, x, y);
		} else if (upper === "A")
			addSvgArc(path, ox, oy, ...v);
		else
			path.line(FLAT, x, y);
		last = upper;
	}
}

/** Add an arc that is given by its end points. */
function addSvgArc(path, x0, y0, rx, ry, degrees, large, sweep, x, y) {
	rx = Math.abs(rx);
	ry = Math.abs(ry);
	if (rx === 0 || ry === 0 || (x0 === x && y0 === y))
		return path.line(FLAT, x, y);
	const turn = degrees * Math.PI / 180;
	const c = Math.cos(turn), s = Math.sin(turn);
	const dx = (x0 - x) / 2, dy = (y0 - y) / 2;
	const px = c * dx + s * dy, py = c * dy - s * dx;
	const l = px * px / (rx * rx) + py * py / (ry * ry);
	if (l > 1) {
		rx *= Math.sqrt(l);
		ry *= Math.sqrt(l);
	}
	const d = rx * rx * py * py + ry * ry * px * px;
	const k = Math.sqrt(Math.max(0, rx * rx * ry * ry / d - 1)) *
		(large === sweep ? -1 : 1);
	const qx = k * rx * py / ry, qy = -k * ry * px / rx;
	const from = Math.atan2((py - qy) / ry, (px - qx) / rx);
	const to = Math.atan2((-py - qy) / ry, (-px - qx) / rx);
	path.ellipse(FLAT, c * qx - s * qy + (x0 + x) / 2, s * qx + c * qy +
		(y0 + y) / 2, rx, ry, turn, from, to, !sweep);
}

let path2DData;
class Path2D {
	#path;
	constructor(from) {
		this.#path = new PathData(from instanceof Path2D ? from.#path :
			undefined);
		if (from !== undefined && !(from instanceof Path2D))
			addSvgPath(this.#path, String(from));
	}
	static { path2DData = p => #path in p ? p.#path : null; }
	addPath(other, transform) {
		if (!(other instanceof Path2D))
			throw new TypeError("A Path2D is needed");
		const m = flatFromDict(transform);
		if (m.every(isFinite))
			this.#path.add(m, new PathData(other.#path));
	}
}
extend(Path2D, PATH);

/** Get a colour as a number, or -1. */
function canvasColour(text, element) {
	const known = canvasColours.get(text);
	if (known !== undefined)
		return known;
	const c = $.canvasColour(closedText(text.trim()));
	if (c === -2)
		return $.canvasColour(element !== null && element.isConnected ?
			getComputedStyle(element).color : "black");
	if (canvasColours.size > 500)
		canvasColours.clear();
	canvasColours.set(text, c);
	return c;
}
const canvasColours = new Map();

/**
 * Prepare a colour: close brackets that are left open, shorten numbers that
 * are too long and refuse a point without digits after it.
 */
function closedText(text) {
	if (!text.includes("("))
		return text;
	if (/\d\.(?!\d)/.test(text))
		return "";
	const open = text.split("(").length - text.split(")").length;
	return text.replace(/\d{30,}/g, "99999999") +
		")".repeat(Math.max(0, open));
}

/** Write a colour like scripts expect it. */
function canvasColourText(c) {
	const r = c & 255, g = c >>> 8 & 255, b = c >>> 16 & 255, a = c >>> 24;
	if (a === 255)
		return "#" + ((1 << 24) + (r << 16) + (g << 8) + b)
			.toString(16).slice(1);
	let alpha = Math.round(a / 2.55) / 100;
	if (Math.round(alpha * 255) !== a)
		alpha = Math.round(a / 0.255) / 1000;
	return `rgba(${r}, ${g}, ${b}, ${alpha})`;
}

let gradientData, patternData;
class CanvasGradient {
	#data;
	constructor(made, data) {
		if (made !== CANVAS_MADE)
			throw new TypeError("Illegal constructor");
		this.#data = data;
	}
	static { gradientData = g => #data in g ? g.#data : null; }
	addColorStop(offset, colour) {
		if (arguments.length < 2 || !isFinite(+offset))
			throw new TypeError("Wrong offset");
		offset = +offset;
		if (offset < 0 || offset > 1)
			throw domError(1);
		const c = canvasColour(String(colour), null);
		if (c === -1)
			throw domError(12);
		const stops = this.#data.stops;
		let at = stops.length;
		while (at > 0 && stops[at - 1][0] > offset)
			at--;
		stops.splice(at, 0, [offset, c & 255, c >>> 8 & 255,
			c >>> 16 & 255, c >>> 24]);
		this.#data.list = null;
	}
}
class CanvasPattern {
	#data;
	constructor(made, data) {
		if (made !== CANVAS_MADE)
			throw new TypeError("Illegal constructor");
		this.#data = data;
	}
	static { patternData = p => #data in p ? p.#data : null; }
	setTransform(transform) {
		const m = flatFromDict(transform);
		if (m.every(isFinite))
			this.#data.m = m;
	}
}

class TextMetrics {
	#v;
	constructor(made, v) {
		if (made !== CANVAS_MADE)
			throw new TypeError("Illegal constructor");
		this.#v = v;
	}
	static {
		for (const name of ["width", "actualBoundingBoxLeft",
				"actualBoundingBoxRight", "fontBoundingBoxAscent",
				"fontBoundingBoxDescent", "actualBoundingBoxAscent",
				"actualBoundingBoxDescent", "emHeightAscent",
				"emHeightDescent", "hangingBaseline",
				"alphabeticBaseline", "ideographicBaseline"])
			Object.defineProperty(this.prototype, name, {
				get() { return this.#v()[name]; },
				enumerable: true, configurable: true
			});
	}
}

class ImageData {
	#v;
	constructor(a, b, c, d) {
		if (arguments.length < 2)
			throw new TypeError("2 arguments are needed");
		let data = null, w, h, settings = c;
		if (typeof a === "object" && a !== null) {
			if (!(a instanceof Uint8ClampedArray))
				throw new TypeError("Wrong kind of array");
			data = a;
			w = b >>> 0;
			settings = d;
			if (data.length === 0 || data.length % 4 !== 0)
				throw domError(11);
			if (w === 0 || data.length / 4 % w !== 0)
				throw domError(1);
			h = data.length / 4 / w;
			if (c !== undefined && c >>> 0 !== h)
				throw domError(1);
		} else {
			w = a >>> 0;
			h = b >>> 0;
			if (w === 0 || h === 0)
				throw domError(1);
			if (w * h > 1 << 28)
				throw new RangeError("Too large");
			data = new Uint8ClampedArray(w * h * 4);
		}
		const space = settings?.colorSpace ?? "srgb";
		if (space !== "srgb" && space !== "display-p3")
			throw new TypeError("Wrong colour space");
		this.#v = { w, h, space };
		Object.defineProperty(this, "data", { value: data,
			enumerable: true, configurable: true });
	}
	get width() { return this.#v.w; }
	get height() { return this.#v.h; }
	get colorSpace() { return this.#v.space; }
	get pixelFormat() { return "rgba-unorm8"; }
}

/** Make an element that holds the pixels of something else. */
function newCanvas(w, h) {
	const e = document.createElement("canvas");
	const s = canvasState(e);
	s.w = w;
	s.h = h;
	$.canvasSize(e, w, h);
	s.made = true;
	return e;
}

/** Get what is known of the canvas of an element. */
function canvasState(e) {
	const d = $.data(e);
	return d.canvas || (d.canvas = { made: false, context: null, w: 0,
		h: 0, tainted: false });
}

/** Make the canvas of an element if it has none. */
function needCanvas(e) {
	const s = canvasState(e);
	if (!s.made) {
		s.w = canvasSize(e, "width", 300);
		s.h = canvasSize(e, "height", 150);
		s.made = true;
		$.canvasSize(e, s.w, s.h);
	}
	return s;
}

/** Give an element a new canvas after its size was set. */
function resetCanvas(e) {
	const s = canvasState(e);
	if (!s.made)
		return;
	s.made = false;
	s.tainted = false;
	needCanvas(e);
	if (s.context !== null)
		s.context.clean();
}

let bitmapCanvas, offscreenCanvas;

/**
 * Find the pixels of something that can be drawn.
 *
 * Returns the element with the pixels, their width and height and whether
 * scripts may not read them, or null if there is nothing to draw yet.
 */
function drawable(o) {
	if (o instanceof ImageBitmap) {
		const e = bitmapCanvas(o);
		if (e === null)
			throw domError(11);
		const s = canvasState(e);
		return { e, w: s.w, h: s.h, tainted: s.tainted, own: true };
	}
	const e = o instanceof OffscreenCanvas ? offscreenCanvas(o) : o;
	if (e instanceof HTMLCanvasElement) {
		const s = needCanvas(e);
		if (s.w === 0 || s.h === 0)
			throw domError(11);
		return { e, w: s.w, h: s.h, tainted: s.tainted };
	}
	if (e instanceof HTMLImageElement || (e instanceof Element &&
			e.localName === "image" && e.namespaceURI ===
			"http://www.w3.org/2000/svg")) {
		if (e.localName === "img" && !e.hasAttribute("src") &&
				!e.hasAttribute("srcset") && e.parentNode
				?.localName !== "picture")
			return null;
		const [state, w, h, closed] = $.picture(e);
		if (state === 3)
			throw domError(11);
		return state !== 2 || w === 0 || h === 0 ? null :
			{ e, w, h, tainted: closed };
	}
	if (o instanceof HTMLVideoElement)
		return null;
	throw new TypeError("This cannot be drawn");
}

/** A number and its unit. */
const LENGTH_PARTS = /^([-+]?(?:\d+\.?\d*|\.\d+)(?:e[-+]?\d+)?)([a-z%]+)$/i;

/** Read a font. Returns null if it is wrong. */
function canvasFont(text, element) {
	const probe = document.createElement("span").style;
	probe.font = text;
	const size = probe.fontSize;
	if (size === "" || /^(inherit|initial|unset|revert|revert-layer)$/i
			.test(text.trim()) || text.includes("var("))
		return null;
	const part = LENGTH_PARTS.exec(size);
	const around = () => element.isConnected ? parseFloat(
		getComputedStyle(element).fontSize) : 10;
	let px = CANVAS_SIZES[size];
	if (px === undefined && part !== null) {
		const unit = part[2].toLowerCase();
		px = LENGTHS[unit] !== undefined ? part[1] * LENGTHS[unit] :
			unit === "em" ? part[1] * around() :
			unit === "%" ? part[1] * around() / 100 :
			unit === "ex" || unit === "ch" ? part[1] * around() /
			2 : unit === "rem" ? part[1] * parseFloat(
			getComputedStyle(document.documentElement).fontSize) :
			undefined;
	}
	if (px === undefined) {
		if (size === "larger")
			px = around() * 1.2;
		else if (size === "smaller")
			px = around() / 1.2;
		else {
			const e = document.createElement("span");
			e.style.cssText = "position:absolute;font-size:" + size;
			(element.isConnected ? element.parentNode :
				document.documentElement).append(e);
			px = parseFloat(getComputedStyle(e).fontSize) || 10;
			e.remove();
		}
	}
	const weight = { "": 400, normal: 400, bold: 700, bolder: 700,
		lighter: 100 }[probe.fontWeight] ?? +probe.fontWeight;
	const style = probe.fontStyle;
	const families = probe.fontFamily.match(
		/"(?:[^"\\]|\\.)*"|'(?:[^'\\]|\\.)*'|[^,]+/g) ?? [];
	const names = families.map(s => s.trim()).filter(s => s !== "")
		.map(s => /^(serif|sans-serif|monospace|cursive|fantasy)$/i
		.test(s) ? s.toLowerCase() : s);
	const caps = probe.fontVariantCaps;
	return {
		size: px, weight,
		slant: style === "italic" ? 1 : style.startsWith("oblique") ?
			2 : 0,
		families: names.map(s => (/^["']/.test(s) ? s.slice(1, -1)
			.replace(/\\(.)/g, "$1") : s) + "\n").join(""),
		text: [style === "normal" || style === "" ? "" : style,
			caps === "small-caps" ? caps : "",
			weight === 400 ? "" : weight === 700 ? "bold" :
			String(weight), +px.toFixed(4) + "px",
			names.join(", ")].filter(s => s !== "").join(" ")
	};
}
const canvasFonts = new Map();

const TRANSFORM_KEEPS = Object.freeze({
	m: FLAT, clips: [], fill: "#000000", fillColour: 0xff000000,
	fillPaint: null, stroke: "#000000", strokeColour: 0xff000000,
	strokePaint: null, alpha: 1, operator: 0, width: 1, cap: 0, join: 0,
	miter: 10, dash: [], dashNumbers: NO_DASH, dashStart: 0,
	shadow: 0, shadowBlur: 0, shadowX: 0, shadowY: 0, smooth: true,
	quality: "low", font: null, align: "start", baseline: "alphabetic",
	direction: "inherit", letterSpacing: "0px", wordSpacing: "0px",
	kerning: "auto", stretch: "normal", caps: "normal", rendering: "auto",
	lang: "inherit"
});

/** Everything behind a drawing context. */
class CanvasPainter {
	constructor(element, options, canvas) {
		this.element = element;
		this.canvas = canvas;
		this.options = options;
		this.clean();
	}
	clean() {
		this.s = { ...TRANSFORM_KEEPS };
		this.saved = [];
		this.path = new PathData();
		this.inverse = undefined;
		if (this.options.alpha === false)
			this.black(0, 0, 1e6, 1e6);
	}
	/** Fill an area with black, for a canvas without opacity. */
	black(x, y, w, h) {
		const path = new PathData();
		path.rect(this.s.m, x, y, w, h);
		canvasNumbers.fill(0);
		canvasNumbers[N_ALPHA] = 1;
		canvasNumbers[N_COLOUR] = 0xff000000;
		canvasNumbers.set(FLAT, N_MATRIX);
		canvasNumbers[N_PAINT] = -1;
		canvasNumbers[N_LENGTH] = path.n;
		$.canvasDraw(this.element, canvasNumbers, path.p, NO_DASH, null,
			this.s.clips);
	}
	get m() { return this.s.m; }
	set m(m) { this.s.m = m; }
	/** Write what all drawings need. */
	begin(m, evenOdd, length) {
		const v = canvasNumbers, s = this.s;
		v.fill(0);
		v[N_EVEN_ODD] = evenOdd ? 1 : 0;
		v[N_OPERATOR] = s.operator;
		v[N_ALPHA] = s.alpha;
		v.set(m, N_MATRIX);
		v[N_LENGTH] = length;
		v[N_PAINT] = -1;
		if (s.shadow >>> 24 !== 0 && (s.shadowBlur > 0 ||
				s.shadowX !== 0 || s.shadowY !== 0)) {
			v[N_SHADOW] = s.shadow;
			v[N_BLUR] = s.shadowBlur;
			v[N_SHADOW_X] = s.shadowX;
			v[N_SHADOW_Y] = s.shadowY;
		}
		return v;
	}
	/** Write the line style. */
	line(v) {
		const s = this.s;
		v[N_STROKE] = 1;
		v[N_WIDTH] = s.width;
		v[N_CAP] = s.cap;
		v[N_JOIN] = s.join;
		v[N_MITER] = s.miter;
		v[N_DASH_START] = s.dashStart;
	}
	/** Write the paint. The matrix goes from its space to the path.
	 * Returns its data, or undefined if nothing is painted. */
	paint(v, stroke, m) {
		const s = this.s;
		const paint = stroke ? s.strokePaint : s.fillPaint;
		if (paint === null) {
			v[N_COLOUR] = stroke ? s.strokeColour : s.fillColour;
			return null;
		}
		const g = gradientData(paint);
		if (g !== null) {
			if (g.stops.length === 0 || (g.kind === 0 && g.v[0] ===
					g.v[2] && g.v[1] === g.v[3]) ||
					(g.kind === 1 && g.v[0] === g.v[3] &&
					g.v[1] === g.v[4] && g.v[2] === g.v[5]))
				return undefined;
			v[N_PAINT] = g.kind;
			v.set(m, N_PAINT_MATRIX);
			if (g.kind === 0)
				v.set(g.v, N_X1);
			else if (g.kind === 1) {
				v[N_X1] = g.v[3];
				v[N_Y1] = g.v[4];
				v[N_R] = g.v[5];
				v[N_X2] = g.v[0];
				v[N_Y2] = g.v[1];
				v[N_FOCUS_R] = g.v[2];
			} else {
				v[N_X1] = g.v[1];
				v[N_Y1] = g.v[2];
				v[N_R] = g.v[0];
			}
			return g.list ?? (g.list = new Float32Array(
				g.stops.flat()));
		}
		const p = patternData(paint);
		v[N_PAINT] = 2;
		v.set(flatProduct(m, p.m), N_PAINT_MATRIX);
		v[N_EDGE_X] = p.edges[0];
		v[N_EDGE_Y] = p.edges[1];
		v[N_SHARP] = s.smooth ? 0 : 1;
		v[N_FROM_W] = v[N_SOURCE_W] = p.w;
		v[N_FROM_H] = v[N_SOURCE_H] = p.h;
		if (p.tainted)
			canvasState(this.element).tainted = true;
		return p.e;
	}
	/** Fill or stroke a path with a matrix from it to the canvas. */
	draw(path, m, stroke, evenOdd, toPaint = FLAT) {
		needCanvas(this.element);
		if (path.n === 0 && this.s.operator === 0)
			return;
		if (flatInverse(this.s.m) === null)
			return;
		const v = this.begin(m, evenOdd, path.n);
		if (stroke)
			this.line(v);
		const data = this.paint(v, stroke, toPaint);
		if (data === undefined)
			return;
		$.canvasDraw(this.element, v, path.p, stroke ?
			this.s.dashNumbers : NO_DASH, data, this.s.clips);
	}
	fillPath(path, evenOdd) {
		if (path === null)
			this.draw(this.path, FLAT, false, evenOdd, this.s.m);
		else
			this.draw(path, this.s.m, false, evenOdd);
	}
	strokePath(path) {
		if (path === null) {
			const back = flatInverse(this.s.m);
			if (back === null)
				return;
			path = this.path.moved(back);
		}
		this.draw(path, this.s.m, true, false);
	}
	picture(source, sx, sy, sw, sh, x, y, w, h) {
		needCanvas(this.element);
		if (sw < 0) {
			sx += sw;
			sw = -sw;
		}
		if (sh < 0) {
			sy += sh;
			sh = -sh;
		}
		if (sw === 0 || sh === 0 || flatInverse(this.s.m) === null)
			return;
		if (w < 0) {
			x += w;
			w = -w;
		}
		if (h < 0) {
			y += h;
			h = -h;
		}
		const kx = w / sw, ky = h / sh;
		const left = Math.max(sx, 0), top = Math.max(sy, 0);
		const right = Math.min(sx + sw, source.w);
		const bottom = Math.min(sy + sh, source.h);
		if (right <= left || bottom <= top || w === 0 || h === 0)
			return;
		const path = new PathData();
		path.rect(FLAT, x + (left - sx) * kx, y + (top - sy) * ky,
			(right - left) * kx, (bottom - top) * ky);
		const v = this.begin(this.s.m, false, path.n);
		v[N_PAINT] = 2;
		v.set([kx, 0, 0, ky, x - sx * kx, y - sy * ky],
			N_PAINT_MATRIX);
		v[N_EDGE_X] = v[N_EDGE_Y] = 1;
		v[N_SHARP] = this.s.smooth ? 0 : 1;
		v[N_FROM_X] = left;
		v[N_FROM_Y] = top;
		v[N_FROM_W] = right - left;
		v[N_FROM_H] = bottom - top;
		v[N_SOURCE_W] = source.w;
		v[N_SOURCE_H] = source.h;
		if (source.tainted)
			canvasState(this.element).tainted = true;
		$.canvasDraw(this.element, v, path.p, NO_DASH, source.e,
			this.s.clips);
	}
	clip(path, evenOdd) {
		const shape = path === null ? new PathData(this.path) :
			path.moved(this.s.m);
		this.s.clips = [...this.s.clips, shape.p, shape.n, !!evenOdd];
	}
	font() {
		return this.s.font ?? (this.s.font = canvasFont(
			"10px sans-serif", this.element));
	}
	/** Whether texts go from right to left. */
	rtl() {
		const d = this.s.direction;
		if (d !== "inherit")
			return d === "rtl";
		return getComputedStyle(this.element.isConnected ?
			this.element : document.documentElement).direction ===
			"rtl";
	}
	/** Get what the native functions need for a text. */
	textArguments(text) {
		const f = this.font(), s = this.s;
		const space = v => {
			const p = LENGTH_PARTS.exec(v);
			return p[1] * (LENGTHS[p[2]] ?? f.size *
				({ ex: 0.5, ch: 0.5, cap: 0.7, lh: 1.2 }[p[2]] ??
				1));
		};
		return [this.element, f.families, f.size, f.weight, f.slant,
			space(s.letterSpacing), space(s.wordSpacing),
			this.rtl() ? 1 : 0,
			String(text).replace(/[\t\n\f\r\v]/g, " ")];
	}
	/** Get the place of a text beside its point. */
	textPlace(args, measured) {
		const s = this.s, [width, ascent, descent, , caps] = measured;
		const right = s.align === "right" || s.align === (args[7] ?
			"start" : "end");
		return [s.align === "center" ? -width / 2 : right ? -width : 0,
			{ top: ascent, hanging: caps || ascent * 0.8,
				middle: (ascent - descent) / 2,
				ideographic: -descent, bottom: -descent
			}[s.baseline] ?? 0];
	}
	text(text, x, y, most, stroke) {
		if (most !== undefined && !(most > 0))
			return;
		const args = this.textArguments(text);
		const measured = $.canvasMeasure(...args);
		const p = new Float32Array($.canvasOutline(...args));
		const [dx, dy] = this.textPlace(args, measured);
		const k = most !== undefined && measured[0] > most ? most /
			measured[0] : 1;
		const to = [k, 0, 0, 1, x + dx * k, y + dy];
		const shape = new PathData();
		shape.add(to, { p, n: p.length, x: 0, y: 0 });
		this.draw(shape, this.s.m, stroke, false);
	}
	measure(text) {
		const args = this.textArguments(text);
		const measured = $.canvasMeasure(...args);
		const [dx, dy] = this.textPlace(args, measured);
		const [width, ascent, descent, , caps] = measured;
		let all = null;
		return new TextMetrics(CANVAS_MADE, () => {
			if (all !== null)
				return all;
			const p = new Float32Array($.canvasOutline(...args));
			const box = p.length === 0 ? [0, 0, 0, 0] : pathBox(p);
			const size = args[2], em = ascent + descent || 1;
			return all = { width,
				actualBoundingBoxLeft: -dx - box[0] + 0,
				actualBoundingBoxRight: dx + box[2],
				actualBoundingBoxAscent: -dy - box[1] + 0,
				actualBoundingBoxDescent: dy + box[3],
				fontBoundingBoxAscent: ascent - dy,
				fontBoundingBoxDescent: descent + dy,
				emHeightAscent: size * ascent / em - dy,
				emHeightDescent: size * descent / em + dy,
				hangingBaseline: (caps || ascent * 0.8) - dy,
				alphabeticBaseline: -dy + 0,
				ideographicBaseline: -descent - dy };
		});
	}
}

/** Get the area of a path. */
function pathBox(p) {
	const out = [Infinity, Infinity, -Infinity, -Infinity];
	for (let i = 0; i < p.length;) {
		const kind = p[i++];
		for (let k = kind === 1 ? 0 : kind === 3 ? 3 : 1; k > 0;
				k--, i += 2) {
			out[0] = Math.min(out[0], p[i]);
			out[1] = Math.min(out[1], p[i + 1]);
			out[2] = Math.max(out[2], p[i]);
			out[3] = Math.max(out[3], p[i + 1]);
		}
	}
	return out;
}

/** Sort the arguments of fill() and clip(): a path and a rule. */
function pathAndRule(args) {
	let path = null, rule = args[0];
	if (typeof rule === "object" && rule !== null) {
		path = path2DData(rule);
		if (path === null)
			throw new TypeError("A Path2D is needed");
		rule = args[1];
	} else if (args.length > 1)
		throw new TypeError("A Path2D is needed");
	rule = rule === undefined ? "nonzero" : String(rule);
	if (rule !== "nonzero" && rule !== "evenodd")
		throw new TypeError("Wrong fill rule");
	return [path, rule === "evenodd"];
}

class CanvasRenderingContext2D {
	#c;
	constructor(made, painter) {
		if (made !== CANVAS_MADE)
			throw new TypeError("Illegal constructor");
		this.#c = painter;
	}
	static { this.painter = o => #c in o ? o.#c : null; }
}
class OffscreenCanvasRenderingContext2D {
	#c;
	constructor(made, painter) {
		if (made !== CANVAS_MADE)
			throw new TypeError("Illegal constructor");
		this.#c = painter;
	}
	static { this.painter = o => #c in o ? o.#c : null; }
}
const painterOf = CanvasRenderingContext2D.painter;
const offscreenPainterOf = OffscreenCanvasRenderingContext2D.painter;
delete CanvasRenderingContext2D.painter;
delete OffscreenCanvasRenderingContext2D.painter;

/** Get what is behind a drawing context. */
function contextOf(o) {
	const c = painterOf(o) ?? offscreenPainterOf(o);
	if (c === null)
		throw new TypeError("This is not a drawing context");
	return c;
}

const oneOf = (name, list) => ({
	get() { return contextOf(this).s[name]; },
	set(v) {
		v = String(v);
		if (list.includes(v))
			contextOf(this).s[name] = v;
	}
});
const oneOfPlaces = (name, list) => ({
	get() { return list[contextOf(this).s[name]]; },
	set(v) {
		const at = list.indexOf(String(v));
		if (at >= 0)
			contextOf(this).s[name] = at;
	}
});
const numberIf = (name, ok) => ({
	get() { return contextOf(this).s[name]; },
	set(v) {
		v = +v;
		if (isFinite(v) && ok(v))
			contextOf(this).s[name] = v;
	}
});
const spaceOf = name => ({
	get() { return contextOf(this).s[name]; },
	set(v) {
		const p = /^\s*([-+]?(?:\d+\.?\d*|\.\d+)(?:e[-+]?\d+)?)(px|in|cm|mm|q|pt|pc|em|rem|ex|ch|ic|cap|lh)\s*$/i
			.exec(String(v));
		if (p !== null)
			contextOf(this).s[name] = +p[1] + p[2].toLowerCase();
	}
});
const paintOf = name => ({
	get() {
		const s = contextOf(this).s;
		return s[name + "Paint"] ?? s[name];
	},
	set(v) {
		const c = contextOf(this);
		if (typeof v === "object" && v !== null && (gradientData(v) !==
				null || patternData(v) !== null)) {
			c.s[name + "Paint"] = v;
			return;
		}
		const colour = canvasColour(String(v), c.element);
		if (colour === -1)
			return;
		c.s[name] = canvasColourText(colour);
		c.s[name + "Colour"] = colour;
		c.s[name + "Paint"] = null;
	}
});
const CONTEXT_STATE = {
	fillStyle: paintOf("fill"),
	strokeStyle: paintOf("stroke"),
	globalAlpha: numberIf("alpha", v => v >= 0 && v <= 1),
	globalCompositeOperation: oneOfPlaces("operator", CANVAS_OPERATORS),
	lineWidth: numberIf("width", v => v > 0),
	miterLimit: numberIf("miter", v => v > 0),
	lineDashOffset: numberIf("dashStart", () => true),
	lineCap: oneOfPlaces("cap", CANVAS_CAPS),
	lineJoin: oneOfPlaces("join", CANVAS_JOINS),
	shadowBlur: numberIf("shadowBlur", v => v >= 0),
	shadowOffsetX: numberIf("shadowX", () => true),
	shadowOffsetY: numberIf("shadowY", () => true),
	shadowColor: {
		get() { return canvasColourText(contextOf(this).s.shadow); },
		set(v) {
			const c = contextOf(this);
			const colour = canvasColour(String(v), c.element);
			if (colour !== -1)
				c.s.shadow = colour;
		}
	},
	imageSmoothingEnabled: {
		get() { return contextOf(this).s.smooth; },
		set(v) { contextOf(this).s.smooth = !!v; }
	},
	imageSmoothingQuality: oneOf("quality", ["low", "medium", "high"]),
	font: {
		get() { return contextOf(this).font().text; },
		set(v) {
			const c = contextOf(this), text = String(v);
			let font = canvasFonts.get(text);
			if (font === undefined) {
				font = canvasFont(text, c.element);
				if (/^[^"']*\d(px|pt|pc|in|cm|mm)\b/.test(text))
					canvasFonts.set(text, font);
			}
			if (font !== null)
				c.s.font = font;
		}
	},
	textAlign: oneOf("align", ["start", "end", "left", "right", "center"]),
	textBaseline: oneOf("baseline", ["top", "hanging", "middle",
		"alphabetic", "ideographic", "bottom"]),
	direction: oneOf("direction", ["ltr", "rtl", "inherit"]),
	letterSpacing: spaceOf("letterSpacing"),
	wordSpacing: spaceOf("wordSpacing"),
	fontKerning: oneOf("kerning", ["auto", "normal", "none"]),
	fontStretch: oneOf("stretch", ["ultra-condensed", "extra-condensed",
		"condensed", "semi-condensed", "normal", "semi-expanded",
		"expanded", "extra-expanded", "ultra-expanded"]),
	fontVariantCaps: oneOf("caps", ["normal", "small-caps",
		"all-small-caps", "petite-caps", "all-petite-caps", "unicase",
		"titling-caps"]),
	textRendering: oneOf("rendering", ["auto", "optimizeSpeed",
		"optimizeLegibility", "geometricPrecision"]),
	lang: {
		get() { return contextOf(this).s.lang; },
		set(v) { contextOf(this).s.lang = String(v); }
	}
};

/** Read a size for image data. */
function pixelCount(v) {
	v = +v;
	if (!isFinite(v))
		throw new TypeError("Wrong size");
	return Math.trunc(v);
}

const CONTEXT = {
	get canvas() { return contextOf(this).canvas; },
	getContextAttributes() {
		const o = contextOf(this).options;
		return { alpha: o.alpha !== false, colorSpace: "srgb",
			colorType: "unorm8", desynchronized: false,
			willReadFrequently: !!o.willReadFrequently };
	},
	isContextLost() { return false; },
	save() {
		const c = contextOf(this);
		c.saved.push({ ...c.s });
	},
	restore() {
		const c = contextOf(this);
		if (c.saved.length > 0)
			c.s = c.saved.pop();
	},
	reset() {
		const c = contextOf(this), s = needCanvas(c.element);
		$.canvasSize(c.element, s.w, s.h);
		s.tainted = false;
		c.clean();
	},
	scale(...v) {
		if (readNumbers(v, 2)) {
			const c = contextOf(this);
			c.m = flatProduct(c.m, [v[0], 0, 0, v[1], 0, 0]);
		}
	},
	rotate(...v) {
		if (readNumbers(v, 1)) {
			const c = contextOf(this);
			const a = Math.cos(v[0]), b = Math.sin(v[0]);
			c.m = flatProduct(c.m, [a, b, -b, a, 0, 0]);
		}
	},
	translate(...v) {
		if (readNumbers(v, 2)) {
			const c = contextOf(this);
			c.m = flatProduct(c.m, [1, 0, 0, 1, v[0], v[1]]);
		}
	},
	transform(...v) {
		if (readNumbers(v, 6)) {
			const c = contextOf(this);
			c.m = flatProduct(c.m, v);
		}
	},
	setTransform(...v) {
		const c = contextOf(this);
		if (v.length === 0 || (v.length === 1 && (v[0] === undefined ||
				v[0] === null || typeof v[0] === "object"))) {
			const m = flatFromDict(v[0]);
			if (m.every(isFinite))
				c.m = m;
		} else if (readNumbers(v, 6))
			c.m = v.slice(0, 6);
	},
	resetTransform() { contextOf(this).m = FLAT; },
	getTransform() { return new DOMMatrix(contextOf(this).m); },
	beginPath() { contextOf(this).path = new PathData(); },
	fill(...v) {
		const [path, evenOdd] = pathAndRule(v);
		contextOf(this).fillPath(path, evenOdd);
	},
	stroke(...v) {
		const path = v.length === 0 ? null : path2DData(Object(v[0]));
		if (v.length > 0 && path === null)
			throw new TypeError("A Path2D is needed");
		contextOf(this).strokePath(path);
	},
	clip(...v) {
		const [path, evenOdd] = pathAndRule(v);
		contextOf(this).clip(path, evenOdd);
	},
	isPointInPath(...v) {
		const own = typeof v[0] === "object" && v[0] !== null ?
			v.shift() : null;
		const path = own === null ? null : path2DData(own);
		if (own !== null && path === null)
			throw new TypeError("A Path2D is needed");
		const finite = readNumbers(v, 2);
		const evenOdd = pathAndRule(v.slice(2, 3))[1];
		const c = contextOf(this), p = path ?? c.path;
		if (!finite || p.n === 0 || flatInverse(c.m) === null)
			return false;
		return $.canvasCovers(c.begin(path === null ? FLAT : c.m,
			evenOdd, p.n), p.p, NO_DASH, v[0], v[1]);
	},
	isPointInStroke(...v) {
		const own = typeof v[0] === "object" && v[0] !== null ?
			v.shift() : null;
		let path = own === null ? null : path2DData(own);
		if (own !== null && path === null)
			throw new TypeError("A Path2D is needed");
		const finite = readNumbers(v, 2);
		const c = contextOf(this), back = flatInverse(c.m);
		if (!finite || back === null)
			return false;
		path ??= c.path.moved(back);
		const numbers = c.begin(c.m, false, path.n);
		c.line(numbers);
		return path.n > 0 && $.canvasCovers(numbers, path.p,
			c.s.dashNumbers, v[0], v[1]);
	},
	clearRect(...v) {
		if (!readNumbers(v, 4))
			return;
		const c = contextOf(this), path = new PathData();
		needCanvas(c.element);
		if (c.options.alpha === false)
			return c.black(...v);
		if (v[2] === 0 || v[3] === 0)
			return;
		path.rect(c.m, v[0], v[1], v[2], v[3]);
		const n = c.begin(FLAT, false, path.n);
		n[N_OPERATOR] = CANVAS_ERASE;
		n[N_ALPHA] = 1;
		n[N_COLOUR] = 0xff000000;
		n[N_SHADOW] = 0;
		$.canvasDraw(c.element, n, path.p, NO_DASH, null, c.s.clips);
	},
	fillRect(...v) {
		if (!readNumbers(v, 4))
			return;
		const c = contextOf(this), path = new PathData();
		if (v[2] !== 0 && v[3] !== 0)
			path.rect(FLAT, v[0], v[1], v[2], v[3]);
		c.draw(path, c.m, false, false);
	},
	strokeRect(...v) {
		if (!readNumbers(v, 4))
			return;
		const c = contextOf(this), path = new PathData();
		if (v[2] === 0 && v[3] === 0)
			return;
		if (v[2] === 0 || v[3] === 0) {
			path.move(FLAT, v[0], v[1]);
			path.line(FLAT, v[0] + v[2], v[1] + v[3]);
			path.close();
		} else
			path.rect(FLAT, v[0], v[1], v[2], v[3]);
		c.draw(path, c.m, true, false);
	},
	setLineDash(list) {
		const dash = Array.from(list, v => +v), s = contextOf(this).s;
		if (dash.some(v => !isFinite(v) || v < 0))
			return;
		s.dash = dash.length % 2 === 1 ? [...dash, ...dash] : dash;
		s.dashNumbers = s.dash.every(v => v === 0) ? NO_DASH :
			new Float32Array(s.dash);
	},
	getLineDash() { return [...contextOf(this).s.dash]; },
	createLinearGradient(...v) {
		if (!readNumbers(v, 4))
			throw new TypeError("Wrong number");
		return new CanvasGradient(CANVAS_MADE, { kind: 0,
			v: v.slice(0, 4), stops: [], list: null,
			element: contextOf(this).element });
	},
	createRadialGradient(...v) {
		if (!readNumbers(v, 6))
			throw new TypeError("Wrong number");
		if (v[2] < 0 || v[5] < 0)
			throw domError(1);
		return new CanvasGradient(CANVAS_MADE, { kind: 1,
			v: v.slice(0, 6), stops: [], list: null,
			element: contextOf(this).element });
	},
	createConicGradient(...v) {
		if (!readNumbers(v, 3))
			throw new TypeError("Wrong number");
		return new CanvasGradient(CANVAS_MADE, { kind: 3,
			v: v.slice(0, 3), stops: [], list: null,
			element: contextOf(this).element });
	},
	createPattern(image, repetition) {
		if (arguments.length < 2)
			throw new TypeError("2 arguments are needed");
		repetition = repetition === null ? "" : String(repetition);
		const edges = CANVAS_EDGES[repetition || "repeat"];
		const from = drawable(image);
		if (edges === undefined || !Object.hasOwn(CANVAS_EDGES,
				repetition || "repeat"))
			throw domError(12);
		if (from === null)
			return null;
		const e = !from.own && (from.e instanceof HTMLCanvasElement ||
			from.w * from.h < 1 << 18) ? copyCanvas(from) : from.e;
		return new CanvasPattern(CANVAS_MADE, { e, w: from.w,
			h: from.h, edges, m: FLAT, tainted: from.tainted });
	},
	drawImage(image, ...v) {
		if (v.length !== 2 && v.length !== 4 && v.length !== 8)
			throw new TypeError("Wrong number of arguments");
		const finite = readNumbers(v, v.length);
		const from = drawable(image);
		if (from === null || !finite)
			return;
		const c = contextOf(this), { w, h } = from;
		if (v.length === 2)
			c.picture(from, 0, 0, w, h, v[0], v[1], w, h);
		else if (v.length === 4)
			c.picture(from, 0, 0, w, h, ...v);
		else
			c.picture(from, ...v);
	},
	fillText(text, ...v) {
		if (readNumbers(v, Math.max(2, v.length > 2 && v[2] !==
				undefined ? 3 : 2)))
			contextOf(this).text(text, v[0], v[1], v[2], false);
	},
	strokeText(text, ...v) {
		if (readNumbers(v, Math.max(2, v.length > 2 && v[2] !==
				undefined ? 3 : 2)))
			contextOf(this).text(text, v[0], v[1], v[2], true);
	},
	measureText(text) {
		if (arguments.length < 1)
			throw new TypeError("1 argument is needed");
		return contextOf(this).measure(text);
	},
	createImageData(a, b, settings) {
		contextOf(this);
		if (a instanceof ImageData)
			return new ImageData(a.width, a.height);
		if (arguments.length < 2)
			throw new TypeError("2 arguments are needed");
		const w = Math.abs(pixelCount(a)), h = Math.abs(pixelCount(b));
		return new ImageData(w, h, settings);
	},
	getImageData(...v) {
		if (v.length < 4)
			throw new TypeError("4 arguments are needed");
		let [x, y, w, h] = v.slice(0, 4).map(pixelCount);
		if (w === 0 || h === 0)
			throw domError(1);
		const c = contextOf(this);
		if (needCanvas(c.element).tainted)
			throw domError(18);
		if (w < 0) {
			x += w;
			w = -w;
		}
		if (h < 0) {
			y += h;
			h = -h;
		}
		const out = new ImageData(w, h, v[4]);
		$.canvasGet(c.element, out.data, x, y, w);
		return out;
	},
	putImageData(image, ...v) {
		if (!(image instanceof ImageData))
			throw new TypeError("Image data is needed");
		if (v.length !== 2 && v.length < 6)
			throw new TypeError("Wrong number of arguments");
		const n = v.slice(0, 6).map(pixelCount);
		const { data, width, height } = image, c = contextOf(this);
		if (data.length === 0)
			throw domError(11);
		let [x, y, left = 0, top = 0, w = width, h = height] = n;
		if (w < 0) {
			left += w;
			w = -w;
		}
		if (h < 0) {
			top += h;
			h = -h;
		}
		const right = Math.min(left + w, width);
		const bottom = Math.min(top + h, height);
		left = Math.max(left, 0);
		top = Math.max(top, 0);
		needCanvas(c.element);
		if (right > left && bottom > top)
			$.canvasPut(c.element, data, width, x, y, left, top,
				right - left, bottom - top);
	}
};

/** Copy the pixels of something that can be drawn to a new canvas. */
function copyCanvas(from, sx = 0, sy = 0, sw = from.w, sh = from.h, w = sw,
		h = sh, smooth = true) {
	const e = newCanvas(w, h);
	const c = new CanvasPainter(e, {});
	c.s.smooth = smooth;
	c.picture(from, sx, sy, sw, sh, 0, 0, w, h);
	canvasState(e).tainted = from.tainted;
	return e;
}

for (const Class of [CanvasRenderingContext2D,
		OffscreenCanvasRenderingContext2D]) {
	extend(Class, PATH);
	extend(Class, CONTEXT);
	for (const name in CONTEXT_STATE)
		Object.defineProperty(Class.prototype, name, {
			...CONTEXT_STATE[name], enumerable: true,
			configurable: true
		});
}
pathOf = o => {
	const path = path2DData(o);
	return path !== null ? { path, m: FLAT } : contextOf(o);
};
extend(CanvasRenderingContext2D, {
	drawFocusIfNeeded(...v) {
		const element = v.pop(), c = contextOf(this);
		const path = v.length > 0 ? path2DData(v[0]) : null;
		if (!(element instanceof Element) || (v.length > 0 && path ===
				null))
			throw new TypeError("An element is needed");
		if (document.activeElement !== element ||
				!c.canvas.contains(element))
			return;
		const before = c.s;
		c.s = { ...before, width: 2, cap: 0, join: 1, dash: [],
			dashNumbers: NO_DASH, strokePaint: null,
			strokeColour: 0xffe08020, shadow: 0, alpha: 1 };
		c.strokePath(path);
		c.s = before;
	}
});

class ImageBitmapRenderingContext {
	#e;
	#canvas;
	constructor(made, element, canvas) {
		if (made !== CANVAS_MADE)
			throw new TypeError("Illegal constructor");
		this.#e = element;
		this.#canvas = canvas;
	}
	clean() {}
	get canvas() { return this.#canvas; }
	transferFromImageBitmap(bitmap) {
		const s = needCanvas(this.#e);
		if (bitmap === null) {
			$.canvasSize(this.#e, s.w, s.h);
			return;
		}
		const from = drawable(bitmap);
		s.w = from.w;
		s.h = from.h;
		s.tainted = from.tainted;
		$.canvasSize(this.#e, s.w, s.h);
		new CanvasPainter(this.#e, {}).picture(from, 0, 0, s.w, s.h, 0,
			0, s.w, s.h);
		bitmap.close();
	}
}

/** Get the context of a canvas. */
function canvasContext(element, canvas, kind, options, Class) {
	kind = String(kind);
	if (kind !== "2d" && kind !== "bitmaprenderer")
		return null;
	const s = canvasState(element);
	if (s.context === null) {
		needCanvas(element);
		s.kind = kind;
		options = options === null || typeof options !== "object" ? {} :
			{ alpha: options.alpha, willReadFrequently:
				options.willReadFrequently };
		if (options.alpha !== undefined)
			options.alpha = !!options.alpha;
		if (kind === "2d") {
			s.context = new CanvasPainter(element, options, canvas);
			s.given = new Class(CANVAS_MADE, s.context);
		} else
			s.given = s.context = new ImageBitmapRenderingContext(
				CANVAS_MADE, element, canvas);
	}
	return s.kind === kind ? s.given : null;
}

/** Make a PNG file of a canvas. Returns null for an empty one. */
function canvasFile(element) {
	const s = needCanvas(element);
	if (s.tainted)
		throw domError(18);
	const file = s.w === 0 || s.h === 0 ? null : $.canvasPNG(element);
	return file === null ? null : new Uint8Array(file);
}

const HTMLCanvasElement = html("HTMLCanvasElement", "canvas", {}, {
	get width() { return canvasSize(this, "width", 300); },
	set width(v) {
		v >>>= 0;
		this.setAttribute("width", v > 0x7fffffff ? 300 : v);
	},
	get height() { return canvasSize(this, "height", 150); },
	set height(v) {
		v >>>= 0;
		this.setAttribute("height", v > 0x7fffffff ? 150 : v);
	},
	setAttribute(name, value) {
		Element.prototype.setAttribute.call(this, name, value);
		if (/^(width|height)$/i.test(name))
			resetCanvas(this);
	},
	removeAttribute(name) {
		const had = this.hasAttribute(name);
		Element.prototype.removeAttribute.call(this, name);
		if (had && /^(width|height)$/i.test(name))
			resetCanvas(this);
	},
	getContext(kind, options) {
		if (arguments.length < 1)
			throw new TypeError("1 argument is needed");
		if (canvasState(this).moved)
			throw domError(11);
		return canvasContext(this, this, kind, options,
			CanvasRenderingContext2D);
	},
	toDataURL() {
		const file = canvasFile(this);
		return file === null ? "data:," : "data:image/png;base64," +
			window.btoa(binaryOf(file));
	},
	toBlob(callback) {
		if (typeof callback !== "function")
			throw new TypeError("A function is needed");
		const file = canvasFile(this);
		window.setTimeout(() => callback(file === null ? null :
			new Blob([file], { type: "image/png" })), 0);
	},
	transferControlToOffscreen() {
		const s = canvasState(this);
		if (s.context !== null || s.moved)
			throw domError(11);
		s.moved = true;
		return new OffscreenCanvas(CANVAS_MADE, this);
	}
});

class ImageBitmap {
	#e;
	constructor(made, element) {
		if (made !== CANVAS_MADE)
			throw new TypeError("Illegal constructor");
		this.#e = element;
	}
	static { bitmapCanvas = b => b.#e; }
	get width() { return this.#e === null ? 0 : canvasState(this.#e).w; }
	get height() { return this.#e === null ? 0 : canvasState(this.#e).h; }
	close() { this.#e = null; }
}

class OffscreenCanvas extends EventTarget {
	#e;
	constructor(w, h) {
		super();
		if (w === CANVAS_MADE) {
			this.#e = h;
			return;
		}
		if (arguments.length < 2)
			throw new TypeError("2 arguments are needed");
		w = +w;
		h = +h;
		if (!(w >= 0 && h >= 0 && isFinite(w) && isFinite(h)))
			throw new TypeError("Wrong size");
		this.#e = document.createElement("canvas");
		this.#e.setAttribute("width", Math.trunc(w));
		this.#e.setAttribute("height", Math.trunc(h));
	}
	static { offscreenCanvas = o => o.#e; }
	get width() { return canvasSize(this.#e, "width", 300); }
	set width(v) { this.#e.setAttribute("width", Math.trunc(+v) || 0); }
	get height() { return canvasSize(this.#e, "height", 150); }
	set height(v) { this.#e.setAttribute("height", Math.trunc(+v) || 0); }
	getContext(kind, options) {
		if (!["2d", "bitmaprenderer", "webgl", "webgl2", "webgpu"]
				.includes(String(kind)))
			throw new TypeError("Wrong kind of context");
		return canvasContext(this.#e, this, kind, options,
			OffscreenCanvasRenderingContext2D);
	}
	transferToImageBitmap() {
		const s = canvasState(this.#e);
		if (s.context === null || s.kind !== "2d" || s.w === 0 ||
				s.h === 0)
			throw domError(11);
		const e = copyCanvas({ e: this.#e, w: s.w, h: s.h,
			tainted: s.tainted });
		$.canvasSize(this.#e, s.w, s.h);
		return new ImageBitmap(CANVAS_MADE, e);
	}
	async convertToBlob() {
		const file = canvasFile(this.#e);
		if (file === null)
			throw domError(1);
		return new Blob([file], { type: "image/png" });
	}
}

/** Load the picture in a blob. */
function blobPicture(blob) {
	return new Promise((done, fail) => {
		const e = document.createElement("img");
		e.onload = () => done(e);
		e.onerror = () => fail(domError(11));
		e.src = `data:${blob.type || "image/png"};base64,` +
			window.btoa(binaryOf(blobBytes(blob)));
	});
}

/** Make an image bitmap, see the HTML standard. */
async function createImageBitmap(image, ...v) {
	const options = (v.length % 2 === 1 ? v.pop() : null) ?? {};
	const area = v.length >= 4 ? v.slice(0, 4).map(x => x | 0) : null;
	if (v.length !== 0 && v.length < 4)
		throw new TypeError("Wrong number of arguments");
	if (area !== null && (area[2] === 0 || area[3] === 0))
		throw new RangeError("The area is empty");
	const { resizeWidth, resizeHeight } = options;
	if (resizeWidth === 0 || resizeHeight === 0)
		throw domError(11);
	let from;
	if (image instanceof ImageData) {
		if (image.data.length === 0)
			throw domError(11);
		const e = newCanvas(image.width, image.height);
		$.canvasPut(e, image.data, image.width, 0, 0, 0, 0, image.width,
			image.height);
		from = { e, w: image.width, h: image.height, tainted: false };
	} else
		from = drawable(image instanceof Blob ?
			await blobPicture(image) : image);
	if (from === null)
		throw domError(11);
	let [x, y, w, h] = area ?? [0, 0, from.w, from.h];
	if (w < 0) {
		x += w;
		w = -w;
	}
	if (h < 0) {
		y += h;
		h = -h;
	}
	const wide = resizeWidth ?? (resizeHeight === undefined ? w :
		Math.ceil(w * resizeHeight / h));
	const high = resizeHeight ?? (resizeWidth === undefined ? h :
		Math.ceil(h * resizeWidth / w));
	const e = newCanvas(wide, high), c = new CanvasPainter(e, {});
	c.s.smooth = options.resizeQuality !== "pixelated";
	if (options.imageOrientation === "flipY")
		c.m = [1, 0, 0, -1, 0, high];
	c.picture(from, x, y, w, h, 0, 0, wide, high);
	canvasState(e).tainted = from.tainted;
	return new ImageBitmap(CANVAS_MADE, e);
}

tag(HTMLCanvasElement, Path2D, CanvasGradient, CanvasPattern, TextMetrics,
	ImageData, CanvasRenderingContext2D, OffscreenCanvasRenderingContext2D,
	ImageBitmapRenderingContext, ImageBitmap, OffscreenCanvas);
expose({ HTMLCanvasElement, Path2D, CanvasGradient, CanvasPattern, TextMetrics,
	ImageData, CanvasRenderingContext2D, OffscreenCanvasRenderingContext2D,
	ImageBitmapRenderingContext, ImageBitmap, OffscreenCanvas,
	createImageBitmap });
