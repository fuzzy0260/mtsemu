/* Fujitsu Coral (MB8629x) graphics controller: display layers, host registers, draw engine */
#include "coral.h"
#include <stdio.h>
#include <stdlib.h>
#include <math.h>
#include <string.h>
u8 *vram; int log_coral;
static u8 rg[0x40000];              /* registers from 1fc0000 */
#define R32(o) (*(u32 *)(rg + (o)))
#define R16(o) (*(u16 *)(rg + (o)))
#define DISP 0x10000
#define DRAW 0x30000
#define GEO  0x38000
#define VMASK 0x01ffffffu
void coral_init(void) { vram = calloc(0x02000000 + 64, 1); }

/* ---- display list ---- */
static void dl_word(u32 w);

static u32 ist, line_t; static u64 vs_t; void irq_set(int evt, int on); extern u64 coral_now(void), coral_frame_len(void);
static void ci_irq(void) { irq_set(0x820, (ist & R32(0x24)) != 0); }
void coral_tick(void) { u64 n = coral_now(), f = coral_frame_len(); if (n - vs_t >= f) { vs_t = n - (n - vs_t) % f; ist |= 0xc; ci_irq(); } }
u64 coral_next(void) { return vs_t + coral_frame_len(); }
u32 coral_rd(u32 a, int size) {
    u32 o = a - CORAL_REGS, v;
    switch (o & ~3u) {
    case 0x20: coral_tick(); v = ist; break;
    case DRAW + 0x404: v = 2; break;                     /* IFSR: FIFO empty */
    case DRAW + 0x408: v = 0x80; break;                  /* IFCNT: free entries */
    case DRAW + 0x40c: case DRAW + 0x410: case DRAW + 0x414: case DRAW + 0x418: v = 0; break;   /* engines idle */
    case DRAW + 0x400: v = 0x00008000 | 0x4000; break;   /* CTR */
    default: v = R32(o & 0x3fffc); break;
    }
    if (log_coral > 0 && o < 0x10000) { fprintf(stderr, "[coral rd%d %05x -> %x]\n", size * 8, o, v); log_coral--; }
    v >>= (o & 3) * 8; return size == 4 ? v : size == 2 ? v & 0xffff : v & 0xff;
}
void coral_wr(u32 a, int size, u32 v) {
    u32 o = a - CORAL_REGS;
    if (log_coral > 0 && !(o >= DISP + 0x400 && o < DISP + 0x2000)) { fprintf(stderr, "[coral wr%d %05x <- %x]\n", size * 8, o, v); log_coral--; }
    if ((o & ~3u) == 0x20) { u32 sh = (o & 3) * 8, m = size == 4 ? ~0u : ((1u << size * 8) - 1) << sh; ist &= (v << sh) | ~m; ci_irq(); return; }
    if (o >= GEO && o < GEO + 0x800 && (o & 0x7ff) >= 0x400) { dl_word(v); return; }
    if (o >= DRAW + 0x4a0 && o < DRAW + 0x4b0) { dl_word(v); return; }
    if (size == 4) R32(o & 0x3fffc) = v; else if (size == 2) R16(o & 0x3fffe) = (u16)v; else rg[o & 0x3ffff] = (u8)v;
    if ((o & ~3u) == 0x24) ci_irq();
    if (o == 0x48 || o == 0x40) { /* LSTA/LSA local display list transfer */
        if (o == 0x48 && (v & 1)) { if (log_coral > 0) { u32 *q = (u32 *)(vram + (R32(0x40) & VMASK)); int nn = (int)R32(0x44); fprintf(stderr, "[list %x n=%d]", R32(0x40), nn); for (int k = 0; k < 24; k++) fprintf(stderr, " %08x", q[k]); fprintf(stderr, " ..."); for (int k = nn - 6; k < nn; k++) fprintf(stderr, " %08x", q[k]); fprintf(stderr, "\n"); } u32 s = R32(0x40) & VMASK, n = R32(0x44); while (n--) { dl_word(*(u32 *)(vram + s)); s = (s + 4) & VMASK; } }
        R32(0x48) = 0; }
}

/* draw frame access */
#define DR(o) R32(DRAW + (o))
static int clip(int x, int y) {
    u32 m = DR(0x420);
    if ((m & 0x100) && (x < (int)(DR(0x454) & 0xfff) || x > (int)(DR(0x458) & 0xfff))) return 0;
    if ((m & 0x200) && (y < (int)(DR(0x45c) & 0xfff) || y > (int)(DR(0x460) & 0xfff))) return 0;
    return 1;
}
static int bpp(void) { u32 c = (DR(0x420) >> 15) & 3; return c == 0 ? 1 : c == 1 ? 2 : 4; }
static u32 pget(u32 base, u32 stride, int x, int y, int b) { u32 a = (base + (y * stride + x) * b) & VMASK; return b == 1 ? vram[a] : b == 2 ? *(u16 *)(vram + (a & ~1u)) : *(u32 *)(vram + (a & ~3u)); }
static void pput(u32 base, u32 stride, int x, int y, int b, u32 v) { u32 a = (base + (y * stride + x) * b) & VMASK; if (b == 1) vram[a] = (u8)v; else if (b == 2) *(u16 *)(vram + (a & ~1u)) = (u16)v; else *(u32 *)(vram + (a & ~3u)) = v; }
static u32 rop(u32 s, u32 d) {
    u32 m = DR(0x430); if (((m >> 7) & 3) != 2) return s;
    switch ((m >> 9) & 15) { case 0: return 0; case 1: return s & d; case 2: return s & ~d; case 3: return s; case 4: return ~s & d; case 5: return d; case 6: return s ^ d; case 7: return s | d;
    case 8: return ~(s | d); case 9: return ~(s ^ d); case 10: return ~d; case 11: return s | ~d; case 12: return ~s; case 13: return ~s | d; case 14: return ~(s & d); default: return ~0u; }
}
static void plot(int x, int y, u32 c) {
    if (x < 0 || y < 0 || x > 4095 || y > 4095 || !clip(x, y)) return;
    u32 f = DR(0x440), st = DR(0x444); int b = bpp(); pput(f, st, x, y, b, rop(c, pget(f, st, x, y, b)));
}
static void copy(u32 sb, u32 ss, int sx, int sy, u32 db, u32 ds, int dx, int dy, int w, int h, int dir, int trans) {
    int b = bpp(); u32 key = DR(0x280) & 0xffff; trans = (DR(0x430) >> 1) & 1;
    for (int j = 0; j < h; j++) { int y = dir & 2 ? h - 1 - j : j;
        for (int i = 0; i < w; i++) { int x = dir & 1 ? w - 1 - i : i; if (!clip(dx + x, dy + y)) continue;
            u32 s = pget(sb, ss, sx + x, sy + y, b); if (trans && s == key) continue;
            pput(db, ds, dx + x, dy + y, b, rop(s, pget(db, ds, dx + x, dy + y, b))); } }
}
static void line(int x0, int y0, int x1, int y1) {
    int dx = abs(x1 - x0), dy = -abs(y1 - y0), sx = x0 < x1 ? 1 : -1, sy = y0 < y1 ? 1 : -1, e = dx + dy; u32 c = DR(0x480);
    for (int k = 0; k < 8192; k++) { plot(x0, y0, c); if (x0 == x1 && y0 == y1) break; int e2 = 2 * e; if (e2 >= dy) { e += dy; x0 += sx; } if (e2 <= dx) { e += dx; y0 += sy; } }
}
#define LO(w) ((int)(short)((w) & 0xffff))
#define HI(w) ((int)(short)((w) >> 16))
/* number of words of the packet that starts with p[0] */
static int pkt_len(u32 h) {
    u32 t = h >> 24, c = (h >> 16) & 0xff, n = h & 0xffff;
    switch (t) {
    case 0xf1: return 1 + (int)c;
    case 0x09: return 3;
    case 0x0b: return 1 + (int)n;                    /* BltDraw / Bitmap: position, size, data */
    case 0x0d: return 4;                             /* BltCopyP: source, destination, size */
    case 0x0f: return 8;                             /* BltCopyAlternateP */
    case 0x1f: return 1 + (int)n;
    case 0x02: case 0x03: return 3;                  /* DrawLine2i(P) */
    case 0x00: return c ? 2 : 1; case 0x01: return 2;
    case 0x21: case 0x22: case 0x23: case 0x20: case 0x40: return 1;      /* Begin, BeginCont, End, Nop, Init */
    case 0x30: { u32 g = R32(0x38040); return ((g >> 5) & 3) == 3 ? 2 : 3 + (int)(g & 1) + (g & 2 ? 3 : 0) + (g & 4 ? 2 : 0); }   /* Vertex: packed 16:16, or x y [z] [rgb] [st] */
    case 0xe1: case 0xe2: case 0xe3: return 1;       /* BeginE, BeginEC, EndE: lines with the extended line modes */
    case 0xc0: case 0xc1: case 0xce: case 0xcf: case 0xc8: case 0xc9: case 0xcc: return 2;   /* mode, geometry mode, colour, shadow offsets */
    case 0x41: case 0x44: return 5; case 0x42: case 0x45: return 3; case 0x46: return 2; case 0x43: return 17;
    case 0x70: case 0x71: return 3;
    default: return 1; }
}
/* geometry engine: vertices are already in screen coordinates (the firmware loads an identity matrix) */
static float vx[8192], vy[8192]; static int vn, vprim;
static void fill_poly(const float *x, const float *y, int n, u32 c) {          /* even-odd, like the polygon flag buffer */
    float lo = 1e9f, hi = -1e9f; static float cx[8192]; if (n < 3) return;
    for (int i = 0; i < n; i++) { if (y[i] < lo) lo = y[i]; if (y[i] > hi) hi = y[i]; }
    if (lo < 0) lo = 0; if (hi > 4095) hi = 4095;
    for (int j = (int)lo; j <= (int)hi; j++) { int m = 0; float yc = j + 0.5f;
        for (int i = 0, k = n - 1; i < n; k = i++) if ((y[i] <= yc) != (y[k] <= yc)) cx[m++] = x[i] + (yc - y[i]) * (x[k] - x[i]) / (y[k] - y[i]);
        for (int i = 1; i < m; i++) { float t = cx[i]; int k = i; while (k && cx[k - 1] > t) { cx[k] = cx[k - 1]; k--; } cx[k] = t; }
        for (int i = 0; i + 1 < m; i += 2) { int a = (int)(cx[i] + 0.5f), b = (int)(cx[i + 1] + 0.5f); if (a < 0) a = 0; if (b > 4096) b = 4096; for (int q = a; q < b; q++) plot(q, j, c); } }
}
static void wide(float ax, float ay, float bx, float by) {                     /* MDR1 bits 24-28: width - 1, thickened across the major axis */
    int w = ((DR(0x424) >> 24) & 31) + 1, h = (w - 1) / 2, ux = fabsf(bx - ax) >= fabsf(by - ay);
    for (int i = 0; i < w; i++) line((int)ax + (ux ? 0 : i - h), (int)ay + (ux ? i - h : 0), (int)bx + (ux ? 0 : i - h), (int)by + (ux ? i - h : 0));
}
static void prim(void) {
    u32 c = DR(0x480); int n = vn; vn = 0;
    switch (vprim & 0x1f) {
    case 0x10: for (int i = 0; i < n; i++) plot((int)vx[i], (int)vy[i], c); break;
    case 0x11: for (int i = 0; i + 1 < n; i += 2) wide(vx[i], vy[i], vx[i + 1], vy[i + 1]); break;
    case 0x15: for (int i = 0; i + 1 < n; i++) wide(vx[i], vy[i], vx[i + 1], vy[i + 1]); break;
    case 0x12: fill_poly(vx, vy, n, c); break;
    case 0x13: for (int i = 0; i + 2 < n; i += 3) fill_poly(vx + i, vy + i, 3, c); break;
    case 0x17: for (int i = 0; i + 2 < n; i++) fill_poly(vx + i, vy + i, 3, c); break;
    case 0x18: for (int i = 1; i + 1 < n; i++) { float x[3] = { vx[0], vx[i], vx[i + 1] }, y[3] = { vy[0], vy[i], vy[i + 1] }; fill_poly(x, y, 3, c); } break;
    default: fprintf(stderr, "[coral: primitive %x not drawn]\n", vprim); }
}
static float gfix(u32 w) { union { u32 u; float f; } q; q.u = w; return ((R32(0x38040) >> 5) & 3) == 1 ? (int)w / 65536.0f : q.f; }
static u32 plist[0x10000 + 16]; static int pn, need;
static u64 npkt[256]; static void draw_pkt(const u32 *p, int n);
static void dl_word(u32 w) {
    if (log_coral < 0) { log_coral++; if (!log_coral) log_coral--; fprintf(stderr, "%08x%c", w, 10); }
    if (!pn) need = pkt_len(w);
    plist[pn++] = w; if (pn >= need) { int n = pn; pn = 0; draw_pkt(plist, n); }
}
static void seen(u32 a, u32 v) { static u32 k[128][2]; static int m; for (int i = 0; i < m; i++) if (k[i][0] == a && k[i][1] == v) return; if (m < 128) { k[m][0] = a; k[m++][1] = v; if (getenv("LOGMODE")) fprintf(stderr, "[coral mode %x=%08x]\n", a, v); } }
static void draw_pkt(const u32 *p, int n) {
    u32 t = p[0] >> 24, c = (p[0] >> 16) & 0xff; int b = bpp(); u32 fb = DR(0x440), st = DR(0x444);
    if (!npkt[t]++ && t != 0xf1 && t != 0x09 && t != 0x0b && t != 0x0d && t != 0xf0) fprintf(stderr, "[coral: new packet %08x]\n", p[0]);
    if (log_coral > 0 && (t != 0xf1 || 1)) { log_coral--; fprintf(stderr, "[pkt"); for (int i = 0; i < n && i < 9; i++) fprintf(stderr, " %08x", p[i]); fprintf(stderr, "]\n"); }
    switch (t) {
    case 0xf1: { u32 a = (p[0] & 0xffff) * 4; for (int i = 1; i < n; i++, a += 4) if (a < 0xffff) { DR(a) = p[i]; if (a == 0x428 || a == 0x424 || a == 0x420 || a == 0x8040) seen(a, p[i]); } } break;
    case 0xfd: ist |= 2; ci_irq(); break;
    case 0x09: { int x = LO(p[1]), y = HI(p[1]), w = LO(p[2]), h = HI(p[2]); u32 col = DR(0x480); for (int j = 0; j < h; j++) for (int i = 0; i < w; i++) plot(x + i, y + j, col); } break;
    case 0x0b: { int x = LO(p[1]), y = HI(p[1]), w = LO(p[2]), h = HI(p[2]); if (n < 4) break;
        if (c == 0x43) { u32 fc = DR(0x480), bc = DR(0x484); int ws = (w + 31) / 32; for (int j = 0; j < h; j++) for (int i = 0; i < w; i++) { int k = 3 + j * ws + i / 32; if (k >= n) return; if (p[k] >> (31 - (i & 31)) & 1) plot(x + i, y + j, fc); else if (!(bc & 0x8000)) plot(x + i, y + j, bc); } }
        else { int ws = (w * b + 3) / 4; const u8 *d = (const u8 *)(p + 3); for (int j = 0; j < h; j++) for (int i = 0; i < w; i++) { if (3 + (j + 1) * ws > n) return; const u8 *q = d + j * ws * 4 + i * b; plot(x + i, y + j, b == 1 ? *q : b == 2 ? *(const u16 *)q : *(const u32 *)q); } } } break;
    case 0x0d: copy(fb, st, LO(p[1]), HI(p[1]), fb, st, LO(p[2]), HI(p[2]), LO(p[3]), HI(p[3]), c & 3, 0); break;
    case 0x0f: copy(p[1], p[2], LO(p[3]), HI(p[3]), p[4], p[5], LO(p[6]), HI(p[6]), LO(p[7]), HI(p[7]), c & 3, 0); break;
    case 0x21: case 0x22: case 0xe1: case 0xe2: vprim = c; vn = 0; break;
    case 0x30: if (vn < 8192) { if (n == 2) { vx[vn] = (float)LO(p[1]); vy[vn++] = (float)HI(p[1]); } else { vx[vn] = gfix(p[1]); vy[vn++] = gfix(p[2]); } } break;
    case 0x23: case 0xe3: prim(); break;
    case 0xce: DR(c ? 0x484 : 0x480) = p[1]; break;
    case 0xc0: DR(c < 3 ? 0x424 : 0x428) = p[1]; break;
    case 0x02: case 0x03: line(LO(p[1]), HI(p[1]), LO(p[2]), HI(p[2])); break;
    }
}

/* ---- display ---- */
static u32 pal(int set, u32 i) { static const u32 b[4] = { 0x400, 0x800, 0x1000, 0x1400 }; return R32(DISP + b[set] + i * 4) & 0xffffff; }
static u32 c555(u32 v) { u32 r = (v >> 10) & 31, g = (v >> 5) & 31, b = v & 31; return (r << 3 | r >> 2) << 16 | (g << 3 | g >> 2) << 8 | (b << 3 | b >> 2); }
int coral_frame(u32 *out, int *pw, int *ph) {
    int w = R16(DISP + 0x08) + 1, h = R16(DISP + 0x16) + 1; u32 dcm = R16(DISP + 0x02) | R32(DISP + 0x100);
    if (w < 16 || w > 1024 || h < 16 || h > 768) return 0;
    *pw = w; *ph = h; memset(out, 0, (size_t)w * h * 4);
    /* bottom to top: L5 L4 L3 L2 L1 L0. mode reg, display address, window position and size */
    static const u16 mreg[6] = { 0x20, 0x30, 0x40, 0x58, 0x70, 0x88 }, da[6] = { 0x28, 0x34, 0x48, 0x60, 0x78, 0x90 }, em[6] = { 0x110, 0x120, 0x130, 0x140, 0x150, 0x160 };
    for (int l = 5; l >= 0; l--) {
        int en = (R32(DISP + 0x100) >> 16 & (1 << l)) != 0, old = 0;
        if (R32(DISP) & 0x80000000 && !(R32(DISP + 0x100) & 0x003f0000)) {      /* compatible mode: C W M B = L0 L1 L2+3 L4+5 */
            static const u8 b[6] = { 16, 17, 18, 18, 19, 19 }; en = (R32(DISP) >> b[l]) & 1; old = 1; }
        if (!en) continue;
        u32 m = R32(DISP + mreg[l]), addr = R32(DISP + da[l]) & VMASK, stride = ((m >> 16) & 0xff) * 64, e = R32(DISP + em[l]);
        if (l == 1) { addr = R32(DISP + 0x34) & VMASK; }
        int x0 = R16(DISP + em[l] + 4) & 0xfff, y0 = R16(DISP + em[l] + 6) & 0xfff, ww = R16(DISP + em[l] + 8) & 0xfff, wh = (R16(DISP + em[l] + 10) & 0xfff) + 1;
        if (!(e & 1) || !ww) { x0 = y0 = 0; ww = w; wh = h; }
        int c16 = (m >> 31) & 1, c24 = (e >> 30) & 1; u32 tr = R32(DISP + 0x1a0 + l * 4);
        if (old || 1) { if (l == 0) tr = (R32(DISP + 0xbc) & 0x7fff) | (R32(DISP + 0xbc) >> 16 & 0x8000); else if (l == 2) tr = R16(DISP + 0xc2); else if (l == 3) tr = R16(DISP + 0xc0); else if (l == 1) tr = 0x8000; }
        int zt = !(tr & 0x8000); tr &= 0x7fff;       /* colour 0 is transparent unless bit 15 is set */
        if (!stride) continue;
        for (int y = 0; y < wh && y + y0 < h; y++) for (int x = 0; x < ww && x + x0 < w; x++) {
            u32 a = addr + y * stride, px, c;
            if (c24) { px = *(u32 *)(vram + ((a + x * 4) & VMASK & ~3u)) & 0xffffff; c = px; }
            else if (c16) { px = *(u16 *)(vram + ((a + x * 2) & VMASK & ~1u)); c = c555(px); if (l < 5 && ((tr && (px & 0x7fff) == tr) || (zt && !(px & 0x7fff)))) continue; }
            else { px = vram[(a + x) & VMASK]; c = pal(l < 2 ? l : old ? 1 : l == 2 ? 2 : 3, px); if (l < 5 && ((tr && px == (tr & 0xff)) || (zt && !px))) continue; }
            out[(y + y0) * w + x + x0] = c;
        }
    }
    (void)dcm; return 1;
}
int coral_shot(const char *path) {
    static u32 px[1024 * 768]; int w, h; if (!coral_frame(px, &w, &h)) return 0;
    FILE *f = fopen(path, "wb"); if (!f) return 0; u8 hd[54] = { 'B', 'M' }; u32 sz = w * h * 4;
    *(u32 *)(hd + 2) = 54 + sz; hd[10] = 54; hd[14] = 40; *(int *)(hd + 18) = w; *(int *)(hd + 22) = -h; hd[26] = 1; hd[28] = 32; *(u32 *)(hd + 34) = sz;
    fwrite(hd, 1, 54, f); fwrite(px, 4, (size_t)w * h, f); fclose(f); return 1;
}
void coral_dump(void) {
    fprintf(stderr, "coral display regs:");
    for (int i = 0; i < 0x1c0; i += 4) { if (!(i & 31)) fprintf(stderr, "\n %03x:", i); fprintf(stderr, " %08x", R32(DISP + i)); }
    fprintf(stderr, "\npackets:"); for (int i = 0; i < 256; i++) if (npkt[i]) fprintf(stderr, " %02x:%llu", i, npkt[i]);
    fprintf(stderr, "\nvram used (64 KB blocks):"); for (int b = 0; b < 512; b++) { int k = 0; for (int i = 0; i < 65536; i += 4) k += *(u32 *)(vram + b * 65536 + i) != 0; if (k) fprintf(stderr, " %x:%d", b, k); }
    fprintf(stderr, "\npal1:"); for (int i = 0; i < 12; i++) fprintf(stderr, " %06x", pal(1, i)); fprintf(stderr, "\n");
}
void coral_snap(void (*f)(void *, size_t)) { f(vram, 0x02000000); f(rg, sizeof rg); f(plist, sizeof plist); f(&pn, sizeof pn); f(&need, sizeof need); f(&ist, sizeof ist); f(&vs_t, sizeof vs_t); (void)line_t; f(vx, sizeof vx); f(vy, sizeof vy); f(&vn, sizeof vn); f(&vprim, sizeof vprim); }
