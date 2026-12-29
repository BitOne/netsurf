#!/bin/sh
# Compare the Acid3 page with the reference page, both drawn by this browser.
cd "$(dirname "$0")" || exit 1
sed 's/{{host}}/example.com/' acid/acid3/reference.sub.html > acid/acid3/ref.html
./in env NSARGS="--enable_javascript=1" sh shot.sh http://127.0.0.1:8000/acid3/test.html out/a3.png 5000 >/dev/null 2>&1 &
./in sh shot.sh http://127.0.0.1:8000/acid3/ref.html out/a3ref.png 1500 >/dev/null 2>&1 &
wait
python3 -I - <<'P'
from PIL import Image, ImageChops
a=Image.open('out/a3.png').convert('RGB').crop((0,30,980,740)); b=Image.open('out/a3ref.png').convert('RGB').crop((0,30,980,740))
d=ImageChops.difference(a,b).convert('L').point(lambda v:255 if v else 0)
print('acid3 picture: different pixels',d.histogram()[255],'box',d.getbbox())
d.save('out/a3d.png')
P
