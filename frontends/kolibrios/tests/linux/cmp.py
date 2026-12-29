"""Compare a part of a picture with a reference. Usage: cmp.py SHOT REF X Y [DIFF.png]"""
import sys
from PIL import Image, ImageChops
a=Image.open(sys.argv[1]).convert('RGB'); b=Image.open(sys.argv[2]).convert('RGBA')
bg=Image.new('RGBA',b.size,'white'); bg.alpha_composite(b); b=bg.convert('RGB')
x,y=int(sys.argv[3]),int(sys.argv[4]); a=a.crop((x,y,x+b.width,y+b.height))
d=ImageChops.difference(a,b).convert('L').point(lambda v:255 if v else 0)
print('different pixels',d.histogram()[255],'of',b.width*b.height,'box',d.getbbox())
if len(sys.argv)>5: a.save(sys.argv[5])
