/**
 * console.h - единая консоль отладки: физический UART1 и USB CDC одновременно.
 * Вывод дублируется в оба канала, ввод принимается из любого.
 */
#ifndef CONSOLE_H
#define CONSOLE_H

#include <stdint.h>

void con_init(uint32_t uart_baud);
void con_putc(char c);
void con_puts(const char *s);
void con_printf(const char *fmt, ...);
int  con_getc(void);                 /* -1, если нет данных */
void con_poll(void);                 /* прокачка USB, звать из главного цикла */

#endif /* CONSOLE_H */
