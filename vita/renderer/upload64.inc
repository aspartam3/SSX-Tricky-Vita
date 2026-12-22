/* T64: the same order of blocks and texels as nat_blocks / nat_reorder of T8, but written to the (uncached) GPU memory in one go from front to back, 16 bytes at a time */
static B mo_x[256],mo_y[256];                                    /* i = ..x1y1x0y0 -> x, y */
static void mo_init(void){for(U i=0;i<256;i++){U x=0,y=0;for(U k=0;k<4;k++){x|=(i>>(2*k+1)&1)<<k;y|=(i>>(2*k)&1)<<k;}mo_x[i]=(B)x;mo_y[i]=(B)y;}}
static void nat_blocks(B *d,const B *s,U w,U h,U sz){            /* compressed blocks: row order on the Xbox */
    const U k=w<h?w:h,all=w*h,row=w*sz;
    if(k<2){for(U i=0;i<all;i++)memcpy(d+i*sz,s+i*sz,sz);return;}
    if(!mo_x[2])mo_init();
    for(U t=0;t*k*k<all;t++){const B *base=s+(w>h?t*k*sz:t*k*row);
        for(U i=0;i<k*k;i+=4){
            const U x=mo_x[i&255]|mo_x[i>>8&255]<<4|mo_x[i>>16]<<8,y=mo_y[i&255]|mo_y[i>>8&255]<<4|mo_y[i>>16]<<8;const B *p=base+y*row+x*sz,*q=p+row;
            if(sz==8){const uint8x16_t a=vld1q_u8(p),b=vld1q_u8(q);vst1q_u8(d,vcombine_u8(vget_low_u8(a),vget_low_u8(b)));vst1q_u8(d+16,vcombine_u8(vget_high_u8(a),vget_high_u8(b)));d+=32;}
            else{vst1q_u8(d,vld1q_u8(p));vst1q_u8(d+16,vld1q_u8(q));vst1q_u8(d+32,vld1q_u8(p+16));vst1q_u8(d+48,vld1q_u8(q+16));d+=64;}
        }}
}
static void nat_reorder(B *d,const B *s,U w,U h,U sz){            /* w x h texels of sz bytes: x and y change places in the number of a texel */
    const U k=w<h?w:h,all=w*h;
    if(k<4){for(U y=0;y<h;y++)for(U x=0;x<w;x++){const U t=w>h?x/k:y/k,a=x&(k-1),b=y&(k-1);memcpy(d+(t*k*k+(a<<1|b))*sz,s+(t*k*k+(b<<1|a))*sz,sz);}return;}
    for(U t=0;t*k*k<all;t++,s+=k*k*sz)for(U i=0;i<k*k/4;i+=4){                          /* 16 texels: groups of four, 0 2 1 3, and in each 0 2 1 3 */
        const U g=(i&0x55555555)<<1|(i>>1&0x55555555);const B *p=s+g*4*sz;
        if(sz==4){
            for(U j=0;j<4;j++,d+=16){const uint32x4_t v=vld1q_u32((const U*)(p+16*((j&1)<<1|j>>1)));const uint32x2x2_t z=vzip_u32(vget_low_u32(v),vget_high_u32(v));vst1q_u32((U*)d,vcombine_u32(z.val[0],z.val[1]));}
        }else if(sz==2){
            for(U j=0;j<4;j+=2,d+=16){const uint16x4_t a=vld1_u16((const uint16_t*)(p+8*(j>>1))),b=vld1_u16((const uint16_t*)(p+8*(2+(j>>1))));static const B f[8]={0,1,4,5,2,3,6,7};const uint8x8_t m=vld1_u8(f);
                vst1q_u8(d,vcombine_u8(vtbl1_u8(vreinterpret_u8_u16(a),m),vtbl1_u8(vreinterpret_u8_u16(b),m)));}
        }else for(U j=0;j<16;j++,d+=sz){const U o=(j&5)<<1|(j>>1&5);memcpy(d,p+o*sz,sz);}
    }
}
