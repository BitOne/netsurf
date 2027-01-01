const htmlClasses = {};

/** Make the class of some HTML elements. */
function html(name, tags, reflected, members, Parent = HTMLElement) {
	const Class = { [name]: class extends Parent {} }[name];
	for (const kind in reflected)
		reflect(Class, kind, reflected[kind]);
	if (members)
		extend(Class, members);
	for (const t of tags.split(" "))
		if (t !== "")
			protos[t.toUpperCase()] = Class.prototype;
	htmlClasses[name] = Class;
	return Class;
}

html("HTMLUnknownElement", "");
protos["?html"] = htmlClasses.HTMLUnknownElement.prototype;
protos["?custom"] = HTMLElement.prototype;
for (const t of ("abbr acronym address article aside b bdi bdo big center " +
		"cite code dd dfn dt em figcaption figure footer header " +
		"hgroup i kbd main mark nav nobr noembed noframes noscript " +
		"plaintext rb rp rt rtc ruby s samp search section small " +
		"strike strong sub summary sup tt u var wbr").split(" "))
	protos[t.toUpperCase()] = HTMLElement.prototype;

html("HTMLHtmlElement", "html", { text: "version" });
html("HTMLHeadElement", "head");
html("HTMLTitleElement", "title", {}, {
	get text() { return this.textContent; },
	set text(v) { this.textContent = v; }
});
html("HTMLBaseElement", "base", { url: "href", text: "target" });
html("HTMLMetaElement", "meta", { text: "name content httpEquiv:http-equiv " +
	"scheme media" });
const HTMLBodyElement = html("HTMLBodyElement", "body", { text: "text link " +
	"vLink aLink bgColor background" });
html("HTMLFrameSetElement", "frameset", { text: "cols rows" });
for (const Class of [HTMLBodyElement, htmlClasses.HTMLFrameSetElement])
	for (const type of WINDOW_EVENTS)
		Object.defineProperty(Class.prototype, "on" + type, {
			get() { return getHandler(window, type); },
			set(v) {
				attributeHandler(window, type);
				setHandler(window, type, v);
			},
			enumerable: true, configurable: true
		});
html("HTMLDivElement", "div", { text: "align" });
html("HTMLSpanElement", "span");
html("HTMLParagraphElement", "p", { text: "align" });
html("HTMLHeadingElement", "h1 h2 h3 h4 h5 h6", { text: "align" });
html("HTMLPreElement", "pre listing xmp", { count: "width" });
html("HTMLQuoteElement", "q blockquote", { url: "cite" });
html("HTMLBRElement", "br", { text: "clear" });
html("HTMLHRElement", "hr", { text: "align color size width",
	flag: "noShade" });
html("HTMLUListElement", "ul", { text: "type", flag: "compact" });
html("HTMLOListElement", "ol", { text: "type", flag: "compact reversed",
	1: "start" });
html("HTMLLIElement", "li", { text: "type", count: "value" });
html("HTMLDListElement", "dl", { flag: "compact" });
html("HTMLDirectoryElement", "dir", { flag: "compact" });
html("HTMLMenuElement", "menu", { flag: "compact" });
html("HTMLModElement", "ins del", { url: "cite", text: "dateTime" });
html("HTMLTimeElement", "time", { text: "dateTime" });
html("HTMLDataElement", "data", { text: "value" });
html("HTMLFontElement", "font", { text: "color face size" });
html("HTMLMarqueeElement", "marquee", {}, { start() {}, stop() {} });
html("HTMLPictureElement", "picture");
html("HTMLSourceElement", "source", { url: "src", text: "type srcset sizes " +
	"media" });
html("HTMLTrackElement", "track", { url: "src", text: "kind srclang label",
	flag: "default" });
html("HTMLParamElement", "param", { text: "name value type valueType" });
html("HTMLMapElement", "map", { text: "name" }, {
	get areas() {
		return liveList(HTMLCollection, () => $.byTag(this, "area"));
	}
});
html("HTMLDetailsElement", "details", { flag: "open", text: "name" });
html("HTMLDialogElement", "dialog", { flag: "open" }, {
	show() {
		if (modals.includes(this))
			throw domError(11);
		this.open = true;
	},
	showModal() {
		if (this.open && modals.includes(this))
			return;
		if (this.open || !this.isConnected || popovers.includes(this))
			throw domError(11);
		closePopovers(null);
		this.open = true;
		modals.push(this);
		setTop(this, STATE_MODAL, true);
		$.data(this).focusBefore = document.activeElement;
		const first = this.querySelector("[autofocus]") ??
			[...this.querySelectorAll("a[href],button,input," +
			"select,textarea,[tabindex]")].find(isFocusable);
		if (first)
			moveFocus(first);
	},
	requestClose(value) {
		if (this.open && fire(this, "cancel", { cancelable: true }))
			this.close(value);
	},
	close(value) {
		if (!this.open)
			return;
		this.open = false;
		const i = modals.indexOf(this);
		if (i >= 0) {
			modals.splice(i, 1);
			setTop(this, STATE_MODAL, false);
			const before = $.data(this).focusBefore;
			$.data(this).focusBefore = null;
			if (before && before.isConnected)
				moveFocus(before);
		}
		if (value !== undefined)
			this.returnValue = value;
		window.setTimeout(() => fire(this, "close"), 0);
	}
});
html("HTMLTemplateElement", "template", {}, {
	get content() {
		const d = $.data(this);
		if (!d.content) {
			templatesUsed = true;
			d.content = create(this.ownerDocument, "f");
			while (this.firstChild !== null)
				d.content.appendChild(this.firstChild);
		}
		return d.content;
	},
	get shadowRootMode() {
		const v = (this.getAttribute("shadowrootmode") ?? "")
			.toLowerCase();
		return v === "open" || v === "closed" ? v : "";
	},
	set shadowRootMode(v) { this.setAttribute("shadowrootmode", v); },
	get shadowRootDelegatesFocus() {
		return this.hasAttribute("shadowrootdelegatesfocus");
	},
	set shadowRootDelegatesFocus(v) {
		this.toggleAttribute("shadowrootdelegatesfocus", !!v);
	},
	get shadowRootSlotAssignment() {
		return (this.getAttribute("shadowrootslotassignment") ?? "")
			.toLowerCase() === "manual" ? "manual" : "named";
	},
	set shadowRootSlotAssignment(v) {
		this.setAttribute("shadowrootslotassignment", v);
	},
	get shadowRootClonable() {
		return this.hasAttribute("shadowrootclonable");
	},
	set shadowRootClonable(v) {
		this.toggleAttribute("shadowrootclonable", !!v);
	},
	get shadowRootSerializable() {
		return this.hasAttribute("shadowrootserializable");
	},
	set shadowRootSerializable(v) {
		this.toggleAttribute("shadowrootserializable", !!v);
	}
});
html("HTMLSlotElement", "slot", { text: "name" }, {
	assignedNodes(options) {
		return shownIn(this, !!(options && options.flatten));
	},
	assignedElements(options) {
		return this.assignedNodes(options).filter(n => n.nodeType ===
			1);
	},
	assign(...nodes) { assignSlot(this, nodes); }
});

/** Members of links. */
const LINK = {
	toString() { return this.href; }
};
for (const part of ["protocol", "username", "password", "host", "hostname",
		"port", "pathname", "search", "hash"])
	Object.defineProperty(LINK, part, {
		get() {
			try {
				return new URL(this.href)[part];
			} catch {
				return part === "protocol" ? ":" : "";
			}
		},
		set(v) {
			try {
				const url = new URL(this.href);
				url[part] = v;
				this.href = url.href;
			} catch {
				return;
			}
		},
		enumerable: true
	});
Object.defineProperty(LINK, "origin", { enumerable: true, get() {
	try {
		return new URL(this.href).origin;
	} catch {
		return "";
	}
} });
const HTMLAnchorElement = html("HTMLAnchorElement", "a", { url: "href",
	text: "target download ping rel rev hreflang type referrerPolicy " +
	"charset coords name shape" }, LINK);
extend(HTMLAnchorElement, {
	get text() { return this.textContent; },
	set text(v) { this.textContent = v; }
});
html("HTMLAreaElement", "area", { url: "href", text: "alt coords shape " +
	"target download ping rel", flag: "noHref" }, LINK);
html("HTMLLinkElement", "link", { url: "href", text: "crossOrigin rel media " +
	"integrity hreflang type as rev target charset sizes" }, {
	get sheet() { return sheetOf(this); },
	get disabled() { return this.hasAttribute("disabled"); },
	set disabled(v) {
		if (!v && this.disabled)
			$.enableLink(this);
		this.toggleAttribute("disabled", !!v);
		sheetOf(this);
	}
});
html("HTMLStyleElement", "style", { text: "media type" }, {
	get sheet() { return sheetOf(this); },
	get disabled() { const s = sheetOf(this); return !!s && s.disabled; },
	set disabled(v) { const s = sheetOf(this); if (s) s.disabled = v; }
});
for (const Class of [HTMLAnchorElement, htmlClasses.HTMLAreaElement,
		htmlClasses.HTMLLinkElement])
	Object.defineProperty(Class.prototype, "relList", {
		get() {
			const d = $.data(this);
			return d.relList || (d.relList = new DOMTokenList(this,
				"rel"));
		},
		enumerable: true, configurable: true
	});
const HTMLScriptElement = html("HTMLScriptElement", "script", { url: "src",
	text: "type charset crossOrigin integrity event htmlFor:for " +
	"referrerPolicy", flag: "defer noModule" }, {
	get text() { return this.textContent; },
	set text(v) { this.textContent = v; },
	get async() { return this.hasAttribute("async"); },
	set async(v) { this.toggleAttribute("async", !!v); }
});
HTMLScriptElement.supports = type => /^(classic|module|importmap)$/.test(
	type);

const HTMLImageElement = html("HTMLImageElement", "img", { url: "src lowsrc longDesc", text: "alt " +
	"srcset sizes crossOrigin useMap referrerPolicy decoding loading name " +
	"align border", flag: "isMap", count: "hspace vspace" }, {
	get width() { return imageSize(this, "width", 2); },
	set width(v) { this.setAttribute("width", v); },
	get height() { return imageSize(this, "height", 3); },
	set height(v) { this.setAttribute("height", v); },
	get x() {
		const r = $.rect(this);
		return r === null ? 0 : r[0] - r[16] + $.windowSize()[2];
	},
	get y() {
		const r = $.rect(this);
		return r === null ? 0 : r[1] - r[17] + $.windowSize()[3];
	},
	get naturalWidth() { return $.picture(this)[1]; },
	get naturalHeight() { return $.picture(this)[2]; },
	get complete() {
		const state = $.picture(this)[0];
		return state > 1 || (state === 0 &&
			!this.getAttribute("src") &&
			!this.getAttribute("srcset"));
	},
	get currentSrc() { return $.pictureAddress(this); },
	decode() {
		const wrong = () => new DOMException("The picture is broken",
			"EncodingError");
		const state = $.picture(this)[0];
		if (state === 2)
			return Promise.resolve();
		if (state === 3 || this.complete)
			return Promise.reject(wrong());
		return new Promise((done, fail) => {
			this.addEventListener("load", () => done(),
				{ once: true });
			this.addEventListener("error", () => fail(wrong()),
				{ once: true });
		});
	}
});

/** Get the size of an image from its box, its attribute or its picture. */
function imageSize(e, name, at) {
	const r = $.rect(e);
	if (r !== null)
		return at === 2 ? r[2] - r[5] - r[7] : r[3] - r[4] - r[6];
	const v = parseInt(e.getAttribute(name), 10);
	return v >= 0 ? v : $.picture(e)[at - 1];
}

/** Members of elements that hold another page. */
const FRAME = {
	get contentWindow() { return windowFor($.frameWindow(this)); },
	get contentDocument() {
		const w = $.frameWindow(this);
		return w === null || typeof w === "number" ? null : w.document;
	},
	getSVGDocument() { return this.contentDocument; }
};
html("HTMLIFrameElement", "iframe", { url: "src longDesc", text: "srcdoc " +
	"name width height allow referrerPolicy loading align scrolling " +
	"frameBorder marginHeight marginWidth", flag: "allowFullscreen" },
	FRAME);
html("HTMLFrameElement", "frame", { url: "src longDesc", text: "name " +
	"scrolling frameBorder marginHeight marginWidth", flag: "noResize" },
	FRAME);
html("HTMLObjectElement", "object", { url: "data codeBase", text: "type " +
	"name useMap width height align archive border code codeType standby",
	flag: "declare", count: "hspace vspace" }, FRAME);
extend(htmlClasses.HTMLObjectElement, {
	get form() { return formOf(this); },
	checkValidity() { return true; }
});
html("HTMLEmbedElement", "embed", { url: "src", text: "type width height " +
	"align name" });

/** Members of sound and video. Nothing can be played. */
const MEDIA = {
	get textTracks() { return []; },
	addTextTrack() { return {}; }
};
const HTMLMediaElement = html("HTMLMediaElement", "", { url: "src", text:
	"preload crossOrigin", flag: "autoplay loop controls defaultMuted:muted"
	}, MEDIA);
html("HTMLAudioElement", "audio", {}, null, HTMLMediaElement);
const HTMLVideoElement = html("HTMLVideoElement", "video", { url: "poster", count: "width height",
	flag: "playsInline" }, null, HTMLMediaElement);

/** Get the size of a canvas. */
function canvasSize(e, name, missing) {
	const v = parseInt(e.getAttribute(name), 10);
	return v >= 0 ? v : missing;
}

/* Tables */

const isRow = e => e.localName === "tr";

/** Members of the parts of a table. */
const SECTION = {
	get rows() {
		return liveList(HTMLCollection, () =>
			$.children(this, true).filter(isRow));
	},
	insertRow(at = -1) {
		const rows = $.children(this, true).filter(isRow);
		if (at < -1 || at > rows.length)
			throw domError(1);
		return this.insertBefore(this.ownerDocument.createElement("tr"),
			rows[at] || null);
	},
	deleteRow(at) { deleteAt($.children(this, true).filter(isRow), at); }
};

/** Remove an element of a list, -1 for the last. */
function deleteAt(list, at) {
	if (at === -1)
		at = list.length - 1;
	else if (at < 0 || at >= list.length)
		throw domError(1);
	if (list[at])
		list[at].remove();
}

/** Get a child element by its name. */
function childNamed(e, name) {
	return $.children(e, true).find(c => c.localName === name) || null;
}

/** Get the rows of a table: head, bodies, foot. */
function tableRows(table) {
	const parts = { thead: [], tbody: [], tfoot: [] };
	for (const c of $.children(table, true)) {
		if (isRow(c))
			parts.tbody.push(c);
		else if (parts[c.localName])
			parts[c.localName].push(...$.children(c, true)
				.filter(isRow));
	}
	return [...parts.thead, ...parts.tbody, ...parts.tfoot];
}

html("HTMLTableSectionElement", "thead tbody tfoot", { text: "align ch:char " +
	"chOff:charoff vAlign" }, SECTION);
html("HTMLTableElement", "table", { text: "align border frame rules summary " +
	"width bgColor cellPadding cellSpacing" }, {
	get rows() { return liveList(HTMLCollection, () => tableRows(this)); },
	get tBodies() {
		return liveList(HTMLCollection, () => $.children(this, true)
			.filter(e => e.localName === "tbody"));
	},
	insertRow(at = -1) {
		const rows = tableRows(this);
		if (at < -1 || at > rows.length)
			throw domError(1);
		const row = this.ownerDocument.createElement("tr");
		if (rows.length === 0) {
			const bodies = this.tBodies;
			const body = bodies[bodies.length - 1] ||
				this.appendChild(this.ownerDocument
				.createElement("tbody"));
			return body.appendChild(row);
		}
		if (at === -1 || at === rows.length)
			return rows[rows.length - 1].parentNode
				.appendChild(row);
		return rows[at].parentNode.insertBefore(row, rows[at]);
	},
	deleteRow(at) { deleteAt(tableRows(this), at); },
	createTBody() {
		const body = this.ownerDocument.createElement("tbody");
		const last = [...this.tBodies].pop();
		return this.insertBefore(body, last ? last.nextSibling : null);
	}
});
for (const [property, name] of [["caption", "caption"], ["tHead", "thead"],
		["tFoot", "tfoot"]]) {
	const Name = property[0].toUpperCase() + property.slice(1);
	const place = (table, e) => {
		let before = null;
		if (name === "caption")
			before = table.firstChild;
		else if (name === "thead")
			before = $.children(table, true).find(c =>
				!/^(caption|colgroup)$/.test(c.localName)) ||
				null;
		return table.insertBefore(e, before);
	};
	Object.defineProperties(htmlClasses.HTMLTableElement.prototype, {
		[property]: {
			get() { return childNamed(this, name); },
			set(v) {
				if (v !== null && v.localName !== name)
					throw domError(3);
				const old = childNamed(this, name);
				if (old !== null)
					old.remove();
				if (v !== null)
					place(this, v);
			},
			enumerable: true, configurable: true
		},
		["create" + Name]: { value() {
			return childNamed(this, name) || place(this,
				this.ownerDocument.createElement(name));
		}, configurable: true, writable: true, enumerable: true },
		["delete" + Name]: { value() {
			const old = childNamed(this, name);
			if (old !== null)
				old.remove();
		}, configurable: true, writable: true, enumerable: true }
	});
}
html("HTMLTableCaptionElement", "caption", { text: "align" });
html("HTMLTableColElement", "col colgroup", { text: "align width vAlign",
	1: "span" });
html("HTMLTableRowElement", "tr", { text: "align bgColor vAlign ch:char " +
	"chOff:charoff" }, {
	get cells() {
		return liveList(HTMLCollection, () => $.children(this, true)
			.filter(e => /^t[dh]$/.test(e.localName)));
	},
	get rowIndex() {
		const table = this.closest("table");
		return table === null ? -1 : tableRows(table).indexOf(this);
	},
	get sectionRowIndex() {
		return this.parentElement === null ? -1 : $.children(
			this.parentElement, true).filter(isRow).indexOf(this);
	},
	insertCell(at = -1) {
		const cells = this.cells;
		if (at < -1 || at > cells.length)
			throw domError(1);
		return this.insertBefore(this.ownerDocument.createElement("td"),
			cells[at] || null);
	},
	deleteCell(at) { deleteAt([...this.cells], at); }
});
html("HTMLTableCellElement", "td th", { text: "abbr align axis bgColor " +
	"ch:char chOff:charoff headers height scope vAlign width",
	flag: "noWrap", 1: "colSpan rowSpan" }, {
	get cellIndex() {
		return this.parentElement === null ? -1 : [...$.children(
			this.parentElement, true)].filter(e =>
			/^t[dh]$/.test(e.localName)).indexOf(this);
	}
});

/* Forms */

const LISTED = "button,fieldset,input:not([type=image]),object,output," +
	"select,textarea";

/** Get the form of a control. */
function formOf(e) {
	const id = e.getAttribute("form");
	if (id !== null)
		return e.isConnected ? e.ownerDocument.getElementById(id) :
			null;
	return e.closest("form");
}

/** Get the controls of a form. */
function controlsOf(form) {
	const id = form.getAttribute("id");
	const root = id ? form.getRootNode() : form;
	return $.queryAll(root, LISTED).filter(e => formOf(e) === form);
}

const VALIDITY = { valid: true, badInput: false, customError: false,
	patternMismatch: false, rangeOverflow: false, rangeUnderflow: false,
	stepMismatch: false, tooLong: false, tooShort: false,
	typeMismatch: false, valueMissing: false };

/** Members of all controls. */
const CONTROL = {
	get form() { return formOf(this); },
	get labels() {
		return fixedList(NodeList, $.byTag(this.getRootNode(), "label")
			.filter(l => l.control === this));
	},
	get willValidate() { return !this.disabled; },
	get validity() {
		const custom = $.data(this).message;
		const missing = this.hasAttribute("required") &&
			(this.type === "checkbox" || this.type === "radio" ?
			!this.checked : this.value === "");
		const outside = this.matches(":out-of-range");
		const low = outside && this.hasAttribute("min") &&
			(/^(number|range)$/.test(this.type) ?
			+this.value < +this.getAttribute("min") :
			this.value < this.getAttribute("min"));
		return { ...VALIDITY, customError: !!custom,
			valueMissing: missing, rangeUnderflow: low,
			rangeOverflow: outside && !low,
			valid: !custom && !missing && !outside };
	},
	get validationMessage() { return $.data(this).message || ""; },
	setCustomValidity(message) {
		$.data(this).message = String(message);
		$.setState(this, 4, String(message) !== "");
	},
	checkValidity() {
		if (this.disabled || this.validity.valid)
			return true;
		fire(this, "invalid", { cancelable: true });
		return false;
	},
	reportValidity() { return this.checkValidity(); }
};

const HTMLFormElement = html("HTMLFormElement", "form", { text: "name " +
	"acceptCharset:accept-charset autocomplete enctype target rel",
	flag: "noValidate" }, {
	get action() {
		return this.hasAttribute("action") ? $.page("join",
			this.getAttribute("action"),
			this.ownerDocument.baseURI) : this.ownerDocument.URL;
	},
	set action(v) { this.setAttribute("action", v); },
	get method() {
		return /^post$/i.test(this.getAttribute("method")) ? "post" :
			"get";
	},
	set method(v) { this.setAttribute("method", v); },
	get encoding() { return this.enctype; },
	get elements() {
		const d = $.data(this);
		return d.elements || (d.elements = liveList(
			HTMLFormControlsCollection, () => controlsOf(this)));
	},
	get length() { return controlsOf(this).length; },
	submit() { sendForm(this, null); },
	requestSubmit(submitter = null) { submitForm(this, submitter); },
	reset() {
		if (!fire(this, "reset", { bubbles: true, cancelable: true }))
			return;
		for (const e of controlsOf(this)) {
			if (e.localName === "select") {
				for (const o of e.options)
					o.selected = o.defaultSelected;
			} else if (e.type === "checkbox" ||
					e.type === "radio") {
				e.checked = e.defaultChecked;
			} else if (e.defaultValue !== undefined) {
				if (e.localName === "input")
					$.formSet(e, "v");
				else
					e.value = e.defaultValue;
			}
		}
	},
	checkValidity() {
		return controlsOf(this).filter(e => e.checkValidity &&
			!e.checkValidity()).length === 0;
	},
	reportValidity() { return this.checkValidity(); }
});
hide(HTMLFormElement.prototype, Symbol.iterator, function () {
	return controlsOf(this).values();
});

/* A form gives its controls by name and by number. */
Object.setPrototypeOf(HTMLFormElement.prototype, new Proxy(
	HTMLElement.prototype, {
	get(target, name, self) {
		if (typeof name !== "string" || name in target ||
				!$.isNode(self) || name === "then")
			return Reflect.get(target, name, self);
		const i = toIndex(name);
		if (i >= 0)
			return controlsOf(self)[i];
		const found = self.elements.namedItem(name);
		return found === null ? undefined : found;
	}
}));

/** Ask the page and then send a form. */
function submitForm(form, submitter) {
	if (!form.noValidate && !(submitter && submitter.formNoValidate) &&
			!form.checkValidity())
		return;
	if (fire(form, "submit", { bubbles: true, cancelable: true,
			submitter }, SubmitEvent))
		sendForm(form, submitter);
}

/** Collect the names and values of a form. */
function formEntries(form, submitter) {
	const entries = [];
	for (const e of controlsOf(form)) {
		const name = e.getAttribute("name");
		if (e.disabled || !name || e.localName === "object" ||
				e.localName === "output" || (e !== submitter &&
				/^(submit|button|reset|image)$/.test(e.type)))
			continue;
		if (e.localName === "select") {
			for (const o of e.options)
				if (o.selected && !o.disabled)
					entries.push([name, o.value]);
		} else if (e.type === "checkbox" || e.type === "radio") {
			if (e.checked)
				entries.push([name, e.value]);
		} else if (e.type === "file") {
			entries.push([name, new File([], "")]);
		} else {
			entries.push([name, e.value]);
		}
	}
	return entries;
}

/** Send a form without asking the page. */
function sendForm(form, submitter) {
	const query = new URLSearchParams(formEntries(form, submitter)
		.map(([n, v]) => [n, typeof v === "string" ? v : v.name]));
	const target = submitter && submitter.hasAttribute("formaction") ?
		submitter.formAction : form.action;
	const where = frameNamed(form.target) || window;
	if (form.method === "post") {
		where.location[STATE](target, query.toString());
	} else {
		const url = new URL(target);
		url.search = "?" + query;
		where.location[STATE](url.href);
	}
}

/** Members of controls where text can be selected. */
const EDITABLE = {
	select() { this.setSelectionRange(0, this.value.length); },
	setSelectionRange(start, end) {
		$.data(this).selection = [start, end];
	},
	setRangeText(text, start = this.selectionStart,
			end = this.selectionEnd) {
		this.value = this.value.slice(0, start) + text +
			this.value.slice(end);
	},
	get selectionStart() {
		const s = $.data(this).selection;
		return Math.min(s ? s[0] : this.value.length,
			this.value.length);
	},
	set selectionStart(v) { this.setSelectionRange(v, this.selectionEnd); },
	get selectionEnd() {
		const s = $.data(this).selection;
		return Math.min(s ? s[1] : this.value.length,
			this.value.length);
	},
	set selectionEnd(v) { this.setSelectionRange(this.selectionStart, v); },
	get selectionDirection() { return "none"; }
};

const INPUT_TYPES = new Set(["hidden", "text", "search", "tel", "url", "email",
	"password", "date", "month", "week", "time", "datetime-local",
	"number", "range", "color", "checkbox", "radio", "file", "submit",
	"image", "reset", "button"]);
const HTMLInputElement = html("HTMLInputElement", "input", { text: "accept " +
	"alt autocomplete dirName formEnctype formMethod formTarget max min " +
	"name pattern placeholder step defaultValue:value align useMap",
	url: "src formAction",
	flag: "defaultChecked:checked disabled formNoValidate multiple " +
	"readOnly required", "-1": "maxLength minLength", 20: "size" }, {
	get type() {
		const t = (this.getAttribute("type") || "text").toLowerCase();
		return INPUT_TYPES.has(t) ? t : "text";
	},
	set type(v) { this.setAttribute("type", v); },
	get value() {
		const type = this.type;
		if (type === "checkbox" || type === "radio") {
			const v = this.getAttribute("value");
			return v === null ? "on" : v;
		}
		if (type === "file")
			return "";
		const d = $.data(this, true);
		if (d && d.value !== undefined && !this.isConnected)
			return d.value;
		return $.formGet(this, "v");
	},
	set value(v) {
		v = v === null ? "" : String(v);
		if (/^(checkbox|radio|submit|reset|button|hidden|image)$/
				.test(this.type)) {
			this.setAttribute("value", v);
			return;
		}
		$.formSet(this, "v", v.replace(/[\r\n]/g, ""));
	},
	get valueAsNumber() {
		return this.value === "" ? NaN : +this.value;
	},
	set valueAsNumber(v) { this.value = String(v); },
	get checked() { return $.formGet(this, "c"); },
	set checked(v) {
		v = !!v;
		if (v && this.type === "radio")
			for (const e of radioGroup(this))
				if (e !== this && e.checked)
					$.formSet(e, "c", false);
		$.formSet(this, "c", v);
	},
	get indeterminate() { return !!$.data(this).indeterminate; },
	set indeterminate(v) {
		$.data(this).indeterminate = !!v;
		$.setState(this, 1, !!v);
	},
	get files() { return this.type === "file" ? [] : null; },
	get list() {
		return this.ownerDocument.getElementById(
			this.getAttribute("list"));
	},
	get width() { return imageSize(this, "width", 2); },
	get height() { return imageSize(this, "height", 3); },
	stepUp(n = 1) { this.value = +this.value + n * (+this.step || 1); },
	stepDown(n = 1) { this.stepUp(-n); },
	showPicker() {}
});
html("HTMLTextAreaElement", "textarea", { text: "autocomplete dirName name " +
	"placeholder wrap", flag: "disabled readOnly required",
	"-1": "maxLength minLength", 20: "cols", 2: "rows" }, {
	get type() { return "textarea"; },
	get defaultValue() { return this.textContent; },
	set defaultValue(v) { this.textContent = v; },
	get value() { return $.formGet(this, "v").replace(/\r\n?/g, "\n"); },
	set value(v) { $.formSet(this, "v", v === null ? "" : String(v)); },
	get textLength() { return this.value.length; }
});
const HTMLButtonElement = html("HTMLButtonElement", "button", { text: "name " +
	"value formEnctype formMethod formTarget", url: "formAction",
	flag: "disabled formNoValidate" }, {
	get type() {
		const t = (this.getAttribute("type") || "").toLowerCase();
		return t === "button" || t === "reset" ? t : "submit";
	},
	set type(v) { this.setAttribute("type", v); }
});
const HTMLSelectElement = html("HTMLSelectElement", "select", { text: "name " +
	"autocomplete", flag: "disabled multiple required", count: "size" }, {
	get type() {
		return this.multiple ? "select-multiple" : "select-one";
	},
	get options() {
		const d = $.data(this);
		return d.options || (d.options = liveList(
			HTMLOptionsCollection, () => $.byTag(this, "option"),
			this));
	},
	get selectedOptions() {
		return liveList(HTMLCollection, () => $.byTag(this, "option")
			.filter(o => o.selected));
	},
	get length() { return $.byTag(this, "option").length; },
	set length(v) { this.options.length = v; },
	get selectedIndex() {
		const list = $.byTag(this, "option");
		const at = list.findLastIndex(o => $.formGet(o, "c"));
		if (this.multiple)
			return list.findIndex(o => $.formGet(o, "c"));
		return at < 0 && this.size <= 1 && !$.data(this).none ?
			list.findIndex(o => !o.disabled) : at;
	},
	set selectedIndex(v) {
		$.data(this).none = v < 0;
		$.byTag(this, "option").forEach((o, i) =>
			$.formSet(o, "c", i === v));
	},
	get value() {
		const o = $.byTag(this, "option")[this.selectedIndex];
		return o ? o.value : "";
	},
	set value(v) {
		this.selectedIndex = $.byTag(this, "option").findIndex(
			o => o.value === String(v));
	},
	item(i) { return this.options[i] || null; },
	namedItem(name) { return this.options.namedItem(name); },
	add(option, before = null) {
		if (typeof before === "number")
			before = this.options[before] || null;
		(before === null ? this : before.parentNode).insertBefore(
			option, before);
	},
	remove(at) {
		if (arguments.length === 0)
			CHILD.remove.call(this);
		else if (this.options[at])
			this.options[at].remove();
	}
});
for (let i = 0; i < 64; i++)
	Object.defineProperty(HTMLSelectElement.prototype, i, {
		get() { return this.options[i]; }, configurable: true
	});
html("HTMLOptGroupElement", "optgroup", { text: "label", flag: "disabled" });
html("HTMLOptionElement", "option", { flag: "defaultSelected:selected " +
	"disabled" }, {
	get form() { return formOf(this); },
	get label() {
		return this.getAttribute("label") || this.text;
	},
	set label(v) { this.setAttribute("label", v); },
	get text() {
		return this.textContent.replace(/[ \t\r\n\f]+/g, " ").trim();
	},
	set text(v) { this.textContent = v; },
	get value() {
		const v = this.getAttribute("value");
		return v === null ? this.text : v;
	},
	set value(v) { this.setAttribute("value", v); },
	get selected() {
		const select = this.closest("select");
		return $.formGet(this, "c") || (select !== null &&
			!select.multiple && select.options[
			select.selectedIndex] === this);
	},
	set selected(v) {
		const select = this.closest("select");
		if (v && select !== null && !select.multiple)
			for (const o of $.byTag(select, "option"))
				if (o !== this && $.formGet(o, "c"))
					$.formSet(o, "c", false);
		$.formSet(this, "c", !!v);
	},
	get index() {
		const select = this.closest("select");
		return select === null ? 0 : $.byTag(select, "option")
			.indexOf(this);
	}
});
html("HTMLDataListElement", "datalist", {}, {
	get options() {
		return liveList(HTMLCollection, () => $.byTag(this, "option"));
	}
});
html("HTMLFieldSetElement", "fieldset", { text: "name", flag: "disabled" }, {
	get type() { return "fieldset"; },
	get elements() {
		return liveList(HTMLCollection, () => $.queryAll(this, LISTED));
	}
});
html("HTMLLegendElement", "legend", { text: "align" }, {
	get form() { return formOf(this); }
});
html("HTMLLabelElement", "label", { text: "htmlFor:for" }, {
	get form() { return this.control && this.control.form; },
	get control() {
		const id = this.getAttribute("for");
		if (id !== null)
			return this.ownerDocument.getElementById(id);
		return this.querySelector("button,input:not([type=hidden])," +
			"meter,output,progress,select,textarea");
	}
});
html("HTMLOutputElement", "output", { text: "name" }, {
	get type() { return "output"; },
	get value() { return this.textContent; },
	set value(v) { this.textContent = v; }
});
html("HTMLProgressElement", "progress", {}, {
	get value() { return +this.getAttribute("value") || 0; },
	set value(v) { this.setAttribute("value", +v); },
	get max() { return +this.getAttribute("max") || 1; },
	set max(v) { this.setAttribute("max", +v); },
	get position() {
		return this.hasAttribute("value") ? this.value / this.max : -1;
	}
});
html("HTMLMeterElement", "meter", {}, {
	get value() { return +this.getAttribute("value") || 0; },
	set value(v) { this.setAttribute("value", +v); },
	get min() { return +this.getAttribute("min") || 0; },
	get max() { return +this.getAttribute("max") || 1; }
});
for (const name of ["Input", "TextArea", "Button", "Select", "FieldSet",
		"Output"])
	extend(htmlClasses["HTML" + name + "Element"], CONTROL);
extend(HTMLInputElement, EDITABLE);
extend(htmlClasses.HTMLTextAreaElement, EDITABLE);

/** Get the radio buttons that belong together. */
function radioGroup(e) {
	const name = e.getAttribute("name");
	if (!name)
		return [e];
	const form = formOf(e);
	return $.byTag(e.getRootNode(), "input").filter(o =>
		o.type === "radio" && o.getAttribute("name") === name &&
		formOf(o) === form);
}

/** Find a window by the name of its frame. */
function frameNamed(name) {
	if (!name || /^_(self|blank)$/i.test(name))
		return null;
	if (/^_parent$/i.test(name))
		return window.parent;
	if (/^_top$/i.test(name))
		return window.top;
	const frame = $.byTag(document, "iframe").find(f => f.name === name);
	return frame ? frame.contentWindow : null;
}

/** Send a click and do what the element does on a click. */
function clickElement(target, e) {
	const from = target.nodeType === 1 ? target : target.parentElement;
	const near = from && from.closest("a[href],area[href],button,input," +
		"label,summary");
	const active = e.bubbles || near === target ? near : null;
	const box = active !== null && active.localName === "input" &&
		!active.disabled ? active : null;
	const type = box ? box.type : "";
	let undo = null;
	if (type === "checkbox") {
		const old = box.checked;
		box.checked = !old;
		undo = () => { box.checked = old; };
	} else if (type === "radio") {
		const old = radioGroup(box).find(o => o.checked);
		box.checked = true;
		undo = () => {
			box.checked = false;
			if (old)
				old.checked = true;
		};
	}
	let sent = false;
	try {
		if (!dispatchEvent(target, e))
			return false;
		sent = true;
	} finally {
		if (!sent && undo !== null)
			undo();
	}
	if (undo !== null) {
		if (box.isConnected) {
			fire(box, "input", { bubbles: true });
			fire(box, "change", { bubbles: true });
		}
		return true;
	}
	if (active === null || active.disabled || !active.isConnected)
		return true;
	switch (active.localName) {
	case "a":
	case "area":
		(frameNamed(active.target) || window).location.href =
			active.href;
		break;
	case "label": {
		const control = active.control;
		if (control && !control.contains(target)) {
			moveFocus(control);
			control.click();
		}
		break;
	}
	case "summary":
		if (active.parentElement &&
				active.parentElement.localName === "details") {
			active.parentElement.open = !active.parentElement.open;
			fire(active.parentElement, "toggle");
		}
		break;
	default: {
		if ((active.localName === "button" || /^(button|submit|image|reset)$/
				.test(active.type)) && usePopoverButton(active))
			break;
		const form = formOf(active);
		if (form === null)
			break;
		if (active.type === "submit" || active.type === "image")
			submitForm(form, active);
		else if (active.type === "reset")
			form.reset();
	}
	}
	return true;
}

/** Tell if the user can type in an element. */
function isTextField(e) {
	return e.localName === "textarea" || (e.localName === "input" &&
		!/^(submit|button|reset|image|checkbox|radio|file|hidden)$/
		.test(e.type));
}

/** Tell the page that the user is done with a changed text. */
function commitText(e) {
	const doc = $.data(document);
	const old = doc.focusText;
	if (typeof old !== "string" || !isTextField(e) || e.value === old)
		return;
	doc.focusText = e.value;
	fire(e, "change", { bubbles: true });
}

/** Give the focus to the next element, or the one before. */
function stepFocus(back) {
	const list = [...document.querySelectorAll("a[href],button,input," +
		"select,textarea,[tabindex]")].filter(e => isFocusable(e) &&
		e.tabIndex >= 0 && e.type !== "hidden" && $.rect(e) !== null);
	const old = $.data(document).focus;
	const i = list.indexOf(old);
	const next = list[back ? (i < 0 ? list.length : i) - 1 : i + 1] || null;
	moveFocus(next);
	if (next !== null)
		next.scrollIntoView({ block: "nearest" });
	return list.length > 0;
}

/** Send the form of a text field, as its first button would. */
function submitFrom(field) {
	const form = formOf(field);
	commitText(field);
	if (form === null)
		return;
	const controls = controlsOf(form);
	const button = controls.find(e => e.type === "submit" ||
		e.type === "image");
	if (button)
		button.click();
	else if (controls.filter(isTextField).length === 1)
		submitForm(form, null);
}

/** Move the focus and tell the page. */
function moveFocus(e, quiet) {
	const doc = $.data(document);
	const old = doc.focus || null;
	if (e === old || (e !== null && (!isFocusable(e) || !e.isConnected ||
			!isDrawn(e))))
		return;
	doc.focus = e;
	$.focused(e);
	planCaret();
	if (old !== null && old.isConnected) {
		commitText(old);
		fire(old, "blur", { relatedTarget: e }, FocusEvent);
		fire(old, "focusout", { bubbles: true, relatedTarget: e },
			FocusEvent);
	}
	if (e === null || doc.focus !== e)
		return;
	doc.focusText = isTextField(e) ? e.value : null;
	if (!quiet)
		$.focus(e);
	focusText(e);
	fire(e, "focus", { relatedTarget: old }, FocusEvent);
	fire(e, "focusin", { bubbles: true, relatedTarget: old }, FocusEvent);
}

/* SVG */

class SVGElement extends Element {
	get style() { return styleOf(this); }
	get className() {
		const e = this;
		return { get baseVal() { return e.getAttribute("class") || ""; },
			set baseVal(v) { e.setAttribute("class", v); },
			get animVal() { return e.getAttribute("class") || ""; }
		};
	}
	get ownerSVGElement() {
		return this.parentElement && this.parentElement.closest("svg");
	}
	get viewportElement() { return this.ownerSVGElement; }
	get dataset() { return Object.getOwnPropertyDescriptor(
		HTMLElement.prototype, "dataset").get.call(this); }
	focus() {}
	blur() {}
}
defineHandlers(SVGElement.prototype, HANDLERS);
class SVGGraphicsElement extends SVGElement {
	getBBox() {
		const box = svgBox(this) ?? [0, 0, 0, 0];
		return new DOMRect(box[0], box[1], box[2] - box[0],
			box[3] - box[1]);
	}
	getCTM() { return svgMatrixOf(this, false); }
	getScreenCTM() { return svgMatrixOf(this, true); }
}
class SVGSVGElement extends SVGGraphicsElement {
	createSVGRect() { return new DOMRect(); }
	createSVGPoint() { return new DOMPoint(); }
	createSVGMatrix() { return new DOMMatrix(); }
}

/** Get the size of the view of an svg element and the place of its content. */
function svgView(e) {
	const r = $.rect(e);
	if (!(e instanceof SVGElement) && (r === null || r[2] === 0)) {
		const [w, h] = $.windowSize();
		return { w, h, m: [1, 0, 0, 1, 0, 0] };
	}
	const inner = r === null || r[2] === 0;
	const part = (name, whole) => /%\s*$/.test(e.getAttribute(name)) ||
		!e.hasAttribute(name) ? whole : svgLength(e, name);
	const above = inner ? svgView(e.ownerSVGElement ?? document.body) :
		null;
	const w = inner ? part("width", above.w) : r[2] - r[5] - r[7] - r[9] -
		r[11];
	const box = (e.getAttribute("viewBox") ?? "").trim().split(/[\s,]+/)
		.map(Number);
	const h = !inner ? r[3] - r[4] - r[6] - r[8] - r[10] :
		part("height", r === null ? above.h : box[2] > 0 ? w * box[3] /
		box[2] : 150);
	const x = r === null ? svgLength(e, "x") : 0;
	const y = r === null ? svgLength(e, "y") : 0;
	if (box.length !== 4 || !box.every(Number.isFinite) || !(box[2] > 0 &&
			box[3] > 0))
		return { w, h, m: [1, 0, 0, 1, x, y] };
	const how = /^\s*(none|x(Min|Mid|Max)Y(Min|Mid|Max))(?:\s+(meet|slice))?/
		.exec(e.getAttribute("preserveAspectRatio") ?? "") ??
		[, "", "Mid", "Mid"];
	let kx = w / box[2], ky = h / box[3];
	if (how[1] !== "none")
		kx = ky = how[4] === "slice" ? Math.max(kx, ky) :
			Math.min(kx, ky);
	const at = { Min: 0, Mid: 0.5, Max: 1 };
	return { w: box[2], h: box[3], m: [kx, 0, 0, ky,
		x - box[0] * kx + (w - box[2] * kx) * (at[how[2]] ?? 0),
		y - box[1] * ky + (h - box[3] * ky) * (at[how[3]] ?? 0)] };
}

/** Get the matrix of the transform of an element of a drawing. */
function svgTransform(e) {
	const text = e.isConnected ? getComputedStyle(e).transform : "none";
	const own = text && text !== "none" ? text :
		(e.getAttribute("transform") ?? "").replace(
		/(rotate\()\s*([-+.\de]+)[\s,]+([-+.\de]+)[\s,]+([-+.\de]+)\s*\)/gi,
		"translate($3 $4) rotate($2) translate(-$3 -$4)");
	const m = new DOMMatrix();
	for (const [, name, list] of own.matchAll(/(\w+)\s*\(([^)]*)\)/g)) {
		const v = list.trim().split(/[\s,]+/).map(s =>
			parseFloat(s.replace(/^--/, "")));
		switch (name) {
		case "matrix":
			m.multiplySelf(new DOMMatrix(v));
			break;
		case "translate":
			m.translateSelf(v[0], v[1] ?? 0);
			break;
		case "scale":
			m.scaleSelf(v[0], v[1] ?? v[0]);
			break;
		case "rotate":
			m.rotateSelf(v[0]);
			break;
		case "skewX":
			m.skewXSelf(v[0]);
			break;
		case "skewY":
			m.skewYSelf(v[0]);
			break;
		}
	}
	return [m.a, m.b, m.c, m.d, m.e, m.f];
}

/** Get the matrix from an element to its view, or to the window. */
function svgMatrixOf(e, screen) {
	if (!e.isConnected)
		return null;
	let m = [1, 0, 0, 1, 0, 0];
	for (let n = e; n instanceof SVGElement; n = n.parentElement) {
		if (n.localName === "svg") {
			m = flatProduct(svgView(n).m, m);
			const r = $.rect(n);
			if (r !== null) {
				const at = $.bounds(n);
				return new DOMMatrix(screen ? flatProduct(
					[1, 0, 0, 1, at[0] + r[7] + r[11],
					at[1] + r[4] + r[8]], m) : m);
			}
			if (!screen)
				return new DOMMatrix(m);
		} else
			m = flatProduct(svgTransform(n), m);
	}
	return null;
}

/** Make a box around some boxes with a matrix for each. */
function svgUnion(parts) {
	const out = [Infinity, Infinity, -Infinity, -Infinity];
	for (const [b, m] of parts)
		for (const [x, y] of [[b[0], b[1]], [b[2], b[1]], [b[0], b[3]],
				[b[2], b[3]]]) {
			const u = m[0] * x + m[2] * y + m[4];
			const v = m[1] * x + m[3] * y + m[5];
			out[0] = Math.min(out[0], u);
			out[1] = Math.min(out[1], v);
			out[2] = Math.max(out[2], u);
			out[3] = Math.max(out[3], v);
		}
	return out[0] > out[2] ? null : out;
}

/** The "use" elements whose boxes are being found */
const usedNow = new Set();

/** Get the box of an element of a drawing in its own space, or null. */
function svgBox(e) {
	const n = name => svgLength(e, name);
	switch (e.localName) {
	case "rect":
	case "image":
	case "foreignObject":
		return [n("x"), n("y"), n("x") + n("width"),
			n("y") + n("height")];
	case "circle":
	case "ellipse": {
		const rx = e.localName === "circle" ? n("r") : n("rx");
		const ry = e.localName === "circle" ? n("r") : n("ry");
		return [n("cx") - rx, n("cy") - ry, n("cx") + rx, n("cy") + ry];
	}
	case "line":
		return [Math.min(n("x1"), n("x2")), Math.min(n("y1"), n("y2")),
			Math.max(n("x1"), n("x2")), Math.max(n("y1"), n("y2"))];
	case "polygon":
	case "polyline": {
		const v = (e.getAttribute("points") ?? "").trim()
			.split(/[\s,]+/).map(Number);
		const x = v.filter((_, i) => i % 2 === 0);
		const y = v.filter((_, i) => i % 2 === 1);
		return y.length === 0 ? null : [Math.min(...x), Math.min(...y),
			Math.max(...x), Math.max(...y)];
	}
	case "path": {
		const path = new PathData();
		addSvgPath(path, e.getAttribute("d") ?? "");
		return path.n === 0 ? null : svgPathBox(path.p.subarray(0,
			path.n));
	}
	case "text":
	case "tspan":
		return svgTextBox(e);
	case "use": {
		const name = e.getAttribute("href") ??
			e.getAttribute("xlink:href") ?? "";
		const to = name.startsWith("#") ?
			e.ownerDocument.getElementById(name.slice(1)) : null;
		if (!(to instanceof SVGElement) || usedNow.has(e))
			return null;
		usedNow.add(e);
		let box;
		try {
			box = svgBox(to);
		} finally {
			usedNow.delete(e);
		}
		return box && svgUnion([[box, flatProduct([1, 0, 0, 1, n("x"),
			n("y")], svgTransform(to))]]);
	}
	case "svg":
	case "g":
	case "a":
	case "switch":
		return svgUnion([...e.children].filter(c => c instanceof
			SVGGraphicsElement && c.localName !== "defs").map(c =>
			[svgBox(c), c.localName === "svg" ? svgView(c).m :
			svgTransform(c)]).filter(p => p[0] !== null));
	}
	return null;
}

/** Get the exact box of a path, with the turning points of its curves. */
function svgPathBox(p) {
	const out = [Infinity, Infinity, -Infinity, -Infinity];
	const add = (x, y) => {
		out[0] = Math.min(out[0], x);
		out[1] = Math.min(out[1], y);
		out[2] = Math.max(out[2], x);
		out[3] = Math.max(out[3], y);
	};
	let x = 0, y = 0;
	for (let i = 0; i < p.length;) {
		const kind = p[i++];
		if (kind === 1)
			continue;
		if (kind === 3) {
			const v = [x, y, ...p.subarray(i, i + 6)];
			const at = (k, t) => (1 - t) ** 3 * v[k] + 3 * t *
				(1 - t) ** 2 * v[k + 2] + 3 * t * t * (1 - t) *
				v[k + 4] + t ** 3 * v[k + 6];
			for (const k of [0, 1]) {
				const a = v[k + 6] - 3 * v[k + 4] + 3 * v[k + 2] -
					v[k];
				const b = 2 * (v[k + 4] - 2 * v[k + 2] + v[k]);
				const c = v[k + 2] - v[k];
				const d = Math.sqrt(b * b - 4 * a * c);
				for (const t of Math.abs(a) < 1e-9 ? [-c / b] :
						[(-b + d) / 2 / a, (-b - d) / 2 / a])
					if (t > 0 && t < 1)
						add(at(0, t), at(1, t));
			}
			i += 4;
		}
		add(x = p[i], y = p[i + 1]);
		i += 2;
	}
	return out[0] > out[2] ? null : out;
}

/** Get the box of a text of a drawing. */
function svgTextBox(e) {
	const text = e.textContent.trim();
	if (text === "" || !e.isConnected)
		return null;
	const s = getComputedStyle(e);
	const size = parseFloat(s.fontSize) || 16;
	const families = s.fontFamily.split(",").map(f => f.trim()
		.replace(/^["']|["']$/g, "") + "\n").join("");
	const [width, ascent, descent] = $.canvasMeasure(e, families, size,
		+s.fontWeight || 400, s.fontStyle === "italic" ? 1 : 0, 0, 0, 0,
		text.replace(/\s+/g, " "));
	const own = e.hasAttribute("x") || e.localName === "text" ? e :
		e.parentElement;
	const x = svgLength(own, "x") + svgLength(e, "dx") - width *
		({ middle: 0.5, end: 1 }[s.textAnchor] ?? 0);
	const y = svgLength(own, "y") + svgLength(e, "dy");
	return [x, y - ascent, x + width, y + descent];
}

/** Get the place of an element of a drawing in the window, or null. */
function svgBounds(e) {
	if (!(e instanceof SVGGraphicsElement) || !e.isConnected)
		return null;
	const box = svgBox(e), m = box && svgMatrixOf(e, true);
	if (!m)
		return null;
	if (e instanceof SVGGeometryElement) {
		const s = getComputedStyle(e);
		const more = s.stroke === "none" ? 0 :
			parseFloat(s.strokeWidth) / 2 || 0;
		box[0] -= more;
		box[1] -= more;
		box[2] += more;
		box[3] += more;
	}
	const r = svgUnion([[box, [m.a, m.b, m.c, m.d, m.e, m.f]]]);
	return [r[0], r[1], r[2] - r[0], r[3] - r[1]];
}

/** Read a length of SVG in pixels. */
function svgLength(e, name) {
	const m = /^\s*([-+]?[\d.]+(?:e[-+]?\d+)?)\s*([a-z%]*)/i.exec(
		e.getAttribute(name) || "");
	if (m === null)
		return 0;
	const unit = m[2].toLowerCase();
	const units = { "": 1, px: 1, in: 96, cm: 96 / 2.54, mm: 96 / 25.4,
		pt: 96 / 72, pc: 16 };
	if (units[unit] !== undefined)
		return m[1] * units[unit];
	if (unit === "%") {
		const view = e.ownerSVGElement;
		if (view === null || !e.isConnected)
			return 0;
		const { w, h } = svgView(view);
		return m[1] / 100 * (/^(x|w|cx|rx|dx)/.test(name) ? w :
			/^(y|h|cy|ry|dy)/.test(name) ? h :
			Math.hypot(w, h) / Math.SQRT2);
	}
	const size = of => of !== null && of.isConnected && parseFloat(
		getComputedStyle(of).fontSize) || 16;
	const view = $.windowSize();
	return m[1] * ({ vw: view[0] / 100, vh: view[1] / 100,
		rem: unit === "rem" ? size(document.documentElement) : 0
		}[unit] ?? size(e) * (unit === "em" ? 1 : 0.5));
}

/** Define the lengths of a kind of SVG element. */
function svgLengths(Class, names) {
	for (const name of names.split(" "))
		Object.defineProperty(Class.prototype, name, {
			get() {
				const e = this;
				const at = {
					get value() { return svgLength(e, name); },
					set value(v) { e.setAttribute(name, v); },
					get valueAsString() {
						return e.getAttribute(name) || "0";
					}, unitType: 1
				};
				return { baseVal: at, animVal: at };
			}, enumerable: true, configurable: true
		});
}
class SVGGeometryElement extends SVGGraphicsElement {}
class SVGTextContentElement extends SVGGraphicsElement {
	getNumberOfChars() { return this.textContent.length; }
	getComputedTextLength() {
		return this.getBoundingClientRect().width;
	}
}
const svgClasses = { SVGGeometryElement, SVGTextContentElement };
for (const [name, tagName, Base, lengths] of [
		["SVGRectElement", "rect", SVGGeometryElement,
			"x y width height rx ry"],
		["SVGCircleElement", "circle", SVGGeometryElement, "cx cy r"],
		["SVGEllipseElement", "ellipse", SVGGeometryElement,
			"cx cy rx ry"],
		["SVGLineElement", "line", SVGGeometryElement, "x1 y1 x2 y2"],
		["SVGPathElement", "path", SVGGeometryElement, ""],
		["SVGPolygonElement", "polygon", SVGGeometryElement, ""],
		["SVGPolylineElement", "polyline", SVGGeometryElement, ""],
		["SVGTextElement", "text", SVGTextContentElement, ""],
		["SVGTSpanElement", "tspan", SVGTextContentElement, ""],
		["SVGImageElement", "image", SVGGraphicsElement,
			"x y width height"],
		["SVGUseElement", "use", SVGGraphicsElement,
			"x y width height"],
		["SVGGElement", "g", SVGGraphicsElement, ""],
		["SVGDefsElement", "defs", SVGGraphicsElement, ""]]) {
	const Class = { [name]: class extends Base {} }[name];
	if (lengths !== "")
		svgLengths(Class, lengths);
	svgClasses[name] = Class;
	protos["svg:" + tagName] = Class.prototype;
}
svgLengths(SVGSVGElement, "x y width height");
protos["?svg"] = SVGGraphicsElement.prototype;
protos["svg:svg"] = SVGSVGElement.prototype;

expose(htmlClasses);
tag(...Object.values(htmlClasses), SVGElement, SVGGraphicsElement,
	SVGSVGElement, ...Object.values(svgClasses));
expose(svgClasses);
expose({ SVGElement, SVGGraphicsElement, SVGSVGElement });

/** Make a function that creates an element with "new". */
function factory(name, Class, make) {
	make.prototype = Class.prototype;
	Object.defineProperty(make, "name", { value: name });
	expose({ [name]: make });
}
factory("Image", htmlClasses.HTMLImageElement, function (width, height) {
	const e = document.createElement("img");
	if (width !== undefined)
		e.width = width;
	if (height !== undefined)
		e.height = height;
	return e;
});
factory("Option", htmlClasses.HTMLOptionElement, function (text = "", value,
		selected, now) {
	const e = document.createElement("option");
	if (text !== "")
		e.textContent = text;
	if (value !== undefined)
		e.value = value;
	if (selected)
		e.defaultSelected = true;
	if (now)
		e.selected = true;
	return e;
});
factory("Audio", htmlClasses.HTMLAudioElement, function (src) {
	const e = document.createElement("audio");
	if (src !== undefined)
		e.src = src;
	return e;
});
