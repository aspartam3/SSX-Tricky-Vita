/* Save games. U: (UDATA) and T: (TDATA) of the Xbox hard disk are folders in ux0:/data/SSXTricky/save; nothing outside of that folder can be reached. */
#include <psp2/io/fcntl.h>
#include <psp2/io/stat.h>
#include <psp2/io/dirent.h>
#include <psp2/io/devctl.h>
#define SAVE_DIR DATA_DIR "save"
#define NOPATH 0xc000003au
#define DISKFULL 0xc000007fu
#define DENIED 0xc0000022u
static const Entry host_entry={.key="save"};
static U save_told;
#define ST(...) do{if(save_told++<400)trace(__VA_ARGS__);}while(0)
static int wild(const char *p,const char *s){
    for(;*p;p++,s++){
        if(*p=='*'){while(*p=='*')p++;if(!*p)return 1;for(;*s;s++)if(wild(p,s))return 1;return 0;}
        if(!*s||(*p!='?'&&tolower((B)*p)!=tolower((B)*s)))return 0;
    }
    return !*s;
}
static Q file_time(const SceDateTime *d){         /* 100 ns since 1601 */
    int y=d->year,m=d->month;if(y<1970||m<1||m>12)return 125911584000000000ULL;   /* unknown: 2000-01-01 */
    y-=m<=2;const int era=y/400,yo=y-era*400,doy=(153*(m+(m>2?-3:9))+2)/5+d->day-1,doe=yo*365+yo/4-yo/100+doy;
    const Q days=(Q)(era*146097+doe-719468+134774);
    return ((days*86400+d->hour*3600+d->minute*60+d->second)*1000000+d->microsecond)*10;
}
/* Name of the file on the memory card: 1 = belongs to the save folder, 0 = does not, -1 = not allowed. */
static int host_path(U attr,char *out,U cap){
    if(!attr)return 0;
    const U str=R(attr+4);if(!str)return 0;
    const U len=MEM16(str),base=R(str+4);if(!base||!len||len>250)return 0;
    char raw[256];for(U i=0;i<len;i++){B c=M(base+i);raw[i]=c=='\\'?'/':c;}raw[len]=0;
    const char *p=raw;const U root=R(attr)-FILETAG;U n;
    if(root<128&&handles[root].entry==&host_entry)n=snprintf(out,cap,"%s",handles[root].path);
    else{
        static const char part[]="device/harddisk0/partition1/";
        if(!strncmp(p,"/??/",4))p+=4;
        while(*p=='/')p++;
        if((tolower((B)*p)=='u'||tolower((B)*p)=='t')&&p[1]==':'){n=snprintf(out,cap,SAVE_DIR "/%cdata/45410004",tolower((B)*p));p+=2;}
        else if(!strncasecmp(p,part,sizeof part-1)&&(!strncasecmp(p+sizeof part-1,"udata",5)||!strncasecmp(p+sizeof part-1,"tdata",5))&&(p[sizeof part+4]=='/'||!p[sizeof part+4])){
            p+=sizeof part-1;n=snprintf(out,cap,SAVE_DIR "/%cdata",tolower((B)*p));p+=5;
        }else return 0;
    }
    while(*p){
        while(*p=='/')p++;
        if(!*p)break;
        const char *e=p;while(*e&&*e!='/'){if((B)*e<32||(B)*e>126||strchr(":*?\"<>|",*e))return -1;e++;}
        if((e-p==1&&p[0]=='.')||(e-p==2&&p[0]=='.'&&p[1]=='.')||n+2+(U)(e-p)>cap)return -1;
        out[n++]='/';memcpy(out+n,p,e-p);n+=e-p;out[n]=0;p=e;
    }
    return 1;
}
static int is_there(const char *path,int *dir){SceIoStat st;memset(&st,0,sizeof st);if(sceIoGetstat(path,&st)<0)return 0;*dir=!!SCE_S_ISDIR(st.st_mode);return 1;}
static U parent_missing(const char *path){char up[200];snprintf(up,sizeof up,"%s",path);char *s=strrchr(up,'/');int d=0;if(s)*s=0;return !is_there(up,&d)||!d;}
static U io_error(int e){return (U)e==0x8001001cu?DISKFULL:0xc0000185u;}
#include "save2.inc"
static U host_open(U n,U *a,const char *path){
    const U opts=n==190?a[8]:a[5],mode=n==190?a[7]:1,io=a[3];int dir=0,fd=-1;const int there=is_there(path,&dir);U rc=0;
    if(!there&&(mode==1||mode==4))rc=parent_missing(path)?NOPATH:NOTFOUND;
    else if(there&&mode==2)rc=0xc0000035u;
    else if(opts&1){
        if(there&&!dir)rc=0xc0000103u;
        else if(!there){sv_touch(path,0);const int e=sceIoMkdir(path,0777);if(e<0)rc=parent_missing(path)?NOPATH:io_error(e);dir=1;}
    }else if(dir){if((opts&0x40)||mode!=1)if((opts&0x40)||mode!=3)rc=0xc00000bau;}
    else{
        const int fresh=!there||mode==0||mode>=4;
        if(fresh)sv_touch(path,1);
        fd=sceIoOpen(path,SCE_O_RDWR|(fresh?SCE_O_CREAT|SCE_O_TRUNC:0),0777);
        if(fd<0&&!fresh)fd=sceIoOpen(path,SCE_O_RDONLY,0);
        if(fd<0)rc=parent_missing(path)?NOPATH:io_error(fd);
    }
    const char *tail=path+sizeof SAVE_DIR;
    if(rc||mode!=1||!dir)ST("save: open %s mode=%u options=%x %s -> %x",tail,mode,opts,there?"exists":"new",rc);
    if(rc)return io_complete(io,rc,0);
    for(int i=1;i<128;i++)if(!handles[i].entry){
        OpenFile *f=handles+i;*f=(OpenFile){.entry=&host_entry,.fd=fd,.dir=dir,.dirty=!there||mode==0||mode>=4};snprintf(f->path,sizeof f->path,"%s",path);
        W(a[0],FILETAG+i);return io_complete(io,0,!there?2:mode==0?0:mode>=4?3:1);
    }
    if(fd>=0)sceIoClose(fd);
    return io_complete(io,BADMEM,0);
}
static int host_list(OpenFile *f,U pattern){
    char want[64]="*";const U n=pattern?MEM16(pattern):0;if(n&&n<sizeof want&&R(pattern+4)){memcpy(want,PTR(R(pattern+4)),n);want[n]=0;if(!strcmp(want,"*.*"))strcpy(want,"*");}
    free(f->list);f->list=NULL;f->found=f->at=0;
    const SceUID d=sceIoDopen(f->path);if(d<0)return 0;
    SceIoDirent e;
    for(;;){
        memset(&e,0,sizeof e);if(sceIoDread(d,&e)<=0)break;
        const size_t l=strlen(e.d_name);if(!l||l>=64||!strcmp(e.d_name,".")||!strcmp(e.d_name,"..")||!wild(want,e.d_name))continue;
        Found *b=realloc(f->list,(f->found+1)*sizeof *b);if(!b)break;
        f->list=b;b+=f->found++;strcpy(b->name,e.d_name);b->dir=!!SCE_S_ISDIR(e.d_stat.st_mode);b->size=b->dir?0:(U)e.d_stat.st_size;
        b->made=file_time(&e.d_stat.st_ctime);b->used=file_time(&e.d_stat.st_atime);b->changed=file_time(&e.d_stat.st_mtime);
    }
    sceIoDclose(d);ST("save: list %s %s: %u",f->path+sizeof SAVE_DIR-1,want,f->found);return 1;
}
static U host_io(U n,U *a,OpenFile *f){
    if(n==187){
        if(f->fd>=0){if(f->dirty)sceIoSyncByFd(f->fd,0);sceIoClose(f->fd);f->fd=-1;}
        if(f->del){sv_touch(f->path,1);const int e=f->dir?sceIoRmdir(f->path):sceIoRemove(f->path);f->dirty=1;ST("save: delete %s -> %x",f->path+sizeof SAVE_DIR,e);}
        if(f->dirty){sceIoSync("ux0:",0);if(f->del||!f->dir)sv_closed(f->path,f->del);}
        free(f->list);*f=(OpenFile){0};return 0;
    }
    if(n==198){if(f->fd>=0)sceIoSyncByFd(f->fd,0);return io_complete(a[1],0,0);}
    if(n==207){
        if(!f->dir||!a[5]||a[6]<0x48)return io_complete(a[4],BADARG,0);
        const int first=!f->list||(a[9]&0xff);
        if(first&&!host_list(f,a[8]))return io_complete(a[4],NOPATH,0);
        if(f->at>=f->found){const int none=first&&!f->found;return io_complete(a[4],none?0xc000000fu:NOMORE,0);}
        const Found *e=f->list+f->at++;const U to=a[5],l=strlen(e->name);if(0x40+l>a[6])return io_complete(a[4],0x80000005u,0);
        memset(PTR(to),0,0x40);MEM64(to+8)=e->made;MEM64(to+16)=e->used;MEM64(to+24)=MEM64(to+32)=e->changed;R(to+40)=e->size;R(to+48)=(e->size+16383)&~16383u;
        R(to+56)=e->dir?0x10:0x80;R(to+60)=l;memcpy(PTR(to+64),e->name,l);return io_complete(a[4],0,64+l);
    }
    if(n==219||n==236){
        U rc=0,done=0;
        if(f->fd<0)rc=0xc0000010u;
        else if(!a[5]||a[6]>0x04000000u||(Q)xbox_resolve_uncached_alias(a[5])+a[6]>0x04c00000u)rc=BADARG;
        else{
            const U at=a[7]?R(a[7]):0xfffffffeu;
            if(at==0xffffffffu&&n==236)f->cursor=(U)sceIoLseek(f->fd,0,SCE_SEEK_END);else if(at!=0xfffffffeu)f->cursor=at;
            sceIoLseek(f->fd,f->cursor,SCE_SEEK_SET);if(n==236){if(!f->dirty)sv_touch(f->path,1);f->dirty=1;}
            while(done<a[6]){
                const int g=n==236?sceIoWrite(f->fd,(B*)PTR(a[5])+done,a[6]-done):sceIoRead(f->fd,(B*)PTR(a[5])+done,a[6]-done);
                if(g<0){rc=io_error(g);break;}
                if(!g)break;
                done+=g;
            }
            f->cursor+=done;
            if(!rc&&a[6]&&!done)rc=n==236?DISKFULL:XEOS;
            if(!rc&&n==236&&done<a[6])rc=DISKFULL;
        }
        if(rc&&rc!=XEOS)trace("save: %s %s size %u done %u -> %x",n==236?"write":"read",f->path+sizeof SAVE_DIR,a[6],done,rc);
        else ST("save: %s %s size %u done %u",n==236?"write":"read",f->path+sizeof SAVE_DIR,a[6],done);
        io_complete(a[4],rc,done);if(a[1])signal_guest(a[1]);
        return rc;
    }
    const U info=a[2],sz=a[3],cls=a[4];
    if(n==218&&info&&cls==3&&sz>=24){
        SceIoDevInfo d;memset(&d,0,sizeof d);Q room=200000;
        if(sceIoDevctl("ux0:",0x3001,NULL,0,&d,sizeof d)>=0&&d.max_size>0&&(Q)d.free_size/16384<room)room=(Q)d.free_size/16384;
        MEM64(info)=262144;MEM64(info+8)=room;R(info+16)=32;R(info+20)=512;return io_complete(a[1],0,24);
    }
    if(n==218&&info&&cls==4&&sz>=8){R(info)=7;R(info+4)=42;return io_complete(a[1],0,8);}
    if(n==226&&info){
        if(cls==14&&sz>=8){f->cursor=R(info);return io_complete(a[1],0,0);}
        if(cls==4)return io_complete(a[1],0,0);
        if(cls==13){
            const int del=M(info)!=0;
            if(del&&f->dir){host_list(f,0);const U left=f->found;free(f->list);f->list=NULL;if(left)return io_complete(a[1],0xc0000101u,0);}
            f->del=del;return io_complete(a[1],0,0);
        }
    }
    if(n==211&&info&&sz<=4096){
        memset(PTR(info),0,sz);
        if(cls==14&&sz>=8){R(info)=f->cursor;return io_complete(a[1],0,8);}
        SceIoStat st;memset(&st,0,sizeof st);sceIoGetstat(f->path,&st);const U size=f->fd>=0?(U)sceIoLseek(f->fd,0,SCE_SEEK_END):0,attr=f->dir?0x10:0x80;
        if(cls==5&&sz>=24){R(info)=(size+16383)&~16383u;R(info+8)=size;R(info+16)=1;M(info+20)=f->del;M(info+21)=f->dir;return io_complete(a[1],0,24);}
        if((cls==4&&sz>=40)||(cls==34&&sz>=56)){
            MEM64(info)=file_time(&st.st_ctime);MEM64(info+8)=file_time(&st.st_atime);MEM64(info+16)=MEM64(info+24)=file_time(&st.st_mtime);
            if(cls==4){R(info+32)=attr;return io_complete(a[1],0,40);}
            R(info+32)=(size+16383)&~16383u;R(info+40)=size;R(info+48)=attr;return io_complete(a[1],0,56);
        }
    }
    trace("save: service %u class %u size %u not supported",n,cls,sz);return io_complete(a[1],BADFUNC,0);
}
static void save_folders(void){
    static const char *const d[]={SAVE_DIR,SAVE_DIR "/udata",SAVE_DIR "/udata/45410004",SAVE_DIR "/tdata",SAVE_DIR "/tdata/45410004"};int e=0,dir=0;
    for(U i=0;i<5;i++)if(!is_there(d[i],&dir))e=sceIoMkdir(d[i],0777);
    trace("save folder %s %s %x",SAVE_DIR,is_there(d[2],&dir)&&dir?"ready":"NOT usable",e);
    sv_start();
}
