#include "pit.h"
#include "mem.h"
#include "shell.h"
#include "vga.h"
#include "io.h"
#include "fb.h"
#include "rtc.h"
#include "../nema/nema.h"

#define INPUT_MAX 128
#define HISTORY_SIZE 16
#define PROMPT "verus> "

void cmd_mem(void);
void cmd_memmap(void);
void cmd_memtest(void);
void cmd_heapcheck(void);
void cmd_leaks(void);

static char input[INPUT_MAX];
static int input_len = 0;
static int inverted = 0;

static char history[HISTORY_SIZE][INPUT_MAX];
static int history_count = 0;
static int history_pos = 0;
static char draft[INPUT_MAX];

struct color_entry {
    const char *name;
    unsigned char dark;
    unsigned char bright;
};

static const struct color_entry palette[] = {
    { "white",  0x0, 0xF },
    { "green",  0x2, 0xA },
    { "blue",   0x1, 0x9 },
    { "red",    0x4, 0xC },
    { "yellow", 0x6, 0xE },
    { "cyan",   0x3, 0xB },
};
#define PALETTE_SIZE 6

static int color_index = 0;

static void apply_color(void) {
    if (inverted) {
        vga_set_color((0x7 << 4) | palette[color_index].dark);
    } else {
        vga_set_color(palette[color_index].bright);
    }
}

static int str_eq(const char *a, const char *b) {
    while (*a && *b) {
        if (*a != *b) return 0;
        a++;
        b++;
    }
    return *a == *b;
}

/* Prints the hardware clock as YYYY-MM-DD HH:MM:SS. */
static void print_date(void) {
    rtc_time_t t;
    if (rtc_read(&t) != 0) {
        vga_print("Clock unavailable.\n");
        return;
    }
    char s[] = "0000-00-00 00:00:00\n";
    const int val[6] = { t.year, t.month, t.day, t.hour, t.minute, t.second };
    const int end[6] = { 3, 6, 9, 12, 15, 18 };     /* last digit of each field */
    const int len[6] = { 4, 2, 2, 2, 2, 2 };
    for (int i = 0; i < 6; i++)
        for (int d = 0, v = val[i]; d < len[i]; d++, v /= 10)
            s[end[i] - d] = (char)('0' + v % 10);
    vga_print(s);
}

static int starts_with(const char *s, const char *prefix) {
    while (*prefix) {
        if (*s != *prefix) return 0;
        s++;
        prefix++;
    }
    return 1;
}

static void str_copy(char *dst, const char *src) {
    while (*src) {
        *dst = *src;
        dst++;
        src++;
    }
    *dst = '\0';
}

static int parse_int(const char **s) {
    int n = 0;
    while (**s == ' ') (*s)++;
    while (**s >= '0' && **s <= '9') {
        n = n * 10 + (**s - '0');
        (*s)++;
    }
    return n;
}

static void print_int(int n) {
    char buf[12];
    int i = 0;
    if (n == 0) { vga_putchar('0'); return; }
    if (n < 0) { vga_putchar('-'); n = -n; }
    while (n > 0) { buf[i++] = '0' + (n % 10); n /= 10; }
    while (i > 0) vga_putchar(buf[--i]);
}

static void print_nema(void) {
    nema_state_t s = nema_state();
    if (s == NEMA_UNMOUNTED || s == NEMA_DAMAGED) {
        vga_print("Nema: not mounted.\n");
        return;
    }
    vga_print("Nema 0.2: mounted. Free blocks: ");
    print_int((int)nema_free_blocks());
    vga_print(" of ");
    print_int((int)NEMA_BLOCKS);
    vga_print("\n");
}

static uint32_t nema_now(void) {
    rtc_time_t t;
    if (rtc_read(&t) != 0) return 0;      /* no clock: leave the date empty */
    return nema_stamp(t.year, t.month, t.day, t.hour, t.minute, t.second);
}

static void nema_report(int r) {
    if (r >= 0) return;
    vga_print(r == NEMA_ERR_STATE   ? "Nema: not mounted.\n" :
              r == NEMA_ERR_NAME    ? "Nema: bad name (1-63 characters, no '/').\n" :
              r == NEMA_ERR_EXISTS  ? "Nema: that file already exists.\n" :
              r == NEMA_ERR_MISSING ? "Nema: no such file.\n" :
              r == NEMA_ERR_FULL    ? "Nema: not enough space.\n" :
                                      "Nema: disk error.\n");
}

/* Copies the first word, or "quoted words", into name; returns what follows. */
static const char *take_name(const char *p, char *name) {
    int n = 0;
    while (*p == ' ') p++;
    char stop = ' ';
    if (*p == '"') { stop = '"'; p++; }
    while (*p && *p != stop) {
        if (n < (int)NEMA_NAME_MAX) name[n++] = *p;
        p++;
    }
    if (stop == '"' && *p == '"') p++;
    if (*p == ' ') p++;
    name[n < (int)NEMA_NAME_MAX ? n : 0] = '\0';   /* too long: rejected */
    if (n == (int)NEMA_NAME_MAX) name[0] = '\0';
    return p;
}

static void cmd_ls(void) {
    nema_entry_t e;
    uint32_t pos = 0;
    if (nema_state() == NEMA_UNMOUNTED || nema_state() == NEMA_DAMAGED) {
        nema_report(NEMA_ERR_STATE);
        return;
    }
    while (nema_list(&pos, &e)) {
        vga_print(e.name);
        vga_print("  (");
        print_int((int)e.size);
        vga_print(" bytes)\n");
    }
}

/* Returns 1 if the input was a file command. */
static void edit_start(const char *name);    /* defined below */
static void cmd_df(void);

static int file_command(const char *line) {
    char name[NEMA_NAME_MAX + 1];
    if (str_eq(line, "ls")) {
        cmd_ls();
    } else if (starts_with(line, "touch ")) {
        take_name(line + 6, name);
        nema_report(nema_create(name, nema_now()));
    } else if (starts_with(line, "rm ")) {
        take_name(line + 3, name);
        nema_report(nema_remove(name));
    } else if (starts_with(line, "cat ")) {
        char chunk[64];
        uint32_t off = 0;
        int n;
        take_name(line + 4, name);
        while ((n = nema_read(name, off, chunk, sizeof chunk)) > 0) {
            for (int i = 0; i < n; i++) vga_putchar(chunk[i]);
            off += (uint32_t)n;
        }
        nema_report(n);
    } else if (starts_with(line, "write ") || starts_with(line, "append ")) {
        int append = line[0] == 'a';
        const char *text = take_name(line + (append ? 7 : 6), name);
        char out[INPUT_MAX + 1];
        uint32_t len = 0;
        while (text[len]) { out[len] = text[len]; len++; }
        out[len++] = '\n';
        nema_report(append ? nema_append(name, out, len, nema_now())
                           : nema_write(name, out, len, nema_now()));
    } else if (starts_with(line, "mv ") || starts_with(line, "cp ")) {
        char to[NEMA_NAME_MAX + 1];
        take_name(take_name(line + 3, name), to);
        nema_report(line[0] == 'm' ? nema_rename(name, to)
                                   : nema_copy(name, to, nema_now()));
    } else if (starts_with(line, "edit ")) {
        take_name(line + 5, name);
        edit_start(name);
    } else if (str_eq(line, "df")) {
        cmd_df();
    } else {
        return 0;
    }
    return 1;
}

/* ---- edit: a small line editor ---- */
#define EDIT_MAX 8192
static char edit_buf[EDIT_MAX];
static uint32_t edit_len;
static int editing;
static char edit_name[NEMA_NAME_MAX + 1];

static void edit_show(void) {
    for (uint32_t i = 0; i < edit_len; i++) vga_putchar(edit_buf[i]);
}

static void edit_start(const char *name) {
    int n = nema_read(name, 0, edit_buf, EDIT_MAX);
    char extra;
    if (n == NEMA_ERR_MISSING) n = 0;
    if (n < 0) { nema_report(n); return; }
    if (n == EDIT_MAX && nema_read(name, EDIT_MAX, &extra, 1) > 0) {
        vga_print("edit: file too big.\n");
        return;
    }
    edit_len = (uint32_t)n;
    str_copy(edit_name, name);
    editing = 1;
    vga_print("Type lines. .save  .quit  .undo (last line)  .clear  .show\n");
    edit_show();
}

static void edit_line(const char *line) {
    if (str_eq(line, ".save")) {
        int r = nema_write(edit_name, edit_buf, edit_len, nema_now());
        nema_report(r);
        if (r == 0) { editing = 0; vga_print("Saved.\n"); }
    } else if (str_eq(line, ".quit")) {
        editing = 0;
        vga_print("Not saved.\n");
    } else if (str_eq(line, ".clear")) {
        edit_len = 0;
    } else if (str_eq(line, ".show")) {
        edit_show();
    } else if (str_eq(line, ".undo")) {
        if (edit_len) edit_len--;
        while (edit_len && edit_buf[edit_len - 1] != '\n') edit_len--;
        edit_show();
    } else {
        uint32_t n = 0;
        while (line[n]) n++;
        int gap = edit_len && edit_buf[edit_len - 1] != '\n';
        if (edit_len + n + 1 + (uint32_t)gap > EDIT_MAX) {
            vga_print("edit: full. .save or .undo\n");
            return;
        }
        if (gap) edit_buf[edit_len++] = '\n';
        for (uint32_t i = 0; i < n; i++) edit_buf[edit_len++] = line[i];
        edit_buf[edit_len++] = '\n';
    }
}

static void cmd_df(void) {
    if (nema_state() == NEMA_UNMOUNTED || nema_state() == NEMA_DAMAGED) {
        nema_report(NEMA_ERR_STATE);
        return;
    }
    uint32_t total = NEMA_DISK_SIZE / 1024;
    uint32_t avail = nema_free_blocks() * (NEMA_BLOCK_SIZE / 1024);
    vga_print("Nema: ");
    print_int((int)(total - avail));
    vga_print(" KiB used, ");
    print_int((int)avail);
    vga_print(" KiB free, ");
    print_int((int)total);
    vga_print(" KiB total\n");
}

static void print_cpu_vendor(void) {
    unsigned int eax, ebx, ecx, edx;
    char vendor[13];
    asm volatile ("cpuid" : "=a"(eax), "=b"(ebx), "=c"(ecx), "=d"(edx) : "a"(0));
    for (int i = 0; i < 4; i++) {
        vendor[i]     = (ebx >> (8 * i)) & 0xFF;
        vendor[4 + i] = (edx >> (8 * i)) & 0xFF;
        vendor[8 + i] = (ecx >> (8 * i)) & 0xFF;
    }
    vendor[12] = '\0';
    vga_print(vendor);
}

// NEW: font command (moved here from the bottom of the file)
static void cmd_font(const char *arg) {
    if (!fb_active()) {
        vga_print("Fonts need graphics mode (boot from the GRUB ISO).\n");
        return;
    }

    if (*arg == '\0') {                           // "font" alone: show the list
        for (int i = 0; i < fb_font_count(); i++) {
            vga_print(" ");
            print_int(i + 1);
            vga_print(". ");
            vga_print(fb_font_name(i));
            if (i == fb_font_current()) vga_print("  (current)");
            vga_putchar('\n');
        }
        vga_print("Type 'font <number>' to choose one.\n");
        return;
    }

    int num = 0;                                  // "font 2": pick by number
    for (const char *p = arg; *p; p++) {
        if (*p < '0' || *p > '9' || num > 999) {
            vga_print("Usage: font <number>\n");
            return;
        }
        num = num * 10 + (*p - '0');
    }

    if (fb_font_set(num - 1) != 0) {
        vga_print("No such font. Type 'font' to see the list.\n");
        return;
    }
    fb_clear();
    vga_print("Font set to ");
    vga_print(fb_font_name(num - 1));
    vga_putchar('\n');
}

static void print_size(uint32_t w, uint32_t h) {
    print_int((int)w);
    vga_putchar('x');
    print_int((int)h);
}

// res command: list screen sizes, or switch to one ("res 3" or "res 1600 900")
static void cmd_res(const char *arg) {
    if (!fb_active()) {
        vga_print("Screen size needs graphics mode (boot from the GRUB ISO).\n");
        return;
    }
    if (!fb_can_resize()) {
        vga_print("This display is fixed by the bootloader and cannot be resized.\n");
        return;
    }

    if (*arg == '\0') {                           // "res" alone: show the list
        vga_print("Current: ");
        print_size(fb_width(), fb_height());
        vga_print(" (");
        print_int((int)fb_text_cols());
        vga_print(" x ");
        print_int((int)fb_text_rows());
        vga_print(" text)\n");
        for (int i = 0; i < fb_mode_count(); i++) {
            uint32_t w, h;
            fb_mode_get(i, &w, &h);
            vga_print(" ");
            print_int(i + 1);
            vga_print(". ");
            print_size(w, h);
            if (w == fb_width() && h == fb_height()) vga_print("  (current)");
            else if (!fb_mode_fits(w, h))            vga_print("  (not available)");
            vga_putchar('\n');
        }
        vga_print("Type 'res <number>' or 'res <width> <height>'.\n");
        return;
    }

    uint32_t nums[2] = {0, 0};                    // one or two plain numbers
    int count = 0;
    const char *p = arg;
    while (*p) {
        while (*p == ' ') p++;
        if (!*p) break;
        if (count == 2) { count = 3; break; }
        if (*p < '0' || *p > '9') { count = 3; break; }
        uint32_t n = 0;
        while (*p >= '0' && *p <= '9') {
            if (n < 100000) n = n * 10 + (uint32_t)(*p - '0');
            p++;
        }
        if (*p && *p != ' ') { count = 3; break; }
        nums[count++] = n;
    }
    if (count < 1 || count > 2) {
        vga_print("Usage: res <number>  or  res <width> <height>\n");
        return;
    }

    uint32_t w = nums[0], h = nums[1];
    if (count == 1) {                             // "res 3": pick by number
        if (fb_mode_get((int)w - 1, &w, &h) != 0) {
            vga_print("No such size. Type 'res' to see the list.\n");
            return;
        }
    }

    int rc = fb_resize(w, h);
    if (rc == -2) {
        vga_print("That size is not available (multiple of 8 wide, at least 640x400,\n");
        vga_print("and no larger than the boot size). Type 'res' to see the list.\n");
    } else if (rc != 0) {
        vga_print("The display refused that size; nothing was changed.\n");
    } else {
        vga_print("Screen size set to ");
        print_size(fb_width(), fb_height());
        vga_putchar('\n');
    }
}

static void history_add(const char *line) {
    if (history_count > 0 && str_eq(history[history_count - 1], line)) {
        return;
    }
    if (history_count == HISTORY_SIZE) {
        for (int i = 0; i < HISTORY_SIZE - 1; i++) {
            str_copy(history[i], history[i + 1]);
        }
        history_count--;
    }
    str_copy(history[history_count], line);
    history_count++;
}

static void replace_input(const char *text) {
    while (input_len > 0) {
        vga_putchar('\b');
        input_len--;
    }
    while (*text && input_len < INPUT_MAX - 1) {
        input[input_len++] = *text;
        vga_putchar(*text);
        text++;
    }
}

void shell_history_up(void) {
    if (editing) return;
    if (history_count == 0) {
        return;
    }
    if (history_pos == history_count) {
        input[input_len] = '\0';
        str_copy(draft, input);
    }
    if (history_pos > 0) {
        history_pos--;
        replace_input(history[history_pos]);
    }
}

void shell_history_down(void) {
    if (editing) return;
    if (history_pos >= history_count) {
        return;
    }
    history_pos++;
    if (history_pos == history_count) {
        replace_input(draft);
    } else {
        replace_input(history[history_pos]);
    }
}

static void run_command(void) {
    input[input_len] = '\0';

    if (input_len == 0) {
        return;
    }

    if (file_command(input)) return;

    if (str_eq(input, "help")) {
        vga_print("Commands: help, clear, about, echo [text], invert, version, exit,\n");
        vga_print("          reboot, color <name>, banner, cpu, add <a> <b>,\n");
        vga_print("          uptime, date, nema, meminfo, font [number], fcredits,\n");
        vga_print("          res [number | width height],\n");
        vga_print("          mem, memmap, memtest, heapcheck, leaks,\n");
        vga_print("Files:    ls, touch <f>, cat <f>, write <f> <text>,\n");
        vga_print("          append <f> <text>, rm <f>, mv <a> <b>,\n");
        vga_print("          cp <a> <b>, edit <f>, df  (Tab completes)\n");
    } else if (str_eq(input, "clear")) {
        vga_clear();
    } else if (str_eq(input, "about")) {
        vga_print("Verus - best kernel out there\n");
    } else if (str_eq(input, "echo")) {
        vga_putchar('\n');
    } else if (starts_with(input, "echo ")) {
        vga_print(input + 5);
        vga_putchar('\n');
    } else if (str_eq(input, "invert")) {
        inverted = !inverted;
        apply_color();
    } else if (starts_with(input, "color ")) {
        const char *name = input + 6;
        int found = 0;
        for (int i = 0; i < PALETTE_SIZE; i++) {
            if (str_eq(name, palette[i].name)) {
                color_index = i;
                found = 1;
                break;
            }
        }
        if (found) {
            apply_color();
        } else {
            vga_print("Colors: white, green, blue, red, yellow, cyan\n");
        }
    } else if (str_eq(input, "banner")) {
        vga_print("==========================\n");
        vga_print("        V E R U S         \n");
        vga_print("==========================\n");
    } else if (str_eq(input, "cpu")) {
        vga_print("CPU vendor: ");
        print_cpu_vendor();
        vga_putchar('\n');
    } else if (str_eq(input, "font")) {                // NEW
        cmd_font("");
    } else if (starts_with(input, "font ")) {          // NEW
        const char *p = input + 5;
        while (*p == ' ') p++;
        cmd_font(p);
    } else if (str_eq(input, "res")) {
        cmd_res("");
    } else if (starts_with(input, "res ")) {
        const char *p = input + 4;
        while (*p == ' ') p++;
        cmd_res(p);
    } else if (starts_with(input, "add ")) {
        const char *p = input + 4;
        int a = parse_int(&p);
        int b = parse_int(&p);
        print_int(a + b);
        vga_putchar('\n');
    } else if (str_eq(input, "version")) {
        vga_print("Verus 0.3.0\n");
    } else if (str_eq(input, "exit")) {
        outw(0x604, 0x2000);
    } else if (str_eq(input, "reboot")) {
        outb(0x64, 0xFE);
    } else if (str_eq(input, "nema")) {
        print_nema();
    } else if (str_eq(input, "date")) {
        print_date();
    } else if (str_eq(input, "uptime")) {
        unsigned int s = pit_seconds();
        vga_print("Uptime: ");
        print_int(s / 3600);
        vga_print("h ");
        print_int((s % 3600) / 60);
        vga_print("m ");
        print_int(s % 60);
        vga_print("s\n");
    } else if (str_eq(input, "meminfo")) {
        if (!mem_valid()) {
            vga_print("Memory info not available.\n");
        } else {
            vga_print("Lower memory: ");
            print_int(mem_lower_kb());
            vga_print(" KB\n");
            vga_print("Upper memory: ");
            print_int(mem_upper_kb());
            vga_print(" KB\n");
            vga_print("Total (approx): ");
            print_int((mem_upper_kb() + 1024) / 1024);
            vga_print(" MB\n");
        }
    } else if (str_eq(input, "mem")) {
        cmd_mem();
    } else if (str_eq(input, "memmap")) {
        cmd_memmap();
    } else if (str_eq(input, "memtest")) {
        cmd_memtest();
    } else if (str_eq(input, "heapcheck")) {
        cmd_heapcheck();
    } else if (str_eq(input, "leaks")) {
        cmd_leaks();
    } else if (str_eq(input, "fcredits")) {
        vga_print("Fonts (bitmaps rendered from open-licensed typefaces):\n");
        vga_print(" Verus Mono       - Liberation Mono, SIL OFL 1.1\n");
        vga_print(" Verus Italic     - Lora Italic, SIL OFL 1.1\n");
        vga_print(" Verus Heavy      - Inter Black, SIL OFL 1.1\n");
        vga_print(" Verus Typewriter - TeX Gyre Cursor, GUST Font License\n");
        vga_print(" Verus Chancery   - TeX Gyre Chorus, GUST Font License\n");
        vga_print("Full notices: FONTS.md and the LICENSES folder.\n");
    } else {
        vga_print("Unknown command: ");
        vga_print(input);
        vga_putchar('\n');
    }
}

void shell_init(void) {
    input_len = 0;
    history_pos = history_count;
    vga_print(PROMPT);
}

/* Tab: completes a command (first word) or a file name (later words). */
static const char *const commands[] = {
    "help", "clear", "about", "echo", "invert", "version", "exit", "reboot",
    "color", "banner", "cpu", "add", "uptime", "date", "nema", "meminfo",
    "font", "fcredits", "res", "mem", "memmap", "memtest", "heapcheck",
    "leaks", "ls", "touch", "cat", "write", "append", "rm", "mv", "cp",
    "edit", "df",
};

static char match[NEMA_NAME_MAX + 1];
static int matches, common;

static void consider(const char *candidate, const char *prefix, int len) {
    for (int i = 0; i < len; i++)
        if (candidate[i] != prefix[i]) return;
    for (int i = 0; candidate[i]; i++)
        if (candidate[i] == ' ') return;        /* quoted names: type them */
    if (matches++ == 0) {
        str_copy(match, candidate);
        for (common = 0; match[common]; common++) { }
    } else {
        int i = 0;
        while (i < common && match[i] == candidate[i]) i++;
        common = i;
    }
}

static void complete(void) {
    int start = input_len;
    while (start > 0 && input[start - 1] != ' ') start--;
    int len = input_len - start;
    matches = 0;
    if (start == 0) {
        for (unsigned i = 0; i < sizeof commands / sizeof *commands; i++)
            consider(commands[i], input + start, len);
    } else {
        nema_entry_t e;
        uint32_t pos = 0;
        while (nema_list(&pos, &e)) consider(e.name, input + start, len);
    }
    if (!matches) return;
    for (int i = len; i < common && input_len < INPUT_MAX - 1; i++) {
        input[input_len++] = match[i];
        vga_putchar(match[i]);
    }
    if (matches == 1 && input_len < INPUT_MAX - 1) {
        input[input_len++] = ' ';
        vga_putchar(' ');
    }
}

void shell_input(char c) {
    if (c == '\t') {
        if (!editing) complete();
        return;
    }
    if (c == '\n') {
        vga_putchar('\n');
        input[input_len] = '\0';
        if (editing) {
            edit_line(input);
            input_len = 0;
            if (!editing) vga_print(PROMPT);
            return;
        }
        while (input_len > 0 && input[input_len - 1] == ' ') input[--input_len] = '\0';
        if (input_len > 0) {
            history_add(input);
        }
        history_pos = history_count;
        draft[0] = '\0';
        run_command();
        input_len = 0;
        if (!editing) vga_print(PROMPT);
    } else if (c == '\b') {
        if (input_len > 0) {
            input_len--;
            vga_putchar('\b');
        }
    } else if (input_len < INPUT_MAX - 1) {
        input[input_len++] = c;
        vga_putchar(c);
    }
}