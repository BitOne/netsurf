gcc -m32 -march=pentium4 -mtune=generic -O2 -no-pie -fno-pic -Wall -Inetsurf/content/handlers -Dmedia_row_stretch=c_stretch -Dmedia_row_rgb=c_rgb -c -o bench/c_rows.o netsurf/content/handlers/html/media_rows.c
gcc -m32 -march=pentium4 -mtune=generic -O2 -no-pie -fno-pic -Wall -Inetsurf/content/handlers -o bench/media bench/media.c bench/c_rows.o media_rows.o && bench/media
