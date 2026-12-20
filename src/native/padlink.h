#pragma once
#include <stdint.h>
#define PAD_MAGIC 0x33445048u
#define PAD_MASK 0xf3ffu
#define PAD_SIZE 65536
typedef struct {
    uint32_t sequence, event_ms, read_ms, packet;
    uint32_t buttons_triggers, left, right, reset;
} PadRecord;
typedef struct {
    uint32_t magic, sequence, reset, event_ms, buttons_triggers, left, right;
    uint32_t pressed[16], reserved[9];
    uint32_t polls, capabilities, enables, enabled, vibrations, changes, retries, skipped;
    PadRecord history[64];
    uint32_t frames, valid;
    struct { uint32_t ms, packet, timing[10]; } clock[1024];
    uint32_t receipt[64];
} PadPage;
_Static_assert(sizeof(PadPage) <= PAD_SIZE, "pad page");
static inline uint32_t pair16(int a, int b) {
    return (uint16_t)a | ((uint32_t)(uint16_t)b << 16);
}
static inline void pad_write_at(volatile PadPage *p, int reset, uint32_t time, uint32_t buttons,
                      uint32_t lt, uint32_t rt, int lx, int ly, int rx, int ry, uint32_t receipt) {
    uint32_t bt=(buttons & PAD_MASK) | (lt<<16) | (rt<<24);
    uint32_t left=pair16(lx,ly), right=pair16(rx,ry);
    if(!reset && bt==p->buttons_triggers && left==p->left && right==p->right) return;
    uint32_t seq=p->sequence;
    __atomic_store_n(&p->sequence,seq+1,__ATOMIC_RELAXED);
    __atomic_thread_fence(__ATOMIC_SEQ_CST);
    if(reset) {
        p->reset++;
        for(int k=0;k<16;k++) p->pressed[k]=0;
    }
    uint32_t rising=(bt & ~p->buttons_triggers) & PAD_MASK;
    while(rising) {
        p->pressed[__builtin_ctz(rising)]++;
        rising&=rising-1;
    }
    p->reserved[7]=receipt;
    p->event_ms=time;
    p->buttons_triggers=bt;
    p->left=left;
    p->right=right;
    __atomic_store_n(&p->sequence,seq+2,__ATOMIC_RELEASE);
}
static inline void pad_write(volatile PadPage *p, int reset, uint32_t time, uint32_t buttons,
                      uint32_t lt, uint32_t rt, int lx, int ly, int rx, int ry) {
    pad_write_at(p,reset,time,buttons,lt,rt,lx,ly,rx,ry,time);
}
