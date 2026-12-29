/*
 * This file is part of NetSurf, http://www.netsurf-browser.org/
 *
 * NetSurf is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; version 2 of the License.
 */


/**
 * \file
 * Cryptography for the scripts of the browser, made with OpenSSL.
 *
 * There is one service: $.crypto(what, name, hash, number, ...bytes). Keys are
 * raw bytes, PKCS #8 for private keys and SubjectPublicKeyInfo for public keys.
 * The result is null when the operation fails.
 */

#include <cstdlib>
#include <cstring>
#include <memory>
#include <string>
#include <vector>

#include <openssl/bn.h>
#include <openssl/core_names.h>
#include <openssl/ec.h>
#include <openssl/evp.h>
#include <openssl/hmac.h>
#include <openssl/param_build.h>
#include <openssl/rsa.h>
#include <openssl/x509.h>

#include <js/Array.h>
#include <js/ArrayBuffer.h>
#include <js/Conversions.h>
#include <js/experimental/TypedData.h>
#include <jsapi.h>

#include "crypto_script.h"

typedef std::vector<unsigned char> bytes;

/** Frees the objects of OpenSSL. */
struct freer {
	void operator()(EVP_PKEY *p) const { EVP_PKEY_free(p); }
	void operator()(EVP_PKEY_CTX *p) const { EVP_PKEY_CTX_free(p); }
	void operator()(EVP_MD_CTX *p) const { EVP_MD_CTX_free(p); }
	void operator()(EVP_CIPHER_CTX *p) const { EVP_CIPHER_CTX_free(p); }
	void operator()(PKCS8_PRIV_KEY_INFO *p) const
	{
		PKCS8_PRIV_KEY_INFO_free(p);
	}
	void operator()(BIGNUM *p) const { BN_clear_free(p); }
	void operator()(OSSL_PARAM_BLD *p) const { OSSL_PARAM_BLD_free(p); }
	void operator()(OSSL_PARAM *p) const { OSSL_PARAM_free(p); }
	void operator()(ECDSA_SIG *p) const { ECDSA_SIG_free(p); }
};
template <typename T> using owned = std::unique_ptr<T, freer>;
typedef owned<EVP_PKEY> key_ptr;

/** What a script asks for. */
struct request {
	std::string what, name, hash;
	int number = 0;
	std::vector<bytes> in;

	/** Get one of the inputs, empty if there are not so many. */
	const bytes &at(size_t i) const
	{
		static const bytes none;

		return i < in.size() ? in[i] : none;
	}
};

/** Read a private or a public key. */
static key_ptr read_key(const bytes &der, bool secret)
{
	const unsigned char *p = der.data();

	return key_ptr(secret ? d2i_AutoPrivateKey(nullptr, &p, der.size()) :
			d2i_PUBKEY(nullptr, &p, der.size()));
}

/** Write a private key as PKCS #8. */
static bool write_secret(EVP_PKEY *key, bytes &out)
{
	owned<PKCS8_PRIV_KEY_INFO> info(EVP_PKEY2PKCS8(key));
	unsigned char *der = nullptr;
	int length = info ? i2d_PKCS8_PRIV_KEY_INFO(info.get(), &der) : 0;

	if (length <= 0)
		return false;
	out.assign(der, der + length);
	OPENSSL_clear_free(der, length);
	return true;
}

/** Write a public key as SubjectPublicKeyInfo. */
static bool write_public(EVP_PKEY *key, bytes &out)
{
	unsigned char *der = nullptr;
	int length = i2d_PUBKEY(key, &der);

	if (length <= 0)
		return false;
	out.assign(der, der + length);
	OPENSSL_free(der);
	return true;
}

/** Compute the hash of some bytes. */
static bool digest(const request &r, bytes &out)
{
	const EVP_MD *md = EVP_get_digestbyname(r.hash.c_str());
	unsigned int length = 0;

	out.resize(EVP_MAX_MD_SIZE);
	if (md == nullptr || EVP_Digest(r.at(0).data(), r.at(0).size(),
			out.data(), &length, md, nullptr) != 1)
		return false;
	out.resize(length);
	return true;
}

/** Compute a keyed hash: key, data. */
static bool keyed_hash(const request &r, bytes &out)
{
	const EVP_MD *md = EVP_get_digestbyname(r.hash.c_str());
	unsigned int length = 0;

	out.resize(EVP_MAX_MD_SIZE);
	if (md == nullptr || HMAC(md, r.at(0).empty() ? out.data() :
			r.at(0).data(), r.at(0).size(), r.at(1).data(),
			r.at(1).size(), out.data(), &length) == nullptr)
		return false;
	out.resize(length);
	return true;
}

/** Encrypt or decrypt with AES: key, start value, data, more data. The number
 * is the length of the tag in bytes. */
static bool cipher(const request &r, bool encrypt, bytes &out)
{
	const bytes &key = r.at(0), &start = r.at(1), &data = r.at(2);
	bool gcm = r.name == "GCM";
	const EVP_CIPHER *type = EVP_get_cipherbyname(("AES-" +
			std::to_string(key.size() * 8) + "-" + r.name)
			.c_str());
	owned<EVP_CIPHER_CTX> c(EVP_CIPHER_CTX_new());
	size_t length = data.size(), tag = gcm ? r.number : 0;
	int n = 0, last = 0;

	if (type == nullptr || !c || tag > 16 || (!gcm && start.size() !=
			(size_t) EVP_CIPHER_get_iv_length(type)) ||
			(gcm && start.empty()) || (!encrypt && length < tag) ||
			EVP_CipherInit_ex(c.get(), type, nullptr, nullptr,
			nullptr, encrypt) != 1)
		return false;
	if (!encrypt)
		length -= tag;
	if (gcm && (EVP_CIPHER_CTX_ctrl(c.get(), EVP_CTRL_AEAD_SET_IVLEN,
			start.size(), nullptr) != 1 || (!encrypt &&
			EVP_CIPHER_CTX_ctrl(c.get(), EVP_CTRL_AEAD_SET_TAG,
			tag, (void *) (data.data() + length)) != 1)))
		return false;
	if (EVP_CipherInit_ex(c.get(), nullptr, nullptr, key.data(),
			start.data(), encrypt) != 1)
		return false;
	if (gcm && !r.at(3).empty() && EVP_CipherUpdate(c.get(), nullptr, &n,
			r.at(3).data(), r.at(3).size()) != 1)
		return false;
	out.resize(length + 32);
	n = 0;
	if ((length > 0 && EVP_CipherUpdate(c.get(), out.data(), &n,
			data.data(), length) != 1) ||
			EVP_CipherFinal_ex(c.get(), out.data() + n, &last) !=
			1)
		return false;
	out.resize(n + last + (encrypt ? tag : 0));
	return !gcm || !encrypt || EVP_CIPHER_CTX_ctrl(c.get(),
			EVP_CTRL_AEAD_GET_TAG, tag, out.data() + n + last) ==
			1;
}

/** Wrap or unwrap a key with AES: wrapping key, key. */
static bool wrap_key(const request &r, bool encrypt, bytes &out)
{
	const EVP_CIPHER *type = EVP_get_cipherbyname(("id-aes" +
			std::to_string(r.at(0).size() * 8) + "-wrap").c_str());
	owned<EVP_CIPHER_CTX> c(EVP_CIPHER_CTX_new());
	int n = 0, last = 0;

	if (type == nullptr || !c || r.at(1).empty())
		return false;
	EVP_CIPHER_CTX_set_flags(c.get(), EVP_CIPHER_CTX_FLAG_WRAP_ALLOW);
	out.resize(r.at(1).size() + 32);
	if (EVP_CipherInit_ex(c.get(), type, nullptr, r.at(0).data(), nullptr,
			encrypt) != 1 || EVP_CipherUpdate(c.get(), out.data(),
			&n, r.at(1).data(), r.at(1).size()) != 1 ||
			EVP_CipherFinal_ex(c.get(), out.data() + n, &last) !=
			1)
		return false;
	out.resize(n + last);
	return true;
}

/** Make a key from a password: password, salt. The name is the length and the
 * number says how often. */
static bool stretch(const request &r, bytes &out)
{
	const EVP_MD *md = EVP_get_digestbyname(r.hash.c_str());

	out.resize(atoi(r.name.c_str()));
	return md != nullptr && r.number > 0 && PKCS5_PBKDF2_HMAC(
			(const char *) r.at(0).data(), r.at(0).size(),
			r.at(1).data(), r.at(1).size(), r.number, md,
			out.size(), out.data()) == 1;
}

/** Make a key pair, the result is the private key. The first input is the
 * public exponent of an RSA key. */
static bool make_keys(const request &r, bytes &out)
{
	key_ptr key;

	if (r.name == "RSA") {
		owned<EVP_PKEY_CTX> c(EVP_PKEY_CTX_new_id(EVP_PKEY_RSA,
				nullptr));
		owned<BIGNUM> e(BN_bin2bn(r.at(0).data(), r.at(0).size(),
				nullptr));
		EVP_PKEY *made = nullptr;
		if (!c || !e || r.number < 1024 || r.number > 8192 ||
				EVP_PKEY_keygen_init(c.get()) != 1 ||
				EVP_PKEY_CTX_set_rsa_keygen_bits(c.get(),
				r.number) != 1 ||
				EVP_PKEY_CTX_set1_rsa_keygen_pubexp(c.get(),
				e.get()) != 1 || EVP_PKEY_keygen(c.get(),
				&made) != 1)
			return false;
		key.reset(made);
	} else {
		key.reset(EVP_EC_gen(r.name.c_str()));
	}
	return key && write_secret(key.get(), out);
}

/** Prepare the context of a signature. */
static bool set_padding(EVP_PKEY_CTX *c, const request &r)
{
	return r.name != "PSS" || (EVP_PKEY_CTX_set_rsa_padding(c,
			RSA_PKCS1_PSS_PADDING) == 1 &&
			EVP_PKEY_CTX_set_rsa_pss_saltlen(c, r.number) == 1);
}

/** Sign: private key, data. A signature with a curve is two numbers. */
static bool sign(const request &r, bytes &out)
{
	key_ptr key = read_key(r.at(0), true);
	const EVP_MD *md = EVP_get_digestbyname(r.hash.c_str());
	owned<EVP_MD_CTX> c(EVP_MD_CTX_new());
	EVP_PKEY_CTX *inner = nullptr;
	size_t length = 0;

	if (!key || !c || md == nullptr || EVP_DigestSignInit(c.get(), &inner,
			md, nullptr, key.get()) != 1 ||
			!set_padding(inner, r) || EVP_DigestSign(c.get(),
			nullptr, &length, r.at(1).data(), r.at(1).size()) != 1)
		return false;
	out.resize(length);
	if (EVP_DigestSign(c.get(), out.data(), &length, r.at(1).data(),
			r.at(1).size()) != 1)
		return false;
	out.resize(length);
	if (r.name != "EC")
		return true;
	const unsigned char *p = out.data();
	owned<ECDSA_SIG> pair(d2i_ECDSA_SIG(nullptr, &p, out.size()));
	int size = (EVP_PKEY_get_bits(key.get()) + 7) / 8;
	if (!pair)
		return false;
	bytes flat(size * 2);
	if (BN_bn2binpad(ECDSA_SIG_get0_r(pair.get()), flat.data(), size) !=
			size || BN_bn2binpad(ECDSA_SIG_get0_s(pair.get()),
			flat.data() + size, size) != size)
		return false;
	out = flat;
	return true;
}

/** Check a signature: public key, data, signature. */
static bool verify(const request &r)
{
	key_ptr key = read_key(r.at(0), false);
	const EVP_MD *md = EVP_get_digestbyname(r.hash.c_str());
	owned<EVP_MD_CTX> c(EVP_MD_CTX_new());
	EVP_PKEY_CTX *inner = nullptr;
	bytes given = r.at(2);

	if (!key || !c || md == nullptr)
		return false;
	if (r.name == "EC") {
		size_t size = (EVP_PKEY_get_bits(key.get()) + 7) / 8;
		owned<ECDSA_SIG> pair(ECDSA_SIG_new());
		unsigned char *der = nullptr;
		if (given.size() != size * 2 || !pair ||
				ECDSA_SIG_set0(pair.get(), BN_bin2bn(
				given.data(), size, nullptr), BN_bin2bn(
				given.data() + size, size, nullptr)) != 1)
			return false;
		int length = i2d_ECDSA_SIG(pair.get(), &der);
		if (length <= 0)
			return false;
		given.assign(der, der + length);
		OPENSSL_free(der);
	}
	return EVP_DigestVerifyInit(c.get(), &inner, md, nullptr, key.get()) ==
			1 && set_padding(inner, r) && EVP_DigestVerify(c.get(),
			given.data(), given.size(), r.at(1).data(),
			r.at(1).size()) == 1;
}

/** Encrypt or decrypt with an RSA key: key, label, data. */
static bool seal(const request &r, bool encrypt, bytes &out)
{
	key_ptr key = read_key(r.at(0), !encrypt);
	const EVP_MD *md = EVP_get_digestbyname(r.hash.c_str());
	owned<EVP_PKEY_CTX> c(key ? EVP_PKEY_CTX_new(key.get(), nullptr) :
			nullptr);
	const bytes &label = r.at(1), &data = r.at(2);
	size_t length = 0;

	if (!c || md == nullptr || (encrypt ? EVP_PKEY_encrypt_init(c.get()) :
			EVP_PKEY_decrypt_init(c.get())) != 1 ||
			EVP_PKEY_CTX_set_rsa_padding(c.get(),
			RSA_PKCS1_OAEP_PADDING) != 1 ||
			EVP_PKEY_CTX_set_rsa_oaep_md(c.get(), md) != 1 ||
			EVP_PKEY_CTX_set_rsa_mgf1_md(c.get(), md) != 1)
		return false;
	if (!label.empty()) {
		void *copy = OPENSSL_memdup(label.data(), label.size());
		if (copy == nullptr)
			return false;
		if (EVP_PKEY_CTX_set0_rsa_oaep_label(c.get(), copy,
				label.size()) != 1) {
			OPENSSL_free(copy);
			return false;
		}
	}
	auto run = encrypt ? EVP_PKEY_encrypt : EVP_PKEY_decrypt;
	if (run(c.get(), nullptr, &length, data.data(), data.size()) != 1)
		return false;
	out.resize(length);
	if (run(c.get(), out.data(), &length, data.data(), data.size()) != 1)
		return false;
	out.resize(length);
	return true;
}

/** Find the secret that two keys share: private key, public key. */
static bool agree(const request &r, bytes &out)
{
	key_ptr own = read_key(r.at(0), true), other = read_key(r.at(1),
			false);
	owned<EVP_PKEY_CTX> c(own ? EVP_PKEY_CTX_new(own.get(), nullptr) :
			nullptr);
	size_t length = 0;

	if (!c || !other || EVP_PKEY_derive_init(c.get()) != 1 ||
			EVP_PKEY_derive_set_peer(c.get(), other.get()) != 1 ||
			EVP_PKEY_derive(c.get(), nullptr, &length) != 1)
		return false;
	out.resize(length);
	if (EVP_PKEY_derive(c.get(), out.data(), &length) != 1)
		return false;
	out.resize(length);
	return true;
}

static const char *const rsa_parts[] = { OSSL_PKEY_PARAM_RSA_N,
	OSSL_PKEY_PARAM_RSA_E, OSSL_PKEY_PARAM_RSA_D,
	OSSL_PKEY_PARAM_RSA_FACTOR1, OSSL_PKEY_PARAM_RSA_FACTOR2,
	OSSL_PKEY_PARAM_RSA_EXPONENT1, OSSL_PKEY_PARAM_RSA_EXPONENT2,
	OSSL_PKEY_PARAM_RSA_COEFFICIENT1 };
static const char *const curve_parts[] = { OSSL_PKEY_PARAM_EC_PUB_X,
	OSSL_PKEY_PARAM_EC_PUB_Y, OSSL_PKEY_PARAM_PRIV_KEY };

/** Take a key apart into its numbers. The number is 1 for a private key. */
static bool take_apart(const request &r, std::vector<bytes> &out)
{
	key_ptr key = read_key(r.at(0), r.number != 0);
	bool rsa = r.name == "RSA";
	size_t count = rsa ? (r.number != 0 ? 8 : 2) : r.number != 0 ? 3 : 2;

	if (!key || (EVP_PKEY_get_base_id(key.get()) == EVP_PKEY_RSA) != rsa)
		return false;
	for (size_t i = 0; i < count; i++) {
		BIGNUM *got = nullptr;
		if (EVP_PKEY_get_bn_param(key.get(), rsa ? rsa_parts[i] :
				curve_parts[i], &got) != 1)
			return false;
		owned<BIGNUM> n(got);
		int size = rsa ? BN_num_bytes(got) :
				(EVP_PKEY_get_bits(key.get()) + 7) / 8;
		out.emplace_back(size);
		if (BN_bn2binpad(got, out.back().data(), size) != size)
			return false;
	}
	return true;
}

/** Put a key together from its numbers. For a curve these are the point and
 * the private number. */
static bool put_together(const request &r, bytes &out)
{
	bool rsa = r.name == "RSA", secret = r.in.size() > (rsa ? 2u : 1u);
	owned<OSSL_PARAM_BLD> b(OSSL_PARAM_BLD_new());
	owned<EVP_PKEY_CTX> c(EVP_PKEY_CTX_new_from_name(nullptr, rsa ? "RSA" :
			"EC", nullptr));
	std::vector<owned<BIGNUM>> numbers;
	EVP_PKEY *made = nullptr;

	if (!b || !c || r.in.empty())
		return false;
	if (!rsa && (OSSL_PARAM_BLD_push_utf8_string(b.get(),
			OSSL_PKEY_PARAM_GROUP_NAME, r.name.c_str(), 0) != 1 ||
			OSSL_PARAM_BLD_push_octet_string(b.get(),
			OSSL_PKEY_PARAM_PUB_KEY, r.at(0).data(),
			r.at(0).size()) != 1))
		return false;
	for (size_t i = rsa ? 0 : 1; i < r.in.size() && i < 8; i++) {
		numbers.emplace_back(BN_bin2bn(r.at(i).data(), r.at(i).size(),
				nullptr));
		if (!numbers.back() || OSSL_PARAM_BLD_push_BN(b.get(), rsa ?
				rsa_parts[i] : OSSL_PKEY_PARAM_PRIV_KEY,
				numbers.back().get()) != 1)
			return false;
	}
	owned<OSSL_PARAM> params(OSSL_PARAM_BLD_to_param(b.get()));
	if (!params || EVP_PKEY_fromdata_init(c.get()) != 1 ||
			EVP_PKEY_fromdata(c.get(), &made, secret ?
			EVP_PKEY_KEYPAIR : EVP_PKEY_PUBLIC_KEY, params.get())
			!= 1)
		return false;
	key_ptr key(made);
	owned<EVP_PKEY_CTX> check(EVP_PKEY_CTX_new(key.get(), nullptr));
	if (!check || EVP_PKEY_public_check(check.get()) != 1)
		return false;
	return secret ? write_secret(made, out) : write_public(made, out);
}

/** Read a key and write it again. The number is 1 for a private key. The name
 * is the kind of key that it must be, "public" gives the public key. */
static bool check_key(const request &r, bytes &out)
{
	key_ptr key = read_key(r.at(0), r.number != 0);
	char group[80] = "";

	if (!key)
		return false;
	if (r.name == "public")
		return write_public(key.get(), out);
	if (r.name == "RSA") {
		if (EVP_PKEY_get_base_id(key.get()) != EVP_PKEY_RSA)
			return false;
	} else if (EVP_PKEY_get_group_name(key.get(), group, sizeof(group),
			nullptr) != 1 || EC_curve_nist2nid(r.name.c_str()) !=
			OBJ_txt2nid(group)) {
		return false;
	}
	return r.number != 0 ? write_secret(key.get(), out) :
			write_public(key.get(), out);
}

/** Make an array buffer. */
static JSObject *buffer(JSContext *cx, const bytes &b)
{
	JSObject *o = JS::NewArrayBuffer(cx, b.size());
	bool shared;

	if (o != nullptr && !b.empty()) {
		JS::AutoCheckCannotGC nogc;
		memcpy(JS::GetArrayBufferData(o, &shared, nogc), b.data(),
				b.size());
	}
	return o;
}

/** Read a text argument. */
static bool text(JSContext *cx, JS::HandleValue v, std::string &out)
{
	JS::RootedString s(cx, JS::ToString(cx, v));
	JS::UniqueChars c = s ? JS_EncodeStringToUTF8(cx, s) : nullptr;

	if (!c)
		return false;
	out = c.get();
	return true;
}

/** The service of the scripts. */
static bool crypto(JSContext *cx, unsigned argc, JS::Value *vp)
{
	JS::CallArgs args = JS::CallArgsFromVp(argc, vp);
	request r;
	bytes out;
	bool ok = false;

	if (!text(cx, args.get(0), r.what) || !text(cx, args.get(1), r.name) ||
			!text(cx, args.get(2), r.hash) ||
			!JS::ToInt32(cx, args.get(3), &r.number))
		return false;
	for (unsigned i = 4; i < argc; i++) {
		JSObject *o = args[i].isObject() ? &args[i].toObject() :
				nullptr;
		bool shared;
		size_t length;
		uint8_t *data;
		if (o == nullptr || !JS_IsUint8Array(o)) {
			JS_ReportErrorASCII(cx, "Not a Uint8Array");
			return false;
		}
		JS::AutoCheckCannotGC nogc;
		length = JS_GetTypedArrayLength(o);
		data = JS_GetUint8ArrayData(o, &shared, nogc);
		r.in.emplace_back(data, data + length);
	}
	args.rval().setNull();
	if (r.what == "verify") {
		args.rval().setBoolean(verify(r));
		return true;
	}
	if (r.what == "parts") {
		std::vector<bytes> parts;
		if (!take_apart(r, parts))
			return true;
		JS::RootedObject list(cx, JS::NewArrayObject(cx,
				parts.size()));
		for (size_t i = 0; list && i < parts.size(); i++) {
			JS::RootedObject part(cx, buffer(cx, parts[i]));
			if (!part || !JS_SetElement(cx, list, i, part))
				return false;
		}
		if (!list)
			return false;
		args.rval().setObject(*list);
		return true;
	}
	if (r.what == "digest")
		ok = digest(r, out);
	else if (r.what == "hmac")
		ok = keyed_hash(r, out);
	else if (r.what == "encrypt" || r.what == "decrypt")
		ok = cipher(r, r.what == "encrypt", out);
	else if (r.what == "wrap" || r.what == "unwrap")
		ok = wrap_key(r, r.what == "wrap", out);
	else if (r.what == "stretch")
		ok = stretch(r, out);
	else if (r.what == "make")
		ok = make_keys(r, out);
	else if (r.what == "sign")
		ok = sign(r, out);
	else if (r.what == "seal" || r.what == "unseal")
		ok = seal(r, r.what == "seal", out);
	else if (r.what == "agree")
		ok = agree(r, out);
	else if (r.what == "build")
		ok = put_together(r, out);
	else if (r.what == "key")
		ok = check_key(r, out);
	if (ok) {
		JSObject *o = buffer(cx, out);
		if (o == nullptr)
			return false;
		args.rval().setObject(*o);
	}
	return true;
}

const JSFunctionSpec crypto_functions[] = {
	JS_FN("crypto", crypto, 4, 0),
	JS_FS_END
};
