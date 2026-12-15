/* O I2C dos STM32 (RM0090, capitulo 27; o mesmo bloco do F1, F2, F4 e L1) visto dos pinos. O mestre faz o que o Core manda,
 * um passo por vez (LSDN_I2C_CORE_*, o motor de I2cWire.hpp); os registradores, os flags e as interrupcoes sao do QEMU
 * (hw/i2c/stm32_i2c.h). O escravo responde sozinho ao endereco e segura SCL ate' o firmware dar o que falta. */
#pragma once

#include <cstdint>
#include <deque>

#include "lasecsimul/adapter/I2cWire.hpp"

namespace stm32 {

// O que o QEMU conta do escravo, STM32_I2C_TELL_*: em base + kI2cTell + 4 * n.
constexpr uint64_t kI2cTell = 0x200;
enum I2cTell : uint32_t { kI2cMode, kI2cSlaveMode, kI2cGo, kI2cSend, kI2cRead, kI2cTells };
constexpr uint32_t kI2cModePe = 1u << 24, kI2cModeAck = 1u << 25, kI2cModeGeneralCall = 1u << 26, kI2cModeNoStretch = 1u << 27,
                   kI2cModeArmed = 1u << 28;
// Onde ele ouve os eventos kI2cSlave*.
constexpr uint64_t kI2cHeard = 0x300;

struct I2c : lasecsimul::adapter::I2cWire {
    bool enabled = false;      // CR1.PE
    bool armed = false;        // um endereco nosso interrompe o firmware
    bool addressRead = false;  // o firmware limpou ADDR: SCL pode seguir

    I2c() {
        waitLimitNs = 0;       // nao desiste de um SCL preso
        sReports = 0x3FE;
        sAfterAck = true;      // ADDR e RXNE sobem no fim do ACK
        sStretchWrites = true;
        sRxRoom = 1;           // DR e o registrador de deslocamento
    }
};

// O escravo segura SCL: ja' tem com que seguir?
inline void i2cGoOn(I2c& i2c, uint64_t nowNs) {
    if (!i2c.sStretched || !i2c.addressRead) return;
    if (i2c.sPhase == lasecsimul::adapter::I2cSlavePhase::Transmit ? i2c.sTx.empty() : i2c.sRxHeld > i2c.sRxRoom) return;
    lasecsimul::adapter::i2cSlaveUnstretch(i2c, nowNs);
}

inline void i2cSetMode(I2c& i2c, uint32_t mode, uint64_t nowNs) {
    constexpr uint16_t kNone = lasecsimul::adapter::I2cWire::kNoAddress;
    const bool tenBits = (mode & 0x8000u) != 0;
    i2c.enabled = i2c.slaveMode = (mode & kI2cModePe) != 0;
    i2c.armed = (mode & kI2cModeArmed) != 0;
    i2c.sAck = (mode & kI2cModeAck) != 0;
    i2c.sStretchEn = (mode & kI2cModeNoStretch) == 0;
    i2c.sAddresses = {!tenBits && (mode & 0xFEu) != 0 ? static_cast<uint16_t>((mode >> 1) & 0x7Fu) : kNone,
                      (mode & (1u << 16)) != 0 ? static_cast<uint16_t>((mode >> 17) & 0x7Fu) : kNone,
                      (mode & kI2cModeGeneralCall) != 0 ? uint16_t{0} : kNone};
    i2c.sTenBitAddress = tenBits ? static_cast<uint16_t>(mode & 0x3FFu) : kNone;
    if (i2c.enabled) return;
    lasecsimul::adapter::i2cSlaveRelease(i2c, nowNs);
    lasecsimul::adapter::i2cMasterRelease(i2c);
    i2c.busBusy = i2c.addressRead = false;
    i2c.sRxHeld = 0;
    i2c.sTx.clear();
}

inline void i2cTold(I2c& i2c, uint32_t what, uint32_t value, uint64_t nowNs) {
    switch (what) {
    case kI2cMode:
    case kI2cSlaveMode: return i2cSetMode(i2c, value, nowNs);
    case kI2cGo: i2c.addressRead = true; break;
    case kI2cSend: i2c.sTx.assign(1, static_cast<uint8_t>(value)); break;
    case kI2cRead: i2c.sRxHeld -= i2c.sRxHeld ? 1u : 0u; break;
    default: return;
    }
    i2cGoOn(i2c, nowNs);
}

// O proximo evento do escravo para o QEMU, ja' com o efeito dele aqui.
inline uint32_t i2cTakeEvent(I2c& i2c) {
    const uint32_t event = i2c.sEvents.front();
    i2c.sEvents.pop_front();
    const uint32_t kind = (event >> 8) & 15u;
    if (kind == lasecsimul::adapter::kI2cSlaveAddressed || kind == lasecsimul::adapter::kI2cSlaveMasterNack) i2c.sTx.clear();
    if (kind == lasecsimul::adapter::kI2cSlaveAddressed) i2c.addressRead = false;
    return event;
}

// As linhas passaram a vir de outros pinos (ou de nenhum: em alto). Nao e' uma borda.
inline void i2cRouteInputs(I2c& i2c, bool scl, bool sda, uint64_t nowNs) {
    i2c.sclInput = scl;
    i2c.sdaInput = sda;
    lasecsimul::adapter::i2cLineFreed(i2c, nowNs);
}

} // namespace stm32
