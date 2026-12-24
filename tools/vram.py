"""vram.py dump out.png  addr:stride:width:height ...   (16-bit surfaces, hex address)"""
import sys,numpy as np
from PIL import Image
v=np.fromfile(sys.argv[1],dtype=np.uint8);o=[]
for a in sys.argv[3:]:
    ad,st,w,h=a.split(':');ad=int(ad,16);st,w,h=int(st),int(w),int(h)
    p=np.lib.stride_tricks.as_strided(v[ad:ad+st*h].copy(),(h,st)).copy().view('<u2')[:,:w].astype(int)
    o.append(Image.fromarray(np.dstack([(p>>10&31)*8,(p>>5&31)*8,(p&31)*8]).astype(np.uint8)))
W=max(i.width for i in o);im=Image.new('RGB',(W,sum(i.height+6 for i in o)),(90,0,90));y=0
for i in o:im.paste(i,(0,y));y+=i.height+6
im.save(sys.argv[2])
