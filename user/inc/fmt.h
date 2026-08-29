/**
 * fmt.h - мини-форматирование без newlib.
 * Поддержка: %d %u %x %X %c %s %% , ширина поля и заполнение нулями (%04x).
 */
#ifndef FMT_H
#define FMT_H

#include <stdint.h>
#include <stdarg.h>

typedef void (*fmt_out_fn)(void *ctx, char c);

void     fmt_vformat(fmt_out_fn out, void *ctx, const char *fmt, va_list ap);
uint32_t fmt_snprintf(char *buf, uint32_t size, const char *fmt, ...);
uint32_t fmt_vsnprintf(char *buf, uint32_t size, const char *fmt, va_list ap);

#endif /* FMT_H */
