/**
 * font5x7.h - моноширинный шрифт 5x7 (ASCII 0x20..0x7E).
 * Каждый символ - 5 байт-столбцов, младший бит = верхняя точка.
 */
#ifndef FONT5X7_H
#define FONT5X7_H

#include <stdint.h>

#define FONT_W      5
#define FONT_H      7
#define FONT_FIRST  0x20
#define FONT_LAST   0x7E

extern const uint8_t font5x7[(FONT_LAST - FONT_FIRST + 1) * FONT_W];

#endif /* FONT5X7_H */
