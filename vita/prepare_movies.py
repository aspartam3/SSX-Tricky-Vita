#!/usr/bin/env python3
"""Optional native-video sidecars, derived entirely from the owner's packed disc.
No upload, disclosure, or changes to the existing four playable data files.
"""
import argparse
import os
import shutil
import struct
import subprocess
import tempfile
from pathlib import Path

INTROS=('eabig','ssxintro')
RIDERS=tuple('rr_'+n for n in ('brod','eddi','elis','jp','kaor','luth','mac','mari','moby','psym','seei','zoe'))
# DVD Content menu; optional, the game skips the ones that are not there
DVD=('evolve','tricks','tracks','charactr','audio','music','sled2pr','nbapromo')+tuple('cv_'+n for n in ('brod','eddi','elis','luth','mac','mari','moby','psym','seei','zoe'))
PACK_CHUNK=1<<30
ROW=struct.Struct('<244sQI')
HEADER=struct.Struct('<4sI')
AUDIO_TAGS={b'SCHl',b'SCCl',b'SCDl',b'SCEl'}

def index(root):
    data=(root/'data.idx').read_bytes()
    if len(data)<8: raise ValueError('Truncated data.idx')
    magic,n=HEADER.unpack_from(data)
    if magic!=b'OTI1' or len(data)!=8+n*ROW.size: raise ValueError('Invalid data.idx')
    files={}
    for name,start,size in ROW.iter_unpack(data[8:]):
        name=name.split(b'\0')[0].decode('ascii')
        if name in files: raise ValueError('Duplicate pack entry')
        files[name]=start,size
    return files

def read_asset(root,start,length):
    if not 0<length<=256*1024**2: raise ValueError('Unexpected movie size')
    out=bytearray()
    while length:
        off=start%PACK_CHUNK
        size=min(length,PACK_CHUNK-off)
        with (root/('data.%03d'%(start//PACK_CHUNK))).open('rb') as src:
            src.seek(off)
            b=src.read(size)
        if len(b)!=size: raise ValueError('Unexpected end of pack')
        out+=b;length-=size;start+=size
    return out

def valid_chunks(src):
    p=0
    while p<len(src):
        name,n=HEADER.unpack_from(src,p)
        if n<8 or p+n>len(src): raise ValueError('Invalid EA media chunk')
        yield name,src[p+8:p+n]
        p+=n

def audio_chunk(dst,kind,buf):
    dst.write(HEADER.pack(kind,8+len(buf)))
    dst.write(buf)

def split(src,dst):
    video=dst/'video.m2v'
    expected=0
    mono=[]
    try:
        with video.open('xb') as v:
            for kind,buf in valid_chunks(src):
                if kind==b'MPCh':v.write(buf);continue
                if kind not in AUDIO_TAGS: raise ValueError('Unexpected audio marker')
                if kind==b'SCHl':
                    c=buf.index(b'\x82\x01')+2
                    if mono or buf[c] not in (2,6): raise ValueError('Unexpected audio track count')
                    expected=buf[c]
                    for i in range(expected):
                        f=(dst/('ch%d.ea'%i)).open('xb')
                        mono.append(f)
                        audio_chunk(f,kind,buf[:c]+b'\1'+buf[c+1:])
                elif not mono:
                    raise ValueError('Missing audio header')
                elif kind==b'SCDl':
                    sets=struct.unpack_from('<%dI'%(expected+1),buf)
                    samples=sets[0]
                    if samples<28:continue  # "audio" ends with a block of one sample, which FFmpeg refuses
                    data=buf[4+4*expected:]
                    offsets=sets[1:]+(len(data),)
                    if offsets[0] or not all(b>a for a,b in zip(offsets,offsets[1:])):
                        raise ValueError('Invalid audio payload offset')
                    for f,a,b in zip(mono,offsets,offsets[1:]):
                        audio_chunk(f,kind,struct.pack('<II',samples,0)+data[a:b])
                else:
                    for f in mono:audio_chunk(f,kind,buf)
    finally:
        for f in mono:f.close()
    if not mono or not video.stat().st_size: raise ValueError('No media streams')
    return video,[Path(f.name) for f in mono]

def encode(ffmpeg,video,tracks,out):
    use_wsl=os.name!='nt' and ffmpeg.lower().endswith('.exe') and shutil.which('wslpath')
    def native(p):
        if use_wsl:
            return subprocess.check_output(['wslpath','-wa',str(p.absolute())],text=True).strip()
        return str(p)
    layout='stereo' if len(tracks)==2 else '5.1'
    channels=('FL','FR') if len(tracks)==2 else ('FL','FR','FC','LFE','BL','BR')
    link=''.join('[%d:a:0]'%(i+1) for i in range(len(tracks)))
    mapping='|'.join('%d.0-%s'%(i,ch) for i,ch in enumerate(channels))
    audio='%sjoin=inputs=%d:channel_layout=%s:map=%s'%(link,len(tracks),layout,mapping)
    if len(tracks)==6:
        audio+=',pan=stereo|FL<FL+0.70710678*FC+0.70710678*BL|FR<FR+0.70710678*FC+0.70710678*BR'
    cmd=[ffmpeg,'-nostdin','-v','error','-xerror','-f','mpegvideo','-i',native(video)]
    for track in tracks:cmd+=['-f','ea','-i',native(track)]
    cmd+=['-filter_complex',audio+'[s];[0:v:0]scale=576:432:flags=bicubic,setsar=1[v]',
          '-map','[v]','-map','[s]','-c:v','libx264','-profile:v','baseline','-level:v','3.1',
          '-pix_fmt','yuv420p','-bf','0','-refs','2','-preset','fast','-crf','18',
          '-maxrate','5M','-bufsize','5M','-g','60','-c:a','aac','-b:a','192k','-ar','48000',
          '-movflags','+faststart','-f','mp4',native(out)]
    subprocess.run(cmd,check=True)
    subprocess.run([ffmpeg,'-nostdin','-v','error','-xerror','-i',native(out),'-f','null','-'],check=True)

def main():
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument('pack',type=Path,help='Folder with prepared data.idx and data.000/data.001/data.002')
    p.add_argument('output',type=Path,help='New local folder for the private MP4 sidecars')
    p.add_argument('--ffmpeg',default='ffmpeg',help='Path to FFmpeg with EA/MPEG2 decode and x264/AAC encode')
    p.add_argument('--set',choices=('intros','riders','dvd','all','everything'),default='all',help='Start-up videos, the 12 rider clips, the 18 bonus videos of the DVD Content menu; all = intros and riders, everything = all three')
    args=p.parse_args()
    files=index(args.pack)
    args.output.mkdir(parents=True,exist_ok=False)
    with tempfile.TemporaryDirectory(dir=args.output) as work:
        for name in {'intros':INTROS,'riders':RIDERS,'dvd':DVD,'all':INTROS+RIDERS,'everything':INTROS+RIDERS+DVD}[args.set]:
            stage=Path(work)/name
            stage.mkdir()
            source=read_asset(args.pack,*files['data/video/'+name+'.mpc'])
            video,tracks=split(source,stage)
            encoded=stage/(name+'-vita.mp4')
            encode(args.ffmpeg,video,tracks,encoded)
            target=args.output/encoded.name
            shutil.move(encoded,target)
            print(target.name,target.stat().st_size,'bytes',flush=True)

if __name__=='__main__':main()
