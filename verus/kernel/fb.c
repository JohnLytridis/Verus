#include "fb.h"

extern const glyphs_t mono_font;   // generated file (makefont.py)
extern const glyphs_t italic_font, typewriter_font, chancery_font, heavy_font;

#define PIXELS_PER_SCALE 360       // screen height per text size step; raise for smaller text
#define SCALE_MAX 6
#define CELL_W (GLYPH_W * scale)
#define CELL_H (GLYPH_H * scale)

static uint8_t *fb;
static uint32_t pitch, fb_w, fb_h, cols, rows;
static uint32_t cur_col, cur_row;
static uint32_t scale = 1;         // text size, chosen from the screen height
static uint32_t bpx = 4;           // bytes per pixel: 4 (32-bit) or 3 (24-bit)

static inline void put_pixel(uint8_t *line, uint32_t x, uint32_t color) {
    if (bpx == 4) { ((uint32_t *)line)[x] = color; return; }
    uint8_t *p = line + x * 3;
    p[0] = (uint8_t)color; p[1] = (uint8_t)(color >> 8); p[2] = (uint8_t)(color >> 16);
}
static int fg = 7, bg = 0;

/* Runtime resizing (BGA only): remembered when the card is programmed at boot. */
static int      bga_active = 0;        // 1 once fb_init_bga() succeeded
static uint32_t bga_vram = 0;          // video memory in bytes (0 = card did not report it)
static uint32_t fb_reserved = 0;       // bytes reserved for the framebuffer at boot (the size cap)

static const unsigned char (*current_font)[GLYPH_H] = mono_font;

static const uint32_t palette[16] = {
    0x000000, 0x0000AA, 0x00AA00, 0x00AAAA, 0xAA0000, 0xAA00AA, 0xAA5500, 0xAAAAAA,
    0x555555, 0x5555FF, 0x55FF55, 0x55FFFF, 0xFF5555, 0xFF55FF, 0xFFFF55, 0xFFFFFF,
};

#define MAX_COLS 200
#define MAX_ROWS 100
static unsigned char text[MAX_ROWS][MAX_COLS];   // what's on screen

typedef struct {
    const char *name;
    const unsigned char (*data)[GLYPH_H];
} font_entry_t;

/* All five fonts are rasterised from open-licensed typefaces; see FONTS.md. */
static const font_entry_t fonts[] = {
    { "Default (Mono)", mono_font },
    { "Italic",         italic_font },
    { "Typewriter",     typewriter_font },
    { "Chancery",       chancery_font },
    { "Heavy",          heavy_font },
};
#define FONT_COUNT ((int)(sizeof(fonts) / sizeof(fonts[0])))
static int font_index = 0;

int fb_font_count(void) { return FONT_COUNT; }
int fb_font_current(void) { return font_index; }

const char *fb_font_name(int i) {
    return (i >= 0 && i < FONT_COUNT) ? fonts[i].name : 0;
}

int fb_font_set(int i) {
    if (!fb || i < 0 || i >= FONT_COUNT) return -1;
    font_index = i;
    current_font = fonts[i].data;
    return 0;
}

static inline void io_outw(uint16_t p, uint16_t v) { __asm__ volatile("outw %0, %1" : : "a"(v), "Nd"(p)); }
static inline uint16_t io_inw(uint16_t p) { uint16_t v; __asm__ volatile("inw %1, %0" : "=a"(v) : "Nd"(p)); return v; }
static inline void io_outl(uint16_t p, uint32_t v) { __asm__ volatile("outl %0, %1" : : "a"(v), "Nd"(p)); }
static inline uint32_t io_inl(uint16_t p) { uint32_t v; __asm__ volatile("inl %1, %0" : "=a"(v) : "Nd"(p)); return v; }

static void bga_write(uint16_t idx, uint16_t val) { io_outw(0x1CE, idx); io_outw(0x1CF, val); }
static uint16_t bga_read(uint16_t idx) { io_outw(0x1CE, idx); return io_inw(0x1CF); }

static uint32_t pci_read(uint32_t slot, uint32_t off) {
    io_outl(0xCF8, 0x80000000u | (slot << 11) | (off & 0xFC));
    return io_inl(0xCFC);
}

static uint32_t scale_for(uint32_t h) {
    uint32_t s = h / PIXELS_PER_SCALE;
    if (s < 1) s = 1;
    if (s > SCALE_MAX) s = SCALE_MAX;
    return s;
}

static void set_grid(void) {
    scale = scale_for(fb_h);
    cols = fb_w / CELL_W;
    rows = fb_h / CELL_H;
    if (cols > MAX_COLS) cols = MAX_COLS;
    if (rows > MAX_ROWS) rows = MAX_ROWS;
}

/* Modes to try, best first.  Each needs width*height*4 bytes of video memory. */
static const struct { uint16_t w, h; } bga_modes[] = {
    { 2048, 1080 }, { 1920, 1080 }, { 1280, 720 }, { 1024, 768 }, { 800, 600 },
};

/* Program one BGA mode; returns 0 only if the card reports back the size we asked for. */
static int bga_set_mode(uint32_t w, uint32_t h) {
    bga_write(4, 0);                                   // disable while changing mode
    bga_write(1, (uint16_t)w);
    bga_write(2, (uint16_t)h);
    bga_write(3, 32);
    bga_write(6, (uint16_t)w);                         // virtual width
    bga_write(4, 0x41);                                // enable + linear framebuffer
    return (bga_read(1) == w && bga_read(2) == h) ? 0 : -1;
}

int fb_init_bga(void) {
    uint16_t id = bga_read(0);
    if (id < 0xB0C0 || id > 0xB0CF) return -1;        // no BGA card present

    uint32_t base = 0;                                 // find the card's framebuffer address
    for (uint32_t slot = 0; slot < 32; slot++) {
        if (pci_read(slot, 0) == 0x11111234u) {        // vendor 0x1234, device 0x1111
            base = pci_read(slot, 0x10) & 0xFFFFFFF0u;
            break;
        }
    }
    if (!base) return -1;

    uint32_t vram = (uint32_t)bga_read(0x0A) * 65536u; // video memory size (0 = not reported)

    for (unsigned i = 0; i < sizeof(bga_modes) / sizeof(bga_modes[0]); i++) {
        uint32_t w = bga_modes[i].w, h = bga_modes[i].h;
        if (vram && w * h * 4 > vram) continue;        // would not fit in video memory
        if (bga_set_mode(w, h) != 0) continue;         // card refused this mode

        fb = (uint8_t *)(uintptr_t)base;
        pitch = w * 4;
        fb_w = w; fb_h = h;
        set_grid();
        bga_active = 1;
        bga_vram = vram;
        fb_reserved = w * h * 4;                       // kernel.c reserves exactly this much
        return 0;
    }
    return -1;
}

int fb_init(const mb2_info_t *mb2) {
    if (!mb2 || !mb2->has_fb || mb2->fb_type != 1 || (mb2->fb_bpp != 32 && mb2->fb_bpp != 24))
        return -1;
    /* boot.s only maps the first 4 GiB; touching anything above would crash. */
    uint64_t bytes = (uint64_t)mb2->fb_pitch * mb2->fb_height;
    if (mb2->fb_addr == 0 || mb2->fb_addr >= (1ull << 32) || bytes > (1ull << 32) - mb2->fb_addr)
        return -1;
    if (mb2->fb_width < GLYPH_W * 20 || mb2->fb_height < GLYPH_H * 4)
        return -1;
    bpx = mb2->fb_bpp / 8;
    fb = (uint8_t *)(uintptr_t)mb2->fb_addr;
    pitch = mb2->fb_pitch; fb_w = mb2->fb_width; fb_h = mb2->fb_height;
    set_grid();
    return 0;
}

int fb_active(void) { return fb != 0; }
uint64_t fb_base(void)  { return (uint64_t)(uintptr_t)fb; }
uint64_t fb_bytes(void) { return fb ? (uint64_t)pitch * fb_h : 0; }

/* ---- adjustable window (screen) size ------------------------------------- */

/* Sizes offered by the shell's `res` command, largest first. Add or remove rows freely;
 * anything bigger than the boot-time mode (bga_modes[0] or the best the card allows) is
 * refused because only that much video memory is reserved. */
static const struct { uint16_t w, h; } res_presets[] = {
    { 2048, 1080 }, { 1920, 1080 }, { 1600, 900 }, { 1280, 720 },
    { 1024, 768 }, { 800, 600 }, { 640, 480 },
};
#define RES_MIN_W 640
#define RES_MIN_H 400

int fb_can_resize(void) { return fb && bga_active; }
uint32_t fb_width(void)  { return fb_w; }
uint32_t fb_height(void) { return fb_h; }
uint32_t fb_text_cols(void) { return cols; }
uint32_t fb_text_rows(void) { return rows; }

int fb_mode_count(void) { return (int)(sizeof(res_presets) / sizeof(res_presets[0])); }

int fb_mode_get(int i, uint32_t *w, uint32_t *h) {
    if (i < 0 || i >= fb_mode_count()) return -1;
    *w = res_presets[i].w; *h = res_presets[i].h;
    return 0;
}

int fb_mode_fits(uint32_t w, uint32_t h) {
    if (w < RES_MIN_W || h < RES_MIN_H || w > 8192 || h > 8192) return 0;
    if (w % 8) return 0;                               // the card works in multiples of 8 pixels
    uint64_t bytes = (uint64_t)w * h * 4;
    if (bytes > fb_reserved) return 0;                 // only this much memory is reserved
    if (bga_vram && bytes > bga_vram) return 0;
    uint32_t s = scale_for(h);
    if (w / (GLYPH_W * s) < 20 || h / (GLYPH_H * s) < 4) return 0;   // need room for a usable text grid
    return 1;
}

/* 0 = done (screen cleared), -1 = not resizable here, -2 = size not allowed,
 * -3 = card refused it (previous size restored). */
int fb_resize(uint32_t w, uint32_t h) {
    if (!fb_can_resize()) return -1;
    if (!fb_mode_fits(w, h)) return -2;
    if (w == fb_w && h == fb_h) { fb_clear(); return 0; }

    uint32_t old_w = fb_w, old_h = fb_h;
    if (bga_set_mode(w, h) != 0) {
        bga_set_mode(old_w, old_h);                    // put the old mode back
        return -3;
    }
    pitch = w * 4;
    fb_w = w; fb_h = h;
    set_grid();
    fb_clear();                                        // old contents do not fit the new grid
    return 0;
}

static void draw_glyph(uint32_t col, uint32_t row, unsigned char c, int f, int b) {
    const unsigned char *g = current_font[c];
    for (int y = 0; y < GLYPH_H; y++) {
        for (int sy = 0; sy < (int)scale; sy++) {
            uint8_t *line = fb + (row * CELL_H + y * scale + sy) * pitch;
            for (int x = 0; x < GLYPH_W; x++) {
                uint32_t color = (g[y] & (0x80 >> x)) ? palette[f] : palette[b];
                for (int sx = 0; sx < (int)scale; sx++)
                    put_pixel(line, col * CELL_W + x * scale + sx, color);
            }
        }
    }
}

static void fill_rows(uint32_t y0, uint32_t y1, uint32_t color) {
    for (uint32_t y = y0; y < y1; y++) {
        uint8_t *line = fb + y * pitch;
        for (uint32_t x = 0; x < fb_w; x++) put_pixel(line, x, color);
    }
}

static void fb_redraw(void) {
    fill_rows(0, fb_h, palette[bg]);
    for (uint32_t r = 0; r < rows; r++)
        for (uint32_t c = 0; c < cols; c++)
            if (text[r][c] > ' ')
                draw_glyph(c, r, text[r][c], fg, bg);
}

void fb_clear(void) {
    fill_rows(0, fb_h, palette[bg]);
    for (uint32_t r = 0; r < MAX_ROWS; r++)
        for (uint32_t c = 0; c < MAX_COLS; c++)
            text[r][c] = ' ';
    cur_col = cur_row = 0;
}

static void fb_scroll(void) {
    uint32_t used = rows * CELL_H;                     // height covered by text rows
    uint32_t *dst = (uint32_t *)fb;
    uint32_t *src = (uint32_t *)(fb + CELL_H * pitch);
    uint32_t bytes = (used - CELL_H) * pitch;
    for (uint32_t i = 0; i < bytes / 4; i++) dst[i] = src[i];
    for (uint32_t i = bytes & ~3u; i < bytes; i++) fb[i] = fb[i + CELL_H * pitch];
    fill_rows(used - CELL_H, used, palette[bg]);

    for (uint32_t r = 0; r + 1 < rows; r++)
        for (uint32_t c = 0; c < MAX_COLS; c++)
            text[r][c] = text[r + 1][c];
    for (uint32_t c = 0; c < MAX_COLS; c++)
        text[rows - 1][c] = ' ';
}

void fb_putchar(char c) {
    if (c == '\n') {
        cur_col = 0; cur_row++;
    } else if (c == '\b') {
        if (cur_col > 0) {
            cur_col--;
            text[cur_row][cur_col] = ' ';
            draw_glyph(cur_col, cur_row, ' ', fg, bg);
        }
    } else {
        text[cur_row][cur_col] = (unsigned char)c;
        draw_glyph(cur_col, cur_row, (unsigned char)c, fg, bg);
        if (++cur_col >= cols) { cur_col = 0; cur_row++; }
    }
    if (cur_row >= rows) { fb_scroll(); cur_row = rows - 1; }
}

void fb_set_color(unsigned char attr) {
    fg = attr & 0x0F;
    bg = (attr >> 4) & 0x0F;
    fb_redraw();
}