/* T62: a second copy of the saves in the Vita's own save folder. The game works on the files in ux0:/data/SSXTricky/save as before (save.inc). As soon as a save is complete it is copied; the copy
   of the last complete save stays until then, because the game deletes an old save before it writes the new one. SV_MARK exists while something is unfinished and names the file being written.
   At the start whatever was cut off or is missing here is put back from the copy, and the other way round. All of it runs under file_lock (or before the game starts). */
#include <psp2/appmgr.h>
#include <psp2/apputil.h>
#include <psp2/kernel/processmgr.h>
#define SV_LIVE SAVE_DIR "/udata/45410004"
#define SV_MARK SAVE_DIR "/unfinished"
static char sv_root[64],sv_bad[200];              /* folder of the copy ("" = none); at the start: file that was being written */
static U sv_busy,sv_copied,sv_back,sv_gone,sv_fail;static volatile int sv_thread;static Q sv_last;
#ifndef SV_STEP
#define SV_STEP(what)
#endif
typedef struct {char name[64];B dir;U size;} SvEntry;
/* The Vita refuses plain writes to savedata0: (80010001, t62r on the Vita); the system's own save function does them. sv_api: 0 not used, otherwise 1 + 1 (names with "savedata0:") + 2 (with slot 0). */
static int sv_api;
static SceAppUtilSaveDataFileSlot *sv_slot(void){
    static SceAppUtilSaveDataSlotParam p;static SceAppUtilSaveDataFileSlot s;if(!((sv_api-1)&2))return NULL;
    memset(&p,0,sizeof p);memset(&s,0,sizeof s);for(int i=0;"SSX Tricky"[i];i++)p.title[i]="SSX Tricky"[i];s.id=0;s.slotParam=&p;return &s;
}
static int sv_own(const char *p){return sv_api&&!strncmp(p,"savedata0:",10);}
static int sv_put(const char *path,const void *buf,U size,int dir){
    SceAppUtilSaveDataFile f;memset(&f,0,sizeof f);f.filePath=(sv_api-1)&1?path:path+10;f.buf=(void*)buf;f.bufSize=size;f.mode=dir?SCE_APPUTIL_SAVEDATA_DATA_SAVE_MODE_DIRECTORY:SCE_APPUTIL_SAVEDATA_DATA_SAVE_MODE_FILE;
    SceSize need=0;const int e=sceAppUtilSaveDataDataSave(sv_slot(),&f,1,NULL,&need);if(e<0)trace("save copy: system function %s -> %x, needs %u KB",path,e,need);return e;
}
static int sv_del(const char *path){
    SceAppUtilSaveDataRemoveItem f;memset(&f,0,sizeof f);f.dataPath=(sv_api-1)&1?path:path+10;f.mode=SCE_APPUTIL_SAVEDATA_DATA_REMOVE_MODE_NO_SLOT;
    const int e=sceAppUtilSaveDataDataRemove(sv_slot(),&f,1,NULL);if(e<0)trace("save copy: system function, delete %s -> %x",path,e);return e;
}
static int sv_mkdir(const char *p){return sv_own(p)?sv_put(p,NULL,0,1):sceIoMkdir(p,0777);}
static int sv_rm(const char *p){return sv_own(p)?sv_del(p):sceIoRemove(p);}
static int sv_rmdir(const char *p){return sv_own(p)?sv_del(p):sceIoRmdir(p);}
static int sv_list(const char *path,SvEntry **out){   /* number of entries, -1 = cannot be read */
    *out=NULL;const SceUID d=sceIoDopen(path);if(d<0)return -1;
    SceIoDirent e;int n=0,r;
    for(;;){
        memset(&e,0,sizeof e);r=sceIoDread(d,&e);if(r<=0)break;
        const size_t l=strlen(e.d_name);if(!l||!strcmp(e.d_name,".")||!strcmp(e.d_name,".."))continue;
        SvEntry *b=l<64?realloc(*out,(n+1)*sizeof *b):NULL;if(!b){r=-1;break;}
        *out=b;b+=n++;strcpy(b->name,e.d_name);b->dir=!!SCE_S_ISDIR(e.d_stat.st_mode);b->size=(U)e.d_stat.st_size;
    }
    sceIoDclose(d);if(r<0){free(*out);*out=NULL;return -1;}
    return n;
}
/* A save the game has finished: SaveMeta.xbx, SaveImage.xbx and something else, none empty. */
static int sv_whole(const char *base,const char *name){
    char p[200];snprintf(p,sizeof p,"%s/%s",base,name);const size_t l=strlen(p);if(*sv_bad&&!strncmp(sv_bad,p,l)&&sv_bad[l]=='/')return 0;
    SvEntry *e;const int n=sv_list(p,&e);int have=0;
    for(int i=0;i<n;i++)if(!e[i].dir){if(!e[i].size){have=0;break;}have|=!strcasecmp(e[i].name,"SaveMeta.xbx")?1:!strcasecmp(e[i].name,"SaveImage.xbx")?2:4;}
    free(e);return have==7;
}
static int sv_equal(const char *a,const char *b){
    static B x[16384],y[16384];const int f=sceIoOpen(a,SCE_O_RDONLY,0),g=f<0?-1:sceIoOpen(b,SCE_O_RDONLY,0);int same=g>=0;
    while(same){const int n=sceIoRead(f,x,sizeof x),m=sceIoRead(g,y,sizeof y);if(n<0||n!=m||memcmp(x,y,n))same=0;if(n<=0)break;}
    if(f>=0)sceIoClose(f);
    if(g>=0)sceIoClose(g);
    return same;
}
static int sv_copy(const char *a,const char *b){
    if(sv_equal(a,b))return 1;
    if(sv_own(b)){                                 /* whole file in one go; an old one goes first, it may be longer */
        SceIoStat st;memset(&st,0,sizeof st);const int size=sceIoGetstat(a,&st)<0?-1:(int)st.st_size;B *x=size>0&&size<=8<<20?malloc(size):NULL;int d,ok=0;
        if(x){const int f=sceIoOpen(a,SCE_O_RDONLY,0);if(f>=0){ok=sceIoRead(f,x,size)==size;sceIoClose(f);}}
        if(ok&&is_there(b,&d)){SV_STEP("drop");sv_rm(b);}
        if(ok)ok=sv_put(b,x,size,0)>=0&&sv_equal(a,b);
        free(x);if(!ok)trace("save copy: %s not written, size %d",b,size);
        return ok;
    }
    static B x[16384];const int f=sceIoOpen(a,SCE_O_RDONLY,0),g=f<0?-1:sceIoOpen(b,SCE_O_WRONLY|SCE_O_CREAT|SCE_O_TRUNC,0777);int n=-1;
    if(g>=0)while((n=sceIoRead(f,x,sizeof x))>0){SV_STEP("copy");if(sceIoWrite(g,x,n)!=n){n=-1;break;}}
    if(f>=0)sceIoClose(f);
    if(g>=0){sceIoSyncByFd(g,0);sceIoClose(g);}
    if(n<0||!sv_equal(a,b)){trace("save copy: %s not written (%x %x)",b,f,g);return 0;}
    return 1;
}
static void sv_drop(const char *base,const char *name){
    char p[200],q[280];snprintf(p,sizeof p,"%s/%s",base,name);SvEntry *e;const int n=sv_list(p,&e);
    for(int i=0;i<n;i++)if(!e[i].dir){snprintf(q,sizeof q,"%s/%s",p,e[i].name);SV_STEP("drop");sv_rm(q);}
    free(e);SV_STEP("drop");sv_rmdir(p);
}
static int sv_folder(const char *from,const char *to,const char *name){   /* makes `to`/name the same as `from`/name */
    char p[200],q[200],a[280],b[280];snprintf(p,sizeof p,"%s/%s",from,name);snprintf(q,sizeof q,"%s/%s",to,name);
    SvEntry *e,*o;const int n=sv_list(p,&e);int ok=n>0;if(ok){int d;if(!is_there(q,&d))sv_mkdir(q);}
    for(int i=0;i<n&&ok;i++)if(!e[i].dir){snprintf(a,sizeof a,"%s/%s",p,e[i].name);snprintf(b,sizeof b,"%s/%s",q,e[i].name);ok=sv_copy(a,b);}
    if(ok){
        const int m=sv_list(q,&o);
        for(int i=0;i<m;i++){int in=0;for(int k=0;k<n;k++)in|=!strcasecmp(e[k].name,o[i].name);if(!in&&!o[i].dir){snprintf(b,sizeof b,"%s/%s",q,o[i].name);SV_STEP("extra");sv_rm(b);}}
        free(o);
    }
    free(e);return ok;
}
static void sv_mark(const char *what){
    const int f=sceIoOpen(SV_MARK,SCE_O_WRONLY|SCE_O_CREAT|SCE_O_TRUNC,0777);if(f<0){trace("save copy: no mark %x",f);return;}
    sceIoWrite(f,what,strlen(what));sceIoSyncByFd(f,0);sceIoClose(f);
}
static void sv_sync(void){                         /* finished saves -> copy; what is deleted here goes there too */
    char to[100];snprintf(to,sizeof to,"%ssave",sv_root);SvEntry *e,*o;const int n=sv_list(SV_LIVE,&e),m=n<0?-1:sv_list(to,&o);int ok=n>=0&&m>=0,left=0;
    if(ok){
        for(int i=0;i<n;i++)if(e[i].dir){
            if(!sv_whole(SV_LIVE,e[i].name))left++;
            else if(sv_folder(SV_LIVE,to,e[i].name))sv_copied++;else ok=0;
        }
        for(int i=0;i<m;i++)if(o[i].dir){int in=0;for(int k=0;k<n;k++)in|=e[k].dir&&!strcasecmp(e[k].name,o[i].name);if(!in){sv_drop(to,o[i].name);sv_gone++;}}
        free(o);
    }
    free(e);sceIoSync("ux0:",0);if(!ok)sv_fail++;
    if(ok&&!left){SV_STEP("mark");sceIoRemove(SV_MARK);sceIoSync("ux0:",0);sv_busy=0;}
    trace("save copy: %s, saves copied=%u deleted=%u unfinished=%d failed=%u",ok?"done":"NOT complete",sv_copied,sv_gone,left,sv_fail);
}
/* Name of the save a path belongs to; 0 for everything else (the title's own two files, the folders above). */
static int sv_save_of(const char *path,char *name){
    const size_t l=sizeof SV_LIVE-1;if(strncmp(path,SV_LIVE,l)||path[l]!='/')return 0;
    const char *r=path+l+1,*s=strchr(r,'/');const size_t n=s?(size_t)(s-r):strlen(r);if(!n||n>=64||(!s&&strchr(r,'.')))return 0;
    memcpy(name,r,n);name[n]=0;return 1;
}
static void sv_touch(const char *path,int writes){ /* before a save is changed */
    char name[64];if(!*sv_root||!sv_save_of(path,name))return;
    sv_last=sceKernelGetProcessTimeWide();if(!sv_busy||writes)sv_mark(writes?path:"-");
    sv_busy=1;
}
static void *sv_later(void *p){                    /* a save was deleted: 2 s after the last change the copy goes too, unless a new one is being written in its place */
    for(;;){
        sceKernelDelayThread(500000);pthread_mutex_lock(&file_lock);
        int open=0;for(int i=1;i<128;i++)open|=handles[i].entry==&host_entry&&handles[i].fd>=0&&handles[i].dirty;
        const int due=sv_busy&&!open&&sceKernelGetProcessTimeWide()-sv_last>=2000000;if(due)sv_sync();
        const int end=due||!sv_busy;if(end)sv_thread=0;
        pthread_mutex_unlock(&file_lock);if(end)return p;
    }
}
static void *sv_sync1(void *p){sv_sync();return p;}
static void sv_own_thread(void *(*what)(void*)){   /* and wait for it */
    pthread_attr_t a;pthread_t t;pthread_attr_init(&a);pthread_attr_setstacksize(&a,256*1024);
    if(pthread_create(&t,&a,what,NULL))what(NULL);else pthread_join(t,NULL);
    pthread_attr_destroy(&a);
}
static void sv_closed(const char *path,int deleted){   /* after a change */
    char name[64];if(!*sv_root||!sv_save_of(path,name))return;
    sv_last=sceKernelGetProcessTimeWide();
    if(!deleted){sv_mark("-");if(sv_whole(SV_LIVE,name))sv_own_thread(sv_sync1);return;}
    if(!sv_thread){pthread_attr_t a;pthread_t t;pthread_attr_init(&a);pthread_attr_setstacksize(&a,256*1024);sv_thread=1;if(pthread_create(&t,&a,sv_later,NULL))sv_thread=0;else pthread_detach(t);pthread_attr_destroy(&a);}
}
static int sv_try(const char *root){               /* can files be written, read and deleted there? */
    char p[100],q[120],in[8]={0};snprintf(p,sizeof p,"%ssave",root);snprintf(q,sizeof q,"%s/test",p);int d=0,e=0;
    if(!is_there(p,&d))e=sceIoMkdir(p,0777);
    const int f=sceIoOpen(q,SCE_O_WRONLY|SCE_O_CREAT|SCE_O_TRUNC,0777),w=f<0?f:sceIoWrite(f,"OTsave1",8);if(f>=0)sceIoClose(f);
    const int g=sceIoOpen(q,SCE_O_RDONLY,0),r=g<0?g:sceIoRead(g,in,8);if(g>=0)sceIoClose(g);
    const int k=sceIoRemove(q),ok=w==8&&r==8&&!memcmp(in,"OTsave1",8)&&k>=0;
    trace("save copy: %s mkdir %x write %x read %x delete %x: %s",root,e,w,r,k,ok?"usable":"no");return ok;
}
static int sv_try_api(void){
    SceAppUtilInitParam ip;SceAppUtilBootParam bp;memset(&ip,0,sizeof ip);memset(&bp,0,sizeof bp);const int r=sceAppUtilInit(&ip,&bp);
    for(sv_api=1;sv_api<=4;sv_api++){
        char in[8]={0};int d,e=0;if(!is_there("savedata0:save",&d))e=sv_put("savedata0:save",NULL,0,1);
        const int w=sv_put("savedata0:save/test","OTsave2",8,0),g=sceIoOpen("savedata0:save/test",SCE_O_RDONLY,0),n=g<0?g:sceIoRead(g,in,8);if(g>=0)sceIoClose(g);
        const int k=sv_del("savedata0:save/test"),left=is_there("savedata0:save/test",&d),ok=w>=0&&n==8&&!memcmp(in,"OTsave2",8)&&k>=0&&!left;
        trace("save copy: system function, way %d: init %x mkdir %x write %x read %x delete %x left %d: %s",sv_api,r,e,w,n,k,left,ok?"usable":"no");if(ok)return 1;
    }
    sv_api=0;return 0;
}
static void sv_start1(void){
    char id[32]={0},raw[64];const int r=sceAppMgrAppParamGetString(0,12,id,sizeof id);id[31]=0;
    if(r<0||strlen(id)!=9){trace("save copy: no app ID %x",r);id[0]=0;}
    snprintf(raw,sizeof raw,"ux0:user/00/savedata/%s",id);
    if(sv_try_api()||sv_try("savedata0:"))strcpy(sv_root,"savedata0:");
    else if(*id){int d;if(!is_there(raw,&d))sceIoMkdir(raw,0777);strcat(raw,"/");if(sv_try(raw))strcpy(sv_root,raw);}
    if(!*sv_root){trace("save copy: no place for it, saves are kept in " SAVE_DIR " only");return;}
    int d;const int was=is_there(SV_MARK,&d);
    if(was){const int f=sceIoOpen(SV_MARK,SCE_O_RDONLY,0);if(f>=0){const int n=sceIoRead(f,sv_bad,sizeof sv_bad-1);sv_bad[n>0?n:0]=0;sceIoClose(f);}}
    char from[100];snprintf(from,sizeof from,"%ssave",sv_root);SvEntry *e,*o;const int n=sv_list(SV_LIVE,&e),m=sv_list(from,&o);int here=0,stuck=0;
    for(int i=0;i<n;i++)here+=e[i].dir;
    /* The save that was being written comes first: from here on the mark names the one being put back. */
    if(n>=0)for(int pass=0;pass<2;pass++)for(int i=0;i<m;i++)if(o[i].dir){
        const size_t l=strlen(o[i].name);const int bad=!strncmp(sv_bad,SV_LIVE "/",sizeof SV_LIVE)&&!strncmp(sv_bad+sizeof SV_LIVE,o[i].name,l)&&sv_bad[sizeof SV_LIVE+l]=='/';if(!pass&&!bad)continue;
        int in=0;for(int k=0;k<n;k++)in|=e[k].dir&&!strcasecmp(e[k].name,o[i].name);
        if((was||!here||in)&&!sv_whole(SV_LIVE,o[i].name)&&sv_whole(from,o[i].name)){
            char p[200];snprintf(p,sizeof p,SV_LIVE "/%s/",o[i].name);if(!bad)sv_mark(p);sv_busy=1;   /* a mark that names it already stays: rewriting it could be cut off too */
            
            if(!sv_folder(from,SV_LIVE,o[i].name)){sv_fail++;strcpy(sv_bad,p);stuck=pass=2;break;}
            sv_back++;SV_STEP("mark");sv_mark("-");if(bad)sv_bad[0]=0;
        }
    }
    free(e);free(o);trace("save copy: %s, saves here=%d there=%d%s, put back=%u",sv_root,here,m,was?", the last change was cut off":"",sv_back);
    if(!stuck)sv_bad[0]=0;                         /* no older version of it to protect: a save like the others */
    if(n>=0&&m>=0){sv_busy=1;sv_sync();}
    sv_bad[0]=0;
}
static void *sv_start2(void *p){sv_start1();return p;}
static void sv_start(void){sv_own_thread(sv_start2);}
