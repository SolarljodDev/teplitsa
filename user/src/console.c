#include "console.h"
#include "uart.h"
#include "usb_cdc.h"
#include "fmt.h"
#include <stdarg.h>

void con_init(uint32_t uart_baud)
{
    uart_init(uart_baud);
    usb_cdc_init();
}

void con_putc(char c)
{
    if (c == '\n') {                 /* терминалу нужен CRLF */
        uart_putc('\r');
        usb_cdc_putc('\r');
    }
    uart_putc(c);
    usb_cdc_putc(c);
}

void con_puts(const char *s)
{
    while (*s) {
        con_putc(*s++);
    }
}

static void con_out(void *ctx, char c)
{
    (void)ctx;
    con_putc(c);
}

void con_printf(const char *fmt, ...)
{
    va_list ap;

    va_start(ap, fmt);
    fmt_vformat(con_out, 0, fmt, ap);
    va_end(ap);
}

int con_getc(void)
{
    int c = uart_getc();

    if (c < 0) {
        c = usb_cdc_getc();
    }
    return c;
}

void con_poll(void)
{
    usb_cdc_task();
}
