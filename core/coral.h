#ifndef CORAL_H
#define CORAL_H
#include "sh4.h"
#include <stddef.h>
#define CORAL_BASE 0x04000000u
#define CORAL_REGS 0x05fc0000u      /* host 1fc0000, display 1fd0000, draw 1ff0000, geometry 1ff8000 */
#define CORAL_END  0x06000000u
extern u8 *vram;
extern int log_coral;
void coral_init(void);
u32 coral_rd(u32 a, int size);
void coral_wr(u32 a, int size, u32 v);
int coral_shot(const char *path);   /* compose the screen and write a BMP */
int coral_frame(u32 *out, int *w, int *h);   /* compose into 0x00RRGGBB pixels, at most 1024x768 */
void coral_dump(void);
void coral_tick(void);
u64 coral_next(void);
void coral_snap(void (*f)(void *, size_t));
#endif
