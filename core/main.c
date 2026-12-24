/* command line runner: mts250 flash.bin [-t seconds] [-v] [-x] [-k sec:text] [-b addr] */
#include "mach.h"
#include "coral.h"
#include "dev.h"
#include <stdlib.h>
#include <string.h>
#include <time.h>
static void out(int p, u8 ch) { static int last = -1; if (p == 0) { mcu_rx(ch); return; } if (p == 2) { gps_rx(ch); return; } if (p != 1) { if (last != p) fprintf(stderr, "<s%d>", p); last = p; fprintf(stderr, "%02x ", ch); return; } last = p; putchar(ch); fflush(stdout); }
static void regs(void) {
    SH4 *c = &cpu; fprintf(stderr, "pc=%08x pr=%08x sr=%08x vbr=%08x gbr=%08x spc=%08x ssr=%08x tea=%08x expevt=%x pteh=%08x\n", c->pc, c->pr, c->sr | c->t, c->vbr, c->gbr, c->spc, c->ssr, c->tea, c->expevt, c->pteh);
    for (int i = 0; i < 16; i++) fprintf(stderr, "r%d=%08x%s", i, c->r[i], (i & 7) == 7 ? "\n" : " ");
}
static u32 ring[256]; static int rp; static u32 brk_at, dump[17];
static int hook(SH4 *c, u32 pc) { ring[rp++ & 255] = pc; if (pc == brk_at && brk_at) { fprintf(stderr, "break\n"); return 1; } (void)c; return 0; }
void mach_exc(SH4 *c, u32 code, u32 pc) {
    if (code == 0x160) { if (sh4_trace_exc > 1) fprintf(stderr, "[trapa %u r0=%x r4=%x r5=%x r6=%x pc=%08x]\n", c->tra >> 2, c->r[0], c->r[4], c->r[5], c->r[6], pc); return; }
    u16 op = 0; sh4_peek(c, pc, &op, 2); if (code >= 0x800 && sh4_trace_exc < 2) return;
    fprintf(stderr, "[exc %x op=%04x sr=%08x pc=%08x tea=%08x pr=%08x asid=%x]\n", code, op, c->sr, pc, c->tea, c->pr, c->pteh & 255);
}
/* -T file: count how often the listed code addresses ("hex name" lines) run, per address space */
static struct { u32 a; char nm[64]; u32 n[256]; int next; } *tf; static int ntf; static short tfh[65536];
static int tf_hook(SH4 *c, u32 pc) { for (int i = tfh[(pc >> 1) & 65535]; i; i = tf[i - 1].next) if (tf[i - 1].a == pc) { tf[i - 1].n[c->pteh & 255]++; break; } return 0; }
static void tf_load(const char *p) { FILE *f = fopen(p, "r"); tf = calloc(16384, sizeof *tf); while (f && ntf < 16384 && fscanf(f, "%x %63s", &tf[ntf].a, tf[ntf].nm) == 2) { short *h = &tfh[(tf[ntf].a >> 1) & 65535]; tf[ntf].next = *h; *h = (short)++ntf; } if (f) fclose(f); sh4_step_hook = tf_hook; }
static void tf_show(void) { for (int i = 0; i < ntf; i++) for (int s = 0; s < 256; s++) if (tf[i].n[s]) fprintf(stderr, "HIT %02x %7u %08x %s\n", s, tf[i].n[s], tf[i].a, tf[i].nm); }
static FILE *wav; static unsigned wavn;
static void wav_put(const int16_t *lr, int n) { fwrite(lr, 4, n, wav); wavn += n * 4; }
static void wav_end(void) { u32 h[11] = { 0x46464952, wavn + 36, 0x45564157, 0x20746d66, 16, 0x20001, (u32)audio_rate(), (u32)audio_rate() * 4, 0x100004, 0x61746164, wavn }; fseek(wav, 0, SEEK_SET); fwrite(h, 4, 11, wav); fclose(wav); }
/* screen position to raw panel value, from calib.localhost "0x0:399x233:57 3938 3971 247" */
static void tap(int d, int x, int y) { touch_set(d, 57 + x * (3938 - 57) / 399, 3971 + y * (247 - 3971) / 233); }
extern u64 n_loop, n_mmio;
int main(int ac, char **av) {
    const char *vdump = 0, *load = 0, *keep = 0, *shot = 0, *save = 0; double every = 0; int nshot = 1; double t = 5; struct { double at; char *s; } key[64]; int nk = 0; struct { double at; int x, y, st; } pt[64]; int np = 0; struct { double at; int c, a, b; } mu[32]; int nm = 0; struct { double at, len; int b, st; } hk[32]; int nh = 0; struct { double at; char *s; } gp[32]; int ng = 0; memset(hk, 0, sizeof hk); memset(pt, 0, sizeof pt);
    for (int i = 2; i < ac; i++) {
        if (!strcmp(av[i], "-t")) t = atof(av[++i]); else if (!strcmp(av[i], "-v")) log_mmio = 1; else if (!strcmp(av[i], "-x")) sh4_trace_exc++;
        else if (!strcmp(av[i], "-k")) { char *q = strchr(av[++i], ':'); key[nk].at = atof(av[i]); key[nk++].s = q + 1; }
        else if (!strcmp(av[i], "-a")) { wav = fopen(av[++i], "wb"); if (wav) { fseek(wav, 44, SEEK_SET); audio_out = wav_put; } }
        else if (!strcmp(av[i], "-p")) { if (np < 64 && sscanf(av[++i], "%lf:%d,%d", &pt[np].at, &pt[np].x, &pt[np].y) == 3) np++; }   /* tap for 0.15 s */
        else if (!strcmp(av[i], "-K")) { if (nh < 32 && (hk[nh].len = 0.4, sscanf(av[++i], "%lf:%d:%lf", &hk[nh].at, &hk[nh].b, &hk[nh].len) >= 2)) nh++; }   /* front key: time:number[:seconds held] */
        else if (!strcmp(av[i], "-u")) { double w; int c, a, b; if (nm < 32 && sscanf(av[++i], "%lf:%x,%x,%x", &w, &c, &a, &b) == 4) { mu[nm].at = w; mu[nm].c = c; mu[nm].a = a; mu[nm++].b = b; } }   /* frame from the microcomputer */
        else if (!strcmp(av[i], "-g")) { char *s = av[++i], *c = strchr(s, ':'); if (ng < 32) { gp[ng].at = c ? atof(s) : 0; gp[ng].s = c ? c + 1 : s; if (!gps_check(gp[ng].s)) { fprintf(stderr, "bad position %s\n", s); return 1; } ng++; } }   /* [time:]lat,lon[,heading] or off */
        else if (!strcmp(av[i], "-i")) alt_level = atoi(av[++i]);   /* alternator signal */
        else if (!strcmp(av[i], "-T")) tf_load(av[++i]);
        else if (!strcmp(av[i], "-V")) vdump = av[++i];
        else if (!strcmp(av[i], "-l")) load = av[++i]; else if (!strcmp(av[i], "-w")) keep = av[++i]; else if (!strcmp(av[i], "-c")) { if (!card_open(av[++i])) fprintf(stderr, "cannot open card %s\n", av[i]); } else if (!strcmp(av[i], "-o")) save = av[++i]; else if (!strcmp(av[i], "-S")) every = atof(av[++i]); else if (!strcmp(av[i], "-s")) shot = av[++i];
        else if (!strcmp(av[i], "-m")) { int j = 0; while (dump[j]) j++; if (j < 16) dump[j] = strtoul(av[++i], 0, 16); }
        else if (!strcmp(av[i], "-b")) { brk_at = strtoul(av[++i], 0, 16); sh4_step_hook = hook; } else if (!strcmp(av[i], "-r")) sh4_step_hook = hook;
    }
    if (ac < 2 || !mach_init(av[1])) { fprintf(stderr, "usage: mts250 flash.bin [-t s] [-v] [-x] [-k s:text]\n"); return 1; }
    uart_out = out; clock_t c0 = clock(), pc0 = c0; int prog = getenv("PROG") != 0; int k = 0;
    if (load && !mach_load(load)) { fprintf(stderr, "cannot load snapshot %s\n", load); return 1; }
    for (int i = 0; i < ng; i++) if (gp[i].at <= 0) { gps_parse(gp[i].s); gp[i].at = -1; }
    u64 end = (u64)(t * SEC), q = cpu.icount; if (every > 0) while (nshot * every * SEC <= q) nshot++;   /* -t and -k are times since power-on, also after -l */
    while (cpu.icount < end) {
        q += SEC / 100; mach_run(q < end ? q : end); if (cpu.halted) break; if (every > 0 && cpu.icount >= (u64)(nshot * every * SEC)) { char b[300]; snprintf(b, 300, "%s%03d.bmp", shot, nshot++); coral_shot(b); } if (prog && clock() - pc0 > CLOCKS_PER_SEC * 2) { pc0 = clock(); fprintf(stderr, "[%.2f s emu, %.1f host, pc=%08x pr=%08x sr=%08x asid=%x exc=%llu tlb=%llu irq=%llu evt=%x loop=%llu mmio=%llu]\n", (double)cpu.icount / SEC, (double)(pc0 - c0) / CLOCKS_PER_SEC, cpu.pc, cpu.pr, cpu.sr, cpu.pteh & 255, cpu.n_exc, cpu.n_tlb, cpu.n_irq, cpu.irq_evt, n_loop, n_mmio); }
        for (int i = 0; i < np; i++) { double w = (double)cpu.icount / SEC; if (!pt[i].st && w >= pt[i].at) { pt[i].st = 1; tap(1, pt[i].x, pt[i].y); } else if (pt[i].st == 1 && w >= pt[i].at + 0.3) { pt[i].st = 2; tap(0, 0, 0); } }
        for (int i = 0; i < nh; i++) { double w = (double)cpu.icount / SEC; if (!hk[i].st && w >= hk[i].at) { hk[i].st = 1; key_set(hk[i].b, 1); } else if (hk[i].st == 1 && w >= hk[i].at + hk[i].len) { hk[i].st = 2; key_set(hk[i].b, 0); } }
        for (int i = 0; i < nm; i++) if (mu[i].at >= 0 && cpu.icount >= (u64)(mu[i].at * SEC)) { mcu_send(mu[i].c, mu[i].a, mu[i].b, 0); mu[i].at = -1; }
        for (int i = 0; i < ng; i++) if (gp[i].at > 0 && cpu.icount >= (u64)(gp[i].at * SEC)) { gps_parse(gp[i].s); gp[i].at = -1; }
        while (k < nk && cpu.icount >= (u64)(key[k].at * SEC)) { char b[512]; int n = 0; for (char *s = key[k].s; *s && n < 510; s++) { if (*s == '\\' && s[1] == 'n') { b[n++] = '\r'; s++; } else b[n++] = *s; } mach_key(1, b, n); k++; }
    }
    double s = (double)(clock() - c0) / CLOCKS_PER_SEC;
    if (getenv("PROG")) { extern u64 idle_skipped; fprintf(stderr, "idle skipped %.2f s, loops %llu\n", (double)idle_skipped / SEC, n_loop); }
    fprintf(stderr, "\n-- %.2f s emulated, %.2f s host, exc=%llu tlb=%llu irq=%llu\n", (double)cpu.icount / SEC, s, cpu.n_exc, cpu.n_tlb, cpu.n_irq); regs();
    for (int k = 0; k < 16 && dump[k]; k++) { u8 b[256]; int n = sh4_peek(&cpu, dump[k] < 16 ? cpu.r[dump[k]] : dump[k], b, 256); fprintf(stderr, "mem %08x:", dump[k]);
        for (int i = 0; i < n; i += 4) fprintf(stderr, "%s%08x", (i & 31) ? " " : "\n  ", *(u32 *)(b + i)); fprintf(stderr, "\n  "); for (int i = 0; i < n; i++) fputc(b[i] >= 32 && b[i] < 127 ? b[i] : '.', stderr); fprintf(stderr, "\n"); }
    if (ntf) tf_show();
    if (wav) wav_end();
    if (vdump) { FILE *f = fopen(vdump, "wb"); if (f) { fwrite(vram, 1, 0x02000000, f); fclose(f); } }
    if (keep && !mach_save(keep)) fprintf(stderr, "cannot save snapshot\n");
    if (save) { FILE *f = fopen(save, "wb"); if (!f || fwrite(flash, 1, FLASH_SIZE, f) != FLASH_SIZE) fprintf(stderr, "cannot save flash\n"); if (f) fclose(f); }
    if (shot) { if (!every && !coral_shot(shot)) fprintf(stderr, "no picture\n"); coral_dump(); }
    if (sh4_step_hook == hook) { fprintf(stderr, "trail:"); for (int i = 64; i > 0; i--) fprintf(stderr, " %08x", ring[(rp - i) & 255]); fprintf(stderr, "\n"); }
    return 0;
}
