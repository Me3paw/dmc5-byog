#pragma once

#define MIB (1024ULL*1024ULL)
#define RSS_KIB (2560U*1024U)
#define HEADROOM_KIB (320U*1024U)
#define EMERGENCY_KIB (224U*1024U)
#define SWAP_RESERVE_KIB (256U*1024U)
#define START_KIB (1024U*1024U)
#define GPU_BYTES (1408*MIB)
#define GRACE_MS 3500
#define POLL_MS 100
#ifndef HOM25_OBSERVE
#define HOM25_OBSERVE 0
#endif

#include <stdio.h>
#include <stdarg.h>
#ifdef __ANDROID__
#include <android/log.h>
#endif

static inline void budget_print(int fd,const char *fmt,...) __attribute__((format(printf,2,3)));
static inline void budget_print(int fd,const char *fmt,...) {
    va_list args;
    va_start(args,fmt);
#ifdef __ANDROID__
    if(fd!=2) {
        va_list copy;
        va_copy(copy,args);
        __android_log_vprint(ANDROID_LOG_INFO,"HOM25Budget",fmt,copy);
        va_end(copy);
    }
#endif
    vdprintf(fd,fmt,args);
    va_end(args);
}
