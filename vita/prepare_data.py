#!/usr/bin/env python3
"""Prepare launch data locally: a case-normalized, indexed pack split below FAT32's file limit."""
import json,hashlib,sys,struct,re,os
from pathlib import Path
from collections import Counter
base=Path(__file__).resolve().parent.parent
sys.path.insert(0,str(base/'port/tools'))
from extract_iso import find_partition, read_dir, SECTOR, MAGIC
iso=Path(sys.argv[1]);target=base/'build'/'SSXTricky'
meta=[];seen=set();addresses=set();U32=struct.Struct('<I')
def traverse(disc,offset,folder,sector,nbytes):
    if len(folder)>255 or nbytes>16*1024*1024 or (sector,nbytes) in addresses:
        raise ValueError('invalid XDVDFS directory')
    addresses.add((sector,nbytes))
    for name,(s,n,isdir) in sorted(read_dir(disc,offset,sector,nbytes).items()):
        path=(folder+'/'+name).lstrip('/')
        if name in ('','.','..') or re.search(r'[/\\:\x00-\x1f]',name) or path in seen or len(path)>241:
            raise ValueError('invalid XDVDFS path')
        seen.add(path)
        if offset+s*SECTOR+n>iso.stat().st_size:raise ValueError('incomplete source')
        if isdir:
            if n:traverse(disc,offset,path,s,n)
        else:meta.append((path,offset+s*SECTOR,n))
with open(iso,'rb') as f:
    off=find_partition(f)
    if off is None:raise ValueError('No XDVDFS volume')
    f.seek(off+32*SECTOR+len(MAGIC)); root=struct.unpack('<II',f.read(8))
    traverse(f,off,'',*root)
    print('files',len(meta),'total',sum(n for _,_,n in meta),'max',max(n for _,_,n in meta),flush=True)
    print('types',Counter(Path(p).suffix for p,_,_ in meta).most_common(16),flush=True)
    x=next(n for n in meta if n[0]=='default.xbe');f.seek(x[1])
    if hashlib.sha256(f.read(x[2])).hexdigest()!='0128bbf6f86cc27307156f9206245115a9950541317d05b7037cab6ef063c84a':
        raise ValueError('unexpected retail executable')
    if '--make' not in sys.argv:sys.exit(0)
    target.mkdir(parents=True,exist_ok=True)
    if (target/'data.idx').exists():sys.exit('Private archive already prepared; move it aside first')
    at=0;chunk=None;sha=hashlib.sha256()
    with (target/'data.tmp').open('xb') as index:
        index.write(b'OTI1'+U32.pack(len(meta)))
        for name,pos,n in sorted(meta):
            index.write(struct.pack('<244sQI',name.encode('ascii'),at,n))
            f.seek(pos); left=n
            while left:
                if at % (1<<30)==0:
                    if chunk:chunk.close()
                    chunk=(target/('data.%03d'%(at>>30))).open('xb')
                b=f.read(min(left,2<<20,(1<<30)-(at&((1<<30)-1))))
                if not b:raise EOFError(name)
                sha.update(b);chunk.write(b);at+=len(b);left-=len(b)
    chunk.close()
    os.replace(target/'data.tmp',target/'data.idx')
    print('packed bytes',at,'sha256',sha.hexdigest(),flush=True)

