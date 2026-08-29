/**
 * sensors.h - датчики влажности почвы (ADC1) и температуры/влажности воздуха
 * AHT20 (I2C1, адрес 0x38).
 */
#ifndef SENSORS_H
#define SENSORS_H

#include <stdint.h>

/* Сырые коды ADC для калибровки датчика почвы: "в воздухе" и "в воде". */
#ifndef SOIL_RAW_DRY
#define SOIL_RAW_DRY 3200
#endif
#ifndef SOIL_RAW_WET
#define SOIL_RAW_WET 1200
#endif

#define AHT20_ADDR 0x38u

typedef enum {
    AHT_OK = 0,
    AHT_ERR_NO_ACK    = -1,   /* датчик не ответил на шине          */
    AHT_ERR_NOT_CALIB = -2,   /* бит калибровки не встал после init  */
    AHT_ERR_BUSY      = -3,   /* не снялся флаг "занят" за отведённое время */
    AHT_ERR_TOO_SOON  = -4    /* опрос чаще, чем раз в 1 с            */
} aht_status_t;

typedef struct {
    int16_t temp_x10;    /* температура, десятые доли °C */
    int16_t hum_x10;     /* влажность, десятые доли %    */
    uint8_t valid;       /* 1 - данные достоверны        */
} aht_data_t;

void         sensors_init(void);

uint16_t     soil_raw(uint8_t adc_ch);          /* 0..4095            */
uint8_t      soil_percent(uint16_t raw);        /* 0..100 %           */

aht_status_t aht20_read(aht_data_t *out);

/* Последнее удачное измерение. 1 - оно есть, 0 - датчик ещё ни разу не ответил.
   Нужно, когда опрашивать датчик рано (AHT_ERR_TOO_SOON), а показать что-то
   надо прямо сейчас. */
int          aht20_last(aht_data_t *out);
const char  *aht20_status_str(aht_status_t st);

#endif /* SENSORS_H */
