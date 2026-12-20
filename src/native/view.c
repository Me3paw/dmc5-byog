#include "ring.h"
#include <jni.h>
#include <android/native_window_jni.h>
#include <android/log.h>

typedef struct {
    int server;
    Link client;
    uint32_t count,missed;
    int64_t total,worst;
    uint32_t width,height;
    ANativeWindow *window;
} Display;

JNIEXPORT jlong JNICALL Java_io_github_dmc5byog_player_Player_create(JNIEnv *env,jclass cls,jobject surface,jstring name) {
    const char *path=(*env)->GetStringUTFChars(env,name,NULL);
    int s=endpoint(path,1);
    (*env)->ReleaseStringUTFChars(env,name,path);
    if(s<0) return 0;
    Display *v=calloc(1,sizeof(*v));
    if(!v) { close(s); return 0; }
    v->server=s;
    v->client.fd=-1;
    v->window=ANativeWindow_fromSurface(env,surface);
    if(!v->window) { close(s); free(v); return 0; }
    return (jlong)(uintptr_t)v;
}

JNIEXPORT jint JNICALL Java_io_github_dmc5byog_player_Player_draw(JNIEnv *env,jclass cls,jlong handle) {
    Display *v=(Display *)(uintptr_t)handle;
    if(!v->client.mem && incoming(v->server,&v->client)) return 0;
    uint32_t prev=v->client.number;
    Frame *frame=take_frame(&v->client);
    if(!frame) return 0;
    uint32_t w=frame->width,h=frame->height;
    v->missed+=frame->number-prev-1;
    ANativeWindow *win=v->window;
    if(v->width!=w || v->height!=h) {
        if(ANativeWindow_setBuffersGeometry(win,w,h,WINDOW_FORMAT_RGBA_8888)) goto failed;
        v->width=w;
        v->height=h;
        __android_log_print(ANDROID_LOG_INFO,"HOM25Live","buffer %ux%u",w,h);
    }
    ANativeWindow_Buffer buf;
    if(ANativeWindow_lock(win,&buf,NULL)) goto failed;
    int ok=buf.width==w && buf.height==h && buf.stride>=w && buf.format==WINDOW_FORMAT_RGBA_8888;
    if(ok) copy_pixels(buf.bits,buf.stride*4,frame->pixels,w*4,w*4,h);
    if(ANativeWindow_unlockAndPost(win) || !ok) goto failed;
    int64_t delay=monotonic_ns()-frame->ready;
    v->total+=delay;
    if(delay>v->worst) v->worst=delay;
    if(++v->count==1 || v->count%300==0) {
        __android_log_print(ANDROID_LOG_INFO,"HOM25Live","shared %u missed %u avg %lld us max %lld us",v->count,v->missed,(long long)(v->total/v->count/1000),(long long)(v->worst/1000));
    }
    return 1;
failed:
    drop_link(&v->client);
    return -1;
}

JNIEXPORT void JNICALL Java_io_github_dmc5byog_player_Player_release(JNIEnv *env,jclass cls,jlong handle) {
    Display *v=(Display *)(uintptr_t)handle;
    drop_link(&v->client);
    close(v->server);
    ANativeWindow_release(v->window);
    free(v);
}
