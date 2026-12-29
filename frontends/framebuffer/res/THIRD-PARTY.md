# Files from other projects

- `easylist.txt` and `easyprivacy.txt` come from https://easylist.to, version of
  27 December 2026. They are the work of the EasyList authors. Their licence is
  GPL version 3 or later, or CC BY-SA 3.0 or later. We use them under CC BY-SA:
  https://easylist.to/pages/licence.html
- `TwemojiMozilla.ttf` comes unchanged from Firefox. Source:
  https://github.com/mozilla/twemoji-colr. The pictures are Twemoji, copyright
  Twitter, Inc and other contributors, licence CC-BY 4.0
  (https://creativecommons.org/licenses/by/4.0/). The program that builds the
  font is copyright Mozilla Foundation, Apache licence 2.0.
- `DroidSansFallbackFull.ttf` comes from Android, Apache licence 2.0
  (https://www.apache.org/licenses/LICENSE-2.0).

To update the lists, download them again and build the browser:

    curl -sSfO https://easylist.to/easylist/easylist.txt
    curl -sSfO https://easylist.to/easylist/easyprivacy.txt
