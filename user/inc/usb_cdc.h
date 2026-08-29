/**
 * usb_cdc.h - виртуальный COM-порт (USB CDC ACM) на встроенном USB-FS.
 *
 * Только регистры CMSIS, без сторонних стеков.
 * Выводы: PA11 = USB_DM, PA12 = USB_DP (на Blue Pill уже разведены).
 * Требует SYSCLK = 72 МГц (USB такт = PLL/1.5 = 48 МГц).
 */
#ifndef USB_CDC_H
#define USB_CDC_H

#include <stdint.h>

void usb_cdc_init(void);

/* 1 - хост сконфигурировал устройство (порт доступен). */
int  usb_cdc_ready(void);

/* 1 - терминал поднял DTR (реально открыт). */
int  usb_cdc_dtr(void);

void usb_cdc_putc(char c);
void usb_cdc_write(const void *data, uint32_t len);

int  usb_cdc_getc(void);               /* -1, если пусто */

/* Вызывать из главного цикла: досылает накопленный буфер в хост. */
void usb_cdc_task(void);

#endif /* USB_CDC_H */
