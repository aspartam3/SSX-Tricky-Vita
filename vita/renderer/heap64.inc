/* T64: memory for textures and models that is never emptied in one go. Blocks lie in the order of their addresses; a request goes on from where the last one ended,
 * takes blocks whose owner has not been used for a while and leaves the others alone. So old things make room one by one, only as much as is needed. */
typedef struct {U at,len,next,last;I own;} HpBlk;                /* own: index of the owner, -1 given back but perhaps still read by the GPU until picture last+3, -2 free */
typedef struct {HpBlk *b;U n,cap,cur,spare,fresh,used,out,fail,rest;U (*age)(I own);void (*drop)(I own);} Heap64;
static void hp_reset(Heap64 *h){h->b[0]=(HpBlk){0,h->cap,0,0,-2};h->cur=0;h->spare=0;h->fresh=1;h->used=0;h->rest=0;}
static int hp_hot(Heap64 *h,const HpBlk *b,U keep){return b->own==-2?0:b->own==-1?serial-b->last<=3:serial-h->age(b->own)<=keep;}
static void hp_let(Heap64 *h,HpBlk *b){if(b->own==-2)return;if(b->own>=0){h->drop(b->own);h->out++;}h->used-=b->len;b->own=-2;}
static void hp_give(Heap64 *h,U i){HpBlk *b=&h->b[i];if(b->own>=0){b->last=h->age(b->own);b->own=-1;}}     /* the owner wants it no more */
static I hp_take(Heap64 *h,U n,I own,U keep,U look){             /* block number or -1. keep: pictures an owner may have been unused; look: blocks looked at at most */
    n=(n+63)&~63u;if(n>h->cap||(!h->spare&&h->fresh>=h->n))return -1;
    U c=h->cur;
    for(U seen=0;seen<look;seen++){
        HpBlk *b=&h->b[c];
        if(!hp_hot(h,b,keep)){
            hp_let(h,b);
            while(b->len<n){const U x=b->next;HpBlk *q=&h->b[x];if(!x||hp_hot(h,q,keep))break;     /* 0: the end, the first block again */
                hp_let(h,q);b->len+=q->len;b->next=q->next;q->next=h->spare;h->spare=x;seen++;}
            if(b->len>=n){
                if(b->len>n){U r=h->spare;if(r)h->spare=h->b[r].next;else r=h->fresh++;
                    h->b[r]=(HpBlk){b->at+n,b->len-n,b->next,0,-2};b->next=r;b->len=n;}
                b->own=own;h->used+=n;h->cur=b->next;return (I)c;
            }
        }
        c=b->next;
    }
    h->cur=c;h->fail++;return -1;
}
