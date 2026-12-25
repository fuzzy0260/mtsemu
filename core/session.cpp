/* See session.h. Platform-free: no Win32, no Android, no threads, no sound. */
#include "session.h"
#include "card.h"
#include <cmath>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <sstream>
extern "C" {
#include "mach.h"
#include "dev.h"
#include "coral.h"
void mach_exc(SH4 *c, u32 code, u32 pc) { (void)c; (void)code; (void)pc; }   /* the core's trace hook; unused here */
}
namespace fs = std::filesystem;

/* ---- the one session, reached from the serial-port router */
static Session *g;
static std::string g_plog;                        /* console text captured while preparing */
static bool g_capturing;
static std::function<void(char)> g_console;
static void sess_uart(int port, u8 ch) {
    if (port == 0) { mcu_rx(ch); return; }        /* microcomputer */
    if (port == 2) { gps_rx(ch); return; }        /* GPS receiver */
    if (g_capturing) g_plog += (char)ch;          /* port 1: console */
    if (g_console && ch) g_console((char)ch);
}

/* ---- files */
static std::string slurp(const fs::path &p) { std::ifstream f(p, std::ios::binary); std::stringstream s; s << f.rdbuf(); return s.str(); }
static bool dump(const fs::path &p, const void *d, size_t n) {
    fs::path t = p; t += ".tmp";
    { std::ofstream f(t, std::ios::binary); f.write((const char *)d, (std::streamsize)n); if (!f.flush()) return false; }
    std::error_code e; fs::rename(t, p, e); return !e;
}
static void add_dir(Node &n, const fs::path &p) {
    n.dir = true;
    for (auto &e : fs::directory_iterator(p)) {
        Node &c = n.sub[e.path().filename().string()];
        if (e.is_directory()) add_dir(c, e.path()); else c.data = slurp(e.path());
    }
}

struct Step { double at; const char *s; };

/* First start: format and fill the writable partitions with the firmware's own flashctl and cp,
 * exactly as tools/provision.sh does, then save the whole flash. */
bool Session::prepare(const std::string &flashOut) {
    auto emu = [] { return (double)cpu.icount / SEC; };
    auto script = [&](double end, const Step *st, int n, double base, double part) {
        int k = 0;
        while (emu() < end) {
            mach_run(cpu.icount + SEC / 100); if (cpu.halted) return false;
            while (k < n && emu() >= st[k].at) { mach_key(1, st[k].s, (int)strlen(st[k].s)); k++; }
            if (progressCb) progressCb((int)(base + part * emu() / end));
        }
        return true;
    };
    fs::path F = fw; Node top; top.dir = true; Node &d = top.sub["data"]; d.dir = true;
    auto put = [&](std::initializer_list<const char *> path, std::string v) { Node *q = &d; for (auto s : path) { q->dir = true; q = &q->sub[s]; } q->data = std::move(v); };
    put({ "etc", "system", "trap", "calib.localhost" }, "0x0:399x233:57 3938 3971 247 0\n");
    put({ "hercules", "aip", "adt.aip" }, slurp(F / "module/adt.aip")); put({ "hercules", "aip", "cmr.aip" }, slurp(F / "module/cmr.aip"));
    put({ "hermes", "setup.ini" }, slurp(F / "250a/mof_conf/setup.ini")); put({ "LCD", "lcd.ini" }, slurp(F / "module/mof/lcd.ini"));
    add_dir(d.sub["mof"], F / "250a/mof_conf/mof"); if (!d.sub["mof"].sub.count("log")) d.sub["mof"].sub["log"];
    std::string img = Card().build(top); fs::path prov = fs::path(run) / "prov.img";
    if (!dump(prov, img.data(), img.size())) return false;
    static const Step a[] = { { 1.2, "flashctl -p/dev/fs0p2 -l4M -efmv -n/var/backup\r" } };
    static const Step b[] = { { 1.1, "flashctl -p/dev/fs0p3 -efmv -n/var/data\r" }, { 2.4, "devb-eide eide ioport=0x10800000:0x10c00030,stride=4,irq=10,udma=6 blk &\r" },
        { 4.0, "cd /var/data; mkdir -p hercules/poi hercules/center_data hercules/env apollon kronos notos nymph typhon vulcan gaia/data gaia/picture\r" },
        { 4.4, "mkdir -p etc/system/config pegasus/.ph/picture pegasus/.ph/voyager pegasus/.ph/vserver\r" },
        { 4.8, "mount -t dos /dev/hd0t11 /fs; cp -R /tg/backup/etc /tg/backup/gaia /tg/backup/typhon /tg/backup/vulcan .\r" },
        { 6.0, "cp -Rv /fs/data/. /var/data/; mkdir -p /var/backup/hercules/poi; cp -R /fs/data/. /var/backup/; echo COPY DONE\r" } };
    if (!script(4.5, a, 1, 0, 30)) return false;
    mach_cold(); if (!card_open(prov.string().c_str())) return false;
    g_plog.clear();
    if (!script(12, b, 6, 30, 70)) return false;
    bool done = false;                              /* the echo output, not the command the shell echoed back ("echo COPY DONE") */
    for (size_t p = 0; (p = g_plog.find("COPY DONE", p)) != std::string::npos; p += 9)
        if (p < 5 || g_plog.compare(p - 5, 5, "echo ") != 0) { done = true; break; }
    if (!done) return false;
    return dump(fs::path(flashOut), flash, FLASH_SIZE);
}

bool Session::begin(const std::string &firmwareDir, const std::string &runDir,
                    std::function<void(int, const char *)> note,
                    std::function<void(int)> progress,
                    std::function<void(char)> console, bool resume) {
    fw = firmwareDir; run = runDir; progressCb = progress;
    flashPath = (fs::path(run) / "mof.bin").string(); snapPath = (fs::path(run) / "window.snap").string();
    mapPath = (fs::path(fw) / "250a/cfc_250a_181116.bin").string(); orgPath = (fs::path(fw) / "250a/MTS250A_MOF_56MB.bin").string();
    std::error_code e; fs::create_directories(run, e);
    g = this; g_console = console; uart_out = sess_uart;
    bool have = fs::exists(flashPath, e);
    if (!mach_init((have ? flashPath : orgPath).c_str())) { note(SS_FAILED, "펌웨어 파일을 읽을 수 없습니다"); return false; }
    mach_mark();
    if (!have) {
        note(SS_PREPARING, "처음 실행 준비 중 (한 번만 합니다)");
        g_capturing = true; bool ok; try { ok = prepare(flashPath); } catch (std::exception &) { ok = false; } g_capturing = false;
        if (!ok) { note(SS_FAILED, "처음 실행 준비에 실패했습니다. firmware 폴더에 업데이트 자료가 모두 있는지 확인하세요"); return false; }
        mach_cold();
    }
    if (!card_open(mapPath.c_str())) { note(SS_FAILED, "지도 카드 이미지를 열 수 없습니다"); return false; }
    if (resume && fs::exists(snapPath, e) && !mach_load(snapPath.c_str())) {   /* made by another build: start from power-on */
        std::string f = slurp(flashPath); mach_cold(); if (f.size() == FLASH_SIZE) memcpy(flash, f.data(), f.size());
    }
    note(SS_RUNNING, ""); return true;
}

bool Session::loadState() {
    std::error_code e; if (!fs::exists(snapPath, e)) return false;
    if (mach_load(snapPath.c_str())) { card_open(mapPath.c_str()); return true; }
    std::string f = slurp(flashPath); mach_cold(); if (f.size() == FLASH_SIZE) memcpy(flash, f.data(), f.size());
    card_open(mapPath.c_str()); return false;
}

void Session::step(uint64_t n) { mach_run(cpu.icount + n); }
bool Session::halted() { return cpu.halted; }
uint64_t Session::clock() { return cpu.icount; }
bool Session::screen(uint32_t *out, int *w, int *h) { return coral_frame(out, w, h) != 0; }

void Session::touch(int down, int x, int y) {
    if (!down) { touch_set(0, 0, 0); return; }
    if (x < 0) x = 0; if (x > 399) x = 399; if (y < 0) y = 0; if (y > 233) y = 233;
    touch_set(1, 57 + x * (3938 - 57) / 399, 3971 + y * (247 - 3971) / 233);     /* calib.localhost "57 3938 3971 247" */
}
void Session::key(int id, int down) { key_set(id, down); }
void Session::type(const char *s) { mach_key(1, s, (int)strlen(s)); }
void Session::powerCycle() { mach_cold(); card_open(mapPath.c_str()); }
bool Session::save() {
    fs::path t = snapPath; t += ".tmp"; std::error_code e;
    if (!mach_save(t.string().c_str())) { fs::remove(t, e); return false; }
    fs::rename(t, snapPath, e); return !e;
}

void Session::ignition(int on) { alt_level = on ? 1 : 0; }
void Session::gpsSet(const char *s) { gps_parse(s); }
bool Session::gpsCheck(const char *s) { return gps_check(s) != 0; }
void Session::drive(int dKmh, int dTurn) {
    gps.kmh = dKmh == -999 ? 0 : gps.kmh + dKmh < 0 ? 0 : gps.kmh + dKmh > 150 ? 150 : gps.kmh + dKmh;
    gps.head = fmod(gps.head + dTurn + 360, 360);
}
void Session::gpsFeed(int on) { gps.feed = on; }
void Session::gpsState(double *lat, double *lon, double *head, double *kmh, int *on) { *lat = gps.lat; *lon = gps.lon; *head = gps.head; *kmh = gps.kmh; *on = gps.on; }
