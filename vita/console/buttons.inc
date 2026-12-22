/* The Vita's buttons in place of the Xbox pad's: our pictures, layout numbers and button names (buttons.bin, make_buttons.py) are laid over the game's files as they are read. The data files on the card stay as they are, and nothing runs while a race is drawn. */
__asm__(".section .rodata\n.balign 4\n.global ot_buttons\not_buttons: .incbin \"buttons.bin\"\n.global ot_buttons_end\not_buttons_end: .byte 0\n.balign 4\n.previous\n");
extern const B ot_buttons[],ot_buttons_end[];
typedef struct {char name[48];U size,first,count;} BtnFile;
typedef struct {U at,length,data;} BtnSpan;
static const BtnFile *btn_file[8];static const Entry *btn_entry[8];static U btn_files;
static const BtnFile *btn_all(U *files,U *spans){U h[3];memcpy(h,ot_buttons,12);*files=h[1];*spans=h[2];return (const BtnFile*)(ot_buttons+12);}
static void buttons_find(void){
    U n,m;const BtnFile *f=btn_all(&n,&m);
    for(U i=0;i<n&&btn_files<8;i++){const Entry *e=lookup(f[i].name);
        if(e&&e->size==f[i].size){btn_entry[btn_files]=e;btn_file[btn_files++]=f+i;}else trace("buttons: %s is another version, left as it is",f[i].name);}
    trace("buttons: Vita pictures for %u of %u files",btn_files,n);
}
static void buttons_over(const Entry *entry,U from,B *dst,U length){
    for(U i=0;i<btn_files;i++)if(btn_entry[i]==entry){
        U n,m;const BtnFile *f=btn_all(&n,&m);const BtnSpan *s=(const BtnSpan*)(f+n)+btn_file[i]->first,*end=s+btn_file[i]->count;const B *data=(const B*)((const BtnSpan*)(f+n)+m);
        for(;s<end&&s->at<from+length;s++){
            U a=s->at,z=a+s->length;if(z<=from)continue;const B *d=data+s->data;
            if(a<from){d+=from-a;a=from;}if(z>from+length)z=from+length;memcpy(dst+(a-from),d,z-a);}
        return;
    }
}
