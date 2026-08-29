#include "ui.h"
#include "tft.h"
#include "board.h"
#include "sysclk.h"

/* Палитра страницы. */
#define BG        RGB(8, 12, 20)
#define PANEL     RGB(18, 26, 40)
#define FRAME     RGB(60, 90, 130)
#define HEADER    RGB(0, 70, 120)
#define LABEL     RGB(150, 170, 200)
#define VALUE     C_WHITE
#define ON_COLOR  RGB(0, 200, 80)
#define OFF_COLOR RGB(70, 70, 80)

/* Разметка (экран 320x240, альбомная ориентация). Крупный шрифт (scale=2) -
   иначе на реальном модуле мелкий текст неразличим. Нижняя полоса
   цветовых плашек (проверка RGB565) убрана - её место отдано под это
   укрупнение. */
#define TXS        2            /* масштаб текста для всей страницы   */
#define HDR_H      26
#define PAN_Y      30
#define PAN_H      130
#define L_X        4
#define L_W        150
#define R_X        166
#define R_W        150
#define ROW0       54
#define ROW_STEP   22
#define LOAD_BOX_W 60
#define LOAD_BOX_H 18
#define BTN_TOP    168           /* верх квадратиков кнопок */
#define BTN_BOX    40            /* сторона квадратика - место от убранной нижней строки */
#define BTN_TXS    3             /* цифра в квадратике крупнее общего масштаба */
#define BTN_LBL_Y  (BTN_TOP + (BTN_BOX - 7 * TXS) / 2)
#define INFO_Y     220           /* строка аптайма ушла вниз, в освободившееся место */

static aht_data_t   s_aht;
static aht_status_t s_aht_st = AHT_ERR_NO_ACK;
static uint32_t     s_i2c_count;
static uint8_t      s_i2c_first;

/* Печатает не больше max символов строки s, начиная с offset - для
   переноса длинного статуса датчика на вторую строку (см. ниже). Без
   этого пришлось бы городить printf с точностью, которую наш fmt_vformat
   не поддерживает (там нет "%.Ns"). */
static void status_chunk(int16_t x, int16_t y, const char *s, uint32_t offset,
                          uint32_t max, uint16_t fg, uint16_t bg, uint8_t scale)
{
    char     buf[8];
    uint32_t i = 0, n = 0;

    while (i < offset && s[i]) {
        i++;
    }
    while (s[i] && n < max && n < sizeof buf - 1u) {
        buf[n++] = s[i++];
    }
    buf[n] = 0;
    if (buf[0]) {
        tft_text(x, y, buf, fg, bg, scale);
    }
}

static void panel(int16_t x, int16_t y, int16_t w, int16_t h, const char *title)
{
    tft_fill_rect(x, y, w, h, PANEL);
    tft_draw_rect(x, y, w, h, FRAME);
    tft_text((int16_t)(x + 6), (int16_t)(y + 5), title, C_YELLOW, PANEL, TXS);
}

void ui_init(void)
{
    uint32_t i;

    tft_fill_screen(BG);

    /* Шапка. */
    tft_fill_rect(0, 0, TFT_W, HDR_H, HEADER);
    tft_text(6, 6, "TEPLITSA v2.0 SELF-TEST", C_WHITE, HEADER, TXS);

    panel(L_X, PAN_Y, L_W, PAN_H, "LOADS");
    panel(R_X, PAN_Y, R_W, PAN_H, "SENSORS");

    for (i = 0; i < LOAD_COUNT; i++) {
        tft_text((int16_t)(L_X + 8), (int16_t)(ROW0 + i * ROW_STEP),
                 load_name((load_id_t)i), LABEL, PANEL, TXS);
    }

    {
        /* Короткие метки - в узкой панели под крупный шрифт длинные не влезают. */
        static const char *names[] = { "T", "RH", "S1", "S2", "I2C" };
        for (i = 0; i < 5u; i++) {
            tft_text((int16_t)(R_X + 8), (int16_t)(ROW0 + i * ROW_STEP),
                     names[i], LABEL, PANEL, TXS);
        }
    }

    tft_text(L_X + 4, BTN_LBL_Y, "BTN", LABEL, BG, TXS);

    ui_update();
}

void ui_set_aht(const aht_data_t *d, aht_status_t st)
{
    s_aht_st = st;
    if (st == AHT_OK && d) {
        s_aht = *d;
    }
}

void ui_set_i2c(uint32_t count, const uint8_t *addrs)
{
    s_i2c_count  = count;
    s_i2c_first  = (count > 0 && addrs) ? addrs[0] : 0;
}

void ui_update(void)
{
    uint32_t i, up;
    uint16_t raw1, raw2;

    /* Состояние нагрузок. */
    for (i = 0; i < LOAD_COUNT; i++) {
        int      on = load_get((load_id_t)i);
        int16_t  bx = (int16_t)(L_X + 84);
        int16_t  by = (int16_t)(ROW0 + i * ROW_STEP - 3);

        tft_fill_rect(bx, by, LOAD_BOX_W, LOAD_BOX_H, on ? ON_COLOR : OFF_COLOR);
        tft_text((int16_t)(bx + (on ? 18 : 12)), (int16_t)(by + 2),
                 on ? "ON" : "OFF", C_WHITE, on ? ON_COLOR : OFF_COLOR, TXS);
    }

    /* Датчики. Обе строки (темп./влажность) чистим одним прямоугольником -
       и обычное значение, и статус ошибки могут отличаться по длине от
       предыдущего кадра, без очистки оставались бы огрызки старых цифр. */
    tft_fill_rect((int16_t)(R_X + 56), ROW0, 90, (int16_t)(2 * ROW_STEP), PANEL);
    if (s_aht_st == AHT_OK) {
        tft_printf((int16_t)(R_X + 56), ROW0, VALUE, PANEL, TXS,
                   "%3d.%uC", s_aht.temp_x10 / 10,
                   (uint32_t)(s_aht.temp_x10 < 0 ? -s_aht.temp_x10 : s_aht.temp_x10) % 10u);
        tft_printf((int16_t)(R_X + 56), (int16_t)(ROW0 + ROW_STEP), VALUE, PANEL, TXS,
                   "%3d.%u%%", s_aht.hum_x10 / 10, (uint32_t)s_aht.hum_x10 % 10u);
    } else {
        /* Статус ошибки ("NO ACK", "NOT CALIBRATED", ...) - тем же
           масштабом и на тех же местах, что и обычные показания: длинные
           не влезают в одну строку панели, зато у этих двух строк ровно
           так же есть вторая - под остаток текста. */
        const char *msg = aht20_status_str(s_aht_st);

        status_chunk((int16_t)(R_X + 56), ROW0, msg, 0, 7, C_ORANGE, PANEL, TXS);
        status_chunk((int16_t)(R_X + 56), (int16_t)(ROW0 + ROW_STEP), msg, 7, 7, C_ORANGE, PANEL, TXS);
    }

    raw1 = soil_raw(SOIL1_ADC_CH);
    raw2 = soil_raw(SOIL2_ADC_CH);
    tft_printf((int16_t)(R_X + 56), (int16_t)(ROW0 + 2 * ROW_STEP), VALUE, PANEL, TXS,
               "%3u%%", (uint32_t)soil_percent(raw1));
    tft_printf((int16_t)(R_X + 56), (int16_t)(ROW0 + 3 * ROW_STEP), VALUE, PANEL, TXS,
               "%3u%%", (uint32_t)soil_percent(raw2));

    if (s_i2c_count == 0) {
        tft_text((int16_t)(R_X + 56), (int16_t)(ROW0 + 4 * ROW_STEP), "NONE", C_GRAY, PANEL, TXS);
    } else {
        tft_printf((int16_t)(R_X + 56), (int16_t)(ROW0 + 4 * ROW_STEP), VALUE, PANEL, TXS,
                   "%u:%02X", s_i2c_count, (uint32_t)s_i2c_first);
    }

    /* Кнопки - крупные квадраты, цифра тоже крупнее общего масштаба. */
    for (i = 0; i < BTN_COUNT; i++) {
        int     down = button_state((btn_id_t)i);
        int16_t bx   = (int16_t)(L_X + 52 + i * 48);
        int16_t tx   = (int16_t)(bx + (BTN_BOX - 6 * BTN_TXS) / 2);
        int16_t ty   = (int16_t)(BTN_TOP + (BTN_BOX - 7 * BTN_TXS) / 2);

        tft_fill_rect(bx, BTN_TOP, BTN_BOX, BTN_BOX, down ? ON_COLOR : OFF_COLOR);
        tft_printf(tx, ty, C_WHITE, down ? ON_COLOR : OFF_COLOR, BTN_TXS,
                   "%u", i + 1u);
    }

    /* Время работы и частота ядра. */
    up = millis() / 1000u;
    tft_printf(4, INFO_Y, VALUE, BG, TXS, "UP %02u:%02u:%02u %uMHz",
               up / 3600u, (up / 60u) % 60u, up % 60u, SystemCoreClock / 1000000u);
}
