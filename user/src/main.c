/**
 * Умная теплица v2.0 - макет на Blue Pill (STM32F103CB / AT32F103CB).
 * Только CMSIS, без HAL/SPL и внешних библиотек.
 *
 * Что уже работает:
 *   - 5 силовых выходов (ИК-нагрев, УФ, насос, вентилятор, парогенератор);
 *   - 4 кнопки (переключают соответствующую нагрузку);
 *   - 2 датчика влажности почвы (ADC1), AHT20 (I2C1, температура/влажность воздуха);
 *   - дисплей ST7789 320x240 по SPI1: тестовая страница;
 *   - сканер шины I2C1;
 *   - консоль команд: UART1 115200 и USB CDC (виртуальный COM) одновременно.
 *
 * Режимы автоматики намеренно не реализованы - это макет для проверки железа.
 */
#include "stm32f1xx.h"

#include "board.h"
#include "sysclk.h"
#include "console.h"
#include "usb_cdc.h"
#include "cli.h"
#include "i2c.h"
#include "tft.h"
#include "ui.h"
#include "sensors.h"

/* Кнопка i переключает нагрузку из этого списка. */
static const load_id_t s_btn_load[BTN_COUNT] = {
    LOAD_HEAT, LOAD_UV, LOAD_PUMP, LOAD_FAN
};

int main(void)
{
    uint32_t t_ui = 0, t_aht = 0, t_led = 0, t_i2c = 0;
    int      hse_ok;

    hse_ok = sysclk_init();

    board_init();
    con_init(115200);
    i2c_init();
    sensors_init();
    tft_init();

    cli_banner();
    if (!hse_ok) {
        con_printf("WARN: no 8 MHz crystal, running on HSI - USB disabled\n");
    }

    ui_init();
    cli_i2c_scan();          /* стартовый скан шины: в консоль и на экран */
    cli_help();
    con_printf("> ");

    for (;;) {
        uint32_t pressed;

        con_poll();          /* обслуживание USB CDC   */
        cli_poll();          /* команды из консоли     */

        /* Кнопки: пока режимов нет, просто переключают свою нагрузку. */
        pressed = buttons_poll();
        if (pressed) {
            uint32_t i;
            for (i = 0; i < BTN_COUNT; i++) {
                if (pressed & (1u << i)) {
                    load_toggle(s_btn_load[i]);
                    /* Кнопка вентилятора тянет за собой парогенератор -
                       только с кнопок; консольные FAN_ON/OFF и
                       STEAM_ON/OFF (см. cli.c) остаются независимыми. */
                    if (s_btn_load[i] == LOAD_FAN) {
                        load_set(LOAD_STEAM, load_get(LOAD_FAN));
                    }
                    con_printf("\nBTN%u -> %s=%s\n> ", i + 1u,
                               load_name(s_btn_load[i]),
                               load_get(s_btn_load[i]) ? "ON" : "OFF");
                }
            }
        }

        /* Сторож шины I2C: если она застряла (датчик или плата реле
           пропадали посреди обмена), сама она не отпустится - без этого
           после переподключения устройство так и не оживёт. */
        if (timer_elapsed(&t_i2c, 500u)) {
            i2c_recover_if_stuck();
        }

        /* AHT20 не выдаёт новых данных чаще, чем раз в секунду. */
        if (timer_elapsed(&t_aht, 1000u)) {
            aht_data_t   d;
            aht_status_t st = aht20_read(&d);
            ui_set_aht(&d, st);
        }

        if (timer_elapsed(&t_ui, 400u)) {
            ui_update();
        }

        /* Мигаем светодиодом платы - признак живого главного цикла.
           После команды LED_ON/LED_OFF пульс замолкает. */
        if (timer_elapsed(&t_led, 500u)) {
            led_heartbeat();
        }
    }
}
