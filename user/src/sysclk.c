#include "sysclk.h"
#include "stm32f1xx.h"

static volatile uint32_t s_ticks;      /* миллисекунды с момента старта */
static uint32_t          s_cycles_us;  /* тактов ядра в 1 мкс           */

void SysTick_Handler(void)
{
    s_ticks++;
}

/* HSE 8 МГц -> PLL x9 = 72 МГц; AHB /1, APB1 /2 (36 МГц), APB2 /1 (72 МГц),
   ADC /6 (12 МГц), Flash: 2 такта ожидания + prefetch.                   */
int sysclk_init(void)
{
    extern uint32_t g_pfnVectors;      /* таблица векторов из startup.s */
    int hse_ok;
    uint32_t guard;

    /* Прошивка может лежать со смещением (под HID-загрузчиком) - таблицу
       векторов берём по фактическому адресу компоновки.                  */
    SCB->VTOR = (uint32_t)&g_pfnVectors;

    /* Уходим на HSI, чтобы можно было безопасно трогать PLL. */
    RCC->CR |= RCC_CR_HSION;
    while (!(RCC->CR & RCC_CR_HSIRDY)) { }
    RCC->CFGR &= ~RCC_CFGR_SW;
    while ((RCC->CFGR & RCC_CFGR_SWS) != RCC_CFGR_SWS_HSI) { }
    RCC->CR &= ~RCC_CR_PLLON;
    while (RCC->CR & RCC_CR_PLLRDY) { }

    /* Внешний кварц 8 МГц. */
    RCC->CR |= RCC_CR_HSEON;
    for (guard = 0; guard < 2000000u && !(RCC->CR & RCC_CR_HSERDY); guard++) { }
    hse_ok = (RCC->CR & RCC_CR_HSERDY) ? 1 : 0;

    FLASH->ACR = FLASH_ACR_PRFTBE | FLASH_ACR_LATENCY_2;

    RCC->CFGR = RCC_CFGR_HPRE_DIV1      /* AHB  = SYSCLK      */
              | RCC_CFGR_PPRE1_DIV2     /* APB1 = 36 МГц      */
              | RCC_CFGR_PPRE2_DIV1     /* APB2 = 72 МГц      */
              | RCC_CFGR_ADCPRE_DIV6;   /* ADC  = 12 МГц      */

    if (hse_ok) {
        RCC->CFGR |= RCC_CFGR_PLLSRC        /* источник PLL - HSE   */
                   | RCC_CFGR_PLLMULL9;     /* 8 МГц x9  = 72 МГц   */
    } else {
        RCC->CFGR |= RCC_CFGR_PLLMULL16;    /* (8/2) x16 = 64 МГц   */
    }

    RCC->CR |= RCC_CR_PLLON;
    while (!(RCC->CR & RCC_CR_PLLRDY)) { }

    RCC->CFGR = (RCC->CFGR & ~RCC_CFGR_SW) | RCC_CFGR_SW_PLL;
    while ((RCC->CFGR & RCC_CFGR_SWS) != RCC_CFGR_SWS_PLL) { }

    SystemCoreClockUpdate();
    s_cycles_us = SystemCoreClock / 1000000u;

    /* Счётчик тактов ядра - основа delay_us(). */
    CoreDebug->DEMCR |= CoreDebug_DEMCR_TRCENA_Msk;
    DWT->CYCCNT = 0;
    DWT->CTRL |= DWT_CTRL_CYCCNTENA_Msk;

    SysTick_Config(SystemCoreClock / 1000u);   /* тик 1 мс */

    return hse_ok;
}

uint32_t millis(void)
{
    return s_ticks;
}

void delay_ms(uint32_t ms)
{
    uint32_t start = s_ticks;
    while ((uint32_t)(s_ticks - start) < ms) { }
}

void delay_us(uint32_t us)
{
    uint32_t start = DWT->CYCCNT;
    uint32_t need  = us * s_cycles_us;
    while ((uint32_t)(DWT->CYCCNT - start) < need) { }
}

int timer_elapsed(uint32_t *last, uint32_t interval_ms)
{
    uint32_t now = s_ticks;
    if ((uint32_t)(now - *last) >= interval_ms) {
        *last = now;
        return 1;
    }
    return 0;
}
