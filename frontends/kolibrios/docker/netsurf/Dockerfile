FROM --platform=linux/386 alpine:3.24
RUN apk add --no-cache build-base ccache mozjs-dev openssl-dev curl-dev freetype-dev libpng-dev libjpeg-turbo-dev libwebp-dev expat-dev zlib-dev gperf flex bison perl perl-html-parser python3 font-dejavu font-liberation xxd bash file gdb git coreutils findutils sed grep
RUN mkdir -p /usr/share/fonts/netsurf /usr/share/netsurf && ln -s /usr/share/fonts/liberation/*.ttf /usr/share/fonts/dejavu/*.ttf /usr/share/fonts/netsurf/
COPY --from=kolibri-tools /usr/bin/fasm /usr/bin/fasm
COPY --from=kolibri-tools /lib32/ld-linux.so.2 /lib32/libc.so.6 /lib/
