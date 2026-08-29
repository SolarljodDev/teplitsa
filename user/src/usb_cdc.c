/**
 * usb_cdc.c - минимальный USB CDC ACM на периферии USB-FS (STM32F103 / AT32F103).
 *
 * Реализовано ровно столько, сколько нужно виртуальному COM-порту:
 *   EP0 - управляющая точка (64 байта),
 *   EP1 IN  - данные в хост   (bulk, 64),
 *   EP2 OUT - данные из хоста (bulk, 64),
 *   EP3 IN  - уведомления     (interrupt, 8, не используется).
 */
#include "usb_cdc.h"
#include "board.h"
#include "sysclk.h"

/* ==================================================================== */
/*  Дескрипторы                                                         */
/* ==================================================================== */
#define USB_VID 0x0483      /* STMicroelectronics                     */
#define USB_PID 0x5740      /* STM32 Virtual COM Port - Windows 10/11 */
                            /* подхватывает штатным usbser.sys        */

#define EP0_SIZE  64u
#define CDC_SIZE  64u

static const uint8_t desc_device[18] = {
    18, 0x01,                   /* bLength, DEVICE            */
    0x00, 0x02,                 /* bcdUSB 2.00                */
    0x02, 0x00, 0x00,           /* класс CDC на уровне устройства */
    EP0_SIZE,
    (uint8_t)USB_VID, (uint8_t)(USB_VID >> 8),
    (uint8_t)USB_PID, (uint8_t)(USB_PID >> 8),
    0x00, 0x02,                 /* bcdDevice 2.00             */
    1, 2, 3,                    /* строки: изг., продукт, с/н */
    1                           /* конфигураций               */
};

static const uint8_t desc_config[67] = {
    /* Конфигурация */
    9, 0x02, 67, 0x00, 2, 1, 0, 0x80, 50,      /* 100 мА */
    /* Интерфейс 0: управление CDC */
    9, 0x04, 0, 0, 1, 0x02, 0x02, 0x01, 0,
    /* CDC Header */
    5, 0x24, 0x00, 0x10, 0x01,
    /* CDC Call Management */
    5, 0x24, 0x01, 0x00, 0x01,
    /* CDC ACM */
    4, 0x24, 0x02, 0x02,
    /* CDC Union */
    5, 0x24, 0x06, 0x00, 0x01,
    /* EP3 IN - уведомления */
    7, 0x05, 0x83, 0x03, 0x08, 0x00, 0xFF,
    /* Интерфейс 1: данные CDC */
    9, 0x04, 1, 0, 2, 0x0A, 0x00, 0x00, 0,
    /* EP1 IN - bulk */
    7, 0x05, 0x81, 0x02, CDC_SIZE, 0x00, 0x00,
    /* EP2 OUT - bulk */
    7, 0x05, 0x02, 0x02, CDC_SIZE, 0x00, 0x00
};

static const uint8_t desc_str0[4]  = { 4, 0x03, 0x09, 0x04 };   /* en-US */
static const uint8_t desc_str1[16] = { 16, 0x03,
    'D',0, 'I',0, 'Y',0, ' ',0, 'M',0, 'C',0, 'U',0 };
static const uint8_t desc_str2[26] = { 26, 0x03,
    'T',0, 'e',0, 'p',0, 'l',0, 'i',0, 't',0, 's',0, 'a',0,
    ' ',0, 'C',0, 'D',0, 'C',0 };
static const uint8_t desc_str3[10] = { 10, 0x03,
    'T',0, 'P',0, 'L',0, '1',0 };

/* ==================================================================== */
/*  Доступ к памяти пакетов (PMA)                                       */
/* ==================================================================== */
/* Каждое 16-битное слово PMA лежит в 32-битной ячейке адресного           */
/* пространства, поэтому смещение внутри PMA умножается на 2.             */
#define PMA_WORD(off)   (*(volatile uint16_t *)(USB_PMAADDR + (uint32_t)(off) * 2u))

/* Таблица буферов в начале PMA: по 8 байт на точку. */
#define BT_ADDR_TX(ep)  PMA_WORD((ep) * 8u + 0u)
#define BT_COUNT_TX(ep) PMA_WORD((ep) * 8u + 2u)
#define BT_ADDR_RX(ep)  PMA_WORD((ep) * 8u + 4u)
#define BT_COUNT_RX(ep) PMA_WORD((ep) * 8u + 6u)

/* Размещение буферов в PMA (512 байт всего). */
#define PMA_EP0_TX  0x40u
#define PMA_EP0_RX  0x80u
#define PMA_EP1_TX  0xC0u
#define PMA_EP2_RX  0x100u
#define PMA_EP3_TX  0x140u

/* Приём 64 байт: блоки по 32 байта, NUM_BLOCK = 1. */
#define RX_COUNT_64 (0x8000u | (1u << 10))

/* ==================================================================== */
/*  Работа с регистрами точек                                           */
/* ==================================================================== */
#define EPR(ep)  (*(volatile uint16_t *)(USB_BASE + (uint32_t)(ep) * 4u))

#define EP_INVARIANT (USB_EP0R_CTR_RX | USB_EP0R_SETUP | USB_EP0R_EP_TYPE \
                    | USB_EP0R_EP_KIND | USB_EP0R_CTR_TX | USB_EP0R_EA)

#define STAT_DISABLED 0x0u
#define STAT_STALL    0x1u
#define STAT_NAK      0x2u
#define STAT_VALID    0x3u

static void ep_set_stat_tx(uint32_t ep, uint32_t stat)
{
    uint16_t v = (uint16_t)(EPR(ep) & (EP_INVARIANT | USB_EP0R_STAT_TX));

    v ^= (uint16_t)(stat << USB_EP0R_STAT_TX_Pos);   /* биты STAT переключаемые */
    EPR(ep) = (uint16_t)(v | USB_EP0R_CTR_RX | USB_EP0R_CTR_TX);
}

static void ep_set_stat_rx(uint32_t ep, uint32_t stat)
{
    uint16_t v = (uint16_t)(EPR(ep) & (EP_INVARIANT | USB_EP0R_STAT_RX));

    v ^= (uint16_t)(stat << USB_EP0R_STAT_RX_Pos);
    EPR(ep) = (uint16_t)(v | USB_EP0R_CTR_RX | USB_EP0R_CTR_TX);
}

static void ep_clear_ctr_rx(uint32_t ep)
{
    EPR(ep) = (uint16_t)((EPR(ep) & EP_INVARIANT & ~USB_EP0R_CTR_RX) | USB_EP0R_CTR_TX);
}

static void ep_clear_ctr_tx(uint32_t ep)
{
    EPR(ep) = (uint16_t)((EPR(ep) & EP_INVARIANT & ~USB_EP0R_CTR_TX) | USB_EP0R_CTR_RX);
}

static void pma_write(uint32_t pma_off, const uint8_t *src, uint32_t len)
{
    uint32_t i;

    for (i = 0; i < len; i += 2u) {
        uint16_t w = src[i];
        if (i + 1u < len) {
            w |= (uint16_t)((uint16_t)src[i + 1u] << 8);
        }
        PMA_WORD(pma_off + i) = w;
    }
}

static void pma_read(uint32_t pma_off, uint8_t *dst, uint32_t len)
{
    uint32_t i;

    for (i = 0; i < len; i += 2u) {
        uint16_t w = PMA_WORD(pma_off + i);
        dst[i] = (uint8_t)w;
        if (i + 1u < len) {
            dst[i + 1u] = (uint8_t)(w >> 8);
        }
    }
}

/* ==================================================================== */
/*  Состояние                                                           */
/* ==================================================================== */
#define TX_RING 256u                     /* степень двойки */
#define RX_RING 128u

static volatile uint8_t  s_txbuf[TX_RING];
static volatile uint32_t s_tx_head, s_tx_tail;
static volatile uint8_t  s_rxbuf[RX_RING];
static volatile uint32_t s_rx_head, s_rx_tail;

static volatile uint8_t  s_configured;
static volatile uint8_t  s_dtr;
static volatile uint8_t  s_tx_busy;      /* EP1 занята передачей */
static volatile uint8_t  s_reboot_req;   /* "касание" 1200 бод   */

static uint8_t  s_pending_addr;
static const uint8_t *s_in_ptr;
static uint32_t s_in_len;                /* сколько осталось отдать хосту */
static uint8_t  s_line_coding[7] = { 0x00, 0xC2, 0x01, 0x00, 0x00, 0x00, 0x08 }; /* 115200 8N1 */
static uint8_t  s_setup[8];
static uint8_t  s_out_class_req;         /* ждём данные SET_LINE_CODING */
static uint8_t  s_magic_pos;             /* позиция в строке "1EAF"     */

/* ==================================================================== */
static void ep0_send(const uint8_t *data, uint32_t len)
{
    uint32_t chunk = (len > EP0_SIZE) ? EP0_SIZE : len;

    pma_write(PMA_EP0_TX, data, chunk);
    BT_COUNT_TX(0) = (uint16_t)chunk;

    s_in_ptr = data + chunk;
    s_in_len = len - chunk;

    ep_set_stat_tx(0, STAT_VALID);
}

static void ep0_send_zlp(void)
{
    BT_COUNT_TX(0) = 0;
    s_in_len = 0;
    ep_set_stat_tx(0, STAT_VALID);
}

static void ep0_stall(void)
{
    ep_set_stat_tx(0, STAT_STALL);
    ep_set_stat_rx(0, STAT_VALID);
}

static void handle_setup(void)
{
    uint8_t  type    = s_setup[0];
    uint8_t  req     = s_setup[1];
    uint16_t value   = (uint16_t)(s_setup[2] | ((uint16_t)s_setup[3] << 8));
    uint16_t length  = (uint16_t)(s_setup[6] | ((uint16_t)s_setup[7] << 8));

    s_out_class_req = 0;

    if ((type & 0x60u) == 0x00u) {                  /* стандартные запросы */
        switch (req) {
        case 0x06: {                                /* GET_DESCRIPTOR */
            const uint8_t *d   = 0;
            uint32_t       len = 0;

            switch (value >> 8) {
            case 0x01: d = desc_device; len = sizeof desc_device; break;
            case 0x02: d = desc_config; len = sizeof desc_config; break;
            case 0x03:
                switch (value & 0xFFu) {
                case 0: d = desc_str0; len = sizeof desc_str0; break;
                case 1: d = desc_str1; len = sizeof desc_str1; break;
                case 2: d = desc_str2; len = sizeof desc_str2; break;
                case 3: d = desc_str3; len = sizeof desc_str3; break;
                default: break;
                }
                break;
            default: break;
            }

            if (!d) {
                ep0_stall();
                return;
            }
            if (len > length) {
                len = length;
            }
            ep0_send(d, len);
            ep_set_stat_rx(0, STAT_VALID);
            return;
        }
        case 0x05:                                  /* SET_ADDRESS */
            s_pending_addr = (uint8_t)(value & 0x7Fu);
            ep0_send_zlp();
            return;

        case 0x09:                                  /* SET_CONFIGURATION */
            s_configured = (value != 0);
            ep0_send_zlp();
            return;

        case 0x08: {                                /* GET_CONFIGURATION */
            static uint8_t cfg;
            cfg = s_configured;
            ep0_send(&cfg, 1);
            ep_set_stat_rx(0, STAT_VALID);
            return;
        }
        case 0x00: {                                /* GET_STATUS */
            static const uint8_t status[2] = { 0, 0 };
            ep0_send(status, 2);
            ep_set_stat_rx(0, STAT_VALID);
            return;
        }
        case 0x0A: {                                /* GET_INTERFACE */
            static const uint8_t alt = 0;
            ep0_send(&alt, 1);
            ep_set_stat_rx(0, STAT_VALID);
            return;
        }
        case 0x01:                                  /* CLEAR_FEATURE */
        case 0x03:                                  /* SET_FEATURE    */
        case 0x0B:                                  /* SET_INTERFACE  */
            ep0_send_zlp();
            return;
        default:
            ep0_stall();
            return;
        }
    }

    if ((type & 0x60u) == 0x20u) {                  /* запросы класса CDC */
        switch (req) {
        case 0x20:                                  /* SET_LINE_CODING */
            s_out_class_req = 1;
            ep_set_stat_rx(0, STAT_VALID);
            return;

        case 0x21:                                  /* GET_LINE_CODING */
            ep0_send(s_line_coding, 7);
            ep_set_stat_rx(0, STAT_VALID);
            return;

        case 0x22:                                  /* SET_CONTROL_LINE_STATE */
            s_dtr = (uint8_t)(value & 1u);
            ep0_send_zlp();
            return;

        case 0x23:                                  /* SEND_BREAK */
            ep0_send_zlp();
            return;

        default:
            ep0_stall();
            return;
        }
    }

    ep0_stall();
}

static void handle_ep0(void)
{
    uint16_t epr = EPR(0);

    if (epr & USB_EP0R_CTR_RX) {
        uint32_t count = BT_COUNT_RX(0) & 0x3FFu;

        if (epr & USB_EP0R_SETUP) {
            pma_read(PMA_EP0_RX, s_setup, 8);
            ep_clear_ctr_rx(0);
            handle_setup();
        } else {
            /* Либо стадия данных OUT (SET_LINE_CODING), либо статусный ZLP
               после того, как мы сами отдали данные хосту.                */
            int data_stage = s_out_class_req;

            if (s_out_class_req && count >= 7u) {
                uint8_t buf[8];
                pma_read(PMA_EP0_RX, buf, 7);
                s_line_coding[0] = buf[0];
                s_line_coding[1] = buf[1];
                s_line_coding[2] = buf[2];
                s_line_coding[3] = buf[3];
                s_line_coding[4] = buf[4];
                s_line_coding[5] = buf[5];
                s_line_coding[6] = buf[6];

                /* "Касание" 1200 бод - общепринятый сигнал загрузчику. */
                if (buf[0] == 0xB0u && buf[1] == 0x04u && buf[2] == 0 && buf[3] == 0) {
                    s_reboot_req = 1;
                }
                s_out_class_req = 0;
            }
            ep_clear_ctr_rx(0);
            if (data_stage) {
                ep0_send_zlp();             /* статус для запроса с данными OUT */
            }
            ep_set_stat_rx(0, STAT_VALID);
            return;
        }
        ep_set_stat_rx(0, STAT_VALID);
    }

    if (EPR(0) & USB_EP0R_CTR_TX) {
        ep_clear_ctr_tx(0);

        if (s_pending_addr) {               /* адрес вступает в силу после статуса */
            USB->DADDR = (uint16_t)(USB_DADDR_EF | s_pending_addr);
            s_pending_addr = 0;
        }
        if (s_in_len) {                     /* продолжаем длинный дескриптор */
            uint32_t chunk = (s_in_len > EP0_SIZE) ? EP0_SIZE : s_in_len;
            pma_write(PMA_EP0_TX, s_in_ptr, chunk);
            BT_COUNT_TX(0) = (uint16_t)chunk;
            s_in_ptr += chunk;
            s_in_len -= chunk;
            ep_set_stat_tx(0, STAT_VALID);
        }
    }
}

/* Досылает очередную порцию из кольца в EP1 IN. */
static void tx_kick(void)
{
    uint8_t  chunk[CDC_SIZE];
    uint32_t n = 0;

    if (!s_configured || s_tx_busy) {
        return;
    }
    while (n < CDC_SIZE && s_tx_tail != s_tx_head) {
        chunk[n++] = s_txbuf[s_tx_tail];
        s_tx_tail = (s_tx_tail + 1u) & (TX_RING - 1u);
    }
    if (n == 0) {
        return;
    }

    pma_write(PMA_EP1_TX, chunk, n);
    BT_COUNT_TX(1) = (uint16_t)n;
    s_tx_busy = 1;
    ep_set_stat_tx(1, STAT_VALID);
}

static void handle_ep1_tx(void)
{
    ep_clear_ctr_tx(1);
    s_tx_busy = 0;
    tx_kick();
}

static void handle_ep2_rx(void)
{
    uint8_t  buf[CDC_SIZE];
    uint32_t count = BT_COUNT_RX(2) & 0x3FFu;
    uint32_t i;

    if (count > CDC_SIZE) {
        count = CDC_SIZE;
    }
    pma_read(PMA_EP2_RX, buf, count);
    ep_clear_ctr_rx(2);

    /* hid-flash шлёт "1EAF" - просьба уйти в HID-загрузчик. */
    for (i = 0; i < count; i++) {
        static const char magic[4] = { '1', 'E', 'A', 'F' };
        if (buf[i] == (uint8_t)magic[s_magic_pos]) {
            if (++s_magic_pos == 4u) {
                s_magic_pos  = 0;
                s_reboot_req = 1;
            }
        } else {
            s_magic_pos = (buf[i] == (uint8_t)magic[0]) ? 1u : 0u;
        }
    }

    for (i = 0; i < count; i++) {
        uint32_t next = (s_rx_head + 1u) & (RX_RING - 1u);
        if (next == s_rx_tail) {
            break;                          /* переполнение - остальное теряем */
        }
        s_rxbuf[s_rx_head] = buf[i];
        s_rx_head = next;
    }

    ep_set_stat_rx(2, STAT_VALID);
}

static void usb_reset(void)
{
    /* Таблица буферов. */
    USB->BTABLE = 0;

    BT_ADDR_TX(0)  = PMA_EP0_TX;
    BT_COUNT_TX(0) = 0;
    BT_ADDR_RX(0)  = PMA_EP0_RX;
    BT_COUNT_RX(0) = RX_COUNT_64;

    BT_ADDR_TX(1)  = PMA_EP1_TX;
    BT_COUNT_TX(1) = 0;

    BT_ADDR_RX(2)  = PMA_EP2_RX;
    BT_COUNT_RX(2) = RX_COUNT_64;

    BT_ADDR_TX(3)  = PMA_EP3_TX;
    BT_COUNT_TX(3) = 0;

    /* EP0: control */
    EPR(0) = (uint16_t)(USB_EP0R_EP_TYPE_0 | 0u);   /* EP_TYPE = CONTROL */
    ep_set_stat_rx(0, STAT_VALID);
    ep_set_stat_tx(0, STAT_NAK);

    /* EP1 IN: bulk */
    EPR(1) = (uint16_t)(1u);                        /* EP_TYPE = BULK, адрес 1 */
    ep_set_stat_tx(1, STAT_NAK);
    ep_set_stat_rx(1, STAT_DISABLED);

    /* EP2 OUT: bulk */
    EPR(2) = (uint16_t)(2u);
    ep_set_stat_rx(2, STAT_VALID);
    ep_set_stat_tx(2, STAT_DISABLED);

    /* EP3 IN: interrupt (уведомления CDC) */
    EPR(3) = (uint16_t)(USB_EP0R_EP_TYPE_1 | USB_EP0R_EP_TYPE_0 | 3u);
    ep_set_stat_tx(3, STAT_NAK);
    ep_set_stat_rx(3, STAT_DISABLED);

    s_configured = 0;
    s_dtr        = 0;
    s_tx_busy    = 0;
    s_in_len     = 0;
    s_pending_addr = 0;

    USB->DADDR = USB_DADDR_EF;                      /* адрес 0, приём включён */
}

void USB_LP_CAN1_RX0_IRQHandler(void)
{
    uint16_t istr = USB->ISTR;

    if (istr & USB_ISTR_RESET) {
        USB->ISTR = (uint16_t)~USB_ISTR_RESET;
        usb_reset();
        return;
    }

    while (USB->ISTR & USB_ISTR_CTR) {
        uint32_t ep = USB->ISTR & USB_ISTR_EP_ID;

        switch (ep) {
        case 0: handle_ep0(); break;
        case 1: handle_ep1_tx(); break;
        case 2: handle_ep2_rx(); break;
        default:
            ep_clear_ctr_rx(ep);
            ep_clear_ctr_tx(ep);
            break;
        }
    }

    if (istr & USB_ISTR_SUSP) {
        USB->ISTR = (uint16_t)~USB_ISTR_SUSP;
        /* Конфигурацию не сбрасываем: после WKUP хост её не переустанавливает. */
    }
    if (istr & USB_ISTR_WKUP) {
        USB->ISTR = (uint16_t)~USB_ISTR_WKUP;
    }
    /* Флаги, которые нам не нужны, просто гасим. */
    USB->ISTR = (uint16_t)~(USB_ISTR_ERR | USB_ISTR_SOF | USB_ISTR_ESOF | USB_ISTR_PMAOVR);
}

/* ==================================================================== */
void usb_cdc_init(void)
{
    RCC->APB2ENR |= RCC_APB2ENR_IOPAEN;

    /* Дёргаем D+ вниз, чтобы хост переопросил устройство после перепрошивки. */
    gpio_clr(GPIOA, 12);
    gpio_mode(GPIOA, 12, GPIO_OUT_PP_2M);
    delay_ms(20);
    gpio_mode(GPIOA, 12, GPIO_IN_FLOAT);
    gpio_mode(GPIOA, 11, GPIO_IN_FLOAT);

    RCC->APB1ENR |= RCC_APB1ENR_USBEN;

    USB->CNTR = USB_CNTR_FRES;                 /* держим блок в сбросе */
    delay_us(10);
    USB->CNTR = 0;                             /* снимаем FRES и PDWN  */
    USB->ISTR = 0;

    usb_reset();

    USB->CNTR = USB_CNTR_CTRM | USB_CNTR_RESETM | USB_CNTR_SUSPM | USB_CNTR_WKUPM;

    NVIC_SetPriority(USB_LP_CAN1_RX0_IRQn, 3);
    NVIC_EnableIRQ(USB_LP_CAN1_RX0_IRQn);
}

int usb_cdc_ready(void)
{
    return s_configured;
}

int usb_cdc_dtr(void)
{
    return s_dtr;
}

void usb_cdc_putc(char c)
{
    uint32_t next;

    if (!s_configured) {
        return;                                 /* хоста нет - не копим мусор */
    }
    next = (s_tx_head + 1u) & (TX_RING - 1u);
    if (next == s_tx_tail) {
        tx_kick();                              /* буфер полон - пробуем протолкнуть */
        return;
    }
    s_txbuf[s_tx_head] = (uint8_t)c;
    s_tx_head = next;
}

void usb_cdc_write(const void *data, uint32_t len)
{
    const uint8_t *p = (const uint8_t *)data;

    while (len--) {
        usb_cdc_putc((char)*p++);
    }
}

int usb_cdc_getc(void)
{
    uint8_t b;

    if (s_rx_head == s_rx_tail) {
        return -1;
    }
    b = s_rxbuf[s_rx_tail];
    s_rx_tail = (s_rx_tail + 1u) & (RX_RING - 1u);
    return b;
}

/* Просим HID-загрузчик остаться в себе: магическое слово 0x424C в BKP->DR4
   (см. STM32_HID_Bootloader, bootloader/F1/Src/main.c). */
static void reboot_to_bootloader(void)
{
    RCC->APB1ENR |= RCC_APB1ENR_PWREN | RCC_APB1ENR_BKPEN;
    PWR->CR  |= PWR_CR_DBP;
    BKP->DR4  = 0x424Cu;
    PWR->CR  &= ~PWR_CR_DBP;

    delay_ms(50);
    NVIC_SystemReset();
}

void usb_cdc_task(void)
{
    if (s_reboot_req) {          /* "1EAF" от hid-flash или касание 1200 бод */
        reboot_to_bootloader();
    }

    __disable_irq();
    tx_kick();
    __enable_irq();
}
