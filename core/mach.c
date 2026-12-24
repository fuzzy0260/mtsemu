/* MTS-250A board: SH7760 on-chip peripherals, NOR flash, RAM */
#include "mach.h"
#include "coral.h"
#include "dev.h"
#include <stdlib.h>
#include <string.h>
SH4 cpu; u8 *ram, *flash; int log_mmio;
void (*uart_out)(int, u8);
#define NOW sh4_now(&cpu)

/* ---- plain storage for registers that need no behaviour, with a one-time log ---- */
#define NREG 8192
static struct { u32 a, v; u32 nr, nw; } regs[NREG];
u64 idle_skipped;
static int nreg;
static int reg_find(u32 a) {
    u32 h = (a * 2654435761u) >> 19;
    while (regs[h].a && regs[h].a != a) h = (h + 1) & (NREG - 1);
    if (!regs[h].a) { if (nreg >= NREG - 16) { fprintf(stderr, "register table full at %08x\n", a); exit(2); } nreg++; }
    regs[h].a = a; return (int)h;
}
static u32 st_rd(u32 a, int size) {
    int i = reg_find(a); if (!regs[i].nr++ && log_mmio ) fprintf(stderr, "[mmio rd%d %08x -> %x pc=%08x]\n", size * 8, a, regs[i].v, cpu.pc);
    return regs[i].v;
}
static void st_wr(u32 a, int size, u32 v) {
    int i = reg_find(a); if (!regs[i].nw++ && log_mmio ) fprintf(stderr, "[mmio wr%d %08x <- %x pc=%08x]\n", size * 8, a, v, cpu.pc);
    regs[i].v = v;
}

/* ---- interrupt controller ---- */
static struct { u16 evt; u8 preg, pshift; s8 mreg, mbit; u8 on; } src[] = {
    /* evt, priority register (0-3 IPRA-D, 4-7 INTPRI00-0C), shift, mask register, bit */
    { 0x240, 3, 12, -1, 0 }, { 0x2a0, 3, 8, -1, 0 }, { 0x300, 3, 4, -1, 0 }, { 0x360, 3, 0, -1, 0 },
    { 0x400, 0, 12, -1, 0 }, { 0x420, 0, 8, -1, 0 }, { 0x440, 0, 4, -1, 0 }, { 0x460, 0, 4, -1, 0 }, { 0x560, 1, 12, -1, 0 },
    { 0x620, 2, 12, -1, 0 }, { 0x640, 2, 8, -1, 0 }, { 0x660, 2, 8, -1, 0 }, { 0x680, 2, 8, -1, 0 }, { 0x6a0, 2, 8, -1, 0 }, { 0x780, 2, 8, -1, 0 }, { 0x7a0, 2, 8, -1, 0 }, { 0x7c0, 2, 8, -1, 0 }, { 0x7e0, 2, 8, -1, 0 }, { 0x6c0, 2, 8, -1, 0 },
    { 0x800, 4, 28, 0, 31 }, { 0x820, 4, 24, 0, 30 }, { 0x840, 4, 20, 0, 29 }, { 0x860, 4, 16, 0, 28 },
    { 0x900, 5, 28, 0, 25 }, { 0x920, 5, 24, 0, 24 }, { 0x940, 5, 20, 0, 23 }, { 0x960, 5, 16, 0, 22 }, { 0x980, 5, 12, 0, 21 }, { 0x9a0, 5, 8, 0, 20 }, { 0x9c0, 5, 4, 0, 19 }, { 0x9e0, 5, 0, 0, 18 },
    { 0xa00, 6, 28, 0, 17 }, { 0xa20, 6, 24, 0, 16 }, { 0xa80, 6, 20, 0, 14 }, { 0xaa0, 6, 20, 0, 13 }, { 0xac0, 6, 20, 0, 12 },
    { 0x880, 6, 16, 0, 11 }, { 0x8a0, 6, 16, 0, 10 }, { 0x8c0, 6, 16, 0, 9 }, { 0x8e0, 6, 16, 0, 8 },
    { 0xb00, 6, 12, 0, 7 }, { 0xb20, 6, 12, 0, 6 }, { 0xb40, 6, 12, 0, 5 }, { 0xb60, 6, 12, 0, 4 },
    { 0xb80, 6, 8, 0, 3 }, { 0xba0, 6, 8, 0, 2 }, { 0xbc0, 6, 8, 0, 1 }, { 0xbe0, 6, 8, 0, 0 },
    { 0xc80, 6, 0, 1, 19 }, { 0xf80, 7, 4, 1, 1 }, { 0xfa0, 7, 0, 1, 0 },
};
#define NSRC ((int)(sizeof src / sizeof src[0]))
static u32 ipr[8], intmsk[2] = { 0xffffffff, 0xffffffff }, icr;
static u32 ext_on, ext_mask = 0x7fff;     /* board controller: request lines 0-14, coded onto the IRL pins as level 15-n */
void irq_update(void) {
    int best = 0; u32 ev = 0;
    { u32 q = ext_on & ~ext_mask; if (q) { int n = 0; while (!(q >> n & 1)) n++; best = 15 - n; ev = 0x200 + n * 0x20; } }
    for (int i = 0; i < NSRC; i++) if (src[i].on) {
        if (src[i].mreg >= 0 && (intmsk[src[i].mreg] >> src[i].mbit & 1)) continue;
        int l = (ipr[src[i].preg] >> src[i].pshift) & 15;
        if (l > best) { best = l; ev = src[i].evt; }
    }
    if (best != cpu.irq_level || ev != cpu.irq_evt) { cpu.irq_level = best; cpu.irq_evt = ev; if (best) sh4_stop(&cpu); }
}
void irq_set(int evt, int on) {
    for (int i = 0; i < NSRC; i++) if (src[i].evt == evt) { if (src[i].on != on) { src[i].on = (u8)on; irq_update(); } return; }
    fprintf(stderr, "irq_set: unknown source %x\n", evt);
}

/* ---- timers ---- */
static struct { u32 cor, cnt; u16 cr; u64 t0; } tmu[3]; static u8 tstr;
static u64 tdiv(int i) { static const int d[8] = { 4, 16, 64, 256, 1024, 1024, 1024, 1024 }; return (u64)d[tmu[i].cr & 7] * IPP; }
static void tmu_sync(int i) {
    u64 now = NOW; if (!(tstr >> i & 1)) { tmu[i].t0 = now; return; }
    u64 k = (now - tmu[i].t0) / tdiv(i); tmu[i].t0 += k * tdiv(i);
    if (k > tmu[i].cnt) { k -= (u64)tmu[i].cnt + 1; tmu[i].cnt = tmu[i].cor - (u32)(k % ((u64)tmu[i].cor + 1)); tmu[i].cr |= 0x100; }
    else tmu[i].cnt -= (u32)k;
    irq_set(0x400 + i * 0x20, (tmu[i].cr & 0x120) == 0x120);
}
static u64 tmu_next(void) {
    u64 n = NOW + SEC / 100;
    for (int i = 0; i < 3; i++) if (tstr >> i & 1) { u64 e = tmu[i].t0 + ((u64)tmu[i].cnt + 1) * tdiv(i); if (e < n) n = e; }
    return n;
}
static u32 tmu_rd(u32 a) {
    u32 o = a & 0xff; if (o == 4) return tstr; if (o == 0) return 0;
    if (o >= 8 && o < 0x2c) { int i = (o - 8) / 12; tmu_sync(i); switch ((o - 8) % 12) { case 0: return tmu[i].cor; case 4: return tmu[i].cnt; default: return tmu[i].cr; } }
    return 0;
}
static void tmu_wr(u32 a, u32 v) {
    u32 o = a & 0xff;
    if (o == 4) { for (int i = 0; i < 3; i++) tmu_sync(i); tstr = v & 7; sh4_stop(&cpu); return; }
    if (o >= 8 && o < 0x2c) { int i = (o - 8) / 12; tmu_sync(i);
        switch ((o - 8) % 12) { case 0: tmu[i].cor = v; break; case 4: tmu[i].cnt = v; break;
        default: tmu[i].cr = (u16)((v & 0x3f) | (tmu[i].cr & v & 0x100)); irq_set(0x400 + i * 0x20, (tmu[i].cr & 0x120) == 0x120); }
        sh4_stop(&cpu); }
}

/* ---- SCIF 0-2 ---- */
static struct { u16 smr, brr, scr, fcr, sptr, lsr; u16 sr; u8 rx[4096]; int rh, rt; } scif[3];
static const u16 scif_evt[3] = { 0x880, 0xb00, 0xb80 };
static int rxn(int p) { return (scif[p].rt - scif[p].rh) & 4095; }
static void scif_irq(int p) {
    int rx = rxn(p) > 0;
    irq_set(scif_evt[p] + 0x20, rx && (scif[p].scr & 0x40));
    irq_set(scif_evt[p] + 0x60, (scif[p].scr & 0xa0) == 0xa0);
}
int mach_listening(int p) { return (scif[p].scr & 0x50) == 0x50; }   /* receiver and its interrupt are on */
void mach_key(int p, const char *s, int n) { while (n--) { scif[p].rx[scif[p].rt] = (u8)*s++; scif[p].rt = (scif[p].rt + 1) & 4095; } scif_irq(p); }
static u32 scif_rd(int p, u32 o) {
    int n = rxn(p); if (n > 128) n = 128;
    switch (o) {
    case 0x00: return scif[p].smr; case 0x04: return scif[p].brr; case 0x08: return scif[p].scr;
    case 0x10: return 0x60 | (n ? 3 : 0);
    case 0x14: { u8 v = 0; if (n) { v = scif[p].rx[scif[p].rh]; scif[p].rh = (scif[p].rh + 1) & 4095; scif_irq(p); } return v; }
    case 0x18: return scif[p].fcr; case 0x1c: return 0; case 0x20: return n; case 0x24: return scif[p].sptr; case 0x28: return 0;
    }
    return 0;
}
static void scif_wr(int p, u32 o, u32 v) {
    switch (o) {
    case 0x00: scif[p].smr = (u16)v; break; case 0x04: scif[p].brr = (u16)v; break; case 0x08: scif[p].scr = (u16)v; scif_irq(p); break;
    case 0x0c: if (uart_out) uart_out(p, (u8)v); break;
    case 0x18: scif[p].fcr = (u16)v; if (v & 2) { scif[p].rh = scif[p].rt; scif_irq(p); } break; case 0x24: scif[p].sptr = (u16)v; break;
    }
}

/* ---- 16C754 UARTs on the external bus, registers 4 bytes apart ---- */
static const struct { u32 base; int irq; } xub[5] = { { 0x11000000, 4 }, { 0x11400000, 7 }, { 0x11800000, 8 }, { 0x12000000, 9 }, { 0x12400000, 11 } };
static struct { u8 ier, fcr, lcr, mcr, scr, dll, dlm, efr; u8 rx[4096]; int rh, rt; u8 thri; } xu[5];
static int xrx(int i) { return (xu[i].rt - xu[i].rh) & 4095; }
static void xu_irq(int i) { ext_irq(xub[i].irq, ((xu[i].ier & 1) && xrx(i)) || ((xu[i].ier & 2) && xu[i].thri)); }
static int xu_find(u32 a) { for (int i = 0; i < 5; i++) if ((a & 0xffffff00u) == xub[i].base) return i; return -1; }
static u32 xu_rd(int i, u32 o) {
    u32 v = 0; int dl = xu[i].lcr & 0x80;
    switch (o >> 2) {
    case 0: if (dl) return xu[i].dll; if (xrx(i)) { v = xu[i].rx[xu[i].rh]; xu[i].rh = (xu[i].rh + 1) & 4095; xu_irq(i); } return v;
    case 1: return dl ? xu[i].dlm : xu[i].ier;
    case 2: if (xu[i].lcr == 0xbf) return xu[i].efr; v = (xu[i].fcr & 1) ? 0xc0 : 0; if ((xu[i].ier & 1) && xrx(i)) return v | 4; if ((xu[i].ier & 2) && xu[i].thri) { xu[i].thri = 0; xu_irq(i); return v | 2; } return v | 1;
    case 3: return xu[i].lcr; case 4: return xu[i].mcr; case 5: return 0x60 | (xrx(i) ? 1 : 0); case 6: return 0xb0; default: return xu[i].scr;
    }
}
static void xu_wr(int i, u32 o, u32 v) {
    int dl = xu[i].lcr & 0x80; v &= 0xff;
    switch (o >> 2) {
    case 0: if (dl) { xu[i].dll = (u8)v; return; } if (xu[i].mcr & 0x10) { xu[i].rx[xu[i].rt] = (u8)v; xu[i].rt = (xu[i].rt + 1) & 4095; } else if (uart_out) uart_out(4 + i, (u8)v); xu[i].thri = 1; xu_irq(i); return;
    case 1: if (dl) { xu[i].dlm = (u8)v; return; } if (!(xu[i].ier & 2) && (v & 2)) xu[i].thri = 1; xu[i].ier = (u8)v; xu_irq(i); return;
    case 2: if (xu[i].lcr == 0xbf) { xu[i].efr = (u8)v; return; } xu[i].fcr = (u8)v; if (v & 2) { xu[i].rh = xu[i].rt; xu_irq(i); } return;
    case 3: xu[i].lcr = (u8)v; return; case 4: xu[i].mcr = (u8)v; return; case 7: xu[i].scr = (u8)v; return;
    }
}
void ext_irq(int n, int on) {
    u32 o = ext_on; ext_on = (o & ~(1u << n)) | (u32)(on != 0) << n; if (o != ext_on) irq_update();
}

/* ---- USB host (OHCI) with nothing plugged in; 8 KB shared memory at fe341000 ---- */
static u32 oh[32]; static u8 ohmem[0x2000]; static u64 oh_t;
static void ohci_tick(void) {
    if ((oh[1] & 0xc0) != 0x80) { oh_t = NOW; return; }
    u64 n = (NOW - oh_t) / (SEC / 1000); if (!n) return; oh_t += n * (SEC / 1000);
    u32 f = oh[15]; oh[15] = (f + (u32)n) & 0xffff; oh[3] |= 4; if ((f ^ oh[15]) & 0x8000) oh[3] |= 0x20;
    u32 h = oh[6] - 0xfe341000u; if ((oh[6] & 0x1fffffff) >= 0x1e341000 && h < 0x1f00) *(u32 *)(ohmem + h + 0x80) = oh[15];
}
static void ohci_irq(void) { irq_set(0xa00, (oh[4] >> 31) && (oh[3] & oh[4] & 0x7fffffff)); }
static u32 ohci_rd(u32 o) {
    int i = (o >> 2) & 31; ohci_tick(); ohci_irq();
    switch (i) { case 0: return 0x10; case 5: return oh[4]; case 14: return (oh[13] & 0x3fff) - (u32)((NOW - oh_t) * (oh[13] & 0x3fff) / (SEC / 1000 + 1)); case 18: return (oh[18] & ~0xffu) | 1; case 20: return 0; case 21: case 22: return 0x100; }
    return oh[i];
}
static void ohci_wr(u32 o, u32 v) {
    int i = (o >> 2) & 31; ohci_tick();
    switch (i) { case 2: if (v & 1) { memset(oh, 0, sizeof oh); oh[1] = 0xc0; oh[13] = 0x2edf; } break;
    case 3: oh[3] &= ~v; break; case 4: oh[4] |= v; break; case 5: oh[4] &= ~v; break; case 15: case 14: case 20: case 21: case 22: break; default: oh[i] = v; }
    ohci_irq();
}

/* ---- NOR flash: two 16-bit AMD command set chips on a 32-bit bus ---- */
static int fl_mode, fl_cyc, fl_unlock;     /* mode 0 array, 1 autoselect, 2 CFI, 3 program */
static u32 fl_eraseunit = 0x20000; static int log_flash;
static const u8 cfi[] = { 'Q','R','Y',2,0,0x40,0,0,0,0,0, 0x27,0x36,0,0, 4,0,10,0, 5,0,4,0 };
static u32 flash_rd(u32 pa, int size) {
    u32 w = *(u32 *)(flash + (pa & ~3u)), idx = (pa >> 2) & 0xff;
    if (fl_mode == 1) { u32 v = 0; switch (idx) { case 0: v = 0x0001; break; case 1: v = 0x227e; break; case 14: v = 0x2210; break; case 15: v = 0x2200; break; } w = v * 0x10001u; }
    else if (fl_mode == 2) {
        u32 v = 0;
        if (idx >= 0x10 && idx < 0x10 + sizeof cfi) v = cfi[idx - 0x10];
        u32 es = fl_eraseunit / 2, nb = FLASH_SIZE / fl_eraseunit;
        switch (idx) { case 0x27: v = 25; break; case 0x28: v = 1; break; case 0x29: v = 0; break; case 0x2a: v = 5; break; case 0x2b: v = 0; break; case 0x2c: v = 1; break;
        case 0x2d: v = (nb - 1) & 255; break; case 0x2e: v = (nb - 1) >> 8; break; case 0x2f: v = (es >> 8) & 255; break; case 0x30: v = es >> 16; break;
        case 0x40: v = 'P'; break; case 0x41: v = 'R'; break; case 0x42: v = 'I'; break; case 0x43: v = '1'; break; case 0x44: v = '3'; break; }
        w = v * 0x10001u;
    }
    w >>= (pa & 3) * 8; return size == 4 ? w : size == 2 ? w & 0xffff : w & 0xff;
}
static void fl_set(int m) { if ((fl_mode != 0) != (m != 0)) sh4_flush(&cpu); fl_mode = m; }
static void flash_wr(u32 pa, int size, u32 v) {
    static int bst; static u32 bn, bsa;      /* write buffer: 1 = expects the count, 2 = data, 3 = confirm */
    if (bst) {
        if (log_flash) { log_flash--; fprintf(stderr, "[flash wb%d %08x <- %08x]\n", size * 8, pa, v); }
        if (bst == 1) { bn = (v & 0xffff) + 1; bst = 2; return; }
        if (bst == 2) { if (size == 4) *(u32 *)(flash + (pa & ~3u)) &= v; else if (size == 2) *(u16 *)(flash + (pa & ~1u)) &= (u16)v; else flash[pa] &= (u8)v; if (!--bn) bst = 3; return; }
        bst = 0; if ((v & 0xff) != 0x29) fprintf(stderr, "[flash: buffer write not confirmed, %x]\n", v); (void)bsa; return;
    }
    if (size == 4 && v == 0x00250025 && fl_cyc == 2) { fl_cyc = 0; bst = 1; bsa = pa; return; }
    u32 c = v & 0xff, idx = (pa >> 2) & 0xfff;
    if (log_flash) { fprintf(stderr, "[flash wr%d %08x <- %08x pc=%08x]\n", size * 8, pa, v, cpu.pc); log_flash--; }
    if (fl_mode == 3) {
        if (size == 4) *(u32 *)(flash + pa) &= v; else if (size == 2) *(u16 *)(flash + pa) &= (u16)v; else flash[pa] &= (u8)v;
        fl_mode = 0; fl_cyc = 0; return;
    }
    if (size != 4 || (v >> 16) != (v & 0xffff)) { fl_cyc = 0; return; }   /* both chips must see the command */
    if (fl_unlock) {            /* unlock bypass */
        if (c == 0xa0) { fl_mode = 3; return; } if (c == 0x90) return; if (c == 0x00 || c == 0xf0) { fl_unlock = 0; fl_set(0); return; }
    }
    if (c == 0xf0) { fl_cyc = 0; fl_set(0); return; }
    if (fl_cyc == 0 && c == 0x98 && (idx & 0xff) == 0x55) { fl_set(2); return; }
    if ((fl_cyc % 3) == 0 && c == 0xaa && (idx & 0x7ff) == 0x555) { fl_cyc++; return; }
    if ((fl_cyc % 3) == 1 && c == 0x55 && (idx & 0x7ff) == 0x2aa) { fl_cyc++; return; }
    if (fl_cyc == 2) {
        if (c == 0x90) { fl_cyc = 0; fl_set(1); return; }
        if (c == 0xa0) { fl_cyc = 0; fl_mode = 3; return; }
        if (c == 0x20) { fl_cyc = 0; fl_unlock = 1; return; }
        if (c == 0x80) { fl_cyc = 3; return; }
    }
    if (fl_cyc == 5) {
        if (c == 0x30) memset(flash + (pa & ~(fl_eraseunit - 1)), 0xff, fl_eraseunit);
        else if (c == 0x10) memset(flash, 0xff, FLASH_SIZE);
        fl_cyc = 0; return;
    }
    fl_cyc = 0;
}

/* ---- RTC: BCD calendar that follows the instruction clock ---- */
static s64 rtc_off = 1199145600;      /* 2008-01-01, seconds at emulated time 0 */
static u32 bcd(u32 v) { return v / 10 << 4 | v % 10; }
static void civil(s64 z, int *y, int *m, int *d) {
    z += 719468; s64 era = z / 146097; unsigned doe = (unsigned)(z - era * 146097), yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365, doy = doe - (365 * yoe + yoe / 4 - yoe / 100), mp = (5 * doy + 2) / 153;
    *d = doy - (153 * mp + 2) / 5 + 1; *m = mp < 10 ? mp + 3 : mp - 9; *y = (int)(yoe + era * 400) + (*m <= 2);
}
static u32 rtc_rd(u32 o) {
    u64 t = NOW; s64 s = rtc_off + (s64)(t / SEC); int y, m, d; civil(s / 86400, &y, &m, &d);
    switch (o) { case 0x00: return (u32)(t % SEC * 128 / SEC); case 0x04: return bcd((u32)(s % 60)); case 0x08: return bcd((u32)(s / 60 % 60)); case 0x0c: return bcd((u32)(s / 3600 % 24));
    case 0x10: return (u32)((s / 86400 + 4) % 7); case 0x14: return bcd(d); case 0x18: return bcd(m); case 0x1c: return bcd(y / 100) << 8 | bcd(y % 100); }
    return 0;
}

/* ---- bus ---- */
u8 *mach_ptr(u32 pa, int write) {
    if (pa >= RAM_BASE && pa < RAM_BASE + RAM_SIZE) return ram + (pa - RAM_BASE);
    if (pa < FLASH_SIZE && !write && !fl_mode) return flash + pa;
    if (pa >= CORAL_BASE && pa < CORAL_REGS) return vram + (pa - CORAL_BASE);
    return 0;
}
static u32 wdt[2];
extern u64 n_mmio;
int alt_level = 1;                 /* alternator input, port 0xfe400048 bit 1 */
u32 mach_rd(u32 a, int size) {
    n_mmio++;
    if (a < FLASH_SIZE) return flash_rd(a, size);
    if (a >= CORAL_REGS && a < CORAL_END) return coral_rd(a, size);
    if (a >= 0xfe600000u && a < 0xfe630000u) return scif_rd((a >> 16) & 3, a & 0xff);
    if ((a & 0xffffff00u) == 0xffd80000u) return tmu_rd(a);
    if (a >= 0xfe340000u && a < 0xfe340080u) return ohci_rd(a & 0x7f);
    if (a >= 0xfe341000u && a < 0xfe343000u) { u8 *p = ohmem + (a - 0xfe341000u); return size == 4 ? *(u32 *)p : size == 2 ? *(u16 *)p : *p; }
    if (a >= 0xffc80000u && a < 0xffc80020u) return rtc_rd(a & 0xff);
    switch (a) {
    case 0x13800000: return ext_mask & 0xff; case 0x13800004: return ext_mask >> 8;
    case 0xffd00000: return icr; case 0xffd00004: case 0xffd00008: case 0xffd0000c: case 0xffd00010: return ipr[(a - 0xffd00004) >> 2];
    case 0xfe080000: case 0xfe080004: case 0xfe080008: case 0xfe08000c: return ipr[4 + ((a >> 2) & 3)];
    case 0xfe080040: return intmsk[0]; case 0xfe080044: return intmsk[1];
    case 0xff80001c: return (u32)((NOW / (IPP * 16)) & 0xff);     /* RTCNT */
    case 0xff800028: return (u32)((NOW / (IPP * 512)) & 0x3ff);   /* RFCR */
    }
    { u32 dv; if (dev_rd(a, size, &dv)) return dv; }
    { int u = xu_find(a); if (u >= 0) return xu_rd(u, a & 0xff); }
    if (a == 0xfe400048u) return (st_rd(a, size) & ~2u) | (alt_level ? 2 : 0);
    return st_rd(a, size);
}
void mach_wr(u32 a, int size, u32 v) {
    n_mmio++;
    if (a < FLASH_SIZE) { flash_wr(a, size, v); return; }
    if (a >= CORAL_REGS && a < CORAL_END) { coral_wr(a, size, v); return; }
    if (a >= 0xfe600000u && a < 0xfe630000u) { scif_wr((a >> 16) & 3, a & 0xff, v); return; }
    if ((a & 0xffffff00u) == 0xffd80000u) { tmu_wr(a, v); return; }
    if (a >= 0xfe340000u && a < 0xfe340080u) { ohci_wr(a & 0x7f, v); return; }
    if (a >= 0xfe341000u && a < 0xfe343000u) { u8 *p = ohmem + (a - 0xfe341000u); if (size == 4) *(u32 *)p = v; else if (size == 2) *(u16 *)p = (u16)v; else *p = (u8)v; return; }
    switch (a) {
    case 0x13800000: { static u32 seen; u32 nw = ~v & 0xff & ~seen; if (nw) { seen |= nw; fprintf(stderr, "[board irq mask opens %x]\n", nw); } } ext_mask = (ext_mask & 0x7f00) | (v & 0xff); irq_update(); return; case 0x13800004: { static u32 seen; u32 nw = ~v & 0x7f & ~seen; if (nw) { seen |= nw; fprintf(stderr, "[board irq mask opens %x]\n", nw << 8); } } ext_mask = (ext_mask & 0xff) | (v & 0x7f) << 8; irq_update(); return;
    case 0xffd00000: icr = v; return; case 0xffd00004: case 0xffd00008: case 0xffd0000c: case 0xffd00010: ipr[(a - 0xffd00004) >> 2] = v & 0xffff; irq_update(); return;
    case 0xfe080000: case 0xfe080004: case 0xfe080008: case 0xfe08000c: ipr[4 + ((a >> 2) & 3)] = v; irq_update(); return;
    case 0xfe080040: intmsk[0] |= v; irq_update(); return; case 0xfe080044: intmsk[1] |= v; irq_update(); return;
    case 0xfe080060: intmsk[0] &= ~v; irq_update(); return; case 0xfe080064: intmsk[1] &= ~v; irq_update(); return;
    }
    if (dev_wr(a, size, v)) return;
    { int u = xu_find(a); if (u >= 0) { xu_wr(u, a & 0xff, v); return; } }
    st_wr(a, size, v);
}

int mach_init(const char *path) {
    ram = calloc(RAM_SIZE + 64, 1); flash = malloc(FLASH_SIZE); memset(flash, 0xff, FLASH_SIZE);
    FILE *f = fopen(path, "rb"); if (!f) return 0; size_t n = fread(flash, 1, FLASH_SIZE, f); fclose(f);
    if (n > 0x200006 && flash[0x200004] >= 16 && flash[0x200004] <= 20) fl_eraseunit = 1u << flash[0x200004];
    for (int i = 0; i < 3; i++) tmu[i].cor = tmu[i].cnt = 0xffffffff;
    if (getenv("LOGFLASH")) log_flash = atoi(getenv("LOGFLASH"));
    coral_init(); if (getenv("LOGDEV")) log_dev = atoi(getenv("LOGDEV")); if (getenv("LOGCORAL")) log_coral = atoi(getenv("LOGCORAL"));
    sh4_reset(&cpu); return 1;
}
u64 n_loop, n_mmio;
void mach_run(u64 until) {
    while (cpu.icount < until) {
        n_loop++;
        for (int i = 0; i < 3; i++) tmu_sync(i);
        ohci_tick(); ohci_irq(); dev_tick();
        u64 n = tmu_next(), dn = dev_next(); if (dn < n) n = dn; if (oh[4] & 4 && n > NOW + SEC / 1000) n = NOW + SEC / 1000; if (n > until) n = until; if (n <= cpu.icount) n = cpu.icount + 1;
        u64 b = cpu.icount; sh4_run(&cpu, (int)(n - b));
        if (cpu.sleeping && !cpu.irq_level && cpu.icount < n) cpu.icount = n;
        if (cpu.idle) { cpu.idle = 0; if (!cpu.irq_level && cpu.icount < n) { idle_skipped += n - cpu.icount; cpu.icount = n; } }
        if (cpu.halted) return; (void)b;
    }
}

/* ---- whole-machine snapshot ---- */
static FILE *snf; static int snbad;
static void sn_w(void *p, size_t n) { if (fwrite(p, 1, n, snf) != n) snbad = 1; }
static void sn_r(void *p, size_t n) { if (fread(p, 1, n, snf) != n) snbad = 1; }
#define S(x) f(&x, sizeof x)
static void snap_all(void (*f)(void *, size_t)) {
    f(ram, RAM_SIZE); f(flash, FLASH_SIZE); S(cpu); S(regs); S(nreg); S(ipr); S(intmsk); S(icr); S(ext_on); S(ext_mask); S(tmu); S(tstr); S(scif); S(xu); S(oh); S(ohmem); S(oh_t);
    for (int i = 0; i < (int)(sizeof src / sizeof src[0]); i++) S(src[i].on);
    S(fl_mode); S(fl_cyc); S(fl_unlock); S(fl_eraseunit); S(rtc_off); S(wdt); coral_snap(f); dev_snap(f);
}
int mach_save(const char *path) { snf = fopen(path, "wb"); if (!snf) return 0; snbad = 0; snap_all(sn_w); if (fclose(snf)) snbad = 1; return !snbad; }
int mach_load(const char *path) { snf = fopen(path, "rb"); if (!snf) return 0; snbad = 0; snap_all(sn_r); if (fgetc(snf) != EOF) snbad = 1; fclose(snf); sh4_flush(&cpu); cpu.ihost = 0; cpu.ipage = 1; irq_update(); return !snbad; }
/* power cycle: mach_mark() keeps a copy of the state right after mach_init, mach_cold() goes back to it. Flash keeps its contents. */
static struct { void *p; size_t n; } mk[256]; static int mkn, mki;
static void mk_w(void *p, size_t n) { if (mkn < 256) { mk[mkn].n = n; mk[mkn].p = n < 0x1000000 ? malloc(n) : 0; if (mk[mkn].p) memcpy(mk[mkn].p, p, n); mkn++; } }
static void mk_r(void *p, size_t n) { if (mki < mkn) { if (mk[mki].p) memcpy(p, mk[mki].p, n); else if (p != flash) memset(p, 0, n); mki++; } }
void mach_mark(void) { mkn = 0; snap_all(mk_w); }
void mach_cold(void) { mki = 0; snap_all(mk_r); sh4_flush(&cpu); cpu.ihost = 0; cpu.ipage = 1; irq_update(); }
