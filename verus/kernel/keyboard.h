#ifndef KEYBOARD_H
#define KEYBOARD_H

void keyboard_init(void);
void keyboard_handler(void);        /* called from the IRQ1 stub in boot.s */

/* Events returned by keyboard_pop(): ASCII characters, '\n', '\b', or: */
#define KEY_UP   0x100
#define KEY_DOWN 0x101
int keyboard_pop(void);              /* next event, or -1 if none */
int keyboard_empty(void);

#endif