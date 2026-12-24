"""Make a small FAT16 card image from a folder:  mkcard.py folder out.img"""
import os,sys,struct
SPC,RES,NROOT,TOT,START=4,1,512,65536,128
class Card:
    def __init__(s):
        s.fsz=(TOT//SPC*2+511)//512; s.data0=RES+2*s.fsz+NROOT*32//512; s.ncl=(TOT-s.data0)//SPC
        s.img=bytearray(TOT*512); s.fat=[0xfff8,0xffff]
    def store(s,b):
        if not b: return 0
        n=(len(b)+SPC*512-1)//(SPC*512); c=len(s.fat)
        if c+n>s.ncl: raise SystemExit('card full')
        s.fat+=[c+i+1 for i in range(n-1)]+[0xffff]; o=(s.data0+(c-2)*SPC)*512; s.img[o:o+len(b)]=b; return c
    def entries(s,path,parent,me):
        out=b''; names=set()
        for k,n in enumerate(sorted(os.listdir(path))):
            p=os.path.join(path,n); isd=os.path.isdir(p)
            sn=('F%07d'%k)[:8].encode()+b'   '; ck=0
            for c in sn: ck=((ck>>1)|((ck&1)<<7))+c&255
            u=[ord(c) for c in n]; 
            if len(u)%13: u.append(0)
            while len(u)%13: u.append(0xffff)
            parts=[u[i:i+13] for i in range(0,len(u),13)]
            for i in range(len(parts)-1,-1,-1):
                q=struct.pack('<13H',*parts[i]); out+=bytes([(i+1)|(0x40 if i==len(parts)-1 else 0)])+q[:10]+bytes([15,0,ck])+q[10:22]+b'\0\0'+q[22:]
            if isd: sub=s.dir(p,me); cl,sz=sub,0
            else: b=open(p,'rb').read(); cl,sz=s.store(b),len(b)
            out+=sn+bytes([0x10 if isd else 0x20])+b'\0'*10+struct.pack('<HHHI',0,(28<<9)|0x21,cl,sz)
        return out
    def dir(s,path,parent):
        # reserve this folder's clusters first so that children can point back
        n=sum((len(x)+12)//13+2 for x in os.listdir(path))+3; me=s.store(b'\1'*(n*32))
        e=lambda nm,c: nm.ljust(11).encode()+b'\x10'+b'\0'*10+struct.pack('<HHHI',0,(28<<9)|0x21,c,0)
        b=e('.',me)+e('..',parent)+s.entries(path,parent,me); o=(s.data0+(me-2)*SPC)*512
        s.img[o:o+n*32]=b.ljust(n*32,b'\0'); return me
def main(src,out):
    c=Card(); r=c.entries(src,0,0); assert len(r)<=NROOT*32
    o=(RES+2*c.fsz)*512; c.img[o:o+len(r)]=r
    f=struct.pack('<%dH'%len(c.fat),*c.fat)
    for k in(0,1): o=(RES+k*c.fsz)*512; c.img[o:o+len(f)]=f
    b=b'\xeb\x3c\x90MSDOS5.0'+struct.pack('<HBHBHHBHHHII',512,SPC,RES,2,NROOT,0,0xf8,c.fsz,63,16,START,TOT)+b'\x80\0\x29\1\2\3\4MTSEMU     FAT16   '
    c.img[0:len(b)]=b; c.img[510:512]=b'\x55\xaa'
    m=bytearray(START*512); m[446:462]=b'\0\1\1\0\x0b\xfe\xff\xff'+struct.pack('<II',START,TOT); m[510:512]=b'\x55\xaa'
    open(out,'wb').write(m+c.img); print('files stored, clusters used',len(c.fat))
main(*sys.argv[1:3])
