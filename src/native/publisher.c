#include <jni.h>
#include <fcntl.h>
#include <time.h>
#include <unistd.h>
#include <sys/mman.h>
#include "padlink.h"

JNIEXPORT jlong JNICALL Java_io_github_dmc5byog_player_Pad_open(JNIEnv *env,jclass cls,jstring name) {
    const char *path=(*env)->GetStringUTFChars(env,name,NULL);
    if(!path) return 0;
    int fd=open(path,O_CREAT|O_EXCL|O_RDWR|O_CLOEXEC|O_NOFOLLOW,0600);
    (*env)->ReleaseStringUTFChars(env,name,path);
    if(fd<0) return 0;
    void *mem=MAP_FAILED;
    if(ftruncate(fd,PAD_SIZE)==0) mem=mmap(NULL,PAD_SIZE,PROT_READ|PROT_WRITE,MAP_SHARED,fd,0);
    close(fd);
    if(mem==MAP_FAILED) return 0;
    ((PadPage *)mem)->magic=PAD_MAGIC;
    return (jlong)(uintptr_t)mem;
}

JNIEXPORT void JNICALL Java_io_github_dmc5byog_player_Pad_write(JNIEnv *env,jclass cls,jlong handle,jboolean reset,jlong time,
        jint buttons,jint lt,jint rt,jint lx,jint ly,jint rx,jint ry) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC,&t);
    uint32_t receipt=(uint32_t)((uint64_t)t.tv_sec*1000+t.tv_nsec/1000000);
    pad_write_at((PadPage *)(uintptr_t)handle,reset,(uint32_t)time,buttons,lt,rt,lx,ly,rx,ry,receipt);
}

JNIEXPORT void JNICALL Java_io_github_dmc5byog_player_Pad_close(JNIEnv *env,jclass cls,jlong handle) {
    munmap((void *)(uintptr_t)handle,PAD_SIZE);
}
