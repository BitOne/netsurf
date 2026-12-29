gcc -m32 -march=pentium-m -O2 -no-pie -fno-pic -Iprefix/include -o bench/plot bench/plot.c -Wl,--whole-archive prefix/lib/libnsfb.a -Wl,--no-whole-archive -lm 2>&1 | grep -E "error|undefined" | head
bench/plot
gcc -m32 -march=pentium-m -O2 -no-pie -fno-pic -o bench/same bench/same.c prefix/lib/rows.o && bench/same
