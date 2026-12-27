#include "keyboard.h"
#include "io.h"

/* Scancode set 1, US QWERTY. Index = scancode (0x00 - 0x39). */
static const char keymap[58] = {
    0, 0, '1','2','3','4','5','6','7','8','9','0','-','=', 0, '\t',
    'q','w','e','r','t','y','u','i','o','p','[',']', 0, 0,
    'a','s','d','f','g','h','j','k','l',';','\'','`',
    0, '\\','z','x','c','v','b','n','m',',','.','/', 0,
    '*', 0, ' '
};

/* Same keys with Shift held. */
static const char keymap_shift[58] = {
    0, 0, '!','@','#','$','%','^','&','*','(',')','_','+', 0, '\t',
    'Q','W','E','R','T','Y','U','I','O','P','{','}', 0, 0,
    'A','S','D','F','G','H','J','K','L',':','"','~',
    0, '|','Z','X','C','V','B','N','M','<','>','?', 0,
    '*', 0, ' '
};

/* Key events are queued by the IRQ handler and consumed by the main loop, so the
 * shell (and anything it calls: printing, kmalloc, long self-tests) never runs
 * inside an interrupt handler with the keyboard line blocked. */
#define QUEUE_SIZE 256                       /* power of two */
static volatile unsigned short queue[QUEUE_SIZE];
static volatile unsigned int q_head = 0, q_tail = 0;

static void push_event(unsigned short ev) {
    unsigned int next = (q_head + 1) & (QUEUE_SIZE - 1);
    if (next == q_tail) return;              /* queue full: drop the key */
    queue[q_head] = ev;
    q_head = next;
}

int keyboard_empty(void) { return q_head == q_tail; }

int keyboard_pop(void) {
    if (q_head == q_tail) return -1;
    unsigned short ev = queue[q_tail];
    q_tail = (q_tail + 1) & (QUEUE_SIZE - 1);
    return ev;
}

static int extended = 0;
static int shift_down = 0;
static int caps_lock = 0;

void keyboard_init(void) {
    // nothing extra to set up yet
}

static char translate(unsigned char scancode) {
    char base = keymap[scancode];
    if (base == 0) {
        return 0;
    }
    if (base >= 'a' && base <= 'z') {
        /* letters: Shift and Caps Lock cancel each other out */
        return (shift_down ^ caps_lock) ? keymap_shift[scancode] : base;
    }
    /* digits and symbols: only Shift matters */
    return shift_down ? keymap_shift[scancode] : base;
}

void keyboard_handler(void) {
    unsigned char scancode = inb(0x60);

    if (scancode == 0xE0) {
        extended = 1;
    } else if (extended) {
        extended = 0;
        if (scancode == 0x48) {
            push_event(KEY_UP);
        } else if (scancode == 0x50) {
            push_event(KEY_DOWN);
        } else if (scancode == 0x1C) {
            push_event('\n');
        }
    } else if (scancode == 0x2A || scancode == 0x36) {
        shift_down = 1;
    } else if (scancode == 0xAA || scancode == 0xB6) {
        shift_down = 0;
    } else if (scancode == 0x3A) {
        caps_lock = !caps_lock;
    } else if (scancode == 0x0E) {
        push_event('\b');
    } else if (scancode == 0x1C) {
        push_event('\n');
    } else if (scancode < sizeof(keymap)) {
        char c = translate(scancode);
        if (c) {
            push_event((unsigned char)c);
        }
    }

    outb(0x20, 0x20);
}