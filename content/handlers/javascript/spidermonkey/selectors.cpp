/*
 * This file is part of NetSurf, http://www.netsurf-browser.org/
 *
 * NetSurf is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; version 2 of the License.
 */

/**
 * \file
 * CSS selectors for scripts.
 */

#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <strings.h>
#include <memory>
#include <unordered_map>
#include <vector>

#include "selectors.h"

enum test_kind {
	TEST_TAG, TEST_ID, TEST_CLASS, TEST_ATTRIBUTE, TEST_NOT, TEST_IS,
	TEST_HAS, TEST_NTH, TEST_EMPTY, TEST_ROOT, TEST_SCOPE, TEST_CHECKED,
	TEST_DISABLED, TEST_ENABLED, TEST_LINK, TEST_LANG, TEST_HOVER,
	TEST_FOCUS, TEST_STATE, TEST_NEVER
};

/** One condition on an element. */
struct test {
	test_kind kind;
	std::string name;
	std::string value;
	std::string text;
	const void *key = nullptr;
	bool plain = false;
	char op = 0;
	char letters = 0;
	bool from_end = false;
	bool of_type = false;
	int a = 0, b = 0;
	int state = 0;
	std::shared_ptr<selector_list> inner;
};

/** Conditions on one element and how it relates to the one before. */
struct compound {
	char relation = 0;
	std::vector<test> tests;
	std::string text;
	bool has_element = false;
};

struct selector_list {
	std::vector<std::vector<compound>> items;
	std::string text;
	bool forgave = false;
};

/** Tell if a character can be in a name. */
static bool name_char(unsigned char c)
{
	return isalnum(c) || c == '-' || c == '_' || c >= 128;
}

/** Write a name so that it can be read again. */
static std::string write_name(const std::string &s)
{
	static const char digits[] = "0123456789abcdef";
	std::string out;

	for (size_t i = 0; i < s.size(); i++) {
		unsigned char c = s[i];
		if (c < 32 || c == 127 || (isdigit(c) && (i == 0 ||
				(i == 1 && s[0] == '-')))) {
			out += '\\';
			if (c >= 16)
				out += digits[c >> 4];
			out += digits[c & 15];
			out += ' ';
		} else {
			if (!name_char(c) || s == "-")
				out += '\\';
			out += (char)c;
		}
	}
	return out;
}

/** Write a string with quotes. */
static std::string write_string(const std::string &s)
{
	std::string out = "\"";

	for (char c : s) {
		if (c == '"' || c == '\\')
			out += '\\';
		if (c == '\n')
			out += "\\a ";
		else
			out += c;
	}
	return out + '"';
}

/** Write the text of x = an + b. */
static std::string write_nth(int a, int b)
{
	std::string out;

	if (a == 0)
		return std::to_string(b);
	out = a == 1 ? "n" : a == -1 ? "-n" : std::to_string(a) + "n";
	if (b != 0)
		out += (b > 0 ? "+" : "") + std::to_string(b);
	return out;
}

/** Read the digits of a number with a given sign, limited to 32 bits. */
static bool read_digits(const char *&s, const char *end, int sign, int &out)
{
	const char *start = s;
	int64_t n = 0;

	for (; s < end && isdigit((unsigned char)*s); s++)
		n = std::min<int64_t>(n * 10 + *s - '0', INT64_C(1) << 31);
	out = (int)std::min<int64_t>(n * sign, INT32_MAX);
	return s > start;
}

/** Read the text of x = an + b, without space around it. */
static bool read_nth(const std::string &text, int &a, int &b)
{
	const char *s = text.data(), *end = s + text.size();
	int sign = 1, n;

	if (strcasecmp(text.c_str(), "even") == 0 ||
			strcasecmp(text.c_str(), "odd") == 0) {
		a = 2;
		b = text.size() == 3;
		return true;
	}
	if (s < end && (*s == '+' || *s == '-'))
		sign = *s++ == '-' ? -1 : 1;
	bool digits = read_digits(s, end, sign, n);
	if (s == end || (*s | 32) != 'n') {
		a = 0;
		b = n;
		return digits && s == end;
	}
	a = digits ? n : sign;
	b = 0;
	s++;
	while (s < end && *s == ' ')
		s++;
	if (s == end)
		return true;
	if (*s != '+' && *s != '-')
		return false;
	sign = *s++ == '-' ? -1 : 1;
	while (s < end && *s == ' ')
		s++;
	if (!read_digits(s, end, sign, b))
		return false;
	return s == end;
}

/** What the parser does with a part of a selector. */
enum place {
	IN_ARGUMENT = 1,
	IN_HAS = 2,
	IN_PART = 4,
	IN_HOST = 8,
	RELATIVE = 16,
	FORGIVING = 32
};

/** Reads the text of a selector. */
class selector_parser {
	const char *p;
	const char *end;
	bool prefixes;
	bool forgave = false;

	bool comments()
	{
		const char *start = p;

		while (end - p >= 2 && p[0] == '/' && p[1] == '*') {
			p += 2;
			while (p < end && !(end - p >= 2 && p[0] == '*' &&
					p[1] == '/'))
				p++;
			p = std::min(p + 2, end);
		}
		return p > start;
	}

	bool space()
	{
		bool any = false;

		for (;;) {
			comments();
			if (p == end || strchr(" \t\r\n\f", *p) == nullptr ||
					*p == '\0')
				return any;
			any = true;
			p++;
		}
	}

	bool take(char c)
	{
		if (p < end && *p == c) {
			p++;
			return true;
		}
		return false;
	}

	bool closed()
	{
		space();
		return take(')') || p == end;
	}

	void escape(std::string &out)
	{
		unsigned int code = 0;
		int digits = 0;

		p++;
		while (p < end && digits < 6 && isxdigit((unsigned char)*p)) {
			char c = *p++;
			code = code * 16 + (c <= '9' ? c - '0' :
					(c | 32) - 'a' + 10);
			digits++;
		}
		if (digits == 0) {
			if (p < end)
				out += *p++;
			else
				out += "\xef\xbf\xbd";
			return;
		}
		if (p < end && strchr(" \t\r\n\f", *p) != nullptr)
			p++;
		if (code == 0 || code > 0x10ffff ||
				(code >= 0xd800 && code < 0xe000))
			code = 0xfffd;
		if (code < 0x80) {
			out += (char)code;
		} else if (code < 0x800) {
			out += (char)(0xc0 | code >> 6);
			out += (char)(0x80 | (code & 63));
		} else if (code < 0x10000) {
			out += (char)(0xe0 | code >> 12);
			out += (char)(0x80 | (code >> 6 & 63));
			out += (char)(0x80 | (code & 63));
		} else {
			out += (char)(0xf0 | code >> 18);
			out += (char)(0x80 | (code >> 12 & 63));
			out += (char)(0x80 | (code >> 6 & 63));
			out += (char)(0x80 | (code & 63));
		}
	}

	bool ident(std::string &out)
	{
		out.clear();
		if (p < end && (isdigit((unsigned char)*p) || (*p == '-' &&
				p + 1 < end && isdigit((unsigned char)p[1]))))
			return false;
		while (p < end && (name_char(*p) || (*p == '\\' &&
				(p + 1 == end || p[1] != '\n')))) {
			if (*p == '\\')
				escape(out);
			else
				out += *p++;
		}
		return !out.empty() && (out != "-" || p[-1] != '-');
	}

	bool quoted(std::string &out)
	{
		char quote = *p++;

		out.clear();
		while (p < end && *p != quote) {
			if (*p == '\n')
				return false;
			if (*p == '\\' && p + 1 < end && p[1] == '\n')
				p += 2;
			else if (*p == '\\')
				escape(out);
			else
				out += *p++;
		}
		return take(quote) || p == end;
	}

	bool attribute(test &t)
	{
		std::string prefix;
		bool any = false;

		t.kind = TEST_ATTRIBUTE;
		space();
		if (take('*')) {
			if (!take('|'))
				return false;
			any = true;
		} else {
			take('|');
		}
		if (!ident(t.name))
			return false;
		if (!any && p + 1 < end && *p == '|' && p[1] != '=') {
			p++;
			prefix = t.name;
			if (!prefixes || !ident(t.name))
				return false;
		}
		t.text = "[" + std::string(any ? "*|" : "") + (prefix.empty() ?
				"" : write_name(prefix) + "|") +
				write_name(t.name);
		space();
		if (take(']') || p == end) {
			t.text += "]";
			return true;
		}
		t.op = '=';
		if (strchr("~|^$*", *p) != nullptr)
			t.op = *p++;
		if (!take('='))
			return false;
		space();
		if (p < end && (*p == '"' || *p == '\'')) {
			if (!quoted(t.value))
				return false;
		} else if (!ident(t.value)) {
			return false;
		}
		t.text += (t.op == '=' ? "=" : std::string(1, t.op) + "=") +
				write_string(t.value);
		space();
		if (p < end && *p != ']') {
			std::string letters;
			if (!ident(letters) || letters.size() != 1 ||
					strchr("iIsS", letters[0]) == nullptr)
				return false;
			t.letters = letters[0] | 32;
			t.text += std::string(" ") + t.letters;
			space();
		}
		t.text += "]";
		return take(']') || p == end;
	}

	bool nth(test &t, int place)
	{
		std::string text;

		space();
		while (p < end && *p != ')') {
			bool spaced = space();
			if (spaced && !text.empty())
				text += ' ';
			if (p == end || *p == ')')
				break;
			if (spaced && end - p >= 2 && strncasecmp(p, "of",
					2) == 0 && (end - p == 2 ||
					!name_char(p[2])))
				break;
			text += *p++;
		}
		while (!text.empty() && text.back() == ' ')
			text.pop_back();
		if (!read_nth(text, t.a, t.b))
			return false;
		t.text += write_nth(t.a, t.b);
		if (p < end && *p != ')') {
			p += 2;
			if (t.of_type)
				return false;
			t.inner = std::make_shared<selector_list>();
			if (!list(*t.inner, (place & ~FORGIVING) | IN_ARGUMENT))
				return false;
			t.text += " of " + t.inner->text;
		}
		t.text += ")";
		return closed();
	}

	bool words(test &t, bool numbers)
	{
		std::string word;

		do {
			space();
			if (!t.value.empty()) {
				t.value += ",";
				t.text += ", ";
			}
			const char *start = p;
			if (numbers) {
				if (p < end && (*p == '-' || *p == '+'))
					p++;
				int unused;
				if (!read_digits(p, end, 1, unused))
					return false;
				word.assign(start, p);
				t.text += word;
			} else if (p < end && (*p == '"' || *p == '\'')) {
				if (!quoted(word))
					return false;
				t.text += write_string(word);
			} else {
				if (!ident(word))
					return false;
				t.text += write_name(word);
			}
			t.value += word;
			space();
		} while (take(','));
		t.text += ")";
		return closed();
	}

	bool element(test &t, const std::string &name, bool function, int place)
	{
		static const char * const names[] = {
			"after", "backdrop", "before", "cue",
			"file-selector-button", "first-letter", "first-line",
			"grammar-error", "marker", "placeholder", "selection",
			"spelling-error", "target-text"
		};
		std::string word;

		t.kind = TEST_NEVER;
		t.text = "::" + name;
		if (!function)
			return std::any_of(std::begin(names), std::end(names),
					[&](const char *s) {
						return name == s;
					}) || (name.size() > 8 &&
					name.compare(0, 8, "-webkit-") == 0);
		t.text += "(";
		if (name == "slotted") {
			selector_list argument;
			if (!list(argument, IN_ARGUMENT | IN_HOST | place) ||
					argument.items.size() != 1)
				return false;
			t.text += argument.text + ")";
			return closed();
		}
		if (name != "part" && name != "highlight")
			return false;
		space();
		for (int i = 0; p < end && *p != ')'; i++) {
			if (!ident(word))
				return false;
			t.text += (i > 0 ? " " : "") + write_name(word);
			space();
		}
		t.text += ")";
		return t.text.back() != '(' && word != "" && closed();
	}

	bool argument(test &t, const std::string &name, int place)
	{
		bool forgiving = false;

		place &= ~(FORGIVING | RELATIVE);
		t.kind = TEST_IS;
		if (name == "not") {
			t.kind = TEST_NOT;
		} else if (name == "has") {
			if (place & (IN_HAS | IN_PART))
				return false;
			t.kind = TEST_HAS;
			place |= IN_HAS | RELATIVE;
		} else if (name == "host" || name == "host-context" ||
				name == "has-slotted") {
			t.kind = TEST_NEVER;
			if (name != "has-slotted")
				place |= IN_HOST;
		} else {
			forgiving = true;
		}
		t.inner = std::make_shared<selector_list>();
		if (!list(*t.inner, place | IN_ARGUMENT |
				(forgiving ? FORGIVING : 0)))
			return false;
		if (t.kind == TEST_NEVER && name != "has-slotted" &&
				t.inner->items.size() != 1)
			return false;
		t.text += t.inner->text + ")";
		return closed();
	}

	bool pseudo(test &t, compound &c, int place)
	{
		std::string name;
		bool is_element = take(':'), function;

		if (!ident(name))
			return false;
		for (char &ch : name)
			ch = tolower((unsigned char)ch);
		function = take('(');
		if (!is_element && !function && (name == "before" ||
				name == "after" || name == "first-line" ||
				name == "first-letter"))
			is_element = true;
		if (is_element) {
			if ((place & IN_ARGUMENT) || (c.has_element &&
					after != "part" && (name != "marker" ||
					after == "slotted") &&
					(after != "slotted" ||
					(name != "before" && name != "after"))))
				return false;
			c.has_element = true;
			after = name;
			return element(t, name, function, place);
		}
		if (c.has_element && after != "part" && name != "hover" &&
				name != "active" && name != "focus" &&
				name != "focus-visible" &&
				name != "focus-within")
			return false;
		if (c.has_element && after == "slotted")
			return false;
		if (c.has_element)
			place |= IN_PART;
		t.text = ":" + name + (function ? "(" : "");
		if (function) {
			if (name == "not" || name == "is" || name == "where" ||
					name == "-webkit-any" ||
					name == "has" || name == "host" ||
					name == "host-context" ||
					name == "has-slotted")
				return argument(t, name, place);
			if (name == "lang") {
				t.kind = TEST_LANG;
				return words(t, false);
			}
			if (name == "dir" || name == "heading" ||
					name == "state") {
				t.kind = TEST_STATE;
				t.state = host_state_find(name.data(),
						name.size());
				return words(t, name == "heading") &&
						(name == "heading" ||
						t.text.find_first_of(",\"") ==
						std::string::npos);
			}
			t.kind = TEST_NTH;
			t.from_end = name == "nth-last-child" ||
					name == "nth-last-of-type";
			t.of_type = name == "nth-of-type" ||
					name == "nth-last-of-type";
			if (!t.from_end && !t.of_type && name != "nth-child")
				return false;
			return !(place & IN_PART) && nth(t, place);
		}
		t.kind = TEST_NTH;
		t.b = 1;
		if (name == "first-child")
			return true;
		t.of_type = name == "first-of-type" || name == "last-of-type";
		t.from_end = name == "last-child" || name == "last-of-type";
		if (t.of_type || t.from_end)
			return true;
		if (name == "only-child" || name == "only-of-type") {
			t.of_type = name == "only-of-type";
			t.op = 'o';
			return true;
		}
		static const struct {
			const char *name;
			test_kind kind;
		} simple[] = {
			{ "empty", TEST_EMPTY }, { "root", TEST_ROOT },
			{ "scope", TEST_SCOPE }, { "checked", TEST_CHECKED },
			{ "disabled", TEST_DISABLED },
			{ "enabled", TEST_ENABLED }, { "link", TEST_LINK },
			{ "visited", TEST_NEVER }, { "hover", TEST_HOVER },
			{ "active", TEST_NEVER }, { "focus", TEST_FOCUS },
			{ "target", TEST_NEVER }, { "host", TEST_NEVER },
			{ "has-slotted", TEST_NEVER },
		};
		for (const auto &s : simple) {
			if (name == s.name) {
				t.kind = s.kind;
				return true;
			}
		}
		t.kind = TEST_STATE;
		t.state = host_state_find(name.data(), name.size());
		return t.state >= 0 && name != "dir" && name != "state";
	}

	std::string after;

	bool type(test &t, compound &c)
	{
		std::string prefix;
		bool any = take('*');

		if (!any && *p != '|' && !ident(t.name))
			return false;
		if (end - p >= 1 && *p == '|' && (p + 1 == end || p[1] != '=')) {
			p++;
			if (!any && !t.name.empty() && !prefixes)
				return false;
			if (any)
				prefix = "*|";
			else
				prefix = write_name(t.name) + "|";
			t.name.clear();
			any = take('*');
			if (!any && !ident(t.name))
				return false;
			if (prefix == "*|")
				prefix.clear();
		}
		c.text = prefix + (any ? "*" : write_name(t.name));
		return true;
	}

	bool one(compound &c, int place)
	{
		bool any = false;

		for (;;) {
			comments();
			if (p == end)
				break;
			test t;
			if (*p == '*' || name_char(*p) || *p == '\\' ||
					*p == '|') {
				if (any || (place & IN_PART) || !type(t, c))
					return false;
				any = true;
				if (t.name.empty())
					continue;
				t.kind = TEST_TAG;
			} else if (take('#')) {
				t.kind = TEST_ID;
				if (!ident(t.name))
					return false;
				t.text = "#" + write_name(t.name);
			} else if (take('.')) {
				t.kind = TEST_CLASS;
				if (!ident(t.name))
					return false;
				t.text = "." + write_name(t.name);
			} else if (take('&')) {
				t.kind = TEST_SCOPE;
				t.text = "&";
			} else if (take('[')) {
				if (!attribute(t))
					return false;
			} else if (take(':')) {
				if (!pseudo(t, c, place))
					return false;
			} else {
				break;
			}
			if (t.text[0] != ':' && ((place & IN_PART) ||
					(c.has_element && t.kind != TEST_TAG)))
				return false;
			any = true;
			t.key = t.kind == TEST_ID ? host_key("id", 2) :
					host_key(t.name.data(), t.name.size());
			t.plain = t.kind == TEST_ATTRIBUTE && std::none_of(
					t.name.begin(), t.name.end(),
					[](char ch) {
						return ch >= 'A' && ch <= 'Z';
					});
			c.tests.push_back(t);
		}
		if (c.text == "*" && !c.tests.empty())
			c.text.clear();
		for (const test &t : c.tests)
			c.text += t.text;
		return any;
	}

	bool item(selector_list &out, int place)
	{
		std::vector<compound> chain;
		std::string text;
		compound c;

		after.clear();
		space();
		if (place & RELATIVE) {
			c.relation = ' ';
			if (p < end && strchr(">+~", *p) != nullptr) {
				c.relation = *p++;
				text = std::string(1, c.relation) + " ";
				space();
			}
		}
		if (!one(c, place))
			return false;
		text += c.text;
		chain.push_back(c);
		for (;;) {
			compound next;
			bool spaced = space();
			if (p == end || *p == ',' ||
					((place & IN_ARGUMENT) && *p == ')'))
				break;
			if (strchr(">+~", *p) != nullptr) {
				next.relation = *p++;
				text += std::string(" ") + next.relation + " ";
				space();
			} else if (spaced) {
				next.relation = ' ';
				text += " ";
			} else {
				return false;
			}
			if ((place & (IN_HOST | IN_PART)) ||
					chain.back().has_element ||
					!one(next, place))
				return false;
			text += next.text;
			chain.push_back(next);
		}
		out.items.push_back(chain);
		out.text += text;
		return true;
	}

	bool skip(selector_list &out, const char *start)
	{
		std::string open;
		std::string text;

		for (p = start; p < end; p++) {
			if (open.empty() && (*p == ',' || *p == ')'))
				break;
			if (*p == '"' || *p == '\'') {
				std::string unused;
				const char *from = p;
				if (!quoted(unused))
					return false;
				text.append(from, p--);
				continue;
			}
			if (*p == '\\' && p + 1 < end)
				text += *p++;
			else if (*p == '(')
				open += ')';
			else if (*p == '[')
				open += ']';
			else if (*p == '{')
				open += '}';
			else if (strchr(")]}", *p) != nullptr && (open.empty() ||
					open.back() != *p))
				return false;
			else if (!open.empty() && open.back() == *p)
				open.pop_back();
			text += *p;
		}
		size_t from = text.find_first_not_of(" \t\r\n\f");
		size_t to = text.find_last_not_of(" \t\r\n\f");
		if (from != std::string::npos)
			out.text += text.substr(from, to - from + 1);
		forgave = true;
		return true;
	}

	bool list(selector_list &out, int place)
	{
		std::string outer = after;

		do {
			const char *start = p;
			if (!out.text.empty() || p[-1] == ',')
				out.text += ", ";
			size_t length = out.text.size();
			if (item(out, place & ~FORGIVING))
				continue;
			if (!(place & FORGIVING))
				return false;
			out.text.resize(length);
			if (!skip(out, start))
				return false;
		} while (take(','));
		after = outer;
		return true;
	}

public:
	selector_parser(const std::string &s, bool prefixes) :
			p(s.data()), end(s.data() + s.size()),
			prefixes(prefixes)
	{
	}

	bool parse(selector_list &out)
	{
		do {
			if (!out.text.empty())
				out.text += ", ";
			if (!item(out, 0))
				return false;
		} while (take(','));
		out.forgave = forgave;
		return p == end;
	}
};

const selector_list *selector_compile(const std::string &text)
{
	static std::unordered_map<std::string,
			std::unique_ptr<selector_list>> cache;
	auto found = cache.find(text);

	if (found != cache.end())
		return found->second.get();
	if (cache.size() > 2000)
		cache.clear();
	auto list = std::make_unique<selector_list>();
	selector_parser parser(text, false);
	if (!parser.parse(*list))
		list.reset();
	return (cache[text] = std::move(list)).get();
}

bool selector_write(const std::string &text, bool strict, std::string &out)
{
	selector_list list;
	selector_parser parser(text, true);

	if (!parser.parse(list) || (strict && list.forgave))
		return false;
	out = list.text;
	return true;
}

host_node *next_in_tree(host_node *n, host_node *root)
{
	host_node *next = host_first(n);

	if (next != nullptr)
		return next;
	while (n != root && n != nullptr) {
		next = host_next(n);
		if (next != nullptr)
			return next;
		n = host_parent(n);
	}
	return nullptr;
}

/** Get the element before or after another one. */
static host_node *sibling(host_node *n, bool forward)
{
	do
		n = forward ? host_next(n) : host_previous(n);
	while (n != nullptr && host_type(n) != 1);
	return n;
}

/** Compare a part of the names of two elements. */
static bool same_part(host_node *a, host_node *b, char part)
{
	host_text x = {}, y = {};

	host_name(a, part, &x);
	host_name(b, part, &y);
	bool same = x.length == y.length && (x.length == 0 ||
			memcmp(x.data, y.data, x.length) == 0);
	host_text_free(&x);
	host_text_free(&y);
	return same;
}

/** Tell if two elements have the same type. */
static bool same_name(host_node *a, host_node *b)
{
	return same_part(a, b, 'n') && same_part(a, b, 's');
}

/** Tell if a character separates words. */
static inline bool is_blank(char c)
{
	return c == ' ' || (c >= '\t' && c <= '\r');
}

/** Compare texts. The rule for the case is only asked when it matters. */
static bool same_text(const test &t, host_node *n, const char *a,
		const char *b, size_t length)
{
	if (strncasecmp(a, b, length) != 0)
		return false;
	return t.letters == 'i' || strncmp(a, b, length) == 0 ||
			(t.letters == 0 && host_attribute_is_caseless(n,
			t.name.data(), t.name.size()));
}

/** Check a word in a list of words. */
template <typename F>
static bool has_word(const host_text &list, const std::string &word, F same)
{
	const char *p = list.data, *end = p + list.length;

	if (word.empty())
		return false;
	while (p < end) {
		while (p < end && is_blank(*p))
			p++;
		const char *start = p;
		while (p < end && !is_blank(*p))
			p++;
		if ((size_t)(p - start) == word.size() && same(start))
			return true;
	}
	return false;
}

/** Check the value of an attribute. */
static bool attribute_matches(const test &t, const host_text &v,
		host_node *n)
{
	size_t length = t.value.size();
	auto same = [&](const char *part) {
		return same_text(t, n, part, t.value.c_str(), length);
	};

	if (t.op == 0)
		return true;
	if (v.length < length)
		return false;
	switch (t.op) {
	case '=':
		return v.length == length && same(v.data);
	case '~':
		return has_word(v, t.value, same);
	case '|':
		return same(v.data) && (v.length == length ||
				v.data[length] == '-');
	case '^':
		return length != 0 && same(v.data);
	case '$':
		return length != 0 && same(v.data + v.length - length);
	case '*':
		for (size_t i = 0; length != 0 && i + length <= v.length; i++)
			if (same(v.data + i))
				return true;
		return false;
	}
	return false;
}

/** Get an attribute for the length of a check. */
static bool with_attribute(host_node *n, const char *name, size_t length,
		const test *t)
{
	host_text v = {};
	bool result;

	if (!host_attribute(n, name, length, &v))
		return false;
	result = t == nullptr || attribute_matches(*t, v, n);
	host_text_free(&v);
	return result;
}

/** Elements that a selector refers to while it is checked. */
struct match_context {
	host_node *scope;
	host_node *anchor;
	bool quirks;
};

static bool list_matches(const selector_list &list, host_node *n,
		const match_context &context);
static bool chain_matches(const std::vector<compound> &chain, size_t i,
		host_node *n, const match_context &context);

/** Check the place of an element among its siblings. */
static bool nth_matches(const test &t, host_node *n,
		const match_context &context)
{
	int64_t place = 1;

	if (t.op == 'o') {
		for (int i = 0; i < 2; i++)
			for (host_node *s = sibling(n, i); s != nullptr;
					s = sibling(s, i))
				if (!t.of_type || same_name(s, n))
					return false;
		return true;
	}
	if (t.inner && !list_matches(*t.inner, n, context))
		return false;
	for (host_node *s = sibling(n, t.from_end); s != nullptr;
			s = sibling(s, t.from_end)) {
		if (t.of_type && !same_name(s, n))
			continue;
		if (t.inner && !list_matches(*t.inner, s, context))
			continue;
		place++;
	}
	place -= t.b;
	return t.a == 0 ? place == 0 : place % t.a == 0 && place / t.a >= 0;
}

/** Check ":has()" for one selector. */
static bool has_matches(const std::vector<compound> &chain, host_node *n,
		const match_context &around)
{
	bool beside = chain[0].relation == '+' || chain[0].relation == '~';
	match_context context = { around.scope, n, around.quirks };

	if (!beside) {
		for (host_node *d = next_in_tree(n, n); d != nullptr;
				d = next_in_tree(d, n))
			if (host_type(d) == 1 && chain_matches(chain,
					chain.size() - 1, d, context))
				return true;
		return false;
	}
	for (host_node *s = sibling(n, true); s != nullptr;
			s = sibling(s, true))
		for (host_node *d = s; d != nullptr; d = next_in_tree(d, s))
			if (host_type(d) == 1 && chain_matches(chain,
					chain.size() - 1, d, context))
				return true;
	return false;
}

/** Check a class or an id. Old pages do not care about the case. */
static bool word_matches(const test &t, host_node *n, const char *attribute,
		size_t length)
{
	host_text v = {};

	v.data = host_attribute_key(n, host_key(attribute, length), &v.length);
	if (v.data == nullptr)
		return false;
	return t.kind == TEST_CLASS ? has_word(v, t.name,
			[&](const char *part) { return strncasecmp(part,
			t.name.data(), t.name.size()) == 0; }) :
			v.length == t.name.size() && strncasecmp(v.data,
			t.name.data(), v.length) == 0;
}

/** Tell if an element is one of some HTML elements. */
static bool is_one_of(host_node *n, const char *names)
{
	host_text name = {};

	if (!host_name(n, 'n', &name))
		return false;
	std::string key = " " + std::string(name.data, name.length) + " ";
	host_text_free(&name);
	return strcasestr(names, key.c_str()) != nullptr;
}

/** Check one condition. */
static bool test_matches(const test &t, host_node *n,
		const match_context &context)
{
	host_node *scope = context.scope;
	switch (t.kind) {
	case TEST_TAG:
		return host_has_name(n, t.name.data(), t.name.size());
	case TEST_ID: {
		size_t length;
		const char *id = host_attribute_key(n, t.key, &length);
		return id != nullptr && ((length == t.name.size() &&
				memcmp(id, t.name.data(), length) == 0) ||
				(context.quirks &&
				word_matches(t, n, "id", 2)));
	}
	case TEST_CLASS:
		return host_has_class(n, t.key) ||
				(context.quirks &&
				word_matches(t, n, "class", 5));
	case TEST_ATTRIBUTE:
		if (t.plain) {
			host_text v = {};
			v.data = host_attribute_key(n, t.key, &v.length);
			return v.data != nullptr && attribute_matches(t, v, n);
		}
		return with_attribute(n, t.name.data(), t.name.size(), &t);
	case TEST_NOT:
		return !list_matches(*t.inner, n, context);
	case TEST_IS:
		return list_matches(*t.inner, n, context);
	case TEST_HAS:
		for (const auto &chain : t.inner->items)
			if (has_matches(chain, n, context))
				return true;
		return false;
	case TEST_NTH:
		return nth_matches(t, n, context);
	case TEST_EMPTY:
		for (host_node *c = host_first(n); c != nullptr;
				c = host_next(c))
			if (host_type(c) != 8 && host_type(c) != 7)
				return false;
		return true;
	case TEST_ROOT:
		return host_parent(n) != nullptr &&
				host_type(host_parent(n)) == 9;
	case TEST_SCOPE:
		return n == scope || (scope != nullptr &&
				host_type(scope) == 9 &&
				host_parent(n) == scope);
	case TEST_CHECKED: {
		host_text unused = {};
		return is_one_of(n, " INPUT OPTION ") &&
				host_form_get(n, 'c', &unused);
	}
	case TEST_DISABLED:
		return host_is_disabled(n);
	case TEST_ENABLED:
		return host_can_be_disabled(n) && !host_is_disabled(n);
	case TEST_LINK:
		return is_one_of(n, " A AREA ") && with_attribute(n, "href",
				4, nullptr);
	case TEST_LANG:
		return host_has_language(n, t.value.data(), t.value.size());
	case TEST_STATE:
		return host_has_state(n, t.state, t.text.back() == ')' ?
				t.value.c_str() : nullptr, t.value.size());
	case TEST_HOVER:
		return host_is_hover(n);
	case TEST_FOCUS:
		return host_is_focus(n);
	case TEST_NEVER:
		return false;
	}
	return false;
}

/** Check one condition, the most common kinds without another call. */
static inline bool quick_matches(const test &t, host_node *n,
		const match_context &context)
{
	if (t.kind == TEST_CLASS && !context.quirks)
		return host_has_class(n, t.key);
	if (t.kind == TEST_TAG)
		return host_has_name(n, t.name.data(), t.name.size());
	return test_matches(t, n, context);
}

/** Check a chain of elements from its end. */
static bool chain_matches(const std::vector<compound> &chain, size_t i,
		host_node *n, const match_context &context)
{
	host_node *o;

	for (const test &t : chain[i].tests)
		if (!quick_matches(t, n, context))
			return false;
	auto rest = [&](host_node *other) {
		return i == 0 ? other == context.anchor :
				host_type(other) == 1 && chain_matches(chain,
				i - 1, other, context);
	};
	switch (chain[i].relation) {
	case 0:
		return true;
	case '>':
		o = host_parent(n);
		return o != nullptr && rest(o);
	case '+':
		o = sibling(n, false);
		return o != nullptr && rest(o);
	case '~':
		for (o = sibling(n, false); o != nullptr;
				o = sibling(o, false))
			if (rest(o))
				return true;
		return false;
	default:
		for (o = host_parent(n); o != nullptr; o = host_parent(o))
			if (rest(o))
				return true;
		return false;
	}
}

/** Check a list of selectors. */
static bool list_matches(const selector_list &list, host_node *n,
		const match_context &context)
{
	for (const auto &chain : list.items)
		if (chain_matches(chain, chain.size() - 1, n, context))
			return true;
	return false;
}

bool selector_quirks(host_node *n)
{
	return host_quirks(host_type(n) == 9 ? n : host_document(n));
}

bool selector_possible(const selector_list *list)
{
	for (const auto &chain : list->items) {
		bool possible = true;

		for (const test &t : chain.back().tests)
			if (t.kind == TEST_TAG && !host_name_used(false,
					t.name.data(), t.name.size()))
				possible = false;
		if (possible)
			return true;
	}
	return false;
}

bool selector_match(const selector_list *list, host_node *element,
		host_node *scope, bool quirks)
{
	return list_matches(*list, element, { scope, nullptr, quirks });
}
