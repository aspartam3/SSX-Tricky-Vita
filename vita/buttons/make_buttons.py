"""make_buttons.py DATA OUT : the PS Vita's buttons in place of the Xbox pad's, as an overlay on the game's files (buttons.bin, read by buttons.inc).
Needs the prepared game data (data.idx), Pillow and numpy. The overlay holds our own drawings, some numbers of the layout tables and reworded button names, no picture data of the game;
where the Xbox pad stood on the start screen it holds a smooth colour fill.
buttons.bin: 'OTB1', files, spans | per file: name[48], size, first span, spans | per span: offset, length, where in the data | data"""
import struct,sys
from pathlib import Path
import numpy as np
from PIL import Image,ImageDraw,ImageFont,ImageFilter
HERE=Path(__file__).resolve().parent; ROOT=HERE.parents[1]; PACK,OUT=Path(sys.argv[1]),Path(sys.argv[2]); ART=ROOT/'port/assets/btnicons'
FONT=str(HERE/'RussoOne.ttf')
# ---------- the game's files
def index():
    b=(PACK/'data.idx').read_bytes();o={}
    for i in range(struct.unpack_from('<I',b,4)[0]):
        n,at,sz=struct.unpack_from('<244sQI',b,8+256*i);o[n.rstrip(b'\0').decode()]=(at,sz)
    return o
IDX=index()
def rd(name):
    at,n=IDX[name];o=b''
    while n:
        p=at&((1<<30)-1);k=min(n,(1<<30)-p)
        with open(PACK/('data.%03d'%(at>>30)),'rb') as f:f.seek(p);o+=f.read(k)
        at+=k;n-=k
    return o
ORIG={};NEW={}
def F(name):
    if name not in NEW:ORIG[name]=rd(name);NEW[name]=bytearray(ORIG[name])
    return NEW[name]
def picture(name,tag):
    b=F(name)
    for e in range(struct.unpack_from('<I',b,8)[0]):
        if bytes(b[16+8*e:20+8*e])==tag:
            off=struct.unpack_from('<I',b,20+8*e)[0];h,wh=struct.unpack_from('<II',b,off);return off+16,h&255,wh&0xffff,wh>>16
    raise KeyError((name,tag))
def dxt3(raw,w,h):
    out=np.zeros((h,w,4),np.uint8)
    for i in range(w*h//16):
        a,c0,c1,bits=struct.unpack_from('<QHHI',raw,16*i);x,y=i%(w//4)*4,i//(w//4)*4
        e=lambda c:np.array([(c>>11)*255//31,((c>>5)&63)*255//63,(c&31)*255//31],int);p=[e(c0),e(c1)];p+=[(2*p[0]+p[1])//3,(p[0]+2*p[1])//3]
        for k in range(16):out[y+k//4,x+k%4]=[*p[(bits>>2*k)&3],((a>>4*k)&15)*17]
    return out
def dxt3_block(px):
    """16 RGBA texels -> 16 bytes; end colours from the main axis of the visible texels, refined once"""
    a=np.clip((px[:,3].astype(int)*15+127)//255,0,15);c=px[:,:3].astype(float);w=px[:,3].astype(float)+1e-3
    alpha=sum(int(v)<<4*k for k,v in enumerate(a)); m=(c*w[:,None]).sum(0)/w.sum(); d=(c-m)*w[:,None]**.5
    ax=np.linalg.svd(d,full_matrices=False)[2][0]; t=(c-m)@ax; v=t[w>8] if (w>8).any() else t; e=[m+ax*v.max(),m+ax*v.min()]
    q=lambda x:(lambda r:(int(r[0])<<11)|(int(r[1])<<5)|int(r[2]))(np.clip(np.round(np.array(x)*[31/255,63/255,31/255]),0,[31,63,31]))
    best=None
    for _ in range(3):
        c0,c1=q(e[0]),q(e[1])
        x=lambda c:np.array([(c>>11)*255/31,((c>>5)&63)*255/63,(c&31)*255/31]);p=np.array([x(c0),x(c1),(2*x(c0)+x(c1))/3,(x(c0)+2*x(c1))/3])
        dist=((c[:,None]-p[None])**2).sum(2);s=dist.argmin(1);err=(dist.min(1)*w).sum()
        if best is None or err<best[0]:best=(err,c0,c1,s)
        f=np.array([1,0,2/3,1/3])[s];A=np.stack([f,1-f],1)*w[:,None]**.5
        try:e=list(np.linalg.lstsq(A,c*w[:,None]**.5,rcond=None)[0])
        except np.linalg.LinAlgError:break
    _,c0,c1,s=best
    return struct.pack('<QHHI',alpha,c0,c1,sum(int(v)<<2*k for k,v in enumerate(s)))
class Atlas:
    def __init__(s,name,tag):
        s.name,s.tag=name,tag;s.off,s.fmt,s.w,s.h=picture(name,tag);raw=bytes(F(name)[s.off:]);
        s.a=(np.frombuffer(raw[:s.w*s.h*4],np.uint8).reshape(s.h,s.w,4)[:,:,[2,1,0,3]].copy() if s.fmt==0x7d else dxt3(raw,s.w,s.h));s.o=s.a.copy()
    def clear(s,x,y,w,h):s.a[max(y,0):y+h,max(x,0):x+w]=0
    def put(s,im,x,y):                              # laid over what is there
        t=Image.fromarray(s.a,'RGBA');t.alpha_composite(im,(max(x,0),max(y,0)),(max(-x,0),max(-y,0)));s.a=np.array(t)
    def done(s):
        b=NEW[s.name]
        if s.fmt==0x7d:
            ch=(s.a!=s.o).any(2);raw=np.frombuffer(bytes(b[s.off:s.off+s.w*s.h*4]),np.uint8).reshape(s.h,s.w,4).copy();raw[ch]=s.a[ch][:,[2,1,0,3]];b[s.off:s.off+s.w*s.h*4]=raw.tobytes()
        else:
            for y in range(0,s.h,4):
                for x in range(0,s.w,4):
                    if (s.a[y:y+4,x:x+4]!=s.o[y:y+4,x:x+4]).any():k=s.off+16*(y//4*(s.w//4)+x//4);b[k:k+16]=dxt3_block(s.a[y:y+4,x:x+4].reshape(16,4))
# ---------- drawing: everything is drawn SS times larger, then reduced with the colours weighted by their cover
SS=8
def small(im,w,h):
    a=np.asarray(im).astype(np.float32);a[:,:,:3]*=a[:,:,3:]/255
    ch=[np.asarray(Image.fromarray(a[:,:,k]).resize((w,h),Image.BOX if im.width%w==0 and im.height%h==0 else Image.LANCZOS)) for k in range(4)];o=np.stack(ch,2);al=np.clip(o[:,:,3:],0,255);o[:,:,:3]=np.where(al>0.4,o[:,:,:3]*255/np.maximum(al,.4),0)
    o[:,:,3:]=al;return Image.fromarray(np.clip(o+.5,0,255).astype(np.uint8),'RGBA')
def art(p):return Image.open(ART/p).convert('RGBA')
def crop(im):return im.crop(im.getbbox())
def text(d,xy,s,size,fill,anchor='mm'):d.text(xy,s,font=ImageFont.truetype(FONT,round(size)),fill=fill,anchor=anchor)
DARK=(30,31,36,255);RIM=(150,154,164,255);WHITE=(240,240,244,255)
FACE=dict(A=((112,160,255),'x'),B=((255,92,92),'o'),X=((255,130,235),'s'),Y=((60,226,180),'t'))
def face(n,k):
    """button n, k pixels across"""
    im=Image.new('RGBA',(k,k));d=ImageDraw.Draw(im);d.ellipse((0,0,k-1,k-1),fill=RIM);r=k*.055;d.ellipse((r,r,k-1-r,k-1-r),fill=DARK);c,s=FACE[n];c=(*c,255);m=k/2;w=round(k*.105)
    if s=='x':
        q=k*.2
        for a in (1,-1):d.line((m-q,m-q*a,m+q,m+q*a),fill=c,width=w)
    elif s=='o':q=k*.27;d.ellipse((m-q,m-q,m+q,m+q),outline=c,width=w)
    elif s=='s':q=k*.225;d.rectangle((m-q,m-q,m+q,m+q),outline=c,width=w)
    else:
        P=[(m,m-k*.29),(m+k*.27,m+k*.18),(m-k*.27,m+k*.18)];d.line([*P,P[0],P[1]],fill=c,width=w,joint='curve')
    return im
def shoulder(l,w,h):
    im=Image.new('RGBA',(w,h));d=ImageDraw.Draw(im);r=w*.42;e=h*.045
    for f,o in ((RIM,0),(DARK,e)):
        d.rounded_rectangle((o,o,w-1-o,h-1-o),radius=h*.16,fill=f)
        d.rectangle((o,o,r,r),fill=(0,0,0,0));d.pieslice((o,o,o+2*r,o+2*r),180,270,fill=f)
    if l=='R':im=im.transpose(Image.FLIP_LEFT_RIGHT);d=ImageDraw.Draw(im)
    text(d,(w*(.54 if l=='L' else .47),h*.56),l,h*.72,WHITE);return im
def rear(side,w,h):
    """the rear touch pad, its left or right half lit"""
    im=Image.new('RGBA',(w,h));d=ImageDraw.Draw(im);e=h*.075;d.rounded_rectangle((0,0,w-1,h-1),radius=h*.28,fill=RIM);d.rounded_rectangle((e,e,w-1-e,h-1-e),radius=h*.22,fill=DARK)
    hi=Image.new('RGBA',(w,h));ImageDraw.Draw(hi).rounded_rectangle((e*2,e*2,w-1-e*2,h-1-e*2),radius=h*.16,fill=(255,196,40,255));x=w//2
    hi.paste((0,0,0,0),(x,0,w,h) if side=='L' else (0,0,x,h));im.alpha_composite(hi);d=ImageDraw.Draw(im)
    text(d,(w*(.28 if side=='L' else .72),h*.52),side,h*.62,(30,31,36,255));return im
def pill(kind,w,h):
    im=Image.new('RGBA',(w,h));d=ImageDraw.Draw(im);e=h*.07;d.rounded_rectangle((0,0,w-1,h-1),radius=h*.46,fill=RIM);d.rounded_rectangle((e,e,w-1-e,h-1-e),radius=h*.42,fill=DARK)
    if kind=='START':d.polygon([(w*.36,h*.22),(w*.70,h*.5),(w*.36,h*.78)],fill=WHITE)
    else:d.rectangle((w*.26,h*.32,w*.74,h*.68),fill=WHITE)
    return im
def dpad(k,lit=()):
    im=Image.new('RGBA',(k,k));d=ImageDraw.Draw(im);a=k*.33;b=k-a;r=k*.07
    for f,o in ((RIM,0),(DARK,k*.045)):
        d.rounded_rectangle((a+o,o,b-o,k-1-o),radius=r,fill=f);d.rounded_rectangle((o,a+o,k-1-o,b-o),radius=r,fill=f)
    m=k/2
    for n,(x,y) in dict(U=(0,-1),D=(0,1),L=(-1,0),R=(1,0)).items():
        c=(255,196,40,255) if n in lit else (0,0,0,0) if lit else WHITE;q=lambda s,t:(m+k*(x*s-y*t),m+k*(y*s+x*t))
        if n in lit:d.polygon([q(.45,.12),q(.45,-.12),q(.20,-.12),q(.08,0),q(.20,.12)],fill=c);d.polygon([q(.40,0),q(.27,.085),q(.27,-.085)],fill=DARK)
        else:d.polygon([q(.40,0),q(.29,.075),q(.29,-.075)],fill=c)
    return im
def stick(k,l=''):
    im=Image.new('RGBA',(k,k));d=ImageDraw.Draw(im)
    for r,f in ((1,(20,21,25,255)),(.93,RIM),(.86,(52,54,61,255)),(.62,(24,25,29,255)),(.55,(66,69,78,255))):q=k*r/2;d.ellipse((k/2-q,k/2-q,k/2+q-1,k/2+q-1),fill=f)
    if l:text(d,(k/2,k*.52),l,k*.42,WHITE)
    return im
# the console, in millimetres (182 x 83.5), controls a little larger than life so that they read at this size
W,H=182,84;TOP=3.5
SPOT=dict(dpad=(21,29),lstick=(24,54),rstick=(158,54),Y=(161,19.5),X=(151,29),B=(171,29),A=(161,38.5),SELECT=(152,71),START=(165,71),L=(24,0),R=(158,0))
def console(w,h,glow=0):
    """w x h texels, drawn over the whole of it; -> picture and mm -> texel"""
    kx,ky=w*SS/W,h*SS/(H+TOP);k=12;im=Image.new('RGBA',(W*k,round((H+TOP)*k)));d=ImageDraw.Draw(im);T=TOP*k;R=36*k
    for x0,x1 in ((5,52),(130,177)):d.rounded_rectangle((x0*k,0,x1*k,40*k),radius=30*k,fill=(170,174,184,255));d.rounded_rectangle((x0*k+9,9,x1*k-9,40*k),radius=29*k,fill=(58,60,68,255))
    d.rounded_rectangle((0,T,W*k-1,T+H*k-1),radius=R,fill=(168,172,182,255))
    body=Image.new('RGBA',im.size);g=np.zeros((im.height,im.width,4),np.uint8);y=np.linspace(0,1,im.height)[:,None];g[:,:,0]=52-34*y;g[:,:,1]=54-35*y;g[:,:,2]=61-38*y;g[:,:,3]=255
    m=Image.new('L',im.size);ImageDraw.Draw(m).rounded_rectangle((15,T+15,W*k-16,T+H*k-16),radius=R-15,fill=255);im.paste(Image.fromarray(g,'RGBA'),(0,0),m);d=ImageDraw.Draw(im)
    sx,sy=36*k,T+10*k;d.rounded_rectangle((sx-6,sy-6,W*k-sx+6,sy+62*k+6),radius=14,fill=(84,87,96,255));g=np.zeros((62*k,110*k,4),np.uint8);yy,xx=np.mgrid[0:62*k,0:110*k];t=(xx/(110*k)+yy/(62*k))/2
    g[:,:,0]=14+10*t;g[:,:,1]=44+48*(1-t);g[:,:,2]=84+92*(1-t);g[:,:,3]=255;q=(xx+yy*.9)<62*k;g[q,:3]=np.minimum(g[q,:3].astype(int)+26,255);im.paste(Image.fromarray(g,'RGBA'),(round(sx),round(sy)))
    text(d,(W*k/2,T+41*k),'PS VITA',15*k,(236,240,246,255))
    def at(p,x,y):im.alpha_composite(p,(round(x*k-p.width/2),round(T+y*k-p.height/2)))
    at(dpad(24*k),*SPOT['dpad']);at(stick(17*k),*SPOT['lstick']);at(stick(17*k),*SPOT['rstick'])
    for n in 'ABXY':at(face(n,11*k),*SPOT[n])
    for n in ('SELECT','START'):at(pill(n,9*k,6*k),*SPOT[n])
    at(pill('SELECT',5*k,5*k).resize((5*k,5*k)),17,71)
    return small(im,w,h),lambda n:(lambda p:(p[0]*w/W,(p[1]+TOP)*h/(H+TOP)))(SPOT[n] if isinstance(n,str) else n)
def halo(im,r,c,grow=1.0):
    a=im.getchannel('A').filter(ImageFilter.GaussianBlur(r)).point(lambda v:min(255,int(v*grow)));o=Image.new('RGBA',im.size,(*c,0));o.putalpha(a);o.alpha_composite(im);return o
def lines(w,h,L,sx=1.0,width=1.9,col=(236,236,240,255),dot=True):
    """legend lines, points in texels; sx: how much a texel is narrowed on the screen"""
    im=Image.new('RGBA',(w*SS,h*SS));d=ImageDraw.Draw(im)
    for c,g in (((20,20,24,150),1.6),(col,0)):
        for P in L:
            Q=[(x*SS,y*SS) for x,y in P];d.line(Q,fill=c,width=round((width+g)*SS),joint='curve')
            if dot:x,y=Q[-1];r=(1.7+g/2)*SS;d.ellipse((x-r/sx,y-r,x+r/sx,y+r),fill=c)
    return small(im,w,h)
# ---------- 1. the glyphs of the button prompts
I=lambda f,*a:f(*a)
def fit(im,w,h):return small(im,w,h)
GL={}
def glyph(n,w,h,race=False):
    """button n for a rectangle of w x h texels: (picture, dx, dy), centred"""
    if race and n in('A','B','X','Y'):                                    # in the race everything is 1.32 times wider than high (16:9), and the texts leave the room of the game's own button: 16 wide, 20 high, from the left edge
        return small(face(n,20*SS),16,20),(1 if n=='A' else 0),1
    if race and n in('LT','RT'):return small(shoulder(n[0],w*SS,round(w*SS)),w,23),0,2
    if n in 'ABXY' and len(n)==1:k=min(w,h);im,s=face(n,k*SS),(k,k)
    elif n in('LT','RT'):s=(w,min(h,round(w*1.02)));im=shoulder(n[0],s[0]*SS,s[1]*SS)
    elif n in('WHITE','BLACK'):s=(w,min(h,round(w*.8)));im=rear('L' if n=='WHITE' else 'R',s[0]*SS,s[1]*SS)
    elif n in('BACK','START'):s=(w,min(h,round(w*.68)));im=pill('START' if n=='START' else 'SELECT',s[0]*SS,s[1]*SS)
    elif n in('LS','RS'):k=min(w,h);im,s=stick(k*SS,n[0]),(k,k)
    else:k=min(w,h);im,s=dpad(k*SS,() if n=='PAD' else n[1:]),(k,k)
    return small(im,*s),(w-s[0])//2,(h-s[1])//2
HUD1=[(5,230,20,23,'Y'),(31,230,20,23,'X'),(56,230,19,23,'A'),(80,230,20,23,'B'),(137,185,18,28,'LT'),(159,185,18,28,'RT'),(196,236,14,18,'WHITE'),(220,189,14,18,'BLACK'),(236,187,18,14,'START'),(194,220,18,14,'BACK'),
 (141,225,24,30,'dR'),(168,225,23,29,'dL'),(181,186,32,23,'dU'),(107,230,32,23,'dD'),(7,180,43,43,'PAD'),(56,181,34,35,'RS'),(97,180,34,35,'LS')]
FE1=[(5,230,20,23,'Y'),(31,230,20,23,'X'),(56,230,19,23,'A'),(80,230,20,23,'B'),(220,33,14,18,'WHITE'),(221,52,14,18,'BLACK'),(236,32,18,14,'BACK'),(237,51,18,14,'START'),
 (6,174,43,42,'PAD'),(55,177,34,34,'RS'),(96,176,34,34,'LS'),(228,2,21,27,'dL'),(232,72,20,27,'dR'),(223,103,30,21,'dD'),(183,189,31,22,'dU')]
def glyphs(a,S):
    for x,y,w,h,n in S:a.clear(x-1,y-1,w+2+(2 if n in('LT','RT') else 0),h+2)        # the game's quads for L and R reach into each other's column
    for x,y,w,h,n in S:
        g,dx,dy=glyph(n,w,h,a.name.endswith(('hudgame.xsh','hudtrick.xsh')));
        if n in('A','B','X','Y') and a.name.endswith('fe_1.xsh'):dy+=1                # on the line of the words beside them
        a.put(g,x+dx,y+dy)
# ---------- 2. the pads with their lines
def pad_menu(a):
    """Configure Controller: shape 61, texels 0-218 x 0-171, shown 0.9 wide; places below are the screen's, from the picture's corner. The labels come from three tables of the program (tables())."""
    q=.9;w,x0,y0=164,16,43;h=round(w*(H+TOP)/W);im,at=console(round(w/q),h);P=lambda n:(lambda p:(x0/q+p[0],y0+p[1]))(at(n));u=lambda *p:[(x/q,y) for x,y in p]
    a.clear(0,0,219,172);c=Image.new('RGBA',(218,171));c.alpha_composite(im,(round(x0/q),y0));c=halo(c,3.2,(255,255,255),.9)
    L=[u((-1,8),(17,8))+[P((22,-1))],u((197,8),(179,8))+[P((160,-1))],
       u((-1,37),(12,37))+[P((14,22))],u((-1,80),(10,80))+[P((12,33))],u((-1,118),(18,118))+[P((19,60))],u((-1,154),(39,154))+[P((25,62))],
       u((197,29),(150,29))+[P((150,23))],u((197,49),(172,49))+[P((165,15))],u((197,67))+[P((177,28))],u((197,86),(182,86))+[P((166,41))],u((197,107),(176,107))+[P((164,58))],
       u((140,163),(140,146))+[P((151,75))],u((172,163),(172,146))+[P((166,75))]]
    c.alpha_composite(lines(218,171,L,q));r=small(rear('R',26*SS,17*SS),26,17);c.alpha_composite(r,(218-26,128));a.put(c,0,0)
def tables():
    """where the labels of that screen stand: common 15 rows, Default 3, Pro 3 of {x, y, flags, text}, then the pad and the two stick circles"""
    b=F('default.xbe');base=struct.unpack_from('<I',b,0x104)[0];n,s=struct.unpack_from('<I',b,0x11c)[0],struct.unpack_from('<I',b,0x120)[0]-base
    def at(va):
        for i in range(n):
            f,v,vs,r,rs=struct.unpack_from('<5I',b,s+56*i)
            if v<=va<v+rs:return r+va-v
    def move(va,old,new):
        o=at(va);assert struct.unpack_from('<%df'%len(old),b,o)==tuple(map(float,old)),(hex(va),struct.unpack_from('<2f',b,o));struct.pack_into('<%df'%len(new),b,o,*new)
    C,D,P,K=0x1BA0C8,0x1BA1B8,0x1BA1E8,0x1BA218
    for t,r,old,new in ((C,0,(105,165),(168,165)),(C,1,(95,165),(149,165)),(C,2,(-8,-4),(-5,0)),(C,3,(200,-4),(200,0)),(C,4,(200,21),(200,41)),(C,6,(200,99),(200,21)),(C,8,(200,129),(200,99)),
      (C,9,(-5,138),(-5,21)),(C,10,(-5,155),(-5,37)),(C,11,(-5,102),(-5,64)),(C,12,(-5,118),(-5,80)),(C,13,(-40,21),(-40,102)),(C,14,(-40,64),(-40,138)),
      (D,0,(200,41),(200,129)),(D,1,(-40,37),(-40,118)),(D,2,(-40,80),(-40,154)),(P,0,(200,41),(200,129)),(P,1,(-40,37),(-40,118)),(P,2,(-40,80),(-40,154)),
      (K,1,(-40,68),(-40,142)),(K,2,(-38,20),(-38,101))):move(t+16*r,old,new)
    # the tutorial's gold marks: LT RT A B X Y white black left right down up, from the pad's corner
    for r,(old,new) in enumerate(zip(((9,0),(189,0),(172,72),(175,53),(154,64),(156,44),(166,27),(186,34),(38,96),(59,96),(44,111),(44,90)),MARKS)):move(0x1AA6C8+16*r,old,new)
MARKS=[]
def pad_lesson(a):
    """the tutorial's pad (shape 96, texels 0-219 x 2-171), the rear touch pad under it, and the gold marks"""
    y0=11;w=216;h=round(w*(H+TOP)/W);im,at=console(w,h);c=Image.new('RGBA',(219,170));c.alpha_composite(im,(1,y0));d=Image.new('RGBA',(219*SS,170*SS));D=ImageDraw.Draw(d);X,Y,RW,RH=65,130,89,33
    D.rounded_rectangle((X*SS,Y*SS,(X+RW)*SS,(Y+RH)*SS),radius=9*SS,fill=(168,172,182,255));D.rounded_rectangle(((X+1.5)*SS,(Y+1.5)*SS,(X+RW-1.5)*SS,(Y+RH-1.5)*SS),radius=8*SS,fill=(30,31,36,255))
    D.line(((X+RW/2)*SS,(Y+4)*SS,(X+RW/2)*SS,(Y+RH-4)*SS),fill=(110,114,124,255),width=SS)
    text(D,((X+RW/2)*SS,(Y-6)*SS),'REAR TOUCH',9*SS,WHITE)
    for s,x in(('L',X+RW*.25),('R',X+RW*.75)):text(D,(x*SS,(Y+RH/2)*SS),s,15*SS,(150,154,164,255))
    c.alpha_composite(small(d,219,170));c=halo(c,2.2,(10,10,14),1.1);a.clear(0,0,220,173);a.put(c,0,2)
    G=(255,190,30,255);P=lambda n:(lambda p:(p[0]+1,p[1]+y0))(at(n))
    def mark(x,y,w,h,f):a.clear(x,y,w,h);i=Image.new('RGBA',(w*SS,h*SS));f(ImageDraw.Draw(i),w*SS,h*SS);a.put(small(i,w,h),x,y)
    def ring(d,w,h):r=w*.49;d.ellipse((w/2-r,h/2-r,w/2+r,h/2+r),fill=(255,190,30,110),outline=G,width=round(SS*2))
    def half(d,w,h):r=w*.46;d.ellipse((w/2-r,h/2-r,w/2+r,h/2+r),fill=(255,190,30,150),outline=G,width=round(SS*1.6))
    def arm(v):
        def f(d,w,h):
            m,n=w/2,h/2;l,t=10.5*SS/2,9.5*SS/2;d.rounded_rectangle((m-(t if v else l),n-(l if v else t),m+(t if v else l),n+(l if v else t)),radius=2*SS,fill=(255,190,30,210),outline=G,width=SS);u=2.8*SS
            d.polygon([(m,n-u),(m+u,n+u*.7),(m-u,n+u*.7)] if v else [(m+u,n),(m-u*.7,n+u),(m-u*.7,n-u)],fill=(40,30,0,255))
        return f
    mark(239,160,17,21,ring);mark(221,130,12,17,half);mark(224,101,32,22,arm(True));mark(234,124,22,32,arm(False))
    m=lambda n,w,h,dx=0,dy=0:(lambda p:(round(p[0]-w/2+dx),round(p[1]-h/2+dy)))(P(n))
    A=8.4*w/W                                        # from the middle of the cross to the middle of an arm
    MARKS[:]=[(round(P('L')[0])-18,round(P('L')[1])-20),(round(P('R')[0]),round(P('R')[1])-20),*(m(n,17,21) for n in 'ABXY'),(round(X+RW*.25-6),round(Y+RH/2-8)),(round(X+RW*.75-6),round(Y+RH/2-8)),
      m('dpad',22,32,-A),m('dpad',22,32,A),m('dpad',32,22,0,A),m('dpad',32,22,0,-A)]
def pad_loading(a):
    """the tutorial's loading screen: its words stand where the program puts them, so the D-pad's lines go round the left stick"""
    a.clear(0,0,256,200);x0,y0,w=34,42,188;h=round(w*(H+TOP)/W);im,at=console(w,h);c=Image.new('RGBA',(256,184));c.alpha_composite(im,(x0,y0));P=lambda n:(lambda p:(p[0]+x0,p[1]+y0))(at(n));c=halo(c,2.5,(20,14,0),.9);g=P((35.0,0))[0]
    L=[[(43,0),(43,4),P((33,-1))],[(211,0),(211,4),P((147,-1))],[(0,34),(24,34),(24,92),P((17,54))],[(0,87),(24,87)],[(0,127),(g,127),(g,P((0,29))[1]),P((31,29))],[(0,164),(g,164),(g,127)],
       [(256,27),(P((161,0))[0],27),P((161,15))],[(256,70),P((176,29))],[(256,91),(240,91),P((167,39))],[(256,117),(234,117),(214,P((0,46.4))[1]),(P((151,0))[0],P((0,46.4))[1]),P((151,34))],[(256,151),(230,151),P((177,64)),P((164,56))],
       [(111,183),(111,150),(P((152,0))[0]-14,138),P((152,75))],[(143,183),(143,157),(P((165,0))[0]-10,140),P((165,75))]]
    c.alpha_composite(lines(256,184,[L[0],L[1],L[2],L[4],*L[6:]]));c.alpha_composite(lines(256,184,[L[3],L[5]],dot=False));c.alpha_composite(small(rear('R',24*SS,16*SS),24,16),(232,41));a.put(c,0,0)
# ---------- 3. the start screen "BASIC CONTROLS"
def smooth_fill(a,m):
    """texels under m from the colours around them (each the mean of its neighbours)"""
    f=a[:,:,:3].astype(np.float64);ys,xs=np.nonzero(m);f[m]=f[~m].mean(0)
    from itertools import repeat
    for s in (32,16,8,4,2,1):                        # coarse to fine
        for _ in repeat(None,260):
            g=(np.roll(f,s,0)+np.roll(f,-s,0)+np.roll(f,s,1)+np.roll(f,-s,1))/4;f[m]=g[m]
    return f
def start_screen():
    a=Atlas('data/textures/splash.xsh',b'cont');m=np.zeros((512,512),bool)
    for x0,y0,x1,y1 in ((94,134,284,376),(18,248,124,284),(44,302,126,334),(110,366,284,400),(276,248,354,304)):m[y0:y1,x0:x1]=1
    noise=np.random.default_rng(1).normal(0,1.2,(512,512,1));f=smooth_fill(a.a,m);a.a[m,:3]=np.clip(f+noise,0,255)[m];a.a[m,3]=255
    K=3;UW,UH=640,480;im=Image.new('RGBA',(UW*K,UH*K));cw=214;ch=round(cw*(H+TOP)/W);cx,cy=127,207          # units of the 640 x 480 screen
    con,at=console(cw*K,ch*K) if False else console_big(cw,ch,K);im.alpha_composite(con,(cx*K,cy*K));P=lambda n:(lambda p:(cx+p[0],cy+p[1]))(at(n))
    sh=Image.new('RGBA',im.size,(40,18,0,0));sh.putalpha(im.getchannel('A').filter(ImageFilter.GaussianBlur(5*K)).point(lambda v:int(v*.75)));bg=Image.new('RGBA',im.size);bg.alpha_composite(sh,(3*K,5*K));bg.alpha_composite(im);im=bg
    L=[[(207,174),(176,174),P((24,-1))],[(263,174),(292,174),P((156,-1))],[(272,174),P((159,14))],[(118,228),P((14,24))],[(118,250),P((14,33))],[(118,276),P((18,56))],[(352,238),P((176,29))],[(352,262),(340,262),P((166,41))],[(352,287),(336,287),P((165,58))]]
    d=ImageDraw.Draw(im)
    for c,o,g in (((60,28,0,255),1.3,0),((255,255,255,255),0,0)):
        for Q in L:d.line([((x+o)*K,(y+o)*K) for x,y in Q],fill=c,width=round(2.6*K),joint='curve')
    def word(s,x,y,an,size=19):
        t=Image.new('RGBA',im.size);e=ImageDraw.Draw(t);ft=ImageFont.truetype(FONT,size*K)
        e.text(((x+1.6)*K,(y+1.9)*K),s,font=ft,fill=(50,22,0,255),anchor=an,stroke_width=K//2,stroke_fill=(50,22,0,255));e.text((x*K,y*K),s,font=ft,fill=(255,255,255,255),anchor=an)
        sl=.14;return t.transform(t.size,Image.AFFINE,(1,sl,-sl*y*K,0,1,0),Image.BICUBIC)
    for s,x,y,an in (('GRABS',235,160,'mm'),('SPINS',113,227,'rm'),('FLIPS',113,251,'rm'),('TURNING',113,277,'rm'),('BOOST',358,238,'lm'),('JUMP',358,262,'lm'),('SHOVING',358,287,'lm')):im.alpha_composite(word(s,x,y,an))
    a.put(small(im,512,512),0,0);a.a[:,:,3]=np.where((a.a!=a.o).any(2),255,a.o[:,:,3]);a.done();return a
def console_big(w,h,K):
    im,at=console(w*K,h*K);return im,lambda n:tuple(v/K for v in at(n))
# ---------- 4. words that name a button (never longer than the game's own)
WORDS={0x151:'Delete failed: %s was removed. Press Cross to continue.',0x16c:'Load failed: %s was removed. Press Cross to continue.',0x1b7:'Save failed: %s was removed. Press Cross to continue.',
 0x174:'Not enough free blocks to save games. Press Cross to continue without saving or Circle to free more blocks.',0x175:'Not enough free blocks to save games. Press Cross to continue without saving or Circle to free more blocks.',
 0x1a8:'SELECT-Camera'}
def words(name='data/lang/american.loc'):
    b=F(name);t=b.find(b'LOCL');n=struct.unpack_from('<I',b,t+8)[0]
    if n<256 or n>9999:n=struct.unpack_from('<I',b,t+12)[0]
    return b,t
def text_edit():
    b,t=words()
    for i,s in WORDS.items():
        a=t+struct.unpack_from('<I',b,t+16+4*i)[0];e=a
        while b[e:e+2]!=b'\0\0':e+=2
        old=bytes(b[a:e]).decode('utf-16le');assert len(s)<=len(old) and old.count('%')==s.count('%'),(hex(i),old,len(old),len(s));b[a:e]=s.encode('utf-16le').ljust(e-a,b'\0');print(hex(i),repr(old),'->',repr(s))
# ---------- all together
def main():
    P=[]
    for f,t,g,pad in (('fe_1','xbox',FE1,pad_menu),('hud','xbox',FE1,None),('hudgame','hud1',HUD1,None),('hudtrick','hud1',HUD1,pad_lesson),('loading','lcon',(),pad_loading)):
        a=Atlas('data/textures/%s.xsh'%f,t.encode())
        if f=='hud':
            a.clear(0,0,218,173);w=206;im,_=console(w,round(w*(H+TOP)/W));c=Image.new('RGBA',(218,164));c.alpha_composite(im,(6,30));a.put(halo(c,2.2,(10,10,14),1.1),0,0)
        if pad:pad(a)
        glyphs(a,g);a.done();P.append(a)
    tables();text_edit();P.append(start_screen())
    data=b'';spans=[];files=[]
    for n in sorted(NEW):
        o,b=np.frombuffer(ORIG[n],np.uint8),np.frombuffer(bytes(NEW[n]),np.uint8);assert len(o)==len(b);d=np.nonzero(o!=b)[0];first=len(spans);cut=np.nonzero(np.diff(d)>12)[0]      # small gaps stay in one span
        for s,e in zip([d[0],*d[cut+1]],[*(d[cut]+1),d[-1]+1]):spans.append((int(s),int(e-s),len(data)));data+=b[s:e].tobytes()
        files.append(struct.pack('<48sIII',n.encode(),len(o),first,len(spans)-first));print(n,'changed',len(d),'bytes in',len(spans)-first,'spans')
    out=b'OTB1'+struct.pack('<II',len(files),len(spans))+b''.join(files)+b''.join(struct.pack('<III',*s) for s in spans)+data;OUT.write_bytes(out);print(OUT.name,len(out))
if __name__=='__main__':main()
