import capstone as C,struct,sys
md=C.Cs(C.CS_ARCH_SH,C.CS_MODE_SH4|C.CS_MODE_LITTLE_ENDIAN|getattr(C,'CS_MODE_SHFPU',0))
def dis(d,base,a,b,out=print):
    off=a-base
    for o in range(a-base,b-base,2):
        w=struct.unpack('<H',d[o:o+2])[0];i=next(md.disasm(d[o:o+2],base+o),None);t=i.mnemonic+' '+i.op_str if i else '.word %04x'%w
        A=base+o
        if w>>12==0xd:
            x=(A&~3)+4+(w&255)*4-base
            if x+4<=len(d):t+='  ;=%08x'%struct.unpack('<I',d[x:x+4])[0]
        if w>>12==9:
            x=o+4+(w&255)*2
            if x+2<=len(d):t+='  ;=%04x'%struct.unpack('<H',d[x:x+2])[0]
        out('%08x %04x %s'%(A,w,t))
if __name__=='__main__':
    d=open(sys.argv[1],'rb').read();fo=int(sys.argv[2],0);n=int(sys.argv[3],0);base=int(sys.argv[4],0)
    dis(d[fo:fo+n],base,int(sys.argv[5],0),int(sys.argv[6],0))
