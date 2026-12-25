/* Board devices: CF card (IDE), AC97 codec with its DMA, MK712 touch controller, I2C master */
#include "dev.h"
#include "coral.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <math.h>
#define NOW sh4_now(&cpu)
#ifdef _WIN32                                   /* 64-bit file seek: MSVC vs. everything else */
#define FSEEK64 _fseeki64
#define FTELL64 _ftelli64
#else
#define FSEEK64 fseeko64
#define FTELL64 ftello64
#endif
int log_dev; void (*audio_out)(const int16_t *, int);
#define LOG(...) do { if (log_dev) { log_dev--; fprintf(stderr, __VA_ARGS__); } } while (0)

/* ---- CF card in true IDE mode: 0x10800000 task file, 0x10c00038 alternate status, irq 10 ---- */
static FILE *cf; static u32 cf_sec;
static struct { u8 feat, cnt, s, cl, ch, dh, st, er, ctl; u8 buf[512]; int pos, left, wr, irq; u32 lba; } hd;
static struct ovl { u32 lba; struct ovl *next; u8 d[512]; } *ovl[1024];
int card_open(const char *p) {
    if (cf) fclose(cf);
    for (int i = 0; i < 1024; i++) while (ovl[i]) { struct ovl *o = ovl[i]; ovl[i] = o->next; free(o); }
    cf = fopen(p, "rb"); if (!cf) return 0; FSEEK64(cf, 0, SEEK_END); cf_sec = (u32)(FTELL64(cf) / 512); hd.st = 0x50; hd.er = 1; hd.cnt = hd.s = 1; return 1; }
static struct ovl *ovl_find(u32 l) { for (struct ovl *o = ovl[l & 1023]; o; o = o->next) if (o->lba == l) return o; return 0; }
static void sec_rd(u32 l, u8 *b) { struct ovl *o = ovl_find(l); if (o) { memcpy(b, o->d, 512); return; } memset(b, 0, 512); if (l < cf_sec) { FSEEK64(cf, (long long)l * 512, SEEK_SET); (void)!fread(b, 1, 512, cf); } }
static void sec_wr(u32 l, const u8 *b) { struct ovl *o = ovl_find(l); if (!o) { o = malloc(sizeof *o); o->lba = l; o->next = ovl[l & 1023]; ovl[l & 1023] = o; } memcpy(o->d, b, 512); }
static void hd_irq(int on) { hd.irq = on; ext_irq(10, on && !(hd.ctl & 2)); }
static u32 hd_lba(void) { if (hd.dh & 0x40) return (hd.dh & 15u) << 24 | hd.ch << 16 | hd.cl << 8 | hd.s; return ((hd.ch << 8 | hd.cl) * 16u + (hd.dh & 15)) * 63 + hd.s - 1; }
static void hd_ident(void) {
    u16 *w = (u16 *)hd.buf; memset(w, 0, 512); u32 cyl = cf_sec / (16 * 63); if (cyl > 16383) cyl = 16383;
    w[0] = 0x848a; w[1] = w[54] = (u16)cyl; w[3] = w[55] = 16; w[6] = w[56] = 63; w[7] = (u16)(cf_sec >> 16); w[8] = (u16)cf_sec;
    static const char sn[] = "MTSEMU00000000000001", fw[] = "1.00    ", md[] = "MTSEMU CF CARD                          ";
    for (int i = 0; i < 10; i++) w[10 + i] = sn[i * 2] << 8 | sn[i * 2 + 1];
    for (int i = 0; i < 4; i++) w[23 + i] = fw[i * 2] << 8 | fw[i * 2 + 1];
    for (int i = 0; i < 20; i++) w[27 + i] = md[i * 2] << 8 | md[i * 2 + 1];
    w[47] = 1; w[49] = 0x200; w[51] = 0x200; w[53] = 3; u32 c = cyl * 16 * 63; w[57] = (u16)c; w[58] = (u16)(c >> 16); w[59] = 0x101; w[60] = (u16)cf_sec; w[61] = (u16)(cf_sec >> 16); w[64] = 3; w[67] = w[68] = 120;
}
static void hd_cmd(u8 c) {
    LOG("[cf cmd %02x lba=%u n=%u]\n", c, hd_lba(), hd.cnt); hd.er = 0; hd.pos = 0; hd.wr = 0; hd.left = 0;
    if (!cf || (hd.dh & 0x10)) return;
    switch (c) {
    case 0xec: hd_ident(); hd.left = 1; hd.st = 0x58; hd.lba = ~0u; break;
    case 0x20: case 0x21: case 0xc4: hd.lba = hd_lba(); hd.left = hd.cnt ? hd.cnt : 256; sec_rd(hd.lba, hd.buf); hd.st = 0x58; break;
    case 0x30: case 0x31: case 0xc5: hd.lba = hd_lba(); hd.left = hd.cnt ? hd.cnt : 256; hd.wr = 1; hd.st = 0x58; if (c != 0xc5 || 1) return; break;
    case 0xef: case 0xc6: case 0x91: case 0x10: case 0x40: case 0xe7: case 0xe0: case 0xe1: case 0xe2: case 0xe3: hd.st = 0x50; break;
    case 0xe5: hd.cnt = 0xff; hd.st = 0x50; break;
    case 0x08: case 0x90: hd.st = 0x50; hd.er = 1; hd.cnt = hd.s = 1; hd.cl = hd.ch = 0; break;
    default: hd.st = 0x51; hd.er = 4; break; }
    hd_irq(1);
}
static u32 hd_data(int size) {
    u32 v = 0; if (!(hd.st & 8) || hd.wr) return 0; memcpy(&v, hd.buf + hd.pos, size); hd.pos += size;
    if (hd.pos >= 512) { hd.pos = 0; if (--hd.left > 0) { sec_rd(++hd.lba, hd.buf); hd_irq(1); } else hd.st = 0x50; }
    return v;
}
static void hd_dwr(int size, u32 v) {
    if (!(hd.st & 8) || !hd.wr) return; memcpy(hd.buf + hd.pos, &v, size); hd.pos += size;
    if (hd.pos >= 512) { hd.pos = 0; sec_wr(hd.lba++, hd.buf); if (--hd.left <= 0) { hd.st = 0x50; hd.wr = 0; } hd_irq(1); }
}
static u32 hd_rd(int r, int size) {
    int no = !cf || (hd.dh & 0x10);
    switch (r) { case 0: return hd_data(size); case 1: return hd.er; case 2: return hd.cnt; case 3: return hd.s; case 4: return hd.cl; case 5: return hd.ch; case 6: return hd.dh | 0xa0;
    case 7: hd_irq(0); return no ? 0 : hd.st; case 14: return no ? 0 : hd.st; } return 0xff;
}
static void hd_wr(int r, int size, u32 v) {
    switch (r) { case 0: hd_dwr(size, v); break; case 1: hd.feat = (u8)v; break; case 2: hd.cnt = (u8)v; break; case 3: hd.s = (u8)v; break; case 4: hd.cl = (u8)v; break; case 5: hd.ch = (u8)v; break; case 6: hd.dh = (u8)v; break;
    case 7: hd_irq(0); hd_cmd((u8)v); break;
    case 14: if ((hd.ctl & 4) && !(v & 4)) { hd.st = 0x50; hd.er = 1; hd.cnt = hd.s = 1; hd.cl = hd.ch = hd.dh = 0; hd.left = 0; } hd.ctl = (u8)v; if (v & 4) hd.st = 0x80; hd_irq(hd.irq && !(v & 4)); break; }
}

/* ---- AC97: HAC channel 0 at fe240000, codec registers, DMA bridge channels at fe3c0040 ---- */
static u16 ac[64]; static u32 hac_cr, hac_ar, hac_dr, hac_tier, hac_rier, hac_acr, hac_rsr, dcr;
static struct { u32 sar, dar, tcr, rtcr, acr, tcnt, rcnt; u64 t; int half; } da[2];
static void ac_reset(void) {
    memset(ac, 0, sizeof ac); ac[0x02 / 2] = ac[0x04 / 2] = ac[0x06 / 2] = 0x8000; ac[0x0c / 2] = ac[0x0e / 2] = 0x8008; ac[0x10 / 2] = ac[0x12 / 2] = ac[0x14 / 2] = ac[0x16 / 2] = ac[0x18 / 2] = 0x8808; ac[0x1c / 2] = 0x8000;
    ac[0x26 / 2] = 0x000f; ac[0x28 / 2] = 1; ac[0x2c / 2] = ac[0x2e / 2] = ac[0x32 / 2] = 48000; ac[0x7c / 2] = 0x574d; ac[0x7e / 2] = 0x4c05;
}
static void dma_irq(void) { u32 s = (dcr >> 16) & (dcr >> 24); irq_set(0xaa0, (s & 0x55) != 0); irq_set(0xac0, (s & 0xaa) != 0); }
static u32 dma_rate(void) { u32 r = (ac[0x2a / 2] & 1) ? ac[0x2c / 2] : 48000; return r < 4000 ? 48000 : r; }
#define A_STEP (SEC / 500)
static u8 *ramp(u32 a) { a &= 0x1fffffff; return a >= RAM_BASE && a < RAM_BASE + RAM_SIZE ? ram + (a - RAM_BASE) : 0; }
static void audio_tick(void) {
    for (int c = 0; c < 2; c++) {
        if ((da[c].acr & 3) != 1) { da[c].t = NOW; continue; }
        u32 rate = dma_rate(); u64 fr = (NOW - da[c].t) * rate / SEC; if (!fr) continue; da[c].t += fr * SEC / rate;
        u32 tot = da[c].tcr & 0xffffff; if (!tot) continue;                    /* bytes */
        while (fr) {
            u32 left = da[c].tcnt, n = (u32)fr * 4; if (n > left) n = left; u32 off = tot - left;
            u8 *p = ramp(da[c].sar + off); if (p && audio_out && !c) audio_out((const int16_t *)p, n / 4);
            fr -= n / 4 ? n / 4 : 1; da[c].tcnt -= n;
            if (!da[c].half && da[c].tcnt <= tot / 2) { da[c].half = 1; dcr |= 0x20000u << (c * 4); }
            if (!da[c].tcnt) { dcr |= 0x10000u << (c * 4); da[c].half = 0; if (da[c].acr & 4) da[c].tcnt = tot; else { da[c].acr &= ~1u; break; } }
        }
    }
    dma_irq();
}

/* ---- MK712 touch controller at 12c00000, registers 4 bytes apart ---- */
static struct { int down, x, y, chg, conv, irq; u8 ctl, rate; u64 t; } tp;
static void tp_irq(void) { int on = (tp.ctl & 1) && ((tp.chg && (tp.ctl & 4)) || (tp.conv && (tp.ctl & 2))); irq_set(0x840, on);   /* IRQ6, QNX vector 0xc002 */ }
void touch_set(int d, int x, int y) { if (d != tp.down) tp.chg = 1; tp.down = d; if (d) { tp.x = x; tp.y = y; } tp.conv = 1; tp_irq(); }
static u32 tp_rd(int r) {
    LOG("[tp rd %d]\n", r);
    switch (r) { case 0: { u32 v = (tp.down ? 0x10 : 0) | (tp.conv ? 0x80 : 0); tp.chg = 0; tp_irq(); return v; } case 2: return tp.x & 255; case 3: return tp.x >> 8; case 4: return tp.y & 255; case 5: tp.conv = 0; tp_irq(); return tp.y >> 8; case 6: return tp.ctl; case 7: return tp.rate; } return 0;
}

static void tp_tick(void) { if (tp.down && NOW - tp.t >= SEC / 100) { tp.t = NOW; tp.conv = 1; tp_irq(); } }

/* ---- I2C master at fe140000 (channel 0). Status bits: 40 nack, 10 stop sent, 08 tx empty, 04 tx done, 02 rx full, 01 address sent ---- */
static u32 ic[16]; static u64 ic_t; static int ic_st;      /* 1 address, 2 data byte on the wire, 3 waits for the driver, 4 stop */
static u8 im[128][256], im_ptr[128]; static int im_first; static u32 ic_seen[8];
#define IC_BYTE (SEC / 11000)
static void ic_irq(void) { irq_set(0x9c0, (ic[3] & ic[5] & 0x7f) != 0); }
static void ic_go(int st) { ic_st = st; ic_t = NOW + IC_BYTE; sh4_stop(&cpu); }
static void ic_next(void) { if (ic_st != 3 || (ic[3] & 0x0a)) return; if (ic[1] & 1) ic_go(1); else if (ic[1] & 2) ic_go(4); else if (!(ic[3] & 0x40)) ic_go(2); }
static void ic_tick(void) {
    if (!ic_st || ic_st == 3 || NOW < ic_t) return; int ad = (ic[8] >> 1) & 127, rd = ic[8] & 1;
    if (ic_st == 1) {
        if (!(ic_seen[ad >> 5 & 3] >> (ad & 31) & 1)) { ic_seen[ad >> 5 & 3] |= 1u << (ad & 31); fprintf(stderr, "[i2c device %02x used]\n", ad); }
        LOG("[i2c %s %02x]\n", rd ? "read" : "write", ad); im_first = 1; ic[3] |= 1; ic_go(2);
    } else if (ic_st == 4) { ic[3] |= 0x10; ic[1] &= ~2u; ic_st = 0; }
    else if (rd) { ic[9] = im[ad][im_ptr[ad]++]; LOG("[i2c  <- %02x]\n", ic[9]); ic[3] |= 2; ic_st = 3; }
    else { u8 v = (u8)ic[9]; LOG("[i2c  -> %02x]\n", v); if (im_first) im_ptr[ad] = v; else im[ad][im_ptr[ad]++] = v; im_first = 0; ic[3] |= 0x0c; ic_st = 3; }
    ic_irq();
}
static u32 ic_rd(u32 o) { return ic[(o >> 2) & 15]; }
static void ic_wr(u32 o, u32 v) {
    int i = (o >> 2) & 15;
    if (i == 3) { ic[3] &= v; ic_irq(); ic_next(); return; }
    ic[i] = v; if (i == 1) { if ((v & 9) == 9 && !ic_st) ic_go(1); else ic_next(); } if (i == 5) ic_irq();
}

/* ---- audio microcomputer on SCIF0, 38400 baud: 5-byte frames, last byte is the sum of the first four; f5 = from the main CPU, fa = to it ---- */
static u8 mc_b[5]; static int mc_n; static struct { u64 t; u8 f[5]; } mc_q[16]; static int mc_h, mc_e;
void mcu_send(int c, int a, int b, double after) {
    int i = mc_e & 15; if (mc_e - mc_h >= 16) return; u8 *f = mc_q[i].f; f[0] = 0xfa; f[1] = (u8)c; f[2] = (u8)a; f[3] = (u8)b; f[4] = (u8)(f[0] + c + a + b);
    mc_q[i].t = NOW + (u64)(after * SEC); mc_e++;
}
static int mcu_log(void) { static int v = -1; if (v < 0) v = getenv("LOGMCU") != 0; return v; }
void mcu_rx(u8 v) {
    if (!mc_n && v != 0xf5) return; mc_b[mc_n++] = v; if (mc_n < 5) return; mc_n = 0; u8 *b = mc_b;
    if (mcu_log()) fprintf(stderr, "[mcu %.3f got %02x %02x %02x]\n", (double)NOW / SEC, b[1], b[2], b[3]);
    if ((u8)(b[0] + b[1] + b[2] + b[3]) != b[4]) { fprintf(stderr, "[mcu bad sum]\n"); return; }
    if (b[1] == 0x23) { mcu_send(0x23, 1, 0, 0.01); mcu_send(0x21, 0x2e, 0, 2.5); }   /* "why was I powered on?": normal start, then the power key is on */
}
static void mcu_tick(void) {
    if (mc_h == mc_e || NOW < mc_q[mc_h & 15].t) return; u8 *f = mc_q[mc_h & 15].f; mc_h++;
    if (mcu_log()) fprintf(stderr, "[mcu %.3f sends %02x %02x %02x]\n", (double)NOW / SEC, f[1], f[2], f[3]); mach_key(0, (char *)f, 5);
}

/* front panel keys, low = pressed: 0 zoom out, 1 am/fm, 2 dvd, 3 zoom in, 4 call center, 5 voice call, 6 tbt, 7 internet, 8 info, 9 tv */
static u32 keys_up = 0x3ff;
void key_set(int bit, int down) { if (down) keys_up &= ~(1u << bit); else keys_up |= 1u << bit; }
int dev_rd(u32 a, int size, u32 *v) {
    if ((a & 0xfffffffcu) == 0x13400000u) { static u32 last = 0xffff; if (keys_up != last) LOG("[keys %03x read]\n", keys_up); last = keys_up; *v = keys_up; return 1; }
    if ((a & 0xffffffc0u) == 0x10800000u) { *v = hd_rd((a >> 2) & 7, size); return 1; }
    if ((a & 0xffffffc0u) == 0x10c00000u) { *v = hd_rd((a >> 2) & 15, size); return 1; }
    if ((a & 0xffffffe0u) == 0x12c00000u) { *v = tp_rd((a >> 2) & 7); return 1; }
    if ((a & 0xffffffc0u) == 0xfe140000u) { *v = ic_rd(a & 0x3f); return 1; }
    if ((a & 0xffffff00u) == 0xfe240000u) {
        switch (a & 0xff) { case 0x08: *v = hac_cr | 0x8000; break; case 0x20: *v = hac_ar; break; case 0x24: *v = hac_dr; break; case 0x50: *v = hac_tier; break; case 0x54: *v = 0xf0000000u; break; case 0x58: *v = hac_rier; break; case 0x5c: *v = hac_rsr; break; case 0x60: *v = hac_acr; break; default: *v = 0; }
        LOG("[hac rd %02x -> %x]\n", a & 0xff, *v); return 1; }
    if ((a & 0xffffff00u) == 0xfe3c0000u) { audio_tick(); u32 o = a & 0xff; if (o < 0x40) *v = o ? 0 : dcr; else { int c = (o >> 5) - 2; *v = c > 1 ? 0 : ((u32 *)&da[c])[(o & 31) >> 2]; } if (0) LOG("[dmabrg rd %02x -> %x]\n", o, *v); return 1; }
    return 0;
}
int dev_wr(u32 a, int size, u32 v) {
    if ((a & 0xffffffc0u) == 0x10800000u) { hd_wr((a >> 2) & 7, size, v); return 1; }
    if ((a & 0xffffffc0u) == 0x10c00000u) { hd_wr((a >> 2) & 15, size, v); return 1; }
    if ((a & 0xffffffe0u) == 0x12c00000u) { int r = (a >> 2) & 7; LOG("[tp wr %d <- %x]\n", r, v); if (r == 6) { tp.ctl = (u8)v; tp_irq(); } else if (r == 7) tp.rate = (u8)v; return 1; }
    if ((a & 0xffffffc0u) == 0xfe140000u) { ic_wr(a & 0x3f, v); return 1; }
    if ((a & 0xffffff00u) == 0xfe240000u) {
        LOG("[hac wr %02x <- %x]\n", a & 0xff, v);
        switch (a & 0xff) {
        case 0x08: hac_cr = v & ~0x8000u; if (!ac[0x7c / 2]) ac_reset(); break;
        case 0x20: hac_ar = v; { int r = (v >> 13) & 63; if (v & 0x80000) { hac_dr = (u32)ac[r] << 4; hac_ar = v & 0x7f000; hac_rsr |= 0x00600000; } else { u16 d = (u16)(hac_dr >> 4); if (r == 0) ac_reset(); else if (r != 0x3e && r != 0x3f && r != 0x13) ac[r] = d; LOG("[ac97 %02x <- %04x]\n", r * 2, d); } } break;
        case 0x24: hac_dr = v; break; case 0x50: hac_tier = v; break; case 0x58: hac_rier = v; break; case 0x5c: hac_rsr &= v; break; case 0x60: hac_acr = v; break; }
        return 1; }
    if ((a & 0xffffff00u) == 0xfe3c0000u) {
        u32 o = a & 0xff; if (0) LOG("[dmabrg wr %02x <- %x]\n", o, v); audio_tick();
        if (!o) { dcr = (v & 0xff00ffffu) | (dcr & v & 0x00ff0000u); dma_irq(); }
        else if (o >= 0x40 && o < 0x80) { int c = (o >> 5) - 2; if ((o & 31) == 0x10 && (v & 2)) v &= ~3u;   /* bit 1: stop the transfer; a later start reloads the count */
            if ((o & 31) == 0x10 && (v & 1) && (da[c].acr & 3) != 1) { da[c].tcnt = da[c].tcr & 0xffffff; da[c].t = NOW; da[c].half = 0; } if ((o & 31) < 0x14) ((u32 *)&da[c])[(o & 31) >> 2] = v; }
        return 1; }
    return 0;
}
/* ---- GPS and dead reckoning module on SCIF2, 115200 baud: one $LGGDR (position) and one $LGGSV (satellites) line a second.
   Coordinates are WGS84 degrees * 1e7. The two hex digits before CR LF are the xor of everything between '$' and them. */
int mach_listening(int p);
struct Gps gps = { 1, 37.4645265, 127.0427813, 0, 0, 0, 1.5, 8 };     /* the place hercules falls back to (Bessel 37.4617309, 127.0448989) */
static u64 gps_t; static char gps_c[64]; static int gps_n;
static int gps_read(const char *s, struct Gps *g) {                                 /* lat,lon[,heading[,km/h[,hdop[,sat]]]] */
    double v[6] = { 0 }; int n = 0; if (!strcmp(s, "off")) { g->on = 0; return 1; }
    while (n < 6) { char *e; v[n] = strtod(s, &e); if (e == s) break; n++; s = e + strspn(e, " ,"); }
    if (n < 2 || *s) return 0;
    if (!(v[0] > 30 && v[0] < 40 && v[1] > 120 && v[1] < 140 && v[2] >= 0 && v[2] <= 360 && v[3] >= 0 && v[3] <= 200)) return 0;   /* tg_position drops places outside */
    g->lat = v[0]; g->lon = v[1]; g->head = v[2]; g->kmh = v[3]; g->on = 1;
    if (n > 4 && v[4] > 0) g->hdop = v[4]; if (n > 5 && v[5] > 0) g->sat = (int)v[5];   /* real fix quality; the unit filters on it */
    return 1;
}
int gps_check(const char *s) { struct Gps g; return gps_read(s, &g); }
int gps_parse(const char *s) { return gps_read(s, &gps); }
static void gps_line(const char *s) { char b[400]; u8 x = 0; for (const char *p = s + 1; *p; p++) x ^= (u8)*p; int n = snprintf(b, sizeof b, "%s%02X\r\n", s, x); mach_key(2, b, n); }
void gps_rx(u8 v) {
    if (v == '$') gps_n = 0; if (gps_n < 63) gps_c[gps_n++] = (char)v; if (v != '\n') return;
    gps_c[gps_n] = 0; gps_n = 0; if (!strncmp(gps_c, "$LGCMDVER", 9)) mach_key(2, "$LGVER100100\r\n", 14);
}
static void gps_tick(void) {
    if (gps_t > NOW + SEC) gps_t = 0; if (NOW < gps_t) return; gps_t = NOW - NOW % SEC + SEC; if (!mach_listening(2)) return;
    if (!gps.feed && gps.kmh > 0) { double m = gps.kmh / 3.6, h = gps.head * 0.017453292519943; gps.lat += m * cos(h) / 111000; gps.lon += m * sin(h) / (111320 * cos(gps.lat * 0.017453292519943)); }
    static time_t t0; static u64 n0; if (!t0 || NOW < n0) { t0 = time(0); n0 = NOW; } time_t t = t0 + 9 * 3600 + (time_t)((NOW - n0) / SEC); struct tm *u = gmtime(&t);
    char d[24], b[380]; snprintf(d, sizeof d, "%02d%02d%04d,%02d%02d%02d", u->tm_mday, u->tm_mon + 1, u->tm_year + 1900, u->tm_hour, u->tm_min, u->tm_sec); double la = gps.lat * 1e7, lo = gps.lon * 1e7;
    /* date as ddmmyyyy, time (Korean: the unit shows it unchanged), time quality, A/V, lat, N, lon, E, fix 3D, hdop, pdop, speed, heading, odometer, satellites seen/used, situation, antenna, verified, -, gyro sum, nominal, scale, pulses, speed scale, gyro ok, odometer ok, - */
    int sv = gps.on ? (gps.sat > 0 ? gps.sat : 8) : 0;                 /* real satellite count */
    int hd = gps.on ? (int)(gps.hdop * 10 + 0.5) : 99; if (hd < 1) hd = 1; if (hd > 999) hd = 999;   /* HDOP*10 */
    int pd = gps.on ? (int)(gps.hdop * 15 + 0.5) : 99; if (pd < 1) pd = 1; if (pd > 999) pd = 999;   /* PDOP ~ 1.5*HDOP */
    snprintf(b, sizeof b, "$LGGDR,%s,%d,%c,%09.0f,N,%010.0f,E,%d,%03d,%03d,%04.0f,%04.0f,0,%02d,%02d,0000,1,1,000,204800,204800,001000,0,1000,Y,Y,0,", d, gps.on ? 2 : 1, gps.on ? 'A' : 'V', la, lo, gps.on ? 3 : 1, hd, pd, gps.kmh / 0.36, gps.head * 10, sv, sv); gps_line(b);
    snprintf(b, sizeof b, "$LGGSV,%09.0f,N,%010.0f,E,%.0f,%.0f,%d,%s", la, lo, gps.kmh / 0.36, gps.head * 10, sv, gps.on ? "0245045120,0545060045,0744030200,1243055300,1542070010,2146040150,2541020240,2943035330," : ""); gps_line(b);
}
u64 coral_now(void) { return NOW; } u64 coral_frame_len(void) { return SEC / 60; }
void dev_tick(void) { audio_tick(); coral_tick(); tp_tick(); ic_tick(); mcu_tick(); gps_tick(); }
u64 dev_next(void) { u64 n = coral_next(); if (gps_t < n) n = gps_t; if (((da[0].acr | da[1].acr) & 1) && NOW + A_STEP < n) n = NOW + A_STEP; if (tp.down && tp.t + SEC / 100 < n) n = tp.t + SEC / 100; if (ic_st && ic_st != 3 && ic_t < n) n = ic_t; if (mc_h != mc_e && mc_q[mc_h & 15].t < n) n = mc_q[mc_h & 15].t; return n; }
#define S(x) f(&x, sizeof x)
void dev_snap(void (*f)(void *, size_t)) { S(hd); S(ac); S(hac_cr); S(hac_ar); S(hac_dr); S(hac_tier); S(hac_rier); S(hac_acr); S(hac_rsr); S(dcr); S(da); S(tp); S(ic); S(ic_t); S(ic_st); S(im); S(im_ptr); S(im_first); S(mc_b); S(mc_n); S(mc_q); S(mc_h); S(mc_e); S(keys_up); }
int audio_rate(void) { return (int)dma_rate(); }
