gcc -m32 -march=pentium4 -mtune=generic -O2 -mfpmath=sse -msse2 -no-pie -fno-pic -Wall -o bench/path bench/path.c prefix/lib/nsfb_rows.o -lm && echo "C for SSE:" && bench/path
gcc -m32 -march=pentium4 -mtune=generic -O2 -no-pie -fno-pic -o bench/path87 bench/path.c prefix/lib/nsfb_rows.o -lm && echo "C as the browser is built:" && bench/path87
