#include "player.h"
#include "session.h"
#include <windows.h>
#include <mmsystem.h>
#include <atomic>
#include <deque>
#include <filesystem>
#include <vector>
extern "C" {
#include "mach.h"
#include "dev.h"
#include "coral.h"
}
namespace fs = std::filesystem;
static CRITICAL_SECTION mu; static HANDLE th, wake; static fs::path root; static bool quit, ready;
struct Lock { Lock() { EnterCriticalSection(&mu); } ~Lock() { LeaveCriticalSection(&mu); } };
struct Ev { char kind; int a, b, c; std::string s; };
static std::deque<Ev> evq; static Info info; static std::string con; static std::atomic<bool> muted;
static uint32_t pix[1024 * 768]; static int pw, ph; static unsigned pser;
static double now() { static LARGE_INTEGER f; LARGE_INTEGER c; if (!f.QuadPart) QueryPerformanceFrequency(&f); QueryPerformanceCounter(&c); return (double)c.QuadPart / f.QuadPart; }

/* ---- sound: a ring filled by the emulator and emptied by a feeder thread */
enum { RING = 1 << 16, NBUF = 4 };
static int16_t ring[RING * 2]; static std::atomic<unsigned> rd, wr; static std::atomic<bool> stop_out; static bool playing; static unsigned prefill; static int rate; static double retry;
static struct { HWAVEOUT h; WAVEHDR hdr[NBUF]; std::vector<int16_t> mem; unsigned n; HANDLE ev, th; } O;
static DWORD WINAPI feed(void *) {
    while (!stop_out) {
        for (auto &h : O.hdr) if (h.dwFlags & WHDR_DONE) {
            int16_t *o = (int16_t *)h.lpData; unsigned r = rd, have = wr - r, i = 0; if (!playing && have >= prefill) playing = true;
            if (playing) for (; i < O.n && i < have; i++) { unsigned k = (r + i) & (RING - 1); o[2 * i] = ring[k * 2]; o[2 * i + 1] = ring[k * 2 + 1]; }
            if (i < O.n) { playing = false; memset(o + 2 * i, 0, (O.n - i) * 4); }
            rd = r + i; if (waveOutWrite(O.h, &h, sizeof h)) return 0;
        }
        WaitForSingleObject(O.ev, 200);
    }
    return 0;
}
static void close_out() {
    if (!O.h) return;
    stop_out = true; SetEvent(O.ev); WaitForSingleObject(O.th, INFINITE); CloseHandle(O.th); waveOutReset(O.h);
    for (auto &h : O.hdr) waveOutUnprepareHeader(O.h, &h, sizeof h);
    waveOutClose(O.h); CloseHandle(O.ev); O.h = 0;
}
static void open_out(int hz) {
    close_out(); WAVEFORMATEX f = { WAVE_FORMAT_PCM, 2, (DWORD)hz, (DWORD)hz * 4, 4, 16, 0 }; rate = hz; prefill = hz / 4; O.n = hz / 50; rd = wr.load(); playing = false; stop_out = false;
    O.ev = CreateEventW(0, FALSE, FALSE, 0);
    if (waveOutOpen(&O.h, WAVE_MAPPER, &f, (DWORD_PTR)O.ev, 0, CALLBACK_EVENT)) { O.h = 0; CloseHandle(O.ev); retry = now() + 3; return; }
    O.mem.assign(O.n * 2 * NBUF, 0);
    for (int i = 0; i < NBUF; i++) { O.hdr[i] = WAVEHDR(); O.hdr[i].lpData = (LPSTR)&O.mem[O.n * 2 * i]; O.hdr[i].dwBufferLength = O.n * 4; waveOutPrepareHeader(O.h, &O.hdr[i], sizeof(WAVEHDR)); O.hdr[i].dwFlags |= WHDR_DONE; }
    O.th = CreateThread(0, 0, feed, 0, 0, 0);
}
static void sound(const int16_t *p, int n) {
    if (muted) return;
    int hz = audio_rate(); if ((!O.h || hz != rate) && now() > retry) open_out(hz);
    if (!O.h) return;
    unsigned w = wr; for (int i = 0; i < n && w - rd < RING; i++, w++) { ring[(w & (RING - 1)) * 2] = p[2 * i]; ring[(w & (RING - 1)) * 2 + 1] = p[2 * i + 1]; }
    wr = w;
}

/* ---- what the window reads */
static void note(State s, const char *t) { Lock l; info.state = s; info.note = t; }
static void show() { static uint32_t b[1024 * 768]; int w, h; if (!coral_frame(b, &w, &h)) return; Lock l; if (w != pw || h != ph || memcmp(pix, b, (size_t)w * h * 4)) { memcpy(pix, b, (size_t)w * h * 4); pw = w; ph = h; pser++; } }
static void blank() { Lock l; memset(pix, 0, sizeof pix); pw = 400; ph = 234; pser++; }
static Session S;                                   /* the shared emulator session (core/session.cpp) */

/* ---- the emulator thread: pacing, sound and the window's events; the session does the rest */
static DWORD WINAPI run(void *) {
    audio_out = sound; blank();
    auto note2 = [](int st, const char *t) { note((State)st, t); };
    auto prog = [](int p) { Lock l; info.speed = p; };
    auto cons = [](char ch) { if (ch) { Lock l; if (con.size() < 1u << 20) con += ch; } };
    if (!S.begin((root / "firmware/mts250a").string(), (root / "run").string(), note2, prog, cons)) return 0;   /* begin set the failure note */
    timeBeginPeriod(1);
    auto emu = [] { return (double)S.clock() / SEC; };
    double w0 = now(), mark = w0, shown = 0; u64 v0 = S.clock(), vm = v0; double kdown[10] = {}, kup[10] = {}, tdown = 0, tup = 0; bool kheld[10] = {};
    for (;;) {
        std::deque<Ev> q; bool end; { Lock l; q.swap(evq); end = quit; }
        for (auto &v : q) switch (v.kind) {
            case 'k': if (v.b) { S.key(v.a, 1); kdown[v.a] = emu(); kup[v.a] = 0; kheld[v.a] = true; } else if (kheld[v.a]) kup[v.a] = max(emu(), kdown[v.a] + 0.4); break;   /* the firmware ignores shorter presses */
            case 't': if (v.a) { if (!tdown) tdown = emu(); tup = 0; S.touch(1, v.b, v.c); } else if (tdown) tup = max(emu(), tdown + 0.2); break;
            case 'c': S.type(v.s.c_str()); break;
            case 'i': S.ignition(v.a); break;
            case 'g': S.gpsSet(v.s.c_str()); break;
            case 'd': S.drive(v.a, v.b); break;
            case 's': note(SAVING, "저장 중"); { bool ok = S.save(); note(RUNNING, ok ? "" : "상태를 저장하지 못했습니다"); } w0 = now(); v0 = S.clock(); break;
            case 'p': for (int i = 0; i < 10; i++) { S.key(i, 0); kheld[i] = false; kup[i] = 0; } tdown = tup = 0; S.powerCycle(); note(RUNNING, ""); w0 = now(); v0 = vm = S.clock(); blank(); break;
        }
        { double la, lo, he, km; int on; S.gpsState(&la, &lo, &he, &km, &on); Lock l; info.lat = la; info.lon = lo; info.head = he; info.kmh = km; }
        if (end) break;
        double t = now(), due = (t - w0) - (double)(S.clock() - v0) / SEC;
        if (due > 0.25) { w0 = t; v0 = S.clock(); due = 0.01; }                      /* too slow to keep up: do not catch up */
        if (S.halted()) { note(FAILED, "CPU가 멈췄습니다. 전원을 다시 켜세요"); WaitForSingleObject(wake, 200); continue; }
        if (due < 0.002) { WaitForSingleObject(wake, 3); continue; }
        S.step((u64)(min(due, 0.02) * SEC));
        for (int i = 0; i < 10; i++) if (kup[i] && emu() >= kup[i]) { S.key(i, 0); kup[i] = 0; kheld[i] = false; }
        if (tup && emu() >= tup) { S.touch(0, 0, 0); tup = tdown = 0; }
        t = now(); if (t - shown > 0.033) { shown = t; show(); }
        if (t - mark >= 1) { Lock l; info.speed = (int)((double)(S.clock() - vm) / SEC / (t - mark) * 100 + 0.5); info.t = emu(); mark = t; vm = S.clock(); }
    }
    for (int i = 0; i < 10; i++) S.key(i, 0);
    S.touch(0, 0, 0);
    close_out(); note(SAVING, "저장 중"); if (!S.halted() && emu() > 1) S.save(); timeEndPeriod(1); note(STOPPED, ""); return 0;
}

/* ---- called by the window */
static void post(Ev e) { { Lock l; evq.push_back(std::move(e)); } SetEvent(wake); }
bool player_start(const std::wstring &r) { if (!ready) { InitializeCriticalSection(&mu); wake = CreateEventW(0, FALSE, FALSE, 0); ready = true; } root = r; info = Info(); info.state = PREPARING; th = CreateThread(0, 0, run, 0, 0, 0); return th != 0; }
void player_stop() { if (!th) return; { Lock l; quit = true; } SetEvent(wake); WaitForSingleObject(th, INFINITE); CloseHandle(th); th = 0; }
void player_key(int k, bool d) { if (k >= 0 && k < 10) post({ 'k', k, d }); }
void player_touch(bool d, int x, int y) { post({ 't', d, x < 0 ? 0 : x > 399 ? 399 : x, y < 0 ? 0 : y > 233 ? 233 : y }); }
void player_type(const std::string &s) { post({ 'c', 0, 0, 0, s }); }
void player_power() { post({ 'p' }); }
void player_ignition(bool on) { post({ 'i', on }); }
void player_mute(bool on) { muted = on; }
void player_drive(int k, int t) { post({ 'd', k, t }); }
bool player_gps(const std::string &s) { if (!gps_check(s.c_str())) return false; post({ 'g', 0, 0, 0, s }); return true; }
void player_save() { post({ 's' }); }
Info player_info() { Lock l; return info; }
bool player_frame(uint32_t *o, int *w, int *h, unsigned *s) { Lock l; if (*s == pser) return false; *s = pser; *w = pw; *h = ph; memcpy(o, pix, (size_t)pw * ph * 4); return true; }
std::string player_console() { Lock l; std::string s; s.swap(con); return s; }
