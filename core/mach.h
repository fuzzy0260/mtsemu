#ifndef MACH_H
#define MACH_H
#include "sh4.h"
#include <stdio.h>
#define RAM_BASE 0x08000000u
#define RAM_SIZE 0x08000000u
#define FLASH_SIZE 0x04000000u
#define IPP 6                      /* CPU instructions per peripheral clock (33.33 MHz) */
#define PCK 33333333u
#define SEC ((u64)PCK * IPP)
extern SH4 cpu;
extern u8 *ram, *flash;
extern int log_mmio;
extern int alt_level;               /* alternator signal: 1 running, 0 stopped */
int mach_init(const char *flash_path);
void mach_run(u64 until);          /* run until the instruction clock reaches this value */
void mach_key(int port, const char *s, int n);   /* serial input */
void irq_set(int src, int on);     /* interrupt source by INTEVT code */
void irq_update(void);
extern void (*uart_out)(int port, u8 ch);
int mach_save(const char *path);
int mach_load(const char *path);
void mach_mark(void);              /* remember the state after mach_init ... */
void mach_cold(void);              /* ... and return to it (power cycle); flash contents stay */
#endif
