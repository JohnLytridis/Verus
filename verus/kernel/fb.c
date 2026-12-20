#include "fb.h"

extern const glyphs_t mono_font;   // generated file (makefont.py)
extern const glyphs_t italic_font, typewriter_font, chancery_font, heavy_font;

#define SCALE 3                    // 1 = tiny, 2 = normal, 3 = large, 4 = huge
#define CELL_W (GLYPH_W * SCALE)
#define CELL_H (GLYPH_H * SCALE)

static uint8_t *fb;
static uint32_t pitch, fb_w, fb_h, cols, rows;
static uint32_t cur_col, cur_row;
static int fg = 7, bg = 0;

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

static void set_grid(void) {
    cols = fb_w / CELL_W;
    rows = fb_h / CELL_H;
    if (cols > MAX_COLS) cols = MAX_COLS;
    if (rows > MAX_ROWS) rows = MAX_ROWS;
}

/* Modes to try, best first.  Each needs width*height*4 bytes of video memory. */
static const struct { uint16_t w, h; } bga_modes[] = {
    { 2048, 1080 }, { 1920, 1080 }, { 1280, 720 }, { 1024, 768 }, { 800, 600 },
};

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
        bga_write(4, 0);                               // disable while changing mode
        bga_write(1, (uint16_t)w);
        bga_write(2, (uint16_t)h);
        bga_write(3, 32);
        bga_write(6, (uint16_t)w);                     // virtual width
        bga_write(4, 0x41);                            // enable + linear framebuffer
        if (bga_read(1) != w || bga_read(2) != h) continue;   // card refused this mode

        fb = (uint8_t *)(uintptr_t)base;
        pitch = w * 4;
        fb_w = w; fb_h = h;
        set_grid();
        return 0;
    }
    return -1;
}

int fb_init(const mb2_info_t *mb2) {
    if (!mb2 || !mb2->has_fb || mb2->fb_type != 1 || mb2->fb_bpp != 32)
        return -1;
    fb = (uint8_t *)(uintptr_t)mb2->fb_addr;
    pitch = mb2->fb_pitch; fb_w = mb2->fb_width; fb_h = mb2->fb_height;
    set_grid();
    return 0;
}

int fb_active(void) { return fb != 0; }
uint64_t fb_base(void)  { return (uint64_t)(uintptr_t)fb; }
uint64_t fb_bytes(void) { return fb ? (uint64_t)pitch * fb_h : 0; }

static void draw_glyph(uint32_t col, uint32_t row, unsigned char c, int f, int b) {
    const unsigned char *g = current_font[c];
    for (int y = 0; y < GLYPH_H; y++) {
        for (int sy = 0; sy < SCALE; sy++) {
            uint32_t *line = (uint32_t *)(fb + (row * CELL_H + y * SCALE + sy) * pitch)
                             + col * CELL_W;
            for (int x = 0; x < GLYPH_W; x++) {
                uint32_t color = (g[y] & (0x80 >> x)) ? palette[f] : palette[b];
                for (int sx = 0; sx < SCALE; sx++)
                    line[x * SCALE + sx] = color;
            }
        }
    }
}

static void fill_rows(uint32_t y0, uint32_t y1, uint32_t color) {
    for (uint32_t y = y0; y < y1; y++) {
        uint32_t *line = (uint32_t *)(fb + y * pitch);
        for (uint32_t x = 0; x < fb_w; x++) line[x] = color;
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
    uint32_t words = (used - CELL_H) * (pitch / 4);
    for (uint32_t i = 0; i < words; i++) dst[i] = src[i];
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