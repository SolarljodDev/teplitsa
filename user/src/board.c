#include "board.h"
#include "sysclk.h"
#include "i2c.h"

/* ------------------------------------------------------------------ */
/*  Таблица нагрузок                                                   */
/* ------------------------------------------------------------------ */
typedef struct {
    GPIO_TypeDef *port;
    uint8_t       pin;
    uint8_t       active_high;   /* 1 - вкл. лог. "1", 0 - вкл. лог. "0" (см. LOAD_ACTIVE_HIGH) */
    uint8_t       gpio_mode;     /* GPIO_OUT_PP_2M или GPIO_OUT_OD_2M */
    const char   *name;
} load_desc_t;

/* LOAD_HEAT физически больше не на GPIO - реле ИК-нагрева переехало на
   плату с собственным МК (STM32F030) по I2C (см. heat_i2c_set() ниже).
   Запись { 0 } здесь не используется, но нужна как заглушка индекса,
   чтобы load_id_t можно было применять как индекс массива без сдвигов.

   UV/PUMP/FAN проверены на макете: их релейные модули включаются, только
   когда вход реально притянут к GND (открытый коллектор), а не когда на
   нём push-pull "1" (3.3В у этой платы, судя по всему, всё ещё достаточно
   низкий уровень относительно её внутренних 5В, чтобы слабо приоткрыть
   опторазвязку - "выключено" реально получается только когда вход
   отпущен в высокий импеданс и его подтягивает к 5В сама плата реле).
   Отсюда - открытый коллектор (GPIO_OUT_OD_2M): "1" = отпустить пин
   (высокий импеданс, реле выключено подтяжкой на плате реле), "0" =
   притянуть к GND (реле включено). Инвертированный active_high ниже даёт
   ровно такую запись (on=1 -> пишем 0, on=0 -> пишем 1).             */
static const load_desc_t s_loads[LOAD_COUNT] = {
    { 0,      0,  LOAD_ACTIVE_HIGH,  GPIO_OUT_PP_2M, "HEAT"  },   /* ИК-нагрев - теперь через I2C, см. heat_i2c_set() */
    { GPIOB,  8, !LOAD_ACTIVE_HIGH,  GPIO_OUT_OD_2M, "UV"    },   /* УФ-лента       - открытый коллектор */
    { GPIOB, 10, !LOAD_ACTIVE_HIGH,  GPIO_OUT_OD_2M, "PUMP"  },   /* насос          - открытый коллектор */
    { GPIOB, 11, !LOAD_ACTIVE_HIGH,  GPIO_OUT_OD_2M, "FAN"   },   /* вентилятор     - открытый коллектор */
    { GPIOB,  1,  LOAD_ACTIVE_HIGH,  GPIO_OUT_PP_2M, "STEAM" },   /* парогенератор  */
};

static uint8_t s_load_state[LOAD_COUNT];

/* ------------------------------------------------------------------ */
/*  Реле ИК-нагрева - плата на STM32F030, управление по I2C            */
/* ------------------------------------------------------------------ */
/* Адрес по факту распайки платы - "код 09" со слов заказчика, не
   подтверждён сканером на живой шине. Проверить: I2CSCAN должен
   показать 0x09 в списке (или другой адрес, если ошиблись), либо
   консольная команда HEAT_ID (см. cli.c) должна опознать модуль. */
#define HEAT_I2C_ADDR 0x09u

/* Протокол платы - НЕ угадан: это МК-модули реле/силовых ключей
   производства iarduino.ru (серия "Flash"), протокол взят из их
   официальной Arduino-библиотеки iarduino_I2C_Relay v1.1.7
   (функции digitalWrite()/_writeBytes()/_readBytes() в
   iarduino_I2C_Relay.cpp). Одна и та же
   прошивка (и протокол) стоит и на модуле эл.-мех. реле на 2 канала
   (rele-2ch-i2c, REG_MODEL=0x0A), и на модуле твердотельных реле на
   4 канала (solid-rele-4ch-i2c, REG_MODEL=0x0B) - какой конкретно это
   модуль, значения не имеет, протокол управления каналом одинаковый.

   Каждая транзакция - это [регистр][байт данных] одним I2C-пакетом
   (адрес -> регистр -> данные -> STOP), как EEPROM.
   REG_REL_DIGITAL_ONE (0x13): старший полубайт байта данных
   устанавливает бит канала в внутреннем регистре состояния, младший -
   сбрасывает; бит канала N (1..4) = N-1. Отсюда: ON = 0x10<<(N-1),
   OFF = 0x01<<(N-1). REG_MODEL (0x04): 4 байта начиная с него -
   MODEL, VERSION, ADDRESS, CHIP_ID (0x3C у всех модулей "Flash") -
   этим опознаётся плата в HEAT_ID.

   HEAT_CHANNEL - на какой физический канал платы заведено реле
   обогрева. Поставил 1 (первый канал) - ПРОВЕРИТЬ по факту расключения
   и поправить при необходимости.                                       */
#define HEAT_REG_MODEL        0x04u
#define HEAT_REG_DIGITAL_ONE  0x13u
#define HEAT_CHANNEL          1u                                   /* 1..4 - проверить по месту */
#define HEAT_CMD_ON           (uint8_t)(0x10u << (HEAT_CHANNEL - 1u))
#define HEAT_CMD_OFF          (uint8_t)(0x01u << (HEAT_CHANNEL - 1u))

static uint8_t s_heat_state;

static void heat_i2c_set(int on)
{
    uint8_t buf[2] = { HEAT_REG_DIGITAL_ONE, on ? HEAT_CMD_ON : HEAT_CMD_OFF };

    s_heat_state = on ? 1 : 0;
    /* Результат сознательно не проверяем здесь: если плата пропала с
       шины, i2c_write() просто вернёт 0, а факт включения/выключения
       всё равно виден только физически на самой плате. Восстановление
       зависшей шины после переподключения - i2c_recover_if_stuck(),
       вызывается периодически из главного цикла. */
    (void)i2c_write(HEAT_I2C_ADDR, buf, sizeof buf);
}

/* Читает MODEL/VERSION/ADDRESS/CHIP_ID платы реле обогрева - позволяет
   убедиться, что по адресу HEAT_I2C_ADDR действительно модуль iarduino,
   а не что-то другое. out должен указывать на массив из 4 байт. */
int heat_identify(uint8_t out[4])
{
    return i2c_read_reg(HEAT_I2C_ADDR, HEAT_REG_MODEL, out, 4);
}

/* ------------------------------------------------------------------ */
/*  Кнопки                                                             */
/* ------------------------------------------------------------------ */
static const uint8_t s_btn_pin[BTN_COUNT] = { 12, 13, 14, 15 };   /* GPIOB */
#define BTN_PORT        GPIOB
#define BTN_DEBOUNCE_MS 25u

static uint8_t  s_btn_stable;      /* подтверждённое состояние, бит на кнопку */
static uint8_t  s_btn_last;        /* последнее прочитанное                   */
static uint32_t s_btn_changed_ms;

/* ------------------------------------------------------------------ */
void gpio_mode(GPIO_TypeDef *port, uint32_t pin, uint32_t cnf_mode)
{
    volatile uint32_t *cr = (pin < 8) ? &port->CRL : &port->CRH;
    uint32_t shift = (pin & 7u) * 4u;

    *cr = (*cr & ~(0xFu << shift)) | ((cnf_mode & 0xFu) << shift);
}

void board_init(void)
{
    uint32_t i;

    RCC->APB2ENR |= RCC_APB2ENR_IOPAEN | RCC_APB2ENR_IOPBEN
                  | RCC_APB2ENR_IOPCEN | RCC_APB2ENR_AFIOEN;

    /* Светодиод платы PC13 (активный "0"), гасим. */
    gpio_set(GPIOC, 13);
    gpio_mode(GPIOC, 13, GPIO_OUT_PP_2M);

    /* Нагрузки: сначала выставляем неактивный уровень, потом включаем выход,
       иначе на мгновение можно щёлкнуть реле. LOAD_HEAT здесь пропускаем -
       у неё больше нет GPIO, она на I2C (см. heat_i2c_set()); шина I2C1
       ещё не поднята на этом этапе (i2c_init() в main() позже), поэтому
       состояние реле обогрева на старте не трогаем - как встанет, так и
       останется, пока пользователь явно не пришлёт HEAT_ON/HEAT_OFF.    */
    for (i = 0; i < LOAD_COUNT; i++) {
        s_load_state[i] = 0;
        if ((load_id_t)i == LOAD_HEAT) {
            continue;
        }
        gpio_write(s_loads[i].port, s_loads[i].pin, s_loads[i].active_high ? 0 : 1);
        gpio_mode(s_loads[i].port, s_loads[i].pin, s_loads[i].gpio_mode);
    }

    /* Кнопки: вход с подтяжкой к питанию (нажата = 0). */
    for (i = 0; i < BTN_COUNT; i++) {
        gpio_mode(BTN_PORT, s_btn_pin[i], GPIO_IN_PUPD);
        gpio_set(BTN_PORT, s_btn_pin[i]);      /* ODR=1 -> pull-up */
    }
    s_btn_stable = s_btn_last = 0;
    s_btn_changed_ms = millis();
}

/* ------------------------------------------------------------------ */
void load_set(load_id_t id, int on)
{
    if (id >= LOAD_COUNT) {
        return;
    }
    if (id == LOAD_HEAT) {
        heat_i2c_set(on);
        return;
    }
    s_load_state[id] = on ? 1 : 0;
    gpio_write(s_loads[id].port, s_loads[id].pin,
               s_loads[id].active_high ? (on ? 1 : 0) : (on ? 0 : 1));
}

int load_get(load_id_t id)
{
    if (id == LOAD_HEAT) {
        return s_heat_state;
    }
    return (id < LOAD_COUNT) ? s_load_state[id] : 0;
}

void load_toggle(load_id_t id)
{
    load_set(id, !load_get(id));
}

void load_all_off(void)
{
    uint32_t i;
    for (i = 0; i < LOAD_COUNT; i++) {
        load_set((load_id_t)i, 0);
    }
}

const char *load_name(load_id_t id)
{
    return (id < LOAD_COUNT) ? s_loads[id].name : "?";
}

/* ------------------------------------------------------------------ */
int button_state(btn_id_t id)
{
    return (id < BTN_COUNT) ? ((s_btn_stable >> id) & 1u) : 0;
}

/* Антидребезг "по тишине": состояние принимается, если не менялось
   BTN_DEBOUNCE_MS. Возвращает маску кнопок, нажатых с прошлого вызова. */
uint32_t buttons_poll(void)
{
    uint32_t i, raw = 0, pressed;

    for (i = 0; i < BTN_COUNT; i++) {
        if (!gpio_read(BTN_PORT, s_btn_pin[i])) {   /* 0 = нажата */
            raw |= 1u << i;
        }
    }

    if (raw != s_btn_last) {
        s_btn_last = (uint8_t)raw;
        s_btn_changed_ms = millis();
        return 0;
    }
    if ((uint32_t)(millis() - s_btn_changed_ms) < BTN_DEBOUNCE_MS) {
        return 0;
    }

    pressed = raw & ~(uint32_t)s_btn_stable;   /* фронт "отпущена -> нажата" */
    s_btn_stable = (uint8_t)raw;
    return pressed;
}

/* ------------------------------------------------------------------ */
static uint8_t s_led_manual;      /* светодиодом распоряжается пользователь */

void led_set(int on)
{
    s_led_manual = 1;
    gpio_write(GPIOC, 13, on ? 0 : 1);         /* активный "0" */
}

void led_toggle(void)
{
    GPIOC->ODR ^= (1u << 13);
}

void led_heartbeat(void)
{
    if (!s_led_manual) {
        led_toggle();
    }
}
