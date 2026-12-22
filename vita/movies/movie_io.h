#include <psp2/io/fcntl.h>
#include <psp2/io/stat.h>
/* Single bounded clip. The demuxer cannot supply a different file path. */
static struct {
    pthread_mutex_t lock;
    const char *path;
    SceUID fd;
    uint64_t size;
    unsigned opens,reads,bytes,errors;
    _Atomic unsigned events,mask,last;
} mv_file={.lock=PTHREAD_MUTEX_INITIALIZER,.fd=-1};

static int mv_close(void *opaque) {
    (void)opaque;
    pthread_mutex_lock(&mv_file.lock);
    int rc=mv_file.fd>=0?sceIoClose(mv_file.fd):0;
    mv_file.fd=-1;
    pthread_mutex_unlock(&mv_file.lock);
    return rc;
}
static int mv_open(void *opaque,const char *requested) {
    (void)opaque;(void)requested;
    pthread_mutex_lock(&mv_file.lock);
    if(mv_file.fd>=0)sceIoClose(mv_file.fd);
    mv_file.fd=sceIoOpen(mv_file.path,SCE_O_RDONLY,0);
    mv_file.opens++;
    int rc=mv_file.fd>=0?0:mv_file.fd;
    if(rc<0)mv_file.errors++;
    pthread_mutex_unlock(&mv_file.lock);
    return rc;
}
static int mv_read(void *opaque,uint8_t *dst,uint64_t pos,uint32_t len) {
    (void)opaque;
    pthread_mutex_lock(&mv_file.lock);
    int rc=-1;
    if(mv_file.fd>=0 && dst && pos<=mv_file.size && len<=0x1000000u) {
        uint64_t remain=mv_file.size-pos;
        uint32_t want=remain<len?(uint32_t)remain:len,done=0;
        rc=0;
        while(done<want){
            int n=sceIoPread(mv_file.fd,dst+done,want-done,(SceOff)(pos+done));
            if(n<=0){rc=n<0?n:-1;break;}
            if((uint32_t)n>want-done){rc=-1;break;}
            done+=(U)n;
        }
        if(rc==0)rc=(int)done;
    }
    mv_file.reads++;if(rc<0)mv_file.errors++;else mv_file.bytes+=(U)rc;
    pthread_mutex_unlock(&mv_file.lock);
    return rc;
}
static uint64_t mv_size(void *opaque) {(void)opaque;return mv_file.size;}
static void mv_event(void *opaque,int32_t event,int32_t source,void *data) {
    (void)opaque;(void)source;(void)data;
    atomic_fetch_add_explicit(&mv_file.events,1,memory_order_relaxed);
    if(event>=0&&event<32)atomic_fetch_or_explicit(&mv_file.mask,1u<<event,memory_order_relaxed);
    atomic_store_explicit(&mv_file.last,(U)event,memory_order_relaxed);
}
static int mv_config(const char *path) {
    SceIoStat s={0};
    int rc=sceIoGetstat(path,&s);
    if(rc<0 || s.st_size<32 || s.st_size>64*1024*1024){
        trace("native movie stat failed rc=%08x bytes=%llu",rc,(unsigned long long)s.st_size);
        return 0;
    }
    mv_close(NULL);
    mv_file.path=path;mv_file.size=s.st_size;
    mv_file.opens=mv_file.reads=mv_file.errors=mv_file.bytes=0;
    atomic_store(&mv_file.events,0);atomic_store(&mv_file.mask,0);atomic_store(&mv_file.last,0);
    return 1;
}
static void mv_report(const char *reason,int active,uint64_t time,U ready,U bad){
    pthread_mutex_lock(&mv_file.lock);
    U opens=mv_file.opens,reads=mv_file.reads,bytes=mv_file.bytes,errors=mv_file.errors;
    pthread_mutex_unlock(&mv_file.lock);
    trace("native movie transport %s active=%d clock=%llu ready=%u bad_video=%u opens=%u reads=%u bytes=%u io_errors=%u events=%u mask=%08x last=%u",
        reason,active,(unsigned long long)time,ready,bad,opens,reads,bytes,errors,
        atomic_load(&mv_file.events),atomic_load(&mv_file.mask),atomic_load(&mv_file.last));
}
