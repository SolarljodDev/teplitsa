#include "sensors.h"
#include "board.h"
#include "sysclk.h"
#include "i2c.h"

/* ==================================================================== */
/*  Влажность почвы: ADC1, каналы 0 и 1 (PA0, PA1)                      */
/* ==================================================================== */
void sensors_init(void)
{
    RCC->APB2ENR |= RCC_APB2ENR_IOPAEN | RCC_APB2ENR_ADC1EN;

    gpio_mode(GPIOA, 0, GPIO_IN_ANALOG);
    gpio_mode(GPIOA, 1, GPIO_IN_ANALOG);

    /* Максимальное время выборки (239.5 такта) - датчики почвы
       высокоомные, коротким окном не успеет зарядиться Csample. */
    ADC1->SMPR2 = (7u << (3u * SOIL1_ADC_CH)) | (7u << (3u * SOIL2_ADC_CH));
    ADC1->SQR1  = 0;                      /* одна конверсия в цепочке */
    ADC1->CR1   = 0;
    ADC1->CR2   = ADC_CR2_ADON;           /* выход из power-down      */
    delay_us(10);

    ADC1->CR2 |= ADC_CR2_RSTCAL;          /* сброс калибровки         */
    while (ADC1->CR2 & ADC_CR2_RSTCAL) { }
    ADC1->CR2 |= ADC_CR2_CAL;             /* калибровка               */
    while (ADC1->CR2 & ADC_CR2_CAL) { }
}

uint16_t soil_raw(uint8_t adc_ch)
{
    ADC1->SQR3 = adc_ch & 0x1Fu;
    ADC1->CR2 |= ADC_CR2_ADON;            /* запуск одиночной конверсии */

    while (!(ADC1->SR & ADC_SR_EOC)) { }
    return (uint16_t)(ADC1->DR & 0x0FFFu);
}

uint8_t soil_percent(uint16_t raw)
{
    int32_t p;

    /* У ёмкостных/резистивных датчиков код падает при увлажнении. */
    p = ((int32_t)SOIL_RAW_DRY - (int32_t)raw) * 100
        / ((int32_t)SOIL_RAW_DRY - (int32_t)SOIL_RAW_WET);

    if (p < 0)   { p = 0; }
    if (p > 100) { p = 100; }
    return (uint8_t)p;
}

/* ==================================================================== */
/*  AHT20 - температура/влажность воздуха, I2C1, адрес 0x38             */
/* ==================================================================== */
#define AHT20_STATUS_BUSY  0x80u
#define AHT20_STATUS_CALIB 0x08u

static aht_data_t s_last_ok;      /* последнее удачное измерение */

static int aht20_ensure_calibrated(void)
{
    uint8_t status;

    if (!i2c_read(AHT20_ADDR, &status, 1)) {
        return 0;
    }
    if (status & AHT20_STATUS_CALIB) {
        return 1;
    }

    {
        static const uint8_t init_cmd[3] = { 0xBE, 0x08, 0x00 };
        if (!i2c_write(AHT20_ADDR, init_cmd, sizeof init_cmd)) {
            return 0;
        }
    }
    delay_ms(10);

    if (!i2c_read(AHT20_ADDR, &status, 1)) {
        return 0;
    }
    return (status & AHT20_STATUS_CALIB) ? 1 : 0;
}

int aht20_last(aht_data_t *out)
{
    if (!s_last_ok.valid) {
        return 0;
    }
    *out = s_last_ok;
    return 1;
}

aht_status_t aht20_read(aht_data_t *out)
{
    static uint32_t s_last_ms;
    static int      s_first = 1;

    static const uint8_t trigger_cmd[3] = { 0xAC, 0x33, 0x00 };
    uint8_t  raw[6];
    uint32_t guard;
    uint32_t hum_raw, temp_raw;

    if (!s_first && (uint32_t)(millis() - s_last_ms) < 1000u) {
        return AHT_ERR_TOO_SOON;
    }
    s_first   = 0;
    s_last_ms = millis();

    if (!aht20_ensure_calibrated()) {
        return AHT_ERR_NO_ACK;
    }

    if (!i2c_write(AHT20_ADDR, trigger_cmd, sizeof trigger_cmd)) {
        return AHT_ERR_NO_ACK;
    }
    delay_ms(80);

    for (guard = 0; guard < 5u; guard++) {
        if (!i2c_read(AHT20_ADDR, raw, sizeof raw)) {
            return AHT_ERR_NO_ACK;
        }
        if (!(raw[0] & AHT20_STATUS_BUSY)) {
            break;
        }
        delay_ms(10);
    }
    if (raw[0] & AHT20_STATUS_BUSY) {
        return AHT_ERR_BUSY;
    }

    hum_raw  = ((uint32_t)raw[1] << 12) | ((uint32_t)raw[2] << 4) | (raw[3] >> 4);
    temp_raw = (((uint32_t)raw[3] & 0x0Fu) << 16) | ((uint32_t)raw[4] << 8) | raw[5];

    out->hum_x10  = (int16_t)((hum_raw * 1000u) / 1048576u);
    out->temp_x10 = (int16_t)(((int32_t)temp_raw * 2000 / 1048576) - 500);
    out->valid    = 1;

    s_last_ok = *out;
    return AHT_OK;
}

const char *aht20_status_str(aht_status_t st)
{
    switch (st) {
    case AHT_OK:              return "OK";
    case AHT_ERR_NO_ACK:      return "NO ACK";
    case AHT_ERR_NOT_CALIB:   return "NOT CALIBRATED";
    case AHT_ERR_BUSY:        return "BUSY";
    case AHT_ERR_TOO_SOON:    return "TOO SOON";
    default:                  return "?";
    }
}
