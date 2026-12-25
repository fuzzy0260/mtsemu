#ifndef DEV_H
#define DEV_H
#include "mach.h"
int dev_rd(u32 a, int size, u32 *v);          /* 1 when the address belongs to a device in dev.c */
int dev_wr(u32 a, int size, u32 v);
void dev_tick(void);
void dev_snap(void (*f)(void *, size_t));
u64 dev_next(void);                            /* next time dev_tick must run, in instructions */
int card_open(const char *path);               /* CompactFlash image, opened read-only; writes stay in memory */
void touch_set(int down, int x, int y);        /* raw 12-bit panel coordinates */
extern void (*audio_out)(const int16_t *lr, int frames);
int audio_rate(void);                          /* sample rate of audio_out */
extern int log_dev;
void ext_irq(int n, int on);
void irq_set(int evt, int on);
void mcu_rx(u8 v);
void mcu_send(int cmd, int a, int b, double after);
void key_set(int bit, int down);
extern struct Gps { int on; double lat, lon, head, kmh; int feed; double hdop; int sat; } gps;   /* WGS84 degrees; a change is reported with the next second. feed: position is set from outside each second, so do not move it here. hdop/sat: real fix quality so the unit weights/filters it itself */
int gps_check(const char *s);                  /* the same test without changing anything */
int gps_parse(const char *s);                  /* "37.5665,126.978[,heading]" or "off"; 0 when it is neither or outside Korea */
void gps_rx(u8 v);                             /* byte from the unit to the receiver */
#endif
