#pragma once
#include <adrenotools/driver.h>

static void *open_turnip(void) {
    const char *native=getenv("HOM25_NATIVE");
    const char *debug=getenv("TU_DEBUG");
    if(!native || native[0]!='/' || !debug || strcmp(debug,"sysmem")) return NULL;
    char dir[1024];
    int len=snprintf(dir,sizeof(dir),"%s/",native);
    if(len<1 || (size_t)len>=sizeof(dir)) return NULL;
    void *loader=adrenotools_open_libvulkan(RTLD_LOCAL|RTLD_NOW,ADRENOTOOLS_DRIVER_CUSTOM,
        NULL,dir,dir,"libvulkan_freedreno.so",NULL,NULL);
    fprintf(stderr,"HOM25 Turnip A8XX-Y v3.2 loader=%d TU_DEBUG=%s\n",loader!=NULL,debug);
    return loader;
}

static int verify_turnip(VkInstance instance,const VkAllocationCallbacks *alloc) {
    PFN_vkEnumeratePhysicalDevices enumerate_devices=(PFN_vkEnumeratePhysicalDevices)real_i(instance,"vkEnumeratePhysicalDevices");
    PFN_vkGetPhysicalDeviceProperties2 properties=(PFN_vkGetPhysicalDeviceProperties2)real_i(instance,"vkGetPhysicalDeviceProperties2");
    PFN_vkDestroyInstance destroy=(PFN_vkDestroyInstance)real_i(instance,"vkDestroyInstance");
    uint32_t count=1;
    VkPhysicalDevice device=VK_NULL_HANDLE;
    if(enumerate_devices && properties && enumerate_devices(instance,&count,&device)==VK_SUCCESS && count==1) {
        VkPhysicalDeviceDriverProperties driver={.sType=VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DRIVER_PROPERTIES};
        VkPhysicalDeviceProperties2 props={.sType=VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2,.pNext=&driver};
        properties(device,&props);
        fprintf(stderr,"HOM25 GPU %s driverID=%u driver=%s info=%s\n",
            props.properties.deviceName,(unsigned)driver.driverID,driver.driverName,driver.driverInfo);
        if(driver.driverID==VK_DRIVER_ID_MESA_TURNIP) return 1;
    }
    fprintf(stderr,"HOM25 expected one Turnip device, aborting graphics initialization\n");
    if(destroy) destroy(instance,alloc);
    return 0;
}
