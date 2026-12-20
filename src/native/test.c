#define _GNU_SOURCE
#include "ring.h"
#include <assert.h>
#include <stdio.h>
#include <sys/wait.h>

static void setup(Link *rx,Link *tx) {
    int sockets[2];
    assert(!socketpair(AF_UNIX,SOCK_STREAM|SOCK_CLOEXEC,0,sockets));
    assert(!open_link(rx,sockets[0],1));
    assert(!open_link(tx,sockets[1],0));
}
static void full_size(int w,int h) {
    Link rx,tx;
    setup(&rx,&tx);
    int stride=w*4+64;
    size_t size=(size_t)stride*(h-1)+w*4;
    uint8_t *src=malloc(size),*dst=calloc(1,size);
    assert(src && dst);
    for(size_t i=0;i<size;i++) src[i]=(uint8_t)(i*11);
    assert(post_frame(NULL,&tx,w,h,stride,src,size-1)<0);
    assert(post_frame(NULL,&tx,w,h,stride,src,size)==0);
    Frame *f=take_frame(&rx);
    assert(f && f->width==(unsigned)w && f->height==(unsigned)h && f->number==1);
    copy_pixels(dst,stride,f->pixels,w*4,w*4,h);
    for(int i=0;i<h;i++) {
        assert(!memcmp(src+i*stride,dst+i*stride,w*4));
        if(i+1<h) for(int j=w*4;j<stride;j++) assert(!dst[i*stride+j]);
    }
    memset(src,66,size);
    for(int i=0;i<5;i++) assert(post_frame(NULL,&tx,w,h,stride,src,size)==(i!=0));
    assert(f->number==1 && !memcmp(f->pixels,dst,w*4));
    f=take_frame(&rx);
    assert(f && f->number==6 && f->pixels[0]==66);
    drop_link(&rx);
    assert(post_frame(NULL,&tx,w,h,stride,src,size)<0);
    assert(!tx.mem && tx.fd==-1);
    free(src);
    free(dst);
    printf("PASS %d x %d stride %d, pinned read, discard stale, disconnect\n",w,h,stride);
}
int main(int argc,char **argv) {
    assert(argc==2);
    full_size(1030,748);
    full_size(960,544);
    full_size(1920,1080);
    int s=endpoint(argv[1],1);
    assert(s>=0);
    for(int test=0;test<2;test++) {
        pid_t pid=fork();
        assert(pid>=0);
        if(!pid) {
            close(s);
            Link tx={.fd=-1};
            uint32_t src[32*32];
            for(unsigned n=1;n<=30000;n++) {
                for(unsigned j=0;j<32*32;j++) src[j]=n^j;
                assert(post_frame(argv[1],&tx,32,32,128,(void *)src,sizeof(src))>=0);
            }
            drop_link(&tx);
            _exit(0);
        }
        Link rx={.fd=-1};
        assert(!incoming(s,&rx));
        unsigned last=0,count=0;
        if(!test) usleep(200000);
        while(rx.mem) {
            Frame *f=take_frame(&rx);
            if(!f) continue;
            assert(f->number>last);
            last=f->number;
            for(unsigned j=0;j<32*32;j++) {
                uint32_t v;
                memcpy(&v,f->pixels+j*4,4);
                assert(v==(last^j));
            }
            count++;
        }
        int status;
        assert(waitpid(pid,&status,0)==pid && WIFEXITED(status) && !WEXITSTATUS(status));
        assert(last==30000);
        printf("PASS cross-process trial %d received %u, last %u, no torn frames\n",test,count,last);
    }
    close(s);
    unlink(argv[1]);
    return 0;
}
