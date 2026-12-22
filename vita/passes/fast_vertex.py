"""Ahead-of-time specialization for recorded NV097 vertex programs.
Local generated files stay under build/. No runtime code execution, shader
compiler dependency or dynamic code generation on Vita. Unknown programs use
the original interpreter. Semantics follow xboxrecomp/src/nv2a/nv2a_vsh_cpu.c.
"""
from pathlib import Path
import re

def compile_one(buf,name):
    if not 0<len(buf)<=136*34 or len(buf)%34:raise ValueError('instruction count')
    lines=[];env={};results=[]
    def op(expr,t='float'):
        key='q%d'%len(lines)
        lines.append((key,t,expr))
        return key
    def out(r):return (1,0) if r==12 else (0,r)
    def read(where,k):return env.get((*where,k),'1.f' if where[0] and k==3 else '0.f')
    def write(where,val,mask):
        for k in range(4):
            if mask&(8>>k):env[(*where,k)]=val[k]
    a0='0'
    for i in range(0,len(buf),34):
        d=buf[i:i+34];mac,ilu,cidx,vidx=d[:4]
        mm,im,reg,om,orb,addr,sel,rel,final=d[25:]
        if (mac>13 or ilu>5 or vidx>15 or reg>15 or (om and not orb)
            or bool(final)!=(i==len(buf)-34)):raise ValueError('fallback')
        def get(s):
            mux,r,neg,*sw=d[4+7*s:11+7*s]
            if mux>3 or r>15 or max(sw)>3:raise ValueError('input')
            v=[]
            for k in sw:
                if mux==1:x=read(out(r),k)
                elif mux==2:x='attr[%d][%d]'%(vidx,k)
                elif mux==3 and rel:x='vs_const(%d,%s,%d)'%(cidx,a0,k)
                elif mux==3 and cidx<192:x='ctable[%d][%d]'%(cidx,k)
                else:x='0.f'
                v.append('(-%s)'%x if neg else x)
            return v
        a,b,c=map(get,range(3))
        m=['0.f']*4;u=['0.f']*4
        if mac==1:m=a
        if mac in (2,3,4,9,10,11,12):
            for j,(x,y,z) in enumerate(zip(a,b,c)):
                mul='vs_mul(%s,%s)'%(x,y)
                fmt={2:mul,3:f'{x}+{z}',4:f'{mul}+{z}',9:f'{x}<{y}?{x}:{y}',
                     10:f'{x}>{y}?{x}:{y}',11:f'{x}<{y}?1.f:0.f',12:f'{x}>={y}?1.f:0.f'}
                m[j]=op(fmt[mac])
        if mac in (5,6,7):
            terms=['%s*%s'%(a[j],b[j]) for j in range(4 if mac==7 else 3)]
            if mac==6:terms.append(b[3])
            m=[op('+'.join(terms))]*4
        if mac==8:m=['1.f',op(a[1]+'*'+b[1]),a[2],b[3]]
        if mac==13:a0=op('vs_addr('+a[0]+')','int')
        if ilu==1:u=c
        if ilu in (2,3,4):
            u=[op(({2:'1.f/(%s)',3:'vs_clamp(1.f/(%s))',4:'vs_invroot(%s)'})[ilu]%c[0])]*4
        if ilu==5:
            fl=op('floorf('+c[0]+')')
            u=[op('exp2f('+fl+')'),op(c[0]+'-'+fl),op('exp2f('+c[0]+')'),'1.f']
        paired=mac and ilu
        if mac not in (0,13) and not (paired and reg==1):write(out(reg),m,mm)
        if ilu:write(out(1 if paired else reg),u,im)
        if om and ((not sel and mac not in (0,13)) or (sel and ilu)):
            # Fog is a scalar. The renderer does not currently consume it.
            val=u if sel else m
            if addr&15==5:write((1,5),[val[next(k for k in range(4) if om&(8>>k))]]*4,8)
            else:write((1,addr&15),val,om)
    for r in (0,3,9,10,11,12):
        for k in range(4 if r<9 else 2):
            results.append('dest[%d][%d]=%s;'%(r,k,read((1,r),k)))
    wanted=set(re.findall(r'\bq\d+\b',' '.join(results)))
    live=[]
    for key,t,expr in reversed(lines):
        if key in wanted:
            wanted.update(re.findall(r'\bq\d+\b',expr))
            live.append('const %s %s=%s;'%(t,key,expr))
    return 'static void '+name+'(float dest[16][4]){\n'+'\n'.join(live[::-1]+results)+'\n}\n'

header=r'''
typedef void (*FastProgram)(float [16][4]);
static FastProgram program;
static inline float vs_mul(float a,float b){return (a==0.f||b==0.f)?0.f:a*b;}
static inline float vs_const(U c,int rel,U col){U index=c+(U)rel;return index<192?ctable[index][col]:0.f;}
static inline int vs_addr(float x){return fabsf(x)<512.f?(int)floorf(x+.001f):512;}
static inline float vs_clamp(float v){
    float a=fabsf(v);
    if(a<5.421011e-20f)return copysignf(5.421011e-20f,v);
    if(a>1.8446744e19f)return copysignf(1.8446744e19f,v);
    return v;
}
static inline float vs_invroot(float x){return x==0.f?INFINITY:isinf(x)?0.f:1.f/sqrtf(fabsf(x));}
'''
def compile_all(path):
    parts=[header]
    match=['static FastProgram identify_program(void){']
    count=0
    for f in sorted(path.glob('*.bin'))[:128]:
        if f.stat().st_size>34*136:continue
        b=f.read_bytes()
        name='run_vs_%03d'%count
        try:code=compile_one(b,name)
        except (ValueError,IndexError,StopIteration):continue
        parts.append('static const B bytes_%d[]={%s};'%(count,','.join(str(k) for k in b)))
        parts.append(code)
        match.append('    if(insn==%d && !memcmp(dec,bytes_%d,sizeof(bytes_%d)))return %s;'%(
            len(b)//34,count,count,name))
        count+=1
    match.append('    return NULL;\n}')
    print('Offline vertex programs:',count)
    return '\n'.join(parts+match)+'\n'
