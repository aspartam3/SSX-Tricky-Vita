#include "runtime.h"
typedef struct __attribute__((packed)) { char key[244]; Q offset; U size; } Entry;
_Static_assert(sizeof(Entry)==256,"bad manifest");
typedef struct {char name[64];B dir;U size;Q made,used,changed;} Found;
typedef struct {const Entry *entry;U cursor;int fd;B dir,del,dirty;U found,at;Found *list;char path[200];} OpenFile;
static void save_folders(void);static void buttons_find(void);
/* Cache/T/U writes are session-local; a guest path can never name a host file. */
typedef struct {Entry entry;B *data;U allocated;} Scratch;
static Scratch scratch[64];
static U total_scratch;
static Scratch *temporary(const Entry *e){
    for(U i=0;i<64;i++)if(e==&scratch[i].entry)return scratch+i;
    return NULL;
}
static const Entry *cache_file(const char *name,U mode){
    if(!*name||strlen(name)>=244)return NULL;
    for(U i=0;i<64;i++){
        Entry *e=&scratch[i].entry;
        if(!strcmp(e->key,name)){if(!mode||mode>=4)e->size=0;return e;}
        if(!e->key[0]){
            if(mode==1||mode==4)return NULL;strcpy(e->key,name);
            trace("volatile cache %s",name);return e;
        }
    }
    return NULL;
}
static Entry *index_table;
static U records;
static FILE *chunks[4];
static OpenFile handles[128];
static pthread_mutex_t file_lock=PTHREAD_MUTEX_INITIALIZER;
#define FILETAG 0x49000000
int prepare_files(void){
    FILE *f=fopen(DATA_DIR "data.idx","rb");
    char header[4];
    if (!f || fread(header,1,4,f)!=4 || memcmp(header,"OTI1",4)||fread(&records,4,1,f)!=1||records==0||records>4096) return -1;
    index_table=calloc(records,sizeof(Entry));
    if (!index_table || fread(index_table,sizeof(Entry),records,f)!=records)return -1;
    fclose(f);
    Q end=0;
    for(U i=0;i<records;i++) {
        Entry *e=index_table+i;
        if (!memchr(e->key,0,sizeof e->key)||e->offset!=end||(i&&strcmp(e[-1].key,e->key)>=0))return -1;
        end+=e->size;
    }
    if(end>4ULL<<30)return -1;
    for(U i=0;i<(U)((end+0x3fffffff)>>30);i++){
        char part[100];
        snprintf(part,sizeof(part),DATA_DIR "data.%03u",(unsigned)i);
        if(!(chunks[i]=fopen(part,"rb")))return -1;
    }
    buttons_find();
    save_folders();
    trace("Mounted %u files, %llu bytes",records,(unsigned long long)end);
    return 0;
}
static const Entry *lookup(const char *key){
    U l=0,r=records;
    while(l<r){U mid=(l+r)>>1;const Entry *p=index_table+mid;int diff=strcmp(key,p->key);
        if(!diff)return p;if(diff<0)r=mid;else l=mid+1;}
    return NULL;
}
#include "buttons.inc"
static U pread_pack(const Entry *entry,U from,B *dst,U length){
    if(from>=entry->size)return 0;
    if(length>entry->size-from)length=entry->size-from;
    Q n=entry->offset+from;U done=0;
    while(done<length){
        FILE *f=chunks[n>>30];U p=n&0x3fffffff;
        U span=0x40000000-p;if(span>length-done)span=length-done;
        if(!f||fseek(f,p,SEEK_SET)!=0)break;
        U got=fread(dst+done,1,span,f);n+=got;done+=got;if(got!=span) break;
    }
    buttons_over(entry,from,dst,done);
    return done;
}
int ot_pack_has(const char *name){return lookup(name)!=NULL;}   /* native_movie.c */
int disc_read(const char *name,void *buf,U size){
    const Entry *e=lookup(name);return e&&size==e->size&&pread_pack(e,0,buf,size)==size;
}
static const Entry *find_name(U attr,U dir,U mode){
    if(!attr)return NULL;
    U str=R(attr+4); if(!str)return NULL;
    U len=MEM16(str),base=R(str+4);
    if(!base||!len||len>512)return NULL;
    char path[513];
    for(U j=0;j<len;j++){
        B c=M(base+j);path[j]=c=='\\'?'/':tolower(c);
    }path[len]=0;
    const char *p=path;static int opened;
    if(++opened<45)trace("file path %s directory=%u mode=%u",path,dir,mode);
    static const Entry device={.key="volume"};
    if(!strncmp(p,"/??/",4))p+=4;
    if(dir&&(!strncmp(p,"/device/harddisk0/",18)||!strncmp(p,"device/harddisk0/",17)||p[1]==':'))return &device;
    if(p[1]==':'){
        if(*p!='d')return cache_file(p,mode);p+=2;
    }else if(!strncmp(p,"/device/cdrom0",14))p+=14;
    while(*p=='/')p++;
    if(!strncmp(p,"./",2))p+=2;
    if(!strncmp(p,"device/harddisk0/",17)&&!dir&&strchr(p+17,'/')!=NULL&&p[strlen(p)-1]!='/')return cache_file(p,mode);
    if(!strncmp(p,"device/cdrom0/",14))p+=14;
    if(!strncmp(p,"device/harddisk0/partition",26)&&isdigit((unsigned char)p[26])&&!p[27]) {
        const Entry *e=cache_file(p,3); Scratch *v=temporary(e);
        if(!v)return NULL;
        if(!v->data){v->data=calloc(1,16384);v->entry.size=v->allocated=16384;total_scratch+=16384;}
        return e;
    }
    if((!strncmp(p,"device/harddisk0/partition",26)&&isdigit((unsigned char)p[26])&&(!p[27]||!strcmp(p+27,"/")))||!*p)return &device;
    const Entry *e=lookup(p);
    trace("%s %s",e?"open":"not on disc",p);return e;
}
static U io_complete(U io,U result,U count){
    if(io){R(io)=result;R(io+4)=count;}
    return result;
}
#include "save.inc"
static U do_io(U n,U *a){
    if(n==190||n==202){
        char path[200];const int own=host_path(a[2],path,sizeof path);if(own<0)return io_complete(a[3],0xc0000033u,0);
        if(own)return host_open(n,a,path);
        const Entry *e=find_name(a[2],(n==190?a[8]:a[5])&1,n==190?a[7]:1);
        if(!e)return io_complete(a[3],NOTFOUND,0);
        for(int i=1;i<128;i++)if(!handles[i].entry){
            handles[i]=(OpenFile){.entry=e,.fd=-1};W(a[0],FILETAG+i);return io_complete(a[3],0,1);}
        return io_complete(a[3],BADMEM,0);
    }
    U h=a[0]-FILETAG;
    if(n==207&&(h>=128||handles[h].entry!=&host_entry))return io_complete(a[4],NOMORE,0);
    if(h>=128||!handles[h].entry)return NOFILE;
    OpenFile *f=handles+h;
    if(n==196||n==200){
        U code=a[5],out=a[8],cap=a[9];trace("device request %x cap %u",code,cap);
        if(n==200)return io_complete(a[4],0,0);
        if(code==0x70000&&out&&cap>=24){
            MEM64(out)=512;R(out+8)=12;R(out+12)=16;R(out+16)=64;R(out+20)=512;
            return io_complete(a[4],0,24);
        }
        if(code==0x74004&&out&&cap>=32){
            memset(PTR(out),0,32);MEM64(out+8)=0x10000000;R(out+20)=5;M(out+24)=6;M(out+26)=1;
            return io_complete(a[4],0,32);
        }
        return io_complete(a[4],BADFUNC,0);
    }
    if(f->entry==&host_entry)return host_io(n,a,f);
    if(n==187){f->entry=NULL;return 0;}
    if(n==219||n==236){
        U done=0,rc=0;
        Scratch *cache=temporary(f->entry);
        if(n==236&&!cache)rc=0xc00000a2u;
        else if(!a[5]||a[6]>0x04000000u||(Q)xbox_resolve_uncached_alias(a[5])+a[6]>0x04c00000u) rc=BADARG;
        else{
            if(a[7]&&R(a[7])!=0xfffffffeu)f->cursor=R(a[7]);
            if(cache){
                U pos=f->cursor,sz=a[6];
                if(n==236){
                    if((Q)pos+sz>4096*1024u)return io_complete(a[4],BADMEM,0);
                    if(pos+sz>cache->allocated){
                        U need=pos+sz-cache->allocated;
                        if(total_scratch+need>4096*1024u)return io_complete(a[4],BADMEM,0);
                        B *b=realloc(cache->data,pos+sz);if(!b)return io_complete(a[4],BADMEM,0);
                        memset(b+cache->allocated,0,need);cache->allocated+=need;total_scratch+=need;cache->data=b;
                    }
                    if(pos+sz>cache->entry.size)cache->entry.size=pos+sz;
                    memcpy(cache->data+pos,PTR(a[5]),sz);done=sz;
                }else if(pos<cache->entry.size){
                    done=cache->entry.size-pos;if(done>sz)done=sz;memcpy(PTR(a[5]),cache->data+pos,done);
                }
            }else done=pread_pack(f->entry,f->cursor,PTR(a[5]),a[6]);
            f->cursor+=done;
            if(!done&&a[6])rc=XEOS;
        }
        io_complete(a[4],rc,done);
        if(a[1])signal_guest(a[1]);
        return rc;
    }
    if(n==218&&a[2]&&a[3]>=8){
        U dest=a[2];if(a[4]==3&&a[3]>=24){MEM64(dest)=262144;MEM64(dest+8)=200000;R(dest+16)=32;R(dest+20)=512;return io_complete(a[1],0,24);}
        if(a[4]==4){R(dest)=7;R(dest+4)=0;return io_complete(a[1],0,8);}
    }
    if(n==198)return io_complete(a[1],0,0);
    U info=a[2],sz=a[3],cls=a[4];
    if(n==226&&cls==14&&sz>=8){f->cursor=R(info);return io_complete(a[1],0,0);}
    if(n==211&&info&&sz<=4096){
        memset(PTR(info),0,sz);
        if(cls==5&&sz>=24){
            R(info)=(f->entry->size+2047)&~2047u;R(info+8)=f->entry->size;R(info+16)=1;
            return io_complete(a[1],0,24);
        } 
        if(cls==14&&sz>=8){R(info)=f->cursor;return io_complete(a[1],0,8);}
        if(cls==34&&sz>=56){R(info+32)=R(info+40)=f->entry->size;R(info+48)=1;return io_complete(a[1],0,56);}
    }
    return io_complete(a[1],BADFUNC,0);
}
U file_service(U n,U *a){pthread_mutex_lock(&file_lock);U ret=do_io(n,a);pthread_mutex_unlock(&file_lock);return ret;}
