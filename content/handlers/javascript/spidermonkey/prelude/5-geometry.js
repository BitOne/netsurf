/* Points, matrices and shapes of the geometry interfaces */

/** Read a number of a dictionary. */
const dictNumber = (o, name, missing) => o === null || o === undefined ||
	o[name] === undefined ? missing : +o[name];

class DOMPointReadOnly {
	#v;
	constructor(x = 0, y = 0, z = 0, w = 1) {
		this.#v = [+x, +y, +z, +w];
	}
	static { this.values = p => p.#v; }
	get x() { return this.#v[0]; }
	get y() { return this.#v[1]; }
	get z() { return this.#v[2]; }
	get w() { return this.#v[3]; }
	matrixTransform(m) {
		const a = matrixValues(DOMMatrixReadOnly.fromMatrix(m));
		const v = this.#v, out = [0, 0, 0, 0];
		for (let i = 0; i < 4; i++)
			for (let j = 0; j < 4; j++)
				out[i] += a[j * 4 + i] * v[j];
		return new DOMPoint(...out);
	}
	toJSON() {
		const { x, y, z, w } = this;
		return { x, y, z, w };
	}
	static fromPoint(p = {}) {
		return new this(dictNumber(p, "x", 0), dictNumber(p, "y", 0),
			dictNumber(p, "z", 0), dictNumber(p, "w", 1));
	}
}
const pointValues = DOMPointReadOnly.values;
delete DOMPointReadOnly.values;
class DOMPoint extends DOMPointReadOnly {
	get x() { return super.x; }
	set x(v) { pointValues(this)[0] = +v; }
	get y() { return super.y; }
	set y(v) { pointValues(this)[1] = +v; }
	get z() { return super.z; }
	set z(v) { pointValues(this)[2] = +v; }
	get w() { return super.w; }
	set w(v) { pointValues(this)[3] = +v; }
}

const MATRIX_SAME = [1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1];

/** Multiply two matrices of 16 numbers, column by column. */
function matrixProduct(a, b) {
	const out = new Array(16);
	for (let i = 0; i < 4; i++)
		for (let j = 0; j < 4; j++)
			out[i * 4 + j] = a[j] * b[i * 4] + a[4 + j] *
				b[i * 4 + 1] + a[8 + j] * b[i * 4 + 2] +
				a[12 + j] * b[i * 4 + 3];
	return out;
}

/** Make a matrix of 16 numbers from six. */
const matrixFlat = (a, b, c, d, e, f) =>
	[a, b, 0, 0, c, d, 0, 0, 0, 0, 1, 0, e, f, 0, 1];

/** Make the matrix of a turn around an axis. */
function matrixTurn(x, y, z, degrees) {
	const l = Math.hypot(x, y, z);
	if (l === 0)
		return MATRIX_SAME;
	x /= l;
	y /= l;
	z /= l;
	const half = degrees * Math.PI / 360;
	const sc = Math.sin(half) * Math.cos(half), sq = Math.sin(half) ** 2;
	return [1 - 2 * (y * y + z * z) * sq, 2 * (x * y * sq + z * sc),
		2 * (x * z * sq - y * sc), 0,
		2 * (x * y * sq - z * sc), 1 - 2 * (x * x + z * z) * sq,
		2 * (y * z * sq + x * sc), 0,
		2 * (x * z * sq + y * sc), 2 * (y * z * sq - x * sc),
		1 - 2 * (x * x + y * y) * sq, 0, 0, 0, 0, 1];
}

const LENGTHS = { px: 1, in: 96, cm: 96 / 2.54, mm: 96 / 25.4, q: 96 / 101.6,
	pt: 4 / 3, pc: 16 };
const ANGLES = { deg: 1, rad: 180 / Math.PI, grad: 0.9, turn: 360 };

/** Read a list of transform functions. Returns the matrix and whether it is a
 * flat one, or null. */
function matrixParse(text) {
	let m = MATRIX_SAME, flat = true;
	text = text.trim().toLowerCase();
	if (text === "" || text === "none")
		return [m, true];
	const list = text.match(/[a-z0-9]+\([^()]*\)/g);
	if (list === null || text.replace(/[a-z0-9]+\([^()]*\)/g, "").trim() !==
			"")
		return null;
	for (const f of list) {
		const [, name, inside] = /^([a-z0-9]+)\(([^]*)\)$/.exec(f);
		const v = inside.split(",").map(s => {
			const part = /^\s*([-+]?(?:\d+\.?\d*|\.\d+)(?:e[-+]?\d+)?)([a-z%]*)\s*$/
				.exec(s);
			if (part === null)
				return null;
			return { n: +part[1], unit: part[2] };
		});
		if (v.includes(null))
			return null;
		const plain = i => v[i].unit === "" ? v[i].n : NaN;
		const length = i => v[i] === undefined ? 0 : v[i].unit === "" &&
			v[i].n === 0 ? 0 : v[i].n * (LENGTHS[v[i].unit] ?? NaN);
		const angle = i => v[i] === undefined ? 0 : v[i].unit === "" &&
			v[i].n === 0 ? 0 : v[i].n * (ANGLES[v[i].unit] ?? NaN);
		const count = (...n) => n.includes(v.length);
		let next = null;
		if (name === "matrix" && count(6))
			next = matrixFlat(...v.map((x, i) => plain(i)));
		else if (name === "matrix3d" && count(16))
			next = v.map((x, i) => plain(i));
		else if (name === "translate" && count(1, 2))
			next = matrixFlat(1, 0, 0, 1, length(0), length(1));
		else if (name === "translatex" && count(1))
			next = matrixFlat(1, 0, 0, 1, length(0), 0);
		else if (name === "translatey" && count(1))
			next = matrixFlat(1, 0, 0, 1, 0, length(0));
		else if ((name === "translatez" && count(1)) ||
				(name === "translate3d" && count(3))) {
			next = [...MATRIX_SAME];
			if (v.length === 3)
				next.splice(12, 2, length(0), length(1));
			next[14] = length(v.length - 1);
		} else if (name === "scale" && count(1, 2))
			next = matrixFlat(plain(0), 0, 0, plain(v.length - 1),
				0, 0);
		else if (name === "scalex" && count(1))
			next = matrixFlat(plain(0), 0, 0, 1, 0, 0);
		else if (name === "scaley" && count(1))
			next = matrixFlat(1, 0, 0, plain(0), 0, 0);
		else if ((name === "scalez" && count(1)) ||
				(name === "scale3d" && count(3))) {
			next = [...MATRIX_SAME];
			if (v.length === 3) {
				next[0] = plain(0);
				next[5] = plain(1);
			}
			next[10] = plain(v.length - 1);
		} else if ((name === "rotate" || name === "rotatez") && count(1))
			next = matrixTurn(0, 0, 1, angle(0));
		else if (name === "rotatex" && count(1))
			next = matrixTurn(1, 0, 0, angle(0));
		else if (name === "rotatey" && count(1))
			next = matrixTurn(0, 1, 0, angle(0));
		else if (name === "rotate3d" && count(4))
			next = matrixTurn(plain(0), plain(1), plain(2), angle(3));
		else if (/^skew[xy]?$/.test(name) && count(1, name === "skew" ?
				2 : 1)) {
			const x = name === "skewy" ? 0 : angle(0);
			const y = name === "skewy" ? angle(0) : angle(1);
			next = matrixFlat(1, Math.tan(y * Math.PI / 180),
				Math.tan(x * Math.PI / 180), 1, 0, 0);
		} else if (name === "perspective" && count(1)) {
			next = [...MATRIX_SAME];
			next[11] = -1 / Math.max(length(0), 1);
		}
		if (next === null || next.some(x => x !== x))
			return null;
		if (/3d$|[xy]$|z$|^persp/.test(name) &&
				!/^(translate|scale|skew)[xy]$/.test(name))
			flat = false;
		m = matrixProduct(m, next);
	}
	return [m, flat];
}

/** Places of the names of a matrix. */
const MATRIX_NAMES = { a: 0, b: 1, c: 4, d: 5, e: 12, f: 13 };

/** Read the members of a dictionary with a matrix. */
function matrixFromDict(o) {
	const m = [...MATRIX_SAME];
	let flat = o === null || o === undefined ? true : o.is2D;
	if (o === null || o === undefined)
		return [m, true];
	for (const name in MATRIX_NAMES) {
		const at = MATRIX_NAMES[name];
		const long = `m${(at >> 2) + 1}${at % 4 + 1}`;
		const short = o[name], other = o[long];
		if (short !== undefined && other !== undefined &&
				!Object.is(+short, +other) && +short !== +other)
			throw new TypeError(`${name} and ${long} differ`);
		m[at] = other !== undefined ? +other : short !== undefined ?
			+short : m[at];
	}
	let deep = false;
	for (let i = 0; i < 16; i++) {
		if (Object.values(MATRIX_NAMES).includes(i))
			continue;
		m[i] = dictNumber(o, `m${(i >> 2) + 1}${i % 4 + 1}`, m[i]);
		deep ||= m[i] !== MATRIX_SAME[i];
	}
	if (flat === true && deep)
		throw new TypeError("The matrix is not flat");
	return [m, flat === undefined ? !deep : !!flat];
}

class DOMMatrixReadOnly {
	#m;
	#flat;
	constructor(init) {
		if (init === undefined) {
			this.#m = [...MATRIX_SAME];
			this.#flat = true;
		} else if (typeof init === "object" && init !== null &&
				typeof init[Symbol.iterator] === "function") {
			const v = Array.from(init, x => +x);
			if (v.length !== 6 && v.length !== 16)
				throw new TypeError("Wrong number of values");
			this.#m = v.length === 6 ? matrixFlat(...v) : v;
			this.#flat = v.length === 6;
		} else {
			const found = matrixParse(String(init));
			if (found === null)
				throw new DOMException("Wrong transform",
					"SyntaxError");
			this.#m = [...found[0]];
			this.#flat = found[1];
		}
	}
	static {
		this.values = m => m.#m;
		this.update = (m, v, flat) => {
			m.#m = [...v];
			m.#flat = flat;
			return m;
		};
	}
	get is2D() { return this.#flat; }
	get isIdentity() {
		return this.#m.every((x, i) => x === MATRIX_SAME[i]);
	}
	translate(...v) {
		return DOMMatrix.fromMatrix(this).translateSelf(...v);
	}
	scale(...v) { return DOMMatrix.fromMatrix(this).scaleSelf(...v); }
	scale3d(...v) { return DOMMatrix.fromMatrix(this).scale3dSelf(...v); }
	scaleNonUniform(x = 1, y = 1) {
		return DOMMatrix.fromMatrix(this).scaleSelf(x, y);
	}
	rotate(...v) { return DOMMatrix.fromMatrix(this).rotateSelf(...v); }
	rotateFromVector(...v) {
		return DOMMatrix.fromMatrix(this).rotateFromVectorSelf(...v);
	}
	rotateAxisAngle(...v) {
		return DOMMatrix.fromMatrix(this).rotateAxisAngleSelf(...v);
	}
	skewX(v) { return DOMMatrix.fromMatrix(this).skewXSelf(v); }
	skewY(v) { return DOMMatrix.fromMatrix(this).skewYSelf(v); }
	multiply(m) { return DOMMatrix.fromMatrix(this).multiplySelf(m); }
	flipX() {
		return DOMMatrix.fromMatrix(this).multiplySelf(
			{ a: -1 });
	}
	flipY() {
		return DOMMatrix.fromMatrix(this).multiplySelf(
			{ d: -1 });
	}
	inverse() { return DOMMatrix.fromMatrix(this).invertSelf(); }
	transformPoint(p) {
		return DOMPointReadOnly.fromPoint(p).matrixTransform(this);
	}
	toFloat32Array() { return new Float32Array(this.#m); }
	toFloat64Array() { return new Float64Array(this.#m); }
	toString() {
		if (this.#m.some(x => !isFinite(x)))
			throw domError(11);
		return this.#flat ? `matrix(${Object.values(MATRIX_NAMES)
			.map(i => this.#m[i]).join(", ")})` :
			`matrix3d(${this.#m.join(", ")})`;
	}
	toJSON() {
		const out = {};
		for (const name in MATRIX_NAMES)
			out[name] = this[name];
		for (let i = 0; i < 16; i++)
			out[`m${(i >> 2) + 1}${i % 4 + 1}`] = this.#m[i];
		out.is2D = this.is2D;
		out.isIdentity = this.isIdentity;
		return out;
	}
	static fromMatrix(o) {
		if (o instanceof DOMMatrixReadOnly)
			return matrixUpdate(new this(), o.#m, o.#flat);
		return matrixUpdate(new this(), ...matrixFromDict(o));
	}
	static fromFloat32Array(v) { return new this(v); }
	static fromFloat64Array(v) { return new this(v); }
}
const matrixValues = DOMMatrixReadOnly.values;
const matrixUpdate = DOMMatrixReadOnly.update;
delete DOMMatrixReadOnly.values;
delete DOMMatrixReadOnly.update;

class DOMMatrix extends DOMMatrixReadOnly {
	multiplySelf(o) {
		const m = DOMMatrixReadOnly.fromMatrix(o);
		return matrixUpdate(this, matrixProduct(matrixValues(this),
			matrixValues(m)), this.is2D && m.is2D);
	}
	preMultiplySelf(o) {
		const m = DOMMatrixReadOnly.fromMatrix(o);
		return matrixUpdate(this, matrixProduct(matrixValues(m),
			matrixValues(this)), this.is2D && m.is2D);
	}
	translateSelf(x = 0, y = 0, z = 0) {
		return matrixUpdate(this, matrixProduct(matrixValues(this),
			[1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, +x, +y, +z, 1]),
			this.is2D && +z === 0);
	}
	scaleSelf(x = 1, y = x, z = 1, ox = 0, oy = 0, oz = 0) {
		const flat = this.is2D && +z === 1 && +oz === 0;
		this.translateSelf(ox, oy, oz);
		matrixUpdate(this, matrixProduct(matrixValues(this),
			[+x, 0, 0, 0, 0, +y, 0, 0, 0, 0, +z, 0, 0, 0, 0, 1]),
			flat);
		this.translateSelf(-ox, -oy, -oz);
		return matrixUpdate(this, matrixValues(this), flat);
	}
	scale3dSelf(scale = 1, x = 0, y = 0, z = 0) {
		return this.scaleSelf(scale, scale, scale, x, y, z);
	}
	rotateSelf(x = 0, y, z) {
		if (y === undefined && z === undefined) {
			z = x;
			x = y = 0;
		}
		y = +(y ?? 0);
		z = +(z ?? 0);
		const flat = this.is2D && +x === 0 && y === 0;
		let m = matrixProduct(matrixValues(this), matrixTurn(0, 0, 1,
			z));
		m = matrixProduct(m, matrixTurn(0, 1, 0, y));
		return matrixUpdate(this, matrixProduct(m, matrixTurn(1, 0, 0,
			+x)), flat);
	}
	rotateFromVectorSelf(x = 0, y = 0) {
		return this.rotateSelf(Math.atan2(+y, +x) * 180 / Math.PI);
	}
	rotateAxisAngleSelf(x = 0, y = 0, z = 0, angle = 0) {
		return matrixUpdate(this, matrixProduct(matrixValues(this),
			matrixTurn(+x, +y, +z, +angle)), this.is2D &&
			+x === 0 && +y === 0);
	}
	skewXSelf(v = 0) {
		return matrixUpdate(this, matrixProduct(matrixValues(this),
			matrixFlat(1, 0, Math.tan(v * Math.PI / 180), 1, 0,
			0)), this.is2D);
	}
	skewYSelf(v = 0) {
		return matrixUpdate(this, matrixProduct(matrixValues(this),
			matrixFlat(1, Math.tan(v * Math.PI / 180), 0, 1, 0,
			0)), this.is2D);
	}
	invertSelf() {
		const m = matrixValues(this), a = [];
		for (let i = 0; i < 4; i++)
			a.push([m[i], m[4 + i], m[8 + i], m[12 + i],
				...[0, 1, 2, 3].map(j => +(i === j))]);
		for (let i = 0; i < 4; i++) {
			let best = i;
			for (let j = i + 1; j < 4; j++)
				if (Math.abs(a[j][i]) > Math.abs(a[best][i]))
					best = j;
			if (!(Math.abs(a[best][i]) > 0))
				return matrixUpdate(this, new Array(16)
					.fill(NaN), false);
			[a[i], a[best]] = [a[best], a[i]];
			const k = a[i][i];
			a[i] = a[i].map(x => x / k);
			for (let j = 0; j < 4; j++)
				if (j !== i && a[j][i] !== 0) {
					const f = a[j][i];
					a[j] = a[j].map((x, n) => x - f *
						a[i][n]);
				}
		}
		const out = new Array(16);
		for (let i = 0; i < 4; i++)
			for (let j = 0; j < 4; j++)
				out[j * 4 + i] = a[i][4 + j] + 0;
		return matrixUpdate(this, out, this.is2D);
	}
	setMatrixValue(text) {
		const m = new DOMMatrix(String(text));
		return matrixUpdate(this, matrixValues(m), m.is2D);
	}
}
for (let i = 0; i < 16; i++) {
	const long = `m${(i >> 2) + 1}${i % 4 + 1}`;
	const flat = Object.values(MATRIX_NAMES).includes(i);
	const short = Object.keys(MATRIX_NAMES).find(k => MATRIX_NAMES[k] ===
		i);
	for (const name of short === undefined ? [long] : [long, short]) {
		const get = { get() { return matrixValues(this)[i]; } }.get;
		const read = { get, enumerable: true, configurable: true };
		Object.defineProperty(DOMMatrixReadOnly.prototype, name, read);
		Object.defineProperty(DOMMatrix.prototype, name, { ...read,
			set(v) {
				const m = [...matrixValues(this)];
				m[i] = +v;
				matrixUpdate(this, m, this.is2D && (flat ||
					+v === MATRIX_SAME[i]));
			} });
	}
}

class DOMQuad {
	#p;
	constructor(a, b, c, d) {
		this.#p = [a, b, c, d].map(p => DOMPoint.fromPoint(p));
	}
	get p1() { return this.#p[0]; }
	get p2() { return this.#p[1]; }
	get p3() { return this.#p[2]; }
	get p4() { return this.#p[3]; }
	getBounds() {
		const x = this.#p.map(p => p.x), y = this.#p.map(p => p.y);
		const left = Math.min(...x), top = Math.min(...y);
		return new DOMRect(left, top, Math.max(...x) - left,
			Math.max(...y) - top);
	}
	toJSON() {
		const { p1, p2, p3, p4 } = this;
		return { p1, p2, p3, p4 };
	}
	static fromRect(r = {}) {
		const x = dictNumber(r, "x", 0), y = dictNumber(r, "y", 0);
		const w = dictNumber(r, "width", 0);
		const h = dictNumber(r, "height", 0);
		return new DOMQuad({ x, y }, { x: x + w, y }, { x: x + w,
			y: y + h }, { x, y: y + h });
	}
	static fromQuad(q = {}) { return new DOMQuad(q.p1, q.p2, q.p3, q.p4); }
}
expose({ DOMPointReadOnly, DOMPoint, DOMMatrixReadOnly, DOMMatrix, DOMQuad,
	WebKitCSSMatrix: DOMMatrix });
