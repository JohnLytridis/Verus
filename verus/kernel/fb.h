#ifndef FB_H
#define FB_H

#include <stdint.h>
#include "multiboot.h"

#define GLYPH_W 8
#define GLYPH_H 16

typedef unsigned char glyphs_t[256][GLYPH_H];

typedef multiboot_info_t mb_info_t;     /* kept for older code; see multiboot.h */

int  fb_init(mb_info_t *mbi);
int  fb_active(void);
void fb_clear(void);
void fb_putchar(char c);
void fb_set_color(unsigned char attr);
int         fb_font_count(void);
const char *fb_font_name(int i);
int         fb_font_set(int i);
int         fb_font_current(void);
int fb_init_bga(void);
uint32_t fb_base(void);            /* framebuffer address, 0 if none */
uint32_t fb_bytes(void);           /* size of the framebuffer in bytes */

#endif