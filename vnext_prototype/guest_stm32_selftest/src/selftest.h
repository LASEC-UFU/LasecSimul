/* O que os testes do autoteste dividem (main.c): a saida, os relogios e as interrupcoes. */
#pragma once
#include <stdbool.h>
#include <stdint.h>
#include "stm32f405.h"

/* Espera a condicao por no maximo `limit` voltas; 0 se ela nao veio. */
#define WAIT(condition, limit) ({ uint32_t n_ = (limit); while (!(condition) && --n_) {} n_ != 0; })

extern uint32_t hclk, pclk1, pclk2;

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
void adc_tests(void);
