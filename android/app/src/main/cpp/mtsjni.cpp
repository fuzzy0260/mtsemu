/* mtsjni - runs the MTS-250A session on its own thread: pacing, sound (AAudio) and the calls
 * from Java (Native.java). The emulator belongs to the thread; Java queues input and reads copies.
 * The shared logic (boot, provisioning, GPS, saved state) is core/session.cpp. */
#include <aaudio/AAudio.h>
#include <android/log.h>
#include <jni.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <sys/resource.h>
#include <string>
#include "session.h"
extern "C" {
#include "mach.h"
#include "dev.h"
}

#define LOG(...) __android_log_print(ANDROID_LOG_INFO, "mtsemu", __VA_ARGS__)
#define SW 400
#define SH 234
#define PIX (SW * SH)
#define RING 65536u
enum { EV_BTN, EV_TOUCH, EV_GPS, EV_IGN, EV_POWER, EV_SAVE, EV_LOAD };

struct Ev { int kind, a, b, c; double da, db, dc, dd, de; };
static struct {
    pthread_t th; pthread_mutex_t mu; pthread_cond_t cv; int running, quit;
    std::string fw, run; Session S; int resume;
    Ev ev[128]; int nev;
    uint32_t pix[1024 * 768]; int sw, sh; uint32_t serial; int state, speed; char note[160];
    double glat, glon, ghead, gkmh; int gon;
    int16_t ring[RING * 2]; atomic_uint wr, rd; atomic_int playing, broken; unsigned prefill; uint32_t rate; AAudioStream *out;
} G = { .mu = PTHREAD_MUTEX_INITIALIZER, .cv = PTHREAD_COND_INITIALIZER };

static double now(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec + t.tv_nsec * 1e-9; }
static void nap(double s) {
    struct timespec t; clock_gettime(CLOCK_REALTIME, &t); t.tv_sec += (time_t)s; t.tv_nsec += (long)((s - (time_t)s) * 1e9);
    if (t.tv_nsec >= 1000000000) { t.tv_sec++; t.tv_nsec -= 1000000000; }
    pthread_cond_timedwait(&G.cv, &G.mu, &t);
}

/* ---- sound out (AAudio) */
static aaudio_data_callback_result_t play(AAudioStream *st, void *ud, void *buf, int32_t n) {
    int16_t *o = (int16_t *)buf; unsigned r = atomic_load(&G.rd), have = atomic_load(&G.wr) - r; int32_t i = 0; (void)st; (void)ud;
    if (!atomic_load(&G.playing) && have >= G.prefill) atomic_store(&G.playing, 1);
    if (atomic_load(&G.playing)) for (; i < n && (unsigned)i < have; i++) { o[2 * i] = G.ring[((r + i) & (RING - 1)) * 2]; o[2 * i + 1] = G.ring[((r + i) & (RING - 1)) * 2 + 1]; }
    if (i < n) { atomic_store(&G.playing, 0); memset(o + 2 * i, 0, (size_t)(n - i) * 4); }
    atomic_store(&G.rd, r + (unsigned)i); return AAUDIO_CALLBACK_RESULT_CONTINUE;
}
static void gone(AAudioStream *st, void *ud, aaudio_result_t e) { (void)st; (void)ud; (void)e; atomic_store(&G.broken, 1); }
static void close_out(void) { if (G.out) { AAudioStream_requestStop(G.out); AAudioStream_close(G.out); G.out = 0; } }
static void open_out(uint32_t rate) {
    AAudioStreamBuilder *b; close_out(); atomic_store(&G.rd, atomic_load(&G.wr)); atomic_store(&G.playing, 0); atomic_store(&G.broken, 0); G.rate = rate; G.prefill = rate / 4;
    if (AAudio_createStreamBuilder(&b)) return;
    AAudioStreamBuilder_setFormat(b, AAUDIO_FORMAT_PCM_I16); AAudioStreamBuilder_setChannelCount(b, 2); AAudioStreamBuilder_setSampleRate(b, (int32_t)rate);
    AAudioStreamBuilder_setPerformanceMode(b, AAUDIO_PERFORMANCE_MODE_POWER_SAVING);
    AAudioStreamBuilder_setDataCallback(b, play, 0); AAudioStreamBuilder_setErrorCallback(b, gone, 0);
    if (AAudioStreamBuilder_openStream(b, &G.out)) G.out = 0; else AAudioStream_requestStart(G.out);
    AAudioStreamBuilder_delete(b); if (G.out) LOG("audio %u Hz", rate);
}
static void s_audio(const int16_t *p, int n) {
    uint32_t rate = (uint32_t)audio_rate(); unsigned w = atomic_load(&G.wr); int i;
    if (rate != G.rate || atomic_load(&G.broken)) open_out(rate);
    if (!G.out) return;
    for (i = 0; i < n && w - atomic_load(&G.rd) < RING; i++, w++) { G.ring[(w & (RING - 1)) * 2] = p[2 * i]; G.ring[(w & (RING - 1)) * 2 + 1] = p[2 * i + 1]; }
    atomic_store(&G.wr, w);
}

/* ---- the emulator thread */
static void publish(void) {
    static uint32_t b[1024 * 768]; int w, h;
    if (!G.S.screen(b, &w, &h) || w < 16 || h < 16 || w > 1024 || h > 768) return;   /* whatever size the display reports */
    size_t n = (size_t)w * h;
    pthread_mutex_lock(&G.mu);
    if (w != G.sw || h != G.sh) { G.sw = w; G.sh = h; memcpy(G.pix, b, n * 4); G.serial++; }
    else if (memcmp(G.pix, b, n * 4)) { memcpy(G.pix, b, n * 4); G.serial++; }
    G.S.gpsState(&G.glat, &G.glon, &G.ghead, &G.gkmh, &G.gon);
    pthread_mutex_unlock(&G.mu);
}
static void *run(void *arg) {
    (void)arg; setpriority(PRIO_PROCESS, (id_t)gettid(), -8);
    auto note = [](int st, const char *t) { pthread_mutex_lock(&G.mu); G.state = st; strncpy(G.note, t, sizeof G.note - 1); G.note[sizeof G.note - 1] = 0; pthread_mutex_unlock(&G.mu); };
    auto prog = [](int p) { pthread_mutex_lock(&G.mu); G.speed = p; pthread_mutex_unlock(&G.mu); };
    auto cons = [](char) {};
    audio_out = s_audio;
    if (!G.S.begin(G.fw, G.run, note, prog, cons, G.resume != 0)) { publish(); return 0; }   /* resume only if asked; else fresh power-on */
    G.S.gpsFeed(1);                              /* the phone's GPS gives absolute fixes; do not dead-reckon on top */
    G.S.ignition(1);                            /* no alternator wire on a phone: keep the "battery" warning away */
    double w0 = now(), mark = w0, shown = 0; uint64_t v0 = G.S.clock(), vm = v0;
    double kdown[10] = {}, kup[10] = {}, tdown = 0, tup = 0; int kheld[10] = {};
    for (;;) {
        Ev q[128]; int n, quit;
        pthread_mutex_lock(&G.mu); n = G.nev; memcpy(q, G.ev, (size_t)n * sizeof(Ev)); G.nev = 0; quit = G.quit; pthread_mutex_unlock(&G.mu);
        if (quit) break;
        double emu = (double)G.S.clock() / SEC;
        for (int i = 0; i < n; i++) { Ev &e = q[i]; switch (e.kind) {
            case EV_BTN: if (e.b) { G.S.key(e.a, 1); kdown[e.a] = emu; kup[e.a] = 0; kheld[e.a] = 1; } else if (kheld[e.a]) { double u = kdown[e.a] + 0.4; kup[e.a] = emu > u ? emu : u; } break;
            case EV_TOUCH: if (e.a) { if (!tdown) tdown = emu; tup = 0; G.S.touch(1, e.b, e.c); } else if (tdown) { double u = tdown + 0.2; tup = emu > u ? emu : u; } break;
            case EV_GPS: if (e.a) {
                    double acc = e.de, hdop = acc > 0 ? acc / 5.0 : 1.0; if (hdop < 0.8) hdop = 0.8; if (hdop > 50) hdop = 50;   /* phone accuracy (m) -> HDOP */
                    int sat = (acc <= 0 || acc < 8) ? 9 : acc < 20 ? 7 : acc < 40 ? 5 : 4;
                    char s[96]; snprintf(s, sizeof s, "%.7f,%.7f,%.1f,%.1f,%.1f,%d", e.da, e.db, e.dc, e.dd, hdop, sat); G.S.gpsSet(s);
                } else G.S.gpsSet("off"); break;
            case EV_IGN: G.S.ignition(e.a); break;
            case EV_POWER: for (int k = 0; k < 10; k++) { G.S.key(k, 0); kheld[k] = 0; kup[k] = 0; } tdown = tup = 0; G.S.powerCycle(); w0 = now(); v0 = vm = G.S.clock(); break;
            case EV_SAVE: G.S.save(); break;
            case EV_LOAD: for (int k = 0; k < 10; k++) { G.S.key(k, 0); kheld[k] = 0; kup[k] = 0; } tdown = tup = 0; G.S.loadState(); w0 = now(); v0 = vm = G.S.clock(); break;
        } }
        double t = now(), due = (t - w0) - (double)(G.S.clock() - v0) / SEC;
        if (due > 0.25) { w0 = t; v0 = G.S.clock(); due = 0.01; }
        if (G.S.halted()) { note(SS_FAILED, "CPU가 멈췄습니다. 전원을 다시 켜세요"); pthread_mutex_lock(&G.mu); if (!G.nev && !G.quit) nap(0.2); pthread_mutex_unlock(&G.mu); continue; }
        if (due < 0.002) { pthread_mutex_lock(&G.mu); if (!G.nev && !G.quit) nap(0.004); pthread_mutex_unlock(&G.mu); }
        else G.S.step((uint64_t)((due < 0.02 ? due : 0.02) * SEC));
        emu = (double)G.S.clock() / SEC;
        for (int i = 0; i < 10; i++) if (kup[i] && emu >= kup[i]) { G.S.key(i, 0); kup[i] = 0; kheld[i] = 0; }
        if (tup && emu >= tup) { G.S.touch(0, 0, 0); tup = tdown = 0; }
        t = now(); if (t - shown > 0.033) { shown = t; publish(); }
        if (t - mark >= 1) { pthread_mutex_lock(&G.mu); G.speed = (int)((double)(G.S.clock() - vm) / SEC / (t - mark) * 100 + 0.5); pthread_mutex_unlock(&G.mu); mark = t; vm = G.S.clock(); }
    }
    for (int i = 0; i < 10; i++) G.S.key(i, 0); G.S.touch(0, 0, 0);
    close_out(); if (!G.S.halted()) G.S.save(); LOG("stopped"); return 0;   /* 나갈 때 저장해 두어 "이어서 시작"에 대비 */
}

/* ---- Java */
#define JF(ret, name) extern "C" JNIEXPORT ret JNICALL Java_kr_pe_podo_mtsemu_Native_##name
static std::string str(JNIEnv *e, jbyteArray a) { jsize n = e->GetArrayLength(a); std::string s((size_t)n, 0); if (n) e->GetByteArrayRegion(a, 0, n, (jbyte *)&s[0]); return s; }
static void post(const Ev &v) { pthread_mutex_lock(&G.mu); if (G.nev < 128) G.ev[G.nev++] = v; pthread_cond_signal(&G.cv); pthread_mutex_unlock(&G.mu); }

JF(void, start)(JNIEnv *e, jclass k, jbyteArray fw, jbyteArray rundir, jboolean resume) {
    (void)k; if (G.running) return;
    G.fw = str(e, fw); G.run = str(e, rundir); G.resume = resume; G.quit = G.nev = 0; G.serial = 0; G.sw = G.sh = 0; G.state = SS_PREPARING; G.note[0] = 0;
    G.running = !pthread_create(&G.th, 0, run, 0);
}
JF(void, stop)(JNIEnv *e, jclass k) {
    (void)e; (void)k; if (!G.running) return;
    pthread_mutex_lock(&G.mu); G.quit = 1; pthread_cond_signal(&G.cv); pthread_mutex_unlock(&G.mu); pthread_join(G.th, 0); G.running = 0;
}
JF(void, button)(JNIEnv *e, jclass k, jint id, jboolean down) { (void)e; (void)k; Ev v = {}; v.kind = EV_BTN; v.a = id; v.b = down; post(v); }
JF(void, touch)(JNIEnv *e, jclass k, jint down, jint x, jint y) { (void)e; (void)k; Ev v = {}; v.kind = EV_TOUCH; v.a = down; v.b = x; v.c = y; post(v); }
JF(void, gps)(JNIEnv *e, jclass k, jdouble lat, jdouble lon, jdouble head, jdouble kmh, jint on, jdouble acc) { (void)e; (void)k; Ev v = {}; v.kind = EV_GPS; v.a = on; v.da = lat; v.db = lon; v.dc = head; v.dd = kmh; v.de = acc; post(v); }
JF(void, ignition)(JNIEnv *e, jclass k, jboolean on) { (void)e; (void)k; Ev v = {}; v.kind = EV_IGN; v.a = on; post(v); }
JF(void, powerCycle)(JNIEnv *e, jclass k) { (void)e; (void)k; Ev v = {}; v.kind = EV_POWER; post(v); }
JF(void, save)(JNIEnv *e, jclass k) { (void)e; (void)k; Ev v = {}; v.kind = EV_SAVE; post(v); }
JF(void, load)(JNIEnv *e, jclass k) { (void)e; (void)k; Ev v = {}; v.kind = EV_LOAD; post(v); }
JF(jint, screen)(JNIEnv *e, jclass k, jintArray out, jint serial) {
    static jint px[1024 * 768]; jint ser; int w, h; (void)k;
    pthread_mutex_lock(&G.mu); ser = (jint)G.serial; w = G.sw; h = G.sh; if (ser != serial && w > 0) memcpy(px, G.pix, (size_t)w * h * 4); pthread_mutex_unlock(&G.mu);
    if (ser != serial && w > 0) e->SetIntArrayRegion(out, 0, w * h, px);
    return ser;
}
/* out: state, speed %, km/h, heading, gps on, lat*1e6, lon*1e6, frame width, frame height */
JF(void, status)(JNIEnv *e, jclass k, jintArray out) {
    jint v[9]; (void)k; pthread_mutex_lock(&G.mu);
    v[0] = G.state; v[1] = G.speed; v[2] = (jint)(G.gkmh + 0.5); v[3] = (jint)(G.ghead + 0.5); v[4] = G.gon; v[5] = (jint)(G.glat * 1e6); v[6] = (jint)(G.glon * 1e6);
    v[7] = G.sw; v[8] = G.sh;
    pthread_mutex_unlock(&G.mu); e->SetIntArrayRegion(out, 0, 9, v);
}
JF(jbyteArray, note)(JNIEnv *e, jclass k) {
    char b[160]; (void)k; pthread_mutex_lock(&G.mu); memcpy(b, G.note, sizeof b); pthread_mutex_unlock(&G.mu);
    jsize n = (jsize)strlen(b); jbyteArray a = e->NewByteArray(n); if (a) e->SetByteArrayRegion(a, 0, n, (const jbyte *)b); return a;
}
