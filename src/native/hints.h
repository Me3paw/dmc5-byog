#pragma once
#include <android/performance_hint.h>
#include <android/log.h>
#include <dlfcn.h>
#include <pthread.h>
#include <stdint.h>
#include <unistd.h>

#define HINT_TARGET_NS 33333333LL
#define HINT_LOG(...) __android_log_print(ANDROID_LOG_INFO,"HOM25Budget",__VA_ARGS__)

static struct {
    APerformanceHintSession *session;
    int (*report)(APerformanceHintSession *,int64_t);
    void (*close)(APerformanceHintSession *);
    int tid;
    unsigned count;
    int64_t last;
} hints;
static pthread_mutex_t hint_lock=PTHREAD_MUTEX_INITIALIZER;

static void hint_open(void) {
    void *lib=dlopen("libandroid.so",RTLD_NOW|RTLD_LOCAL);
    if(!lib) return;
    APerformanceHintManager *(*manager)(void)=dlsym(lib,"APerformanceHint_getManager");
    APerformanceHintSession *(*create)(APerformanceHintManager *,const int32_t *,size_t,int64_t)=dlsym(lib,"APerformanceHint_createSession");
    hints.report=dlsym(lib,"APerformanceHint_reportActualWorkDuration");
    hints.close=dlsym(lib,"APerformanceHint_closeSession");
    if(!manager || !create || !hints.report || !hints.close) return;
    APerformanceHintManager *service=manager();
    if(!service) return;
    int32_t ids[2]={hints.tid,getpid()};
    size_t count=ids[0]==ids[1]?1:2;
    hints.session=create(service,ids,count,HINT_TARGET_NS);
    if(!hints.session && count==2) {
        count=1;
        hints.session=create(service,ids,count,HINT_TARGET_NS);
    }
    HINT_LOG("HINT session=%d pid=%d queue=%d threads=%zu target_ns=%lld",hints.session!=NULL,getpid(),hints.tid,count,HINT_TARGET_NS);
}

static void hint_present(int64_t start,int64_t end,int success) {
    pthread_mutex_lock(&hint_lock);
    int tid=gettid();
    if(!hints.tid && success) {
        hints.tid=tid;
        hint_open();
        if(!hints.session) HINT_LOG("HINT unavailable pid=%d",getpid());
    }
    if(hints.tid==tid && hints.session) {
        int64_t work=start-hints.last;
        if(hints.last && success && work>0 && work<=200000000LL) {
            int rc=hints.report(hints.session,work);
            ++hints.count;
            if(rc || hints.count==1 || hints.count%300==0)
                HINT_LOG("HINT report=%u work_ns=%lld rc=%d",hints.count,(long long)work,rc);
            if(rc) {
                hints.close(hints.session);
                hints.session=NULL;
            }
        }
        hints.last=success?end:0;
    }
    pthread_mutex_unlock(&hint_lock);
}

__attribute__((destructor)) static void hint_close(void) {
    pthread_mutex_lock(&hint_lock);
    if(hints.session) hints.close(hints.session);
    hints.session=NULL;
    pthread_mutex_unlock(&hint_lock);
}
