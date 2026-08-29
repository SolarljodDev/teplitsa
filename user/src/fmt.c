#include "fmt.h"

typedef struct {
    char     *buf;
    uint32_t  size;
    uint32_t  len;
} strsink_t;

static void pad_out(fmt_out_fn out, void *ctx, uint32_t len, uint32_t width, char pad)
{
    while (width > len) {
        out(ctx, pad);
        width--;
    }
}

static void uint_out(fmt_out_fn out, void *ctx, uint32_t v, uint32_t base,
                     int upper, uint32_t width, char pad)
{
    const char *digits = upper ? "0123456789ABCDEF" : "0123456789abcdef";
    char buf[11];
    uint32_t n = 0;

    do {
        buf[n++] = digits[v % base];
        v /= base;
    } while (v);

    pad_out(out, ctx, n, width, pad);
    while (n) {
        out(ctx, buf[--n]);
    }
}

void fmt_vformat(fmt_out_fn out, void *ctx, const char *fmt, va_list ap)
{
    while (*fmt) {
        char     pad   = ' ';
        uint32_t width = 0;
        int      left  = 0;

        if (*fmt != '%') {
            out(ctx, *fmt++);
            continue;
        }
        fmt++;

        if (*fmt == '-') {
            left = 1;
            fmt++;
        }
        if (*fmt == '0') {
            pad = '0';
            fmt++;
        }
        while (*fmt >= '0' && *fmt <= '9') {
            width = width * 10u + (uint32_t)(*fmt++ - '0');
        }

        switch (*fmt++) {
        case 'd': {
            int32_t v = va_arg(ap, int32_t);
            if (v < 0) {
                out(ctx, '-');
                if (width) {
                    width--;
                }
                v = -v;
            }
            uint_out(out, ctx, (uint32_t)v, 10u, 0, width, pad);
            break;
        }
        case 'u': uint_out(out, ctx, va_arg(ap, uint32_t), 10u, 0, width, pad); break;
        case 'x': uint_out(out, ctx, va_arg(ap, uint32_t), 16u, 0, width, pad); break;
        case 'X': uint_out(out, ctx, va_arg(ap, uint32_t), 16u, 1, width, pad); break;
        case 'c': out(ctx, (char)va_arg(ap, int)); break;
        case 's': {
            const char *s = va_arg(ap, const char *);
            const char *p = s;
            uint32_t    len = 0;
            while (*p++) {
                len++;
            }
            if (!left) {
                pad_out(out, ctx, len, width, ' ');
            }
            while (*s) {
                out(ctx, *s++);
            }
            if (left) {
                pad_out(out, ctx, len, width, ' ');
            }
            break;
        }
        case '%': out(ctx, '%'); break;
        case '\0': return;
        default: break;
        }
    }
}

static void str_out(void *ctx, char c)
{
    strsink_t *s = (strsink_t *)ctx;
    if (s->len + 1u < s->size) {
        s->buf[s->len] = c;
    }
    s->len++;
}

uint32_t fmt_vsnprintf(char *buf, uint32_t size, const char *fmt, va_list ap)
{
    strsink_t sink = { buf, size, 0 };

    fmt_vformat(str_out, &sink, fmt, ap);

    if (size) {
        buf[(sink.len < size) ? sink.len : size - 1u] = 0;
    }
    return sink.len;
}

uint32_t fmt_snprintf(char *buf, uint32_t size, const char *fmt, ...)
{
    uint32_t n;
    va_list  ap;

    va_start(ap, fmt);
    n = fmt_vsnprintf(buf, size, fmt, ap);
    va_end(ap);
    return n;
}
