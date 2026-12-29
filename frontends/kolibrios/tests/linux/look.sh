#!/bin/sh
# Build, take the Acid2 picture and put it next to the reference.
cd "$(dirname "$0")" || exit 1
./in sh ../../scripts/build-app.sh "$PWD" 2>&1 | grep -E "error|warning|undefined"
./acid2.sh; python3 -c "
from PIL import Image
a=Image.open('out/x.png').resize((672,672),0); b=Image.open('acid/acid2/reference.png').convert('RGB').resize((672,672),0); c=Image.new('RGB',(1360,672)); c.paste(a,(0,0)); c.paste(b,(688,0)); c.save('out/y.png')"
