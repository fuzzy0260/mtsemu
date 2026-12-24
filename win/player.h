/* The emulator thread: pacing, input, sound, first-time preparation, saved state. */
#pragma once
#include <string>
#include <cstdint>
enum State { PREPARING, RUNNING, SAVING, FAILED, STOPPED };
struct Info { State state; int speed; double t; std::string note; double lat, lon, head, kmh; };
bool player_start(const std::wstring &root);         /* folder that holds firmware\ and run\ */
void player_stop();                                  /* saves the state and ends the thread */
void player_key(int key, bool down);                 /* front key 0-9 */
void player_touch(bool down, int x, int y);          /* screen position, 400 x 234 */
void player_type(const std::string &s);              /* text for the QNX console */
void player_power();                                 /* power cycle; flash keeps its contents */
void player_ignition(bool on);
void player_mute(bool on);
void player_drive(int kmh, int turn);                /* change speed and heading; kmh -999 stops */
bool player_gps(const std::string &s);               /* "lat,lon[,heading]" in WGS84 degrees, or "off"; false when it is not a place in Korea */
void player_save();
Info player_info();
bool player_frame(uint32_t *px, int *w, int *h, unsigned *serial);   /* copies when newer than *serial */
std::string player_console();                        /* console output since the last call */
