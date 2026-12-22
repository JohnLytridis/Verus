#ifndef FB_H
#define FB_H

#include <stdint.h>
#include "multiboot.h"

#define GLYPH_W 8
#define GLYPH_H 16

typedef unsigned char glyphs_t[256][GLYPH_H];

int  fb_init(const mb2_info_t *mb2);
int  fb_active(void);
void fb_clear(void);
void fb_putchar(char c);
void fb_set_color(unsigned char attr);
int         fb_font_count(void);
const char *fb_font_name(int i);
int         fb_font_set(int i);
int         fb_font_current(void);
int fb_init_bga(void);
uint64_t fb_base(void);            /* framebuffer address, 0 if none */
uint64_t fb_bytes(void);           /* size of the framebuffer in bytes */

/* Adjustable screen size (works when the display is the QEMU/Bochs BGA card) */
int      fb_can_resize(void);
int      fb_resize(uint32_t w, uint32_t h);          /* 0 ok, -1 unsupported, -2 bad size, -3 refused */
int      fb_mode_count(void);
int      fb_mode_get(int i, uint32_t *w, uint32_t *h);
int      fb_mode_fits(uint32_t w, uint32_t h);
uint32_t fb_width(void);
uint32_t fb_height(void);
uint32_t fb_text_cols(void);
uint32_t fb_text_rows(void);

#endif