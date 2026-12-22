/* serial.h - minimal 16550-style serial port driver (COM1) used for
 * early-boot diagnostics and headless testing. */

#ifndef VERUS_SERIAL_H
#define VERUS_SERIAL_H

#define COM1 0x3F8u

void serial_init(void);
void serial_print(const char *s);
void serial_putc(char c);

#endif /* VERUS_SERIAL_H */