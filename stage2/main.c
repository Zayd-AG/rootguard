/* Test stage 2: proves the ROM loaded and jumped to the payload. rgOS replaces it in R6.
 * The UART is already initialised by the ROM. */
#include <stdint.h>

#include "uart.h"

void stage2_main(uint64_t measurement_ptr) {
  uart_puts("hello from stage 2\n");
  uart_puts("  a0 (measurement ptr) = ");
  uart_put_hex(measurement_ptr);
  uart_puts("\n");
}
