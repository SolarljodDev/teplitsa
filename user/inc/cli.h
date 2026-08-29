/**
 * cli.h - разбор команд из отладочного UART: PUMP_ON, LAMP_OFF, STATUS, ...
 */
#ifndef CLI_H
#define CLI_H

void cli_init(void);      /* печатает баннер и подсказку */
void cli_poll(void);      /* вызывать из главного цикла   */
void cli_banner(void);
void cli_help(void);
void cli_status(void);
void cli_i2c_scan(void);  /* скан шины + вывод таблицы    */

#endif /* CLI_H */
