const NodeFilter = { FILTER_ACCEPT: 1, FILTER_REJECT: 2, FILTER_SKIP: 3,
	SHOW_ALL: 0xffffffff, SHOW_ELEMENT: 1, SHOW_ATTRIBUTE: 2, SHOW_TEXT: 4,
	SHOW_CDATA_SECTION: 8, SHOW_ENTITY_REFERENCE: 16, SHOW_ENTITY: 32,
	SHOW_PROCESSING_INSTRUCTION: 64, SHOW_COMMENT: 128, SHOW_DOCUMENT: 256,
	SHOW_DOCUMENT_TYPE: 512, SHOW_DOCUMENT_FRAGMENT: 1024,
	SHOW_NOTATION: 2048 };

/** Common part of the two objects that walk a tree. */
class Walker {
	#active = false;
	constructor(key, root, show = 0xffffffff, filter = null) {
		if (key !== STATE)
			illegal();
		if (!$.isNode(root))
			throw new TypeError("Argument is not a Node");
		for (const [name, value] of Object.entries({ root,
				whatToShow: show === null ? 0 : show >>> 0,
				filter }))
			Object.defineProperty(this, name, { value,
				enumerable: true });
	}
	test(n) {
		if (this.#active)
			throw domError(11);
		if (!(this.whatToShow >>> n.nodeType - 1 & 1))
			return 3;
		if (this.filter === null || this.filter === undefined)
			return 1;
		this.#active = true;
		try {
			return Number(typeof this.filter === "function" ?
				this.filter(n) : this.filter.acceptNode(n));
		} finally {
			this.#active = false;
		}
	}
}

class TreeWalker extends Walker {
	#current;
	constructor(key, root, show, filter) {
		super(key, root, show, filter);
		this.#current = root;
	}
	get currentNode() { return this.#current; }
	set currentNode(n) {
		if (!$.isNode(n))
			throw new TypeError("Argument is not a Node");
		this.#current = n;
	}
	parentNode() {
		let n = this.#current;
		while (n !== null && n !== this.root) {
			n = n.parentNode;
			if (n !== null && this.test(n) === 1)
				return this.#current = n;
		}
		return null;
	}
	#child(first) {
		let n = first ? this.#current.firstChild :
			this.#current.lastChild;
		while (n !== null) {
			const r = this.test(n);
			if (r === 1)
				return this.#current = n;
			const down = first ? n.firstChild : n.lastChild;
			if (r === 3 && down !== null) {
				n = down;
				continue;
			}
			while (n !== null) {
				const s = first ? n.nextSibling :
					n.previousSibling;
				if (s !== null) {
					n = s;
					break;
				}
				const p = n.parentNode;
				if (p === null || p === this.root ||
						p === this.#current)
					return null;
				n = p;
			}
		}
		return null;
	}
	#sibling(next) {
		let n = this.#current;
		if (n === this.root)
			return null;
		for (;;) {
			let s = next ? n.nextSibling : n.previousSibling;
			while (s !== null) {
				n = s;
				const r = this.test(n);
				if (r === 1)
					return this.#current = n;
				s = next ? n.firstChild : n.lastChild;
				if (r === 2 || s === null)
					s = next ? n.nextSibling :
						n.previousSibling;
			}
			n = n.parentNode;
			if (n === null || n === this.root ||
					this.test(n) === 1)
				return null;
		}
	}
	firstChild() { return this.#child(true); }
	lastChild() { return this.#child(false); }
	nextSibling() { return this.#sibling(true); }
	previousSibling() { return this.#sibling(false); }
	previousNode() {
		let n = this.#current;
		while (n !== this.root) {
			let s = n.previousSibling;
			while (s !== null) {
				n = s;
				let r = this.test(n);
				while (r !== 2 && n.lastChild !== null) {
					n = n.lastChild;
					r = this.test(n);
				}
				if (r === 1)
					return this.#current = n;
				s = n.previousSibling;
			}
			if (n === this.root || n.parentNode === null)
				return null;
			n = n.parentNode;
			if (this.test(n) === 1)
				return this.#current = n;
		}
		return null;
	}
	nextNode() {
		let n = this.#current;
		let r = 1;
		for (;;) {
			while (r !== 2 && n.firstChild !== null) {
				n = n.firstChild;
				r = this.test(n);
				if (r === 1)
					return this.#current = n;
			}
			let s = null;
			for (let t = n; t !== null && t !== this.root;
					t = t.parentNode) {
				s = t.nextSibling;
				if (s !== null)
					break;
			}
			if (s === null)
				return null;
			n = s;
			r = this.test(n);
			if (r === 1)
				return this.#current = n;
		}
	}
}

/** Get the next node in document order inside a root. */
function following(n, root) {
	if (n.firstChild !== null)
		return n.firstChild;
	for (; n !== null && n !== root; n = n.parentNode)
		if (n.nextSibling !== null)
			return n.nextSibling;
	return null;
}

/** Get the node before another one inside a root. */
function preceding(n, root) {
	if (n === root)
		return null;
	if (n.previousSibling === null)
		return n.parentNode;
	n = n.previousSibling;
	while (n.lastChild !== null)
		n = n.lastChild;
	return n;
}

const iterators = [];
const ranges = [];
const observers = new Set();

/** Remember an object without keeping it alive. */
function remember(list, object) {
	list.push(new WeakRef(object));
	if (list.length % 64 === 0)
		list.splice(0, list.length, ...list.filter(r =>
			r.deref() !== undefined));
	updateWatch();
}

/** Tell the engine which changes must be reported. */
function updateWatch() {
	const tree = customWatch || iterators.length || ranges.length ||
		observers.size || shadowUsed;
	$.watch((tree ? 1 : 0) | (customWatch || observers.size ||
		shadowUsed ? 2 : 0) |
		(ranges.length || observers.size ? 4 : 0) |
		(customWatch ? 8 : 0));
}

/** Move a place of an iterator away from a node that will be removed. */
function movePlace(place, node, root) {
	if (place[0] === null || !node.contains(place[0]))
		return;
	if (place[1]) {
		let n = node;
		while (n !== root && n.nextSibling === null)
			n = n.parentNode;
		if (n !== root && n !== null) {
			place[0] = n.nextSibling;
			return;
		}
		place[1] = false;
	}
	place[0] = preceding(node, root);
}

class NodeIterator extends Walker {
	#node;
	#before = true;
	#moving = null;
	constructor(key, root, show, filter) {
		super(key, root, show, filter);
		this.#node = root;
		remember(iterators, this);
	}
	get referenceNode() { return this.#node; }
	get pointerBeforeReferenceNode() { return this.#before; }
	#step(next) {
		const place = [this.#node, this.#before];
		this.#moving = place;
		try {
			for (;;) {
				if (place[1] === next)
					place[1] = !next;
				else
					place[0] = next ?
						following(place[0], this.root) :
						preceding(place[0], this.root);
				const n = place[0];
				if (n === null)
					return null;
				if (this.test(n) === 1) {
					[this.#node, this.#before] = place;
					return n;
				}
			}
		} finally {
			this.#moving = null;
		}
	}
	nextNode() { return this.#step(true); }
	previousNode() { return this.#step(false); }
	detach() {}

	/** Move away from a node that will be removed. */
	static removing(it, node) {
		if (node.contains(it.root))
			return;
		const place = [it.#node, it.#before];
		movePlace(place, node, it.root);
		[it.#node, it.#before] = place;
		if (it.#moving !== null)
			movePlace(it.#moving, node, it.root);
	}
}
const iteratorRemoving = NodeIterator.removing;
delete NodeIterator.removing;

/** Get the place of a node among its siblings. */
function indexOf(n) {
	let i = 0;
	while ((n = n.previousSibling) !== null)
		i++;
	return i;
}

/** Get how many places a node has. */
function lengthOf(n) {
	return n.nodeType === 10 ? 0 : n.nodeValue !== null &&
		n.nodeType !== 2 ? n.nodeValue.length :
		$.children(n, false).length;
}

/** Compare two places of a tree: -1, 0 or 1. */
function comparePlaces(a, i, b, j) {
	if (a === b)
		return i < j ? -1 : i > j ? 1 : 0;
	const p = a.compareDocumentPosition(b);
	if (p & 2)
		return -comparePlaces(b, j, a, i);
	if (p & 16) {
		let child = b;
		while (child.parentNode !== a)
			child = child.parentNode;
		if (indexOf(child) < i)
			return 1;
	}
	return -1;
}

class AbstractRange {}
class Range extends AbstractRange {
	#start;
	#startAt = 0;
	#end;
	#endAt = 0;
	constructor() {
		super();
		this.#start = this.#end = document;
		remember(ranges, this);
	}
	get startContainer() { return this.#start; }
	get startOffset() { return this.#startAt; }
	get endContainer() { return this.#end; }
	get endOffset() { return this.#endAt; }
	get collapsed() {
		return this.#start === this.#end &&
			this.#startAt === this.#endAt;
	}
	get commonAncestorContainer() {
		let n = this.#start;
		while (!n.contains(this.#end))
			n = n.parentNode;
		return n;
	}
	static #check(n, at) {
		if (!$.isNode(n))
			throw new TypeError("Argument is not a Node");
		if (n.nodeType === 10)
			throw domError(24);
		if (at >>> 0 > lengthOf(n))
			throw domError(1);
		return at >>> 0;
	}
	static #parent(n) {
		if (n.parentNode === null)
			throw domError(24);
		return n.parentNode;
	}
	setStart(n, at) {
		at = Range.#check(n, at);
		if (n.getRootNode() !== this.#end.getRootNode() ||
				comparePlaces(n, at, this.#end, this.#endAt) >
				0) {
			this.#end = n;
			this.#endAt = at;
		}
		this.#start = n;
		this.#startAt = at;
	}
	setEnd(n, at) {
		at = Range.#check(n, at);
		if (n.getRootNode() !== this.#start.getRootNode() ||
				comparePlaces(n, at, this.#start,
				this.#startAt) < 0) {
			this.#start = n;
			this.#startAt = at;
		}
		this.#end = n;
		this.#endAt = at;
	}
	setStartBefore(n) { this.setStart(Range.#parent(n), indexOf(n)); }
	setStartAfter(n) { this.setStart(Range.#parent(n), indexOf(n) + 1); }
	setEndBefore(n) { this.setEnd(Range.#parent(n), indexOf(n)); }
	setEndAfter(n) { this.setEnd(Range.#parent(n), indexOf(n) + 1); }
	collapse(start = false) {
		if (start) {
			this.#end = this.#start;
			this.#endAt = this.#startAt;
		} else {
			this.#start = this.#end;
			this.#startAt = this.#endAt;
		}
	}
	selectNode(n) {
		const parent = Range.#parent(n);
		this.setStart(parent, indexOf(n));
		this.setEnd(parent, indexOf(n) + 1);
	}
	selectNodeContents(n) {
		this.setStart(n, 0);
		this.setEnd(n, lengthOf(n));
	}
	compareBoundaryPoints(how, other) {
		if (how < 0 || how > 3)
			throw domError(9);
		if (this.#start.getRootNode() !== other.#start.getRootNode())
			throw domError(4);
		const a = how === 0 || how === 3 ? [this.#start,
			this.#startAt] : [this.#end, this.#endAt];
		const b = how === 0 || how === 1 ? [other.#start,
			other.#startAt] : [other.#end, other.#endAt];
		return comparePlaces(...a, ...b);
	}
	comparePoint(n, at) {
		if (n.getRootNode() !== this.#start.getRootNode())
			throw domError(4);
		at = Range.#check(n, at);
		return comparePlaces(n, at, this.#start, this.#startAt) < 0 ?
			-1 : comparePlaces(n, at, this.#end, this.#endAt) > 0 ?
			1 : 0;
	}
	isPointInRange(n, at) {
		return n.getRootNode() === this.#start.getRootNode() &&
			this.comparePoint(n, at) === 0;
	}
	intersectsNode(n) {
		if (n.getRootNode() !== this.#start.getRootNode())
			return false;
		const p = n.parentNode;
		if (p === null)
			return true;
		const i = indexOf(n);
		return comparePlaces(p, i, this.#end, this.#endAt) < 0 &&
			comparePlaces(p, i + 1, this.#start, this.#startAt) >
			0;
	}

	/** Copy, move or remove what is inside. */
	#take(copy, remove) {
		const doc = documentOf(this.#start);
		const out = copy ? create(doc, "f") : null;
		if (this.collapsed)
			return out;
		const s = this.#start, i = this.#startAt;
		const e = this.#end, j = this.#endAt;
		const part = (n, from, to) => {
			if (copy) {
				const c = n.cloneNode(false);
				c.data = n.data.slice(from, to);
				out.appendChild(c);
			}
			if (remove)
				n.replaceData(from, to - from, "");
		};
		if (s === e && s.nodeValue !== null) {
			part(s, i, j);
			return out;
		}
		const common = this.commonAncestorContainer;
		let first = null, last = null;
		if (!s.contains(e)) {
			first = s;
			while (first.parentNode !== common)
				first = first.parentNode;
		}
		if (!e.contains(s)) {
			last = e;
			while (last.parentNode !== common)
				last = last.parentNode;
		}
		const list = [];
		const from = first !== null ? first.nextSibling :
			$.children(common, false)[i] || null;
		const to = last !== null ? last :
			$.children(common, false)[j] || null;
		for (let n = from; n !== null && n !== to; n = n.nextSibling)
			list.push(n);
		if (copy && list.some(n => n.nodeType === 10))
			throw domError(3);
		let place = null;
		if (remove && first !== null)
			place = [common, indexOf(first) + 1];
		else if (remove)
			place = [s, i];
		const edge = (n, a, x, b, y) => {
			if (n.nodeValue !== null) {
				part(n, x, y === null ? n.length : y);
				return;
			}
			const r = new Range();
			r.#start = a;
			r.#startAt = x;
			r.#end = b;
			r.#endAt = y === null ? lengthOf(b) : y;
			const inside = r.#take(copy, remove);
			if (copy) {
				const c = n.cloneNode(false);
				c.appendChild(inside);
				out.appendChild(c);
			}
		};
		if (first !== null)
			edge(first, s, i, first, null);
		for (const n of list) {
			if (copy)
				out.appendChild(remove ? n : n.cloneNode(true));
			else
				n.parentNode.removeChild(n);
		}
		if (last !== null)
			edge(last, last, 0, e, j);
		if (place !== null) {
			this.#start = this.#end = place[0];
			this.#startAt = this.#endAt = place[1];
		}
		return out;
	}
	deleteContents() { this.#take(false, true); }
	extractContents() { return this.#take(true, true); }
	cloneContents() { return this.#take(true, false); }
	insertNode(n) {
		const s = this.#start;
		if (s.nodeType === 8 || s.nodeType === 7 || n === s ||
				(s.nodeType === 3 && s.parentNode === null))
			throw domError(3);
		let before = s.nodeType === 3 ? s : $.children(s, false)[
			this.#startAt] || null;
		const parent = s.nodeType === 3 ? s.parentNode : s;
		if (n.contains(parent))
			throw domError(3);
		if (s.nodeType === 3)
			before = s.splitText(this.#startAt);
		if (n === before)
			before = before.nextSibling;
		if (n.parentNode !== null)
			n.parentNode.removeChild(n);
		const count = n.nodeType === 11 ? lengthOf(n) : 1;
		const at = (before === null ? lengthOf(parent) :
			indexOf(before)) + count;
		const empty = this.collapsed;
		parent.insertBefore(n, before);
		if (empty) {
			this.#end = parent;
			this.#endAt = at;
		}
	}
	surroundContents(n) {
		const partial = (a, b) => {
			for (let p = a; p !== null; p = p.parentNode)
				if (p.nodeType !== 3 && !p.contains(b))
					return true;
			return false;
		};
		if (partial(this.#start, this.#end) ||
				partial(this.#end, this.#start))
			throw domError(11);
		if (/^(9|10|11)$/.test(n.nodeType))
			throw domError(24);
		const inside = this.extractContents();
		while (n.firstChild !== null)
			n.removeChild(n.firstChild);
		this.insertNode(n);
		n.appendChild(inside);
		this.selectNode(n);
	}
	cloneRange() {
		const r = new Range();
		r.#start = this.#start;
		r.#startAt = this.#startAt;
		r.#end = this.#end;
		r.#endAt = this.#endAt;
		return r;
	}
	detach() {}
	toString() {
		const s = this.#start, e = this.#end;
		if (s === e && s.nodeType === 3)
			return s.data.slice(this.#startAt, this.#endAt);
		let out = s.nodeType === 3 ? s.data.slice(this.#startAt) : "";
		const root = this.commonAncestorContainer;
		for (let n = following(root, root); n !== null;
				n = following(n, root))
			if ((n.nodeType === 3 || n.nodeType === 4) &&
					n !== s && n !== e && comparePlaces(n,
					0, s, this.#startAt) > 0 &&
					comparePlaces(n, n.length, e,
					this.#endAt) < 0)
				out += n.data;
		return out + (e.nodeType === 3 ? e.data.slice(0,
			this.#endAt) : "");
	}
	createContextualFragment(markup) {
		const n = this.#start;
		const d = n.nodeType === 9 ? n : n.ownerDocument;
		let context = n.nodeType === 1 ? n : n.parentElement;
		if (context === null || (context.localName === "html" &&
				context instanceof HTMLHtmlElement))
			context = d.createElement("body");
		return parseFragment(context, markup);
	}
	getBoundingClientRect() {
		const list = rangeRects(this).filter((r, i, all) =>
			all.length === 1 || r.width > 0 || r.height > 0);
		if (list.length === 0)
			return new DOMRect();
		const x = Math.min(...list.map(r => r.left));
		const y = Math.min(...list.map(r => r.top));
		return new DOMRect(x, y,
			Math.max(...list.map(r => r.right)) - x,
			Math.max(...list.map(r => r.bottom)) - y);
	}
	getClientRects() {
		return fixedList(DOMRectList, rangeRects(this));
	}

	/** Change the places in a node with a function. */
	static move(r, f) {
		[r.#start, r.#startAt] = f(r.#start, r.#startAt, true);
		[r.#end, r.#endAt] = f(r.#end, r.#endAt, false);
	}
}
constants(Range, { START_TO_START: 0, START_TO_END: 1, END_TO_END: 2,
	END_TO_START: 3 });
const moveRange = Range.move;
delete Range.move;

/** Make a range at the start of a document. */
function makeRange(doc) {
	const r = new Range();
	r.setStart(doc, 0);
	r.collapse(true);
	return r;
}

/** Get the rectangles of the texts and elements in a range. */
function rangeRects(range) {
	const s = range.startContainer, e = range.endContainer;
	const from = range.startOffset, to = range.endOffset;
	const out = [];
	const text = (n, i, j) => {
		const r = $.textRects(n, i, j);
		const p = n.parentNode;
		if (r.length === 0 && i === 0 && j === n.length && j > 0 &&
				p?.localName === "text" && p.namespaceURI === SVG_NS)
			out.push(p.getBoundingClientRect());
		for (let k = 0; k < r.length; k += 4)
			out.push(new DOMRect(r[k], r[k + 1], r[k + 2],
				r[k + 3]));
	};
	if (s === e && s.nodeType === 3) {
		text(s, from, to);
		return out;
	}
	if (range.collapsed)
		return out;
	if (s.nodeType === 3)
		text(s, from, s.length);
	const root = range.commonAncestorContainer;
	const selected = n => n.nodeType === 1 && n !== root &&
		!n.contains(e) && comparePlaces(n, 0, s, from) > 0;
	for (let n = following(root, root); n !== null;
			n = following(n, root)) {
		if (n === s || n === e || comparePlaces(n, 0, s, from) <= 0)
			continue;
		if (comparePlaces(n, 0, e, to) >= 0)
			break;
		if (n.nodeType === 3)
			text(n, 0, n.length);
		else if (selected(n) && !selected(n.parentNode))
			out.push(...n.getClientRects());
	}
	if (e.nodeType === 3 && s !== e)
		text(e, 0, to);
	return out;
}

let rangesQuiet = false;

/** Change the places of all ranges. */
function moveRanges(f) {
	for (const ref of ranges) {
		const r = ref.deref();
		if (r !== undefined)
			moveRange(r, f);
	}
}

/** Do something that must not move the ranges. */
function rangesKeep(f) {
	const before = rangesQuiet;
	rangesQuiet = true;
	try {
		f();
	} finally {
		rangesQuiet = before;
	}
}

/** Move the ranges after a change of text. */
function rangesText(n, start, count, added) {
	if (ranges.length > 0)
		moveRanges((c, at) => [c, c !== n || at <= start ? at :
			at <= start + count ? start : at + added - count]);
}

/** Move the ranges after a text was cut in two. */
function rangesSplit(n, at, other) {
	if (ranges.length === 0)
		return;
	const parent = n.parentNode;
	const i = indexOf(n);
	moveRanges((c, x) => c === n && x > at ? [other, x - at] :
		c === parent && x === i + 1 ? [c, x + 1] : [c, x]);
}

/** Move the ranges before a text is joined to the one before it. */
function rangesMerge(from, to, length) {
	if (ranges.length > 0) {
		const parent = from.parentNode;
		const i = indexOf(from);
		moveRanges((c, x) => c === from ? [to, x + length] :
			c === parent && x === i ? [to, length] : [c, x]);
	}
}

/* Observers */

class MutationRecord {}
class MutationObserver {
	#callback;
	#targets = new Map();
	#records = [];
	#planned = false;
	#observers = observers;
	#update = updateWatch;
	constructor(callback) {
		if (typeof callback !== "function")
			throw new TypeError("Argument is not a function");
		this.#callback = callback;
	}
	observe(target, o = {}) {
		o = { ...o };
		if (o.attributes === undefined && (o.attributeOldValue ||
				o.attributeFilter))
			o.attributes = true;
		if (o.characterData === undefined && o.characterDataOldValue)
			o.characterData = true;
		if (!o.childList && !o.attributes && !o.characterData)
			throw new TypeError("Nothing to observe");
		this.#targets.set(target, o);
		this.#observers.add(this);
		this.#update();
	}
	disconnect() {
		this.#targets.clear();
		this.#records = [];
		this.#observers.delete(this);
		this.#update();
	}
	takeRecords() {
		const list = this.#records;
		this.#records = [];
		return list;
	}

	/** Add a record if this observer wants it. */
	static note(self, type, target, make) {
		let wanted = null, old = false;
		for (let n = target; n !== null; n = n.parentNode) {
			const o = self.#targets.get(n);
			if (o === undefined || !o[type] || (n !== target &&
					!o.subtree))
				continue;
			const record = make();
			if (type === "attributes" && o.attributeFilter &&
					!o.attributeFilter.includes(
					record.attributeName))
				continue;
			wanted = record;
			old = old || (type === "attributes" ?
				o.attributeOldValue : o.characterDataOldValue);
		}
		if (wanted === null)
			return;
		if (!old)
			wanted.oldValue = null;
		self.#records.push(wanted);
		if (self.#planned)
			return;
		self.#planned = true;
		window.queueMicrotask(() => {
			self.#planned = false;
			const list = self.takeRecords();
			if (list.length > 0)
				self.#callback.call(self, list, self);
		});
	}
}
const noteMutation = MutationObserver.note;
delete MutationObserver.note;

/** Make a record of a change. */
function mutation(type, target, more) {
	return Object.assign(new MutationRecord(), { type, target,
		addedNodes: fixedList(NodeList, []),
		removedNodes: fixedList(NodeList, []), previousSibling: null,
		nextSibling: null, attributeName: null,
		attributeNamespace: null, oldValue: null }, more);
}

/** Tell all observers about a change. */
function observe(type, target, more) {
	for (const o of observers)
		noteMutation(o, type, target, () =>
			mutation(type, target, more()));
}

let reactions = [];

/** Run what custom elements do about a change, one element after another. */
handlers.settle = () => {
	if (reactions.length === 0)
		return;
	const all = new Map();
	for (const [e, ...call] of reactions) {
		const list = all.get(e);
		if (list === undefined)
			all.set(e, [call]);
		else
			list.push(call);
	}
	reactions = [];
	for (const [e, calls] of all)
		for (const [name, key, old] of calls)
			if (name === null)
				upgrade(e);
			else if (key === undefined)
				customCall(e, name);
			else
				customCall(e, name, key, old,
					e.getAttribute(key), null);
};

/**
 * Handle a change of the tree: 1 inserted, 2 will be removed, 3 attribute
 * will change, 4 text will change.
 */
handlers.changed = (kind, target, node, old) => {
	if (shadowUsed && kind < 4)
		slotsChanged(kind, target, node, old);
	if (kind === 1) {
		if (ranges.length > 0) {
			const i = indexOf(node);
			moveRanges((c, at) => [c, c === target && at > i ?
				at + 1 : at]);
		}
		if (observers.size > 0) {
			const previousSibling = node.previousSibling;
			const nextSibling = node.nextSibling;
			observe("childList", target, () => ({
				addedNodes: fixedList(NodeList, [node]),
				previousSibling, nextSibling }));
		}
		if (customWatch && node.nodeType === 1 && node.isConnected) {
			for (const e of $.customs(node)) {
				const d = $.data(e, true);
				if (d && d.custom)
					reactions.push([e, "connectedCallback"]);
				else if (customFor(e))
					reactions.push([e, null]);
			}
		}
	} else if (kind === 2) {
		for (const ref of iterators) {
			const it = ref.deref();
			if (it !== undefined)
				iteratorRemoving(it, node);
		}
		if (ranges.length > 0) {
			const i = indexOf(node);
			moveRanges((c, at) => node.contains(c) ? [target, i] :
				[c, c === target && at > i ? at - 1 : at]);
		}
		if (observers.size > 0) {
			const previousSibling = node.previousSibling;
			const nextSibling = node.nextSibling;
			observe("childList", target, () => ({
				removedNodes: fixedList(NodeList, [node]),
				previousSibling, nextSibling }));
		}
		if (customWatch && node.nodeType === 1 && node.isConnected) {
			for (const e of $.customs(node)) {
				const d = $.data(e, true);
				if (d && d.custom)
					reactions.push([e,
						"disconnectedCallback"]);
			}
		}
	} else if (kind === 3) {
		observe("attributes", target, () => ({ attributeName: node,
			oldValue: old }));
		const d = $.data(target, true);
		if (d && d.custom && d.custom.observed.includes(node))
			reactions.push([target, "attributeChangedCallback",
				node, old]);
	} else {
		if (!rangesQuiet)
			moveRanges((c, at) => [c, c === target ? 0 : at]);
		observe("characterData", target, () => ({ oldValue: old }));
	}
};

/** Observer of sizes or of visibility. It looks after each layout. */
class BoxObserver {
	#callback;
	#last = new Map();
	#make;
	#moves = -1;
	constructor(callback, make) {
		this.#callback = callback;
		this.#make = make;
	}
	observe(target) {
		if (!this.#last.has(target))
			this.#last.set(target, null);
		this.#moves = -1;
		boxObservers.add(this);
		planFrame();
	}
	unobserve(target) { this.#last.delete(target); }
	disconnect() {
		this.#last.clear();
		boxObservers.delete(this);
	}
	takeRecords() { return []; }
	/**
	 * Look at the targets, unless nothing moved since the last time. They
	 * are seen as the last layout has them. Those that it does not have
	 * yet wait for the next one.
	 */
	static check(self, moves) {
		if (self.#moves === moves)
			return;
		const old = $.observeBoxes(true);
		self.#moves = old ? -1 : moves;
		const list = [];
		try {
			for (const [target, before] of self.#last) {
				if (old && before === null && !$.rect(target))
					continue;
				const [key, entry] = self.#make(target);
				if (key === before)
					continue;
				self.#last.set(target, key);
				list.push(entry());
			}
		} finally {
			$.observeBoxes(false);
		}
		if (list.length > 0)
			self.#callback.call(self, list, self);
	}
}
const boxObservers = new Set();
const checkBoxes = BoxObserver.check;
delete BoxObserver.check;

class ResizeObserver extends BoxObserver {
	constructor(callback) {
		super(callback, target => {
			const r = $.rect(target) || new Array(16).fill(0);
			const width = Math.max(0, r[2] - r[5] - r[7] - r[9] -
				r[11]);
			const height = Math.max(0, r[3] - r[4] - r[6] - r[8] -
				r[10]);
			const content = [{ inlineSize: width,
				blockSize: height }];
			return [width + "x" + height, () => ({ target, contentRect:
				new DOMRectReadOnly(r[11], r[8], width, height),
				contentBoxSize: content, borderBoxSize: [{
				inlineSize: r[2], blockSize: r[3] }],
				devicePixelContentBoxSize: content })];
		});
	}
}

/** Read a margin of an observer: up to four lengths or percentages. */
function observerMargin(text, name) {
	const list = String(text).trim().split(/\s+/).filter(p => p !== "");
	const parts = list.map(p => /^([+-]?(?:\d+\.?\d*|\.\d+))(px|%)$/i
		.exec(p) || (/^[+-]?0+(?:\.0+)?$/.test(p) ? [p, 0, "px"] :
		null));
	if (parts.length > 4 || parts.includes(null))
		throw new DOMException(name + " must be in pixels or percent",
			"SyntaxError");
	const [top = [0, 0, "px"], right = top, bottom = top, left = right] =
		parts;
	return [top, right, bottom, left].map(p => ({ n: Number(p[1]),
		unit: p[2].toLowerCase() }));
}

/** Get the text of a margin of an observer. */
function marginText(margin) {
	return margin.map(m => m.n + m.unit).join(" ");
}

class IntersectionObserverEntry {
	#v;
	constructor(init) { this.#v = init; }
	get time() { return this.#v.time; }
	get rootBounds() { return this.#v.rootBounds; }
	get boundingClientRect() { return this.#v.boundingClientRect; }
	get intersectionRect() { return this.#v.intersectionRect; }
	get isIntersecting() { return this.#v.isIntersecting; }
	get isVisible() { return false; }
	get intersectionRatio() { return this.#v.intersectionRatio; }
	get target() { return this.#v.target; }
}

/** Get the svg element with a box that an element is drawn in. */
function outerDrawing(e) {
	while ($.rect(e) === null)
		e = e.parentElement;
	return e;
}

/** Make a rectangle from its sides. */
function sidesRect(s) {
	return new DOMRectReadOnly(s[0], s[1], s[2] - s[0], s[3] - s[1]);
}

class IntersectionObserver extends BoxObserver {
	#root;
	#margin;
	#scrollMargin;
	#thresholds;
	constructor(callback, options) {
		if (typeof callback !== "function")
			throw new TypeError("The callback is not a function");
		const { root = null, rootMargin = "0px", scrollMargin = "0px",
			threshold = 0 } = options ?? {};
		if (root !== null && !($.isNode(root) && (root.nodeType === 1 ||
				root.nodeType === 9)))
			throw new TypeError("The root is not an element");
		const steps = (typeof threshold === "object" ?
			[...threshold] : [threshold]).map(Number);
		if (steps.some(n => !Number.isFinite(n)))
			throw new TypeError("A threshold is not a number");
		if (steps.some(n => n < 0 || n > 1))
			throw new RangeError("A threshold is not in 0 to 1");
		super(callback, target => this.#look(target));
		this.#root = root;
		this.#margin = observerMargin(rootMargin, "rootMargin");
		this.#scrollMargin = observerMargin(scrollMargin,
			"scrollMargin");
		this.#thresholds = Object.freeze(steps.length === 0 ? [0] :
			steps.sort((a, b) => a - b));
	}
	observe(target) {
		if (!$.isNode(target) || target.nodeType !== 1)
			throw new TypeError("The target is not an element");
		super.observe(target);
	}
	get root() { return this.#root; }
	get rootMargin() { return marginText(this.#margin); }
	get scrollMargin() { return marginText(this.#scrollMargin); }
	get thresholds() { return this.#thresholds; }
	/** Make the entry of an element that is nowhere. */
	static #gone(target) {
		const none = sidesRect([0, 0, 0, 0]);
		return new IntersectionObserverEntry({ time: now(), target,
			isIntersecting: false, intersectionRatio: 0,
			rootBounds: none, boundingClientRect: none,
			intersectionRect: none });
	}
	/** Find how much of an element is in the view. */
	#look(target) {
		const own = this.#root !== null && this.#root.nodeType === 1 ?
			this.#root : null;
		const sizes = this.#scrollMargin.map(m => m.n);
		const shares = this.#scrollMargin.map(m => m.unit === "%");
		let v = $.seen(target, own, sizes, shares);
		const drawn = v[0] === 0 ? svgBounds(target) : null;
		if (drawn !== null)
			v = $.seen(outerDrawing(target), own, sizes, shares);
		if (v[0] === 0 && !$.connected(target))
			return [0, () => IntersectionObserver.#gone(target)];
		const box = drawn === null ? v.slice(1, 5) : [drawn[0],
			drawn[1], drawn[0] + drawn[2], drawn[1] + drawn[3]];
		const clip = v.slice(5, 9);
		const size = $.windowSize();
		const view = own ? v.slice(9, 13) : [0, 0, size[0], size[1]];
		const w = view[2] - view[0], h = view[3] - view[1];
		const add = this.#margin.map((m, i) => m.unit === "%" ?
			m.n * (i % 2 ? w : h) / 100 : m.n);
		view[0] -= add[3];
		view[1] -= add[0];
		view[2] += add[1];
		view[3] += add[2];
		for (const i of [0, 1])
			if (view[i] > view[i + 2] && view[i] - view[i + 2] < 0.1)
				view[i + 2] = view[i];
		const cut = [0, 1].map(i => Math.max(box[i], clip[i], view[i]))
			.concat([2, 3].map(i => Math.min(box[i], clip[i],
			view[i])));
		const touches = v[0] === 2 && $.connected(target) &&
			cut[0] <= cut[2] && cut[1] <= cut[3];
		const area = (box[2] - box[0]) * (box[3] - box[1]);
		const ratio = !touches ? 0 : area > 0 ? Math.min(1,
			(cut[2] - cut[0]) * (cut[3] - cut[1]) / area) : 1;
		const step = touches ? this.#thresholds.filter(t => t <=
			ratio).length : 0;
		return [step, () => new IntersectionObserverEntry({
			time: now(), target, isIntersecting: step > 0,
			intersectionRatio: ratio, rootBounds: sidesRect(view),
			boundingClientRect: sidesRect(v[0] === 0 ?
			[0, 0, 0, 0] : box), intersectionRect:
			sidesRect(touches ? cut : [0, 0, 0, 0]) })];
	}
}

/** The selection of the page. The focus can be before the anchor. */
class Selection {
	#range = null;
	#backward = false;
	#set(range, backward = false) {
		this.#range = range;
		this.#backward = backward && range !== null;
		selectionMoved();
	}
	#need() {
		if (this.#range === null)
			throw domError(11);
		return this.#range;
	}
	static #inside(n) { return n.getRootNode({ composed: true }) === document; }
	static #check(n, at) {
		if (n.nodeType === 10)
			throw domError(24);
		if (at >>> 0 > lengthOf(n))
			throw domError(1);
	}
	get rangeCount() { return this.#range === null ? 0 : 1; }
	get anchorNode() {
		return this.#range && (this.#backward ?
			this.#range.endContainer : this.#range.startContainer);
	}
	get anchorOffset() {
		return this.#range === null ? 0 : this.#backward ?
			this.#range.endOffset : this.#range.startOffset;
	}
	get focusNode() {
		return this.#range && (this.#backward ?
			this.#range.startContainer : this.#range.endContainer);
	}
	get focusOffset() {
		return this.#range === null ? 0 : this.#backward ?
			this.#range.startOffset : this.#range.endOffset;
	}
	get isCollapsed() {
		return this.#range === null || this.#range.collapsed;
	}
	get type() {
		return this.#range === null ? "None" : this.isCollapsed ?
			"Caret" : "Range";
	}
	get direction() {
		return this.isCollapsed ? "none" : this.#backward ?
			"backward" : "forward";
	}
	getRangeAt(i) {
		if (i !== 0 || this.#range === null)
			throw domError(1);
		return this.#range;
	}
	addRange(r) {
		if (this.#range === null && Selection.#inside(r.startContainer))
			this.#set(r);
	}
	removeRange(r) {
		if (this.#range !== r)
			throw domError(8);
		this.#set(null);
	}
	removeAllRanges() {
		if (this.#range !== null)
			this.#set(null);
	}
	empty() { this.removeAllRanges(); }
	collapse(n, at = 0) {
		if (n === null || n === undefined)
			return this.removeAllRanges();
		this.setBaseAndExtent(n, at, n, at);
	}
	setPosition(n, at) { this.collapse(n, at); }
	extend(n, at = 0) {
		this.#need();
		this.setBaseAndExtent(this.anchorNode, this.anchorOffset, n, at);
	}
	setBaseAndExtent(a, i, b, j) {
		Selection.#check(a, i);
		Selection.#check(b, j);
		if (!Selection.#inside(a) || !Selection.#inside(b))
			return;
		if (this.#range !== null && this.anchorNode === a &&
				this.anchorOffset === i >>> 0 &&
				this.focusNode === b &&
				this.focusOffset === j >>> 0)
			return;
		const back = comparePlaces(a, i >>> 0, b, j >>> 0) > 0;
		const r = new Range();
		r.setStart(...(back ? [b, j] : [a, i]));
		r.setEnd(...(back ? [a, i] : [b, j]));
		this.#set(r, back);
	}
	collapseToStart() {
		const r = this.#need();
		this.collapse(r.startContainer, r.startOffset);
	}
	collapseToEnd() {
		const r = this.#need();
		this.collapse(r.endContainer, r.endOffset);
	}
	selectAllChildren(n) {
		this.setBaseAndExtent(n, 0, n, $.children(n, false).length);
	}
	modify(alter, direction, unit) {
		if (this.#range !== null)
			modifySelection(String(alter), String(direction),
				String(unit));
	}
	containsNode(n, partly = false) {
		const r = this.#range;
		if (r === null || n.getRootNode() !==
				r.startContainer.getRootNode())
			return false;
		if (partly || n.parentNode === null)
			return r.intersectsNode(n);
		const i = indexOf(n);
		return comparePlaces(n.parentNode, i, r.startContainer,
			r.startOffset) >= 0 && comparePlaces(n.parentNode,
			i + 1, r.endContainer, r.endOffset) <= 0;
	}
	deleteFromDocument() {
		if (this.#range !== null)
			this.#range.deleteContents();
	}
	toString() { return this.#range === null ? "" : String(this.#range); }
}
const selection = new Selection();
hide(window, "getSelection", () => selection);

const RANGE_CLASSES = { TreeWalker, NodeIterator, AbstractRange, Range,
	MutationObserver, MutationRecord, ResizeObserver, IntersectionObserver,
	IntersectionObserverEntry,
	Selection };
tag(...Object.values(RANGE_CLASSES));
expose({ ...RANGE_CLASSES, NodeFilter });
