#define VK_USE_PLATFORM_ANDROID_KHR 1
#define VK_NO_PROTOTYPES 1
#include <vulkan/vulkan.h>
#include <android/native_window.h>
#include <android/hardware_buffer.h>
#include <media/NdkImageReader.h>
#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdint.h>
#include <time.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

static PFN_vkGetInstanceProcAddr real_i;
static PFN_vkGetDeviceProcAddr real_d;
static PFN_vkQueuePresentKHR present;
static PFN_vkCreateSwapchainKHR makechain;
static int events = -1;
static char folder[512], shot[560], request[560];
#include "turnip.h"
static int width, height;
static unsigned frames, presented;

static long long now(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return t.tv_sec * 1000000000LL + t.tv_nsec;
}

#include "gpu.h"
#include "hints.h"

__attribute__((constructor)) static void init(void) {
    void *v = open_turnip();
    if (!v) { fprintf(stderr, "HOM25 vulkan loader %s\n",dlerror()); return; }
    real_i = (PFN_vkGetInstanceProcAddr)dlsym(v,"vkGetInstanceProcAddr");
    real_d = (PFN_vkGetDeviceProcAddr)dlsym(v,"vkGetDeviceProcAddr");
    width = atoi(getenv("HOM25_WIDTH") ?: "960");
    height = atoi(getenv("HOM25_HEIGHT") ?: "544");
    snprintf(folder,sizeof(folder),"%s",getenv("HOM25_OUT") ?: ".");
    snprintf(shot,sizeof(shot),"%s/view.rgba",folder);
    snprintf(request,sizeof(request),"%s/capture",folder);
    fprintf(stderr,"HOM25 Android WSI init pid=%d size=%dx%d\n",getpid(),width,height);
}

static void receive(void *opaque, AImageReader *reader) {
    AImage *image = NULL;
    media_status_t s = AImageReader_acquireNextImage(reader,&image);
    if (s != AMEDIA_OK || !image) return;
    long long t=now();
    unsigned n=__atomic_add_fetch(&frames,1,__ATOMIC_RELAXED);
    int64_t timestamp=0;
    AImage_getTimestamp(image,&timestamp);
    int snap = !access(request,F_OK);
    dprintf(events,"F %u %lld %lld %d\n",n,t,(long long)timestamp,snap);
    if (snap) {
        unlink(request);
        int w=0,h=0,row=0,len=0;
        uint8_t *data=NULL;
        AImage_getWidth(image,&w);
        AImage_getHeight(image,&h);
        AImage_getPlaneRowStride(image,0,&row);
        int status=AImage_getPlaneData(image,0,&data,&len);
        dprintf(events,"C %u %d %d %d %d %d\n",n,w,h,row,len,status);
        if (!status && data && row>=4*w && len>=row*(h-1)+4*w) {
            char tmp[600];
            snprintf(tmp,sizeof(tmp),"%s.tmp",shot);
            FILE *fp=fopen(tmp,"wb");
            if (fp) {
                for (int y=0; y<h; ++y) fwrite(data+row*y,1,w*4,fp);
                if (!fclose(fp)) rename(tmp,shot);
            }
        }
    }
    live_frame(image);
    AImage_delete(image);
}

static VkResult VKAPI_CALL surface(VkInstance instance, const VkHeadlessSurfaceCreateInfoEXT *in, const VkAllocationCallbacks *alloc, VkSurfaceKHR *out) {
    AImageReader *reader=NULL;
    ANativeWindow *window=NULL;
    int rc=AImageReader_newWithUsage(width,height,AIMAGE_FORMAT_RGBA_8888,
        AHARDWAREBUFFER_USAGE_CPU_READ_RARELY|AHARDWAREBUFFER_USAGE_GPU_SAMPLED_IMAGE,4,&reader);
    if (!rc) rc=AImageReader_getWindow(reader,&window);
    AImageReader_ImageListener listener={NULL,receive};
    if (!rc) rc=AImageReader_setImageListener(reader,&listener);
    PFN_vkCreateAndroidSurfaceKHR create=(PFN_vkCreateAndroidSurfaceKHR)real_i(instance,"vkCreateAndroidSurfaceKHR");
    fprintf(stderr,"HOM25 WSI reader=%d window=%p android=%p\n",rc,window,create);
    if (rc || !create || !window) return VK_ERROR_INITIALIZATION_FAILED;
    VkAndroidSurfaceCreateInfoKHR info={.sType=VK_STRUCTURE_TYPE_ANDROID_SURFACE_CREATE_INFO_KHR,.window=window};
    VkResult result=create(instance,&info,alloc,out);
    if (events<0) {
        char file[560];
        snprintf(file,sizeof(file),"%s/frames.log",folder);
        events=open(file,O_WRONLY|O_CREAT|O_APPEND|O_CLOEXEC,0600);
    }
    fprintf(stderr,"HOM25 vkCreateAndroidSurfaceKHR=%d\n",result);
    return result;
}

static VkResult VKAPI_CALL swapchain(VkDevice dev,const VkSwapchainCreateInfoKHR *ci,const VkAllocationCallbacks *a,VkSwapchainKHR *out) {
    VkResult result=makechain(dev,ci,a,out);
    fprintf(stderr,"HOM25 vkCreateSwapchainKHR=%d size=%ux%u fmt=%u mode=%u usage=%x images=%u\n",
        result,ci->imageExtent.width,ci->imageExtent.height,ci->imageFormat,ci->presentMode,ci->imageUsage,ci->minImageCount);
    return result;
}

static VkResult VKAPI_CALL queue(VkQueue q,const VkPresentInfoKHR *info) {
    long long t=now();
    VkResult result=present(q,info);
    long long returned=now();
    unsigned n=__atomic_add_fetch(&presented,1,__ATOMIC_RELAXED);
    dprintf(events,"P %u %lld %lld %d\n",n,t,returned,result);
    hint_present(t,returned,result==VK_SUCCESS || result==VK_SUBOPTIMAL_KHR);
    if (n==1 || n%30==0) gpu_tick();
    if (n<4 || n%600==0) fprintf(stderr,"HOM25 vkQueuePresentKHR=%d n=%u\n",result,n);
    return result;
}

static VkResult VKAPI_CALL enumerate(const char *layer, uint32_t *count, VkExtensionProperties *props) {
    PFN_vkEnumerateInstanceExtensionProperties fn=(PFN_vkEnumerateInstanceExtensionProperties)real_i(NULL,"vkEnumerateInstanceExtensionProperties");
    VkResult r=fn(layer,count,props);
    if (!layer && props && (r==VK_SUCCESS || r==VK_INCOMPLETE)) {
        for (uint32_t i=0;i<*count;i++) if (!strcmp(props[i].extensionName,VK_KHR_ANDROID_SURFACE_EXTENSION_NAME)) {
            strcpy(props[i].extensionName,VK_EXT_HEADLESS_SURFACE_EXTENSION_NAME);
            props[i].specVersion=VK_EXT_HEADLESS_SURFACE_SPEC_VERSION;
        }
    }
    return r;
}

static VkResult VKAPI_CALL create_instance(const VkInstanceCreateInfo *ci,const VkAllocationCallbacks *alloc,VkInstance *out) {
    VkInstanceCreateInfo info=*ci;
    if (ci->enabledExtensionCount>256) return VK_ERROR_INITIALIZATION_FAILED;
    const char *names[257];
    int found=0;
    for (unsigned i=0;i<ci->enabledExtensionCount;i++) {
        names[i]=ci->ppEnabledExtensionNames[i];
        if (!strcmp(names[i],VK_EXT_HEADLESS_SURFACE_EXTENSION_NAME)) names[i]=VK_KHR_ANDROID_SURFACE_EXTENSION_NAME;
        if (!strcmp(names[i],VK_KHR_ANDROID_SURFACE_EXTENSION_NAME)) found=1;
    }
    info.ppEnabledExtensionNames=names;
    PFN_vkCreateInstance fn=(PFN_vkCreateInstance)real_i(NULL,"vkCreateInstance");
    VkResult r=fn(&info,alloc,out);
    if (r==VK_SUCCESS && !verify_turnip(*out,alloc)) {
        *out=VK_NULL_HANDLE;
        return VK_ERROR_INCOMPATIBLE_DRIVER;
    }
    fprintf(stderr,"HOM25 vkCreateInstance=%d android=%d\n",r,found);
    return r;
}

VKAPI_ATTR PFN_vkVoidFunction VKAPI_CALL vkGetDeviceProcAddr(VkDevice dev,const char *name) {
    if (!real_d) return NULL;
    PFN_vkVoidFunction fn=real_d(dev,name);
    if (!fn) return NULL;
    if (!strcmp(name,"vkQueuePresentKHR")) {
        present=(PFN_vkQueuePresentKHR)fn;
        return (PFN_vkVoidFunction)queue;
    }
    if (!strcmp(name,"vkCreateSwapchainKHR")) {
        makechain=(PFN_vkCreateSwapchainKHR)fn;
        return (PFN_vkVoidFunction)swapchain;
    }
    return budget_proc(name,fn);
}

VKAPI_ATTR PFN_vkVoidFunction VKAPI_CALL vkGetInstanceProcAddr(VkInstance inst,const char *name) {
    if (!real_i) return NULL;
    if (!strcmp(name,"vkEnumerateInstanceExtensionProperties")) return (PFN_vkVoidFunction)enumerate;
    if (!strcmp(name,"vkCreateInstance")) return (PFN_vkVoidFunction)create_instance;
    if (!strcmp(name,"vkCreateHeadlessSurfaceEXT") && inst) return (PFN_vkVoidFunction)surface;
    if (!strcmp(name,"vkGetDeviceProcAddr") && inst) return (PFN_vkVoidFunction)vkGetDeviceProcAddr;
    return budget_proc(name,real_i(inst,name));
}
