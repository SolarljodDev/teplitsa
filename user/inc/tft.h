/**
 * tft.h - дисплей 240x320 по SPI1.
 *
 * По умолчанию собирается под ST7789V/V2 (самый ходовой 320-строчный
 * контроллер). Для модулей на ILI9341 достаточно собрать с -DTFT_ILI9341.
 */
#ifndef TFT_H_INCLUDED
#define TFT_H_INCLUDED

#include <stdint.h>

/* Ориентация: 0,2 - портрет 240x320; 1,3 - альбом 320x240. */
#ifndef TFT_ROTATION
#define TFT_ROTATION 1
#endif

#if (TFT_ROTATION == 1) || (TFT_ROTATION == 3)
#define TFT_W 320
#define TFT_H 240
#else
#define TFT_W 240
#define TFT_H 320
#endif

/* Цвет RGB565 */
#define RGB(r, g, b)   ((uint16_t)((((r) & 0xF8u) << 8) | (((g) & 0xFCu) << 3) | ((b) >> 3)))

#define C_BLACK   0x0000u
#define C_WHITE   0xFFFFu
#define C_RED     0xF800u
#define C_GREEN   0x07E0u
#define C_BLUE    0x001Fu
#define C_YELLOW  0xFFE0u
#define C_CYAN    0x07FFu
#define C_MAGENTA 0xF81Fu
#define C_GRAY    0x8410u
#define C_DKGRAY  0x39E7u
#define C_NAVY    0x0010u
#define C_ORANGE  0xFD20u

void tft_init(void);
void tft_backlight(int on);

void tft_fill_screen(uint16_t color);
void tft_fill_rect(int16_t x, int16_t y, int16_t w, int16_t h, uint16_t color);
void tft_draw_rect(int16_t x, int16_t y, int16_t w, int16_t h, uint16_t color);
void tft_pixel(int16_t x, int16_t y, uint16_t color);

/* Текст шрифтом 5x7; scale - целочисленное увеличение (1..4).
   bg == fg трактуется как "без заливки фона".                     */
void tft_text(int16_t x, int16_t y, const char *s, uint16_t fg, uint16_t bg, uint8_t scale);
void tft_printf(int16_t x, int16_t y, uint16_t fg, uint16_t bg, uint8_t scale,
                const char *fmt, ...);

/* Ширина строки в пикселях при данном масштабе. */
static inline int16_t tft_text_w(uint32_t chars, uint8_t scale)
{
    return (int16_t)(chars * 6u * scale);
}

#endif /* TFT_H_INCLUDED */
