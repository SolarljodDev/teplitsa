#include "tft.h"
#include "board.h"
#include "sysclk.h"
#include "fmt.h"
#include "font5x7.h"
#include <stdarg.h>

/* ------------------------------------------------------------------ */
/*  Команды контроллера                                                */
/* ------------------------------------------------------------------ */
#define CMD_SWRESET 0x01
#define CMD_SLPOUT  0x11
#define CMD_NORON   0x13
#define CMD_INVOFF  0x20
#define CMD_INVON   0x21
#define CMD_DISPON  0x29
#define CMD_CASET   0x2A
#define CMD_RASET   0x2B
#define CMD_RAMWR   0x2C
#define CMD_MADCTL  0x36
#define CMD_COLMOD  0x3A

/* Биты MADCTL */
#define MAD_MY  0x80
#define MAD_MX  0x40
#define MAD_MV  0x20
#define MAD_BGR 0x08

#ifdef TFT_ILI9341
  #if   TFT_ROTATION == 0
    #define MADCTL_VAL (MAD_MX | MAD_BGR)
  #elif TFT_ROTATION == 1
    #define MADCTL_VAL (MAD_MV | MAD_BGR)
  #elif TFT_ROTATION == 2
    #define MADCTL_VAL (MAD_MY | MAD_BGR)
  #else
    #define MADCTL_VAL (MAD_MX | MAD_MY | MAD_MV | MAD_BGR)
  #endif
#else   /* ST7789 */
  #if   TFT_ROTATION == 0
    #define MADCTL_VAL 0x00
  #elif TFT_ROTATION == 1
    #define MADCTL_VAL (MAD_MV | MAD_MX)
  #elif TFT_ROTATION == 2
    #define MADCTL_VAL (MAD_MX | MAD_MY)
  #else
    #define MADCTL_VAL (MAD_MV | MAD_MY)
  #endif
#endif

/* ------------------------------------------------------------------ */
/*  SPI1                                                               */
/* ------------------------------------------------------------------ */
#define CS_LOW()   gpio_clr(TFT_CS_PORT, TFT_CS_PIN)
#define CS_HIGH()  gpio_set(TFT_CS_PORT, TFT_CS_PIN)
#define DC_CMD()   gpio_clr(TFT_DC_PORT, TFT_DC_PIN)
#define DC_DATA()  gpio_set(TFT_DC_PORT, TFT_DC_PIN)

static void spi_wait_done(void)
{
    while (TFT_SPI->SR & SPI_SR_BSY) { }
}

static void spi_set_16bit(int on)
{
    spi_wait_done();
    TFT_SPI->CR1 &= ~SPI_CR1_SPE;          /* DFF меняется только при SPE=0 */
    if (on) {
        TFT_SPI->CR1 |= SPI_CR1_DFF;
    } else {
        TFT_SPI->CR1 &= ~SPI_CR1_DFF;
    }
    TFT_SPI->CR1 |= SPI_CR1_SPE;
}

static void spi_tx8(uint8_t b)
{
    while (!(TFT_SPI->SR & SPI_SR_TXE)) { }
    *(volatile uint8_t *)&TFT_SPI->DR = b;
}

static void spi_tx16(uint16_t v)
{
    while (!(TFT_SPI->SR & SPI_SR_TXE)) { }
    TFT_SPI->DR = v;
}

static void spi_init(void)
{
    RCC->APB2ENR |= RCC_APB2ENR_SPI1EN;

    gpio_mode(TFT_SCK_PORT,  TFT_SCK_PIN,  GPIO_AF_PP_50M);
    gpio_mode(TFT_MOSI_PORT, TFT_MOSI_PIN, GPIO_AF_PP_50M);

    /* Мастер, режим 0, программный NSS, fPCLK2/4 = 18 МГц при ядре 72 МГц. */
    TFT_SPI->CR1 = SPI_CR1_MSTR | SPI_CR1_SSM | SPI_CR1_SSI | SPI_CR1_BR_0;
    TFT_SPI->CR2 = 0;
    TFT_SPI->CR1 |= SPI_CR1_SPE;
}

/* ------------------------------------------------------------------ */
/* Подтверждено на живой плате: без этого - чёрный экран. Каждая команда
   и каждый блок данных - своя транзакция CS (низкий на время посылки,
   высокий между ними), а не один CS на весь обмен. Формально по
   4-проводному протоколу ST7789 это не обязательно (шину «команда/данные»
   держит DC, а не CS) - но конкретно этот модуль без CS-транзакций на
   каждый шаг просто не включается, при том что тот же режим CS одного
   на весь пакет отлично работает у ST7789 с других макеток. */
static void tft_cmd(uint8_t cmd)
{
    CS_LOW();
    DC_CMD();
    spi_tx8(cmd);
    spi_wait_done();
    CS_HIGH();
}

static void tft_data_buf(const uint8_t *d, uint32_t len)
{
    uint32_t i;

    CS_LOW();
    DC_DATA();
    for (i = 0; i < len; i++) {
        spi_tx8(d[i]);
    }
    spi_wait_done();
    CS_HIGH();
}

static void tft_data(uint8_t d)
{
    tft_data_buf(&d, 1);
}

static void tft_window(int16_t x, int16_t y, int16_t w, int16_t h)
{
    uint16_t x1 = (uint16_t)(x + w - 1);
    uint16_t y1 = (uint16_t)(y + h - 1);
    uint8_t  caset[4] = { (uint8_t)(x >> 8),  (uint8_t)x,
                          (uint8_t)(x1 >> 8), (uint8_t)x1 };
    uint8_t  raset[4] = { (uint8_t)(y >> 8),  (uint8_t)y,
                          (uint8_t)(y1 >> 8), (uint8_t)y1 };

    tft_cmd(CMD_CASET);
    tft_data_buf(caset, 4);

    tft_cmd(CMD_RASET);
    tft_data_buf(raset, 4);

    tft_cmd(CMD_RAMWR);
}

void tft_init(void)
{
    RCC->APB2ENR |= RCC_APB2ENR_IOPAEN | RCC_APB2ENR_IOPBEN;

    CS_HIGH();
    gpio_mode(TFT_CS_PORT,  TFT_CS_PIN,  GPIO_OUT_PP_50M);
    gpio_mode(TFT_DC_PORT,  TFT_DC_PIN,  GPIO_OUT_PP_50M);
    gpio_mode(TFT_RST_PORT, TFT_RST_PIN, GPIO_OUT_PP_50M);
    gpio_mode(TFT_BLK_PORT, TFT_BLK_PIN, GPIO_OUT_PP_2M);

    spi_init();

    /* Аппаратный сброс. */
    gpio_clr(TFT_RST_PORT, TFT_RST_PIN);
    delay_ms(20);
    gpio_set(TFT_RST_PORT, TFT_RST_PIN);
    delay_ms(150);

    tft_cmd(CMD_SWRESET);
    delay_ms(150);
    tft_cmd(CMD_SLPOUT);
    delay_ms(150);

    tft_cmd(CMD_COLMOD);
    tft_data(0x55);                 /* 16 бит на точку */
    delay_ms(10);

    tft_cmd(CMD_MADCTL);
    tft_data(MADCTL_VAL);

#ifdef TFT_ILI9341
    tft_cmd(CMD_INVOFF);
#else
    tft_cmd(CMD_INVON);             /* ST7789: панель нормально-чёрная */
#endif

    tft_cmd(CMD_NORON);
    delay_ms(10);
    tft_cmd(CMD_DISPON);
    delay_ms(120);

    tft_fill_screen(C_BLACK);
    tft_backlight(1);
}

void tft_backlight(int on)
{
    gpio_write(TFT_BLK_PORT, TFT_BLK_PIN, on);
}

/* ------------------------------------------------------------------ */
void tft_fill_rect(int16_t x, int16_t y, int16_t w, int16_t h, uint16_t color)
{
    uint32_t n;

    /* Отсечение по краям экрана. */
    if (x < 0) { w = (int16_t)(w + x); x = 0; }
    if (y < 0) { h = (int16_t)(h + y); y = 0; }
    if (x >= TFT_W || y >= TFT_H || w <= 0 || h <= 0) {
        return;
    }
    if (x + w > TFT_W) { w = (int16_t)(TFT_W - x); }
    if (y + h > TFT_H) { h = (int16_t)(TFT_H - y); }

    tft_window(x, y, w, h);

    CS_LOW();
    DC_DATA();
    spi_set_16bit(1);
    for (n = (uint32_t)w * (uint32_t)h; n; n--) {
        spi_tx16(color);
    }
    spi_wait_done();
    spi_set_16bit(0);
    CS_HIGH();
}

void tft_fill_screen(uint16_t color)
{
    tft_fill_rect(0, 0, TFT_W, TFT_H, color);
}

void tft_pixel(int16_t x, int16_t y, uint16_t color)
{
    tft_fill_rect(x, y, 1, 1, color);
}

void tft_draw_rect(int16_t x, int16_t y, int16_t w, int16_t h, uint16_t color)
{
    tft_fill_rect(x,                       y,                       w, 1, color);
    tft_fill_rect(x,                       (int16_t)(y + h - 1),    w, 1, color);
    tft_fill_rect(x,                       y,                       1, h, color);
    tft_fill_rect((int16_t)(x + w - 1),    y,                       1, h, color);
}

/* ------------------------------------------------------------------ */
/*  Текст                                                              */
/* ------------------------------------------------------------------ */
#define CELL_W (FONT_W + 1)         /* 5 столбцов глифа + пробел */

static const uint8_t *glyph_of(char c)
{
    uint8_t idx;

    if ((uint8_t)c < FONT_FIRST || (uint8_t)c > FONT_LAST) {
        c = '?';
    }
    idx = (uint8_t)((uint8_t)c - FONT_FIRST);
    return &font5x7[(uint32_t)idx * FONT_W];
}

/* Символ с заливкой фона: одно окно на знакоместо, поток точек. */
static void draw_char(int16_t x, int16_t y, char c, uint16_t fg, uint16_t bg, uint8_t scale)
{
    const uint8_t *glyph = glyph_of(c);
    int16_t row, col;
    int16_t cell_w = (int16_t)(CELL_W * scale);
    int16_t cell_h = (int16_t)(FONT_H * scale);

    if (x >= TFT_W || y >= TFT_H || x + cell_w <= 0 || y + cell_h <= 0) {
        return;
    }

    tft_window(x, y, cell_w, cell_h);

    CS_LOW();
    DC_DATA();
    spi_set_16bit(1);

    for (row = 0; row < cell_h; row++) {
        uint8_t bit = (uint8_t)(row / scale);
        for (col = 0; col < cell_w; col++) {
            uint8_t column = (uint8_t)(col / scale);
            int     on     = (column < FONT_W) && ((glyph[column] >> bit) & 1u);
            spi_tx16(on ? fg : bg);
        }
    }

    spi_wait_done();
    spi_set_16bit(0);
    CS_HIGH();
}

/* Символ без фона: рисуем только зажжённые точки. */
static void draw_char_nobg(int16_t x, int16_t y, char c, uint16_t fg, uint8_t scale)
{
    const uint8_t *glyph = glyph_of(c);
    uint8_t column, bit;

    for (column = 0; column < FONT_W; column++) {
        for (bit = 0; bit < FONT_H; bit++) {
            if ((glyph[column] >> bit) & 1u) {
                tft_fill_rect((int16_t)(x + column * scale),
                              (int16_t)(y + bit * scale),
                              scale, scale, fg);
            }
        }
    }
}

void tft_text(int16_t x, int16_t y, const char *s, uint16_t fg, uint16_t bg, uint8_t scale)
{
    if (scale == 0) {
        scale = 1;
    }
    while (*s) {
        if (fg == bg) {
            draw_char_nobg(x, y, *s, fg, scale);
        } else {
            draw_char(x, y, *s, fg, bg, scale);
        }
        x = (int16_t)(x + CELL_W * scale);
        s++;
    }
}

void tft_printf(int16_t x, int16_t y, uint16_t fg, uint16_t bg, uint8_t scale,
                const char *fmt, ...)
{
    char    buf[64];
    va_list ap;

    va_start(ap, fmt);
    fmt_vsnprintf(buf, sizeof buf, fmt, ap);
    va_end(ap);

    tft_text(x, y, buf, fg, bg, scale);
}
