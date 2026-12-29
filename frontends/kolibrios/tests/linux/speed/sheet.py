import sys,subprocess,os
from PIL import Image
o=sys.argv[1];w,h=int(sys.argv[2]),int(sys.argv[3]);ims=[]
for t in sys.argv[4:]:
    p='out/sh-'+os.path.basename(t)[:-5]+'.png'
    subprocess.run(['python3','-I','side.py',p,str(w),str(h),t],capture_output=True)
    i=Image.open(p).convert('RGB').crop((0,30,2*w+12,h+4)); ims.append(i)
W=max(i.width for i in ims);c=2 if len(ims)>3 else 1
rows=(len(ims)+c-1)//c;H=max(i.height for i in ims)
s=Image.new('RGB',(W*c,H*rows),'red')
for k,i in enumerate(ims): s.paste(i,((k%c)*W,(k//c)*H))
s.save(o);print(s.size)
