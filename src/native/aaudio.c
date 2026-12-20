#include <aaudio/AAudio.h>
#include <alsa/pcm_external.h>
#include <stdatomic.h>
#include <android/log.h>
#include <math.h>
#define LOG(...) __android_log_print(ANDROID_LOG_INFO,"HOM27Audio",__VA_ARGS__)
typedef struct {
    snd_pcm_ioplug_t io;
    AAudioStream *stream;
    _Atomic uint64_t put,take,starved;
    uint32_t *ring;
    uint64_t capacity,next;
    unsigned quiet;
    snd_pcm_uframes_t boundary;
} Output;

static aaudio_data_callback_result_t deliver(AAudioStream *s,void *arg,void *out,int32_t frames){
    Output *a=arg;
    uint64_t r=atomic_load_explicit(&a->take,memory_order_relaxed);
    uint64_t n=atomic_load_explicit(&a->put,memory_order_acquire)-r;
    if(n>(uint64_t)frames)n=frames;
    uint64_t pos=r%a->capacity;
    uint64_t first=a->capacity-pos;
    if(first>n)first=n;
    memcpy(out,a->ring+pos,first*4);
    memcpy((uint32_t *)out+first,a->ring,(n-first)*4);
    if(a->quiet)for(uint64_t i=0;i<n*2;i++)((int16_t *)out)[i]/=16;
    if(n<(uint64_t)frames){
        memset((uint32_t *)out+n,0,(frames-n)*4);
        atomic_fetch_add(&a->starved,frames-n);
    }
    atomic_store_explicit(&a->take,r+n,memory_order_release);
    return AAUDIO_CALLBACK_RESULT_CONTINUE;
}

static int finish(snd_pcm_ioplug_t *io){
    Output *a=io->private_data;
    if(a->stream){
        AAudioStream_requestStop(a->stream);
        AAudioStream_close(a->stream);
        a->stream=NULL;
    }
    return 0;
}
static int prepare(snd_pcm_ioplug_t *io){
    Output *a=io->private_data;
    finish(io);
    free(a->ring);
    a->capacity=io->buffer_size;
    a->ring=calloc(a->capacity,4);
    if(!a->ring)return -ENOMEM;
    a->put=0;a->take=0;a->starved=0;a->next=1;
    AAudioStreamBuilder *builder=NULL;
    if(AAudio_createStreamBuilder(&builder)!=AAUDIO_OK)return -EIO;
    AAudioStreamBuilder_setDirection(builder,AAUDIO_DIRECTION_OUTPUT);
    AAudioStreamBuilder_setUsage(builder,AAUDIO_USAGE_GAME);
    AAudioStreamBuilder_setFormat(builder,AAUDIO_FORMAT_PCM_I16);
    AAudioStreamBuilder_setChannelCount(builder,2);
    AAudioStreamBuilder_setSampleRate(builder,48000);
    AAudioStreamBuilder_setSharingMode(builder,AAUDIO_SHARING_MODE_SHARED);
    AAudioStreamBuilder_setPerformanceMode(builder,AAUDIO_PERFORMANCE_MODE_LOW_LATENCY);
    AAudioStreamBuilder_setDataCallback(builder,deliver,a);
    aaudio_result_t rc=AAudioStreamBuilder_openStream(builder,&a->stream);
    AAudioStreamBuilder_delete(builder);
    LOG("open %d rate %u period %lu buffer %lu",rc,io->rate,io->period_size,io->buffer_size);
    return rc==AAUDIO_OK?0:-EIO;
}
static int start(snd_pcm_ioplug_t *io){
    Output *a=io->private_data;
    if(!a->stream && prepare(io)<0)return -EIO;
    int rc=AAudioStream_requestStart(a->stream);
    LOG("start %d device %d",rc,AAudioStream_getDeviceId(a->stream));
    return rc==AAUDIO_OK?0:-EIO;
}
static int params(snd_pcm_ioplug_t *io,snd_pcm_sw_params_t *p){
    Output *a=io->private_data;
    return snd_pcm_sw_params_get_boundary(p,&a->boundary);
}
static snd_pcm_sframes_t position(snd_pcm_ioplug_t *io){
    Output *a=io->private_data;
    if(a->stream && AAudioStream_getState(a->stream)==AAUDIO_STREAM_STATE_DISCONNECTED)return -EPIPE;
    return atomic_load(&a->take)%(a->boundary?a->boundary:io->buffer_size);
}
static snd_pcm_sframes_t transfer(snd_pcm_ioplug_t *io,const snd_pcm_channel_area_t *areas,snd_pcm_uframes_t offset,snd_pcm_uframes_t n){
    Output *a=io->private_data;
    int fp=io->format==SND_PCM_FORMAT_FLOAT_LE;
    if(!a->stream || areas[0].step!=(fp?64:32))return -EINVAL;
    uint64_t w=atomic_load_explicit(&a->put,memory_order_relaxed);
    uint64_t r=atomic_load_explicit(&a->take,memory_order_acquire);
    uint64_t space=a->capacity-(w-r);
    if(n>space)n=space;
    if(!n)return -EAGAIN;
    const char *data=(const char *)areas[0].addr+areas[0].first/8+offset*(fp?8:4);
    const int16_t *src=(const int16_t *)data;
    uint64_t at=w%a->capacity;
    uint64_t first=a->capacity-at;
    if(first>n)first=n;
    if(fp){
        const float *f=(const float *)data;
        int16_t *dst=(int16_t *)a->ring;
        for(unsigned j=0;j<n*2;j++){
            float x=f[j];
            dst[2*at+j-(j>=2*first?2*a->capacity:0)]=x>=1?32767:x<=-1?-32768:isfinite(x)?(int16_t)(x*32767):0;
        }
    }else{
        memcpy(a->ring+at,src,first*4);
        memcpy(a->ring,(const uint8_t *)src+first*4,(n-first)*4);
    }
    atomic_store_explicit(&a->put,w+n,memory_order_release);
    if(w+n>=a->next){
        int peak=0;
        int16_t *samples=(int16_t *)a->ring;
        for(unsigned i=0;i<n*2;i++){
            int sample=abs(samples[2*at+i-(i>=2*first?2*a->capacity:0)]);
            if(sample>peak)peak=sample;
        }
        LOG("written %llu played %llu peak %d missing %llu xruns %d device %d state %d",(unsigned long long)(w+n),(unsigned long long)r,peak,(unsigned long long)atomic_load(&a->starved),AAudioStream_getXRunCount(a->stream),AAudioStream_getDeviceId(a->stream),AAudioStream_getState(a->stream));
        a->next=w+n+48000;
    }
    return n;
}
static int release(snd_pcm_ioplug_t *io){
    Output *a=io->private_data;
    finish(io);
    free(a->ring);
    free(a);
    return 0;
}
static const snd_pcm_ioplug_callback_t callbacks={
    .start=start,.stop=finish,.sw_params=params,.pointer=position,.transfer=transfer,.close=release,.prepare=prepare,.hw_free=finish
};
SND_PCM_PLUGIN_DEFINE_FUNC(hom27){
    if(stream!=SND_PCM_STREAM_PLAYBACK)return -ENODEV;
    Output *a=calloc(1,sizeof(*a));
    if(!a)return -ENOMEM;
    a->quiet=getenv("H27_QUIET")!=NULL;
    snd_pcm_ioplug_t *io=&a->io;
    *io=(snd_pcm_ioplug_t){.version=SND_PCM_IOPLUG_VERSION,.name="Redmi game audio",.poll_fd=-1,.callback=&callbacks,.private_data=a,.flags=SND_PCM_IOPLUG_FLAG_MONOTONIC|SND_PCM_IOPLUG_FLAG_BOUNDARY_WA};
    int rc=snd_pcm_ioplug_create(io,name,stream,mode);
    if(rc<0){free(a);return rc;}
    unsigned access=SND_PCM_ACCESS_RW_INTERLEAVED,format[]={SND_PCM_FORMAT_FLOAT_LE,SND_PCM_FORMAT_S16_LE};
    if((rc=snd_pcm_ioplug_set_param_list(io,SND_PCM_IOPLUG_HW_ACCESS,1,&access))<0 ||
       (rc=snd_pcm_ioplug_set_param_list(io,SND_PCM_IOPLUG_HW_FORMAT,2,format))<0 ||
       (rc=snd_pcm_ioplug_set_param_minmax(io,SND_PCM_IOPLUG_HW_CHANNELS,2,2))<0 ||
       (rc=snd_pcm_ioplug_set_param_minmax(io,SND_PCM_IOPLUG_HW_RATE,48000,48000))<0 ||
       (rc=snd_pcm_ioplug_set_param_minmax(io,SND_PCM_IOPLUG_HW_PERIOD_BYTES,256,16384))<0 ||
       (rc=snd_pcm_ioplug_set_param_minmax(io,SND_PCM_IOPLUG_HW_BUFFER_BYTES,1024,131072))<0 ||
       (rc=snd_pcm_ioplug_set_param_minmax(io,SND_PCM_IOPLUG_HW_PERIODS,2,16))<0){
        snd_pcm_ioplug_delete(io);
        return rc;
    }
    *pcmp=io->pcm;
    return 0;
}
SND_PCM_PLUGIN_SYMBOL(hom27)
