/* O que os testes do autoteste dividem (main.c): a saida, os relogios e as interrupcoes. */
#pragma once
#include <stdbool.h>
#include <stdint.h>
#include "stm32f405.h"

/* Espera a condicao por no maximo `limit` voltas; 0 se ela nao veio. */
#define WAIT(condition, limit) ({ uint32_t n_ = (limit); while (!(condition) && --n_) {} n_ != 0; })

extern uint32_t hclk, pclk1, pclk2;
extern volatile uint32_t ms;   /* milissegundos do SysTick */
extern volatile bool blink;    /* o SysTick vira o LED de PC12 a cada ms */

/* board.c */
const char *clock_168mhz(void); /* 0 ou o que deu errado */
void tick_init(void);
void console_init(void);
void put(const char *text);
void say(const char *format, ...);
int console_getc(void);         /* o proximo byte recebido na USART1, ou -1 */
uint32_t console_errors(void);  /* os erros de recepcao desde a ultima chamada */

void report(const char *name, bool ok, const char *format, ...);
void delay_ms(uint32_t count);
void delay_us(uint32_t count);
/* Poe `handler` no vetor da excecao `number` do nucleo. */
void exception_on(int number, void (*handler)(void));
/* Poe `handler` no vetor da interrupcao `irq` e a liga no NVIC. */
void irq_on(int irq, void (*handler)(void));
void irq_off(int irq);
/* Liga o pino na funcao alternativa `af`. */
void pin_af(int port, int pin, uint32_t af);

void core_tests(void);
void timer_tests(void);
void spi_tests(void);
void i2c_tests(void);
void i2c_memory_open(uint32_t fast);
bool i2c_memory_read(uint8_t where, uint8_t *data, uint32_t count);
void adc_tests(void);
