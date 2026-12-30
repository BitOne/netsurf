/* Editing of elements with the attribute contenteditable */

/** Get the outermost element whose text can be edited around a node. */
function editHost(n) {
	let host = null;
	for (let e = n.nodeType === 1 ? n : n.parentElement; e !== null;
			e = e.parentElement) {
		const v = e.getAttribute("contenteditable");
		if (v === null)
			continue;
		if (/^(|true|plaintext-only)$/i.test(v))
			host = e;
		else if (/^false$/i.test(v))
			break;
	}
	return host;
}

/** Get the element that the selection is in, if it can be edited. */
function selectedHost() {
	return selection.rangeCount === 0 ? null :
		editHost(selection.focusNode);
}

let caretPlanned = false;
let selectionTold = true;

/** Show the caret where it belongs, when the running script is done. */
function planCaret() {
	if (caretPlanned)
		return;
	caretPlanned = true;
	addTimer(() => {
		caretPlanned = false;
		showCaret();
	}, 0, [], false);
}

/** Show the caret where the selection is, or hide it. */
function showCaret() {
	const focus = $.data(document).focus || null;
	const host = focus === null ? null : editHost(focus);
	if (host === null || !selection.isCollapsed ||
			selection.rangeCount === 0 ||
			!host.contains(selection.focusNode))
		return $.caret(null);
	$.caret(...drawnPlace(selection.focusNode, selection.focusOffset));
}

/** Get the text or the empty element that shows a place. */
function drawnPlace(n, at) {
	while (n.nodeType === 1) {
		const list = $.children(n, false);
		if (list.length === 0)
			return [n, 0];
		if (at < list.length) {
			n = list[at];
			at = 0;
			continue;
		}
		n = list[list.length - 1];
		if (n.localName === "br")
			return [n, 0];
		at = lengthOf(n);
	}
	return [n, at];
}

/** Note that the selection changed and tell the page soon. */
function selectionMoved() {
	planCaret();
	if (!selectionTold)
		return;
	selectionTold = false;
	addTimer(() => {
		selectionTold = true;
		fire(document, "selectionchange");
	}, 0, [], false);
}

/** Find the place in the text that a point of the window is nearest to. */
function placeAt(root, x, y) {
	const found = root === null ? null : $.textAt(root, x, y);
	if (found === null)
		return root === null ? null : [root, 0];
	const [n, at] = found;
	return n.nodeType === 1 ? [n.parentNode, indexOf(n)] : [n, at];
}

/** A place in a text, for example the one near a point. */
class CaretPosition {
	#node;
	#at;
	constructor(key, node, at) {
		if (key !== STATE)
			illegal();
		this.#node = node;
		this.#at = at;
	}
	get offsetNode() { return this.#node; }
	get offset() { return this.#at; }
	getClientRect() {
		if (this.#node.nodeType === 1 && !this.#node.firstChild)
			return null;
		const r = new Range();
		r.setStart(this.#node, this.#at);
		r.collapse(true);
		return r.getBoundingClientRect();
	}
}
tag(CaretPosition);
expose({ CaretPosition });

/** Get the place in the text of a field that is nearest to a point. */
function caretInField(e, x, y) {
	const s = getComputedStyle(e), r = $.rect(e);
	const lines = e.value.split("\n");
	const high = parseFloat(s.lineHeight) || parseFloat(s.fontSize) * 1.2;
	const line = e.localName === "input" ? 0 : Math.min(lines.length - 1,
		Math.max(0, Math.floor((y - r[1] - r[4] - r[8] + r[15]) /
		high)));
	const start = lines.slice(0, line).reduce((n, l) => n + l.length + 1, 0);
	const context = fieldContext ??= document.createElement("canvas")
		.getContext("2d");
	context.font = s.font || s.fontSize + " " + s.fontFamily;
	const left = x - r[0] - r[7] - r[11] + r[14], text = lines[line];
	let at = 0;
	while (at < text.length && context.measureText(text.slice(0, at)).width +
			context.measureText(text[at]).width / 2 < left)
		at++;
	return start + at;
}
let fieldContext;

let pressedHost = null;

/** Put the caret where the mouse was pressed. */
function pressInText(host, init) {
	pressedHost = host;
	if (host === null)
		return;
	const place = placeAt(host, init.clientX, init.clientY);
	if (init.shiftKey && host.contains(selection.anchorNode))
		selection.extend(...place);
	else
		selection.collapse(...place);
}

/** Select up to the mouse while its button is held. */
function dragInText(init) {
	if (pressedHost !== null && pressedHost.isConnected &&
			pressedHost.contains(selection.anchorNode))
		selection.extend(...placeAt(pressedHost, init.clientX,
			init.clientY));
}

/** Put the caret in an element that got the focus without the mouse. */
function focusText(e) {
	const host = editHost(e);
	if (host === e && !e.contains(selection.focusNode))
		selection.collapse(...firstPlace(e));
}

/** Get the first place for a text in an element. */
function firstPlace(e) {
	let n = e;
	while (n.nodeType === 1 && n.firstChild !== null &&
			n.firstChild.localName !== "br")
		n = n.firstChild;
	return n.nodeType === 1 || n.nodeType === 3 ? [n, 0] : [e, 0];
}

/** Tell if an element starts on its own line. */
function isBlock(e) {
	return !/^(inline|contents|none|ruby)/.test(
		window.getComputedStyle(e).display);
}

/** Get the innermost block around a node, inside an element. */
function blockOf(n, host) {
	let e = n.nodeType === 1 ? n : n.parentElement;
	while (e !== host && !isBlock(e))
		e = e.parentElement;
	return e;
}

/** Find the next place where a text or a line end can be, or null. */
function nextLeaf(n, host, back) {
	for (;;) {
		while (n !== host && (back ? n.previousSibling :
				n.nextSibling) === null)
			n = n.parentNode;
		if (n === host)
			return null;
		n = back ? n.previousSibling : n.nextSibling;
		while ((back ? n.lastChild : n.firstChild) !== null)
			n = back ? n.lastChild : n.firstChild;
		if ((n.nodeType === 3 && n.length > 0 && (n.parentElement ===
				null || $.rect(n.parentElement) !== null)) ||
				n.localName === "br" || n.localName === "img")
			return n;
	}
}

/** Get the offset after or before the character at an offset. */
function characterStep(text, at, back) {
	const pair = back ? text.slice(at - 2, at) : text.slice(at, at + 2);
	const n = /^[\ud800-\udbff][\udc00-\udfff]$/.test(pair) ? 2 : 1;
	return back ? at - n : at + n;
}

/** Get the offset after or before the word at an offset. */
function wordStep(text, at, back) {
	if (back) {
		const m = /[^\s\u00a0]*[\s\u00a0]*$/.exec(text.slice(0, at));
		return m[0] === "" ? characterStep(text, at, true) : m.index;
	}
	const m = /^[\s\u00a0]*[^\s\u00a0]*/.exec(text.slice(at));
	return at + Math.max(m[0].length, 1);
}

/** Move a place by a character or a word. Gives null at the end. */
function stepPlace(n, at, back, host, word = false) {
	const block = blockOf(n, host);
	const step = word ? wordStep : characterStep;
	if (n.nodeType === 3 && (back ? at > 0 : at < n.length))
		return [n, step(n.data, at, back)];
	if (n.nodeType === 1) {
		const list = $.children(n, false);
		if (list.length > 0) {
			const child = list[at];
			if (child !== undefined && !back) {
				if (child.nodeType === 3 && child.length > 0)
					return [child, step(child.data, 0,
						false)];
				n = child;
			} else if (at > 0 && back) {
				n = list[at - 1];
				if (n.nodeType === 3 && n.length > 0)
					return [n, step(n.data, n.length,
						true)];
				if (n.localName === "br")
					return [n.parentNode, at - 1];
				if (n.lastChild !== null) {
					while (n.lastChild !== null)
						n = n.lastChild;
					return n.nodeType === 3 ?
						[n, n.length] :
						[n.parentNode, indexOf(n)];
				}
			} else if (child !== undefined) {
				n = child;
			}
		}
	}
	const leaf = nextLeaf(n, host, back);
	if (leaf === null)
		return null;
	const same = blockOf(leaf, host) === block;
	if (leaf.nodeType !== 3)
		return [leaf.parentNode, indexOf(leaf) + (back || !same ? 0 :
			1)];
	if (!same)
		return [leaf, back ? leaf.length : 0];
	return [leaf, step(leaf.data, back ? leaf.length : 0, back)];
}

/** Get the rectangle of the caret at a place, or null. */
function caretRect(n, at) {
	const [d, i] = drawnPlace(n, at);
	const r = d.nodeType === 3 ? $.textRects(d, i, i) : $.rect(d);
	return r === null || r.length === 0 ? null :
		{ x: r[0], y: r[1], height: Math.min(r[3], 60) || 18 };
}

/** Find the place one line up or down, or at an end of the line. */
function linePlace(n, at, direction, host) {
	const r = caretRect(n, at);
	if (r === null)
		return null;
	const middle = r.y + r.height / 2;
	if (direction === "start" || direction === "end")
		return placeAt(host, direction === "start" ? -1e5 : 1e5,
			middle);
	const sign = direction === "up" ? -1 : 1;
	for (let i = 1; i < 5; i++) {
		const place = placeAt(host, r.x, middle + sign * i *
			r.height * 0.75);
		const other = place === null ? null : caretRect(...place);
		if (other !== null && (other.y - r.y) * sign > r.height / 3)
			return place;
	}
	return direction === "up" ? firstPlace(host) :
		[host, $.children(host, false).length];
}

/** Move the focus of the selection, or the whole selection. */
function modifySelection(alter, direction, unit) {
	const n = selection.focusNode, at = selection.focusOffset;
	const host = editHost(n) || document.body;
	const back = direction === "left" || direction === "backward";
	const extend = alter === "extend";
	let place;
	if (unit === "line")
		place = linePlace(n, at, back ? "up" : "down", host);
	else if (unit === "lineboundary" || unit === "paragraphboundary")
		place = linePlace(n, at, back ? "start" : "end", host);
	else if (unit === "documentboundary")
		place = back ? firstPlace(host) :
			[host, $.children(host, false).length];
	else if (!extend && !selection.isCollapsed)
		return back ? selection.collapseToStart() :
			selection.collapseToEnd();
	else
		place = stepPlace(n, at, back, host, unit === "word");
	if (place === null)
		return;
	if (extend)
		selection.extend(...place);
	else
		selection.collapse(...place);
}

/** Tell the page that its text will change. Gives false to stop. */
function beforeEdit(host, inputType, data, range) {
	const init = { bubbles: true, cancelable: true, composed: true,
		inputType, data };
	const e = trustedEvent(new InputEvent("beforeinput", init));
	Object.defineProperty(e, "ranges", { value: [range.cloneRange()] });
	return dispatchEvent(host, e);
}

/** Tell the page that its text changed. */
function afterEdit(host, inputType, data) {
	if (host.isConnected)
		fire(host, "input", { bubbles: true, composed: true, inputType,
			data }, InputEvent);
	planCaret();
	showPlace(host);
}

/** Scroll the parts of the page so that the caret is seen. */
function showPlace(host) {
	if (selection.rangeCount === 0 || !host.isConnected)
		return;
	const r = caretRect(selection.focusNode, selection.focusOffset);
	if (r === null)
		return;
	for (let e = host; e !== null && e !== document.body;
			e = e.parentElement) {
		if (e.scrollHeight <= e.clientHeight ||
				!/auto|scroll/.test(window.getComputedStyle(e)
				.overflowY))
			continue;
		const box = e.getBoundingClientRect();
		if (r.y < box.top)
			e.scrollTop -= box.top - r.y;
		else if (r.y + r.height > box.bottom)
			e.scrollTop += r.y + r.height - box.bottom;
		return;
	}
}

/** Give an empty block a line, so that the caret has a place. */
function keepLine(block) {
	if (block.isConnected && block.textContent === "" &&
			block.querySelector("br,img,input,video,canvas") ===
			null)
		block.appendChild(document.createElement("br"));
}

/** Put the content of a block at the end of the one before it. */
function joinBlocks(first, second, host) {
	if (first === second || first.contains(second) && second === host)
		return;
	const last = first.lastChild;
	if (last !== null && last.localName === "br")
		last.remove();
	while (second.firstChild !== null)
		first.appendChild(second.firstChild);
	let empty = second;
	while (empty !== host && empty.firstChild === null) {
		const parent = empty.parentNode;
		empty.remove();
		empty = parent;
	}
}

/** Remove what is between two places. */
function removeRange(range, host) {
	const first = blockOf(range.startContainer, host);
	const last = blockOf(range.endContainer, host);
	const n = range.startContainer;
	const at = range.startOffset;
	if (n === range.endContainer && n.nodeType === 3)
		n.deleteData(at, range.endOffset - at);
	else
		range.deleteContents();
	if (first !== last && last.isConnected && !last.contains(first) &&
			!first.contains(last))
		joinBlocks(first, last, host);
	if (n.isConnected)
		selection.collapse(n, Math.min(at, lengthOf(n)));
	keepLine(first);
	if (n.nodeType === 3 && n.length === 0 && n.isConnected) {
		const parent = n.parentNode, i = indexOf(n);
		n.remove();
		selection.collapse(parent, i);
	}
}

/** Put text at the caret, in the place of what is selected. */
function putText(text, host) {
	let range = selection.getRangeAt(0);
	if (!range.collapsed) {
		removeRange(range, host);
		range = selection.getRangeAt(0);
	}
	let n = range.startContainer, at = range.startOffset;
	if (n.nodeType !== 3) {
		const next = $.children(n, false)[at] || null;
		if (next !== null && next.nodeType === 3) {
			n = next;
			at = 0;
		} else if (at > 0 && next === null &&
				n.lastChild.nodeType === 3) {
			n = n.lastChild;
			at = n.length;
		} else {
			const added = document.createTextNode("");
			n.insertBefore(added, next);
			if (next !== null && next.localName === "br" &&
					next.nextSibling === null)
				next.remove();
			n = added;
			at = 0;
		}
	}
	const collapses = /^(normal|nowrap|pre-line)$/.test(
		window.getComputedStyle(n.parentElement).whiteSpace);
	if (collapses) {
		if (text === " " && (at === 0 || at === n.length ||
				/\s/.test(n.data[at - 1] + n.data[at])))
			text = "\u00a0";
		else if (text !== " " && at > 1 && n.data[at - 1] ===
				"\u00a0" && /[^\s\u00a0]/.test(n.data[at - 2]))
			n.replaceData(at - 1, 1, " ");
	}
	n.insertData(at, text);
	selection.collapse(n, at + text.length);
}

/** Start a new line at the caret. */
function putBreak(host) {
	if (!selection.isCollapsed)
		removeRange(selection.getRangeAt(0), host);
	const range = selection.getRangeAt(0);
	const line = document.createElement("br");
	range.insertNode(line);
	const next = line.nextSibling;
	if (next === null || (next.nodeType === 3 && next.length === 0 &&
			next.nextSibling === null))
		line.after(document.createElement("br"));
	selection.collapse(line.parentNode, indexOf(line) + 1);
}

/** Start a new paragraph at the caret. */
function putParagraph(host) {
	if (!selection.isCollapsed)
		removeRange(selection.getRangeAt(0), host);
	const range = selection.getRangeAt(0);
	const block = blockOf(range.startContainer, host);
	const rest = document.createRange();
	rest.setStart(range.startContainer, range.startOffset);
	rest.setEnd(block, lengthOf(block));
	const added = block === host ? document.createElement("div") :
		block.cloneNode(false);
	added.removeAttribute("id");
	added.append(...rest.extractContents().childNodes);
	if (block === host)
		host.appendChild(added);
	else
		block.after(added);
	keepLine(block);
	keepLine(added);
	selection.collapse(...firstPlace(added));
}

/** Put marked up text at the caret. */
function putMarkup(markup, host) {
	if (!selection.isCollapsed)
		removeRange(selection.getRangeAt(0), host);
	const range = selection.getRangeAt(0);
	const f = range.createContextualFragment(markup);
	const last = f.lastChild;
	range.insertNode(f);
	if (last !== null)
		selection.collapse(last.parentNode, indexOf(last) + 1);
}

/** Do one change of the text, if the page lets it happen. */
function edit(host, inputType, data = null) {
	if (selection.rangeCount === 0 || !host.contains(selection.focusNode))
		selection.collapse(...firstPlace(host));
	const erases = inputType.startsWith("delete");
	let range = selection.getRangeAt(0);
	if (erases && range.collapsed) {
		const back = inputType.endsWith("Backward");
		const n = range.startContainer, at = range.startOffset;
		const place = stepPlace(n, at, back, host,
			inputType.includes("Word"));
		range = range.cloneRange();
		if (place !== null && back)
			range.setStart(...place);
		else if (place !== null)
			range.setEnd(...place);
	}
	if (!beforeEdit(host, inputType, data, range))
		return true;
	if (!host.isConnected || selection.rangeCount === 0)
		return true;
	if (erases && range.collapsed)
		return true;
	if (erases)
		removeRange(range, host);
	else if (inputType === "insertParagraph" && !/^plaintext-only$/i.test(
			host.getAttribute("contenteditable")))
		putParagraph(host);
	else if (inputType === "insertParagraph" ||
			inputType === "insertLineBreak")
		putBreak(host);
	else
		putText(data, host);
	afterEdit(host, inputType, data);
	return true;
}

const MOVES = { ArrowLeft: ["left", "character"],
	ArrowRight: ["right", "character"], ArrowUp: ["left", "line"],
	ArrowDown: ["right", "line"], Home: ["left", "lineboundary"],
	End: ["right", "lineboundary"] };

/** Make the data of an event for the clipboard. */
function clipboardData(text) {
	const data = { "text/plain": text };
	return { dropEffect: "none", effectAllowed: "all", files: [], items:
		text === "" ? [] : [{ kind: "string", type: "text/plain",
		getAsString(f) { f(text); }, getAsFile() { return null; } }],
		get types() { return Object.keys(data).filter(
			t => data[t] !== ""); },
		getData(type) { return data[/^text$/i.test(type) ?
			"text/plain" : type] || ""; },
		setData(type, v) { data[/^text$/i.test(type) ? "text/plain" :
			type] = String(v); },
		clearData() { for (const t in data) delete data[t]; } };
}

/** Send an event for the clipboard. The result is its data, or null. */
function clipboardEvent(target, type, text) {
	const e = trustedEvent(new Event(type, { bubbles: true,
		cancelable: true, composed: true }));
	const data = clipboardData(text);
	Object.defineProperty(e, "clipboardData", { value: data });
	return dispatchEvent(target, e) ? null : data;
}

/** Copy, cut or paste in an element. */
function clipboardKey(host, key) {
	if (key === "v") {
		const text = $.clipboard();
		if (clipboardEvent(host, "paste", text) !== null)
			return true;
		return text === "" || edit(host, "insertFromPaste", text);
	}
	const text = String(selection);
	const data = clipboardEvent(host, key === "x" ? "cut" : "copy", "");
	const copied = data !== null ? data.getData("text") : text;
	if (copied !== "")
		$.clipboard(copied);
	if (data === null && key === "x" && text !== "")
		edit(host, "deleteByCut");
	return true;
}

/** Handle a key in a text that can be edited. False if it is not one. */
function editKey(e, key, held) {
	const host = e.nodeType === 1 ? editHost(e) : null;
	if (host === null)
		return false;
	const control = !!(held & 1), shift = !!(held & 2);
	if (selection.rangeCount === 0 || !host.contains(selection.focusNode))
		selection.collapse(...firstPlace(host));
	if (Object.hasOwn(MOVES, key)) {
		const [direction, unit] = MOVES[key];
		modifySelection(shift ? "extend" : "move", direction,
			control && unit === "character" ? "word" : unit);
		showPlace(host);
		return true;
	}
	if (key === "Backspace" || key === "Delete")
		return edit(host, "delete" + (control ? "Word" : "Content") +
			(key === "Delete" ? "Forward" : "Backward"));
	if (key === "Enter")
		return edit(host, shift ? "insertLineBreak" :
			"insertParagraph");
	if (control && key === "a") {
		selection.selectAllChildren(host);
		return true;
	}
	if (control && /^[xcv]$/.test(key))
		return clipboardKey(host, key);
	if (key.length > 2 || control || key < " ")
		return false;
	return edit(host, "insertText", key);
}

const COMMANDS = {
	inserttext: (host, v) => edit(host, "insertText", String(v)),
	delete: host => edit(host, "deleteContentBackward"),
	forwarddelete: host => edit(host, "deleteContentForward"),
	insertparagraph: host => edit(host, "insertParagraph"),
	insertlinebreak: host => edit(host, "insertLineBreak"),
	inserthtml(host, v) {
		putMarkup(String(v), host);
		afterEdit(host, "insertFromPaste", null);
		return true;
	},
	selectall(host) {
		selection.selectAllChildren(host);
		return true;
	}
};

/** Tell if there is a command with a name. */
function isCommand(name) {
	return Object.hasOwn(COMMANDS, String(name).toLowerCase()) ||
		/^copy$/i.test(name);
}

/** Do a command of document.execCommand(). */
function runCommand(name, value) {
	const host = selectedHost();
	if (/^copy$/i.test(name)) {
		const text = String(selection);
		const data = clipboardEvent(document.activeElement ||
			document, "copy", "");
		const copied = data !== null ? data.getData("text") : text;
		if (copied !== "")
			$.clipboard(copied);
		return copied !== "";
	}
	return host !== null && isCommand(name) &&
		COMMANDS[String(name).toLowerCase()](host, value) === true;
}
