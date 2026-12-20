#pragma once
#include <errno.h>
#include <stdint.h>
#include <stddef.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <sys/un.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>
#include <poll.h>
#include <time.h>
#ifdef __ANDROID__
#include <android/sharedmem.h>
#endif

#define READY 4u
#define MAX_WIDTH 1920
#define MAX_HEIGHT 1080
typedef struct {
    uint32_t width,height,number;
    int64_t ready;
    _Alignas(64) uint8_t pixels[MAX_WIDTH*MAX_HEIGHT*4];
} Frame;
typedef struct {
    uint32_t middle;
    Frame slots[3];
} Ring;
typedef struct {
    Ring *mem;
    int fd;
    uint32_t index,number;
} Link;

static inline int64_t monotonic_ns(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC,&t);
    return (int64_t)t.tv_sec*1000000000+t.tv_nsec;
}

static inline void drop_link(Link *c) {
    if(c->mem) munmap(c->mem,sizeof(Ring));
    if(c->fd>=0) close(c->fd);
    *c=(Link){.fd=-1};
}

static inline int same_user(int fd) {
    struct ucred cred={0};
    socklen_t size=sizeof(cred);
    return getsockopt(fd,SOL_SOCKET,SO_PEERCRED,&cred,&size)==0 && size==sizeof(cred) && cred.uid==getuid();
}

static inline int endpoint(const char *path,int server) {
    struct sockaddr_un a={.sun_family=AF_UNIX};
    if(!path || path[0]!='/' || strlen(path)>=sizeof(a.sun_path)) return -1;
    strcpy(a.sun_path,path);
    int fd=socket(AF_UNIX,SOCK_STREAM|SOCK_CLOEXEC,0);
    if(fd<0) return -1;
    struct timeval tv={0,150000};
    setsockopt(fd,SOL_SOCKET,SO_SNDTIMEO,&tv,sizeof(tv));
    setsockopt(fd,SOL_SOCKET,SO_RCVTIMEO,&tv,sizeof(tv));
    if(server) {
        unlink(path);
        if(!bind(fd,(struct sockaddr *)&a,sizeof(a)) && !listen(fd,2)) return fd;
    } else if(!connect(fd,(struct sockaddr *)&a,sizeof(a)) && same_user(fd)) return fd;
    close(fd);
    return -1;
}

static inline int handoff(int fd,int out) {
    union { struct cmsghdr align; unsigned char bytes[CMSG_SPACE(sizeof(int))]; } ctrl={0};
    char marker='8';
    struct iovec iov={&marker,1};
    struct msghdr msg={.msg_iov=&iov,.msg_iovlen=1,.msg_control=ctrl.bytes,.msg_controllen=sizeof(ctrl.bytes)};
    struct cmsghdr *cm=CMSG_FIRSTHDR(&msg);
    if(out>=0) {
        cm->cmsg_len=CMSG_LEN(sizeof(int));
        cm->cmsg_level=SOL_SOCKET;
        cm->cmsg_type=SCM_RIGHTS;
        memcpy(CMSG_DATA(cm),&out,sizeof(out));
        return sendmsg(fd,&msg,MSG_NOSIGNAL)==1 ? 0 : -1;
    }
    if(recvmsg(fd,&msg,MSG_CMSG_CLOEXEC)!=1) return -1;
    cm=CMSG_FIRSTHDR(&msg);
    if(!cm || cm->cmsg_level!=SOL_SOCKET || cm->cmsg_type!=SCM_RIGHTS || cm->cmsg_len<CMSG_LEN(sizeof(int))) return -1;
    if(marker!='8' || (msg.msg_flags&MSG_CTRUNC) || cm->cmsg_len!=CMSG_LEN(sizeof(int))) {
        for(size_t pos=0;pos+sizeof(int)<=cm->cmsg_len-CMSG_LEN(0);pos+=sizeof(int)) {
            memcpy(&out,(unsigned char *)CMSG_DATA(cm)+pos,sizeof(out));
            close(out);
        }
        return -1;
    }
    memcpy(&out,CMSG_DATA(cm),sizeof(out));
    return out;
}

static inline int open_link(Link *c,int fd,int server) {
    if(fd<0) return -1;
    int shared=-1;
    if(server) {
#ifdef __ANDROID__
        shared=ASharedMemory_create("hom25",sizeof(Ring));
#else
        shared=memfd_create("hom25",MFD_CLOEXEC);
        if(shared>=0 && ftruncate(shared,sizeof(Ring))) goto fail;
#endif
    } else shared=handoff(fd,-1);
    if(shared<0) goto fail;
#ifdef __ANDROID__
    if(ASharedMemory_getSize(shared)!=sizeof(Ring)) goto fail;
#else
    struct stat info;
    if(fstat(shared,&info) || info.st_size!=sizeof(Ring)) goto fail;
#endif
    Ring *r=mmap(NULL,sizeof(Ring),PROT_READ|PROT_WRITE,MAP_SHARED,shared,0);
    if(r==MAP_FAILED) goto fail;
    if(server && handoff(fd,shared)) {
        munmap(r,sizeof(Ring));
        goto fail;
    }
    close(shared);
    *c=(Link){.fd=fd,.mem=r,.index=server ? 2 : 1};
    return 0;
fail:
    if(shared>=0) close(shared);
    close(fd);
    return -1;
}

static inline int incoming(int server,Link *c) {
    struct pollfd p={server,POLLIN,0};
    if(poll(&p,1,150)<=0) return -1;
    int fd=accept4(server,NULL,NULL,SOCK_CLOEXEC);
    if(fd<0) return -1;
    if(!same_user(fd)) { close(fd); return -1; }
    return open_link(c,fd,1);
}

static inline void copy_pixels(uint8_t *dst,size_t pitch,const uint8_t *src,size_t row,size_t line,int h) {
    if(pitch==line && row==line) memcpy(dst,src,line*h);
    else for(int y=0;y<h;y++) memcpy(dst+pitch*y,src+row*y,line);
}

static inline int post_frame(const char *path,Link *c,int w,int h,int row,const uint8_t *pixels,size_t len) {
    if(!pixels || w<1 || h<1 || w>MAX_WIDTH || h>MAX_HEIGHT || row<w*4 || len<(size_t)row*(h-1)+w*4) return -1;
    if(!c->mem && open_link(c,endpoint(path,0),0)) return -1;
    Frame *slot=&c->mem->slots[c->index];
    copy_pixels(slot->pixels,w*4,pixels,row,w*4,h);
    slot->width=w;
    slot->height=h;
    slot->number=++c->number;
    slot->ready=monotonic_ns();
    uint32_t old=__atomic_exchange_n(&c->mem->middle,c->index|READY,__ATOMIC_ACQ_REL);
    c->index=old&3u;
    ssize_t rc;
    do rc=send(c->fd,"F",1,MSG_DONTWAIT|MSG_NOSIGNAL); while(rc<0 && errno==EINTR);
    if(c->index==3 || (rc!=1 && errno!=EAGAIN && errno!=EWOULDBLOCK)) {
        drop_link(c);
        return -1;
    }
    return !!(old&READY);
}

static inline Frame *take_frame(Link *c) {
    struct pollfd p={c->fd,POLLIN,0};
    int rc=poll(&p,1,150);
    if(rc<0 && errno==EINTR) return NULL;
    char wake[256];
    if(rc<0 || (rc>0 && recv(c->fd,wake,sizeof(wake),MSG_DONTWAIT)<=0)) {
        drop_link(c);
        return NULL;
    }
    if(!(__atomic_load_n(&c->mem->middle,__ATOMIC_ACQUIRE)&READY)) return NULL;
    c->index=__atomic_exchange_n(&c->mem->middle,c->index,__ATOMIC_ACQ_REL)&3u;
    if(c->index==3) { drop_link(c); return NULL; }
    Frame *frame=&c->mem->slots[c->index];
    if(!frame->width || frame->width>MAX_WIDTH || !frame->height || frame->height>MAX_HEIGHT) {
        drop_link(c);
        return NULL;
    }
    c->number=frame->number;
    return frame;
}
