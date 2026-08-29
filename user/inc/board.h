/**
 * board.h - карта выводов макета "Умная теплица" на Blue Pill (STM32F103C8/CB,
 *           AT32F403A/AT32F103CB - регистровая карта совместима).
 *
 * Занято системой:  PA11/PA12 - USB, PA13/PA14 - SWD, PD0/PD1 - кварц 8 МГц,
 *                   PC14/PC15 - LSE.
 * Свободно для расширения: PA6 (SPI1_MISO), PA8, PA15, PB3, PB4, PB5.
 */
#ifndef BOARD_H
#define BOARD_H

#include <stdint.h>
#include "stm32f1xx.h"

/* ------------------------------------------------------------------ */
/*  Силовые выходы (ключ/реле)                                         */
/* ------------------------------------------------------------------ */
/* 1 = модуль включается лог. "1" (MOSFET, оптопара с общим катодом)
   0 = модуль включается лог. "0" (типовые китайские релейные платы)
   Это полярность по умолчанию; для конкретных каналов она переопределена
   в таблице s_loads[] в board.c (сейчас так сделано для UV/PUMP/FAN -
   их модули включаются противоположным уровнем).                      */
#ifndef LOAD_ACTIVE_HIGH
#define LOAD_ACTIVE_HIGH   1
#endif

typedef enum {
    LOAD_HEAT = 0,   /* ИК-нагреватель, реле на I2C1 (внешняя плата STM32F030,
                        см. HEAT_I2C_ADDR/HEAT_CMD_* в board.c) - PB9 свободен */
    LOAD_UV,         /* УФ-лента            PB8  */
    LOAD_PUMP,       /* насос               PB10 */
    LOAD_FAN,        /* вентилятор          PB11 */
    LOAD_STEAM,      /* парогенератор       PB1  */
    LOAD_COUNT
} load_id_t;

/* ------------------------------------------------------------------ */
/*  Кнопки: PB12..PB15, замыкают на GND, подтяжка внутренняя           */
/* ------------------------------------------------------------------ */
typedef enum { BTN1 = 0, BTN2, BTN3, BTN4, BTN_COUNT } btn_id_t;

/* ------------------------------------------------------------------ */
/*  Дисплей (SPI1)                                                     */
/* ------------------------------------------------------------------ */
#define TFT_SPI          SPI1
#define TFT_SCK_PORT     GPIOA
#define TFT_SCK_PIN      5
#define TFT_MOSI_PORT    GPIOA
#define TFT_MOSI_PIN     7
#define TFT_CS_PORT      GPIOA
#define TFT_CS_PIN       4
#define TFT_DC_PORT      GPIOA
#define TFT_DC_PIN       3
#define TFT_RST_PORT     GPIOA
#define TFT_RST_PIN      2
#define TFT_BLK_PORT     GPIOB
#define TFT_BLK_PIN      0     /* подсветка; можно посадить прямо на 3V3 */

/* ------------------------------------------------------------------ */
/*  Датчики                                                            */
/* ------------------------------------------------------------------ */
#define SOIL1_ADC_CH     0     /* PA0 */
#define SOIL2_ADC_CH     1     /* PA1 */
/* Температура/влажность воздуха - AHT20 на I2C1 (адрес 0x38), см. sensors.h */

/* Отладочный UART: USART1 PA9(TX) / PA10(RX), 115200 8N1                */
/* I2C1: PB6(SCL) / PB7(SDA), внешние подтяжки 4.7к на 3V3 (AHT20 висит здесь) */
/* Светодиод платы: PC13 (активный уровень - "0")                        */

/* ------------------------------------------------------------------ */
/*  Низкоуровневый доступ к GPIO (CRL/CRH F1)                          */
/* ------------------------------------------------------------------ */
#define GPIO_IN_ANALOG   0x0u  /* вход, аналог                     */
#define GPIO_IN_FLOAT    0x4u  /* вход, без подтяжки               */
#define GPIO_IN_PUPD     0x8u  /* вход, подтяжка (направление ODR) */
#define GPIO_OUT_PP_2M   0x2u  /* выход push-pull, 2 МГц           */
#define GPIO_OUT_PP_50M  0x3u  /* выход push-pull, 50 МГц          */
#define GPIO_OUT_OD_2M   0x6u  /* выход open-drain, 2 МГц          */
#define GPIO_AF_PP_50M   0xBu  /* альт. функция push-pull, 50 МГц  */
#define GPIO_AF_OD_50M   0xFu  /* альт. функция open-drain, 50 МГц */

void gpio_mode(GPIO_TypeDef *port, uint32_t pin, uint32_t cnf_mode);

static inline void gpio_set(GPIO_TypeDef *p, uint32_t pin)   { p->BSRR = 1u << pin; }
static inline void gpio_clr(GPIO_TypeDef *p, uint32_t pin)   { p->BRR  = 1u << pin; }
static inline void gpio_write(GPIO_TypeDef *p, uint32_t pin, int v)
                                                             { p->BSRR = v ? (1u << pin) : (1u << (pin + 16)); }
static inline int  gpio_read(GPIO_TypeDef *p, uint32_t pin)  { return (p->IDR >> pin) & 1u; }

/* ------------------------------------------------------------------ */
/*  API платы                                                          */
/* ------------------------------------------------------------------ */
void        board_init(void);

void        load_set(load_id_t id, int on);
int         load_get(load_id_t id);
void        load_toggle(load_id_t id);
void        load_all_off(void);
const char *load_name(load_id_t id);

/* Читает MODEL/VERSION/ADDRESS/CHIP_ID платы реле обогрева (протокол
   iarduino, см. board.c) - подтверждает, что по адресу платы реально
   сидит ожидаемый модуль. out - массив из 4 байт. 1 - успех. */
int         heat_identify(uint8_t out[4]);

/* Возвращает битовую маску кнопок, нажатых с момента прошлого вызова. */
uint32_t    buttons_poll(void);
int         button_state(btn_id_t id);   /* 1 = нажата прямо сейчас */

/* Ручное управление светодиодом. Отключает "пульс" - иначе led_heartbeat()
   перебил бы команду через полсекунды. */
void        led_set(int on);
void        led_toggle(void);

/* Мигание "живого" главного цикла; молчит после ручного led_set(). */
void        led_heartbeat(void);

#endif /* BOARD_H */
