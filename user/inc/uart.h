/**
 * uart.h - отладочный USART1 (PA9 TX / PA10 RX), приём по прерыванию.
 */
#ifndef UART_H
#define UART_H

#include <stdint.h>

void uart_init(uint32_t baud);

void uart_putc(char c);
void uart_puts(const char *s);          /* без перевода строки        */
void uart_write(const void *buf, uint32_t len);

/* Мини-printf без newlib: %d %u %x %X %c %s %% , ширина и '0' (напр. %04x). */
void uart_printf(const char *fmt, ...);

int  uart_getc(void);                   /* -1, если приёмник пуст     */
int  uart_rx_available(void);

#endif /* UART_H */
