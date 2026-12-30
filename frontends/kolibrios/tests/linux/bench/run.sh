gcc -m32 -march=pentium4 -mtune=generic -O2 -no-pie -fno-pic -Iprefix/include -o bench/plot bench/plot.c -Wl,--whole-archive prefix/lib/libnsfb.a -Wl,--no-whole-archive -lm 2>&1 | grep -E "error|undefined" | head
bench/plot
gcc -m32 -march=pentium4 -mtune=generic -O2 -no-pie -fno-pic -o bench/same bench/same.c prefix/lib/nsfb_rows.o && bench/same
