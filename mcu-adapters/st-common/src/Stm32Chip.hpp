/* O que muda de um STM32 para outro, para o chip.hpp de cada um preencher: as bases dos perifericos, os pinos que o
 * encapsulamento tem, as funcoes alternativas e a memoria. O comportamento (Stm32Adapter.cpp) e' o mesmo.
 *
 * Uma linha de pino e' porta * 16 + pino (PA0 = 0, PB0 = 16, PC13 = 45), a mesma conta do snapshot e do QEMU. */
#pragma once

#include <cstdint>

// Dos timers, `index` e' o timer (TIM1 = 0) vezes 4 mais o canal nos TimCh e TimChN, e so' o timer nos outros.
enum class SignalKind : uint8_t { None, UsartTx, UsartRx, TimCh, TimChN, TimEtr, TimBkin, SpiSck, SpiMiso, SpiMosi, SpiNss, I2cScl, I2cSda };

// "Na linha `line`, a funcao alternativa `af` liga o sinal `kind` do periferico `index`."
struct AlternateFunction {
    uint8_t line;
    uint8_t af;
    SignalKind kind;
    uint8_t index;
};

// Em qual barramento o periferico esta': o relogio dele e' o PCLK1 ou o PCLK2.
enum class Bus : uint8_t { Apb1, Apb2 };

// Uma USART, um SPI ou um I2C.
struct SerialBlock {
    uint64_t base;
    Bus bus;
};

struct TimerBlock {
    uint64_t base;
    uint8_t counterBits;
};

namespace stm32 {

// O que um periferico poe no pino.
struct PadLevel {
    bool enabled = false, high = false;
};

} // namespace stm32

struct MemoryRange {
    uint32_t first, last;
    constexpr bool holds(uint32_t address) const { return address >= first && address <= last; }
};

constexpr uint8_t pinLine(char port, unsigned pin) { return static_cast<uint8_t>((port - 'A') * 16 + pin); }
