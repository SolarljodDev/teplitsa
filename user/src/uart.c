#include "uart.h"
#include "board.h"
#include "fmt.h"
#include <stdarg.h>

#define RX_BUF_SIZE 128u                /* степень двойки */

static volatile uint8_t  s_rx[RX_BUF_SIZE];
static volatile uint32_t s_rx_head, s_rx_tail;

void USART1_IRQHandler(void)
{
    uint32_t sr = USART1->SR;

    if (sr & USART_SR_RXNE) {
        uint8_t  b    = (uint8_t)USART1->DR;
        uint32_t next = (s_rx_head + 1u) & (RX_BUF_SIZE - 1u);
        if (next != s_rx_tail) {        /* переполнение - байт теряем */
            s_rx[s_rx_head] = b;
            s_rx_head = next;
        }
    }
    if (sr & (USART_SR_ORE | USART_SR_FE | USART_SR_NE | USART_SR_PE)) {
        (void)USART1->DR;               /* чтение DR снимает флаги ошибок */
    }
}

void uart_init(uint32_t baud)
{
    RCC->APB2ENR |= RCC_APB2ENR_IOPAEN | RCC_APB2ENR_USART1EN;

    gpio_mode(GPIOA, 9,  GPIO_AF_PP_50M);   /* TX */
    gpio_mode(GPIOA, 10, GPIO_IN_PUPD);     /* RX c подтяжкой */
    gpio_set(GPIOA, 10);

    /* USART1 висит на APB2, а он у нас равен SYSCLK. */
    USART1->BRR = (SystemCoreClock + baud / 2u) / baud;
    USART1->CR1 = USART_CR1_UE | USART_CR1_TE | USART_CR1_RE | USART_CR1_RXNEIE;
    USART1->CR2 = 0;
    USART1->CR3 = 0;

    NVIC_SetPriority(USART1_IRQn, 2);
    NVIC_EnableIRQ(USART1_IRQn);
}

void uart_putc(char c)
{
    while (!(USART1->SR & USART_SR_TXE)) { }
    USART1->DR = (uint8_t)c;
}

void uart_write(const void *buf, uint32_t len)
{
    const uint8_t *p = (const uint8_t *)buf;
    while (len--) {
        uart_putc((char)*p++);
    }
}

void uart_puts(const char *s)
{
    while (*s) {
        uart_putc(*s++);
    }
}

int uart_rx_available(void)
{
    return s_rx_head != s_rx_tail;
}

int uart_getc(void)
{
    uint8_t b;
    if (s_rx_head == s_rx_tail) {
        return -1;
    }
    b = s_rx[s_rx_tail];
    s_rx_tail = (s_rx_tail + 1u) & (RX_BUF_SIZE - 1u);
    return b;
}

/* ------------------------------------------------------------------ */
static void uart_out(void *ctx, char c)
{
    (void)ctx;
    if (c == '\n') {
        uart_putc('\r');          /* терминалу нужен CRLF */
    }
    uart_putc(c);
}

void uart_printf(const char *fmt, ...)
{
    va_list ap;

    va_start(ap, fmt);
    fmt_vformat(uart_out, 0, fmt, ap);
    va_end(ap);
}
