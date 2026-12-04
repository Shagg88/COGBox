"""imports: the import thunks of a loaded Xbox 360 image, by name (ours, MIT). Each import is a variable record holding
(lib << 16 | ordinal), then its code thunk's address. Pass the PATCHED header (xextool patch --header-out): a title
update moves the thunks. Names from the SDK's export tables (REXGLUE_SDK, default third_party/rexglue-sdk).
usage: imports.py header.bin image.bin"""
import sys,struct,re
import os
_H=os.path.dirname(os.path.abspath(__file__)); sys.path.insert(0,os.path.join(_H,'xextool')); sys.path.insert(0,_H)
import xextool
from funcscan import Image
S=os.environ.get('REXGLUE_SDK', os.path.join(_H,'..','..','third_party','rexglue-sdk'))+'/src/kernel/'
tabs={}
for lib,f in [('xam','xam/export_table.inc'),('xboxkrnl','xboxkrnl/export_table.inc')]:
    t={}
    try:
        for l in open(S+f):
            m=re.search(r'XE_EXPORT\(\w+,\s*0x([0-9A-F]+),\s*(\w+)',l)
            if m: t[int(m.group(1),16)]=m.group(2)
    except FileNotFoundError: pass
    tabs[lib]=t
def thunks(xex_path, img):
    x=xextool.Xex(open(xex_path,'rb').read())
    off,blob=x.opt_blob(0x000103FF)
    size,strsz,cnt=struct.unpack_from('>III',blob,0)
    names=[s.decode() for s in blob[12:12+strsz].split(b'\0') if s]
    out={}; o=12+strsz
    for i in range(cnt):
        rsize=struct.unpack_from('>I',blob,o)[0]
        name_idx,n=struct.unpack_from('>HH',blob,o+36)
        recs=struct.unpack_from('>%dI'%n,blob,o+40)
        lib=names[name_idx].split('.')[0]
        hdr=x.data  # the record values live in the image before loading: read the ORIGINAL words from the header copy
        prev=None
        for r in recs:
            if img.in_code(r):
                if prev is not None: out[r]=(lib, tabs.get(lib,{}).get(prev&0xFFFF, hex(prev&0xFFFF)))
            else:
                prev=struct.unpack_from('>I',img.raw,r-0x82000000)[0]
        o+=rsize
    return out
if __name__=='__main__':
    img=Image(sys.argv[2])
    for a,(l,n) in sorted(thunks(sys.argv[1],img).items()): print(f"{a:08X}\t{l}\t{n}")
