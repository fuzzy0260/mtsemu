#include "sh4.h"
u32 sh4_idle_pc = 0x88044cfc, sh4_idle_r4 = 0x88040ea0;   /* the kernel idle thread spins on this call; see mach_run */
#include <string.h>
#include <math.h>
#ifdef _MSC_VER
#define INL static __forceinline
#define NOINL static __declspec(noinline)
#else
#define INL static inline __attribute__((always_inline))
#define NOINL static __attribute__((noinline))
#endif
int sh4_trace_exc; int (*sh4_step_hook)(SH4 *, u32);

u64 sh4_now(SH4 *c) { return c->icount + (c->slice - c->left); }
void sh4_stop(SH4 *c) { if (c->left > 0) { c->icount += c->slice - c->left; c->slice = c->left = 0; } }

void sh4_flush(SH4 *c) { memset(c->tr, 0xff, sizeof c->tr); memset(c->tw, 0xff, sizeof c->tw); c->ipage = 1; }
static void flush_entry(SH4 *c, TLBE *e) {
    if (!e->v) return;
    if (e->size > 4096) { sh4_flush(c); return; }
    u32 i = (e->vpn >> 12) & (STLB - 1);
    c->tr[0][i].tag = c->tr[1][i].tag = c->tw[0][i].tag = c->tw[1][i].tag = 0xffffffff; c->ipage = 1;
}
static void set_sr(SH4 *c, u32 v) {
    u32 old = c->sr; v &= 0x700083f3;
    int ob = (old & (SR_MD | SR_RB)) == (SR_MD | SR_RB), nb = (v & (SR_MD | SR_RB)) == (SR_MD | SR_RB);
    if (ob != nb) for (int i = 0; i < 8; i++) { u32 t = c->r[i]; c->r[i] = c->rb[i]; c->rb[i] = t; }
    c->t = v & 1; c->sr = v & ~1u;
    if ((old ^ v) & SR_MD) c->ipage = 1;
    if (c->irq_level) sh4_stop(c);
}
INL u32 get_sr(SH4 *c) { return c->sr | c->t; }
static void set_fpscr(SH4 *c, u32 v) {
    v &= 0x3fffff;
    if ((v ^ c->fpscr) & FP_FR) { u32 t[16]; memcpy(t, c->fr, 64); memcpy(c->fr, c->xf, 64); memcpy(c->xf, t, 64); }
    c->fpscr = v;
}
void sh4_reset(SH4 *c) {
    void *m = c->mach_ctx; memset(c, 0, sizeof *c); c->mach_ctx = m;
    c->sr = SR_MD | SR_RB | SR_BL | 0xf0; c->pc = 0xa0000000; c->npc = c->pc + 2; c->fpscr = 0x40001;
    sh4_flush(c);
}
static void enter(SH4 *c, u32 code, u32 vec, u32 spc) {
    c->ssr = get_sr(c); c->spc = spc; c->sgr = c->r[15];
    set_sr(c, get_sr(c) | SR_MD | SR_RB | SR_BL);
    c->pc = c->vbr + vec; c->npc = c->pc + 2; c->nds = 0; (void)code;
}

/* ---- address translation ---- */
#define E_RMISS 0x040
#define E_WMISS 0x060
#define E_INITW 0x080
#define E_RPROT 0x0a0
#define E_WPROT 0x0c0
#define E_RADDR 0x0e0
#define E_WADDR 0x100
static TLBE *find(SH4 *c, u32 va) {
    u32 asid = c->pteh & 0xff; int sv = (c->mmucr & 0x100) && (c->sr & SR_MD);
    for (int i = 0; i < 64; i++) { TLBE *e = &c->utlb[i];
        if (e->v && !((e->vpn ^ va) & e->mask) && (e->sh || sv || e->asid == asid)) return e; }
    return 0;
}
static void mmu_fault(SH4 *c, u32 va, u32 code) {
    c->exc = code; c->tea = va; c->pteh = (c->pteh & 0x3ff) | (va & 0xfffffc00);
}
static void bump_urc(SH4 *c) {
    u32 urc = (c->mmucr >> 10) & 63, urb = (c->mmucr >> 18) & 63;
    urc = (urc + 1) & 63; if (urb && urc == urb) urc = 0;
    c->mmucr = (c->mmucr & ~0xfc00u) | urc << 10;
}
/* returns 0 on a fault. *dev: device access through the P4 area */
static int xlate(SH4 *c, u32 va, int wr, u32 *pa, int *cacheable) {
    int md = (c->sr & SR_MD) != 0; *cacheable = 1;
    if (va >= 0x80000000u) {
        if (!md) {
            if (va >= 0xe0000000u && va < 0xe4000000u) { *pa = va; *cacheable = 0; return 1; }
            mmu_fault(c, va, wr ? E_WADDR : E_RADDR); return 0;
        }
        if (va < 0xc0000000u) { *pa = va & 0x1fffffff; return 1; }
        if (va >= 0xe0000000u) { *pa = va; *cacheable = 0; return 1; }
    }
    if ((va & 0xfc000000u) == 0x7c000000u && (c->ccr & 0x20)) { *pa = va; *cacheable = 0; return 1; }
    if (!(c->mmucr & 1)) { *pa = va & 0x1fffffff; return 1; }
    TLBE *e = find(c, va);
    if (!e) { bump_urc(c); mmu_fault(c, va, wr ? E_WMISS : E_RMISS); c->n_tlb++; return 0; }
    if (!md && !(e->pr & 2)) { mmu_fault(c, va, wr ? E_WPROT : E_RPROT); return 0; }
    if (wr) {
        if (!(e->pr & 1)) { mmu_fault(c, va, E_WPROT); return 0; }
        if (!e->d) { mmu_fault(c, va, E_INITW); return 0; }
    }
    *pa = (e->ppn & e->mask) | (va & ~e->mask);
    if (*pa >= 0x1c000000u && *pa < 0x20000000u) *pa |= 0xe0000000u;   /* area 7 seen through the TLB is the control register area */
    if (e->size < 4096) *cacheable = 0;
    return 1;
}
static u32 p4_rd(SH4 *c, u32 a, int size);
static void p4_wr(SH4 *c, u32 a, int size, u32 v);
NOINL u32 slow_rd(SH4 *c, u32 va, int size) {
    u32 pa; int ok;
    if (va & (size - 1)) { mmu_fault(c, va, E_RADDR); return 0; }
    if (!xlate(c, va, 0, &pa, &ok)) return 0;
    if (pa >= 0xe0000000u || (pa >= 0x7c000000u && !ok)) return p4_rd(c, pa, size);
    u8 *h = mach_ptr(pa & ~0xfffu, 0);
    if (h) {
        if (ok) { STE *e = &c->tr[(c->sr >> 30) & 1][(va >> 12) & (STLB - 1)]; e->tag = va & ~0xfffu; e->host = h - (uintptr_t)(va & ~0xfffu); }
        h += pa & 0xfff; return size == 4 ? *(u32 *)h : size == 2 ? *(u16 *)h : *h;
    }
    return mach_rd(pa, size);
}
NOINL void slow_wr(SH4 *c, u32 va, int size, u32 v) {
    u32 pa; int ok;
    if (va & (size - 1)) { mmu_fault(c, va, E_WADDR); return; }
    if (!xlate(c, va, 1, &pa, &ok)) return;
    if (pa >= 0xe0000000u || (pa >= 0x7c000000u && !ok)) { p4_wr(c, pa, size, v); return; }
    u8 *h = mach_ptr(pa & ~0xfffu, 1);
    if (h) {
        if (ok) { STE *e = &c->tw[(c->sr >> 30) & 1][(va >> 12) & (STLB - 1)]; e->tag = va & ~0xfffu; e->host = h - (uintptr_t)(va & ~0xfffu); }
        h += pa & 0xfff; if (size == 4) *(u32 *)h = v; else if (size == 2) *(u16 *)h = (u16)v; else *h = (u8)v;
        return;
    }
    mach_wr(pa, size, v);
}
#define RDF(name, ty, sz) INL u32 name(SH4 *c, u32 a) { STE *e = &c->tr[(c->sr >> 30) & 1][(a >> 12) & (STLB - 1)]; \
    if (e->tag == (a & (0xfffff000u | (sz - 1)))) return *(ty *)(e->host + a); return slow_rd(c, a, sz); }
#define WRF(name, ty, sz) INL void name(SH4 *c, u32 a, u32 v) { STE *e = &c->tw[(c->sr >> 30) & 1][(a >> 12) & (STLB - 1)]; \
    if (e->tag == (a & (0xfffff000u | (sz - 1)))) { *(ty *)(e->host + a) = (ty)v; return; } slow_wr(c, a, sz, v); }
RDF(rd8, u8, 1) RDF(rd16, u16, 2) RDF(rd32, u32, 4) WRF(wr8, u8, 1) WRF(wr16, u16, 2) WRF(wr32, u32, 4)

int sh4_v2p(SH4 *c, u32 va, u32 *pa) {
    if (va >= 0x80000000u && va < 0xc0000000u) { *pa = va & 0x1fffffff; return 1; }
    if (va >= 0xe0000000u) return 0;
    if (!(c->mmucr & 1)) { *pa = va & 0x1fffffff; return 1; }
    TLBE *e = find(c, va); if (!e) return 0;
    *pa = (e->ppn & e->mask) | (va & ~e->mask); return 1;
}
int sh4_peek(SH4 *c, u32 va, void *buf, int n) {
    int i; u32 pa;
    for (i = 0; i < n; i++) { if (!sh4_v2p(c, va + i, &pa)) break; u8 *h = mach_ptr(pa & ~0xfffu, 0); if (!h) break; ((u8 *)buf)[i] = h[pa & 0xfff]; }
    return i;
}

/* ---- P4 ---- */
static void set_size(TLBE *e, u32 sz) { static const u32 s[4] = { 1024, 4096, 65536, 1048576 }; e->size = s[sz]; e->mask = ~(s[sz] - 1); }
static void data1(TLBE *e, u32 v) {
    e->ppn = v & 0x1ffffc00; e->v = (v >> 8) & 1; e->wt = v & 1; e->sh = (v >> 1) & 1; e->d = (v >> 2) & 1; e->c = (v >> 3) & 1; e->pr = (v >> 5) & 3;
    set_size(e, ((v >> 6) & 2) | ((v >> 4) & 1));
}
static u32 get1(TLBE *e) {
    u32 z = e->size == 1024 ? 0 : e->size == 4096 ? 0x10 : e->size == 65536 ? 0x80 : 0x90;
    return e->ppn | e->v << 8 | e->wt | e->sh << 1 | e->d << 2 | e->c << 3 | e->pr << 5 | z;
}
static u32 p4_rd(SH4 *c, u32 a, int size) {
    TLBE *e;
    if (a < 0x80000000u) { u8 *p = &c->oram[((a >> 13) & 0x1000) | (a & 0xfff)]; if (c->ccr & 0x80) {} return size == 4 ? *(u32 *)p : size == 2 ? *(u16 *)p : *p; }
    switch (a >> 24) {
    case 0xe0: case 0xe1: case 0xe2: case 0xe3: return c->sq[(a >> 2) & 15];
    case 0xf0: case 0xf1: case 0xf4: case 0xf5: return 0;
    case 0xf2: e = &c->itlb[(a >> 8) & 3]; return e->vpn | e->asid | e->v << 8;
    case 0xf3: e = &c->itlb[(a >> 8) & 3]; return get1(e);
    case 0xf6: e = &c->utlb[(a >> 8) & 63]; return e->vpn | e->asid | e->v << 8 | e->d << 9;
    case 0xf7: e = &c->utlb[(a >> 8) & 63]; return (a & 0x800000) ? (u32)(e->sa | e->tc << 3) : get1(e);
    }
    switch (a) {
    case 0xff000000: return c->pteh; case 0xff000004: return c->ptel; case 0xff000034: return c->ptea; case 0xff000008: return c->ttb;
    case 0xff00000c: return c->tea; case 0xff000010: return c->mmucr; case 0xff00001c: return c->ccr; case 0xff000020: return c->tra;
    case 0xff000024: return c->expevt; case 0xff000028: return c->intevt; case 0xff000030: return 0x04050100; case 0xff000044: return 0x510;
    case 0xff000038: return c->qacr[0]; case 0xff00003c: return c->qacr[1];
    }
    return mach_rd(a, size);
}
static void p4_wr(SH4 *c, u32 a, int size, u32 v) {
    TLBE *e;
    if (a < 0x80000000u) { u8 *p = &c->oram[((a >> 13) & 0x1000) | (a & 0xfff)]; if (size == 4) *(u32 *)p = v; else if (size == 2) *(u16 *)p = (u16)v; else *p = (u8)v; return; }
    switch (a >> 24) {
    case 0xe0: case 0xe1: case 0xe2: case 0xe3: c->sq[(a >> 2) & 15] = v; return;
    case 0xf0: case 0xf1: case 0xf4: case 0xf5: return;
    case 0xf2: e = &c->itlb[(a >> 8) & 3]; e->vpn = v & 0xfffffc00; e->asid = v & 0xff; e->v = (v >> 8) & 1; c->ipage = 1; return;
    case 0xf3: e = &c->itlb[(a >> 8) & 3]; data1(e, v); return;
    case 0xf6:
        if (a & 0x80) {
            u32 as = v & 0xff;
            for (int i = 0; i < 64; i++) { e = &c->utlb[i];
                if (e->v && !((e->vpn ^ v) & e->mask) && (e->sh || e->asid == as)) { flush_entry(c, e); e->v = (v >> 8) & 1; e->d = (v >> 9) & 1; } }
            c->ipage = 1; return;
        }
        e = &c->utlb[(a >> 8) & 63]; flush_entry(c, e); e->vpn = v & 0xfffffc00; e->asid = v & 0xff; e->v = (v >> 8) & 1; e->d = (v >> 9) & 1;
        if (!e->size) set_size(e, 0); return;
    case 0xf7: e = &c->utlb[(a >> 8) & 63]; flush_entry(c, e); if (a & 0x800000) { e->sa = v & 7; e->tc = (v >> 3) & 1; } else data1(e, v); return;
    }
    switch (a) {
    case 0xff000000: if ((c->pteh ^ v) & 0xff) sh4_flush(c); c->pteh = v & 0xfffffcff; return;
    case 0xff000004: c->ptel = v & 0x1ffffdff; return; case 0xff000034: c->ptea = v & 15; return; case 0xff000008: c->ttb = v; return;
    case 0xff00000c: c->tea = v; return;
    case 0xff000010: if (v & 4) { for (int i = 0; i < 64; i++) c->utlb[i].v = 0; for (int i = 0; i < 4; i++) c->itlb[i].v = 0; } c->mmucr = v & 0xfcfcff01; sh4_flush(c); return;
    case 0xff00001c: c->ccr = v & 0x89af; sh4_flush(c); return; case 0xff000020: c->tra = v; return;
    case 0xff000024: c->expevt = v; return; case 0xff000028: c->intevt = v; return;
    case 0xff000038: c->qacr[0] = v & 0x1c; return; case 0xff00003c: c->qacr[1] = v & 0x1c; return;
    }
    mach_wr(a, size, v);
}
static void do_ldtlb(SH4 *c) {
    TLBE *e = &c->utlb[(c->mmucr >> 10) & 63];
    flush_entry(c, e);
    e->vpn = c->pteh & 0xfffffc00; e->asid = c->pteh & 0xff; data1(e, c->ptel); e->sa = c->ptea & 7; e->tc = (c->ptea >> 3) & 1;
    flush_entry(c, e);
}
static void do_pref(SH4 *c, u32 a) {
    if (a < 0xe0000000u || a >= 0xe4000000u) return;
    u32 pa, *q = &c->sq[(a & 32) ? 8 : 0];
    if (c->mmucr & 1) {
        TLBE *e = find(c, a);
        if (!e) { bump_urc(c); mmu_fault(c, a, E_WMISS); return; }
        if (!e->d) { mmu_fault(c, a, E_INITW); return; }
        pa = (e->ppn & e->mask) | (a & ~e->mask & ~31u);
    } else pa = (a & 0x03ffffe0) | ((c->qacr[(a >> 5) & 1] & 0x1c) << 24);
    u8 *h = mach_ptr(pa & ~0xfffu, 1);
    if (h) memcpy(h + (pa & 0xfe0), q, 32); else for (int i = 0; i < 8; i++) mach_wr(pa + i * 4, 4, q[i]);
}

/* ---- decode table ---- */
#define OPS(X) \
X(MOVBS0,0xf00f,0x0004) X(MOVWS0,0xf00f,0x0005) X(MOVLS0,0xf00f,0x0006) X(MULL,0xf00f,0x0007) X(MOVBL0,0xf00f,0x000c) X(MOVWL0,0xf00f,0x000d) X(MOVLL0,0xf00f,0x000e) X(MACL,0xf00f,0x000f) \
X(STCSR,0xf0ff,0x0002) X(STCGBR,0xf0ff,0x0012) X(STCVBR,0xf0ff,0x0022) X(STCSSR,0xf0ff,0x0032) X(STCSPC,0xf0ff,0x0042) X(STCSGR,0xf0ff,0x003a) X(STCDBR,0xf0ff,0x00fa) X(STCRB,0xf08f,0x0082) \
X(BSRF,0xf0ff,0x0003) X(BRAF,0xf0ff,0x0023) X(PREF,0xf0ff,0x0083) X(OCBI,0xf0ff,0x0093) X(OCBP,0xf0ff,0x00a3) X(OCBWB,0xf0ff,0x00b3) X(MOVCA,0xf0ff,0x00c3) \
X(CLRT,0xffff,0x0008) X(SETT,0xffff,0x0018) X(CLRMAC,0xffff,0x0028) X(LDTLB,0xffff,0x0038) X(CLRS,0xffff,0x0048) X(SETS,0xffff,0x0058) \
X(NOP,0xffff,0x0009) X(DIV0U,0xffff,0x0019) X(MOVT,0xf0ff,0x0029) X(STSMACH,0xf0ff,0x000a) X(STSMACL,0xf0ff,0x001a) X(STSPR,0xf0ff,0x002a) X(STSFPUL,0xf0ff,0x005a) X(STSFPSCR,0xf0ff,0x006a) \
X(RTS,0xffff,0x000b) X(SLEEP,0xffff,0x001b) X(RTE,0xffff,0x002b) X(MOVLSD,0xf000,0x1000) \
X(MOVBS,0xf00f,0x2000) X(MOVWS,0xf00f,0x2001) X(MOVLS,0xf00f,0x2002) X(MOVBM,0xf00f,0x2004) X(MOVWM,0xf00f,0x2005) X(MOVLM,0xf00f,0x2006) X(DIV0S,0xf00f,0x2007) X(TST,0xf00f,0x2008) X(AND,0xf00f,0x2009) X(XOR,0xf00f,0x200a) X(OR,0xf00f,0x200b) X(CMPSTR,0xf00f,0x200c) X(XTRCT,0xf00f,0x200d) X(MULUW,0xf00f,0x200e) X(MULSW,0xf00f,0x200f) \
X(CMPEQ,0xf00f,0x3000) X(CMPHS,0xf00f,0x3002) X(CMPGE,0xf00f,0x3003) X(DIV1,0xf00f,0x3004) X(DMULU,0xf00f,0x3005) X(CMPHI,0xf00f,0x3006) X(CMPGT,0xf00f,0x3007) X(SUB,0xf00f,0x3008) X(SUBC,0xf00f,0x300a) X(SUBV,0xf00f,0x300b) X(ADD,0xf00f,0x300c) X(DMULS,0xf00f,0x300d) X(ADDC,0xf00f,0x300e) X(ADDV,0xf00f,0x300f) \
X(SHLL,0xf0ff,0x4000) X(DT,0xf0ff,0x4010) X(SHAL,0xf0ff,0x4020) X(SHLR,0xf0ff,0x4001) X(CMPPZ,0xf0ff,0x4011) X(SHAR,0xf0ff,0x4021) X(ROTL,0xf0ff,0x4004) X(ROTCL,0xf0ff,0x4024) X(ROTR,0xf0ff,0x4005) X(CMPPL,0xf0ff,0x4015) X(ROTCR,0xf0ff,0x4025) \
X(STSMMACH,0xf0ff,0x4002) X(STSMMACL,0xf0ff,0x4012) X(STSMPR,0xf0ff,0x4022) X(STSMFPUL,0xf0ff,0x4052) X(STSMFPSCR,0xf0ff,0x4062) X(STCMSGR,0xf0ff,0x4032) X(STCMDBR,0xf0ff,0x40f2) \
X(STCMSR,0xf0ff,0x4003) X(STCMGBR,0xf0ff,0x4013) X(STCMVBR,0xf0ff,0x4023) X(STCMSSR,0xf0ff,0x4033) X(STCMSPC,0xf0ff,0x4043) X(STCMRB,0xf08f,0x4083) \
X(LDSMMACH,0xf0ff,0x4006) X(LDSMMACL,0xf0ff,0x4016) X(LDSMPR,0xf0ff,0x4026) X(LDSMFPUL,0xf0ff,0x4056) X(LDSMFPSCR,0xf0ff,0x4066) X(LDCMDBR,0xf0ff,0x40f6) \
X(LDCMSR,0xf0ff,0x4007) X(LDCMGBR,0xf0ff,0x4017) X(LDCMVBR,0xf0ff,0x4027) X(LDCMSSR,0xf0ff,0x4037) X(LDCMSPC,0xf0ff,0x4047) X(LDCMRB,0xf08f,0x4087) \
X(SHLL2,0xf0ff,0x4008) X(SHLL8,0xf0ff,0x4018) X(SHLL16,0xf0ff,0x4028) X(SHLR2,0xf0ff,0x4009) X(SHLR8,0xf0ff,0x4019) X(SHLR16,0xf0ff,0x4029) \
X(LDSMACH,0xf0ff,0x400a) X(LDSMACL,0xf0ff,0x401a) X(LDSPR,0xf0ff,0x402a) X(LDSFPUL,0xf0ff,0x405a) X(LDSFPSCR,0xf0ff,0x406a) X(LDCDBR,0xf0ff,0x40fa) \
X(JSR,0xf0ff,0x400b) X(TAS,0xf0ff,0x401b) X(JMP,0xf0ff,0x402b) X(SHAD,0xf00f,0x400c) X(SHLD,0xf00f,0x400d) \
X(LDCSR,0xf0ff,0x400e) X(LDCGBR,0xf0ff,0x401e) X(LDCVBR,0xf0ff,0x402e) X(LDCSSR,0xf0ff,0x403e) X(LDCSPC,0xf0ff,0x404e) X(LDCRB,0xf08f,0x408e) X(MACW,0xf00f,0x400f) \
X(MOVLLD,0xf000,0x5000) X(MOVBL,0xf00f,0x6000) X(MOVWL,0xf00f,0x6001) X(MOVLL,0xf00f,0x6002) X(MOV,0xf00f,0x6003) X(MOVBP,0xf00f,0x6004) X(MOVWP,0xf00f,0x6005) X(MOVLP,0xf00f,0x6006) X(NOT,0xf00f,0x6007) \
X(SWAPB,0xf00f,0x6008) X(SWAPW,0xf00f,0x6009) X(NEGC,0xf00f,0x600a) X(NEG,0xf00f,0x600b) X(EXTUB,0xf00f,0x600c) X(EXTUW,0xf00f,0x600d) X(EXTSB,0xf00f,0x600e) X(EXTSW,0xf00f,0x600f) \
X(ADDI,0xf000,0x7000) X(MOVBS4,0xff00,0x8000) X(MOVWS4,0xff00,0x8100) X(MOVBL4,0xff00,0x8400) X(MOVWL4,0xff00,0x8500) X(CMPIM,0xff00,0x8800) X(BT,0xff00,0x8900) X(BF,0xff00,0x8b00) X(BTS,0xff00,0x8d00) X(BFS,0xff00,0x8f00) \
X(MOVWI,0xf000,0x9000) X(BRA,0xf000,0xa000) X(BSR,0xf000,0xb000) \
X(MOVBSG,0xff00,0xc000) X(MOVWSG,0xff00,0xc100) X(MOVLSG,0xff00,0xc200) X(TRAPA,0xff00,0xc300) X(MOVBLG,0xff00,0xc400) X(MOVWLG,0xff00,0xc500) X(MOVLLG,0xff00,0xc600) X(MOVA,0xff00,0xc700) \
X(TSTI,0xff00,0xc800) X(ANDI,0xff00,0xc900) X(XORI,0xff00,0xca00) X(ORI,0xff00,0xcb00) X(TSTB,0xff00,0xcc00) X(ANDB,0xff00,0xcd00) X(XORB,0xff00,0xce00) X(ORB,0xff00,0xcf00) \
X(MOVLI,0xf000,0xd000) X(MOVI,0xf000,0xe000) \
X(FADD,0xf00f,0xf000) X(FSUB,0xf00f,0xf001) X(FMUL,0xf00f,0xf002) X(FDIV,0xf00f,0xf003) X(FCMPEQ,0xf00f,0xf004) X(FCMPGT,0xf00f,0xf005) X(FMOVL0,0xf00f,0xf006) X(FMOVS0,0xf00f,0xf007) X(FMOVL,0xf00f,0xf008) X(FMOVP,0xf00f,0xf009) X(FMOVS,0xf00f,0xf00a) X(FMOVM,0xf00f,0xf00b) X(FMOV,0xf00f,0xf00c) X(FMAC,0xf00f,0xf00e) \
X(FSTS,0xf0ff,0xf00d) X(FLDS,0xf0ff,0xf01d) X(FLOAT,0xf0ff,0xf02d) X(FTRC,0xf0ff,0xf03d) X(FNEG,0xf0ff,0xf04d) X(FABS,0xf0ff,0xf05d) X(FSQRT,0xf0ff,0xf06d) X(FSRRA,0xf0ff,0xf07d) X(FLDI0,0xf0ff,0xf08d) X(FLDI1,0xf0ff,0xf09d) X(FCNVSD,0xf0ff,0xf0ad) X(FCNVDS,0xf0ff,0xf0bd) X(FIPR,0xf0ff,0xf0ed) X(FTRV,0xf3ff,0xf1fd) X(FRCHG,0xffff,0xfbfd) X(FSCHG,0xffff,0xf3fd)
enum { I_ILL,
#define X(n,m,v) I_##n,
OPS(X)
#undef X
I_MAX };
static u8 dec[65536];
static void init_dec(void) {
    static const struct { u16 m, v; u8 i; } t[] = {
#define X(n,m,v) { m, v, I_##n },
        OPS(X)
#undef X
    };
    for (int o = 0; o < 65536; o++) for (int k = 0; k < (int)(sizeof t / sizeof t[0]); k++) if ((o & t[k].m) == t[k].v) { dec[o] = t[k].i; break; }
}

/* ---- FPU helpers ---- */
INL float gf(SH4 *c, int i) { float f; memcpy(&f, &c->fr[i], 4); return f; }
INL void sf(SH4 *c, int i, float f) {
    u32 v; memcpy(&v, &f, 4); if ((v & 0x7f800000) == 0x7f800000 && (v & 0x7fffff)) v = 0x7fbfffff;
    if ((c->fpscr & 0x40000) && !(v & 0x7f800000)) v &= 0x80000000; c->fr[i] = v; }
INL double gd(SH4 *c, int i) { u64 v = (u64)c->fr[i & 14] << 32 | c->fr[i | 1]; double d; memcpy(&d, &v, 8); return d; }
INL void sd(SH4 *c, int i, double d) { u64 v; memcpy(&v, &d, 8); c->fr[i & 14] = (u32)(v >> 32); c->fr[i | 1] = (u32)v; }
INL u32 *xd(SH4 *c, int i) { return (i & 1) ? &c->xf[i & 14] : &c->fr[i & 14]; }
static float d2s(SH4 *c, double d) {           /* rounding mode 01 = toward zero */
    float f = (float)d;
    if ((c->fpscr & 3) == 1 && f == f && !isinf(f) && fabs((double)f) > fabs(d)) f = nextafterf(f, 0.0f);
    return f;
}
static void do_mac(SH4 *c, s64 p, int w) {
    s64 acc = (s64)((u64)c->mach << 32 | c->macl);
    if (w) {
        if (c->sr & SR_S) { s64 s = (s64)(s32)c->macl + p; if (s > 0x7fffffff) { s = 0x7fffffff; c->mach |= 1; } else if (s < -(s64)0x80000000) { s = -(s64)0x80000000; c->mach |= 1; } c->macl = (u32)s; return; }
        acc += p;
    } else {
        acc = (s64)((u64)acc + (u64)p);
        if (c->sr & SR_S) { const s64 hi = 0x7fffffffffffLL, lo = -0x800000000000LL; if (acc > hi) acc = hi; if (acc < lo) acc = lo; }
    }
    c->mach = (u32)((u64)acc >> 32); c->macl = (u32)acc;
}

static void run_slice(SH4 *c) {
    u32 *r = c->r; u32 op, cur, ds, a, b, v; int n, m;
#define EXC(code) do { c->exc = (code); goto fault; } while (0)
#define CK if (c->exc) goto fault
#define PRIV if (!(c->sr & SR_MD)) goto illegal
#define NODS if (ds) goto illegal
#define FPU if (c->sr & SR_FD) goto fpudis
#define DJ(t) do { c->npc = (t); c->nds = 1; } while (0)
#define SX8 ((u32)(s32)(s8)op)
#define D8 (op & 0xff)
#define D4 (op & 15)
    while (c->left > 0 || c->nds) {
        c->left--;
        cur = c->pc; ds = c->nds; c->nds = 0;
        if (c->pre) { op = c->pre & 0xffff; c->pre = 0; goto have; }
        if ((cur & 0xfffff001u) != c->ipage) {
            if (cur & 1) { mmu_fault(c, cur, E_RADDR); goto fault; }
            slow_rd(c, cur, 2); CK;
            STE *e = &c->tr[(c->sr >> 30) & 1][(cur >> 12) & (STLB - 1)];
            if (e->tag != (cur & ~0xfffu)) { op = slow_rd(c, cur, 2); goto have; }
            c->ipage = cur & ~0xfffu; c->ihost = e->host;
        }
        op = *(u16 *)(c->ihost + cur);
    have:
        if (sh4_step_hook && sh4_step_hook(c, cur)) { c->nds = ds; c->left++; c->halted = 1; return; }
        c->pc = c->npc; c->npc += 2;
        n = (op >> 8) & 15; m = (op >> 4) & 15;
        switch (dec[op]) {
        case I_MOVBS0: wr8(c, r[n] + r[0], r[m]); CK; break;
        case I_MOVWS0: wr16(c, r[n] + r[0], r[m]); CK; break;
        case I_MOVLS0: wr32(c, r[n] + r[0], r[m]); CK; break;
        case I_MULL: c->macl = r[n] * r[m]; break;
        case I_MOVBL0: v = rd8(c, r[m] + r[0]); CK; r[n] = (u32)(s8)v; break;
        case I_MOVWL0: v = rd16(c, r[m] + r[0]); CK; r[n] = (u32)(s16)v; break;
        case I_MOVLL0: v = rd32(c, r[m] + r[0]); CK; r[n] = v; break;
        case I_MACL: a = rd32(c, r[n]); CK; b = rd32(c, r[m] + (n == m ? 4 : 0)); CK; if (n == m) r[n] += 8; else { r[n] += 4; r[m] += 4; } do_mac(c, (s64)(s32)a * (s32)b, 0); break;
        case I_MACW: a = rd16(c, r[n]); CK; b = rd16(c, r[m] + (n == m ? 2 : 0)); CK; if (n == m) r[n] += 4; else { r[n] += 2; r[m] += 2; } do_mac(c, (s64)((s32)(s16)a * (s32)(s16)b), 1); break;
        case I_STCSR: PRIV; r[n] = get_sr(c); break;
        case I_STCGBR: r[n] = c->gbr; break;
        case I_STCVBR: PRIV; r[n] = c->vbr; break;
        case I_STCSSR: PRIV; r[n] = c->ssr; break;
        case I_STCSPC: PRIV; r[n] = c->spc; break;
        case I_STCSGR: PRIV; r[n] = c->sgr; break;
        case I_STCDBR: PRIV; r[n] = c->dbr; break;
        case I_STCRB: PRIV; r[n] = c->rb[m & 7]; break;
        case I_BSRF: NODS; c->pr = cur + 4; DJ(cur + 4 + r[n]); break;
        case I_BRAF: NODS; DJ(cur + 4 + r[n]); break;
        case I_PREF: do_pref(c, r[n]); CK; break;
        case I_OCBI: case I_OCBP: case I_OCBWB: break;
        case I_MOVCA: wr32(c, r[n], r[0]); CK; break;
        case I_CLRT: c->t = 0; break;
        case I_SETT: c->t = 1; break;
        case I_CLRMAC: c->mach = c->macl = 0; break;
        case I_LDTLB: PRIV; do_ldtlb(c); break;
        case I_CLRS: c->sr &= ~SR_S; break;
        case I_SETS: c->sr |= SR_S; break;
        case I_NOP: break;
        case I_DIV0U: c->sr &= ~(SR_M | SR_Q); c->t = 0; break;
        case I_MOVT: r[n] = c->t; break;
        case I_STSMACH: r[n] = c->mach; break;
        case I_STSMACL: r[n] = c->macl; break;
        case I_STSPR: r[n] = c->pr; break;
        case I_STSFPUL: FPU; r[n] = c->fpul; break;
        case I_STSFPSCR: FPU; r[n] = c->fpscr; break;
        case I_RTS: NODS; DJ(c->pr); break;
        case I_SLEEP: PRIV; c->sleeping = 1; sh4_stop(c); break;
        case I_RTE: PRIV; NODS; v = rd16(c, cur + 2); CK; a = c->spc; set_sr(c, c->ssr); DJ(a); c->pre = v | 0x10000; break;  /* the slot is fetched before SR changes */
        case I_MOVLSD: wr32(c, r[n] + D4 * 4, r[m]); CK; break;
        case I_MOVBS: wr8(c, r[n], r[m]); CK; break;
        case I_MOVWS: wr16(c, r[n], r[m]); CK; break;
        case I_MOVLS: wr32(c, r[n], r[m]); CK; break;
        case I_MOVBM: wr8(c, r[n] - 1, r[m]); CK; r[n] -= 1; break;
        case I_MOVWM: wr16(c, r[n] - 2, r[m]); CK; r[n] -= 2; break;
        case I_MOVLM: wr32(c, r[n] - 4, r[m]); CK; r[n] -= 4; break;
        case I_DIV0S: c->sr = (c->sr & ~(SR_Q | SR_M)) | ((r[n] >> 31) ? SR_Q : 0) | ((r[m] >> 31) ? SR_M : 0); c->t = (r[n] ^ r[m]) >> 31; break;
        case I_TST: c->t = !(r[n] & r[m]); break;
        case I_AND: r[n] &= r[m]; break;
        case I_XOR: r[n] ^= r[m]; break;
        case I_OR: r[n] |= r[m]; break;
        case I_CMPSTR: v = r[n] ^ r[m]; c->t = !(v & 0xff) || !(v & 0xff00) || !(v & 0xff0000) || !(v & 0xff000000); break;
        case I_XTRCT: r[n] = (r[n] >> 16) | (r[m] << 16); break;
        case I_MULUW: c->macl = (r[n] & 0xffff) * (r[m] & 0xffff); break;
        case I_MULSW: c->macl = (u32)((s32)(s16)r[n] * (s32)(s16)r[m]); break;
        case I_CMPEQ: c->t = r[n] == r[m]; break;
        case I_CMPHS: c->t = r[n] >= r[m]; break;
        case I_CMPGE: c->t = (s32)r[n] >= (s32)r[m]; break;
        case I_CMPHI: c->t = r[n] > r[m]; break;
        case I_CMPGT: c->t = (s32)r[n] > (s32)r[m]; break;
        case I_DIV1: {
            u32 oq = (c->sr & SR_Q) != 0, M = (c->sr & SR_M) != 0, q = r[n] >> 31, t0;
            a = r[m]; r[n] = (r[n] << 1) | c->t; t0 = r[n];
            if (oq == M) { r[n] -= a; v = r[n] > t0; } else { r[n] += a; v = r[n] < t0; }
            q = q ^ v ^ M; c->t = q == M;
            c->sr = (c->sr & ~SR_Q) | (q ? SR_Q : 0); break; }
        case I_DMULU: { u64 p = (u64)r[n] * r[m]; c->mach = (u32)(p >> 32); c->macl = (u32)p; break; }
        case I_DMULS: { s64 p = (s64)(s32)r[n] * (s32)r[m]; c->mach = (u32)((u64)p >> 32); c->macl = (u32)p; break; }
        case I_SUB: r[n] -= r[m]; break;
        case I_SUBC: { u64 p = (u64)r[n] - r[m] - c->t; r[n] = (u32)p; c->t = (u32)(p >> 32) & 1; break; }
        case I_SUBV: v = r[n] - r[m]; c->t = ((r[n] ^ r[m]) & (r[n] ^ v)) >> 31; r[n] = v; break;
        case I_ADD: r[n] += r[m]; break;
        case I_ADDC: { u64 p = (u64)r[n] + r[m] + c->t; r[n] = (u32)p; c->t = (u32)(p >> 32); break; }
        case I_ADDV: v = r[n] + r[m]; c->t = (~(r[n] ^ r[m]) & (r[n] ^ v)) >> 31; r[n] = v; break;
        case I_SHLL: case I_SHAL: c->t = r[n] >> 31; r[n] <<= 1; break;
        case I_DT: c->t = --r[n] == 0; break;
        case I_SHLR: c->t = r[n] & 1; r[n] >>= 1; break;
        case I_SHAR: c->t = r[n] & 1; r[n] = (u32)((s32)r[n] >> 1); break;
        case I_CMPPZ: c->t = (s32)r[n] >= 0; break;
        case I_CMPPL: c->t = (s32)r[n] > 0; break;
        case I_ROTL: c->t = r[n] >> 31; r[n] = r[n] << 1 | c->t; break;
        case I_ROTR: c->t = r[n] & 1; r[n] = r[n] >> 1 | c->t << 31; break;
        case I_ROTCL: v = r[n] >> 31; r[n] = r[n] << 1 | c->t; c->t = v; break;
        case I_ROTCR: v = r[n] & 1; r[n] = r[n] >> 1 | c->t << 31; c->t = v; break;
#define PUSH(x) do { v = (x); wr32(c, r[n] - 4, v); CK; r[n] -= 4; } while (0)
#define POP(x) do { v = rd32(c, r[n]); CK; r[n] += 4; x = v; } while (0)
        case I_STSMMACH: PUSH(c->mach); break;
        case I_STSMMACL: PUSH(c->macl); break;
        case I_STSMPR: PUSH(c->pr); break;
        case I_STSMFPUL: FPU; PUSH(c->fpul); break;
        case I_STSMFPSCR: FPU; PUSH(c->fpscr); break;
        case I_STCMSGR: PRIV; PUSH(c->sgr); break;
        case I_STCMDBR: PRIV; PUSH(c->dbr); break;
        case I_STCMSR: PRIV; PUSH(get_sr(c)); break;
        case I_STCMGBR: PUSH(c->gbr); break;
        case I_STCMVBR: PRIV; PUSH(c->vbr); break;
        case I_STCMSSR: PRIV; PUSH(c->ssr); break;
        case I_STCMSPC: PRIV; PUSH(c->spc); break;
        case I_STCMRB: PRIV; PUSH(c->rb[m & 7]); break;
        case I_LDSMMACH: POP(c->mach); break;
        case I_LDSMMACL: POP(c->macl); break;
        case I_LDSMPR: POP(c->pr); break;
        case I_LDSMFPUL: FPU; POP(c->fpul); break;
        case I_LDSMFPSCR: FPU; POP(a); set_fpscr(c, a); break;
        case I_LDCMDBR: PRIV; POP(c->dbr); break;
        case I_LDCMSR: PRIV; NODS; POP(a); set_sr(c, a); break;
        case I_LDCMGBR: POP(c->gbr); break;
        case I_LDCMVBR: PRIV; POP(c->vbr); break;
        case I_LDCMSSR: PRIV; POP(c->ssr); break;
        case I_LDCMSPC: PRIV; POP(c->spc); break;
        case I_LDCMRB: PRIV; POP(c->rb[m & 7]); break;
        case I_SHLL2: r[n] <<= 2; break;
        case I_SHLL8: r[n] <<= 8; break;
        case I_SHLL16: r[n] <<= 16; break;
        case I_SHLR2: r[n] >>= 2; break;
        case I_SHLR8: r[n] >>= 8; break;
        case I_SHLR16: r[n] >>= 16; break;
        case I_LDSMACH: c->mach = r[n]; break;
        case I_LDSMACL: c->macl = r[n]; break;
        case I_LDSPR: c->pr = r[n]; break;
        case I_LDSFPUL: FPU; c->fpul = r[n]; break;
        case I_LDSFPSCR: FPU; set_fpscr(c, r[n]); break;
        case I_LDCDBR: PRIV; c->dbr = r[n]; break;
        case I_JSR: NODS; c->pr = cur + 4; DJ(r[n]); break;
        case I_JMP: NODS; DJ(r[n]); break;
        case I_TAS: v = rd8(c, r[n]); CK; wr8(c, r[n], v | 0x80); CK; c->t = v == 0; break;
        case I_SHAD: if ((s32)r[m] >= 0) r[n] <<= r[m] & 31; else if (r[m] & 31) r[n] = (u32)((s32)r[n] >> (32 - (r[m] & 31))); else r[n] = (u32)((s32)r[n] >> 31); break;
        case I_SHLD: if ((s32)r[m] >= 0) r[n] <<= r[m] & 31; else if (r[m] & 31) r[n] >>= 32 - (r[m] & 31); else r[n] = 0; break;
        case I_LDCSR: PRIV; NODS; set_sr(c, r[n]); break;
        case I_LDCGBR: c->gbr = r[n]; break;
        case I_LDCVBR: PRIV; c->vbr = r[n]; break;
        case I_LDCSSR: PRIV; c->ssr = r[n]; break;
        case I_LDCSPC: PRIV; c->spc = r[n]; break;
        case I_LDCRB: PRIV; c->rb[m & 7] = r[n]; break;
        case I_MOVLLD: v = rd32(c, r[m] + D4 * 4); CK; r[n] = v; break;
        case I_MOVBL: v = rd8(c, r[m]); CK; r[n] = (u32)(s8)v; break;
        case I_MOVWL: v = rd16(c, r[m]); CK; r[n] = (u32)(s16)v; break;
        case I_MOVLL: v = rd32(c, r[m]); CK; r[n] = v; break;
        case I_MOV: r[n] = r[m]; break;
        case I_MOVBP: v = rd8(c, r[m]); CK; r[m] += 1; r[n] = (u32)(s8)v; break;
        case I_MOVWP: v = rd16(c, r[m]); CK; r[m] += 2; r[n] = (u32)(s16)v; break;
        case I_MOVLP: v = rd32(c, r[m]); CK; r[m] += 4; r[n] = v; break;
        case I_NOT: r[n] = ~r[m]; break;
        case I_SWAPB: v = r[m]; r[n] = (v & 0xffff0000) | (v & 0xff) << 8 | ((v >> 8) & 0xff); break;
        case I_SWAPW: v = r[m]; r[n] = v >> 16 | v << 16; break;
        case I_NEGC: { u64 p = (u64)0 - r[m] - c->t; r[n] = (u32)p; c->t = (u32)(p >> 32) & 1; break; }
        case I_NEG: r[n] = 0u - r[m]; break;
        case I_EXTUB: r[n] = (u8)r[m]; break;
        case I_EXTUW: r[n] = (u16)r[m]; break;
        case I_EXTSB: r[n] = (u32)(s8)r[m]; break;
        case I_EXTSW: r[n] = (u32)(s16)r[m]; break;
        case I_ADDI: r[n] += SX8; break;
        case I_MOVBS4: wr8(c, r[m] + D4, r[0]); CK; break;
        case I_MOVWS4: wr16(c, r[m] + D4 * 2, r[0]); CK; break;
        case I_MOVBL4: v = rd8(c, r[m] + D4); CK; r[0] = (u32)(s8)v; break;
        case I_MOVWL4: v = rd16(c, r[m] + D4 * 2); CK; r[0] = (u32)(s16)v; break;
        case I_CMPIM: c->t = r[0] == SX8; break;
        case I_BT: NODS; if (c->t) { c->pc = cur + 4 + SX8 * 2; c->npc = c->pc + 2; } break;
        case I_BF: NODS; if (!c->t) { c->pc = cur + 4 + SX8 * 2; c->npc = c->pc + 2; } break;
        case I_BTS: NODS; if (c->t) c->npc = cur + 4 + SX8 * 2; c->nds = 1; break;
        case I_BFS: NODS; if (!c->t) c->npc = cur + 4 + SX8 * 2; c->nds = 1; break;
        case I_MOVWI: NODS; v = rd16(c, cur + 4 + D8 * 2); CK; r[n] = (u32)(s16)v; break;
        case I_MOVLI: NODS; v = rd32(c, (cur & ~3u) + 4 + D8 * 4); CK; r[n] = v; break;
        case I_MOVA: NODS; r[0] = (cur & ~3u) + 4 + D8 * 4; break;
        case I_BRA: NODS; DJ(cur + 4 + (u32)((s32)(op << 20) >> 19)); break;
        case I_BSR: NODS; c->pr = cur + 4; DJ(cur + 4 + (u32)((s32)(op << 20) >> 19)); break;
        case I_MOVBSG: wr8(c, c->gbr + D8, r[0]); CK; break;
        case I_MOVWSG: wr16(c, c->gbr + D8 * 2, r[0]); CK; break;
        case I_MOVLSG: wr32(c, c->gbr + D8 * 4, r[0]); CK; break;
        case I_MOVBLG: v = rd8(c, c->gbr + D8); CK; r[0] = (u32)(s8)v; break;
        case I_MOVWLG: v = rd16(c, c->gbr + D8 * 2); CK; r[0] = (u32)(s16)v; break;
        case I_MOVLLG: v = rd32(c, c->gbr + D8 * 4); CK; r[0] = v; break;
        case I_TRAPA: NODS; if (D8 == 2 && cur == sh4_idle_pc && c->r[4] == sh4_idle_r4) { c->idle = 1; sh4_stop(c); } c->tra = D8 << 2; c->expevt = 0x160; if (sh4_trace_exc) mach_exc(c, 0x160, cur); enter(c, 0x160, 0x100, cur + 2); break;
        case I_TSTI: c->t = !(r[0] & D8); break;
        case I_ANDI: r[0] &= D8; break;
        case I_XORI: r[0] ^= D8; break;
        case I_ORI: r[0] |= D8; break;
        case I_TSTB: v = rd8(c, c->gbr + r[0]); CK; c->t = !(v & D8); break;
        case I_ANDB: v = rd8(c, c->gbr + r[0]); CK; wr8(c, c->gbr + r[0], v & D8); CK; break;
        case I_XORB: v = rd8(c, c->gbr + r[0]); CK; wr8(c, c->gbr + r[0], v ^ D8); CK; break;
        case I_ORB: v = rd8(c, c->gbr + r[0]); CK; wr8(c, c->gbr + r[0], v | D8); CK; break;
        case I_MOVI: r[n] = SX8; break;
        /* FPU */
#define PRB (c->fpscr & FP_PR)
#define SZB (c->fpscr & FP_SZ)
        case I_FADD: FPU; if (PRB) sd(c, n, gd(c, n) + gd(c, m)); else sf(c, n, d2s(c, (double)gf(c, n) + gf(c, m))); break;
        case I_FSUB: FPU; if (PRB) sd(c, n, gd(c, n) - gd(c, m)); else sf(c, n, d2s(c, (double)gf(c, n) - gf(c, m))); break;
        case I_FMUL: FPU; if (PRB) sd(c, n, gd(c, n) * gd(c, m)); else sf(c, n, d2s(c, (double)gf(c, n) * gf(c, m))); break;
        case I_FDIV: FPU; if (PRB) sd(c, n, gd(c, n) / gd(c, m)); else sf(c, n, d2s(c, (double)gf(c, n) / gf(c, m))); break;
        case I_FCMPEQ: FPU; c->t = PRB ? gd(c, n) == gd(c, m) : gf(c, n) == gf(c, m); break;
        case I_FCMPGT: FPU; c->t = PRB ? gd(c, n) > gd(c, m) : gf(c, n) > gf(c, m); break;
#define FLD(ad) if (SZB) { a = rd32(c, ad); CK; b = rd32(c, (ad) + 4); CK; u32 *x = xd(c, n); x[0] = a; x[1] = b; } else { a = rd32(c, ad); CK; c->fr[n] = a; }
#define FST(ad) if (SZB) { u32 *x = xd(c, m); wr32(c, ad, x[0]); CK; wr32(c, (ad) + 4, x[1]); CK; } else { wr32(c, ad, c->fr[m]); CK; }
        case I_FMOVL0: FPU; FLD(r[m] + r[0]); break;
        case I_FMOVS0: FPU; FST(r[n] + r[0]); break;
        case I_FMOVL: FPU; FLD(r[m]); break;
        case I_FMOVP: FPU; FLD(r[m]); r[m] += SZB ? 8 : 4; break;
        case I_FMOVS: FPU; FST(r[n]); break;
        case I_FMOVM: FPU; b = SZB ? 8 : 4; v = r[n] - b; { u32 dd = b; FST(v); r[n] -= dd; } break;
        case I_FMOV: FPU; if (SZB) { u32 *x = xd(c, m), *y = xd(c, n); u32 x0 = x[0], x1 = x[1]; y[0] = x0; y[1] = x1; } else c->fr[n] = c->fr[m]; break;
        case I_FMAC: FPU; sf(c, n, d2s(c, (double)gf(c, 0) * gf(c, m) + gf(c, n))); break;
        case I_FSTS: FPU; c->fr[n] = c->fpul; break;
        case I_FLDS: FPU; c->fpul = c->fr[n]; break;
        case I_FLOAT: FPU; if (PRB) sd(c, n, (double)(s32)c->fpul); else sf(c, n, d2s(c, (double)(s32)c->fpul)); break;
        case I_FTRC: { FPU; double d = PRB ? gd(c, n) : (double)gf(c, n); c->fpul = d != d ? 0x80000000u : d >= 2147483647.0 ? 0x7fffffffu : d <= -2147483648.0 ? 0x80000000u : (u32)(s32)d; break; }
        case I_FNEG: FPU; c->fr[PRB ? n & 14 : n] ^= 0x80000000u; break;
        case I_FABS: FPU; c->fr[PRB ? n & 14 : n] &= 0x7fffffffu; break;
        case I_FSQRT: FPU; if (PRB) sd(c, n, sqrt(gd(c, n))); else sf(c, n, d2s(c, sqrt((double)gf(c, n)))); break;
        case I_FSRRA: FPU; sf(c, n, (float)(1.0 / sqrt((double)gf(c, n)))); break;
        case I_FLDI0: FPU; c->fr[n] = 0; break;
        case I_FLDI1: FPU; c->fr[n] = 0x3f800000; break;
        case I_FCNVSD: { FPU; float f; memcpy(&f, &c->fpul, 4); sd(c, n, (double)f); break; }
        case I_FCNVDS: { FPU; float f = d2s(c, gd(c, n)); memcpy(&c->fpul, &f, 4); break; }
        case I_FIPR: { FPU; int d = n & 12, s = (n & 3) << 2; double q = 0; for (int i = 0; i < 4; i++) q += (double)gf(c, d + i) * gf(c, s + i); sf(c, d + 3, d2s(c, q)); break; }
        case I_FTRV: { FPU; int d = n & 12; float x[16], y[4], z[4]; memcpy(x, c->xf, 64); for (int i = 0; i < 4; i++) y[i] = gf(c, d + i);
            for (int i = 0; i < 4; i++) z[i] = d2s(c, (double)x[i] * y[0] + (double)x[i + 4] * y[1] + (double)x[i + 8] * y[2] + (double)x[i + 12] * y[3]);
            for (int i = 0; i < 4; i++) sf(c, d + i, z[i]); break; }
        case I_FRCHG: FPU; set_fpscr(c, c->fpscr ^ FP_FR); break;
        case I_FSCHG: FPU; c->fpscr ^= FP_SZ; break;
        default: goto illegal;
        }
        continue;
    illegal: c->exc = ds ? 0x1a0 : 0x180; goto fault;
    fpudis: c->exc = ds ? 0x820 : 0x800;
    fault: {
            u32 code = c->exc; c->exc = 0; c->expevt = code; c->n_exc++;
            if (sh4_trace_exc && code != E_RMISS && code != E_WMISS) mach_exc(c, code, cur);
            enter(c, code, (code == E_RMISS || code == E_WMISS) ? 0x400 : 0x100, ds ? cur - 2 : cur);
        }
    }
}

void sh4_run(SH4 *c, int n) {
    static int once; if (!once) { init_dec(); dec[0] = I_NOP; /* the .init sections of the firmware are padded with 0000 and run through it */ once = 1; }
    u64 end = c->icount + n;
    while (c->icount < end && !c->halted && !c->idle) {          /* idle: mach_run skips to the next event */
        if (c->irq_level && !(c->sr & SR_BL) && (u32)c->irq_level > ((c->sr >> 4) & 15)) {
            c->sleeping = 0; c->intevt = c->irq_evt; c->n_irq++; enter(c, 0, 0x600, c->pc);
        } else if (c->sleeping) { if (c->irq_level) c->sleeping = 0; else return; }
        c->slice = c->left = (int)(end - c->icount);
        run_slice(c);
        c->icount += c->slice - c->left; c->slice = c->left = 0;
    }
}
