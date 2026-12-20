#include <windows.h>
#include <xinput.h>
#include "padlink.h"
static SRWLOCK lock=SRWLOCK_INIT;
static volatile PadPage *page;
static XINPUT_STATE current;
static BOOL enabled=TRUE;
static DWORD last, generation, seen[16], latched;
static ULONGLONG retry;

static void pad_connect(void) {
    if(page || GetTickCount64()<retry) return;
    retry=GetTickCount64()+250;
    HANDLE f=CreateFileA("Z:\\live\\pad.bin",GENERIC_READ|GENERIC_WRITE,
        FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE,NULL,OPEN_EXISTING,0,NULL);
    if(f==INVALID_HANDLE_VALUE) return;
    HANDLE m=GetFileSize(f,NULL)==PAD_SIZE ? CreateFileMappingA(f,NULL,PAGE_READWRITE,0,PAD_SIZE,NULL) : NULL;
    CloseHandle(f);
    if(!m) return;
    volatile PadPage *p=MapViewOfFile(m,FILE_MAP_WRITE|FILE_MAP_READ,0,0,PAD_SIZE);
    CloseHandle(m);
    if(!p) return;
    if(p->magic!=PAD_MAGIC) {
        UnmapViewOfFile((const void *)p);
        return;
    }
    page=p;
    p->enabled=enabled;
    last=~0u;
}

static DWORD clock_ms(void) {
    LARGE_INTEGER q;
    QueryPerformanceCounter(&q);
    return (DWORD)((ULONGLONG)q.QuadPart/10000);
}

static volatile uintptr_t *clock_root;
static BOOL clock_checked;
#ifdef HOM25_NATIVE_CLOCK
#include "clockbody.h"
static BOOL regulate;
static BOOL native_time;

static void clock_apply(uintptr_t instance,uint32_t speed,uint32_t base,uint32_t maximum,uint32_t reset,unsigned at_end) {
    if(!regulate || __atomic_load_n(clock_root,__ATOMIC_ACQUIRE)!=instance) return;
    if(speed!=0x3f800000 || base!=0x42700000 || maximum!=0x40000000 || reset!=0x40400000) return;
    uint32_t next_reset=se_set_reset(instance,0x41000000);
    uint32_t next_max=se_set_maximum(instance,0x40800000);
    page->reserved[1]+=2;
    if(next_reset==0x41000000 && next_max==0x40800000 && next_reset==se_reset(instance) && next_max==se_maximum(instance)) {
        page->reserved[2]++;
        page->reserved[4]+=at_end;
    }
    page->reserved[0]+=2;
}
#ifdef HOM25_FRAME_END
void WINAPI H25FrameEnd(void) {
    if(!TryAcquireSRWLockExclusive(&lock)) return;
    if(page && clock_root && native_time && regulate) {
        uintptr_t instance=__atomic_load_n(clock_root,__ATOMIC_ACQUIRE);
        if(instance>=65536 && !(instance&3)) {
            uint32_t maximum=se_maximum(instance), reset=se_reset(instance);
            page->reserved[3]++;
            page->reserved[0]+=4;
            page->reserved[5]=maximum;
            page->reserved[6]=reset;
            clock_apply(instance,se_speed(instance),se_base(instance),maximum,reset,1);
        }
    }
    ReleaseSRWLockExclusive(&lock);
}
#endif
static void clock_native(volatile uint32_t *out,uintptr_t instance) {
    out[0]=se_speed(instance);
    out[1]=se_delta(instance);
    out[2]=se_frame_ms(instance);
    out[3]=se_elapsed(instance);
    out[6]=se_base(instance);
    out[7]=se_target(instance);
    out[8]=se_maximum(instance);
    out[9]=se_reset(instance);
    page->reserved[0]+=8;
    clock_apply(instance,out[0],out[6],out[8],out[9],0);

}
#endif

static void clock_sample(void) {
    if(!page) return;
    if(!clock_checked) {
        clock_checked=TRUE;
        unsigned char *image=(unsigned char *)GetModuleHandleW(NULL);
        if(!image) return;
        const IMAGE_DOS_HEADER *dos=(const IMAGE_DOS_HEADER *)image;
        if(dos->e_magic!=IMAGE_DOS_SIGNATURE || dos->e_lfanew<64 || dos->e_lfanew>512) return;
        const IMAGE_NT_HEADERS64 *pe=(const IMAGE_NT_HEADERS64 *)(image+dos->e_lfanew);
        if(pe->Signature!=IMAGE_NT_SIGNATURE || pe->FileHeader.Machine!=IMAGE_FILE_MACHINE_AMD64
            || pe->OptionalHeader.AddressOfEntryPoint!=0x4492134 || pe->OptionalHeader.SizeOfImage!=139128832
            || pe->OptionalHeader.CheckSum!=0x0828f17a) return;
#ifdef HOM25_NATIVE_CLOCK
        char mode[8]={0};
        native_time=clock_matches(image);
        regulate=GetEnvironmentVariableA("HOM25_CLOCK",mode,sizeof(mode))==2 && mode[0]=='o' && mode[1]=='n';
#endif
        clock_root=(volatile uintptr_t *)(image+0x7d7c8c0);
    }
    if(!clock_root) return;
    uintptr_t instance=__atomic_load_n(clock_root,__ATOMIC_ACQUIRE);
    if(instance<65536 || (instance&3)) return;
    const volatile uint32_t *fields=(const volatile uint32_t *)(instance+0x388);
    DWORD n=page->frames;
    unsigned idx=n%1024;
    page->clock[idx].ms=clock_ms();
    page->clock[idx].packet=current.dwPacketNumber;
#ifdef HOM25_NATIVE_CLOCK
    if(native_time) clock_native(page->clock[idx].timing,instance);
    else
#endif
    {
        for(unsigned i=0;i<10;i++) if(i!=4 && i!=5) page->clock[idx].timing[i]=fields[i];
    }
    page->valid=1;
    __atomic_store_n(&page->frames,n+1,__ATOMIC_RELEASE);
}


static void refresh(void) {
    volatile PadPage *p=page;
    if(!p) return;
    for(int attempt=0;attempt<5;attempt++) {
        DWORD seq=__atomic_load_n(&p->sequence,__ATOMIC_ACQUIRE);
        if(seq&1) { p->retries++; continue; }
        if(seq==last && !latched) return;
        DWORD reset=p->reset, event=p->event_ms, bt=p->buttons_triggers, left=p->left, right=p->right;
        DWORD edges[16], rising=0, receipt=p->reserved[7];
        for(int i=0;i<16;i++) {
            edges[i]=p->pressed[i];
            if(edges[i]!=(reset==generation ? seen[i] : 0)) rising|=1u<<i;
        }
        __atomic_thread_fence(__ATOMIC_ACQUIRE);
        if(seq!=p->sequence) { p->retries++; continue; }
        generation=reset;
        last=seq;
        for(int i=0;i<16;i++) seen[i]=edges[i];
        latched=enabled ? rising & ~bt & PAD_MASK : 0;
        if(!enabled) { bt=0; left=0; right=0; }
        bt|=latched;
        XINPUT_GAMEPAD *g=&current.Gamepad;
        if(g->wButtons!=(WORD)bt || g->bLeftTrigger!=(BYTE)(bt>>16) || g->bRightTrigger!=(BYTE)(bt>>24)
            || pair16(g->sThumbLX,g->sThumbLY)!=left || pair16(g->sThumbRX,g->sThumbRY)!=right) {
            *g=(XINPUT_GAMEPAD){(WORD)bt,(BYTE)(bt>>16),(BYTE)(bt>>24),
                (SHORT)left,(SHORT)(left>>16),(SHORT)right,(SHORT)(right>>16)};
            current.dwPacketNumber++;
            DWORD n=p->changes;
            p->receipt[n%64]=receipt;
            p->history[n%64]=(PadRecord){seq,event,clock_ms(),current.dwPacketNumber,bt,left,right,reset};
            __atomic_store_n(&p->changes,n+1,__ATOMIC_RELEASE);
        }
        return;
    }
    p->skipped++;
}

DWORD WINAPI XInputGetState(DWORD index,XINPUT_STATE *state) {
    if(index) return ERROR_DEVICE_NOT_CONNECTED;
    if(!state) return ERROR_BAD_ARGUMENTS;
    AcquireSRWLockExclusive(&lock);
    pad_connect();
    if(page) page->polls++;
    refresh();
    clock_sample();
    *state=current;
    ReleaseSRWLockExclusive(&lock);
    return ERROR_SUCCESS;
}

DWORD WINAPI XInputGetCapabilities(DWORD index,DWORD flags,XINPUT_CAPABILITIES *caps) {
    if(index) return ERROR_DEVICE_NOT_CONNECTED;
    if(!caps || (flags & ~XINPUT_FLAG_GAMEPAD)) return ERROR_BAD_ARGUMENTS;
    AcquireSRWLockExclusive(&lock);
    pad_connect();
    if(page) page->capabilities++;
    ReleaseSRWLockExclusive(&lock);
    *caps=(XINPUT_CAPABILITIES){.Type=XINPUT_DEVTYPE_GAMEPAD,.SubType=XINPUT_DEVSUBTYPE_GAMEPAD,
        .Gamepad={PAD_MASK,255,255,32767,32767,32767,32767}};
    return ERROR_SUCCESS;
}

DWORD WINAPI XInputSetState(DWORD index,XINPUT_VIBRATION *vibration) {
    if(index) return ERROR_DEVICE_NOT_CONNECTED;
    if(!vibration) return ERROR_BAD_ARGUMENTS;
    AcquireSRWLockExclusive(&lock);
    pad_connect();
    if(page) page->vibrations++;
    ReleaseSRWLockExclusive(&lock);
    return ERROR_SUCCESS;
}

void WINAPI XInputEnable(BOOL value) {
    AcquireSRWLockExclusive(&lock);
    pad_connect();
    enabled=value!=FALSE;
    if(page) { page->enables++; page->enabled=enabled; }
    last=~0u;
    refresh();
    ReleaseSRWLockExclusive(&lock);
}
