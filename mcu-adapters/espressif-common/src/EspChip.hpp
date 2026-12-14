/* O que muda de um chip da familia ESP32 para outro, do lado dos pads.
 *
 * EspAdapter.cpp tem os motores (UART, SPI, I2C, LEDC, RMT, PCNT, MCPWM, TWAI, ADC...), o IO_MUX, a GPIO matrix, os
 * pads de RTC, o mapa de pinos e a conversa com o Core: e' o mesmo para todos. O QEMU de cada chip traduz os
 * registradores dele para os do motor (hw/i2c/esp_i2c_v2.c, por exemplo) e manda o endereco do periferico naquele
 * chip mais o registrador do motor.
 *
 * Um chip novo e' uma pasta mcu-adapters/<fabricante>-<chip> com:
 *   chip.hpp       as tabelas: enderecos, quantos pads, as funcoes do IO_MUX, os sinais da GPIO matrix, os pads de
 *                  RTC e os canais de ADC (o modelo e' o de qualquer um dos que ja' existem);
 *   CMakeLists.txt tres linhas, que incluem ../espressif-common/adapter.cmake;
 *   mcu.lsdevice   o manifesto.
 * Do lado do QEMU, as mesmas tabelas estao em EspVnextMap e EspPadsConfig (include/hw/misc/esp_vnext.h, esp_pads.h). */
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

enum class SignalKind : uint8_t {
    None,
    RawGpio,
    UartRx,
    UartTx,
    I2cScl,
    I2cSda,
    SpiClk,
    SpiMiso,
    SpiMosi,
    SpiCs,     // indice = controlador * kSpiCsPerHost + CS
    Ledc,
    Rmt,
    PcntInput, // indice = unidade * 4 + entrada (0/1 sinal do canal 0/1, 2/3 controle do canal 0/1)
    McpwmOut,  // indice = unidade * 6 + operador * 2 + gerador (A 0, B 1)
    McpwmIn,   // indice = unidade * 9 + entrada (SYNC0-2, F0-2, CAP0-2)
    TwaiTx,
    TwaiRx,
    TwaiBusOff, // TWAI_BUS_OFF_ON: alto com o no' no barramento, baixo em bus off (bus_off_on do OpenCores)
    RmtIn,      // RMT_SIG_IN0..7 (o receptor do canal)
    I2sBck,     // indice = unidade * 2 + metade (0 TX, 1 RX mestre)
    I2sWs,      // idem
    I2sData,    // indice = unidade: o dado que sai (TX)
};

struct SignalDesc {
    SignalKind kind = SignalKind::None;
    uint32_t index = 0;
    constexpr bool operator==(const SignalDesc&) const = default;
};

constexpr uint32_t kSpiCsPerHost = 8;
constexpr SignalDesc spiCs(uint32_t host, uint32_t cs) { return {SignalKind::SpiCs, host * kSpiCsPerHost + cs}; }

// `count` sinais seguidos da GPIO matrix a partir de `func`, com indices seguidos a partir de `signal.index`.
struct MatrixRange {
    uint32_t func;
    uint32_t count;
    SignalDesc signal;
};

// A funcao `func` do IO_MUX do pad `gpio` e' um sinal de periferico, sem passar pela GPIO matrix. As funcoes que
// nao estao na tabela: a da GPIO matrix e as que sao o proprio GPIO (ver ioMuxIsGpio), ou nada que este adaptador
// modele (flash, JTAG, SDIO).
struct IoMuxFunction {
    uint32_t gpio;
    uint32_t func;
    SignalDesc signal;
};

// O pad no dominio do RTC (ver padRouteRefresh em EspAdapter.cpp): o registrador dele no RTC_IO e os bits de MUX_SEL,
// RUE e RDE (0xFF: o pad nao tem pull).
struct RtcPadDesc {
    uint8_t gpio;
    uint8_t rtc; // numero do GPIO de RTC
    uint8_t offset;
    uint8_t mux, rue, rde;
};

// Um registrador com o seu valor de reset.
struct RegisterReset {
    uint32_t offset, value;
};

template <size_t N>
constexpr std::array<SignalDesc, 256> matrixTable(const std::array<MatrixRange, N>& ranges) {
    std::array<SignalDesc, 256> table{};
    for (const MatrixRange& r : ranges)
        for (uint32_t i = 0; i < r.count; ++i) table[r.func + i] = {r.signal.kind, r.signal.index + i};
    return table;
}

#include "chip.hpp" // o do chip: a pasta dele esta' no caminho de inclusao
