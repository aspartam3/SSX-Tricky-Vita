#!/usr/bin/env python3
"""Build SSX Tricky Vita from your own disc image. Run in Linux or WSL:

    python3 vita/build.py "SSX Tricky (USA).iso" --shaders SSX-Tricky-Vita.vpk

What it does, in order (what is up to date is not made again):
  1  copies the game's program from the disc image and translates it to C (port/tools/fork_regen.sh)
  2  packs the game's files (prepare_data.py); needed for the button pictures, and to play
  3  puts the compiled game shaders into the tables (docs/building-vita.md: they are not in this repository)
  4  runs the passes in passes/ over the translated C: registers and memory for the Vita, NEON, native Direct3D library
  5  compiles with VitaSDK, links, and writes build/vita/SSX-Tricky-Vita.vpk

Everything made here comes from your disc: keep the build folder to yourself."""
import os,re,sys,json,lzma,struct,hashlib,zipfile,argparse,collections,subprocess as sp,concurrent.futures as cf
from pathlib import Path
V=Path(__file__).resolve().parent; ROOT=V.parent; sys.path.insert(0,str(V/'passes')); sys.dont_write_bytecode=True
import ram_mask,x87_local,regs_local,loc_entry,bank_ptr,sse_neon,arm_inline,sort_swap,crt_native,cache_hints,mem_fast,hot_loops,tail_calls,shadow_job,pace30
import call_regs,d3d_native,shadow_late,send_guard,draw_records,ground_search,guest_sort,fast_guest,fast_vertex,voice_patch
OUT=ROOT/'build/vita'; BASE=OUT/'base'; ENTRY=OUT/'entry'; GAME=OUT/'game'; OBJ=OUT/'obj'; SHADERS=OUT/'shaders'
XBE=ROOT/'game_files/default.xbe'; GEN=ROOT/'port/src/recomp/gen'; PACK=ROOT/'build/SSXTricky'
XBE_SHA='0128bbf6f86cc27307156f9206245115a9950541317d05b7037cab6ef063c84a'; VITA2D_REV='a8f15ab09d5233f0a4e4ad0e8f6ade0da888cbed'
TITLE,APP_ID,APP_VER='SSX Tricky','SSXT00001','00.90'
UNITS=['recomp_%04d'%i for i in range(13)]
SDK=VITA2D=None                                         # set at the end of this file

rd=lambda p:p.read_text(encoding='utf-8')
def emit(p,s):                                          # write only when different
    b=s if isinstance(s,bytes) else s.encode(); p.parent.mkdir(parents=True,exist_ok=True)
    if not p.exists() or p.read_bytes()!=b: p.write_bytes(b)
def run(cmd,**k): return sp.run([str(x) for x in cmd],check=True,**k)
def once(s,a,b,n=1): assert s.count(a)==n,(s.count(a),a[:80]); return s.replace(a,b)
def step(s): print('==',s,flush=True)

# ---------------------------------------------------------------- 1, 2: from the disc image
def translate(iso):
    if not XBE.exists():
        if not iso: sys.exit('Give your disc image the first time: python3 vita/build.py "SSX Tricky (USA).iso"')
        run([sys.executable,ROOT/'port/tools/extract_iso.py',iso,ROOT/'game_files'])
    if hashlib.sha256(XBE.read_bytes()).hexdigest()!=XBE_SHA: sys.exit('This is not the USA release of the Xbox disc.')
    log=ROOT/'build/fork_regen_deadflags.log'
    if not (GEN/'recomp_dispatch.c').exists() or not log.exists() or 'check_deadflags: OK' not in log.read_text():
        step('translating the game (a few minutes)'); (ROOT/'build').mkdir(exist_ok=True)
        run(['bash',ROOT/'port/tools/fork_regen.sh'],env=dict(os.environ,PYTHON=sys.executable),cwd=ROOT)
def pack(iso):
    b=OUT/'buttons.bin'
    if b.exists(): return
    if not (PACK/'data.idx').exists():
        if not iso: sys.exit('Give your disc image: the packed game files are missing.')
        step('packing the game files (3 GB)'); run([sys.executable,V/'prepare_data.py',iso,'--make'])
    step('button pictures'); run([sys.executable,V/'buttons/make_buttons.py',PACK,b])

# ---------------------------------------------------------------- 3: shader tables
def shaders(src):
    """shaders/*.in name every compiled program by length and SHA-256. The programs come from a .vpk or eboot.bin of this version, or from a folder of .gxp files."""
    T={p.name[:-3]:rd(p) for p in sorted((V/'shaders').glob('*.h.in'))}; want={h:int(n) for t in T.values() for n,h in re.findall(r'@GXP (\d+) (\w+)@',t)}; have={}
    if not src:
        if all((SHADERS/n).exists() for n in T): return
        sys.exit('The compiled game shaders are missing. Give the released package: --shaders SSX-Tricky-Vita.vpk (docs/building-vita.md explains why).')
    src=Path(src); blobs=[p.read_bytes() for p in src.glob('*.gxp')] if src.is_dir() else [zipfile.ZipFile(src).read('eboot.bin') if zipfile.is_zipfile(src) else src.read_bytes()]
    for b in blobs:
        for m in re.finditer(rb'GXP\0',b):
            for n in set(want.values()):
                x=b[m.start():m.start()+n]; h=hashlib.sha256(x).hexdigest()
                if want.get(h)==n: have[h]=x
    if len(have)<len(want): sys.exit('%d of %d shader programs are not in %s: is it the package of this version?'%(len(want)-len(have),len(want),src))
    for n,t in T.items(): emit(SHADERS/n,re.sub(r'@GXP \d+ (\w+)@',lambda m:','.join(map(str,have[m[1]])),t))

# ---------------------------------------------------------------- 4: the translated text
def vertex_programs():
    """The vertex programs in the game's program, decoded as xboxrecomp/src/nv2a/nv2a_vsh_cpu.c does. passes/vertex_programs.txt names the ones that get a C version."""
    x=XBE.read_bytes(); P={}
    def decode(w):
        f=lambda d,b,l:(w[d]>>b)&((1<<l)-1); sw=lambda d,b:[f(d,b+6,2),f(d,b+4,2),f(d,b+2,2),f(d,b,2)]
        return bytes([f(1,21,4),f(1,25,3),f(1,13,8),f(1,9,4), f(2,26,2),f(2,28,4),f(1,8,1),*sw(1,0), f(2,11,2),f(2,13,4),f(2,25,1),*sw(2,17), f(3,28,2),f(2,0,2)<<2|f(3,30,2),f(2,10,1),*sw(2,2),
                      f(3,24,4),f(3,16,4),f(3,20,4),f(3,12,4),f(3,11,1),f(3,3,8),f(3,2,1),f(3,1,1),f(3,0,1)])
    for m in re.finditer(rb'\x78\x20',x):                # a program: 0x2078, number of instructions, 16 bytes each; the last one has the end bit
        n=struct.unpack_from('<H',x,m.start()+2)[0]; w=[struct.unpack_from('<4I',x,m.start()+4+i*16) for i in range(n)] if 1<=n<=136 and m.start()+4+n*16<=len(x) else []
        if w and w[-1][3]&1 and not any(a[3]&1 for a in w[:-1]):
            b=b''.join(map(decode,w)); h=0xcbf29ce484222325
            for c in b: h=((h^c)*0x100000001b3)&(2**64-1)
            P['%03d-%016x'%(n,h)]=b
    d=OUT/'vertex'
    for n in (V/'passes/vertex_programs.txt').read_text().split(): emit(d/(n+'.bin'),P[n])
    return fast_vertex.compile_all(d)

def base():
    """Headers for our own code, and the small translated units (calls through tables, hooks)."""
    g=ROOT/'port/src/recomp'; H={p.name:rd(p) for p in (g/'hud_reads.h',g/'recomp_mmx.h')}
    s=rd(g/'recomp_types.h'); s=s[:s.index('#ifndef FORK_FAST_RESOLVE')]+r'''
extern uint32_t guest_map_slow(uint32_t);
static inline __attribute__((always_inline)) uint32_t xbox_resolve_uncached_alias(uint32_t va) {
    if (__builtin_expect(va-0x100u < 0x04c00000u-0x100u,1)) return va;
    return guest_map_slow(va);
}
typedef double vdbl __attribute__((aligned(1),may_alias));
typedef uint64_t vu64 __attribute__((aligned(1),may_alias));
typedef float vf32 __attribute__((aligned(1),may_alias));
'''+s[s.index('#define XBOX_PTR(addr)'):]              # our own address function, and packed 64-bit loads for unaligned x86 data
    for a,b in (('double','vdbl'),('uint64_t','vu64'),('float','vf32')): s=re.sub(r'volatile '+a+r'\s*\*\)XBOX_PTR','volatile '+b+' *)XBOX_PTR',s)
    H['recomp_types.h']=fast_guest.register_bank(s)
    H['recomp_probe.h']='#pragma once\nextern volatile unsigned int guest_ip;\n#define RECOMP_LOC(a) (guest_ip=(a))\n'
    for n,t in H.items(): emit(BASE/n,t)
    emit(BASE/'gen/recomp_funcs.h',rd(GEN/'recomp_funcs.h'))
    d=fast_guest.dispatch(rd(GEN/'recomp_dispatch.c'))    # the game's movie player is replaced by movies/
    for a,n in (('00148E00','start'),('00148A20','control'),('001490F0','update'),('00148DB0','destroy')):
        d='extern void movie_%s_hook(void);\n'%n+once(d,'{ 0x'+a+'u, (recomp_func_t)sub_'+a+' },','{ 0x'+a+'u, (recomp_func_t)movie_'+n+'_hook },')
    emit(BASE/'gen/recomp_dispatch.c',d)
    for n in ('recomp_fork_shim.c','recomp_stubs_unresolved.c'): emit(BASE/'gen'/n,rd(GEN/n))
    # table of the Xbox kernel functions the game imports
    items=json.loads((ROOT/'build/regen/analysis.json').read_text())['kernel_imports']; k=rd(ROOT/'xboxrecomp/src/kernel/kernel_bridge.c')
    k=k[k.index('static int stdcall_args_for_ordinal(ULONG ordinal)\n{'):].split('\n}')[0]; nargs={int(a):int(b) for a,b in re.findall(r'case\s+(\d+):\s+return\s+(\d+);',k)}
    data={16,156,164,259,322,323,325,40,356}; decl=[]; tab=[]
    for it in items:
        n=it['ordinal']; fn='NULL'
        if n not in data: fn='call_%d'%n; decl.append('static void %s(void){ dispatch_kernel(%d,%d); }'%(fn,n,nargs.get(n,0)))
        tab.append('  {0x%08xu, %d, "%s", %s},'%(int(it['thunk_addr'],16),n,it['name'],fn))
    emit(BASE/'imports.h','\n'.join(decl)+'\nstatic const Import imports[]={\n'+'\n'.join(tab)+'\n};\n')
    hooks=sorted(set(re.findall(r'extern void (hook_\w+_([0-9A-F]{8}))\(void\);','\n'.join(rd(p) for p in sorted(GEN.glob('*.c'))))))
    emit(BASE/'hooks.h','\n'.join('void %s(void){sub_%s();}'%(n,a) for n,a in hooks if a not in ('0016B1C0','0014F197'))+'\n')
    emit(BASE/'specialized.inc',vertex_programs())
    # the sound chip's voice processor and signal processor (from xemu, LGPL), with the headers they need
    apu=ROOT/'xboxrecomp/src/apu'
    for n in ('apu_state.h','apu_regs.h','apu_debug.h','fpconv.h','apu_dsp.c'): emit(BASE/n,rd(apu/n))
    m=rd(apu/'apu_shim.h'); t0=m.index('typedef void SRC_STATE;')
    emit(BASE/'apu_shim.h',m[:m.index('#include "../nv2a/qemu_shim.h"')]+'#include "audio_compat.h"\n'+m[m.index('extern uint8_t *g_apu_ram_ptr'):m.index(' * PCI / IRQ stubs')-71].split('/* Xbox page size')[0]
         +'\n#define TARGET_PAGE_SIZE 4096\n'+m[t0:m.index('/* ==================================',t0)]+'\n')
    emit(BASE/'strmwalk.h',rd(ROOT/'port/src/strmwalk.h'))
    emit(BASE/'strmwalk.c',once(rd(ROOT/'port/src/strmwalk.c'),'#include "recomp/recomp_types.h"','#include "recomp_types.h"').replace('#include <windows.h>','''#include <pthread.h>
typedef long LONG;
#define InterlockedIncrement(p) __sync_add_and_fetch((p),1)
#define GetCurrentThreadId() ((uintptr_t)pthread_self())'''))
    return H

def game(H):
    """The 13 units of game code. The order of the passes matters; most of them stop when the text is not what they expect."""
    U={}; H=dict(H); H['recomp_types.h']=bank_ptr.types(ram_mask.header(H['recomp_types.h'],False)); H['x87_local.h']=x87_local.HEADER
    H['regs_local.h']=bank_ptr.header(regs_local.header(H['recomp_types.h'],regs=True,base=False))
    for n,t in H.items(): emit(ENTRY/n,t)
    emit(ENTRY/'gen/recomp_funcs.h',rd(GEN/'recomp_funcs.h'))
    for i,n in enumerate(UNITS):                        # registers and x87 values in local variables, addresses by mask
        t=rd(GEN/(n+'.c'))
        if i in (6,10): t=guest_sort.specialize(t,i,trace=True)
        t,_=x87_local.transform(t); t,_=regs_local.transform(t); t,_=ram_mask.transform(t); U[n]=bank_ptr.unit(loc_entry.transform(t))
    H['recomp_types.h']=arm_inline.types(H['recomp_types.h']); H['sse_neon.h']=sse_neon.HEADER; H['mem_fast.h']=mem_fast.HEADER; H['hot_loops.h']=hot_loops.HEADER
    for l in ('    g_icall_trace[g_icall_trace_idx & (ICALL_TRACE_SIZE-1)] = _va; \\\n','    g_icall_trace_idx++; \\\n','    g_icall_count++; \\\n'): H['regs_local.h']=once(H['regs_local.h'],l,'',2)
    for n in UNITS: t,_=sort_swap.unit(U[n]); t,_=crt_native.unit(t); t,_=cache_hints.unit(t); U[n]=sse_neon.unit(t)[0]
    S=mem_fast.summaries(list(U.values())); c=collections.Counter()
    for n in UNITS: U[n]=hot_loops.unit(mem_fast.unit(U[n],S,c))[0]
    for P,want in ((tail_calls,10173),(shadow_job,8),(pace30,1)):
        k=0
        for n in UNITS: U[n],x=P.unit(U[n]); k+=x
        assert k==want,(P.__name__,k,want)
    # every function gets a form that takes and returns the most used registers directly
    funcs=rd(GEN/'recomp_funcs.h'); S=call_regs.summaries(U.values()); F=call_regs.names(U.values()); c=collections.Counter()
    U=call_regs.spread({n:call_regs.unit(t,S,F,c) for n,t in U.items()}); funcs=call_regs.funcs(funcs,F); H['call_regs.h']=call_regs.HEADER.rstrip('\n')+'\n'+send_guard.HEADER
    a='#define RECOMP_LOC(a) (guest_ip=(a))'; H['recomp_probe.h']=once(H['recomp_probe.h'],a,'#ifdef OT_GUEST_IP /* only the old 500 Hz sampler and the crash line read it */\n'+a+'\n#else\n#define RECOMP_LOC(a) ((void)0)\n#endif')
    U['recomp_0011']=d3d_native.unit(U['recomp_0011'],c); H['d3d_native.h']=d3d_native.HEADER
    U['recomp_0006'],k=shadow_late.unit(U['recomp_0006']); assert k==4
    for n in ('recomp_0009','recomp_0011'): U[n],_=send_guard.unit(U[n])
    U['recomp_0006']=draw_records.objects(U['recomp_0006']); U['recomp_0011']=draw_records.library(U['recomp_0011'])
    for n,t in H.items(): emit(GAME/n,t)
    for n,t in U.items(): emit(GAME/'gen'/(n+'.c'),t)
    emit(GAME/'gen/recomp_funcs.h',funcs); emit(GAME/'gen/hot68.c',ground_search.make(U['recomp_0008']))

# ---------------------------------------------------------------- 5: compile, link, package
CPU=['-mthumb','-mcpu=cortex-a9','-mfpu=neon','-mfloat-abi=hard','-DVITA','-D__vita__=1']
C=['-std=gnu11','-fno-strict-aliasing','-fwrapv','-ffunction-sections','-fdata-sections','-Wno-incompatible-pointer-types','-Wno-int-conversion','-DOT_FAST=1']
def tool(n): return SDK/'bin'/n
def prefix(src): return ['-ffile-prefix-map=%s/='%ROOT]  # no folder names of this computer in the program
def cc(src,obj,args,deps):
    a=[str(x) for x in (tool('arm-vita-eabi-gcc'),*CPU,*prefix(src),*args,'-c',src,'-o',obj)]; sig=hashlib.sha256(('\n'.join(a)+deps).encode()+src.read_bytes()).hexdigest(); s=obj.with_suffix('.sig')
    if obj.exists() and s.exists() and s.read_text()==sig: return
    obj.parent.mkdir(parents=True,exist_ok=True); r=sp.run(a,capture_output=True,text=True); obj.with_suffix('.log').write_text(r.stderr)
    if r.returncode: raise SystemExit('%s\n%s'%(src,r.stderr[-3000:]))
    s.write_text(sig); print('  ',obj.name,flush=True)
def digest(*dirs):
    h=hashlib.sha256()
    for d in dirs:
        for p in sorted(Path(d).glob('*')):
            if p.suffix in ('.h','.inc','.bin'): h.update(p.name.encode()+p.read_bytes())
    return h.hexdigest()

def profile(d):
    """Unpacks the recorded execution counts to where GCC looks for them: PROFILE_FOLDER + full path of the object."""
    for name in ('game','library'):
        b=lzma.decompress((V/'profile'/(name+'.xz')).read_bytes()); at=0; n=None; X={}
        while at<len(b):
            t,k=struct.unpack_from('<2I',b,at); x=b[at+8:at+8+k]; at+=8+k
            if t==1: n=Path(x.rstrip(b'\0').decode()).stem; X[n]=b''
            elif t==2: X[n]+=x
        def top(x):                                     # highest count of a unit; records are (tag, length, data), a negative length means all zero
            at=16; m=0
            while at+8<=len(x):
                t,k=struct.unpack_from('<Ii',x,at); at+=8
                if t==0x01a10000 and k>0: m=max(m,max(struct.unpack_from('<%dQ'%(k//8),x,at)))
                at+=max(k,0)
            return m
        peak=struct.pack('<4I',0xa1000000,8,1,min(max(map(top,X.values())),0xffffffff))   # the recorder writes no summary, and GCC ignores counts without one
        for n in UNITS:
            if (n=='recomp_0011')==(name=='library'): emit(Path(str(d)+str(OBJ/(n+'.gcda'))),X[n][:16]+peak+X[n][16:])

_o=lambda *f:[('sub_%s_b'%x,'sub_%s_o'%x) for x in f]
REPLACED={'recomp_0000':_o('00013150','00017C8B','00019040'),'recomp_0001':_o('00042B10','00040A7F'),
    'recomp_0006':_o('000FDF30','00101A90','000FBAE0','000FBB30','00100EA0','00101E90','00102180','001025B0','00102936','000F70E0','000FB250'),
    'recomp_0008':_o('001421B0','0013F480','0013FFA8'),'recomp_0010':_o('00157BB0','00157C50','00157F50'),'recomp_0011':[('sub_0016B070_o','sub_0016B070_q')]}
def rename():
    """Functions that console/ replaces become weak under their own name and stay reachable as sub_X_o (sub_0016B070_q). The code itself is not changed."""
    out=lambda *a:sp.run([str(tool('arm-vita-eabi-readelf')),*map(str,a)],capture_output=True,text=True,check=True).stdout
    for u,F in REPLACED.items():
        o=OBJ/(u+'.o'); sec={int(m[1]):m[2] for l in out('-SW',o).splitlines() if (m:=re.match(r'\s*\[\s*(\d+)\]\s+(\S+)',l))}
        sym={(p:=l.split())[7]:p for l in out('-sW',o).splitlines() if len(l.split())==8 and l.split()[3]=='FUNC'}; a=[]
        for old,new in F:
            s=sec[int(sym[old][6])]; assert s.endswith(old) and int(sym[old][1],16)==1,(old,sym[old],s)
            a+=['--weaken-symbol',old,'--add-symbol','%s=%s:1,global,function'%(new,s)]
        run([tool('arm-vita-eabi-objcopy'),*a,o,OBJ/(u+'.r.o')])
    return [OBJ/(n+('.r.o' if n in REPLACED else '.o')) for n in UNITS]

def vita2d():
    """libvita2d without the parts for system programs and system fonts, and with two more blend modes (MIT; its notice goes into the package)."""
    s=rd(VITA2D/'source/vita2d.c'); s=s.replace('static int system_app_mode = 0;','enum { system_app_mode = 0 };')
    a=s.index('\tSceAppMgrBudgetInfo info;'); s=s[:a]+s[s.index('\n\tSceGxmInitializeParams',a):]
    s=s.replace('system_app_mode ? sceGxmVshInitialize(&initializeParams) : sceGxmInitialize(&initializeParams)','sceGxmInitialize(&initializeParams)').replace('DEBUG("sceGxmInitialize(): 0x%08X\\n", err);','if (err < 0) return err;')
    a=s.index('\tpgf_module_was_loaded = sceSysmoduleIsLoaded('); s=s[:a]+s[s.index('\n\tvita2d_initialized = 1;',a):]
    a='// Temporary memory pool'; assert a in s; s=s.replace(a,'static vita2d_fragment_programs ot_opaque, ot_alpha_add;\n'+a,1)
    a='// Default to "normal" blending mode (non-additive)'; assert a in s; s=s.replace(a,"""
    _vita2d_make_fragment_programs(&ot_opaque, NULL, msaa);
    SceGxmBlendInfo add_alpha = blend_info;
    add_alpha.colorDst = SCE_GXM_BLEND_FACTOR_ONE;
    add_alpha.alphaDst = SCE_GXM_BLEND_FACTOR_ONE;
    _vita2d_make_fragment_programs(&ot_alpha_add, &add_alpha, msaa);
    if (!ot_opaque.textureTint || !ot_opaque.color ||
        !ot_alpha_add.textureTint || !ot_alpha_add.color) return -1;

    """+a,1)
    emit(BASE/'vita2d_console.c',s+"""
void ot_set_blend_mode(unsigned int mode) {
    if (mode == 0 || mode == 1) {
        vita2d_set_blend_mode_add(mode);
        return;
    }
    const vita2d_fragment_programs *p = mode == 2 ? &ot_opaque : &ot_alpha_add;
    _vita2d_colorFragmentProgram = p->color;
    _vita2d_textureFragmentProgram = p->texture;
    _vita2d_textureTintFragmentProgram = p->textureTint;
}
""")

SET=['-DOT_RING_SET=5','-DNAT_OPT=375','-DOT_FREE','-DOT_BP_MODE=10']   # sound queue, renderer options, no 30 FPS limit, draw records: as in the release
def compile_all(jobs,use_profile):
    I=lambda *d:['-I'+str(x) for x in d]; on=lambda *n:['-D%s=1'%x for x in n]; con,ren,snd,mov=(V/x for x in ('console','renderer','sound','movies')); nv=ROOT/'xboxrecomp/src/nv2a'
    ours=[*C,'-O2','-Wall','-Wextra','-Wno-unused-parameter',*I(BASE,BASE/'gen',con,snd,mov,V,VITA2D/'include')]; deps=digest(BASE,BASE/'gen',ENTRY,con,ren,snd,mov,SHADERS,OUT); J=[]
    def add(name,src,args): J.append((Path(src),OBJ/(name+'.o'),args,deps))
    prof=[]; gdeps=digest(GAME,GAME/'gen',BASE,con)+str(use_profile)
    if use_profile: profile(OBJ/'profile'); prof=['-fprofile-use='+str(OBJ/'profile'),'-fprofile-correction','-Wno-error=coverage-mismatch','-fno-tree-loop-vectorize','-fno-tree-slp-vectorize']
    gflags=[*C,*I(GAME,GAME/'gen',BASE,con),'-O2','-fno-tree-vectorize','-fno-math-errno']; tail=['-foptimize-sibling-calls']
    for n in UNITS: J.append((GAME/'gen'/(n+'.c'),OBJ/(n+'.o'),[*gflags,*(tail if n in ('recomp_0009','recomp_0010','recomp_0012') else []),*prof],gdeps))
    small=['recomp_dispatch','recomp_fork_shim','recomp_stubs_unresolved']
    for n in small: add(n,BASE/'gen'/(n+'.c'),[*C,*I(BASE,BASE/'gen',con),'-O1','-w'])
    add('hot68',GAME/'gen/hot68.c',[*I(con),*gflags])
    add('strmwalk',BASE/'strmwalk.c',ours); add('nv2a_vsh_cpu',nv/'nv2a_vsh_cpu.c',ours)
    add('entry',con/'entry.c',[*I(ENTRY,ENTRY/'gen'),*ours,*on('OT_A3','OT_MEDIA_LAB')]); add('platform',con/'platform.c',[*ours,*on('OT_GXM','OT_A3')])
    add('kernel',con/'kernel.c',[*ours,*I(OUT),*SET,*on('OT_FRAME_PROBE')]); add('files',con/'files.c',[*ours,*I(OUT)])
    add('apu',snd/'apu.c',[*ours,*on('OT_A3','OT_MEDIA_LAB','OT_VOICE_CLOCK','OT_AUDIO_PORT_TEST'),*SET]); add('apu_vp',snd/'apu_vp.c',[*ours,*SET]); add('apu_dsp',BASE/'apu_dsp.c',ours)
    add('gpu',ren/'gpu.c',[*I(ren,SHADERS),*ours,*I(nv),*on('OT_GXM','OT_A3','OT_MEDIA_LAB','OT_FRAME_PROBE','OT_DRAW_CHECK','OT_NATIVE','OT_SELF_SHOT'),*SET])
    for n in ('native_movie','direct_movie'): add(n,mov/(n+'.c'),[*ours,*on('OT_GXM','OT_MEDIA_LAB','OT_DIRECT_MOVIE')])
    add('mp4',mov/'mp4.c',ours)
    for n,p in (('vita2d_console',BASE/'vita2d_console.c'),('vita2d_draw',VITA2D/'source/vita2d_draw.c'),('vita2d_texture',VITA2D/'source/vita2d_texture.c')): add(n,p,[*ours,*on('OT_GXM'),'-include',con/'gxm_status.h'])
    add('utils',VITA2D/'source/utils.c',[*ours,*on('OT_GXM')])
    with cf.ThreadPoolExecutor(jobs) as ex: list(ex.map(lambda j:cc(*j),J))
    o=lambda *n:[OBJ/(x+'.o') for x in n]
    return rename()+o(*small,'strmwalk','apu_vp','apu_dsp','files','nv2a_vsh_cpu','platform','vita2d_console','vita2d_draw','vita2d_texture','utils')+sorted((VITA2D/'shader/compiled').glob('*.o'))+o('entry','kernel','gpu','apu','native_movie','direct_movie','mp4','hot68')

WRAP=['sub_001013D0','sub_00115EE0_b','trace','sceKernelCreateThread','xbox_pfifo_get_wait','sceDisplayWaitVblankStart']
LIBS=['pthread','SceLibKernel_stub','SceDisplay_stub','SceCtrl_stub','SceAudio_stub','SceTouch_stub','ScePower_stub','SceRtc_stub','SceIofilemgr_stub','SceKernelThreadMgr_stub','SceSysmem_stub','SceProcessmgr_stub','m',
      'SceGxm_stub','SceCommonDialog_stub','SceAvPlayer_stub','SceVideodec_stub','SceAudiodec_stub','SceSysmodule_stub','SceAppMgr_stub','SceAppUtil_stub']
# VitaSDK's libgcc looks at a weak reference to pthread_cancel. Without it every thread would silently share the same translated registers.
TLS=['pthread_'+n for n in ('cancel','getspecific','setspecific','key_create','once','mutex_init','mutex_lock','mutex_unlock')]
def link(objs):
    elf,velf,eb=OUT/'SSX-Tricky-Vita.elf',OUT/'SSX-Tricky-Vita.velf',OUT/'eboot.bin'
    run([tool('arm-vita-eabi-gcc'),*CPU,*['-Wl,--wrap='+w for w in WRAP],'-Wl,--gc-sections,--emit-relocs,-z,max-page-size=0x10000,--defsym=__sce_headroom=0x4000',*['-Wl,--undefined='+n for n in TLS],*objs,*['-l'+n for n in LIBS],'-o',elf])
    have=set(sp.run([str(tool('arm-vita-eabi-nm')),str(elf)],capture_output=True,text=True,check=True).stdout.split()); assert not [n for n in TLS if n not in have],'thread support is not linked'
    run([tool('vita-elf-create'),elf,velf],stdout=sp.DEVNULL); run([tool('vita-make-fself'),'-s',velf,eb],stdout=sp.DEVNULL)
    sfo=OUT/'param.sfo'; run([tool('vita-mksfoex'),'-s','APP_VER='+APP_VER,'-s','TITLE_ID='+APP_ID,TITLE,sfo]); vpk=OUT/'SSX-Tricky-Vita.vpk'
    art=V/'livearea/sce_sys'                            # optional: your own icon0.png, pic0.png and livearea/ (the pictures of the release are not in this repository)
    with zipfile.ZipFile(vpk,'w',zipfile.ZIP_DEFLATED) as z:
        z.write(eb,'eboot.bin'); z.write(sfo,'sce_sys/param.sfo'); z.write(VITA2D.parent/'LICENSE','licenses/libvita2d.txt')
        for p in sorted(art.rglob('*')):
            if p.is_file(): z.write(p,'sce_sys/'+p.relative_to(art).as_posix())
    return vpk

def main():
    global SDK,VITA2D
    ap=argparse.ArgumentParser(description=__doc__,formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('iso',nargs='?',help='your disc image; needed the first time'); ap.add_argument('--shaders',help='the released .vpk, its eboot.bin, or a folder of .gxp files; needed the first time')
    ap.add_argument('--no-profile',action='store_true',help='compile the game code without the recorded execution counts (slower game)'); ap.add_argument('--jobs',type=int,default=min(6,os.cpu_count() or 1),help='compilers at the same time')
    ap.add_argument('--vita2d',default=os.environ.get('VITA2D',str(ROOT/'build/libvita2d')),help='checkout of libvita2d (default: build/libvita2d, downloaded when missing)'); A=ap.parse_args()
    if 'VITASDK' not in os.environ: sys.exit('Install VitaSDK (https://vitasdk.org) and set VITASDK.')
    SDK=Path(os.environ['VITASDK']); os.environ['PATH']=str(SDK/'bin')+os.pathsep+os.environ['PATH']; top=Path(A.vita2d).resolve(); OUT.mkdir(parents=True,exist_ok=True)
    if not top.exists(): run(['git','clone','https://github.com/xerpi/libvita2d',top]); run(['git','-C',top,'checkout','-q',VITA2D_REV])
    if sp.check_output(['git','-C',str(top),'rev-parse','HEAD'],text=True).strip()!=VITA2D_REV: sys.exit('libvita2d must be at '+VITA2D_REV)
    VITA2D=top/'libvita2d'; translate(A.iso); shaders(A.shaders); pack(A.iso)
    step('preparing the game code'); game(base()); vita2d()
    step('compiling (the first time takes several minutes)'); objs=compile_all(A.jobs,not A.no_profile)
    step('linking'); p=link(objs); print('ready:',p,p.stat().st_size,'bytes')
if __name__=='__main__': main()
