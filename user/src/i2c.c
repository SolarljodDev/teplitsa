#include "i2c.h"
#include "board.h"
#include "sysclk.h"

#define I2C_TIMEOUT_US 2000u

/* Сколько подряд неудачных i2c_write()/i2c_read() (NACK или тайм-аут)
   считать признаком зависшего обмена и без вопросов гонять аппаратное
   восстановление шины, даже если BUSY при этом чист. Один-два NACK -
   это нормально (устройство реально отключено), а вот когда ошибка не
   проходит несколько раз подряд - обычно живой перезапуск платы это
   лечит, значит дело не в отсутствующем устройстве, а в зависшем обмене
   (у ведомого сбилась внутренняя логика, но SDA он при этом не держит -
   BUSY поэтому не взводится, и i2c_recover_if_stuck() раньше это пропускала). */
#define I2C_FAIL_STREAK_LIMIT 3u

static volatile uint32_t s_fail_streak;

/* Ожидание установки/сброса флага с тайм-аутом: 0 - дождались, 1 - тайм-аут. */
static int wait_flag(volatile uint32_t *reg, uint32_t mask, int want_set)
{
    uint32_t guard = I2C_TIMEOUT_US;

    while (guard--) {
        int is_set = (*reg & mask) ? 1 : 0;
        if (is_set == want_set) {
            return 0;
        }
        delay_us(1);
    }
    return 1;
}

/* Если ведомый завис и держит SDA - вытолкать его девятью тактами SCL. */
static void i2c_bus_recover(void)
{
    uint32_t i;

    gpio_set(GPIOB, 6);
    gpio_set(GPIOB, 7);
    gpio_mode(GPIOB, 6, GPIO_OUT_OD_2M);
    gpio_mode(GPIOB, 7, GPIO_OUT_OD_2M);

    for (i = 0; i < 9u && !gpio_read(GPIOB, 7); i++) {
        gpio_clr(GPIOB, 6);
        delay_us(5);
        gpio_set(GPIOB, 6);
        delay_us(5);
    }

    /* Ручное условие STOP. */
    gpio_clr(GPIOB, 7);
    delay_us(5);
    gpio_set(GPIOB, 6);
    delay_us(5);
    gpio_set(GPIOB, 7);
    delay_us(5);
}

/* Настройка самого блока I2C1 (без GPIO) - общая часть для первого
   запуска и для восстановления после зависания шины. */
static void i2c_periph_config(void)
{
    uint32_t pclk1 = SystemCoreClock / 2u;          /* APB1 = SYSCLK/2 */
    uint32_t pclk1_mhz = pclk1 / 1000000u;

    /* Полный сброс блока - лечит зависание после аварийной остановки. */
    RCC->APB1RSTR |=  RCC_APB1RSTR_I2C1RST;
    RCC->APB1RSTR &= ~RCC_APB1RSTR_I2C1RST;

    I2C1->CR1   = 0;
    I2C1->CR2   = pclk1_mhz;                        /* частота APB1 в МГц   */
    I2C1->CCR   = pclk1 / (2u * 100000u);           /* Sm, 100 кГц          */
    I2C1->TRISE = pclk1_mhz + 1u;                   /* макс. фронт 1000 нс  */
    I2C1->CR1   = I2C_CR1_PE;
}

void i2c_init(void)
{
    RCC->APB2ENR |= RCC_APB2ENR_IOPBEN;
    RCC->APB1ENR |= RCC_APB1ENR_I2C1EN;

    i2c_bus_recover();

    gpio_mode(GPIOB, 6, GPIO_AF_OD_50M);            /* SCL */
    gpio_mode(GPIOB, 7, GPIO_AF_OD_50M);            /* SDA */

    i2c_periph_config();
}

void i2c_recover_if_stuck(void)
{
    /* Первый признак - BUSY: на исправной шине он снят к моменту возврата
       из любой i2c_* функции (там есть wait_flag(...BUSY, 0) на успешном
       пути). Если он всё равно взведён - предыдущая транзакция сорвалась
       (ведомый держит SDA) и STOP из аварийной ветки не прошёл.

       Второй признак - серия неудач подряд (I2C_FAIL_STREAK_LIMIT): у
       ведомого может сбиться внутренняя логика обмена так, что SDA он
       не держит (BUSY чист), но ACK не даёт до полного сброса своей
       стороны - именно так вело себя реле обогрева: сама шина в порядке,
       но обмен с конкретным устройством не восстанавливался без
       перезагрузки платы. Физический сброс шины (9 тактов SCL + условие
       STOP) лечит и это - его же выполняет i2c_init() при каждой
       перезагрузке, здесь просто делаем то же самое без перезагрузки. */
    if (!(I2C1->SR2 & I2C_SR2_BUSY) && s_fail_streak < I2C_FAIL_STREAK_LIMIT) {
        return;
    }
    s_fail_streak = 0u;

    i2c_bus_recover();

    /* i2c_bus_recover() бит-банговским кодом сажает SCL/SDA на обычный
       OD-выход - без переключения обратно на AF I2C1 после реинициализации
       работать не будет (ровно как и в i2c_init() ниже). */
    gpio_mode(GPIOB, 6, GPIO_AF_OD_50M);
    gpio_mode(GPIOB, 7, GPIO_AF_OD_50M);

    i2c_periph_config();
}

int i2c_probe(uint8_t addr7)
{
    int acked = 0;

    if (I2C1->SR2 & I2C_SR2_BUSY) {
        return 0;
    }

    I2C1->CR1 |= I2C_CR1_START;
    if (wait_flag(&I2C1->SR1, I2C_SR1_SB, 1)) {
        I2C1->CR1 |= I2C_CR1_STOP;
        return 0;
    }

    I2C1->DR = (uint8_t)(addr7 << 1);               /* адрес + запись */

    /* Ждём либо ADDR (ACK), либо AF (NACK). */
    {
        uint32_t guard = I2C_TIMEOUT_US;
        while (guard--) {
            uint32_t sr1 = I2C1->SR1;
            if (sr1 & I2C_SR1_ADDR) {
                (void)I2C1->SR1;
                (void)I2C1->SR2;                    /* чтение SR1+SR2 снимает ADDR */
                acked = 1;
                break;
            }
            if (sr1 & I2C_SR1_AF) {
                I2C1->SR1 = (uint32_t)~I2C_SR1_AF;
                break;
            }
            delay_us(1);
        }
    }

    I2C1->CR1 |= I2C_CR1_STOP;
    (void)wait_flag(&I2C1->SR2, I2C_SR2_BUSY, 0);
    return acked;
}

static int i2c_write_impl(uint8_t addr7, const uint8_t *data, uint32_t len)
{
    uint32_t i;

    if (I2C1->SR2 & I2C_SR2_BUSY) {
        return 0;
    }

    I2C1->CR1 |= I2C_CR1_START;
    if (wait_flag(&I2C1->SR1, I2C_SR1_SB, 1)) {
        I2C1->CR1 |= I2C_CR1_STOP;
        return 0;
    }

    I2C1->DR = (uint8_t)(addr7 << 1);               /* адрес + запись */
    if (wait_flag(&I2C1->SR1, I2C_SR1_ADDR, 1)) {
        I2C1->CR1 |= I2C_CR1_STOP;
        return 0;
    }
    (void)I2C1->SR1;
    (void)I2C1->SR2;                                /* снять ADDR */

    for (i = 0; i < len; i++) {
        if (wait_flag(&I2C1->SR1, I2C_SR1_TXE, 1)) {
            I2C1->CR1 |= I2C_CR1_STOP;
            return 0;
        }
        I2C1->DR = data[i];
    }
    if (wait_flag(&I2C1->SR1, I2C_SR1_BTF, 1)) {
        I2C1->CR1 |= I2C_CR1_STOP;
        return 0;
    }

    I2C1->CR1 |= I2C_CR1_STOP;
    (void)wait_flag(&I2C1->SR2, I2C_SR2_BUSY, 0);
    return 1;
}

static int i2c_read_impl(uint8_t addr7, uint8_t *data, uint32_t len)
{
    uint32_t i;

    if (len == 0 || (I2C1->SR2 & I2C_SR2_BUSY)) {
        return 0;
    }

    I2C1->CR1 |= I2C_CR1_ACK;
    I2C1->CR1 |= I2C_CR1_START;
    if (wait_flag(&I2C1->SR1, I2C_SR1_SB, 1)) {
        I2C1->CR1 |= I2C_CR1_STOP;
        return 0;
    }

    I2C1->DR = (uint8_t)((addr7 << 1) | 1u);        /* адрес + чтение */
    if (wait_flag(&I2C1->SR1, I2C_SR1_ADDR, 1)) {
        I2C1->CR1 |= I2C_CR1_STOP;
        return 0;
    }

    if (len == 1u) {
        I2C1->CR1 &= ~I2C_CR1_ACK;                  /* NACK на единственный байт */
        (void)I2C1->SR1;
        (void)I2C1->SR2;                            /* снять ADDR - после сброса ACK */
        I2C1->CR1 |= I2C_CR1_STOP;
    } else {
        (void)I2C1->SR1;
        (void)I2C1->SR2;
    }

    for (i = 0; i < len; i++) {
        if (i + 2u == len) {
            I2C1->CR1 &= ~I2C_CR1_ACK;               /* NACK на предпоследнем байте */
        }
        if (i + 1u == len && len > 1u) {
            I2C1->CR1 |= I2C_CR1_STOP;
        }
        if (wait_flag(&I2C1->SR1, I2C_SR1_RXNE, 1)) {
            I2C1->CR1 |= I2C_CR1_STOP;
            return 0;
        }
        data[i] = (uint8_t)I2C1->DR;
    }

    (void)wait_flag(&I2C1->SR2, I2C_SR2_BUSY, 0);
    return 1;
}

/* Публичные обёртки: считают подряд идущие неудачи, чтобы
   i2c_recover_if_stuck() могла заметить зависший обмен даже когда BUSY
   не взведён (см. I2C_FAIL_STREAK_LIMIT выше). i2c_probe()/i2c_scan() в
   счётчик намеренно не попадают - ожидаемые NACK при переборе адресов
   не должны выглядеть как поломка шины. */
int i2c_write(uint8_t addr7, const uint8_t *data, uint32_t len)
{
    int ok = i2c_write_impl(addr7, data, len);
    s_fail_streak = ok ? 0u : (s_fail_streak + 1u);
    return ok;
}

int i2c_read(uint8_t addr7, uint8_t *data, uint32_t len)
{
    int ok = i2c_read_impl(addr7, data, len);
    s_fail_streak = ok ? 0u : (s_fail_streak + 1u);
    return ok;
}

int i2c_read_reg(uint8_t addr7, uint8_t reg, uint8_t *data, uint32_t len)
{
    if (!i2c_write(addr7, &reg, 1)) {
        return 0;
    }
    return i2c_read(addr7, data, len);
}

uint32_t i2c_scan(uint8_t *found, uint32_t max)
{
    uint32_t addr, n = 0;

    for (addr = 0x08u; addr <= 0x77u; addr++) {     /* служебные адреса пропускаем */
        if (i2c_probe((uint8_t)addr)) {
            if (found && n < max) {
                found[n] = (uint8_t)addr;
            }
            n++;
        }
    }
    return n;
}
