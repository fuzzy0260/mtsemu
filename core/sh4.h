/* SH-4 (SH7760) interpreter: MMU, exceptions, FPU. Little endian guest on little endian host. */
#ifndef SH4_H
#define SH4_H
#include <stdint.h>
typedef uint8_t u8; typedef uint16_t u16; typedef uint32_t u32; typedef uint64_t u64;
typedef int8_t s8; typedef int16_t s16; typedef int32_t s32; typedef int64_t s64;

#define SR_T 1u
#define SR_S 2u
#define SR_Q 0x100u
#define SR_M 0x200u
#define SR_FD 0x8000u
#define SR_BL 0x10000000u
#define SR_RB 0x20000000u
#define SR_MD 0x40000000u
#define FP_PR 0x80000u
#define FP_SZ 0x100000u
#define FP_FR 0x200000u

#define STLB 256
typedef struct { u32 tag, pad; u8 *host; } STE;      /* host + guest address = host pointer */
typedef struct { u32 vpn, ppn, asid, size, mask; u8 v, d, sh, pr, c, wt, sa, tc; } TLBE;

typedef struct SH4 {
    u32 r[16], rb[8];
    u32 pc, npc, pr, gbr, vbr, ssr, spc, sgr, dbr, mach, macl;
    u32 sr;                 /* without T */
    u32 t;
    u32 fpul, fpscr;
    u32 fr[16], xf[16];
    u32 pre;                /* prefetched rte slot */
    u32 nds;                /* next instruction is in a delay slot */
    /* control */
    int left;               /* instructions left in this slice */
    u64 icount;             /* instructions done, valid when synced */
    int slice;
    int idle;
    int sleeping, halted;
    u32 exc;                /* pending exception code while an instruction runs */
    /* CCN */
    u32 pteh, ptel, ptea, ttb, tea, mmucr, ccr, tra, expevt, intevt, qacr[2];
    TLBE utlb[64], itlb[4];
    u32 sq[16];
    u8 oram[8192];
    /* interrupt request from the machine */
    int irq_level; u32 irq_evt;
    /* fetch window */
    u32 ipage; u8 *ihost;
    STE tr[2][STLB], tw[2][STLB];
    u64 n_exc, n_tlb, n_irq;
    void *mach_ctx;
} SH4;

/* machine side */
u8 *mach_ptr(u32 pa, int write);           /* host pointer of the 4 KB page, or NULL if it is a device */
u32 mach_rd(u32 pa, int size);
void mach_wr(u32 pa, int size, u32 v);
void mach_exc(SH4 *c, u32 code, u32 pc);   /* trace hook, called for traps and faults if sh4_trace_exc */
extern int sh4_trace_exc;
extern int (*sh4_step_hook)(SH4 *c, u32 pc);
u64 sh4_now(SH4 *c);

void sh4_reset(SH4 *c);
void sh4_run(SH4 *c, int n);               /* run about n instructions */
void sh4_stop(SH4 *c);                     /* leave the inner loop soon to look at interrupts */
void sh4_flush(SH4 *c);
int sh4_peek(SH4 *c, u32 va, void *buf, int n);  /* debugger read, no side effects; returns bytes read */
int sh4_v2p(SH4 *c, u32 va, u32 *pa);
#endif
