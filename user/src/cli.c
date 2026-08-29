#include "cli.h"
#include "board.h"
#include "console.h"
#include "i2c.h"
#include "tft.h"
#include "ui.h"
#include "sensors.h"
#include "sysclk.h"

#define LINE_MAX 48

typedef void (*cmd_fn)(int arg);

typedef struct {
    const char *name;
    cmd_fn      fn;
    int         arg;
    const char *help;      /* 0 - не показывать в HELP (псевдоним) */
} cmd_t;

static char     s_line[LINE_MAX];
static uint32_t s_len;

/* ------------------------------------------------------------------ */
/*  Мелкая работа со строками (без string.h)                           */
/* ------------------------------------------------------------------ */
static char upper(char c)
{
    return (c >= 'a' && c <= 'z') ? (char)(c - 'a' + 'A') : c;
}

static int str_eq_ci(const char *a, const char *b)
{
    while (*a && *b) {
        if (upper(*a) != upper(*b)) {
            return 0;
        }
        a++;
        b++;
    }
    return *a == *b;
}

/* true, если a начинается с prefix (без учёта регистра). */
static int str_starts_ci(const char *a, const char *prefix)
{
    while (*prefix) {
        if (upper(*a) != upper(*prefix)) {
            return 0;
        }
        a++;
        prefix++;
    }
    return 1;
}

static int hex_nibble(char c)
{
    if (c >= '0' && c <= '9') {
        return c - '0';
    }
    c = upper(c);
    return (c >= 'A' && c <= 'F') ? (c - 'A' + 10) : -1;
}

/* Пропускает пробелы и разбирает один байт в hex (1-2 цифры).
   Возвращает указатель за байтом или 0, если байта там нет. */
static const char *parse_hex_byte(const char *s, uint8_t *out)
{
    int hi, lo;

    while (*s == ' ') {
        s++;
    }
    hi = hex_nibble(*s);
    if (hi < 0) {
        return 0;
    }
    s++;
    lo = hex_nibble(*s);
    if (lo >= 0) {
        *out = (uint8_t)((hi << 4) | lo);
        s++;
    } else {
        *out = (uint8_t)hi;
    }
    return s;
}

/* ------------------------------------------------------------------ */
/*  Обработчики                                                        */
/* ------------------------------------------------------------------ */
/* arg = (нагрузка << 1) | состояние */
static void cmd_load(int arg)
{
    load_id_t id = (load_id_t)(arg >> 1);
    int       on = arg & 1;

    load_set(id, on);
    con_printf("OK %s=%s\n", load_name(id), on ? "ON" : "OFF");
}

static void cmd_all_off(int arg)
{
    (void)arg;
    load_all_off();
    con_printf("OK ALL OFF\n");
}

static void cmd_led(int arg)
{
    led_set(arg);
    con_printf("OK LED=%s\n", arg ? "ON" : "OFF");
}

static void cmd_backlight(int arg)
{
    tft_backlight(arg);
    con_printf("OK BL=%s\n", arg ? "ON" : "OFF");
}

static void cmd_help(int arg)
{
    (void)arg;
    cli_help();
}

static void cmd_status(int arg)
{
    (void)arg;
    cli_status();
}

static void cmd_scan(int arg)
{
    (void)arg;
    cli_i2c_scan();
}

/* Сырой обмен по I2C для подбора протокола незнакомого ведомого (например,
   платы реле на STM32F030 - стандартного протокола для таких плат нет,
   каждая прошита по-своему). Аргументы - строка hex-байтов, разбирается
   вручную в execute(), т.к. остальные команды параметров не принимают.
   Пример: I2CW 09 01   - на адрес 0x09 послать байт 0x01.               */
static void cmd_i2c_write(const char *args)
{
    uint8_t     addr, data[8];
    uint32_t    n = 0;
    const char *p = parse_hex_byte(args, &addr);

    if (!p) {
        con_printf("ERR usage: I2CW <addr_hex> <byte_hex> [byte_hex ...]\n");
        return;
    }
    while (n < (uint32_t)(sizeof data) && (p = parse_hex_byte(p, &data[n])) != 0) {
        n++;
    }
    if (n == 0) {
        con_printf("ERR usage: I2CW <addr_hex> <byte_hex> [byte_hex ...]\n");
        return;
    }

    if (i2c_write(addr, data, n)) {
        con_printf("OK I2C 0x%02X ACK, wrote %u byte(s)\n", (uint32_t)addr, n);
    } else {
        con_printf("ERR I2C 0x%02X NACK/timeout\n", (uint32_t)addr);
    }
}

/* Пример: I2CR 09 2   - с адреса 0x09 прочитать 2 байта. */
static void cmd_i2c_read(const char *args)
{
    uint8_t     addr, cnt8, buf[8];
    uint32_t    cnt, i;
    const char *p = parse_hex_byte(args, &addr);

    if (p) {
        p = parse_hex_byte(p, &cnt8);
    }
    if (!p) {
        con_printf("ERR usage: I2CR <addr_hex> <count_hex>\n");
        return;
    }
    cnt = cnt8;
    if (cnt == 0 || cnt > (uint32_t)(sizeof buf)) {
        con_printf("ERR count must be 1..%u\n", (uint32_t)(sizeof buf));
        return;
    }

    if (i2c_read(addr, buf, cnt)) {
        con_printf("OK I2C 0x%02X read:", (uint32_t)addr);
        for (i = 0; i < cnt; i++) {
            con_printf(" %02X", (uint32_t)buf[i]);
        }
        con_printf("\n");
    } else {
        con_printf("ERR I2C 0x%02X NACK/timeout\n", (uint32_t)addr);
    }
}

/* Опознаёт плату реле обогрева по протоколу iarduino (см. HEAT_I2C_ADDR
   и комментарий в board.c) - читает MODEL/VERSION/ADDRESS/CHIP_ID и
   сверяет с известными идентификаторами моделей "Flash". */
static void cmd_heat_id(int arg)
{
    uint8_t reg[4];

    (void)arg;
    if (!heat_identify(reg)) {
        con_printf("ERR heater relay not responding on I2C\n");
        return;
    }
    con_printf("OK MODEL=0x%02X VERSION=0x%02X ADDRESS=0x%02X CHIP_ID=0x%02X\n",
               (uint32_t)reg[0], (uint32_t)reg[1], (uint32_t)reg[2], (uint32_t)reg[3]);
    if (reg[3] != 0x3C) {
        con_printf("  WARN CHIP_ID != 0x3C (iarduino \"Flash\" series) - "
                   "this may not be an iarduino module, protocol may not match!\n");
        return;
    }
    switch (reg[0]) {
    case 0x0A: con_printf("  2-channel electromechanical relay (rele-2ch-i2c)\n"); break;
    case 0x0B: con_printf("  4-channel solid-state relay (solid-rele-4ch-i2c)\n"); break;
    case 0x0C: con_printf("  4N power-key, current sense\n"); break;
    case 0x0D: con_printf("  4P power-key, current sense\n"); break;
    case 0x0E: con_printf("  4N power-key, 10A\n"); break;
    case 0x0F: con_printf("  4P power-key, 10A\n"); break;
    default:   con_printf("  unrecognized MODEL for this firmware\n"); break;
    }
}

static void cmd_aht(int arg)
{
    aht_data_t   d;
    aht_status_t st;

    (void)arg;
    st = aht20_read(&d);

    /* Датчик отдаёт новые данные не чаще раза в секунду - показываем прошлые. */
    if (st == AHT_ERR_TOO_SOON && aht20_last(&d)) {
        con_printf("OK AHT T=%d.%u C  RH=%d.%u %% (cached)\n",
                    d.temp_x10 / 10, (uint32_t)(d.temp_x10 < 0 ? -d.temp_x10 : d.temp_x10) % 10u,
                    d.hum_x10 / 10, (uint32_t)d.hum_x10 % 10u);
        return;
    }
    if (st == AHT_OK) {
        ui_set_aht(&d, st);
        con_printf("OK AHT T=%d.%u C  RH=%d.%u %%\n",
                    d.temp_x10 / 10, (uint32_t)(d.temp_x10 < 0 ? -d.temp_x10 : d.temp_x10) % 10u,
                    d.hum_x10 / 10, (uint32_t)d.hum_x10 % 10u);
    } else {
        con_printf("ERR AHT %s\n", aht20_status_str(st));
    }
}

static void cmd_soil(int arg)
{
    uint16_t r1 = soil_raw(SOIL1_ADC_CH);
    uint16_t r2 = soil_raw(SOIL2_ADC_CH);

    (void)arg;
    con_printf("OK SOIL1 raw=%u (%u%%)  SOIL2 raw=%u (%u%%)\n",
                (uint32_t)r1, (uint32_t)soil_percent(r1),
                (uint32_t)r2, (uint32_t)soil_percent(r2));
}

static void cmd_tft_test(int arg)
{
    (void)arg;
    ui_init();
    con_printf("OK TFT redrawn (%ux%u)\n", (uint32_t)TFT_W, (uint32_t)TFT_H);
}

static void cmd_uptime(int arg)
{
    uint32_t up = millis() / 1000u;

    (void)arg;
    con_printf("OK UPTIME %02u:%02u:%02u  CORE %u Hz\n",
                up / 3600u, (up / 60u) % 60u, up % 60u, SystemCoreClock);
}

static void cmd_reboot(int arg)
{
    (void)arg;
    con_printf("OK REBOOT\n");
    delay_ms(20);
    NVIC_SystemReset();
}

/* ------------------------------------------------------------------ */
static const cmd_t s_cmds[] = {
    { "HEAT_ON",   cmd_load, (LOAD_HEAT  << 1) | 1, "IR heater ON       (I2C relay, iarduino proto)" },
    { "HEAT_OFF",  cmd_load, (LOAD_HEAT  << 1) | 0, "IR heater OFF"            },
    { "HEAT_ID",   cmd_heat_id,   0, "identify heater relay board (I2C)" },
    { "UV_ON",     cmd_load, (LOAD_UV    << 1) | 1, "UV strip ON        (PB8)"  },
    { "UV_OFF",    cmd_load, (LOAD_UV    << 1) | 0, "UV strip OFF"             },
    { "PUMP_ON",   cmd_load, (LOAD_PUMP  << 1) | 1, "Water pump ON      (PB10)" },
    { "PUMP_OFF",  cmd_load, (LOAD_PUMP  << 1) | 0, "Water pump OFF"                },
    { "FAN_ON",    cmd_load, (LOAD_FAN   << 1) | 1, "Fan ON             (PB11)" },
    { "FAN_OFF",   cmd_load, (LOAD_FAN   << 1) | 0, "Fan OFF"           },
    { "STEAM_ON",  cmd_load, (LOAD_STEAM << 1) | 1, "Steam gen ON       (PB1)"  },
    { "STEAM_OFF", cmd_load, (LOAD_STEAM << 1) | 0, "Steam gen OFF"        },
    { "LAMP_ON",   cmd_load, (LOAD_UV    << 1) | 1, 0 },   /* alias of UV_ON */
    { "LAMP_OFF",  cmd_load, (LOAD_UV    << 1) | 0, 0 },
    { "ALL_OFF",   cmd_all_off,   0, "all loads OFF"       },
    { "LED_ON",    cmd_led,       1, "board LED ON       (PC13)"   },
    { "LED_OFF",   cmd_led,       0, "board LED OFF"         },
    { "BL_ON",     cmd_backlight, 1, "TFT backlight ON   (PB0)"  },
    { "BL_OFF",    cmd_backlight, 0, "TFT backlight OFF"       },
    { "STATUS",    cmd_status,    0, "full peripheral status"     },
    { "I2CSCAN",   cmd_scan,      0, "scan I2C1 bus      (PB6/PB7)"   },
    { "AHT",       cmd_aht,       0, "read AHT20 once    (I2C 0x38)" },
    { "SOIL",      cmd_soil,      0, "read soil ADC      (PA0/PA1)"      },
    { "TFT_TEST",  cmd_tft_test,  0, "redraw TFT test page" },
    { "UPTIME",    cmd_uptime,    0, "uptime and core clock"  },
    { "REBOOT",    cmd_reboot,    0, "software reset"            },
    { "HELP",      cmd_help,      0, "this list"                  },
    { "?",         cmd_help,      0, 0 },
};

#define CMD_COUNT (sizeof s_cmds / sizeof s_cmds[0])

void cli_banner(void)
{
    con_printf("\n");
    con_printf("=====================================\n");
    con_printf(" TEPLITSA v2.0  |  STM32F103/AT32F103\n");
    con_printf(" core %u MHz, CMSIS only\n", SystemCoreClock / 1000000u);
    con_printf("=====================================\n");
    con_printf("Type HELP for the command list\n");
}

void cli_help(void)
{
    uint32_t i;

    con_printf("\n--- Commands ---\n");
    for (i = 0; i < CMD_COUNT; i++) {
        if (s_cmds[i].help) {
            con_printf("  %-10s %s\n", s_cmds[i].name, s_cmds[i].help);
        }
    }
    con_printf("  %-10s %s\n", "I2CW", "raw write: I2CW <addr_hex> <byte_hex...>");
    con_printf("  %-10s %s\n", "I2CR", "raw read:  I2CR <addr_hex> <count_hex>");
    con_printf("  (LAMP_ON / LAMP_OFF = alias for UV_ON / UV_OFF)\n\n");
}

void cli_status(void)
{
    uint32_t i;

    con_printf("\n--- Loads ---\n");
    for (i = 0; i < LOAD_COUNT; i++) {
        con_printf("  %-6s %s\n", load_name((load_id_t)i),
                    load_get((load_id_t)i) ? "ON" : "OFF");
    }

    con_printf("--- Buttons ---\n  ");
    for (i = 0; i < BTN_COUNT; i++) {
        con_printf("BTN%u=%u ", i + 1u, (uint32_t)button_state((btn_id_t)i));
    }
    con_printf("\n");

    cmd_soil(0);
    cmd_aht(0);
    cmd_uptime(0);
    con_printf("\n");
}

void cli_i2c_scan(void)
{
    uint8_t  found[16];
    uint32_t n, i;

    con_printf("\nI2C1 scan (PB6=SCL, PB7=SDA)...\n");
    n = i2c_scan(found, sizeof found);
    ui_set_i2c(n, found);

    if (n == 0) {
        con_printf("  no devices found\n\n");
        return;
    }
    for (i = 0; i < n && i < sizeof found; i++) {
        con_printf("  0x%02X\n", (uint32_t)found[i]);
    }
    con_printf("  total: %u\n\n", n);
}

/* ------------------------------------------------------------------ */
static void execute(const char *line)
{
    uint32_t i;

    if (!*line) {
        return;
    }
    if (str_starts_ci(line, "I2CW ")) {
        cmd_i2c_write(line + 5);
        return;
    }
    if (str_starts_ci(line, "I2CR ")) {
        cmd_i2c_read(line + 5);
        return;
    }
    for (i = 0; i < CMD_COUNT; i++) {
        if (str_eq_ci(line, s_cmds[i].name)) {
            s_cmds[i].fn(s_cmds[i].arg);
            return;
        }
    }
    con_printf("ERR unknown command: %s (type HELP)\n", line);
}

void cli_init(void)
{
    s_len = 0;
    cli_banner();
    con_printf("> ");
}

void cli_poll(void)
{
    int c;

    while ((c = con_getc()) >= 0) {
        if (c == '\r' || c == '\n') {
            con_printf("\n");
            s_line[s_len] = 0;
            execute(s_line);
            s_len = 0;
            con_printf("> ");
        } else if (c == 8 || c == 127) {          /* Backspace */
            if (s_len) {
                s_len--;
                con_puts("\b \b");
            }
        } else if (c >= ' ' && c < 127 && s_len < LINE_MAX - 1u) {
            s_line[s_len++] = (char)c;
            con_putc((char)c);                   /* эхо для терминала */
        }
    }
}
