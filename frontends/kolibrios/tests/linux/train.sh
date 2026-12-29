#!/bin/sh
# Run pages with a counting program, BIN gives another one. See scripts/linux.sh.
# Each group stops as soon as its score is there.
cd "$(dirname "$0")" || exit 1
rm -f ../native/profile.log
r() { ./in env BIN=${BIN:-../native/train} LIMIT=300 NSARGS="--enable_javascript=1" sh shot.sh "http://127.0.0.1:8000/$2" "out/tr.$1.png" "${3:-170000}" >/dev/null 2>&1; }
U="sp3/index.html?startAutomatically=true&iterationCount=2&suites="
r a "${U}TodoMVC-JavaScript-ES5-Complex-DOM,TodoMVC-React-Redux-Complex-DOM,Editor-TipTap,TodoMVC-Lit-Complex-DOM" &
r b "${U}TodoMVC-React-Complex-DOM,TodoMVC-Angular-Complex-DOM,TodoMVC-Backbone-Complex-DOM,Charts-observable-plot" &
r c "${U}TodoMVC-Vue-Complex-DOM,TodoMVC-Preact-Complex-DOM,TodoMVC-Svelte-Complex-DOM,Editor-CodeMirror" &
wait
r d "${U}NewsSite-Next,TodoMVC-jQuery-Complex-DOM,TodoMVC-WebComponents-Complex-DOM" &
r e "${U}NewsSite-Nuxt,TodoMVC-JavaScript-ES6-Webpack-Complex-DOM,Perf-Dashboard" &
r f "${U}Charts-chartjs,React-Stockcharts-SVG" &
wait
grep -o "SCORE [0-9.]*\|SUITE [A-Za-z0-9-]*" out/tr.?.png.log
find ../native/profile -name '*.gcda' | wc -l
