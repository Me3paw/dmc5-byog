#include "ring.h"
#include <media/NdkImageReader.h>
#include <pthread.h>

static void live_frame(AImage *image) {
    static pthread_mutex_t guard=PTHREAD_MUTEX_INITIALIZER;
    static Link sender={.fd=-1};
    const char *path=getenv("HOM25_SCREEN");
    if(!path || pthread_mutex_trylock(&guard)) return;
    int w=0,h=0,row=0,len=0;
    uint8_t *data=NULL;
    if(!AImage_getWidth(image,&w) && !AImage_getHeight(image,&h) &&
       !AImage_getPlaneRowStride(image,0,&row) && !AImage_getPlaneData(image,0,&data,&len) && len>0)
        post_frame(path,&sender,w,h,row,data,len);
    pthread_mutex_unlock(&guard);
}
#include "wsi-impl.c"
