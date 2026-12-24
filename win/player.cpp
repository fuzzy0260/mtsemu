#include "player.h"
#include "card.h"
#include <windows.h>
#include <mmsystem.h>
#include <atomic>
#include <cmath>
#include <deque>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <vector>
extern "C" {
#include "mach.h"
#include "dev.h"
#include "coral.h"
void mach_exc(SH4 *, u32, u32) {}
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

/* ---- serial ports: 0 microcomputer, 1 console, 2 GPS receiver */
static std::string plog; static bool prep;                                      /* console output while preparing */
static void uart(int port, u8 ch) { if (port == 0) mcu_rx(ch); else if (port == 2) gps_rx(ch); else if (port == 1 && ch) { if (prep) plog += (char)ch; Lock l; if (con.size() < 1 << 20) con += (char)ch; } }
static void note(State s, const char *t) { Lock l; info.state = s; info.note = t; }
static double emu() { return (double)cpu.icount / SEC; }
static void show() { static uint32_t b[1024 * 768]; int w, h; if (!coral_frame(b, &w, &h)) return; Lock l; if (w != pw || h != ph || memcmp(pix, b, (size_t)w * h * 4)) { memcpy(pix, b, (size_t)w * h * 4); pw = w; ph = h; pser++; } }
static void blank() { Lock l; memset(pix, 0, sizeof pix); pw = 400; ph = 234; pser++; }
static bool ending() { Lock l; return quit; }

/* ---- files */
static fs::path P(const char *s) { return root / s; }
static std::string slurp(const fs::path &p) { std::ifstream f(p, std::ios::binary); std::stringstream s; s << f.rdbuf(); return s.str(); }
static bool dump(const fs::path &p, const void *d, size_t n) { fs::path t = p; t += ".tmp"; { std::ofstream f(t, std::ios::binary); f.write((const char *)d, n); if (!f.flush()) return false; } std::error_code e; fs::rename(t, p, e); return !e; }
static bool save_state() {
    fs::path t = P("run/window.snap.tmp"), p = P("run/window.snap"); std::error_code e;
    if (!mach_save(t.string().c_str())) { fs::remove(t, e); return false; }
    fs::rename(t, p, e); return !e;
}

/* ---- first start: format and fill the writable partitions with the firmware's own tools, like tools/provision.sh */
struct Step { double at; const char *s; };
static bool script(double end, const Step *st, int n, double base, double part) {
    int k = 0; while (emu() < end) {
        if (ending()) return false;
        mach_run(cpu.icount + SEC / 100); if (cpu.halted) return false;
        while (k < n && emu() >= st[k].at) { mach_key(1, st[k].s, (int)strlen(st[k].s)); k++; }
        Lock l; info.speed = (int)(base + part * emu() / end);
    }
    return true;
}
static void add_dir(Node &n, const fs::path &p) { n.dir = true; for (auto &e : fs::directory_iterator(p)) { Node &c = n.sub[e.path().filename().string()]; if (e.is_directory()) add_dir(c, e.path()); else c.data = slurp(e.path()); } }
static bool prepare(const fs::path &flash_out) {
    fs::path F = P("firmware/mts250a"); Node top; top.dir = true; Node &d = top.sub["data"]; d.dir = true;
    auto put = [&](std::initializer_list<const char *> path, std::string v) { Node *q = &d; for (auto s : path) { q->dir = true; q = &q->sub[s]; } q->data = std::move(v); };
    put({ "etc", "system", "trap", "calib.localhost" }, "0x0:399x233:57 3938 3971 247 0\n");
    put({ "hercules", "aip", "adt.aip" }, slurp(F / "module/adt.aip")); put({ "hercules", "aip", "cmr.aip" }, slurp(F / "module/cmr.aip"));
    put({ "hermes", "setup.ini" }, slurp(F / "250a/mof_conf/setup.ini")); put({ "LCD", "lcd.ini" }, slurp(F / "module/mof/lcd.ini"));
    add_dir(d.sub["mof"], F / "250a/mof_conf/mof"); if (!d.sub["mof"].sub.count("log")) d.sub["mof"].sub["log"];
    std::string img = Card().build(top); if (!dump(P("run/prov.img"), img.data(), img.size())) return false;
    static const Step a[] = { { 1.2, "flashctl -p/dev/fs0p2 -l4M -efmv -n/var/backup\r" } };
    static const Step b[] = { { 1.1, "flashctl -p/dev/fs0p3 -efmv -n/var/data\r" }, { 2.4, "devb-eide eide ioport=0x10800000:0x10c00030,stride=4,irq=10,udma=6 blk &\r" },
        { 4.0, "cd /var/data; mkdir -p hercules/poi hercules/center_data hercules/env apollon kronos notos nymph typhon vulcan gaia/data gaia/picture\r" },
        { 4.4, "mkdir -p etc/system/config pegasus/.ph/picture pegasus/.ph/voyager pegasus/.ph/vserver\r" },
        { 4.8, "mount -t dos /dev/hd0t11 /fs; cp -R /tg/backup/etc /tg/backup/gaia /tg/backup/typhon /tg/backup/vulcan .\r" },
        { 6.0, "cp -Rv /fs/data/. /var/data/; mkdir -p /var/backup/hercules/poi; cp -R /fs/data/. /var/backup/; echo COPY DONE\r" } };
    if (!script(4.5, a, 1, 0, 30)) return false;
    mach_cold(); if (!card_open(P("run/prov.img").string().c_str())) return false;
    plog.clear();
    if (!script(12, b, 6, 30, 70)) return false;
    if (plog.find("\nCOPY DONE") == std::string::npos) return false;
    return dump(flash_out, flash, FLASH_SIZE);
}

/* ---- the emulator thread */
static DWORD WINAPI run(void *) {
    fs::path map = P("firmware/mts250a/250a/cfc_250a_181116.bin"), org = P("firmware/mts250a/250a/MTS250A_MOF_56MB.bin"), fl = P("run/mof.bin"), snap = P("run/window.snap"); std::error_code e;
    fs::create_directories(P("run"), e); uart_out = uart; audio_out = sound; blank();
    bool have = fs::exists(fl, e); if (!mach_init((have ? fl : org).string().c_str())) { note(FAILED, "펌웨어 파일을 읽을 수 없습니다"); return 0; }
    mach_mark();
    if (!have) {
        note(PREPARING, "처음 실행 준비 중 (한 번만 합니다)"); bool ok; prep = true; try { ok = prepare(fl); } catch (std::exception &) { ok = false; } prep = false;
        if (!ok) { note(ending() ? STOPPED : FAILED, "처음 실행 준비에 실패했습니다. firmware 폴더에 업데이트 자료가 모두 있는지 확인하세요"); return 0; }
        mach_cold();
    }
    if (!card_open(map.string().c_str())) { note(FAILED, "지도 카드 이미지를 열 수 없습니다"); return 0; }
    if (fs::exists(snap, e) && !mach_load(snap.string().c_str())) {                 /* made by another build: start from power-on */
        std::string f = slurp(fl); mach_cold(); if (f.size() == FLASH_SIZE) memcpy(flash, f.data(), FLASH_SIZE); }
    note(RUNNING, ""); timeBeginPeriod(1);
    double w0 = now(), mark = w0, shown = 0; u64 v0 = cpu.icount, vm = v0; double kdown[10] = {}, kup[10] = {}, tdown = 0, tup = 0; bool kheld[10] = {};
    for (;;) {
        std::deque<Ev> q; bool end; { Lock l; q.swap(evq); end = quit; }
        for (auto &v : q) switch (v.kind) {
            case 'k': if (v.b) { key_set(v.a, 1); kdown[v.a] = emu(); kup[v.a] = 0; kheld[v.a] = true; } else if (kheld[v.a]) kup[v.a] = max(emu(), kdown[v.a] + 0.4); break;   /* the firmware ignores shorter presses */
            case 't': if (v.a) { if (!tdown) tdown = emu(); tup = 0; touch_set(1, 57 + v.b * (3938 - 57) / 399, 3971 + v.c * (247 - 3971) / 233); } else if (tdown) tup = max(emu(), tdown + 0.2); break;
            case 'c': mach_key(1, v.s.c_str(), (int)v.s.size()); break;
            case 'i': alt_level = v.a; break;
            case 'g': gps_parse(v.s.c_str()); break;
            case 'd': gps.kmh = v.a == -999 ? 0 : min(max(gps.kmh + v.a, 0.0), 150.0); gps.head = fmod(gps.head + v.b + 360, 360); break;
            case 's': note(SAVING, "저장 중"); { bool ok = save_state(); note(RUNNING, ok ? "" : "상태를 저장하지 못했습니다"); } w0 = now(); v0 = cpu.icount; break;
            case 'p': for (int i = 0; i < 10; i++) { key_set(i, 0); kheld[i] = false; kup[i] = 0; } tdown = tup = 0; mach_cold(); card_open(map.string().c_str()); note(RUNNING, ""); w0 = now(); v0 = vm = cpu.icount; blank(); break;
        }
        { Lock l; info.lat = gps.lat; info.lon = gps.lon; info.head = gps.head; info.kmh = gps.kmh; }
        if (end) break;
        double t = now(), due = (t - w0) - (double)(cpu.icount - v0) / SEC;
        if (due > 0.25) { w0 = t; v0 = cpu.icount; due = 0.01; }                    /* too slow to keep up: do not catch up */
        if (cpu.halted) { note(FAILED, "CPU가 멈췄습니다. 전원을 다시 켜세요"); WaitForSingleObject(wake, 200); continue; }
        if (due < 0.002) { WaitForSingleObject(wake, 3); continue; }
        mach_run(cpu.icount + (u64)(min(due, 0.02) * SEC));
        for (int i = 0; i < 10; i++) if (kup[i] && emu() >= kup[i]) { key_set(i, 0); kup[i] = 0; kheld[i] = false; }
        if (tup && emu() >= tup) { touch_set(0, 0, 0); tup = tdown = 0; }
        t = now(); if (t - shown > 0.033) { shown = t; show(); }
        if (t - mark >= 1) { Lock l; info.speed = (int)((double)(cpu.icount - vm) / SEC / (t - mark) * 100 + 0.5); info.t = emu(); mark = t; vm = cpu.icount; }
    }
    for (int i = 0; i < 10; i++) key_set(i, 0);
    touch_set(0, 0, 0);
    close_out(); note(SAVING, "저장 중"); if (!cpu.halted && emu() > 1) save_state(); timeEndPeriod(1); note(STOPPED, ""); return 0;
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
