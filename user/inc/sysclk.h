/**
 * sysclk.h - тактирование (HSE 8 МГц -> PLL x9 -> 72 МГц), SysTick и задержки.
 */
#ifndef SYSCLK_H
#define SYSCLK_H

#include <stdint.h>

/* Инициализация тактирования. Возвращает 1, если завёлся внешний кварц,
   0 - если ушли на HSI (64 МГц), чтобы плата всё равно ожила.            */
int      sysclk_init(void);

uint32_t millis(void);                 /* мс с момента старта */
void     delay_ms(uint32_t ms);
void     delay_us(uint32_t us);        /* точная, на счётчике циклов DWT */

/* Прошло ли since_ms миллисекунд с момента *last; если да - обновляет *last. */
int      timer_elapsed(uint32_t *last, uint32_t interval_ms);

#endif /* SYSCLK_H */
