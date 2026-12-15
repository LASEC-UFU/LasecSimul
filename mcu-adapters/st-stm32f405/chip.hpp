/* STM32F405RG, LQFP64 (datasheet DS8626, tabelas 7 e 9; manual de referencia RM0090, tabela 1). */
#pragma once

#include <array>

#include "../st-common/src/Stm32Chip.hpp"

constexpr const char* kChipName = "STM32F405";
constexpr const char* kQemuMachine = "stm32f405-simul"; // hw/arm/stm32f405_simul.c

constexpr uint64_t kGpioBase = 0x40020000;
constexpr uint32_t kPortCount = 9; // A a I no chip; o LQFP64 traz pinos de A, B, C, D e H
constexpr uint64_t kRccBase = 0x40023800;
constexpr uint32_t kResetClockHz = 16'000'000; // o HSI: CPU e barramentos depois do reset

constexpr std::array<uint32_t, kPortCount> kModerReset = {0xA8000000u, 0x00000280u};
constexpr std::array<uint32_t, kPortCount> kPupdrReset = {0x64000000u, 0x00000100u};

// USART1-3, UART4-5, USART6: a porta serial n do monitor e' o indice n - 1.
constexpr std::array<SerialBlock, 6> kUsarts = {{
    {0x40011000, Bus::Apb2}, {0x40004400, Bus::Apb1}, {0x40004800, Bus::Apb1},
    {0x40004C00, Bus::Apb1}, {0x40005000, Bus::Apb1}, {0x40011400, Bus::Apb2},
}};

constexpr std::array<SerialBlock, 3> kSpis = {{{0x40013000, Bus::Apb2}, {0x40003800, Bus::Apb1}, {0x40003C00, Bus::Apb1}}};

constexpr std::array<SerialBlock, 3> kI2cs = {{{0x40005400, Bus::Apb1}, {0x40005800, Bus::Apb1}, {0x40005C00, Bus::Apb1}}};

// TIM1 a TIM14.
constexpr std::array<TimerBlock, 14> kTimers = {{
    {0x40010000, 16}, {0x40000000, 32}, {0x40000400, 16}, {0x40000800, 16}, {0x40000C00, 32}, {0x40001000, 16}, {0x40001400, 16},
    {0x40010400, 16}, {0x40014000, 16}, {0x40014400, 16}, {0x40014800, 16}, {0x40001800, 16}, {0x40001C00, 16}, {0x40002000, 16},
}};

// Os pinos de E/S do LQFP64, na ordem de get_pin_map (depois deles, o NRST).
constexpr std::array<uint8_t, 51> kPins = [] {
    std::array<uint8_t, 51> pins{};
    unsigned n = 0;
    for (char port : {'A', 'B', 'C'})
        for (unsigned pin = 0; pin < 16; ++pin) pins[n++] = pinLine(port, pin);
    pins[n++] = pinLine('D', 2);
    pins[n++] = pinLine('H', 0);
    pins[n++] = pinLine('H', 1);
    return pins;
}();

// Os canais de ADC1/2/3 nos pinos: canal 0-7 em PA0-7, 8-9 em PB0-1, 10-15 em PC0-5.
constexpr std::array<uint8_t, 16> kAdcLines = {
    pinLine('A', 0), pinLine('A', 1), pinLine('A', 2), pinLine('A', 3), pinLine('A', 4), pinLine('A', 5),
    pinLine('A', 6), pinLine('A', 7), pinLine('B', 0), pinLine('B', 1), pinLine('C', 0), pinLine('C', 1),
    pinLine('C', 2), pinLine('C', 3), pinLine('C', 4), pinLine('C', 5),
};

constexpr uint8_t timChannel(unsigned timer, unsigned channel) { return static_cast<uint8_t>((timer - 1) * 4 + channel - 1); }

// Dois sinais na mesma funcao (TIM2_CH1_ETR): o canal primeiro, que e' quem dirige o pino.
constexpr AlternateFunction kAlternateFunctions[] = {
    {pinLine('A', 9), 7, SignalKind::UsartTx, 0},  {pinLine('A', 10), 7, SignalKind::UsartRx, 0},
    {pinLine('B', 6), 7, SignalKind::UsartTx, 0},  {pinLine('B', 7), 7, SignalKind::UsartRx, 0},
    {pinLine('A', 2), 7, SignalKind::UsartTx, 1},  {pinLine('A', 3), 7, SignalKind::UsartRx, 1},
    {pinLine('B', 10), 7, SignalKind::UsartTx, 2}, {pinLine('B', 11), 7, SignalKind::UsartRx, 2},
    {pinLine('C', 10), 7, SignalKind::UsartTx, 2}, {pinLine('C', 11), 7, SignalKind::UsartRx, 2},
    {pinLine('A', 0), 8, SignalKind::UsartTx, 3},  {pinLine('A', 1), 8, SignalKind::UsartRx, 3},
    {pinLine('C', 10), 8, SignalKind::UsartTx, 3}, {pinLine('C', 11), 8, SignalKind::UsartRx, 3},
    {pinLine('C', 12), 8, SignalKind::UsartTx, 4}, {pinLine('D', 2), 8, SignalKind::UsartRx, 4},
    {pinLine('C', 6), 8, SignalKind::UsartTx, 5},  {pinLine('C', 7), 8, SignalKind::UsartRx, 5},
    {pinLine('A', 4), 5, SignalKind::SpiNss, 0},   {pinLine('A', 5), 5, SignalKind::SpiSck, 0},
    {pinLine('A', 6), 5, SignalKind::SpiMiso, 0},  {pinLine('A', 7), 5, SignalKind::SpiMosi, 0},
    {pinLine('A', 15), 5, SignalKind::SpiNss, 0},  {pinLine('B', 3), 5, SignalKind::SpiSck, 0},
    {pinLine('B', 4), 5, SignalKind::SpiMiso, 0},  {pinLine('B', 5), 5, SignalKind::SpiMosi, 0},
    {pinLine('B', 9), 5, SignalKind::SpiNss, 1},   {pinLine('B', 10), 5, SignalKind::SpiSck, 1},
    {pinLine('B', 12), 5, SignalKind::SpiNss, 1},  {pinLine('B', 13), 5, SignalKind::SpiSck, 1},
    {pinLine('B', 14), 5, SignalKind::SpiMiso, 1}, {pinLine('B', 15), 5, SignalKind::SpiMosi, 1},
    {pinLine('C', 2), 5, SignalKind::SpiMiso, 1},  {pinLine('C', 3), 5, SignalKind::SpiMosi, 1},
    {pinLine('A', 4), 6, SignalKind::SpiNss, 2},   {pinLine('A', 15), 6, SignalKind::SpiNss, 2},
    {pinLine('B', 3), 6, SignalKind::SpiSck, 2},   {pinLine('B', 4), 6, SignalKind::SpiMiso, 2},
    {pinLine('B', 5), 6, SignalKind::SpiMosi, 2},  {pinLine('C', 10), 6, SignalKind::SpiSck, 2},
    {pinLine('C', 11), 6, SignalKind::SpiMiso, 2}, {pinLine('C', 12), 6, SignalKind::SpiMosi, 2},
    {pinLine('B', 6), 4, SignalKind::I2cScl, 0},   {pinLine('B', 7), 4, SignalKind::I2cSda, 0},
    {pinLine('B', 8), 4, SignalKind::I2cScl, 0},   {pinLine('B', 9), 4, SignalKind::I2cSda, 0},
    {pinLine('B', 10), 4, SignalKind::I2cScl, 1},  {pinLine('B', 11), 4, SignalKind::I2cSda, 1},
    {pinLine('A', 8), 4, SignalKind::I2cScl, 2},   {pinLine('C', 9), 4, SignalKind::I2cSda, 2},
    {pinLine('A', 0), 1, SignalKind::TimCh, timChannel(2, 1)},   {pinLine('A', 0), 1, SignalKind::TimEtr, 1},
    {pinLine('A', 0), 2, SignalKind::TimCh, timChannel(5, 1)},   {pinLine('A', 0), 3, SignalKind::TimEtr, 7},
    {pinLine('A', 1), 1, SignalKind::TimCh, timChannel(2, 2)},   {pinLine('A', 1), 2, SignalKind::TimCh, timChannel(5, 2)},
    {pinLine('A', 2), 1, SignalKind::TimCh, timChannel(2, 3)},   {pinLine('A', 2), 2, SignalKind::TimCh, timChannel(5, 3)},
    {pinLine('A', 2), 3, SignalKind::TimCh, timChannel(9, 1)},   {pinLine('A', 3), 1, SignalKind::TimCh, timChannel(2, 4)},
    {pinLine('A', 3), 2, SignalKind::TimCh, timChannel(5, 4)},   {pinLine('A', 3), 3, SignalKind::TimCh, timChannel(9, 2)},
    {pinLine('A', 5), 1, SignalKind::TimCh, timChannel(2, 1)},   {pinLine('A', 5), 1, SignalKind::TimEtr, 1},
    {pinLine('A', 5), 3, SignalKind::TimChN, timChannel(8, 1)},  {pinLine('A', 6), 1, SignalKind::TimBkin, 0},
    {pinLine('A', 6), 2, SignalKind::TimCh, timChannel(3, 1)},   {pinLine('A', 6), 3, SignalKind::TimBkin, 7},
    {pinLine('A', 6), 9, SignalKind::TimCh, timChannel(13, 1)},  {pinLine('A', 7), 1, SignalKind::TimChN, timChannel(1, 1)},
    {pinLine('A', 7), 2, SignalKind::TimCh, timChannel(3, 2)},   {pinLine('A', 7), 3, SignalKind::TimChN, timChannel(8, 1)},
    {pinLine('A', 7), 9, SignalKind::TimCh, timChannel(14, 1)},  {pinLine('A', 8), 1, SignalKind::TimCh, timChannel(1, 1)},
    {pinLine('A', 9), 1, SignalKind::TimCh, timChannel(1, 2)},   {pinLine('A', 10), 1, SignalKind::TimCh, timChannel(1, 3)},
    {pinLine('A', 11), 1, SignalKind::TimCh, timChannel(1, 4)},  {pinLine('A', 12), 1, SignalKind::TimEtr, 0},
    {pinLine('A', 15), 1, SignalKind::TimCh, timChannel(2, 1)},  {pinLine('A', 15), 1, SignalKind::TimEtr, 1},
    {pinLine('B', 0), 1, SignalKind::TimChN, timChannel(1, 2)},  {pinLine('B', 0), 2, SignalKind::TimCh, timChannel(3, 3)},
    {pinLine('B', 0), 3, SignalKind::TimChN, timChannel(8, 2)},  {pinLine('B', 1), 1, SignalKind::TimChN, timChannel(1, 3)},
    {pinLine('B', 1), 2, SignalKind::TimCh, timChannel(3, 4)},   {pinLine('B', 1), 3, SignalKind::TimChN, timChannel(8, 3)},
    {pinLine('B', 3), 1, SignalKind::TimCh, timChannel(2, 2)},   {pinLine('B', 4), 2, SignalKind::TimCh, timChannel(3, 1)},
    {pinLine('B', 5), 2, SignalKind::TimCh, timChannel(3, 2)},   {pinLine('B', 6), 2, SignalKind::TimCh, timChannel(4, 1)},
    {pinLine('B', 7), 2, SignalKind::TimCh, timChannel(4, 2)},   {pinLine('B', 8), 2, SignalKind::TimCh, timChannel(4, 3)},
    {pinLine('B', 8), 3, SignalKind::TimCh, timChannel(10, 1)},  {pinLine('B', 9), 2, SignalKind::TimCh, timChannel(4, 4)},
    {pinLine('B', 9), 3, SignalKind::TimCh, timChannel(11, 1)},  {pinLine('B', 10), 1, SignalKind::TimCh, timChannel(2, 3)},
    {pinLine('B', 11), 1, SignalKind::TimCh, timChannel(2, 4)},  {pinLine('B', 12), 1, SignalKind::TimBkin, 0},
    {pinLine('B', 13), 1, SignalKind::TimChN, timChannel(1, 1)}, {pinLine('B', 14), 1, SignalKind::TimChN, timChannel(1, 2)},
    {pinLine('B', 14), 3, SignalKind::TimChN, timChannel(8, 2)}, {pinLine('B', 14), 9, SignalKind::TimCh, timChannel(12, 1)},
    {pinLine('B', 15), 1, SignalKind::TimChN, timChannel(1, 3)}, {pinLine('B', 15), 3, SignalKind::TimChN, timChannel(8, 3)},
    {pinLine('B', 15), 9, SignalKind::TimCh, timChannel(12, 2)}, {pinLine('C', 6), 2, SignalKind::TimCh, timChannel(3, 1)},
    {pinLine('C', 6), 3, SignalKind::TimCh, timChannel(8, 1)},   {pinLine('C', 7), 2, SignalKind::TimCh, timChannel(3, 2)},
    {pinLine('C', 7), 3, SignalKind::TimCh, timChannel(8, 2)},   {pinLine('C', 8), 2, SignalKind::TimCh, timChannel(3, 3)},
    {pinLine('C', 8), 3, SignalKind::TimCh, timChannel(8, 3)},   {pinLine('C', 9), 2, SignalKind::TimCh, timChannel(3, 4)},
    {pinLine('C', 9), 3, SignalKind::TimCh, timChannel(8, 4)},   {pinLine('D', 2), 2, SignalKind::TimEtr, 2},
};

constexpr MemoryRange kFlash = {0x08000000u, 0x080FFFFFu};
constexpr MemoryRange kSram = {0x20000000u, 0x20020000u}; // o topo da pilha pode ser o primeiro endereco depois dela
constexpr MemoryRange kCcm = {0x10000000u, 0x10010000u};
