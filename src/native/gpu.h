#pragma once
#include "budget.h"

typedef struct {
    VkDevice dev;
    VkDeviceMemory handle;
    uint64_t size;
} Reservation;

static Reservation ledger[8192];
static pthread_mutex_t budget_lock=PTHREAD_MUTEX_INITIALIZER;
static uint64_t used_bytes,peak_bytes;
static unsigned denied,active_slots;
static int gpu_log=-1;
static pthread_mutex_t admission_lock=PTHREAD_MUTEX_INITIALIZER;

static unsigned long long read_available(void) {
    FILE *f=fopen("/proc/meminfo","re");
    if(!f) return 0;
    char line[160];
    unsigned long long value=0;
    while(fgets(line,sizeof line,f))
        if(sscanf(line,"MemAvailable: %llu",&value)==1) break;
    fclose(f);
    return value;
}

static int pace_request(uint64_t size,unsigned long long available,unsigned elapsed_ms) {
    unsigned long long kib=(size+1023)/1024;
    if(available>=HEADROOM_KIB+kib) return 1;
    if(elapsed_ms<500) return 0;
    return available>=EMERGENCY_KIB+kib?1:-1;
}

static int room_for(uint64_t size) {
    unsigned delay=0;
    unsigned long long available=read_available(),before=available;
    int decision;
    while(!(decision=pace_request(size,available,delay))) {
        usleep(25000);
        delay+=25;
        available=read_available();
    }
    if(delay) {
        pthread_mutex_lock(&budget_lock);
        if(gpu_log>=0)
            budget_print(gpu_log,"PACE %lld wait_ms=%u before=%llu after=%llu request=%llu allow=%d\n",
                now()/1000000,delay,before,available,(unsigned long long)size,decision>0);
        pthread_mutex_unlock(&budget_lock);
    }
    return decision>0;
}

static void gpu_report(const char *event,uint64_t request) {
    if(gpu_log<0) {
        const char *path=getenv("HOM25_LIMIT_LOG");
        if(path) gpu_log=open(path,O_WRONLY|O_APPEND|O_CLOEXEC|O_NOFOLLOW);
    }
    if(gpu_log>=0) budget_print(gpu_log,"VK %lld %s pid=%d bytes=%llu peak=%llu request=%llu count=%u denied=%u limit=%llu\n",
        now()/1000000,event,getpid(),(unsigned long long)used_bytes,(unsigned long long)peak_bytes,
        (unsigned long long)request,active_slots,denied,(unsigned long long)(HOM25_OBSERVE?0:GPU_BYTES));
}

static void gpu_tick(void) {
    pthread_mutex_lock(&budget_lock);
    gpu_report("present",0);
    pthread_mutex_unlock(&budget_lock);
}

static VkResult VKAPI_CALL limit_alloc(VkDevice dev,const VkMemoryAllocateInfo *info,const VkAllocationCallbacks *callbacks,VkDeviceMemory *out) {
    PFN_vkAllocateMemory fn=(PFN_vkAllocateMemory)real_d(dev,"vkAllocateMemory");
    if(!fn) return VK_ERROR_INITIALIZATION_FAILED;
    uint64_t size=info->allocationSize;
    Reservation *slot=NULL;
    pthread_mutex_lock(&budget_lock);
    if(size && (HOM25_OBSERVE || size<=GPU_BYTES-used_bytes)) {
        for(size_t i=0;i<sizeof ledger/sizeof ledger[0];++i) {
            if(!ledger[i].size) {
                slot=ledger+i;
                break;
            }
        }
    }
    if(!slot && HOM25_OBSERVE) {
        gpu_report("untracked-alloc",size);
        pthread_mutex_unlock(&budget_lock);
        return fn(dev,info,callbacks,out);
    }
    if(!slot) {
        ++denied;
        if(denied<=10 || !(denied%100)) gpu_report("deny",size);
        pthread_mutex_unlock(&budget_lock);
        return VK_ERROR_OUT_OF_DEVICE_MEMORY;
    }
    used_bytes+=size;
    *slot=(Reservation){dev,VK_NULL_HANDLE,size};
    ++active_slots;
    pthread_mutex_unlock(&budget_lock);
    int large=!HOM25_OBSERVE && size>=8*MIB;
    if(large) pthread_mutex_lock(&admission_lock);
    int allowed=!large || room_for(size);
    VkResult rc=allowed?fn(dev,info,callbacks,out):VK_ERROR_OUT_OF_DEVICE_MEMORY;
    if(large) pthread_mutex_unlock(&admission_lock);
    pthread_mutex_lock(&budget_lock);
    if(rc==VK_SUCCESS) {
        slot->handle=*out;
        if(used_bytes>peak_bytes) peak_bytes=used_bytes;
        if(active_slots==1 || size>=32*MIB) gpu_report("alloc",size);
    } else {
        used_bytes-=size;
        *slot=(Reservation){0};
        --active_slots;
        if(!allowed) ++denied;
        gpu_report(allowed?"driver-fail":"reserve-deny",size);
    }
    pthread_mutex_unlock(&budget_lock);
    return rc;
}

static void VKAPI_CALL limit_free(VkDevice dev,VkDeviceMemory handle,const VkAllocationCallbacks *callbacks) {
    PFN_vkFreeMemory fn=(PFN_vkFreeMemory)real_d(dev,"vkFreeMemory");
    if(!handle || !fn) return;
    Reservation *slot=NULL;
    pthread_mutex_lock(&budget_lock);
    for(size_t i=0;i<sizeof ledger/sizeof ledger[0];++i) {
        if(ledger[i].handle==handle && ledger[i].dev==dev) {
            slot=ledger+i;
            slot->handle=VK_NULL_HANDLE;
            break;
        }
    }
    pthread_mutex_unlock(&budget_lock);
    fn(dev,handle,callbacks);
    pthread_mutex_lock(&budget_lock);
    if(slot) {
        used_bytes-=slot->size;
        --active_slots;
        *slot=(Reservation){0};
    } else gpu_report("untracked-free",0);
    pthread_mutex_unlock(&budget_lock);
}

static PFN_vkVoidFunction budget_proc(const char *name,PFN_vkVoidFunction fn) {
    if(fn && !strcmp(name,"vkAllocateMemory")) return (PFN_vkVoidFunction)limit_alloc;
    if(fn && !strcmp(name,"vkFreeMemory")) return (PFN_vkVoidFunction)limit_free;
    return fn;
}
