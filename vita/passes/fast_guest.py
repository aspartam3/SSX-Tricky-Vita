"""Optional low-overhead, ABI-neutral guest runtime for a second measurement.
The Vita SDK uses GCC emulated TLS; one lookup per separate guest register is
expensive. Merge guest thread state without sharing it between Xbox threads.
"""
import re

def register_bank(src):
    raw=re.search(r'typedef struct \{ unsigned char b\[16\]; \} recomp_x128_t;',src)[0]
    xmm=re.search(r'typedef union recomp_xmm_u \{.*?\} recomp_xmm_t;',src,re.S)[0]
    src=src.replace(xmm,'').replace(raw,'')
    fields=[];names=[]
    for spec,decl in re.findall(r'^extern __thread (\w+)\s+([^;]+);',src,re.M):
        for part in decl.split(','):
            part=part.strip()
            name=part.split('[')[0]
            if not re.fullmatch(r'g_\w+',name):raise ValueError(name)
            if name not in names:
                names.append(name)
                fields.append('    '+spec+' reg_'+part[2:]+';')
    if 'g_x87_cw' not in names or 'g_xmm' not in names or 'g_eax' not in names:raise ValueError(names)
    pos=src.index('extern __thread ')
    src=re.sub(r'^extern __thread [^;]+;', '',src,flags=re.M)
    bank=[raw,xmm,'typedef struct {',*fields,'} GuestRegisters;',
          'extern __thread GuestRegisters ot_registers;']
    bank.extend('#define '+name+' (ot_registers.reg_'+name[2:]+')' for name in names)
    return src[:pos]+'\n'.join(bank)+'\n'+src[pos:]

def dispatch(src):
    # Read-only table: a hit costs one multiply and usually one indexed comparison.
    keys=[int(x,16) for x in re.findall(r'^\s*\{ 0x([0-9a-fA-F]+)u,',src,re.M)]
    size=int(re.search(r'g_recomp_table_size = (\d+);',src)[1])
    if len(keys)!=size or len(set(keys))!=size or size>16000:raise ValueError('Dispatch shape')
    mult=2654435761
    h=[0]*32768;probes=0;worst=0
    for i,va in enumerate(keys):
        p=(va*mult & 0xffffffff)>>17
        n=1
        while h[p]:
            p=(p+1)&32767;n+=1
        h[p]=i+1;probes+=n;worst=max(worst,n)
    print('Dispatch slots',size,'avg probes',round(probes/size,3),'max',worst)
    lut=',\n'.join(','.join(str(v) for v in h[i:i+16]) for i in range(0,len(h),16))
    start=src.index('/* Binary search for a function by Xbox VA */')
    end=src.index('/* Get the number of registered functions */',start)
    return src[:start]+'static const uint16_t id[32768]={\n'+lut+'\n};\n'+'''
_Static_assert(sizeof g_recomp_table / sizeof *g_recomp_table == '''+str(size)+''', "dispatch size");
recomp_func_t recomp_lookup(uint32_t xbox_va) {
    uint32_t p = (xbox_va*2654435761u)>>17;
    while(id[p]) {
        const recomp_entry_t *q=g_recomp_table+(id[p]-1);
        if(q->xbox_va==xbox_va)return q->func;
        p=(p+1)&32767;
    }
    return NULL;
}
int verify_dispatch(void) {
    for(size_t i=0;i<g_recomp_table_size;++i)
        if(g_recomp_table[i].func!=recomp_lookup(g_recomp_table[i].xbox_va))return 0;
    return recomp_lookup(0)==NULL && recomp_lookup(0xffffffffu)==NULL;
}
'''+src[end:]
