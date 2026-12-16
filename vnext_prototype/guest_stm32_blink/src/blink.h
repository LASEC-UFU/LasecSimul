/* O minimo que o main.c usa, sem biblioteca do fabricante (blink.c) */
#pragma once
#include <stdint.h>

#define LED 0u /* PB0 */
enum { LOW, HIGH };

void pinMode(uint32_t pin);
void digitalWrite(uint32_t pin, int level);
void delay(uint32_t ms);
