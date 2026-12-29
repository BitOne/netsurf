/*
 * This file is part of NetSurf, http://www.netsurf-browser.org/
 *
 * NetSurf is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; version 2 of the License.
 *
 * NetSurf is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program.  If not, see <http://www.gnu.org/licenses/>.
 */

/**
 * \file
 * Implementation of the blocking of advertisements.
 *
 * The rules point into the text of the lists, which stays in memory. Rules for
 * a whole host are found by the name of the host. Other rules are filed under
 * one word that an address must contain, so that an address is compared with
 * few of them.
 */

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <nspsl.h>

#include "content/adblock.h"

/** Pages, and features of pages, that an exception can name */
#define ON_PAGE 256
#define ON_HIDING 512
#define ON_COMMON_HIDING 1024

/** Types a rule has when it names none */
#define USUAL_TYPES 255

/** Number of lists of rules by host and by word, powers of two */
#define HOST_LISTS 65536
#define WORD_LISTS 16384

/** Longest address that is looked at */
#define LONGEST 4096

/** Rule for requests */
struct rule {
	const char *pattern;
	const char *domains;	/**< pages it is for, or NULL */
	uint32_t next;		/**< next rule of the list, 0 at the end */
	uint16_t types;
	bool allow;
	bool important;		/**< no exception applies */
	bool host_start;	/**< starts at a label of the host */
	bool start;		/**< starts at the start of the address */
	bool end;		/**< ends at the end of the address */
	bool host_only;		/**< the pattern is a host */
	int8_t third;		/**< 1 only other sites, -1 only own site */
};

/** Rule that hides elements */
struct hiding {
	const char *domains;	/**< sites it is for, empty for all */
	const char *selector;
	bool allow;
};

static struct rule *rules;
static uint32_t rule_count, rule_space;
static struct hiding *hidings;
static uint32_t hiding_count, hiding_space;
static uint32_t by_host[HOST_LISTS], by_word[WORD_LISTS];
static char *common;
static size_t common_length;

/** Request that is compared with the rules */
struct request {
	const char *url;	/**< address in small letters */
	const char *host;	/**< host in the address */
	size_t host_length;
	const char *page;	/**< host of the page */
	unsigned int type;
	bool third;		/**< the page belongs to another site */
};

/** Add one byte to a hash. */
static inline uint32_t mix(uint32_t hash, char c)
{
	return (hash ^ (unsigned char) c) * 16777619u;
}

/** Whether a character can be part of a word. */
static inline bool in_word(char c)
{
	return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '%';
}

/** Whether a character matches the ^ of a pattern. */
static inline bool is_separator(char c)
{
	return in_word(c) == false && c != '_' && c != '-' && c != '.';
}

/** Turn a text into small letters. */
static void small_letters(char *s)
{
	for (; *s != 0; s++)
		if (*s >= 'A' && *s <= 'Z')
			*s += 'a' - 'A';
}

/** Whether a host is a domain or below it. */
static bool in_domain(const char *host, const char *domain, size_t length)
{
	size_t n = strlen(host);

	return n >= length && memcmp(host + n - length, domain, length) == 0 &&
			(n == length || host[n - length - 1] == '.');
}

/**
 * Whether a list of domains contains a host. The most exact entry decides, and
 * a list with only ~ entries contains all others.
 */
static bool in_domains(const char *host, const char *list, char separator)
{
	bool found = true, no;
	size_t best = 0, length;
	const char *end;

	for (;; list = end + 1) {
		end = strchr(list, separator);
		length = end == NULL ? strlen(list) : (size_t) (end - list);
		no = *list == '~';
		if (no == false && best == 0)
			found = false;
		if (length - no > best && in_domain(host, list + no,
				length - no)) {
			best = length - no;
			found = no == false;
		}
		if (end == NULL)
			break;
	}
	return found;
}

/** Whether a list of domains has an entry that is not an exception. */
static bool names_sites(const char *list)
{
	if (*list == 0)
		return false;
	for (; list != NULL; list = strchr(list, ',')) {
		list += *list == ',';
		if (*list != '~')
			return true;
	}
	return false;
}

/** Compare the rest of a pattern with an address from one place on. */
static bool matches_at(const char *p, const char *s, bool end)
{
	const char *star = NULL, *back = NULL;

	for (;;) {
		if (*p == '*') {
			star = ++p;
			back = s;
		} else if (*p == 0 && (end == false || *s == 0)) {
			return true;
		} else if (*p == '^' && *s == 0 && p[1] == 0) {
			return true;
		} else if (*s != 0 && *p != 0 && (*p == *s ||
				(*p == '^' && is_separator(*s)))) {
			p++;
			s++;
		} else if (star != NULL && *back != 0) {
			p = star;
			s = ++back;
		} else {
			return false;
		}
	}
}

/** Compare a pattern with the address of a request. */
static bool matches(const struct rule *r, const struct request *q)
{
	const char *s;

	if (r->start)
		return matches_at(r->pattern, q->url, r->end);
	if (r->host_start) {
		for (s = q->host; s < q->host + q->host_length; s++)
			if ((s == q->host || s[-1] == '.') &&
					matches_at(r->pattern, s, r->end))
				return true;
		return false;
	}
	for (s = q->url; *s != 0; s++) {
		if (r->pattern[0] != '^' && r->pattern[0] != '*' &&
				r->pattern[0] != *s)
			continue;
		if (matches_at(r->pattern, s, r->end))
			return true;
	}
	return false;
}

/** Look for the strongest rule of a list: 2 block for sure, 1 block, -1 allow. */
static int search(uint32_t i, const struct request *q, const char *host,
		int found)
{
	const struct rule *r;

	for (; i != 0; i = r->next) {
		r = &rules[i];
		if ((r->types & q->type) == 0 ||
				(r->third == 1 && q->third == false) ||
				(r->third == -1 && q->third))
			continue;
		if (r->allow ? found < 0 : found > 0 || (found < 0 &&
				r->important == false))
			continue;
		if (r->host_only ? host == NULL || strncmp(host, r->pattern,
				strlen(r->pattern)) != 0 ||
				host + strlen(r->pattern) !=
				q->host + q->host_length :
				matches(r, q) == false)
			continue;
		if (r->domains != NULL && in_domains(q->page, r->domains,
				'|') == false)
			continue;
		if (r->important && r->allow == false)
			return 2;
		found = r->allow ? -1 : 1;
	}
	return found;
}

/** Look for a rule in all lists that can have one. */
static bool find(const struct request *q)
{
	const char *s;
	uint32_t hash;
	int found = search(by_word[0], q, NULL, 0);

	for (s = q->host + q->host_length, hash = 2166136261u;
			found != 2 && s > q->host; s--) {
		hash = mix(hash, s[-1]);
		if (s - 1 == q->host || s[-2] == '.')
			found = search(by_host[hash % HOST_LISTS], q, s - 1,
					found);
	}
	for (s = q->url; found != 2 && *s != 0; ) {
		if (in_word(*s) == false) {
			s++;
			continue;
		}
		for (hash = 2166136261u; in_word(*s); s++)
			hash = mix(hash, *s);
		found = search(by_word[1 + hash % (WORD_LISTS - 1)], q, NULL,
				found);
	}
	return q->type >= ON_PAGE ? found < 0 : found > 0;
}

/** Get the host of an address. */
static const char *host_of(const char *url, size_t *length)
{
	const char *s = strstr(url, "://"), *at;

	*length = 0;
	if (s == NULL)
		return url;
	s += 3;
	at = s + strcspn(s, "/?#");
	*length = at - s;
	at = memchr(s, '@', *length);
	if (at != NULL) {
		*length -= at + 1 - s;
		s = at + 1;
	}
	at = memchr(s, ':', *length);
	if (at != NULL)
		*length = at - s;
	return s;
}

/** Get the host of an address in small letters. */
static void copy_host(const char *url, char host[256])
{
	size_t length;
	const char *s = host_of(url, &length);

	if (length > 255)
		length = 255;
	memcpy(host, s, length);
	host[length] = 0;
	small_letters(host);
}

/** Whether two hosts belong to the same site. */
static bool same_site(const char *a, const char *b)
{
	const char *sa = nspsl_getpublicsuffix(a), *sb;

	if (sa == NULL)
		return strcmp(a, b) == 0;
	sb = nspsl_getpublicsuffix(b);
	return sb != NULL && strcmp(sa, sb) == 0;
}

/* exported function documented in content/adblock.h */
bool adblock_same_site(const char *a, const char *b)
{
	char host[256], other[256];

	copy_host(a, host);
	copy_host(b, other);
	return same_site(host, other);
}

/** Look for a rule for an address. */
static bool ask(const char *url, const char *page, unsigned int type)
{
	char text[LONGEST], page_host[256], host[256];
	struct request q = { .url = text, .page = page_host, .type = type };

	snprintf(text, sizeof(text), "%s", url);
	small_letters(text);
	text[strcspn(text, "#")] = 0;
	q.host = host_of(text, &q.host_length);
	if (q.host_length == 0 || q.host_length > 255)
		return false;
	copy_host(page, page_host);
	memcpy(host, q.host, q.host_length);
	host[q.host_length] = 0;
	q.third = same_site(host, page_host) == false;
	return find(&q);
}

/* exported function documented in content/adblock.h */
bool adblock_blocks(const char *url, const char *page, enum adblock_type type)
{
	static char *last_page;
	static bool last_allowed;

	if (rule_count == 0 || strncmp(url, "http", 4) != 0 ||
			strncmp(page, "http", 4) != 0)
		return false;
	if (last_page == NULL || strcmp(last_page, page) != 0) {
		free(last_page);
		last_page = strdup(page);
		last_allowed = ask(page, page, ON_PAGE);
	}
	return last_allowed == false && ask(url, page, type);
}

/** Read the options of a rule. Returns false for a rule that cannot be used. */
static bool read_options(struct rule *r, char *s)
{
	static const struct { const char *name; uint16_t type; } names[] = {
		{ "script", ADBLOCK_SCRIPT }, { "image", ADBLOCK_IMAGE },
		{ "stylesheet", ADBLOCK_STYLE }, { "css", ADBLOCK_STYLE },
		{ "subdocument", ADBLOCK_FRAME }, { "frame", ADBLOCK_FRAME },
		{ "xmlhttprequest", ADBLOCK_REQUEST },
		{ "xhr", ADBLOCK_REQUEST }, { "ping", ADBLOCK_REQUEST },
		{ "websocket", ADBLOCK_REQUEST }, { "font", ADBLOCK_FONT },
		{ "media", ADBLOCK_MEDIA }, { "object", ADBLOCK_OTHER },
		{ "other", ADBLOCK_OTHER }, { "document", ON_PAGE },
		{ "doc", ON_PAGE }, { "elemhide", ON_HIDING },
		{ "generichide", ON_COMMON_HIDING }, { "popup", 0 },
		{ "all", USUAL_TYPES }
	};
	uint16_t with = 0, without = 0;
	bool any = false, no;
	char *next;
	size_t i;

	for (; s != NULL; s = next) {
		next = strchr(s, ',');
		if (next != NULL)
			*next++ = 0;
		no = *s == '~';
		s += no;
		if (strcmp(s, "third-party") == 0 || strcmp(s, "3p") == 0) {
			r->third = no ? -1 : 1;
			continue;
		} else if (strcmp(s, "first-party") == 0 ||
				strcmp(s, "1p") == 0) {
			r->third = no ? 1 : -1;
			continue;
		} else if (strncmp(s, "domain=", 7) == 0) {
			r->domains = s + 7;
			continue;
		} else if (strcmp(s, "important") == 0) {
			r->important = true;
			continue;
		} else if (strncmp(s, "redirect=", 9) == 0 ||
				strcmp(s, "match-case") == 0) {
			continue;
		}
		for (i = 0; i < sizeof(names) / sizeof(*names); i++)
			if (strcmp(s, names[i].name) == 0)
				break;
		if (i == sizeof(names) / sizeof(*names))
			return false;
		if (no) {
			without |= names[i].type;
		} else {
			with |= names[i].type;
			any = true;
		}
	}
	r->types = (any ? with : USUAL_TYPES) & ~without;
	return r->types != 0;
}

/** Choose the list for a pattern: the longest word that is surely whole. */
static uint32_t *word_list(const struct rule *r)
{
	const char *s, *p = r->pattern;
	uint32_t hash, best = 0;
	size_t length = 0;
	bool first;

	while (*p != 0) {
		if (in_word(*p) == false) {
			p++;
			continue;
		}
		first = p == r->pattern ? r->start || r->host_start :
				p[-1] != '*';
		for (s = p, hash = 2166136261u; in_word(*p); p++)
			hash = mix(hash, *p);
		if (first && *p != '*' && (*p != 0 || r->end) &&
				(size_t) (p - s) > length) {
			length = p - s;
			best = 1 + hash % (WORD_LISTS - 1);
		}
	}
	return &by_word[best];
}

/** Get a place for one more entry of an array. */
static bool more_space(void **array, uint32_t count, uint32_t *space,
		size_t size)
{
	void *larger;

	if (count < *space)
		return true;
	larger = realloc(*array, (*space + 16384) * size);
	if (larger == NULL)
		return false;
	*array = larger;
	*space += 16384;
	return true;
}

/** Add a rule for requests. */
static void add_rule(char *s)
{
	struct rule r = { .types = USUAL_TYPES };
	uint32_t *list, hash;
	char *options, *end;
	size_t length;

	if (strncmp(s, "@@", 2) == 0) {
		r.allow = true;
		s += 2;
	}
	options = strrchr(s, '$');
	if (options != NULL && options[1] != 0 && options[1] != '/') {
		*options = 0;
		if (read_options(&r, options + 1) == false)
			return;
	}
	length = strlen(s);
	if (length > 1 && s[0] == '/' && s[length - 1] == '/')
		return;
	if (strncmp(s, "||", 2) == 0) {
		r.host_start = true;
		s += 2;
	} else if (*s == '|') {
		r.start = true;
		s++;
	}
	end = s + strlen(s);
	if (end > s && end[-1] == '|') {
		*--end = 0;
		r.end = true;
	}
	while (r.end == false && end > s && end[-1] == '*')
		*--end = 0;
	small_letters(s);
	if (*s == 0 && r.domains == NULL && r.third == 0 && r.allow == false)
		return;
	r.pattern = s;
	length = strspn(s, "abcdefghijklmnopqrstuvwxyz0123456789.-_");
	if (r.host_start && r.end == false && length > 0 && s[length] == '^' &&
			s[length + 1] == 0) {
		s[length] = 0;
		r.host_only = true;
		for (hash = 2166136261u; length > 0; length--)
			hash = mix(hash, s[length - 1]);
		list = &by_host[hash % HOST_LISTS];
	} else {
		list = word_list(&r);
	}
	if (rule_count == 0)
		rule_count = 1;
	if (more_space((void **) &rules, rule_count, &rule_space,
			sizeof(*rules)) == false)
		return;
	r.next = *list;
	*list = rule_count;
	rules[rule_count++] = r;
}

/** Whether a selector is one of the extensions of other blockers. */
static bool is_extended(const char *selector)
{
	static const char *const parts[] = { ":-abp-", ":has-text(", ":style(",
			":remove(", ":upward(", ":xpath(", ":matches-",
			":min-text-length(", ":watch-attr(", ":others(",
			"{", "}" };
	size_t i;

	if (selector[0] == '+' || selector[0] == '^')
		return true;
	for (i = 0; i < sizeof(parts) / sizeof(*parts); i++)
		if (strstr(selector, parts[i]) != NULL)
			return true;
	return false;
}

/** Add a rule that hides elements. */
static void add_hiding(char *domains, char *selector, bool allow)
{
	if (is_extended(selector) || more_space((void **) &hidings,
			hiding_count, &hiding_space, sizeof(*hidings)) == false)
		return;
	small_letters(domains);
	hidings[hiding_count].domains = domains;
	hidings[hiding_count].selector = selector;
	hidings[hiding_count++].allow = allow;
}

/** Add one line of a list. */
static void add_line(char *s)
{
	char *mark;

	if (*s == 0 || *s == '!' || *s == '[')
		return;
	for (mark = strchr(s, '#'); mark != NULL; mark = strchr(mark + 1,
			'#')) {
		if (mark[1] == '#') {
			*mark = 0;
			add_hiding(s, mark + 2, false);
			return;
		} else if (mark[1] == '@' && mark[2] == '#') {
			*mark = 0;
			add_hiding(s, mark + 3, true);
			return;
		} else if ((mark[1] == '?' || mark[1] == '$' ||
				mark[1] == '%' || mark[1] == '@') &&
				strchr(mark + 1, '#') != NULL) {
			return;
		}
	}
	add_rule(s);
}

/* exported function documented in content/adblock.h */
bool adblock_load(const char *path)
{
	FILE *f = fopen(path, "rb");
	char *text = NULL, *s, *end;
	long size;

	if (f == NULL)
		return false;
	if (fseek(f, 0, SEEK_END) == 0 && (size = ftell(f)) >= 0 &&
			(text = malloc(size + 1)) != NULL) {
		rewind(f);
		size = fread(text, 1, size, f);
		text[size] = 0;
	}
	fclose(f);
	if (text == NULL)
		return false;
	for (s = text; s != NULL; s = end) {
		end = strchr(s, '\n');
		if (end != NULL) {
			*end = 0;
			if (end > s && end[-1] == '\r')
				end[-1] = 0;
			end++;
		}
		add_line(s);
	}
	return true;
}

/** Write one style rule. */
static void write_hiding(FILE *f, const struct hiding *h)
{
	fprintf(f, "%s{display:none!important}\n", h->selector);
}

/** Whether a rule is part of the common style sheet. */
static bool is_common(const struct hiding *h)
{
	return h->allow == false && names_sites(h->domains) == false;
}

/* exported function documented in content/adblock.h */
const char *adblock_common_css(size_t *length)
{
	uint32_t i;
	FILE *f;

	if (common == NULL && hiding_count > 0) {
		f = open_memstream(&common, &common_length);
		if (f != NULL) {
			for (i = 0; i < hiding_count; i++)
				if (is_common(&hidings[i]))
					write_hiding(f, &hidings[i]);
			fclose(f);
		}
	}
	*length = common_length;
	return common;
}

/** Whether one of the exceptions of a page is for a selector. */
static bool is_excepted(const struct hiding **list, uint32_t count,
		const char *selector)
{
	uint32_t i;

	for (i = 0; i < count; i++)
		if (strcmp(list[i]->selector, selector) == 0)
			return true;
	return false;
}

/* exported function documented in content/adblock.h */
char *adblock_page_css(const char *page, bool *with_common)
{
	const struct hiding **excepted, *h;
	char host[256], *text = NULL;
	size_t length = 0;
	uint32_t i, count = 0;
	bool usual, own = false;
	FILE *f;

	*with_common = false;
	if (hiding_count == 0 || strncmp(page, "http", 4) != 0 ||
			ask(page, page, ON_PAGE) || ask(page, page, ON_HIDING))
		return NULL;
	usual = ask(page, page, ON_COMMON_HIDING) == false;
	copy_host(page, host);
	excepted = malloc(hiding_count * sizeof(*excepted));
	f = excepted == NULL ? NULL : open_memstream(&text, &length);
	if (f == NULL) {
		free(excepted);
		return NULL;
	}
	for (i = 0; i < hiding_count; i++) {
		h = &hidings[i];
		if (*h->domains == 0 ? h->allow : h->allow == in_domains(host,
				h->domains, ',') && (h->allow || is_common(h)))
			excepted[count++] = h;
	}
	for (i = 0; usual && own == false && count > 0 && i < hiding_count; i++)
		own = is_common(&hidings[i]) && is_excepted(excepted, count,
				hidings[i].selector);
	*with_common = usual && own == false;
	for (i = 0; i < hiding_count; i++) {
		h = &hidings[i];
		if (h->allow || (is_common(h) ? own == false : in_domains(host,
				h->domains, ',') == false))
			continue;
		if (is_excepted(excepted, count, h->selector) == false)
			write_hiding(f, h);
	}
	fclose(f);
	free(excepted);
	if (length == 0) {
		free(text);
		return NULL;
	}
	return text;
}
