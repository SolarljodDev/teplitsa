/**
 * ui.h - тестовая страница на дисплее.
 */
#ifndef UI_H
#define UI_H

#include <stdint.h>
#include "sensors.h"

void ui_init(void);                    /* статичная разметка страницы */
void ui_update(void);                  /* перерисовка изменяемых полей */

void ui_set_aht(const aht_data_t *d, aht_status_t st);
void ui_set_i2c(uint32_t count, const uint8_t *addrs);

#endif /* UI_H */
