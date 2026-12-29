/*
 * This file is part of NetSurf, http://www.netsurf-browser.org/
 *
 * NetSurf is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; version 2 of the License.
 */


/* crypto.subtle */

const HASHES = { "SHA-1": 20, "SHA-256": 32, "SHA-384": 48, "SHA-512": 64 };
const CURVES = { "P-256": 32, "P-384": 48, "P-521": 66 };
const HASH_BLOCK = { "SHA-1": 512, "SHA-256": 512, "SHA-384": 1024,
	"SHA-512": 1024 };
const CIPHERS = ["AES-CBC", "AES-CTR", "AES-GCM", "AES-KW"];
const RSA_KINDS = ["RSASSA-PKCS1-v1_5", "RSA-PSS", "RSA-OAEP"];
const CURVE_KINDS = ["ECDSA", "ECDH"];
const JWK_HASH = { "SHA-1": "1", "SHA-256": "256", "SHA-384": "384",
	"SHA-512": "512" };
const RSA_NUMBERS = ["n", "e", "d", "p", "q", "dp", "dq", "qi"];

const keySecret = new WeakMap();

/** Make an exception of the web interfaces by name. */
function namedError(name, text = "") {
	return new DOMException(text || "The operation failed", name);
}

class CryptoKey {
	constructor(key, data) {
		if (key !== STATE)
			illegal();
		keySecret.set(this, data);
	}
	get type() { return keySecret.get(this).type; }
	get extractable() { return keySecret.get(this).extractable; }
	get algorithm() { return keySecret.get(this).algorithm; }
	get usages() { return keySecret.get(this).usages; }
}

/** Make a key object. */
function makeKey(type, extractable, algorithm, usages, bytes) {
	return new CryptoKey(STATE, { type, extractable: !!extractable,
		algorithm, usages: [...new Set(usages)], bytes });
}

/** Call the native part and turn its result to bytes. */
function secure(what, name, hash, number, ...bytes) {
	const got = $.crypto(what, name, hash, number, ...bytes);
	if (got === null)
		throw namedError("OperationError");
	return got instanceof ArrayBuffer ? new Uint8Array(got) : got;
}

/** Copy the bytes of an argument. */
function takeBytes(v) {
	if (!(v instanceof ArrayBuffer) && !ArrayBuffer.isView(v))
		throw new TypeError("Not a buffer");
	return bytesOf(v).slice();
}

/** Bring the name of an algorithm to its usual form. */
function algorithmOf(a) {
	const from = typeof a === "string" ? { name: a } : a;
	if (from === null || typeof from !== "object" ||
			from.name === undefined)
		throw new TypeError("Algorithm without a name");
	const name = String(from.name).toUpperCase();
	const known = [...Object.keys(HASHES), ...CIPHERS, ...RSA_KINDS,
		...CURVE_KINDS, "HMAC", "PBKDF2", "HKDF"].find(n =>
		n.toUpperCase() === name);
	if (known === undefined)
		throw namedError("NotSupportedError", "Unknown algorithm " +
			from.name);
	return { ...from, name: known };
}

/** Get the name of the hash of an algorithm. */
function hashOf(a) {
	if (a === undefined)
		throw new TypeError("Algorithm without a hash");
	const { name } = algorithmOf(a);
	if (!(name in HASHES))
		throw namedError("NotSupportedError");
	return name;
}

/** Get the data of a key after a check of its use. */
function useKey(key, name, usage) {
	const k = keySecret.get(key);
	if (k === undefined)
		throw new TypeError("Not a CryptoKey");
	if (k.algorithm.name !== name || !k.usages.includes(usage))
		throw namedError("InvalidAccessError");
	return k;
}

/** Write bytes in the base64 of web addresses. */
function toBase64URL(bytes) {
	return window.btoa(Array.from(bytes, b => String.fromCharCode(b))
		.join("")).replace(/\+/g, "-").replace(/\//g, "_")
		.replace(/=+$/, "");
}

/** Read the base64 of web addresses. */
function fromBase64URL(text) {
	if (typeof text !== "string" || /[^\w-]/.test(text))
		throw namedError("DataError");
	return Uint8Array.from(window.atob(text.replace(/-/g, "+")
		.replace(/_/g, "/")), c => c.charCodeAt(0));
}

const USES = {
	"HMAC": ["sign", "verify"], "ECDSA": ["sign", "verify"],
	"RSASSA-PKCS1-v1_5": ["sign", "verify"], "RSA-PSS": ["sign", "verify"],
	"RSA-OAEP": ["encrypt", "decrypt", "wrapKey", "unwrapKey"],
	"AES-CBC": ["encrypt", "decrypt", "wrapKey", "unwrapKey"],
	"AES-CTR": ["encrypt", "decrypt", "wrapKey", "unwrapKey"],
	"AES-GCM": ["encrypt", "decrypt", "wrapKey", "unwrapKey"],
	"AES-KW": ["wrapKey", "unwrapKey"], "ECDH": ["deriveKey", "deriveBits"],
	"PBKDF2": ["deriveKey", "deriveBits"], "HKDF": ["deriveKey",
	"deriveBits"]
};
const PUBLIC_USES = ["verify", "encrypt", "wrapKey"];

/** Check the uses of a new key. */
function checkUses(name, usages) {
	if (!usages.every(u => USES[name] !== undefined &&
			USES[name].includes(u)))
		throw namedError("SyntaxError", "A key cannot be used so");
}

/** Describe the numbers of an RSA key as its algorithm. */
function describeRSA(a, der, secret) {
	const [n, e] = $.crypto("parts", "RSA", "", secret ? 1 : 0, der) || [];
	if (n === undefined)
		throw namedError("DataError");
	return { name: a.name, modulusLength: n.byteLength * 8,
		publicExponent: new Uint8Array(e), hash: { name:
		hashOf(a.hash) } };
}

/** Read a key in one of the formats. */
function readKey(format, data, a, extractable, usages) {
	const { name } = a;
	checkUses(name, usages);
	const jwk = format === "jwk" ? data : null;
	if (jwk !== null && (typeof jwk !== "object" || (jwk.ext === false &&
			extractable)))
		throw namedError("DataError");
	if (RSA_KINDS.includes(name) || CURVE_KINDS.includes(name)) {
		const rsa = RSA_KINDS.includes(name);
		const kind = rsa ? "RSA" : String(a.namedCurve);
		if (!rsa && !(kind in CURVES))
			throw namedError("NotSupportedError");
		let secret = format === "pkcs8", der;
		if (jwk !== null) {
			secret = jwk.d !== undefined;
			if (jwk.kty !== (rsa ? "RSA" : "EC") || (!rsa &&
					jwk.crv !== kind))
				throw namedError("DataError");
			const parts = rsa ? RSA_NUMBERS.slice(0, secret ? 8 :
				2).map(p => fromBase64URL(jwk[p])) :
				[joinBytes([new Uint8Array([4]),
				fromBase64URL(jwk.x), fromBase64URL(jwk.y)]),
				...(secret ? [fromBase64URL(jwk.d)] : [])];
			der = $.crypto("build", kind, "", 0, ...parts);
		} else if (format === "raw" && !rsa) {
			der = $.crypto("build", kind, "", 0, takeBytes(data));
		} else if (format === "pkcs8" || format === "spki") {
			der = $.crypto("key", kind, "", secret ? 1 : 0,
				takeBytes(data));
		} else {
			throw namedError("NotSupportedError");
		}
		if (!der)
			throw namedError("DataError");
		der = new Uint8Array(der);
		const allowed = USES[name].filter(u => name === "ECDH" ?
			secret : PUBLIC_USES.includes(u) !== secret);
		if (!usages.every(u => allowed.includes(u)) || (secret &&
				usages.length === 0))
			throw namedError("SyntaxError");
		return makeKey(secret ? "private" : "public", extractable, rsa ?
			describeRSA(a, der, secret) : { name, namedCurve: kind },
			usages, der);
	}
	if (jwk !== null ? jwk.kty !== "oct" : format !== "raw")
		throw namedError(jwk !== null ? "DataError" :
			"NotSupportedError");
	const bytes = jwk !== null ? fromBase64URL(jwk.k) : takeBytes(data);
	if (usages.length === 0)
		throw namedError("SyntaxError");
	if (name === "PBKDF2" || name === "HKDF") {
		if (extractable)
			throw namedError("SyntaxError");
		return makeKey("secret", false, { name }, usages, bytes);
	}
	if (name === "HMAC") {
		if (bytes.length === 0)
			throw namedError("DataError");
		return makeKey("secret", extractable, { name, hash: { name:
			hashOf(a.hash) }, length: a.length || bytes.length *
			8 }, usages, bytes);
	}
	if (!CIPHERS.includes(name))
		throw namedError("NotSupportedError");
	if (![16, 24, 32].includes(bytes.length))
		throw namedError("DataError");
	return makeKey("secret", extractable, { name, length: bytes.length *
		8 }, usages, bytes);
}

/** Write a key in one of the formats. */
function writeKey(format, key) {
	const k = keySecret.get(key);
	if (k === undefined)
		throw new TypeError("Not a CryptoKey");
	if (!k.extractable)
		throw namedError("InvalidAccessError");
	const { name } = k.algorithm, rsa = RSA_KINDS.includes(name);
	const secret = k.type === "private", curve = k.algorithm.namedCurve;
	const numbers = () => secure("parts", rsa ? "RSA" : curve, "", secret ?
		1 : 0, k.bytes).map(b => new Uint8Array(b));
	if (format === "jwk") {
		const out = { key_ops: [...k.usages], ext: true };
		if (k.type === "secret") {
			out.kty = "oct";
			out.k = toBase64URL(k.bytes);
			out.alg = name === "HMAC" ? "HS" + JWK_HASH[
				k.algorithm.hash.name] : "A" + k.bytes.length *
				8 + name.slice(4);
			return out;
		}
		const names = rsa ? RSA_NUMBERS : ["x", "y", "d"];
		numbers().forEach((n, i) => {
			out[names[i]] = toBase64URL(n);
		});
		out.kty = rsa ? "RSA" : "EC";
		if (!rsa) {
			out.crv = curve;
			return out;
		}
		const hash = k.algorithm.hash.name;
		out.alg = name === "RSA-OAEP" ? "RSA-OAEP" + (hash === "SHA-1" ?
			"" : "-" + JWK_HASH[hash]) : (name === "RSA-PSS" ?
			"PS" : "RS") + JWK_HASH[hash];
		return out;
	}
	if (format === "raw" && k.type === "secret")
		return k.bytes.slice().buffer;
	if (format === "raw" && k.type === "public" && !rsa)
		return joinBytes([new Uint8Array([4]), ...numbers()]).buffer;
	if (format !== (secret ? "pkcs8" : "spki") || k.type === "secret")
		throw namedError(["raw", "pkcs8", "spki"].includes(format) ?
			"InvalidAccessError" : "NotSupportedError");
	return k.bytes.slice().buffer;
}

/** Make a key or a pair of keys. */
function createKey(a, extractable, usages) {
	const { name } = a;
	checkUses(name, usages);
	if (name === "HMAC") {
		const hash = hashOf(a.hash);
		const length = a.length === undefined ? HASH_BLOCK[hash] :
			Number(a.length);
		if (!(length > 0) || usages.length === 0)
			throw namedError(length > 0 ? "SyntaxError" :
				"OperationError");
		return makeKey("secret", extractable, { name, hash: { name:
			hash }, length }, usages, crypto.getRandomValues(
			new Uint8Array(Math.ceil(length / 8))));
	}
	if (CIPHERS.includes(name)) {
		if (![128, 192, 256].includes(Number(a.length)))
			throw namedError("OperationError");
		if (usages.length === 0)
			throw namedError("SyntaxError");
		return makeKey("secret", extractable, { name, length:
			Number(a.length) }, usages, crypto.getRandomValues(
			new Uint8Array(a.length / 8)));
	}
	const rsa = RSA_KINDS.includes(name);
	if (!rsa && !CURVE_KINDS.includes(name))
		throw namedError("NotSupportedError");
	if (!rsa && !(a.namedCurve in CURVES))
		throw namedError("NotSupportedError");
	const forPublic = name === "ECDH" ? [] : usages.filter(u =>
		PUBLIC_USES.includes(u));
	const forSecret = usages.filter(u => !forPublic.includes(u));
	if (forSecret.length === 0)
		throw namedError("SyntaxError");
	const hash = rsa ? hashOf(a.hash) : "";
	const der = rsa ? secure("make", "RSA", "", a.modulusLength,
		takeBytes(a.publicExponent)) : secure("make", a.namedCurve, "",
		0);
	const algorithm = () => rsa ? { name, modulusLength: a.modulusLength,
		publicExponent: takeBytes(a.publicExponent), hash: { name:
		hash } } : { name, namedCurve: a.namedCurve };
	return { publicKey: makeKey("public", true, algorithm(), forPublic,
		secure("key", "public", "", 1, der)), privateKey: makeKey(
		"private", extractable, algorithm(), forSecret, der) };
}

/** Encrypt or decrypt bytes. */
function runCipher(encrypt, a, k, data) {
	const what = encrypt ? "encrypt" : "decrypt";
	if (a.name === "RSA-OAEP") {
		if (k.type !== (encrypt ? "public" : "private"))
			throw namedError("InvalidAccessError");
		return secure(encrypt ? "seal" : "unseal", "",
			k.algorithm.hash.name, 0, k.bytes, a.label ===
			undefined ? new Uint8Array() : takeBytes(a.label), data)
			.buffer;
	}
	if (a.name === "AES-GCM") {
		const bits = a.tagLength === undefined ? 128 : a.tagLength;
		if (![32, 64, 96, 104, 112, 120, 128].includes(bits))
			throw namedError("OperationError");
		return secure(what, "GCM", "", bits / 8, k.bytes,
			takeBytes(a.iv), data, a.additionalData === undefined ?
			new Uint8Array() : takeBytes(a.additionalData)).buffer;
	}
	if (a.name === "AES-CBC" || a.name === "AES-CTR")
		return secure(what, a.name.slice(4), "", 0, k.bytes, takeBytes(
			a.name === "AES-CBC" ? a.iv : a.counter), data).buffer;
	throw namedError("NotSupportedError");
}

/** Get the parts of a signature that do not depend on the data. */
function signWith(a, k) {
	return a.name === "ECDSA" ? ["EC", hashOf(a.hash), 0] : a.name ===
		"RSA-PSS" ? ["PSS", k.algorithm.hash.name, a.saltLength] :
		["RSA", k.algorithm.hash.name, 0];
}

/** Make secret bits from a key. */
function derive(a, k, bits) {
	if (a.name === "ECDH") {
		const other = keySecret.get(a.public);
		if (other === undefined || other.type !== "public" ||
				k.type !== "private" || other.algorithm
				.namedCurve !== k.algorithm.namedCurve)
			throw namedError("InvalidAccessError");
		const all = secure("agree", "", "", 0, k.bytes, other.bytes);
		if (bits === null)
			return all;
		if (bits > all.length * 8)
			throw namedError("OperationError");
		return all.slice(0, Math.ceil(bits / 8));
	}
	if (bits === null || bits % 8 !== 0)
		throw namedError("OperationError");
	const hash = hashOf(a.hash), length = bits / 8;
	if (a.name === "PBKDF2") {
		if (!(a.iterations > 0))
			throw namedError("OperationError");
		return length === 0 ? new Uint8Array() : secure("stretch",
			String(length), hash, a.iterations, k.bytes,
			takeBytes(a.salt));
	}
	if (length > 255 * HASHES[hash])
		throw namedError("OperationError");
	const start = secure("hmac", "", hash, 0, takeBytes(a.salt), k.bytes);
	const info = takeBytes(a.info), parts = [];
	let last = new Uint8Array();
	for (let i = 1; (i - 1) * HASHES[hash] < length; i++) {
		last = secure("hmac", "", hash, 0, start, joinBytes([last, info,
			new Uint8Array([i])]));
		parts.push(last);
	}
	return joinBytes(parts).slice(0, length);
}

/** Get the length of a key that is made from other bits. */
function derivedLength(a) {
	if (a.name === "HMAC")
		return a.length === undefined ? HASH_BLOCK[hashOf(a.hash)] :
			a.length;
	return CIPHERS.includes(a.name) ? a.length : null;
}

class SubtleCrypto {
	constructor() { illegal(); }
	async digest(algorithm, data) {
		return secure("digest", "", hashOf(algorithm), 0,
			takeBytes(data)).buffer;
	}
	async generateKey(algorithm, extractable, usages) {
		return createKey(algorithmOf(algorithm), extractable,
			[...usages]);
	}
	async importKey(format, data, algorithm, extractable, usages) {
		return readKey(format, data, algorithmOf(algorithm),
			extractable, [...usages]);
	}
	async exportKey(format, key) { return writeKey(format, key); }
	async encrypt(algorithm, key, data) {
		const a = algorithmOf(algorithm);
		return runCipher(true, a, useKey(key, a.name, "encrypt"),
			takeBytes(data));
	}
	async decrypt(algorithm, key, data) {
		const a = algorithmOf(algorithm);
		return runCipher(false, a, useKey(key, a.name, "decrypt"),
			takeBytes(data));
	}
	async sign(algorithm, key, data) {
		const a = algorithmOf(algorithm);
		const k = useKey(key, a.name, "sign"), bytes = takeBytes(data);
		if (a.name === "HMAC")
			return secure("hmac", "", k.algorithm.hash.name, 0,
				k.bytes, bytes).buffer;
		return secure("sign", ...signWith(a, k), k.bytes, bytes).buffer;
	}
	async verify(algorithm, key, signature, data) {
		const a = algorithmOf(algorithm);
		const k = useKey(key, a.name, "verify");
		const given = takeBytes(signature), bytes = takeBytes(data);
		if (a.name !== "HMAC")
			return $.crypto("verify", ...signWith(a, k), k.bytes,
				bytes, given);
		const right = secure("hmac", "", k.algorithm.hash.name, 0,
			k.bytes, bytes);
		let wrong = right.length ^ given.length;
		right.forEach((b, i) => { wrong |= b ^ given[i]; });
		return wrong === 0;
	}
	async deriveBits(algorithm, key, length = null) {
		const a = algorithmOf(algorithm);
		return derive(a, useKey(key, a.name, "deriveBits"), length)
			.slice().buffer;
	}
	async deriveKey(algorithm, key, type, extractable, usages) {
		const a = algorithmOf(algorithm), to = algorithmOf(type);
		return readKey("raw", derive(a, useKey(key, a.name,
			"deriveKey"), derivedLength(to)), to, extractable,
			[...usages]);
	}
	async wrapKey(format, key, wrapping, algorithm) {
		const a = algorithmOf(algorithm);
		const k = useKey(wrapping, a.name, "wrapKey");
		const out = writeKey(format, key);
		const bytes = format === "jwk" ? bytesOf(JSON.stringify(out)) :
			new Uint8Array(out);
		return a.name === "AES-KW" ? secure("wrap", "", "", 0, k.bytes,
			bytes).buffer : runCipher(true, a, k, bytes);
	}
	async unwrapKey(format, data, wrapping, algorithm, type, extractable,
			usages) {
		const a = algorithmOf(algorithm), bytes = takeBytes(data);
		const k = useKey(wrapping, a.name, "unwrapKey");
		const out = a.name === "AES-KW" ? secure("unwrap", "", "", 0,
			k.bytes, bytes) : new Uint8Array(runCipher(false, a, k,
			bytes));
		return readKey(format, format === "jwk" ? JSON.parse(
			textOf(out)) : out, algorithmOf(type), extractable,
			[...usages]);
	}
}

class Crypto {
	constructor() { illegal(); }
}
tag(Crypto, SubtleCrypto, CryptoKey);
const subtle = Object.create(SubtleCrypto.prototype);
for (const name of ["getRandomValues", "randomUUID"]) {
	hide(Crypto.prototype, name, crypto[name]);
	delete crypto[name];
}
Object.defineProperty(Crypto.prototype, "subtle", { configurable: true,
	enumerable: true, get: () => window.isSecureContext ? subtle :
	undefined });
Object.setPrototypeOf(crypto, Crypto.prototype);
expose({ Crypto, SubtleCrypto, CryptoKey });
