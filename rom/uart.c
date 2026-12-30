#include "uart.h"
#include "platform.h"

/* NS16550A registers (byte-wide, stride 1 on QEMU virt). */
enum {
  UART_THR = 0,   /* transmit holding (write, DLAB = 0) */
  UART_IER = 1,   /* interrupt enable (DLAB = 0) */
  UART_FCR = 2,   /* FIFO control (write) */
  UART_LCR = 3,   /* line control */
  UART_LSR = 5,   /* line status */
  UART_DLL = 0,   /* divisor latch low (DLAB = 1) */
  UART_DLM = 1,   /* divisor latch high (DLAB = 1) */
};
#define LCR_8N1   0x03
#define LCR_DLAB  0x80
#define LSR_THRE  0x20  /* transmit holding register empty */

static inline void reg_w(unsigned off, uint8_t v) {
  *(volatile uint8_t *)(RG_UART0_BASE + off) = v;
}
static inline uint8_t reg_r(unsigned off) {
  return *(volatile uint8_t *)(RG_UART0_BASE + off);
}

void uart_init(void) {
  reg_w(UART_IER, 0x00);           /* polled: no interrupts */
  reg_w(UART_LCR, LCR_DLAB);       /* divisor 1: QEMU ignores the baud rate, real */
  reg_w(UART_DLL, 0x01);           /* hardware would need the clock-derived value */
  reg_w(UART_DLM, 0x00);
  reg_w(UART_LCR, LCR_8N1);        /* 8 data bits, no parity, 1 stop; DLAB off */
  reg_w(UART_FCR, 0x07);           /* enable and clear both FIFOs */
}

void uart_putc(char c) {
  while (!(reg_r(UART_LSR) & LSR_THRE)) {
  }
  reg_w(UART_THR, (uint8_t)c);
}

void uart_puts(const char *s) {
  for (; *s; ++s) {
    if (*s == '\n') uart_putc('\r');
    uart_putc(*s);
  }
}

static const char digits[] = "0123456789abcdef";

void uart_put_byte(uint8_t v) {
  uart_putc(digits[v >> 4]);
  uart_putc(digits[v & 0xF]);
}

void uart_put_hex(uint64_t v) {
  uart_puts("0x");
  for (int shift = 60; shift >= 0; shift -= 4) uart_putc(digits[(v >> shift) & 0xF]);
}

void uart_put_dec(uint64_t v) {
  char buf[20];  /* 2^64 - 1 has 20 digits */
  int n = 0;
  do {
    buf[n++] = (char)('0' + v % 10);
    v /= 10;
  } while (v);
  while (n) uart_putc(buf[--n]);
}
