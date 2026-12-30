/* Polled NS16550A UART driver (QEMU virt UART0). No interrupts, no buffering. */
#ifndef RG_UART_H
#define RG_UART_H

#include <stdint.h>

void uart_init(void);
void uart_putc(char c);
void uart_puts(const char *s);        /* "\n" is sent as "\r\n" */
void uart_put_hex(uint64_t v);        /* 0x + 16 hex digits */
void uart_put_byte(uint8_t v);        /* 2 hex digits, no prefix */
void uart_put_dec(uint64_t v);

#endif
