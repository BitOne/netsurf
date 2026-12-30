/** Throw for constructors that a page must not call. */
function illegal() {
	throw new TypeError("Illegal constructor");
}

/** Make a node of a document. */
function create(doc, kind, ns, name) {
	return $.create(doc, kind, ns, name);
}

/** Tell if a document follows the rules of HTML. */
function isHTML(doc) {
	return !$.data(doc).xml;
}

/** Turn strings and nodes into one node. */
function toNode(doc, nodes) {
	const list = nodes.map(n => $.isNode(n) ? n :
		create(doc, "t", null, String(n)));
	if (list.length === 1)
		return list[0];
	const f = create(doc, "f");
	for (const n of list)
		f.appendChild(n);
	return f;
}

/** Get the document that makes nodes for another node. */
function documentOf(node) {
	return node.nodeType === 9 ? node : node.ownerDocument;
}

class Node extends EventTarget {
	constructor() { super(); illegal(); }
	get childNodes() {
		const d = $.data(this);
		return d.childNodes || (d.childNodes = liveList(NodeList,
			() => $.children(this, false)));
	}
	get isConnected() {
		return this.getRootNode({ composed: true }).nodeType === 9;
	}
	get baseURI() { return documentOf(this).baseURI; }
	hasChildNodes() { return this.firstChild !== null; }
	getRootNode(options) {
		let n = this, p;
		while ((p = n.parentNode) !== null || (options &&
				options.composed && (p = $.host(n)) !== null))
			n = p;
		return n;
	}
	replaceChild(node, child) {
		if (!$.isNode(node) || !$.isNode(child))
			throw new TypeError("Argument is not a Node");
		if (child.parentNode !== this)
			throw domError(8);
		if (node === child)
			return child;
		if (node.contains(this))
			throw domError(3);
		let next = child.nextSibling;
		if (next === node)
			next = node.nextSibling;
		this.removeChild(child);
		try {
			this.insertBefore(node, next);
		} catch (error) {
			this.insertBefore(child, next);
			throw error;
		}
		return child;
	}
	normalize() {
		let n = this.firstChild;
		while (n !== null) {
			const next = n.nextSibling;
			if (n.nodeType === 3) {
				if (n.data === "") {
					this.removeChild(n);
				} else if (next !== null &&
						next.nodeType === 3) {
					const length = n.length;
					n.data += next.data;
					rangesMerge(next, n, length);
					this.removeChild(next);
					continue;
				}
			} else if (n.nodeType === 1) {
				n.normalize();
			}
			n = next;
		}
	}
	isSameNode(other) { return this === other; }
	isEqualNode(other) {
		if (other === null || this.nodeType !== other.nodeType ||
				this.nodeName !== other.nodeName ||
				this.nodeValue !== other.nodeValue)
			return false;
		if (this.nodeType === 1) {
			const a = $.attributes(this);
			if (this.namespaceURI !== other.namespaceURI ||
					a.length !== $.attributes(other).length)
				return false;
			for (const x of a)
				if (other.getAttribute(x.name) !== x.value)
					return false;
		}
		const p = $.children(this, false);
		const q = $.children(other, false);
		return p.length === q.length &&
			p.every((n, i) => n.isEqualNode(q[i]));
	}
	compareDocumentPosition(other) {
		if (this === other)
			return 0;
		const a = [], b = [];
		for (let n = this; n !== null; n = n.parentNode)
			a.unshift(n);
		for (let n = other; n !== null; n = n.parentNode)
			b.unshift(n);
		if (a[0] !== b[0])
			return 1 | 32 | 2;
		let i = 0;
		while (i < a.length && i < b.length && a[i] === b[i])
			i++;
		if (i === a.length)
			return 16 | 4;
		if (i === b.length)
			return 8 | 2;
		for (let n = a[i]; n !== null; n = n.nextSibling)
			if (n === b[i])
				return 4;
		return 2;
	}
	lookupNamespaceURI(prefix) {
		if (prefix === "")
			prefix = null;
		let e = this.nodeType === 9 ? this.documentElement :
			this.nodeType === 1 ? this : this.parentElement;
		if (prefix === "xml")
			return XML_NS;
		if (prefix === "xmlns")
			return XMLNS_NS;
		for (; e; e = e.parentElement) {
			if (e.namespaceURI !== null && e.prefix === prefix)
				return e.namespaceURI;
			const v = e.getAttribute(prefix === null ? "xmlns" :
				"xmlns:" + prefix);
			if (v !== null)
				return v || null;
		}
		return null;
	}
	lookupPrefix(ns) {
		if (!ns)
			return null;
		let e = this.nodeType === 9 ? this.documentElement :
			this.nodeType === 1 ? this : this.parentElement;
		for (; e; e = e.parentElement) {
			if (e.namespaceURI === ns && e.prefix !== null)
				return e.prefix;
			for (const a of $.attributes(e))
				if (a.name.startsWith("xmlns:") &&
						a.value === ns)
					return a.name.slice(6);
		}
		return null;
	}
	isDefaultNamespace(ns) {
		return this.lookupNamespaceURI(null) === (ns || null);
	}
}
$.members(Node.prototype, "n");
constants(Node, { ELEMENT_NODE: 1, ATTRIBUTE_NODE: 2, TEXT_NODE: 3,
	CDATA_SECTION_NODE: 4, ENTITY_REFERENCE_NODE: 5, ENTITY_NODE: 6,
	PROCESSING_INSTRUCTION_NODE: 7, COMMENT_NODE: 8, DOCUMENT_NODE: 9,
	DOCUMENT_TYPE_NODE: 10, DOCUMENT_FRAGMENT_NODE: 11, NOTATION_NODE: 12,
	DOCUMENT_POSITION_DISCONNECTED: 1, DOCUMENT_POSITION_PRECEDING: 2,
	DOCUMENT_POSITION_FOLLOWING: 4, DOCUMENT_POSITION_CONTAINS: 8,
	DOCUMENT_POSITION_CONTAINED_BY: 16,
	DOCUMENT_POSITION_IMPLEMENTATION_SPECIFIC: 32 });

let templatesUsed = false;

/** Take the children of templates out of the tree, they are not in it. */
function settleTemplates(root) {
	for (const t of $.queryAll(root, "template"))
		if (t.namespaceURI === HTML_NS) {
			const to = t.content;
			while (t.firstChild !== null)
				to.appendChild(t.firstChild);
		}
}

/** Take care of the templates that the parser made up to now. */
function settleParsed(atScript) {
	if (!isLoading() || !$.page("templates"))
		return;
	if (atScript)
		declaredShadows(document);
	settleTemplates(document);
}

/** Give copies of templates a copy of their content. */
function copyTemplates(from, to) {
	const list = [...$.queryAll(from, "template")];
	const copies = [...$.queryAll(to, "template")];
	if (from.nodeType === 1 && from.localName === "template") {
		list.push(from);
		copies.push(to);
	}
	for (let i = 0; i < list.length; i++) {
		const content = $.data(list[i]).content;
		if (content)
			copies[i].content.appendChild(content.cloneNode(true));
	}
}

/** Give copies of elements a copy of their shadow root. */
function copyShadows(from, to, deep) {
	const list = deep ? [...$.queryAll(from, "*")] : [];
	const copies = deep ? [...$.queryAll(to, "*")] : [];
	if (from.nodeType === 1) {
		list.push(from);
		copies.push(to);
	}
	for (let i = 0; i < list.length; i++) {
		const root = $.shadow(list[i]);
		if (root === null || !root.clonable)
			continue;
		const copy = makeShadow(copies[i], root);
		$.data(copy).declared = $.data(root).declared;
		for (const n of $.children(root, false))
			copy.appendChild(n.cloneNode(true));
	}
}

const cloneNative = Node.prototype.cloneNode;
extend(Node, {
	cloneNode(deep) {
		const copy = cloneNative.call(this, !!deep);
		if (deep && templatesUsed)
			copyTemplates(this, copy);
		if (clonableUsed && (this.nodeType === 1 || deep))
			copyShadows(this, copy, deep);
		if (this.nodeType === 9 && $.data(this).xml)
			makeXML(copy, this.contentType);
		if (customWatch)
			upgradeTree(copy);
		return copy;
	}
});

/** Lists of nodes: arrays that never change, or proxies of a function. */
class NodeList {
	get length() { return this[STATE] ? listItems(this).length : 0; }
	item(i) { return this[i >>> 0] || null; }
	forEach(callback, self) {
		for (let i = 0; i < this.length; i++)
			callback.call(self, this[i], i, this);
	}
	*entries() {
		for (let i = 0; i < this.length; i++)
			yield [i, this[i]];
	}
	*keys() {
		for (let i = 0; i < this.length; i++)
			yield i;
	}
}
hide(NodeList.prototype, Symbol.iterator, Array.prototype[Symbol.iterator]);
hide(NodeList.prototype, "values", Array.prototype[Symbol.iterator]);

class HTMLCollection {
	get length() { return this[STATE] ? listItems(this).length : 0; }
	item(i) { return this[i >>> 0] || null; }
	namedItem(name) {
		name = String(name);
		if (name === "")
			return null;
		for (const e of listItems(this))
			if (e.getAttribute("id") === name ||
					(e.namespaceURI === HTML_NS &&
					e.getAttribute("name") === name))
				return e;
		return null;
	}
}
hide(HTMLCollection.prototype, Symbol.iterator,
	Array.prototype[Symbol.iterator]);

class HTMLOptionsCollection extends HTMLCollection {
	get selectedIndex() { return this[STATE].owner.selectedIndex; }
	set selectedIndex(v) { this[STATE].owner.selectedIndex = v; }
	get length() { return listItems(this).length; }
	set length(n) {
		const select = this[STATE].owner;
		while (this.length > n)
			select.remove(this.length - 1);
		while (this.length < n)
			select.appendChild(documentOf(select)
				.createElement("option"));
	}
	add(option, before) { this[STATE].owner.add(option, before); }
	remove(i) { this[STATE].owner.remove(i); }
}
class RadioNodeList extends NodeList {
	get value() {
		for (const e of listItems(this))
			if (e.type === "radio" && e.checked)
				return e.value;
		return "";
	}
	set value(v) {
		for (const e of listItems(this))
			if (e.type === "radio" && e.value === String(v))
				e.checked = true;
	}
}
class HTMLFormControlsCollection extends HTMLCollection {
	namedItem(name) {
		const found = listItems(this).filter(e => e.id === name ||
			e.getAttribute("name") === name);
		return found.length === 0 ? null : found.length === 1 ?
			found[0] : fixedList(RadioNodeList, found);
	}
}

/** Get the present nodes of a live list. */
function listItems(list) {
	const s = list[STATE];
	const version = $.version();
	if (s.version !== version) {
		s.items = s.find();
		s.version = version;
	}
	return s.items;
}

/** Turn a property name into an index, or -1. */
function toIndex(name) {
	if (typeof name !== "string")
		return -1;
	const i = name >>> 0;
	return String(i) === name ? i : -1;
}

const LIST_HANDLER = {
	get(target, name, self) {
		const i = toIndex(name);
		if (i >= 0)
			return listItems(target)[i];
		const v = Reflect.get(target, name, self);
		if (v === undefined && typeof name === "string" &&
				target.namedItem && !(name in target)) {
			const named = target.namedItem(name);
			return named === null ? undefined : named;
		}
		return v;
	},
	set(target, name, value, self) {
		if (toIndex(name) >= 0) {
			if (target instanceof HTMLOptionsCollection) {
				const old = listItems(target)[toIndex(name)];
				if (value === null)
					target.remove(toIndex(name));
				else if (old)
					old.replaceWith(value);
				else
					target.add(value);
			}
			return true;
		}
		return Reflect.set(target, name, value, target);
	},
	has(target, name) {
		const i = toIndex(name);
		return i >= 0 ? i < listItems(target).length :
			Reflect.has(target, name) || (typeof name ===
			"string" && !!target.namedItem &&
			target.namedItem(name) !== null);
	},
	ownKeys(target) {
		const keys = listItems(target).map((_, i) => String(i));
		return keys.concat(Reflect.ownKeys(target));
	},
	getOwnPropertyDescriptor(target, name) {
		const i = toIndex(name);
		if (i < 0)
			return Reflect.getOwnPropertyDescriptor(target, name);
		const value = listItems(target)[i];
		return value === undefined ? undefined : { value,
			writable: false, enumerable: true, configurable: true };
	},
	deleteProperty(target, name) {
		return toIndex(name) < 0 && Reflect.deleteProperty(target,
			name);
	}
};

/** Make a list that follows the tree. */
function liveList(Class, find, owner) {
	const list = Object.create(Class.prototype);
	Object.defineProperty(list, STATE, { value: { version: -1, items: [],
		find, owner }, configurable: true });
	return new Proxy(list, LIST_HANDLER);
}

/** Make a list that stays as it is. */
function fixedList(Class, items) {
	const list = Object.create(Class.prototype);
	for (let i = 0; i < items.length; i++)
		list[i] = items[i];
	Object.defineProperty(list, "length", { value: items.length });
	Object.defineProperty(list, STATE, { value: { version: 0, items,
		find: () => items } });
	return list;
}

/** Members of nodes that can hold elements. */
const PARENT = {
	get children() {
		const d = $.data(this);
		return d.children || (d.children = liveList(HTMLCollection,
			() => $.children(this, true)));
	},
	get childElementCount() { return $.children(this, true).length; },
	querySelectorAll(selector) {
		return fixedList(NodeList, $.queryAll(this, selector));
	},
	append(...nodes) { this.appendChild(toNode(documentOf(this), nodes)); },
	prepend(...nodes) {
		this.insertBefore(toNode(documentOf(this), nodes),
			this.firstChild);
	},
	replaceChildren(...nodes) {
		const node = toNode(documentOf(this), nodes);
		while (this.firstChild !== null)
			this.removeChild(this.firstChild);
		this.appendChild(node);
	}
};

/** Members of nodes that search below them by name. */
const SEARCH = {
	getElementsByTagName(name) {
		name = String(name);
		return liveList(HTMLCollection, () => $.byTag(this, name));
	},
	getElementsByTagNameNS(ns, name) {
		ns = ns === null ? "" : String(ns);
		name = String(name);
		return liveList(HTMLCollection, () => $.byTag(this, name, ns));
	},
	getElementsByClassName(names) {
		const list = String(names).split(/\s+/).filter(Boolean);
		const selector = list.map(n => "." + CSS.escape(n)).join("");
		return liveList(HTMLCollection, () => selector === "" ? [] :
			$.queryAll(this, selector));
	}
};

/** Members of nodes that can stand between other nodes. */
const CHILD = {
	before(...nodes) {
		const parent = this.parentNode;
		if (parent === null)
			return;
		let next = this;
		while (nodes.includes(next.previousSibling))
			next = next.previousSibling;
		parent.insertBefore(toNode(documentOf(this), nodes), this);
	},
	after(...nodes) {
		const parent = this.parentNode;
		if (parent === null)
			return;
		let next = this.nextSibling;
		while (next !== null && nodes.includes(next))
			next = next.nextSibling;
		parent.insertBefore(toNode(documentOf(this), nodes), next);
	},
	replaceWith(...nodes) {
		const parent = this.parentNode;
		if (parent === null)
			return;
		let next = this.nextSibling;
		while (next !== null && nodes.includes(next))
			next = next.nextSibling;
		const node = toNode(documentOf(this), nodes);
		if (this.parentNode === parent)
			parent.replaceChild(node, this);
		else
			parent.insertBefore(node, next);
	},
	remove() {
		const parent = this.parentNode;
		if (parent !== null)
			parent.removeChild(this);
	}
};

class CharacterData extends Node {
	get length() { return this.data.length; }
	substringData(start, count) {
		const data = this.data;
		if (start >>> 0 > data.length)
			throw domError(1);
		return data.substr(start >>> 0, count >>> 0);
	}
	appendData(text) { this.replaceData(this.length, 0, text); }
	insertData(start, text) { this.replaceData(start, 0, text); }
	deleteData(start, count) { this.replaceData(start, count, ""); }
	replaceData(start, count, text) {
		const data = this.data;
		start >>>= 0;
		if (start > data.length)
			throw domError(1);
		count = Math.min(count >>> 0, data.length - start);
		text = String(text);
		rangesKeep(() => {
			this.data = data.slice(0, start) + text +
				data.slice(start + count);
		});
		rangesText(this, start, count, text.length);
	}
}
$.members(CharacterData.prototype, "d");
extend(CharacterData, CHILD);

class Text extends CharacterData {
	get assignedSlot() { return openSlot(this); }
	constructor(data = "") { return create(document, "t", null,
		String(data)); }
	splitText(at) {
		const data = this.data;
		at >>>= 0;
		if (at > data.length)
			throw domError(1);
		const other = create(this.ownerDocument, "t", null,
			data.slice(at));
		const parent = this.parentNode;
		if (parent !== null) {
			parent.insertBefore(other, this.nextSibling);
			rangesSplit(this, at, other);
		}
		this.replaceData(at, data.length - at, "");
		return other;
	}
	get wholeText() {
		let n = this, text = "";
		while (n.previousSibling && n.previousSibling.nodeType === 3)
			n = n.previousSibling;
		for (; n && n.nodeType === 3; n = n.nextSibling)
			text += n.data;
		return text;
	}
}
class CDATASection extends Text {}
class Comment extends CharacterData {
	constructor(data = "") { return create(document, "c", null,
		String(data)); }
}
class ProcessingInstruction extends CharacterData {
	get target() { return this.nodeName; }
}
class DocumentType extends Node {
	get name() { return this.nodeName; }
	get publicId() { return $.doctypeIds(this)[0]; }
	get systemId() { return $.doctypeIds(this)[1]; }
	get internalSubset() { return null; }
}
extend(DocumentType, CHILD);

class DocumentFragment extends Node {
	constructor() { return create(document, "f"); }
	getElementById(id) { return $.byId(this, id); }
}
$.members(DocumentFragment.prototype, "p");
extend(DocumentFragment, PARENT);

class ShadowRoot extends DocumentFragment {
	constructor() { illegal(); }
	get host() { return $.host(this); }
	get mode() { return $.data(this).mode; }
	get delegatesFocus() { return !!$.data(this).delegatesFocus; }
	get slotAssignment() { return $.data(this).manual ? "manual" : "named"; }
	get clonable() { return !!$.data(this).clonable; }
	get serializable() { return !!$.data(this).serializable; }
	get innerHTML() {
		const out = [];
		serializeChildren(this, !isHTML(this.ownerDocument), out);
		return out.join("");
	}
	set innerHTML(v) {
		this.replaceChildren(parseFragment(this, v === null ? "" :
			String(v)));
	}
	setHTMLUnsafe(v) {
		this.innerHTML = v;
		declaredShadows(this);
	}
	getHTML(options) { return shadowHTML(this, options); }
	get activeElement() {
		const focus = $.data(this.ownerDocument).focus;
		const e = focus && focus.isConnected ? retarget(focus, this) :
			null;
		return e !== null && e.getRootNode() === this ? e : null;
	}
	get styleSheets() { return sheetList(this); }
	get adoptedStyleSheets() { return adoptedSheets(this); }
	set adoptedStyleSheets(v) { adoptSheets(this, v); }
	get fullscreenElement() { return null; }
	get pointerLockElement() { return null; }
	get pictureInPictureElement() { return null; }
	elementFromPoint(x, y) {
		return hitElements(arguments, 1, this)[0] || null;
	}
	elementsFromPoint(x, y) { return hitElements(arguments, 256, this); }
	getSelection() { return window.getSelection(); }
	getAnimations() { return []; }
	cloneNode() { throw domError(9); }
}

/** Elements of HTML that can have a shadow root. */
const SHADOW_HOSTS = / (article|aside|blockquote|body|div|footer|h[1-6]|header|main|nav|p|section|span) /;

let clonableUsed = false;

/** Give an element a shadow root. */
function makeShadow(host, init) {
	if (init === null || typeof init !== "object" || (init.mode !==
			"open" && init.mode !== "closed"))
		throw new TypeError("The mode is open or closed");
	const manual = init.slotAssignment ?? "named";
	if (manual !== "manual" && manual !== "named")
		throw new TypeError("Slots are named or manual");
	const name = host.localName;
	const custom = customByName.get(name) ??
		customByName.get(host.getAttribute("is"));
	if (custom !== undefined && custom.shadowless)
		throw domError(9);
	if (host.namespaceURI !== HTML_NS || (!SHADOW_HOSTS.test(" " + name +
			" ") && !/^[a-z][^A-Z]*-/.test(name)) ||
			$.shadow(host) !== null)
		throw domError(9);
	const root = create(host.ownerDocument, "f");
	const d = $.data(root);
	d.mode = init.mode;
	d.delegatesFocus = !!init.delegatesFocus;
	d.clonable = !!init.clonable;
	d.serializable = !!init.serializable;
	clonableUsed ||= d.clonable;
	Object.setPrototypeOf(root, ShadowRoot.prototype);
	d.manual = manual === "manual";
	$.attachShadow(host, root, (d.manual ? 1 : 0) |
		(d.delegatesFocus ? 2 : 0));
	if (!shadowUsed) {
		shadowUsed = true;
		updateWatch();
	}
	return root;
}

/** Make the shadow roots that templates in the markup ask for. */
function declaredShadows(root) {
	for (const t of $.queryAll(root, "template[shadowrootmode]")) {
		const host = t.parentNode;
		const mode = t.getAttribute("shadowrootmode").toLowerCase();
		if (!/^(open|closed)$/.test(mode) || host === null)
			continue;
		let shadow;
		try {
			shadow = host.nodeType === 1 ? makeShadow(host, { mode,
				delegatesFocus: t.hasAttribute(
				"shadowrootdelegatesfocus"), clonable: t
				.hasAttribute("shadowrootclonable"),
				serializable: t.hasAttribute(
				"shadowrootserializable"), slotAssignment:
				t.shadowRootSlotAssignment }) : null;
		} catch (error) {
			continue;
		}
		if (shadow === null)
			continue;
		$.data(shadow).declared = true;
		const content = t.content;
		t.remove();
		shadow.appendChild(content);
		declaredShadows(shadow);
	}
}

const slotsToTell = new Set();

/** Plan the event that tells a slot about other nodes in it. */
function tellSlot(slot) {
	if (slot === null || slotsToTell.has(slot))
		return;
	if (slotsToTell.size === 0)
		window.queueMicrotask(() => {
			const slots = [...slotsToTell];
			slotsToTell.clear();
			for (const s of slots)
				fire(s, "slotchange", { bubbles: true });
		});
	slotsToTell.add(slot);
}

/** Look for slots that a change gives other nodes. */
function slotsChanged(kind, target, node, old) {
	if (kind === 3) {
		if (node === "slot" && $.slot(target) !== null) {
			tellSlot($.slot(target));
			window.queueMicrotask(() => tellSlot($.slot(target)));
		} else if (node === "name" && target.localName === "slot") {
			tellSlot(target);
		}
	} else if ($.shadow(target) !== null) {
		tellSlot($.slot(node));
	} else if (node.nodeType === 1 && $.host(target.getRootNode()) !==
			null) {
		for (const s of node.localName === "slot" ? [node, ...$.byTag(
				node, "slot")] : $.byTag(node, "slot"))
			if (shownIn(s, false).length > 0)
				tellSlot(s);
		if (target.localName === "slot" && shownIn(target, false)
				.length === 0)
			tellSlot(target);
	}
}

/** Give a slot its nodes in a shadow root where scripts do that. */
function assignSlot(slot, nodes) {
	for (const n of nodes)
		if (!$.isNode(n) || (n.nodeType !== 1 && n.nodeType !== 3))
			throw new TypeError("Only elements and texts have a slot");
	const list = [...new Set(nodes)], d = $.data(slot);
	const before = shownIn(slot, false), touched = new Map();
	for (const n of list) {
		const old = $.data(n).inSlot;
		if (old && old !== slot) {
			if (!touched.has(old))
				touched.set(old, shownIn(old, false).length);
			$.data(old).manual = $.data(old).manual.filter(x =>
				x !== n);
		}
	}
	for (const n of d.manual ?? [])
		if (!list.includes(n)) {
			$.data(n).inSlot = null;
			$.assignSlot(n, null);
		}
	d.manual = list;
	for (const n of list) {
		$.data(n).inSlot = slot;
		$.assignSlot(n, slot);
	}
	for (const [old, count] of touched)
		if (shownIn(old, false).length !== count)
			tellSlot(old);
	const now = shownIn(slot, false);
	if (now.length !== before.length || now.some((n, i) => n !== before[i]))
		tellSlot(slot);
}

/** Get the nodes that a slot shows. */
function shownIn(slot, flat) {
	const root = slot.getRootNode(), host = $.host(root);
	let list = host === null ? [] : ($.data(root).manual ?
		$.data(slot).manual ?? [] : $.children(host, false)).filter(n =>
		$.slot(n) === slot);
	if (!flat)
		return list;
	if (host === null)
		return [];
	if (list.length === 0)
		list = $.children(slot, false).filter(n => n.nodeType === 1 ||
			n.nodeType === 3);
	return list.flatMap(n => n.nodeType === 1 && n.localName === "slot" &&
		$.host(n.getRootNode()) !== null ? shownIn(n, true) : [n]);
}

/** Get the slot that shows a node, if scripts may see it. */
function openSlot(node) {
	const slot = $.slot(node);
	return slot !== null && slot.getRootNode().mode === "open" ? slot :
		null;
}

class Attr extends Node {
	get name() { return this.nodeName; }
	get localName() {
		const name = this.nodeName;
		return name.slice(name.indexOf(":") + 1);
	}
	get prefix() {
		const at = this.nodeName.indexOf(":");
		return at < 0 ? null : this.nodeName.slice(0, at);
	}
	get namespaceURI() {
		return this.prefix === "xml" ? XML_NS : this.prefix ===
			"xmlns" || this.name === "xmlns" ? XMLNS_NS :
			this.prefix && this.ownerElement ?
			this.ownerElement.lookupNamespaceURI(this.prefix) :
			null;
	}
	get value() { return this.nodeValue; }
	set value(v) { this.nodeValue = v; }
	get specified() { return true; }
	get ownerElement() {
		return $.data(this).owner || null;
	}
}

class NamedNodeMap {
	get length() { return listItems(this).length; }
	item(i) { return listItems(this)[i >>> 0] || null; }
	getNamedItem(name) {
		return this[STATE].owner.getAttributeNode(name);
	}
	getNamedItemNS(ns, name) {
		return this[STATE].owner.getAttributeNodeNS(ns, name);
	}
	setNamedItem(attr) { return this[STATE].owner.setAttributeNode(attr); }
	setNamedItemNS(attr) {
		return this[STATE].owner.setAttributeNode(attr);
	}
	removeNamedItem(name) {
		const old = this.getNamedItem(name);
		if (old === null)
			throw domError(8);
		this[STATE].owner.removeAttribute(name);
		return old;
	}
	namedItem(name) { return this.getNamedItem(name); }
}
hide(NamedNodeMap.prototype, Symbol.iterator,
	Array.prototype[Symbol.iterator]);

class DOMTokenList {
	#element;
	#name;
	#text = null;
	#list = [];
	constructor(element, name) {
		if (!$.isNode(element))
			illegal();
		this.#element = element;
		this.#name = name;
	}
	#read() {
		const text = this.#element.getAttribute(this.#name);
		if (text !== this.#text) {
			this.#text = text;
			this.#list = text === null ? [] :
				[...new Set(text.split(/[ \t\r\n\f]+/)
				.filter(Boolean))];
		}
		return this.#list;
	}
	#write(list) {
		if (list.length === 0 && this.#text === null)
			return;
		this.#text = list.join(" ");
		this.#list = list;
		this.#element.setAttribute(this.#name, this.#text);
	}
	static #check(token) {
		token = String(token);
		if (token === "")
			throw domError(12);
		if (/[ \t\r\n\f]/.test(token))
			throw domError(5);
		return token;
	}
	get length() { return this.#read().length; }
	get value() { return this.#element.getAttribute(this.#name) || ""; }
	set value(v) { this.#element.setAttribute(this.#name, v); }
	item(i) { return this.#read()[i] || null; }
	contains(token) { return this.#read().includes(String(token)); }
	add(...tokens) {
		const list = this.#read().slice();
		const before = list.length;
		for (const t of tokens.map(DOMTokenList.#check))
			if (!list.includes(t))
				list.push(t);
		if (list.length !== before || this.#text === null)
			this.#write(list);
	}
	remove(...tokens) {
		tokens = tokens.map(DOMTokenList.#check);
		const old = this.#read();
		const list = old.filter(t => !tokens.includes(t));
		if (list.length !== old.length)
			this.#write(list);
	}
	toggle(token, force) {
		token = DOMTokenList.#check(token);
		const has = this.contains(token);
		if (has && force !== true) {
			this.remove(token);
			return false;
		}
		if (!has && force !== undefined && !force)
			return false;
		if (!has)
			this.add(token);
		return true;
	}
	replace(old, token) {
		old = DOMTokenList.#check(old);
		token = DOMTokenList.#check(token);
		const list = this.#read().slice();
		const at = list.indexOf(old);
		if (at < 0)
			return false;
		list[at] = token;
		this.#write([...new Set(list)]);
		return true;
	}
	supports() { return true; }
	toString() { return this.value; }
	forEach(callback, self) {
		this.#read().slice().forEach((t, i) =>
			callback.call(self, t, i, this));
	}
	keys() { return this.#read().keys(); }
	values() { return this.#read().values(); }
	entries() { return this.#read().entries(); }
	[Symbol.iterator]() { return this.#read().slice().values(); }
}
for (let i = 0; i < 32; i++)
	Object.defineProperty(DOMTokenList.prototype, i, {
		get() { return this.item(i) || undefined; }, configurable: true
	});

const VOID = new Set(["area", "base", "br", "col", "embed", "hr", "img",
	"input", "link", "meta", "param", "source", "track", "wbr",
	"basefont", "bgsound", "frame", "keygen"]);
const RAW = new Set(["style", "script", "xmp", "iframe", "noembed",
	"noframes", "plaintext"]);

/** Escape text for markup. */
function escapeText(s, attribute) {
	s = s.replace(/&/g, "&amp;").replace(/\u00a0/g, "&nbsp;");
	return attribute ? s.replace(/"/g, "&quot;") :
		s.replace(/</g, "&lt;").replace(/>/g, "&gt;");
}

/** Write a node as markup. */
function serialize(n, xml, out) {
	switch (n.nodeType) {
	case 1: {
		const name = n.namespaceURI === HTML_NS && n.prefix === null ?
			n.localName : n.nodeName;
		out.push("<", name);
		if (xml && (n.parentElement === null ||
				n.parentElement.namespaceURI !==
				n.namespaceURI) && n.namespaceURI !== null &&
				!n.hasAttribute("xmlns") && n.prefix === null)
			out.push(' xmlns="', n.namespaceURI, '"');
		for (const a of $.attributes(n))
			out.push(" ", a.name, '="', escapeText(a.value, true),
				'"');
		if (xml && n.firstChild === null && (n.namespaceURI !==
				HTML_NS || VOID.has(name))) {
			out.push(n.namespaceURI === HTML_NS ? " />" : "/>");
			return;
		}
		out.push(">");
		if (!xml && VOID.has(name))
			return;
		if (shadowsShown !== null)
			serializeShadow(n, out);
		serializeChildren(n, xml, out);
		out.push("</", name, ">");
		return;
	}
	case 3:
		out.push(!xml && n.parentNode !== null &&
			n.parentNode.nodeType === 1 &&
			RAW.has(n.parentNode.localName) ? n.data :
			escapeText(n.data, false));
		return;
	case 4:
		out.push("<![CDATA[", n.data, "]]>");
		return;
	case 7:
		out.push("<?", n.nodeName, " ", n.data, "?>");
		return;
	case 8:
		out.push("<!--", n.data, "-->");
		return;
	case 10:
		out.push("<!DOCTYPE ", n.name, n.publicId ? ' PUBLIC "' +
			n.publicId + '"' : n.systemId ? " SYSTEM" : "",
			n.systemId ? ' "' + n.systemId + '"' : "", ">");
		return;
	default:
		serializeChildren(n, xml, out);
	}
}

/** Write what is in a node as markup, with the shadow roots asked for. */
function shadowHTML(n, options) {
	const { serializableShadowRoots = false, shadowRoots = [] } =
		options ?? {};
	const out = [], before = shadowsShown;
	shadowsShown = { all: !!serializableShadowRoots,
		some: [...shadowRoots] };
	try {
		if (n.nodeType === 1)
			serializeShadow(n, out);
		serializeChildren(n, !isHTML(n.ownerDocument), out);
	} finally {
		shadowsShown = before;
	}
	return out.join("");
}
let shadowsShown = null;

/** Write the shadow root of an element as a template, if it was asked for. */
function serializeShadow(e, out) {
	const root = $.shadow(e);
	if (root === null || !(shadowsShown.some.includes(root) ||
			(shadowsShown.all && root.serializable)))
		return;
	out.push('<template shadowrootmode="', root.mode, '"',
		root.delegatesFocus ? ' shadowrootdelegatesfocus=""' : "",
		root.serializable ? ' shadowrootserializable=""' : "",
		root.clonable ? ' shadowrootclonable=""' : "",
		$.data(root).manual ? ' shadowrootslotassignment="manual"' : "",
		">");
	serializeChildren(root, false, out);
	out.push("</template>");
}

/** Write the children of a node as markup. */
function serializeChildren(n, xml, out) {
	if (n.nodeType === 1 && n.localName === "template" &&
			$.data(n).content)
		n = $.data(n).content;
	for (let c = n.firstChild; c !== null; c = c.nextSibling)
		serialize(c, xml, out);
}

/** Parse markup for a place in a tree. */
function parseFragment(context, markup) {
	const f = create(documentOf(context), "f");
	markup = String(markup);
	$.setHTML(f, markup, context);
	if (/<template/i.test(markup))
		settleTemplates(f);
	return f;
}

class Element extends Node {
	get id() { return this.getAttribute("id") || ""; }
	set id(v) { this.setAttribute("id", v); }
	get className() { return this.getAttribute("class") || ""; }
	set className(v) { this.setAttribute("class", v); }
	get slot() { return this.getAttribute("slot") || ""; }
	set slot(v) { this.setAttribute("slot", v); }
	get classList() {
		const d = $.data(this);
		return d.classList || (d.classList = new DOMTokenList(this,
			"class"));
	}
	set classList(v) { this.className = v; }
	get attributes() {
		const d = $.data(this);
		return d.map || (d.map = liveList(NamedNodeMap, () =>
			$.attributes(this).map(a => own(a, this)), this));
	}
	getAttributeNames() { return $.attributes(this).map(a => a.name); }
	hasAttributes() { return $.attributes(this).length > 0; }
	getAttributeNS(ns, name) {
		const a = this.getAttributeNodeNS(ns, name);
		return a === null ? null : a.value;
	}
	hasAttributeNS(ns, name) {
		return this.getAttributeNodeNS(ns, name) !== null;
	}
	setAttributeNS(ns, name, value) {
		checkName(ns, name);
		if (!ns)
			$.setAttributeNS(this, "", name, String(value));
		else
			$.setAttributeNS(this, ns, name, String(value));
	}
	removeAttributeNS(ns, name) {
		const a = this.getAttributeNodeNS(ns, name);
		if (a !== null)
			$.setAttributeNS(this, ns || "", a.localName, null);
	}
	toggleAttribute(name, force) {
		const has = this.hasAttribute(name);
		if (has && force !== true) {
			this.removeAttribute(name);
			return false;
		}
		if (!has && (force === undefined || force))
			this.setAttribute(name, "");
		return has || force === undefined || !!force;
	}
	getAttributeNode(name) {
		name = String(name);
		if (this.namespaceURI === HTML_NS)
			name = name.toLowerCase();
		const a = $.attributes(this).find(x => x.name === name);
		return a ? own(a, this) : null;
	}
	getAttributeNodeNS(ns, name) {
		ns = ns || null;
		for (const a of $.attributes(this))
			if (a.localName === name && own(a, this)
					.namespaceURI === ns)
				return a;
		return null;
	}
	setAttributeNode(attr) {
		const owner = attr.ownerElement;
		if (owner !== null && owner !== this &&
				owner.getAttributeNode(attr.name) === attr)
			throw domError(10);
		const old = this.getAttributeNode(attr.name);
		this.setAttribute(attr.name, attr.value);
		$.data(attr).owner = this;
		return old;
	}
	setAttributeNodeNS(attr) { return this.setAttributeNode(attr); }
	removeAttributeNode(attr) {
		if (this.getAttributeNode(attr.name) === null)
			throw domError(8);
		this.removeAttribute(attr.name);
		return attr;
	}
	webkitMatchesSelector(selector) { return this.matches(selector); }
	mozMatchesSelector(selector) { return this.matches(selector); }
	get innerHTML() {
		const out = [];
		serializeChildren(this, !isHTML(this.ownerDocument), out);
		return out.join("");
	}
	set innerHTML(v) {
		v = v === null ? "" : String(v);
		const to = this.localName === "template" &&
			this.namespaceURI === HTML_NS ? this.content : this;
		if (to !== this) {
			const f = parseFragment(this, v);
			while (to.firstChild !== null)
				to.removeChild(to.firstChild);
			to.appendChild(f);
		} else {
			$.setHTML(this, v);
			if (/<template/i.test(v))
				settleTemplates(this);
		}
	}
	get outerHTML() {
		const out = [];
		serialize(this, !isHTML(this.ownerDocument), out);
		return out.join("");
	}
	set outerHTML(v) {
		const parent = this.parentNode;
		if (parent === null)
			return;
		parent.replaceChild(parseFragment(parent, v), this);
	}
	setHTMLUnsafe(v) {
		this.innerHTML = v;
		declaredShadows(this);
	}
	getHTML(options) { return shadowHTML(this, options); }
	insertAdjacentHTML(where, markup) {
		const inside = /^(afterbegin|beforeend)$/i.test(where);
		this.insertAdjacent(where, parseFragment(inside ? this :
			this.parentNode || this, markup));
	}
	insertAdjacentText(where, text) {
		this.insertAdjacent(where, create(this.ownerDocument, "t",
			null, String(text)));
	}
	insertAdjacentElement(where, element) {
		return this.insertAdjacent(where, element);
	}
	get clientWidth() { return clientSize(this)[0]; }
	get clientHeight() { return clientSize(this)[1]; }
	get clientLeft() { const r = $.rect(this); return r ? r[7] : 0; }
	get clientTop() { const r = $.rect(this); return r ? r[4] : 0; }
	get scrollWidth() {
		const r = $.rect(this);
		return r === null ? 0 : isRoot(this) ? Math.max(
			$.windowSize(true)[4], clientSize(this)[0]) : r[12];
	}
	get scrollHeight() {
		const r = $.rect(this);
		return r === null ? 0 : isRoot(this) ? Math.max(
			$.windowSize(true)[5], clientSize(this)[1]) : r[13];
	}
	get scrollLeft() { return scrollOf(this)[0]; }
	set scrollLeft(v) { this.scrollTo(v, this.scrollTop); }
	get scrollTop() { return scrollOf(this)[1]; }
	set scrollTop(v) { this.scrollTo(this.scrollLeft, v); }
	scrollTo(x, y) {
		const to = scrollArgs(x, y, scrollOf(this));
		scrollWith(isRoot(this) ? null : this, to[0], to[1], x);
	}
	scroll(x, y) { this.scrollTo(x, y); }
	scrollBy(x, y) {
		const at = scrollOf(this);
		const by = scrollArgs(x, y, [0, 0]);
		scrollWith(isRoot(this) ? null : this, at[0] + by[0],
			at[1] + by[1], x);
	}
	scrollIntoView(o) {
		const how = o === false ? { block: "end" } :
			typeof o === "object" && o !== null ? o : {};
		const block = how.block === undefined ? "start" : how.block;
		const inline = how.inline === undefined ? "nearest" :
			how.inline;
		for (const v of [block, inline])
			if (!/^(start|center|end|nearest)$/.test(v))
				throw new TypeError(v + " is not a position");
		if ($.rect(this) !== null)
			showInScrollers(this, block, inline,
				how.container === "nearest", how);
	}
	getBoundingClientRect() {
		const r = $.bounds(this) ?? svgBounds(this);
		return r === null ? new DOMRect(0, 0, 0, 0) :
			new DOMRect(r[0], r[1], r[2], r[3]);
	}
	getClientRects() {
		const r = $.parts(this), list = [];
		for (let i = 0; i < r.length; i += 4)
			list.push(new DOMRect(r[i], r[i + 1], r[i + 2],
				r[i + 3]));
		return fixedList(DOMRectList, list);
	}
	checkVisibility(options) {
		const o = options || {};
		if ($.rect(this) === null || $.skipped(this))
			return false;
		if ((o.visibilityProperty || o.checkVisibilityCSS) &&
				window.getComputedStyle(this).visibility !==
				"visible")
			return false;
		if (o.opacityProperty || o.checkOpacity)
			for (let e = this; e !== null; e = flatParent(e))
				if (+window.getComputedStyle(e).opacity === 0)
					return false;
		return true;
	}
	computedStyleMap() { throw domError(9); }
	attachShadow(init) {
		const old = $.shadow(this);
		if (old !== null && $.data(old).declared && init &&
				$.data(old).mode === init.mode) {
			$.data(old).declared = false;
			old.replaceChildren();
			return old;
		}
		return makeShadow(this, init);
	}
	get shadowRoot() {
		const root = $.shadow(this);
		return root !== null && $.data(root).mode === "open" ? root :
			null;
	}
	get assignedSlot() { return openSlot(this); }
	get slot() { return this.getAttribute("slot") || ""; }
	set slot(v) { this.setAttribute("slot", v); }
	get part() {
		const d = $.data(this);
		return d.part || (d.part = new DOMTokenList(this, "part"));
	}
	set part(v) { this.setAttribute("part", v); }
	setPointerCapture() {}
	releasePointerCapture() {}
	hasPointerCapture() { return false; }
	requestFullscreen() { return Promise.reject(domError(9)); }
}
$.members(Element.prototype, "p");
$.members(Element.prototype, "e");
extend(Element, PARENT);
extend(Element, SEARCH);
extend(Element, CHILD);
hide(Element.prototype, "insertAdjacent", function (where, node) {
	switch (String(where).toLowerCase()) {
	case "beforebegin":
		if (this.parentNode === null)
			return null;
		return this.parentNode.insertBefore(node, this);
	case "afterbegin":
		return this.insertBefore(node, this.firstChild);
	case "beforeend":
		return this.appendChild(node);
	case "afterend":
		if (this.parentNode === null)
			return null;
		return this.parentNode.insertBefore(node, this.nextSibling);
	}
	throw domError(12);
});

/** Note the element of an attribute node. */
function own(attr, element) {
	$.data(attr).owner = element;
	return attr;
}

/** Check a qualified name and its namespace. */
function checkName(ns, name) {
	name = String(name);
	if (!/^[A-Za-z_:\u0080-\uffff][^\s\/>=\0"'<&,;(){}\[\]!?*%$#@^+~`|\\]*$/
			.test(name))
		throw domError(5);
	const at = name.indexOf(":");
	if (at === 0 || at === name.length - 1 ||
			(at > 0 && name.indexOf(":", at + 1) > 0))
		throw domError(14);
	const prefix = at < 0 ? null : name.slice(0, at);
	if ((prefix !== null && !ns) || (prefix === "xml" && ns !== XML_NS) ||
			((prefix === "xmlns" || name === "xmlns") !==
			(ns === XMLNS_NS)))
		throw domError(14);
}

/** Tell if an element scrolls the window. */
function isRoot(e) {
	const doc = e.ownerDocument;
	return e === doc.documentElement || (e === doc.body &&
		$.page("quirks"));
}

/** Get the size inside the borders. */
function clientSize(e) {
	if (e.localName === "table") {
		const t = $.rect(e);
		return t === null ? [0, 0] : [t[2], t[3]];
	}
	if (isRoot(e)) {
		return $.windowSize(true).slice(0, 2);
	}
	const r = $.rect(e);
	return r === null ? [0, 0] : [r[2] - r[5] - r[7] - r[22],
		r[3] - r[4] - r[6] - r[23]];
}

/** Get how far an element is scrolled. */
function scrollOf(e) {
	if (isRoot(e)) {
		const s = $.windowSize(true);
		return [s[2], s[3]];
	}
	const r = $.rect(e);
	return r === null ? [0, 0] : [r[14], r[15]];
}

/** Smooth scrolls that are running, by element or null for the window */
const moving = new Map();

/** Go on with the smooth scrolls. */
function moveOn() {
	for (const [e, m] of moving) {
		const t = Math.min(1, (performance.now() - m.start) / 200);
		const part = t * t * (3 - 2 * t);
		$.scrollTo(e, m.from[0] + (m.to[0] - m.from[0]) * part,
			m.from[1] + (m.to[1] - m.from[1]) * part);
		if (t === 1)
			moving.delete(e);
	}
	if (moving.size > 0)
		requestAnimationFrame(moveOn);
}

/**
 * Scroll an element, or the window for null, at once or smoothly.
 * The options of the caller come before the style of the element.
 */
function scrollWith(e, x, y, options) {
	const how = typeof options === "object" && options !== null &&
		options.behavior !== undefined ? String(options.behavior) :
		"auto";
	if (!/^(auto|instant|smooth)$/.test(how))
		throw new TypeError(how + " is not a scroll behavior");
	const from = scrollOf(e ?? document.documentElement);
	moving.delete(e);
	if (how === "instant" || (how === "auto" && getComputedStyle(e ??
			document.documentElement).scrollBehavior !==
			"smooth") || (from[0] === x && from[1] === y)) {
		$.scrollTo(e, x, y);
		return;
	}
	moving.set(e, { from, to: [x, y], start: performance.now() });
	if (moving.size === 1)
		requestAnimationFrame(moveOn);
}

/** Get the view of a scroller without its scroll-padding. */
function paddedView(e, view) {
	const style = getComputedStyle(e);
	const inside = (side, size) => {
		const v = style.getPropertyValue("scroll-padding-" + side);
		const n = parseFloat(v) || 0;
		return v.endsWith("%") ? n * size / 100 : n;
	};
	const w = view[2] - view[0], h = view[3] - view[1];
	return [view[0] + inside("left", w), view[1] + inside("top", h),
		view[2] - inside("right", w), view[3] - inside("bottom", h)];
}

/** Get how far to scroll one direction to show a range in a view. */
function scrollDistance(from, to, start, end, where) {
	if (where === "start")
		return from - start;
	if (where === "end")
		return to - end;
	if (where === "center")
		return (from + to - start - end) / 2;
	if (from < start && to > end || from >= start && to <= end)
		return 0;
	return from < start === to - from <= end - start ? from - start :
		to - end;
}

/** Turn places along the lines and across them into those on x and y. */
function placesOnWindow(style, block, inline) {
	const mode = style.writingMode, rtl = style.direction === "rtl";
	const turn = (where, back) => !back ? where : where === "start" ?
		"end" : where === "end" ? "start" : where;
	if (mode === undefined || mode === "" || mode === "horizontal-tb")
		return [turn(inline, rtl), block];
	return [turn(block, mode.endsWith("-rl")),
		turn(inline, rtl !== (mode === "sideways-lr"))];
}

/** Scroll everything around an element, so that it can be seen. */
function showInScrollers(e, block, inline, once, how) {
	const style = getComputedStyle(e);
	const number = v => parseFloat(v) || 0;
	const margin = ["left", "top", "right", "bottom"].map(side =>
		number(style.getPropertyValue("scroll-margin-" + side)));
	let position = style.position;
	const places = placesOnWindow(style, block, inline);
	const move = (view, scroll) => {
		const r = $.bounds(e);
		scroll(Math.round(scrollDistance(r[0] - margin[0], r[0] + r[2] +
			margin[2], view[0], view[2], places[0])),
			Math.round(scrollDistance(r[1] - margin[1], r[1] + r[3] +
			margin[3], view[1], view[3], places[1])));
	};
	for (let p = e.parentElement; p !== null && !isRoot(p) && position !==
			"fixed"; p = p.parentElement) {
		const own = getComputedStyle(p);
		if (position === "absolute" && own.position === "static" &&
				own.transform === "none")
			continue;
		position = own.position;
		const r = $.rect(p), size = r === null ? [0, 0] : clientSize(p);
		if (r === null || r[12] <= size[0] && r[13] <= size[1] ||
				!/auto|scroll|hidden/.test(own.overflow))
			continue;
		const x = r[0] + r[7], y = r[1] + r[4];
		const at = scrollOf(p);
		move(paddedView(p, [x, y, x + size[0], y + size[1]]),
			(dx, dy) => {
				if (dx || dy)
					scrollWith(p, at[0] + dx, at[1] + dy,
						how);
			});
		if (once)
			return;
	}
	if (position === "fixed")
		return;
	const size = $.windowSize(true);
	move(paddedView(document.documentElement, [0, 0, size[0], size[1]]),
		(dx, dy) => {
			if (dx || dy)
				scrollWith(null, size[2] + dx, size[3] + dy,
					how);
		});
	const frame = window.frameElement;
	if (frame && !once)
		window.parent.Element.prototype.scrollIntoView.call(frame,
			{ block: "nearest", inline: "nearest" });
}

/** Read the arguments of a scroll function. */
function scrollArgs(x, y, now) {
	if (typeof x === "object" && x !== null)
		return [x.left === undefined ? now[0] : x.left,
			x.top === undefined ? now[1] : x.top];
	return [+x || 0, +y || 0];
}

class DOMRectReadOnly {
	constructor(x = 0, y = 0, width = 0, height = 0) {
		this.x = x;
		this.y = y;
		this.width = width;
		this.height = height;
	}
	get left() { return Math.min(this.x, this.x + this.width); }
	get top() { return Math.min(this.y, this.y + this.height); }
	get right() { return Math.max(this.x, this.x + this.width); }
	get bottom() { return Math.max(this.y, this.y + this.height); }
	toJSON() {
		const { x, y, width, height, top, right, bottom, left } = this;
		return { x, y, width, height, top, right, bottom, left };
	}
	static fromRect(r = {}) {
		return new this(r.x, r.y, r.width, r.height);
	}
}
class DOMRect extends DOMRectReadOnly {}

class DOMRectList {
	item(i) { return this[i >>> 0] || null; }
}
hide(DOMRectList.prototype, Symbol.iterator, Array.prototype[Symbol.iterator]);

/** Add properties that show an attribute. */
function reflect(Class, kind, names) {
	for (const entry of names.split(" ")) {
		const [name, attribute = name.toLowerCase()] = entry.split(":");
		const d = { enumerable: true, configurable: true };
		if (kind === "text") {
			d.get = function () {
				const v = this.getAttribute(attribute);
				return v === null ? "" : v;
			};
			d.set = function (v) { this.setAttribute(attribute, v); };
		} else if (kind === "flag") {
			d.get = function () {
				return this.hasAttribute(attribute);
			};
			d.set = function (v) {
				if (v)
					this.setAttribute(attribute, "");
				else
					this.removeAttribute(attribute);
			};
		} else if (kind === "url") {
			d.get = function () {
				const v = this.getAttribute(attribute);
				if (v === null)
					return "";
				const url = $.page("join", v.trim(),
					documentOf(this).baseURI);
				return url === null ? v : url;
			};
			d.set = function (v) { this.setAttribute(attribute, v); };
		} else {
			const missing = kind === "count" ? 0 : +kind;
			d.get = function () {
				const v = parseInt(this.getAttribute(
					attribute), 10);
				return Number.isNaN(v) || (v < 0 && missing >=
					0) ? missing : v;
			};
			d.set = function (v) {
				v = v | 0;
				if (v < 0 && kind === "-1")
					throw domError(1);
				this.setAttribute(attribute, v);
			};
		}
		Object.defineProperty(Class.prototype, name, d);
	}
}

const FOCUSABLE = new Set(["input", "select", "textarea", "button",
	"iframe"]);
const upgrading = [];

class HTMLElement extends Element {
	constructor() {
		const definition = customByClass.get(new.target);
		if (definition === undefined)
			illegal();
		return customConstruct(definition, new.target);
	}
	get style() { return styleOf(this); }
	set style(v) { styleOf(this).cssText = v; }
	get dataset() {
		const d = $.data(this);
		return d.dataset || (d.dataset = new Proxy(
			Object.create(DOMStringMap.prototype),
			datasetHandler(this)));
	}
	get innerText() {
		if ($.rect(this) === null)
			return this.textContent;
		if (window.getComputedStyle(this).contentVisibility ===
				"hidden" || $.skipped(this))
			return "";
		return renderedText(this).replace(/^\n+|\n+$/g, "");
	}
	set innerText(v) {
		const f = create(this.ownerDocument, "f");
		String(v).split(/\r\n|\n|\r/).forEach((line, i) => {
			if (i > 0)
				f.appendChild(this.ownerDocument
					.createElement("br"));
			if (line !== "")
				f.appendChild(create(this.ownerDocument, "t",
					null, line));
		});
		this.replaceChildren(f);
	}
	get outerText() { return this.innerText; }
	get hidden() { return this.hasAttribute("hidden"); }
	set hidden(v) { this.toggleAttribute("hidden", !!v); }
	get tabIndex() {
		const v = parseInt(this.getAttribute("tabindex"), 10);
		return Number.isNaN(v) ? isFocusable(this) ? 0 : -1 : v;
	}
	set tabIndex(v) { this.setAttribute("tabindex", v | 0); }
	get contentEditable() {
		return this.getAttribute("contenteditable") === null ?
			"inherit" : this.getAttribute("contenteditable") ||
			"true";
	}
	set contentEditable(v) { this.setAttribute("contenteditable", v); }
	get isContentEditable() { return editHost(this) !== null; }
	get draggable() { return this.getAttribute("draggable") === "true"; }
	set draggable(v) { this.setAttribute("draggable", !!v); }
	get offsetParent() { return offsetParent(this); }
	get offsetWidth() { const r = $.rect(this); return r ? r[2] : 0; }
	get offsetHeight() { const r = $.rect(this); return r ? r[3] : 0; }
	get offsetLeft() { return offsetFrom(this, 0, 7); }
	get offsetTop() { return offsetFrom(this, 1, 4); }
	click() {
		if (this.disabled)
			return;
		clickElement(this, new MouseEvent("click", { bubbles: true,
			cancelable: true, composed: true, view: window }));
	}
	focus() { moveFocus(this); }
	blur() {
		if (documentOf(this).activeElement === this)
			moveFocus(null);
	}
	attachInternals() { return { setFormValue() {}, states: new Set() }; }
	get popover() { return popoverKind(this); }
	set popover(v) {
		if (v === null || v === undefined)
			this.removeAttribute("popover");
		else
			this.setAttribute("popover", v);
	}
	showPopover(options) { showPopover(this, options?.source ?? null); }
	hidePopover() {
		if (popoverKind(this) === null)
			throw domError(9);
		hidePopover(this, true);
	}
	togglePopover(options) {
		const open = popovers.includes(this);
		const want = (typeof options === "object" ? options?.force :
			options) ?? !open;
		if (want && !open)
			showPopover(this, options?.source ?? null);
		else if (!want && open)
			hidePopover(this, true);
		else if (popoverKind(this) === null)
			throw domError(9);
		return popovers.includes(this);
	}
}
reflect(HTMLElement, "text", "title lang dir accessKey nonce inputMode " +
	"enterKeyHint");
reflect(HTMLElement, "flag", "inert autofocus");
defineHandlers(HTMLElement.prototype, HANDLERS);

/* Top layer: open popovers and modal dialogs */

const STATE_POPOVER = 8, STATE_MODAL = 16, STATE_ORDER = 256;
const popovers = [], modals = [];
let topPlace = 0;

/** Put an element above everything else, or take it away from there. */
function setTop(e, state, on) {
	$.setState(e, on ? state + ++topPlace * STATE_ORDER : 0x7ffffff8, on);
}

/** Get the kind of a popover: auto, hint, manual, or null if it is none. */
function popoverKind(e) {
	const v = e.getAttribute("popover");
	if (v === null)
		return null;
	return v === "" ? "auto" : /^(auto|hint)$/i.test(v) ? v.toLowerCase() :
		"manual";
}

/** Tell if a node is in a popover, or in one that was opened from it. */
function isInPopover(node, e) {
	for (let n = node; n; n = n.parentNode ?? $.host(n)) {
		if (n === e)
			return true;
		if (popovers.includes(n)) {
			const source = $.data(n).popoverSource;
			if (source && isInPopover(source, e))
				return true;
		}
	}
	return false;
}

/** Send a toggle event soon, one for all changes until then. */
function tellToggle(e, oldState, newState) {
	const data = $.data(e);
	const waits = data.toggleStates;
	data.toggleStates = [waits ? waits[0] : oldState, newState];
	if (waits)
		return;
	addTimer(() => {
		const [from, to] = data.toggleStates;
		data.toggleStates = null;
		fire(e, "toggle", { oldState: from, newState: to },
			ToggleEvent);
	}, 0, [], false);
}

/** Close the popovers that close by themselves and do not hold a node. */
function closePopovers(node) {
	for (const e of [...popovers].reverse())
		if (popoverKind(e) !== "manual" && (node === null ||
				!isInPopover(node, e)))
			hidePopover(e, false);
}

function showPopover(e, source) {
	const kind = popoverKind(e);
	if (kind === null)
		throw domError(9);
	if (popovers.includes(e))
		return;
	if (!e.isConnected)
		throw domError(11);
	if (!fire(e, "beforetoggle", { cancelable: true, oldState: "closed",
			newState: "open" }, ToggleEvent) || !e.isConnected ||
			popovers.includes(e) || popoverKind(e) !== kind)
		return;
	$.data(e).popoverSource = source;
	if (kind === "auto")
		closePopovers(source ?? e);
	const doc = documentOf(e);
	$.data(e).popoverFocus = kind === "manual" ? null : doc.activeElement;
	popovers.push(e);
	setTop(e, STATE_POPOVER, true);
	const first = e.autofocus ? e : e.querySelector("[autofocus]");
	if (first !== null)
		moveFocus(first);
	tellToggle(e, "closed", "open");
}

function hidePopover(e, focus) {
	if (!popovers.includes(e))
		return;
	for (const other of [...popovers].reverse())
		if (other !== e && popoverKind(other) !== "manual" &&
				isInPopover(other, e))
			hidePopover(other, focus);
	fire(e, "beforetoggle", { oldState: "open", newState: "closed" },
		ToggleEvent);
	const i = popovers.indexOf(e);
	if (i < 0)
		return;
	popovers.splice(i, 1);
	setTop(e, STATE_POPOVER, false);
	const before = $.data(e).popoverFocus;
	$.data(e).popoverFocus = null;
	if (focus && before && before.isConnected &&
			e.contains(documentOf(e).activeElement))
		moveFocus(before);
	tellToggle(e, "open", "closed");
}

/** Do what a button with the attribute popovertarget does. */
function usePopoverButton(button) {
	const id = button.getAttribute("popovertarget");
	const e = id ? button.getRootNode().getElementById?.(id) : null;
	if (!e || popoverKind(e) === null)
		return false;
	const action = (button.getAttribute("popovertargetaction") ?? "")
		.toLowerCase();
	const open = popovers.includes(e);
	if (open && action !== "show")
		hidePopover(e, true);
	else if (!open && action !== "hide")
		showPopover(e, button);
	return true;
}

/** Close the last popover or modal dialog. Returns false if none is open. */
function closeTop() {
	const e = popovers.findLast(p => popoverKind(p) !== "manual");
	if (e !== undefined) {
		hidePopover(e, true);
		return true;
	}
	const dialog = modals.at(-1);
	if (dialog === undefined)
		return false;
	if (fire(dialog, "cancel", { cancelable: true }))
		dialog.close();
	return true;
}

/** Forget popovers and dialogs that are no longer in the page. */
function checkTop() {
	for (const e of [...popovers])
		if (!e.isConnected || popoverKind(e) === null) {
			popovers.splice(popovers.indexOf(e), 1);
			setTop(e, STATE_POPOVER, false);
		}
	for (const e of [...modals])
		if (!e.isConnected || !e.open) {
			modals.splice(modals.indexOf(e), 1);
			setTop(e, STATE_MODAL, false);
		}
}

/** Tell if an element can have the focus. */
function isFocusable(e) {
	return !e.disabled && (FOCUSABLE.has(e.localName) ||
		((e.localName === "a" || e.localName === "area") &&
		e.hasAttribute("href")) || e.hasAttribute("tabindex") ||
		editHost(e) === e);
}

/** Tell if an element is drawn, so that it can take the focus. */
function isDrawn(e) {
	return e.localName === "area" || $.rect(e) !== null &&
		!$.skipped(e) && window.getComputedStyle(e).visibility ===
		"visible";
}

/** Get the element around an element, through shadow roots and slots. */
function flatParent(e) {
	const p = $.slot(e) || e.parentNode;
	return p === null || p.nodeType === 1 ? p : p.host || null;
}

/** Find the element that offsets count from. */
function offsetParent(e) {
	const doc = e.ownerDocument;
	if (e === doc.body || e === doc.documentElement ||
			$.rect(e) === null)
		return null;
	return $.offsetParent(e, doc.body);
}

/** Get the distance to the offset parent. */
function offsetFrom(e, axis, border) {
	const r = $.rect(e);
	if (r === null)
		return 0;
	const parent = offsetParent(e);
	const at = r[axis] - r[16 + axis];
	if (parent === null || parent === e.ownerDocument.body)
		return at + $.windowSize()[2 + axis];
	const p = $.rect(parent);
	return p === null ? at : at - p[axis] - p[border] + p[14 + axis];
}

/** Get text the way it is shown. */
function renderedText(e) {
	let out = "";
	for (let n = e.firstChild; n !== null; n = n.nextSibling) {
		if (n.nodeType === 3) {
			out += n.data.replace(/[ \t\r\n]+/g, " ");
		} else if (n.nodeType === 1) {
			const name = n.localName;
			if (name === "br") {
				out += "\n";
				continue;
			}
			if (/^(script|style|template|noscript)$/.test(name) ||
					$.rect(n) === null)
				continue;
			const display = window.getComputedStyle(n).display;
			const text = window.getComputedStyle(n)
				.contentVisibility === "hidden" ? "" :
				renderedText(n);
			out += /^(block|flex|grid|list-item|table)$/
				.test(display) ? "\n" + text.trim() + "\n" :
				display === "table-row" ? text + "\n" :
				display === "table-cell" ? text + "\t" : text;
		}
	}
	return out.replace(/\n{3,}/g, "\n\n").replace(/ ?\n ?/g, "\n");
}

class DOMStringMap {}

/** Map the properties of "dataset" to attributes. */
function datasetHandler(element) {
	const toName = p => "data-" + p.replace(/[A-Z]/g,
		c => "-" + c.toLowerCase());
	const names = () => $.attributes(element).map(a => a.name)
		.filter(n => n.startsWith("data-"))
		.map(n => n.slice(5).replace(/-([a-z])/g,
			(_, c) => c.toUpperCase()));
	return {
		get(target, name) {
			if (typeof name !== "string")
				return Reflect.get(target, name);
			const v = element.getAttribute(toName(name));
			return v === null ? target[name] : v;
		},
		set(target, name, value) {
			element.setAttribute(toName(String(name)), value);
			return true;
		},
		has(target, name) {
			return typeof name === "string" &&
				element.hasAttribute(toName(name));
		},
		deleteProperty(target, name) {
			element.removeAttribute(toName(String(name)));
			return true;
		},
		ownKeys: names,
		getOwnPropertyDescriptor(target, name) {
			const value = typeof name === "string" ?
				element.getAttribute(toName(name)) : null;
			return value === null ? undefined : { value,
				writable: true, enumerable: true,
				configurable: true };
		}
	};
}

/* Custom elements */

const customByName = new Map();
const customByClass = new Map();
const customWaiting = new Map();
let customWatch = false;

/** Make the element for "new" of a custom class, or upgrade one. */
function customConstruct(definition, Class) {
	const top = upgrading[upgrading.length - 1];
	if (top && top.definition === definition && top.element !== null) {
		const element = top.element;
		top.element = null;
		Object.setPrototypeOf(element, Class.prototype);
		return element;
	}
	const element = create(document, "e", HTML_NS, definition.base ||
		definition.name);
	Object.setPrototypeOf(element, Class.prototype);
	$.data(element).custom = definition;
	$.setState(element, 2, true);
	return element;
}

/** Find the custom element definition for an element. */
function customFor(e) {
	return customByName.get(e.localName) ||
		(e.hasAttribute("is") && customByName.get(
		e.getAttribute("is"))) || undefined;
}

/** Turn a plain element into a custom one. */
function upgrade(e) {
	const definition = e.namespaceURI === HTML_NS && customFor(e);
	if (!definition || $.data(e).custom)
		return;
	$.data(e).custom = definition;
	$.setState(e, 2, true);
	upgrading.push({ definition, element: e });
	try {
		new definition.Class();
	} catch (error) {
		reportError(error);
	} finally {
		upgrading.pop();
	}
	for (const name of definition.observed)
		if (e.hasAttribute(name))
			customCall(e, "attributeChangedCallback", name, null,
				e.getAttribute(name), null);
	if (e.isConnected)
		customCall(e, "connectedCallback");
}

/** Get the elements below a node, also those in shadow roots. */
function allElements(root) {
	const list = $.byTag(root, "*");
	if (!shadowUsed)
		return list;
	const inside = e => {
		const shadow = $.shadow(e);
		return shadow === null ? [] : allElements(shadow);
	};
	return [...(root.nodeType === 1 ? inside(root) : []),
		...[...list].flatMap(e => [e, ...inside(e)])];
}

/** Upgrade all elements of a tree. */
function upgradeTree(root) {
	if (root.nodeType === 1)
		upgrade(root);
	if (root.nodeType === 1 || root.nodeType === 9 || root.nodeType === 11)
		for (const e of allElements(root))
			upgrade(e);
}

/** Call a function of a custom element. */
function customCall(e, name, ...args) {
	if (typeof e[name] !== "function")
		return;
	try {
		e[name](...args);
	} catch (error) {
		reportError(error);
	}
}

class CustomElementRegistry {
	define(name, Class, options) {
		name = String(name);
		if (typeof Class !== "function")
			throw new TypeError("Not a constructor");
		if (!/^[a-z][^A-Z]*-/.test(name))
			throw domError(12);
		if (customByName.has(name) || customByClass.has(Class))
			throw domError(9);
		const definition = { name, Class, base: options &&
			options.extends, observed: Class.observedAttributes ?
			[...Class.observedAttributes] : [], shadowless:
			[...Class.disabledFeatures ?? []].includes("shadow") };
		customByName.set(name, definition);
		customByClass.set(Class, definition);
		customWatch = true;
		updateWatch();
		upgradeTree(document);
		const waiting = customWaiting.get(name);
		if (waiting) {
			customWaiting.delete(name);
			waiting.resolve(Class);
		}
	}
	get(name) {
		const d = customByName.get(name);
		return d && d.Class;
	}
	getName(Class) {
		const d = customByClass.get(Class);
		return d ? d.name : null;
	}
	whenDefined(name) {
		const d = customByName.get(name);
		if (d)
			return Promise.resolve(d.Class);
		if (!customWaiting.has(name)) {
			const w = {};
			w.promise = new Promise(r => { w.resolve = r; });
			customWaiting.set(name, w);
		}
		return customWaiting.get(name).promise;
	}
	upgrade(root) { upgradeTree(root); }
}

/* Documents */

/** Mark a document as XML. */
function makeXML(doc, type) {
	$.setXML(doc);
	$.data(doc).xml = true;
	$.data(doc).type = type || "application/xml";
	return doc;
}

class DOMImplementation {
	hasFeature() { return true; }
	createDocumentType(name, publicId, systemId) {
		if (/^[^A-Za-z_:\u0080-\uffff]|[\s>]/.test(name) || name === "")
			throw domError(5);
		if (/^:|:$|:.*:/.test(name))
			throw domError(14);
		return $.newDocument(String(name), String(publicId),
			String(systemId));
	}
	createDocument(ns, name, doctype = null) {
		let root = null;
		if (name !== null && name !== "")
			checkName(ns || null, name);
		const doc = makeXML($.newDocument(), ns === HTML_NS ?
			"application/xhtml+xml" : ns === SVG_NS ?
			"image/svg+xml" : "application/xml");
		if (doctype !== null)
			doc.appendChild(doctype);
		if (name !== null && name !== "") {
			root = doc.createElementNS(ns, name);
			doc.appendChild(root);
		}
		return doc;
	}
	createHTMLDocument(title) {
		const doc = $.newDocument();
		doc.appendChild(this.createDocumentType("html", "", ""));
		const html = doc.appendChild(doc.createElement("html"));
		const head = html.appendChild(doc.createElement("head"));
		if (title !== undefined)
			head.appendChild(doc.createElement("title"))
				.textContent = String(title);
		html.appendChild(doc.createElement("body"));
		return doc;
	}
}

/** Wait until the page is read and its fonts have arrived. */
function fontsReady(doc) {
	return new Promise(resolve => {
		const look = () => {
			if (doc.readyState === "loading" || doc.fonts.status ===
					"loading")
				window.setTimeout(look, 10);
			else
				resolve();
		};
		Promise.resolve().then(look);
	});
}

/** Get the elements that are seen at a point, from the top one down. */
function hitElements(args, limit, from = document) {
	if (args.length < 2)
		throw new TypeError("2 arguments are required");
	const x = Number(args[0]), y = Number(args[1]);
	if (!Number.isFinite(x) || !Number.isFinite(y))
		throw new TypeError("The point is not a number");
	const size = $.windowSize(true);
	const root = document.documentElement;
	if (x < 0 || y < 0 || x > size[0] || y > size[1])
		return [];
	const list = $.hits(x, y, limit);
	if (shadowUsed)
		return [...new Set(list.map(e => retarget(e, from)))].filter(
			e => e.getRootNode() === from);
	if (root !== null && list.length < limit && !list.includes(root))
		list.push(root);
	return list;
}

class Document extends Node {
	constructor() { return makeXML($.newDocument()); }
	get implementation() {
		const d = $.data(this);
		return d.implementation || (d.implementation =
			Object.create(DOMImplementation.prototype));
	}
	get defaultView() { return this === document && !closed ? window :
		null; }
	get documentElement() { return this.firstElementChild; }
	get doctype() {
		for (let n = this.firstChild; n !== null; n = n.nextSibling)
			if (n.nodeType === 10)
				return n;
		return null;
	}
	get head() { return htmlChild(this, "head"); }
	get body() {
		return htmlChild(this, "body") || htmlChild(this, "frameset");
	}
	set body(v) {
		const old = this.body;
		if (!$.isNode(v) || !/^(body|frameset)$/.test(v.localName))
			throw domError(3);
		if (old !== null)
			old.replaceWith(v);
		else if (this.documentElement !== null)
			this.documentElement.appendChild(v);
		else
			throw domError(3);
	}
	get title() {
		const t = $.byTag(this, "title")[0];
		return t ? t.textContent.replace(/[ \t\r\n\f]+/g, " ").trim() :
			"";
	}
	set title(v) {
		let t = $.byTag(this, "title")[0];
		if (!t) {
			if (this.head === null)
				return;
			t = this.head.appendChild(this.createElement("title"));
		}
		t.textContent = v;
	}
	get dir() {
		const e = this.documentElement;
		return e instanceof HTMLElement ? e.dir : "";
	}
	set dir(v) {
		const e = this.documentElement;
		if (e instanceof HTMLElement)
			e.dir = v;
	}
	get URL() { return this === document ? $.page("url") : "about:blank"; }
	get documentURI() { return this.URL; }
	get baseURI() {
		const base = $.byTag(this, "base").find(b =>
			b.hasAttribute("href"));
		const url = this.URL;
		return base ? $.page("join", base.getAttribute("href"), url) ||
			url : url;
	}
	get referrer() { return ""; }
	get domain() {
		return this === document ? window.location.hostname : "";
	}
	set domain(v) {}
	get contentType() { return $.data(this).type || "text/html"; }
	get characterSet() { return "UTF-8"; }
	get charset() { return "UTF-8"; }
	get inputEncoding() { return "UTF-8"; }
	get compatMode() {
		return this === document && $.page("quirks") ? "BackCompat" :
			"CSS1Compat";
	}
	get cookie() { return this === document ? $.page("cookies") : ""; }
	set cookie(v) { if (this === document) $.page("set-cookie", v); }
	get readyState() { return this === document ? readyState : "complete"; }
	get lastModified() { return new Date().toLocaleString("en-US"); }
	get hidden() { return false; }
	get visibilityState() { return "visible"; }
	get activeElement() {
		const d = $.data(this);
		return d.focus && d.focus.isConnected ? retarget(d.focus,
			this) : this.body;
	}
	get currentScript() { return this === document ? currentScript : null; }
	get location() { return this === document ? window.location : null; }
	set location(v) { window.location.href = v; }
	get scrollingElement() {
		return $.page("quirks") ? this.body : this.documentElement;
	}
	get styleSheets() { return sheetList(this); }
	get adoptedStyleSheets() { return adoptedSheets(this); }
	set adoptedStyleSheets(v) { adoptSheets(this, v); }
	get fonts() {
		const d = $.data(this);
		return d.fonts || (d.fonts = new FontFaceSet(STATE, this));
	}
	get fullscreenElement() { return null; }
	get fullscreenEnabled() { return false; }
	get pictureInPictureEnabled() { return false; }
	get designMode() { return "off"; }
	hasFocus() { return true; }
	createElement(name, options) {
		name = String(name);
		if (!/^[A-Za-z_:\u0080-\uffff][^\s\/>\0]*$/.test(name) ||
				/["'<{}^&]/.test(name))
			throw domError(5);
		const html = isHTML(this);
		const e = create(this, "e", html || this.contentType ===
			"application/xhtml+xml" ? HTML_NS : null, html ?
			name.toLowerCase() : name);
		if (options && options.is)
			e.setAttribute("is", options.is);
		if (customWatch)
			upgrade(e);
		return e;
	}
	createElementNS(ns, name) {
		ns = ns || null;
		checkName(ns, name);
		const e = create(this, "e", ns, String(name));
		if (customWatch)
			upgrade(e);
		return e;
	}
	createTextNode(data) { return create(this, "t", null, String(data)); }
	createComment(data) { return create(this, "c", null, String(data)); }
	createCDATASection(data) {
		if (isHTML(this))
			throw domError(9);
		if (String(data).includes("]]>"))
			throw domError(5);
		return create(this, "d", null, String(data));
	}
	createProcessingInstruction(target, data) {
		if (String(data).includes("?>") ||
				!/^[A-Za-z_:\u0080-\uffff][^\s?>]*$/
				.test(target))
			throw domError(5);
		return create(this, "p", String(target), String(data));
	}
	createDocumentFragment() { return create(this, "f"); }
	createAttribute(name) {
		if (/[\s\/>=\0]/.test(name) || name === "")
			throw domError(5);
		return create(this, "a", null, isHTML(this) ?
			String(name).toLowerCase() : String(name));
	}
	createAttributeNS(ns, name) {
		checkName(ns || null, name);
		return create(this, "a", ns || null, String(name));
	}
	createEvent(name) {
		const Class = { event: Event, events: Event, htmlevents: Event,
			svgevents: Event, uievent: UIEvent, uievents: UIEvent,
			mouseevent: MouseEvent, mouseevents: MouseEvent,
			keyboardevent: KeyboardEvent, focusevent: FocusEvent,
			customevent: CustomEvent, messageevent: MessageEvent,
			hashchangeevent: HashChangeEvent,
			compositionevent: CompositionEvent, touchevent:
			TouchEvent, storageevent: StorageEvent, textevent:
			CompositionEvent }[String(name).toLowerCase()];
		if (Class === undefined)
			throw domError(9);
		return handlers.blankEvent(Class);
	}
	createRange() { return makeRange(this); }
	createTreeWalker(root, show, filter) {
		return new TreeWalker(STATE, root, show, filter);
	}
	createNodeIterator(root, show, filter) {
		return new NodeIterator(STATE, root, show, filter);
	}
	createExpression() { throw domError(9); }
	evaluate() { throw domError(9); }
	importNode(node, deep) {
		if (node.nodeType === 9)
			throw domError(9);
		return this.adoptNode(node.cloneNode(deep));
	}
	adoptNode(node) {
		if (node.nodeType === 9)
			throw domError(9);
		if ($.host(node) !== null)
			throw domError(3);
		if (node.parentNode !== null)
			node.parentNode.removeChild(node);
		if (node.ownerDocument !== this) {
			const f = create(this, "f");
			f.appendChild(node);
			if (node.nodeType !== 11)
				f.removeChild(node);
		}
		return node;
	}
	getElementById(id) { return $.byId(this, id); }
	getElementsByName(name) {
		return liveList(NodeList, () => $.byTag(this, "*").filter(
			e => e.getAttribute("name") === String(name)));
	}
	elementFromPoint(x, y) { return hitElements(arguments, 1)[0] || null; }
	elementsFromPoint(x, y) {
		return hitElements(arguments, 256);
	}
	getSelection() { return window.getSelection(); }
	open() {
		if (this === document && !isLoading())
			startWriting();
		return this;
	}
	close() {
		if (this === document && written !== null)
			finishWriting();
	}
	write(...parts) {
		const text = parts.join("");
		if (this !== document)
			throw domError(11);
		if (written === null) {
			if (isLoading() && $.page("write", text))
				return;
			startWriting();
		}
		written += text;
	}
	writeln(...parts) { this.write(...parts, "\n"); }
	execCommand(name, ui, value) { return runCommand(name, value); }
	queryCommandSupported(name) { return isCommand(name); }
	queryCommandEnabled(name) {
		return isCommand(name) && selectedHost() !== null;
	}
	caretRangeFromPoint(x, y) {
		const place = placeAt(this.elementFromPoint(x, y), x, y);
		if (place === null)
			return null;
		const r = new Range();
		r.setStart(...place);
		r.collapse(true);
		return r;
	}
	caretPositionFromPoint(x, y, options) {
		if (arguments.length < 2 || !Number.isFinite(+x) ||
				!Number.isFinite(+y))
			throw new TypeError("Two numbers are needed");
		const roots = [...options?.shadowRoots ?? []];
		let e = this.elementFromPoint(x, y);
		if (e === null)
			return null;
		for (let root; (root = $.shadow(e)) !== null &&
				roots.includes(root);) {
			const inner = root.elementFromPoint(x, y);
			if (inner === null || inner === e)
				break;
			e = inner;
		}
		if (/^(input|textarea)$/.test(e.localName))
			return new CaretPosition(STATE, e, caretInField(e, x, y));
		let [n, at] = placeAt(e, x, y);
		for (let root; $.host(root = n.getRootNode()) !== null &&
				!roots.includes(root);) {
			const host = $.host(root);
			n = host.parentNode;
			at = indexOf(host);
		}
		return new CaretPosition(STATE, n, at);
	}
	exitFullscreen() { return Promise.resolve(); }
	hasStorageAccess() { return Promise.resolve(true); }
}
$.members(Document.prototype, "p");
extend(Document, PARENT);
extend(Document, SEARCH);
defineHandlers(ShadowRoot.prototype, ["slotchange"]);
defineHandlers(Document.prototype, [...HANDLERS, "visibilitychange",
	"fullscreenchange", "DOMContentLoaded"]);

let written = null;
let readyState = "loading";
let currentScript = null;

/** Put new markup in the place of the whole page. */
function replaceDocument(markup) {
	const doc = $.parse(markup, false);
	const waiting = new Set();
	if (doc === null)
		return;
	readyState = "loading";
	while (document.firstChild !== null)
		document.removeChild(document.firstChild);
	for (const n of [...doc.childNodes])
		document.appendChild(n.nodeType !== 10 ? n : $.newDocument(
			n.name, n.publicId, n.systemId));
	for (const old of $.queryAll(document, "script")) {
		const copy = document.createElement("script");
		for (const a of old.attributes)
			copy.setAttribute(a.name, a.value);
		copy.textContent = old.textContent;
		if (copy.hasAttribute("src")) {
			const done = () => {
				waiting.delete(copy);
				if (waiting.size === 0)
					finishDocument();
			};
			copy.async = false;
			waiting.add(copy);
			copy.addEventListener("load", done);
			copy.addEventListener("error", done);
		}
		if (old.parentNode !== null)
			old.parentNode.replaceChild(copy, old);
	}
	if (waiting.size === 0)
		addTimer(finishDocument, 0);
}

/** Tell the page that the written document is complete. */
function finishDocument() {
	const frame = window.frameElement;
	handlers.event("DOMContentLoaded", document);
	handlers.event("load", null);
	if (frame)
		fire(frame, "load");
}

/** Tell if the parser still reads the document from the network. */
function isLoading() {
	return readyState === "loading" && $.page("parsing");
}

/** Collect a new text for the document. A page that does not close it gets
 * what is there a moment later. */
function startWriting() {
	written = "";
	addTimer(() => {
		if (written !== null)
			finishWriting();
	}, 0);
}

/** Show the text that was written. */
function finishWriting() {
	const text = written;
	written = null;
	replaceDocument(text);
}

/** Get a child of the root element by its name. */
function htmlChild(doc, name) {
	const root = doc.documentElement;
	if (root === null || root.localName !== "html")
		return null;
	for (let e = root.firstElementChild; e !== null;
			e = e.nextElementSibling)
		if (e.localName === name && e.namespaceURI === HTML_NS)
			return e;
	return null;
}

for (const [name, selector] of [["forms", "form"], ["images", "img"],
		["links", "a[href],area[href]"], ["scripts", "script"],
		["anchors", "a[name]"], ["embeds", "embed"],
		["plugins", "embed"], ["applets", "applet"]])
	Object.defineProperty(Document.prototype, name, {
		get() {
			const d = $.data(this);
			return d[name] || (d[name] = liveList(HTMLCollection,
				() => $.queryAll(this, selector)));
		},
		enumerable: true, configurable: true
	});
Object.defineProperty(Document.prototype, "all", {
	get() { return this.getElementsByTagName("*"); }, configurable: true
});

class HTMLDocument extends Document {}
class XMLDocument extends Document {}

protos["#2"] = Attr.prototype;
protos["#3"] = Text.prototype;
protos["#4"] = CDATASection.prototype;
protos["#7"] = ProcessingInstruction.prototype;
protos["#8"] = Comment.prototype;
protos["#9"] = HTMLDocument.prototype;
protos["#10"] = DocumentType.prototype;
protos["#11"] = DocumentFragment.prototype;
protos["#shadow"] = ShadowRoot.prototype;
protos["?"] = Element.prototype;

expose({ Node, NodeList, HTMLCollection, HTMLOptionsCollection, RadioNodeList,
	HTMLFormControlsCollection, CharacterData, Text, CDATASection, Comment,
	ProcessingInstruction, DocumentType, DocumentFragment, ShadowRoot,
	Attr,
	NamedNodeMap, DOMTokenList, Element, DOMRectReadOnly, DOMRect,
	DOMRectList,
	HTMLElement, DOMStringMap, CustomElementRegistry, DOMImplementation,
	Document, HTMLDocument, XMLDocument });
tag(Node, NodeList, HTMLCollection, HTMLOptionsCollection, RadioNodeList,
	HTMLFormControlsCollection, CharacterData, Text, CDATASection, Comment,
	ProcessingInstruction, DocumentType, DocumentFragment, ShadowRoot,
	Attr,
	NamedNodeMap, DOMTokenList, Element, DOMRectReadOnly, DOMRect,
	DOMRectList,
	HTMLElement, DOMStringMap, CustomElementRegistry, DOMImplementation,
	Document, HTMLDocument, XMLDocument);
hide(window, "customElements", new CustomElementRegistry());
