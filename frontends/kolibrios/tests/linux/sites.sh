#!/bin/sh
# Open real sites and report crashes. Usage: sites.sh [ADDRESS...]
# BIN should have the allocator of Firefox (scripts/linux.sh), as it overwrites
# freed memory. The pictures are out/site.NUMBER.png.
cd "$(dirname "$0")" || exit 1
[ $# -gt 0 ] || set -- https://en.wikipedia.org/wiki/KolibriOS \
	https://news.ycombinator.com https://www.bbc.com/news \
	https://github.com/torvalds/linux https://developer.mozilla.org/en-US/ \
	https://lwn.net https://www.lemonde.fr https://stackoverflow.com \
	https://old.reddit.com https://kolibrios.org/en/ https://www.debian.org \
	https://duckduckgo.com/?q=kolibrios https://www.nytimes.com \
	https://www.theguardian.com https://archive.org https://www.php.net \
	https://www.python.org https://react.dev https://vuejs.org https://angular.dev \
	https://www.openstreetmap.org https://www.imdb.com https://www.apple.com \
	https://arstechnica.com
i=0
for u in "$@"; do
	i=$((i + 1))
	(r=$(./in env BIN="${BIN:-../native/nsfb}" LIMIT=60 \
		NSARGS="--enable_javascript=1" sh shot.sh "$u" out/site.$i.png \
		${MS:-15000} 1000 700 2>&1 | head -1)
	echo "$i $u $r") &
	[ $((i % 6)) = 0 ] && wait
done
wait
