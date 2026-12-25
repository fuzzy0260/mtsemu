/* Portable MTS-250A session: everything the Windows program and the Android app share,
 * with no platform calls of their own. It owns the emulator (one per process): it reads the
 * firmware, makes the writable partitions the first time, loads and saves the saved state,
 * steps the machine, and takes touch, front keys, GPS and the console. Sound, threads, the
 * window and the clock belong to the platform, which drives this.
 *
 * The Windows twin is win/player.cpp; the Android twin is android/app/src/main/cpp/mtsjni.c. */
#ifndef SESSION_H
#define SESSION_H

enum SessState { SS_PREPARING, SS_RUNNING, SS_SAVING, SS_FAILED, SS_STOPPED };

#ifdef __cplusplus
#include <functional>
#include <string>
#include <cstdint>

struct Session {
    /* firmwareDir holds firmware/mts250a (the update files); runDir is written to.
     * note(state, text): a lasting message for the user. progress(percent): first-run only.
     * console(byte): a byte the unit printed to its serial console (port 1). */
    bool begin(const std::string &firmwareDir, const std::string &runDir,
               std::function<void(int, const char *)> note,
               std::function<void(int)> progress,
               std::function<void(char)> console,
               bool resume = true);                  /* resume: load saved state if present; false = always fresh power-on */

    void step(uint64_t instructions);            /* run this many instruction clocks */
    bool halted();
    uint64_t clock();                            /* instruction clock since power-on */
    bool screen(uint32_t *out, int *w, int *h);  /* compose into 0x00RRGGBB; true when it changed */

    void touch(int down, int x, int y);          /* screen pixels, 400 x 234 */
    void key(int id, int down);                  /* front key 0-9 */
    void type(const char *s);                    /* console input */
    void powerCycle();                           /* flash keeps its contents */
    bool save();                                 /* saved state -> runDir/window.snap, all or nothing */
    bool loadState();                            /* load runDir/window.snap now; false if none/failed (then fresh power-on) */

    void ignition(int on);                       /* alternator signal */
    void gpsSet(const char *s);                  /* "lat,lon[,heading[,km/h]]" or "off" */
    bool gpsCheck(const char *s);                /* the same test, changing nothing */
    void drive(int dKmh, int dTurn);             /* change speed (km/h) and heading (deg); dKmh -999 stops */
    void gpsFeed(int on);                         /* on: positions come from a real receiver, so do not dead-reckon */
    void gpsState(double *lat, double *lon, double *head, double *kmh, int *on);

  private:
    std::string fw, run, flashPath, mapPath, orgPath, snapPath;
    std::function<void(int)> progressCb;
    bool prepare(const std::string &flashOut);
};
#endif
#endif
