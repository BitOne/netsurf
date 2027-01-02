# NetSurf for KolibriOS

This is a port of NetSurf to KolibriOS. It uses SpiderMonkey, the JavaScript engine of Firefox. The browser is one
KolibriOS program and runs on the stock kernel.

It is a fork and not a version of the NetSurf project. Please do not report its
problems to them.

It is a prototype. See "Limits" before you use it.

## Build

You need Linux with docker, git, curl, python3, rsync and patch, and about 15 GB
of free disk space.

    frontends/kolibrios/build.sh [ADDRESS]

The result is `build/native/br/floppy.img` and `build/native/br/disk.img` in this
folder. The first build compiles SpiderMonkey and takes a while. `DEBUG=1` sends
the log to COM1.

The program runs on all 32 bit x86 processors with SSE2.
`TARGET_CPU=pentium-m` makes it for one processor, with a name that gcc, Rust and
FFmpeg know. Remove the `build` folder before you choose another one.

`FLOPPY_FILES=FOLDER` adds the files of a folder to the floppy image, for example
a driver as `DRIVERS/NAME.SYS`.

The build downloads the source of Firefox, FFmpeg, HarfBuzz and musl, and the NetSurf
libraries with the versions in `sources.txt`. Six libraries are forks with
our changes. NetSurf itself is copied from this repository.

## Install

Copy `NETSURF`, `NETSURF.BIN` and `netsurf.dat` from `build/native/br/` to one
folder on the disk of KolibriOS, and start `NETSURF`. Settings are saved in
`profile.dat` in the same folder.

The clock of KolibriOS has no time zone. If it shows local time, add a line to the
`[system]` part of `/sys/settings/system.ini`, in the form of the `TZ` variable:
`timezone=CET-1CEST,M3.5.0,M10.5.0/3` is the one for Paris. Without this line the
browser takes the clock as UTC.

## How it works

- **NetSurf** does the layout and the drawing, with its framebuffer frontend. The
  `kolibri` surface of our `libnsfb` draws in a KolibriOS window.
- **SpiderMonkey** comes from the source of Firefox ESR 140.17, with its
  compiler for JavaScript and its memory allocator (`patches/`).
- **The C library** is musl. In place of Linux it calls a small system part
  (`sys/`), which is linked into the program. It turns files, memory, threads
  and sockets into KolibriOS functions.
- **Video and sound** are decoded by a part of FFmpeg 8.1.4 (LGPL 2.1 or later),
  only H.264 and AAC.
- **FASM**: `NETSURF` is a small loader (`sys/boot.asm`) that reads the browser from
  `NETSURF.BIN` and unpacks it. The file is packed by `tools/pack.c` as one LZ4
  block, which makes it about half as large to read. The rows of images, text and
  filled shapes are drawn by `rows.asm` in libnsfb, and `kolibri.asm` in libnsfb
  copies them to the screen. `sys/media_rows.asm` gives the pictures of videos their
  size and colours. All use SSE2. The build turns them on with `NSFB_FASM` for
  libnsfb and `NETSURF_FASM` for NetSurf. Other builds use C code, which gives the
  same pixels.
- `netsurf.dat` holds the fonts, the certificates and other files that the
  browser reads.

## Standards

- Acid3: 100/100, and the picture is the same as the reference, pixel by pixel.
  The loop of test 69 needs 4 to 5 attempts and test 26 can take more than 33 ms,
  so the page reports these two as "less than perfect".
- Acid2: the face is right. 16 pixels of 28,224 differ from the reference picture.
- Acid3 is from 2008 and is no longer the measure for browsers. Today that is
  web-platform-tests. We ran 19,881 of its tests about CSS, the DOM, canvas and
  animations with three browsers on Linux: ours passes 13,788, Firefox 15,646 and
  Chrome 16,712. Of the 14,792 tests that Firefox and Chrome both pass, ours
  passes 85 %.

## Video

YouTube opens and plays with sound, but **YouTube stops most videos after one
minute** with "Something went wrong". It does this to viewers that it takes for
robots. An automated Chrome without an account got the same result. We do not work
around it. Shorter videos play to the end. We did not try with an account.

Videos of other sites have no such limit. `<video>` and `<audio>` work with MP4 files, and
scripts can give the data in parts (Media Source Extensions).

- Only H.264 video and AAC sound. No VP9, AV1, Opus or WebM.
- At most 480 lines and 30 pictures per second. The browser measures once how
  fast the computer is, and offers less lines on a slow one: 360, 240 or 144.
- The sound goes through the `SOUND` and `INFINITY` drivers of KolibriOS.
  Without a sound card the video plays silently.
- No protected videos (DRM), no live subtitles in files, no picture in picture.
- YouTube asks about cookies at each start, unless cookies are kept (see
  [Cookies](#cookies)).
- The home page of YouTube shows no videos to a visitor without a history. It
  says "Try searching to get started". This text comes from YouTube. Search for
  something, and the results show.

## Drawing on the screen

The kernel function that draws a picture (65) handles every pixel on its own. The
browser writes to the screen memory itself, with SSE2 (`kolibri.asm` in libnsfb).
In QEMU a full window of 983x653 takes 0.3 ms instead of 1.1 ms on average.

The kernel still draws in these cases:

- small areas
- parts that another window or menu covers
- while the mouse moves, and around the pointer
- screens that do not have 32 bits per pixel

## Ad blocker

The browser has an ad blocker. Click the shield in the toolbar to turn it on or
off. It uses the lists EasyList and EasyPrivacy, which uBlock Origin uses too
(`frontends/framebuffer/res/`). It blocks requests and hides elements. It is not uBlock Origin:
it does not run scriptlets, and you cannot pick elements or add lists in the
window.

## Cookies

Cookies are forgotten when the browser closes. Click the cookie in the toolbar to
keep them on the disk. Sites then remember your answers and your sign-ins. Click
it again to stop, which also deletes the saved cookies.

Cookies are saved within 30 seconds after a change, and when the browser closes.
They are not encrypted: a person who can read the disk can use your sign-ins.
Cookies that a site made for one session only are never saved.

## Mobile sites

Click the phone in the toolbar to get the version of sites for phones. It often
fits a small screen better. Click it again to go back to the
normal version. The choice is for all sites. It is written to the disk at once
and kept when the disk can be written.

When it is on, the browser:

- says that it is a phone in its name, so sites send their mobile version,
- gives a width below 768 pixels to pages that have only one version,
- follows the link to a mobile version that a page can have.

A site without a mobile version looks the same with or without it.

## YouTube

The address `resource:youtube.html` opens a small page that replaces the YouTube
site on slow computers. It shows a search box and the results. A click plays the
video in the embedded player of YouTube. The page has no toolbar, so it looks
like a program of its own. To get an icon on the desktop, add an entry to
`SETTINGS/ICON.INI` with the path of `NETSURF` and this address as `param`.

- The owner of a video can forbid the embedded player. The page then says so, and
  "Full page" opens the video on the YouTube site.
- There is no account, and no comments.
- The page reads the data that YouTube sends to its own site. It can stop working
  when YouTube changes that.

Only pages that come with the browser can read other sites like this. They are
listed in `content/fetchers/resource.c`, and they lose this right inside a frame.

## Size of pages

Click the "A" in the toolbar to change the size of pages. There are three steps:

- 100%: the full size.
- 80%: on a screen of 800 pixels, pages see a window that is 1000 pixels wide.
- 62.5%: on a screen of 800 pixels, pages see a window that is 1280 pixels wide.
  Many sites then show their layout for a computer.

The choice is kept with the ones of the two other buttons, in the option
`page_zoom` (in 1/1000). Ctrl and minus, Ctrl and equals, and Ctrl and 0 also
change the size, but only until the browser closes.

How it works: the page is laid out at its full size and drawn smaller. Letters
keep their places from the full size, to a quarter of a pixel, so words do not
touch. A border stays at least one pixel wide. The page scrolls in steps that
are whole pixels at both sizes (5 pixels at 62.5%, 4 pixels at 80%), so the part
that is copied fits the part that is drawn again.

## Loading

A blue bar below the toolbar shows that a page is loading. It grows with time,
it does not measure what is left. It goes away when the page and its pictures
are there. The bar is also there on the full screen.

## Full screen

Press F11, or click the button with four corners in the toolbar. The page then
covers the whole screen, without the window frame, the toolbar and the taskbar.
Only the vertical scrollbar and the loading bar stay.

To get the toolbar, move the mouse to the top edge of the screen. It goes away
when the mouse moves back into the page. It stays while you type an address.

Press F11 again, or click the same button, to go back to the window.

The full screen button inside a page, such as the one of a video player, does
not work.

## Emoji

Emoji have colours. They come from the font Twemoji, which Firefox uses too
(`frontends/framebuffer/res/THIRD-PARTY.md` has its source and licence).

## Speed

Measured in QEMU on the same computer. "Our Firefox" is a port of Firefox to
KolibriOS that is not in this repository.

| | Native | Our Firefox |
|---|---|---|
| Kraken 1.1 (ms, lower is better) | 691 | 699 |
| Speedometer 3.1 (higher is better) | 11.0 | 9.8 |
| Large Wikipedia page, time to load (s) | 2.3 | 3.4 |
| Most memory used in Speedometer (MB) | 258 | 865 |

The memory was measured with the version before video. Firefox is still faster in
some of the 20 apps of Speedometer: WebComponents, Svelte, Preact, Lit and
Perf-Dashboard.

What makes it fast:

- Pictures outside of the window are loaded later when the page asks for it.
- When a script changes the page, only the boxes, styles and layouts that depend
  on the change are made again.
- A class change looks again at the siblings of an element only when a rule asks for
  them. On a page with 12,000 elements it takes 7 ms instead of 68 ms (measured on
  Linux).
- Elements that match the same rules, in a parent with the same style, share one
  style. The rules are matched each time, but the style is made once
  (`libcss/src/select/matched.c`).
- A box remembers the sizes that were found for its content, for up to 16 widths.
  Content that was only measured gets its places at the end, once.
- `scripts/fast-mutex.py` puts a short path in the locks of the memory allocator.
- The engine and the browser part are compiled with counts of what runs most.
  The counts come from the same benchmarks, `counts/` has them. The builds
  of Firefox do the same.
- KolibriOS runs programs on one processor only, so the program is built without
  `lock` prefixes. **If KolibriOS starts to run threads of a program on several
  processors, build with `LOCKS=1`**, or the memory of the browser gets damaged.
- `sys/string.c` copies and compares memory with SSE2.

To make the counts again after large changes:

    sh scripts/build-fast.sh generate
    scripts/in env FAST=1 EXTRA=-lgcov sh ../../scripts/linux.sh ../native/fast-train
    (cd build/ns; BIN=../native/fast-train sh train.sh)
    sh scripts/build-fast.sh use
    sh scripts/counts.sh pack

The last command also packs the counts of the engine. They come from
`PROFILE=generate` in `scripts/build-engine.sh`.

We compared other JavaScript engines. V8 is faster in code that runs for a long
time, but takes 1.7 times as long the first time a page runs its code, and it
is slower in Kraken. JavaScriptCore no longer compiles JavaScript on 32-bit x86.
So SpiderMonkey stays.

Waiting costs almost nothing. The network thread sleeps when no connection is
open, and the kernel's network event wakes it when data arrives. The main loop
also waits for data and not only for the next 10 ms step.

## Limits

- Uploads of more than about 250 KB can hang on the standard KolibriOS kernel.
  The kernel sends packets in the wrong order and does not send lost ones again.
  Pull request 780 of KolibriOS repairs a part of it, but is not merged yet.
- No WebGL, WebSocket or database storage. Gmail was not tried with an account.
- Some large sites turn away browsers that they do not know. We do not work around
  that.
- CSS features that are missing: anchor positioning, `border-image`, and some
  rarely used details.
- Bookmarks are not saved.
- A page does not get `wheel` events. The wheel only scrolls.
- Emoji are not drawn in a `<canvas>`.
- Spectre protection of the engine is on. It costs some speed.
- No sandbox: a bug in the browser gives a page control of the program.
- Not tested on a real computer, only in QEMU. The smallest screen that was
  tested is 640x480.

## Tests

The build copies the tools of `tests/linux/` to `build/ns/`:

- `check.sh`: builds and checks Acid2, Acid3 and a list of scripted pages
- `smoke.py` (in `tests/`): uses the browser in QEMU with real keys and clicks:
  addresses, links, forms, scrolling, errors, full screen. Run it before each
  release
- `wpt.py`: runs web-platform-tests, `wptcmp.py` compares two results
- `keep.sh`: compares each partial update of a page with a complete one
- `pages/fuzz.html`, `pages/fuzzp.html`: change a page at random and compare the
  styles or the picture with a new copy
- `pages/change.html`, `pages/changes.html`: time of small changes in large pages
- `pages/seek.html`: jumps in videos that are not playing
- `prof/run.sh`: shows where the time goes
- `regr.sh`: runs all CSS tests, `rerun.sh` repeats what got worse
- `bench/run.sh`, `bench/path.sh`, `bench/media.sh`: speed of the drawing, and
  FASM against C code pixel by pixel

Acid, web-platform-tests and Speedometer are not included.
`scripts/page.sh` opens a page in QEMU.

## Folders

- `sys/`: system part, start code and loader
- `scripts/`: build scripts
- `docker/`: the images that the build runs in
- `patches/`: changes to SpiderMonkey
- `counts/`: counts of what runs most, for the compiler
- `harfbuzz/`: settings of HarfBuzz
- `tools/`: scripts that make and run disk images

## Licence

The files of this port have the licence of NetSurf, GPL version 2 (`COPYING`).
`patches/firefox.patch` has the licence of the files that it changes.
