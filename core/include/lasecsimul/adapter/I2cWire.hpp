#pragma once
/* O I2C no fio, igual para qualquer MCU: o motor mestre (START, byte, ACK, STOP, um passo por borda) e o escravo que
 * acompanha as bordas dos pads. Os registradores, a FIFO e as interrupcoes sao do QEMU; o adaptador do chip liga este
 * motor aos pads e aos registradores que chegam espelhados. Ver UartWire.hpp e SpiWire.hpp. */

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <deque>

#include "lasecsimul/adapter/WireTime.hpp"
#include "lasecsimul/mcu_abi.h"

namespace lasecsimul::adapter {

// 400 kHz ate' o guest configurar o clock.
constexpr uint64_t kI2cDefaultHalfPeriodNs = 1'250;

/* Cada fase e' UMA borda de SCL ou SDA, avancada por despertar. O START e o START repetido sao a mesma coisa no fio (SDA
 * cai com SCL alto); o repetido antes solta SDA e sobe SCL. */
enum class I2cPhase : uint8_t {
    Idle,             // sem operacao: o barramento livre, ou SCL seguro baixo `held` ate' a proxima
    RestartClockHigh, // SCL baixo, SDA ja solta -- proximo sobe SCL
    StartFall,        // as duas altas -- proximo desce SDA: START
    StartSettle,      // SDA baixa -- proximo desce SCL: o barramento e' do mestre
    WriteBitSetup,    // SCL baixo, SDA com o bit -- proximo sobe SCL
    WriteBitHold,     // SCL alto -- proximo desce SCL
    WriteBitChange,   // SCL ja baixo -- proximo troca SDA pelo bit seguinte, ou a solta para o ACK
    WriteAckSetup,    // SDA solta -- proximo sobe SCL
    WriteAckHold,     // SCL alto -- proximo amostra o ACK e desce SCL
    WriteAckRelease,  // SCL ja baixo -- proximo retoma SDA
    ReadBitSetup,     // SDA do escravo -- proximo sobe SCL
    ReadBitHold,      // SCL alto -- proximo amostra o bit e desce SCL
    ReadAckDrive,     // SCL ja baixo -- proximo dirige ACK ou NACK
    ReadAckSetup,     // ACK em SDA -- proximo sobe SCL
    ReadAckHold,      // SCL alto -- proximo desce SCL: o byte acabou
    ReadAckRelease,   // SCL ja baixo -- proximo solta SDA
    StopSetup,        // SCL e SDA baixos -- proximo sobe SCL
    StopRise,         // SCL alto -- proximo sobe SDA: STOP
};

enum class I2cOpKind : uint8_t { Restart = LSDN_I2C_OP_RESTART, Write = LSDN_I2C_OP_WRITE, Read = LSDN_I2C_OP_READ, Stop = LSDN_I2C_OP_STOP };
struct I2cOp {
    I2cOpKind kind;
    uint8_t byte = 0;
    bool nack = false;        // Read: o mestre responde NACK (o ultimo byte de uma leitura)
    bool record = false;      // o resultado vai a `results`
    bool abortOnNack = false; // Write: sem ACK, o resto da transacao vira um STOP (o ACK_CHECK_EN do ESP)
};

// O que o escravo ve, para o QEMU: [7:0] byte, [11:8] um destes, bit 12 R/W do endereco, [17:16] qual dos enderecos.
enum : uint32_t {
    kI2cSlaveRx = 1,
    kI2cSlaveAddressed = 2,
    kI2cSlaveStop = 3,       // STOP, ou um novo START, de uma transacao nossa; [15:13] I2cWire::sLastState
    kI2cSlaveTxTaken = 4,    // o byte saiu da fila para o fio
    kI2cSlaveStretch = 5,    // SCL seguro; bit 12 a causa
    kI2cSlaveMasterNack = 6, // o mestre nao quer mais bytes
    kI2cSlaveUnderrun = 7,   // era a vez de um byte que nao havia, sem segurar SCL
    kI2cSlaveBusBusy = 8,    // START de outro mestre
    kI2cSlaveBusFree = 9,    // o STOP dele
};
enum : uint32_t { kI2cStretchMasterRead = 0, kI2cStretchTxEmpty = 1 };
enum class I2cSlavePhase : uint8_t { Idle, Address, AddressLow, Receive, Transmit, Ignore };

struct I2cWire {
    // Os pads, como o adaptador os roteia. Dreno aberto: um nivel alto so' solta a linha.
    bool sclInput = true, sdaInput = true;
    bool sclOutputLevel = true, sdaOutputLevel = true;
    bool sclOutputEnabled = false, sdaOutputEnabled = false;

    // ---- Mestre
    std::deque<I2cOp> pendingOps;
    I2cOp currentOp{I2cOpKind::Stop};
    I2cPhase phase = I2cPhase::Idle;
    uint8_t bitIndex = 0, shiftByte = 0;
    bool pendingNack = false;
    bool lastAck = false;     // o ultimo ACK visto numa escrita
    uint8_t lastReadByte = 0;
    bool held = false;        // entre o START e o STOP: SCL e' deste mestre
    bool busBusy = false;     // START visto nos pads sem o STOP
    uint64_t lowNs = kI2cDefaultHalfPeriodNs, highNs = kI2cDefaultHalfPeriodNs;
    uint64_t dueNs = LSDN_QEMU_MODULE_NO_WAKEUP;
    uint64_t sclFellNs = 0;   // quando o mestre baixou SCL
    uint64_t freeNs = 0;      // um START novo so' daqui em diante (t_BUF)
    // O mestre espera uma linha que soltou e alguem segura: desde quando, 0 se nao espera. Ao fim de `waitLimitNs`
    // ele segue mesmo assim (um barramento sem pull-up, no controlador que desiste); 0: espera sempre.
    uint64_t waitSinceNs = 0;
    uint64_t waitLimitNs = 13'000'000;
    std::deque<uint32_t> results; // das operacoes com `record`: ver LSDN_I2C_CORE_RESULT

    // ---- Escravo
    bool slaveMode = false;
    // Os enderecos a que responde, de 7 bits (kNoAddress: nenhum) e o de 10.
    static constexpr uint16_t kNoAddress = 0xFFFF;
    std::array<uint16_t, 3> sAddresses{kNoAddress, kNoAddress, kNoAddress};
    uint16_t sTenBitAddress = kNoAddress;
    bool sAck = true;             // responde ao endereco e confirma os bytes
    uint32_t sReports = 0x3E;     // um bit por evento kI2cSlave*
    bool sAfterAck = false;       // o endereco e o byte recebido vao ao QEMU no fim do ACK, nao no 8o bit
    uint64_t sdaHoldNs = 0;
    I2cSlavePhase sPhase = I2cSlavePhase::Idle;
    uint8_t sClocks = 0;          // subidas de SCL neste byte (9 com o ACK)
    uint8_t sShift = 0, sTxByte = 0xFF;
    bool sRead = false;           // o mestre le (R/W do endereco)
    bool sAddressed = false;      // a transacao em curso e' conosco
    bool sTenBitSelected = false; // o endereco de 10 bits ja' foi visto nesta transacao
    bool sAcked = false, sMasterAck = true;
    uint8_t sMatched = 0;         // qual dos enderecos
    uint8_t sLastState = 0;       // 2 ACK do endereco, 5 ACK do dado, 6 espera o ACK (o SCL_MAIN_STATE_LAST do ESP)
    bool sSdaLow = false;         // o nivel que SDA toma em sSdaDueNs
    uint64_t sSdaDueNs = LSDN_QEMU_MODULE_NO_WAKEUP, sSclDueNs = LSDN_QEMU_MODULE_NO_WAKEUP;
    std::deque<uint8_t> sTx;      // o que o firmware ja' deu para o mestre ler
    // Segurar SCL baixo depois do ACK (clock stretching) ate' i2cSlaveUnstretch().
    bool sStretchEn = false, sStretched = false;
    bool sStretchWrites = false;  // tambem quando o mestre vai escrever
    uint32_t sRxHeld = 0, sRxRoom = UINT32_MAX; // bytes recebidos que o firmware nao leu; com mais do que isto, segura
    std::deque<uint32_t> sEvents;

    bool busy() const { return !pendingOps.empty() || phase != I2cPhase::Idle; }
    bool masterActive() const { return held || phase != I2cPhase::Idle; }
    void setPeriod(uint64_t periodNs, uint64_t low = 0) {
        lowNs = std::max<uint64_t>(low && low < periodNs ? low : periodNs / 2u, 2);
        highNs = std::max<uint64_t>(periodNs > lowNs ? periodNs - lowNs : 1, 1);
    }
};

inline bool i2cSlaveTraceEnabled() {
    static const bool enabled = [] {
        const char* value = std::getenv("LASECSIMUL_I2C_SLAVE_TRACE");
        return value && *value && value[0] != '0';
    }();
    return enabled;
}

inline uint64_t i2cNextDueNs(const I2cWire& i2c) { return std::min({i2c.dueNs, i2c.sSdaDueNs, i2c.sSclDueNs}); }

// ------------------------------------------------------------------------------------------------ escravo

inline void i2cSlaveEvent(I2cWire& i2c, uint32_t event, uint64_t nowNs) {
    if (((i2c.sReports >> ((event >> 8) & 15u)) & 1u) == 0) return;
    i2c.sEvents.push_back(event);
    if (i2cSlaveTraceEnabled())
        std::fprintf(stderr, "[I2C-SLAVE] t=%llu event=%u byte=0x%02x word=0x%x\n", static_cast<unsigned long long>(nowNs),
                     (event >> 8) & 0xFu, event & 0xFFu, event);
}

// SDA do escravo depois de SDA_HOLD (no minimo 50 ns: SCL e SDA nao mudam no mesmo solve).
inline void i2cSlaveDriveSda(I2cWire& i2c, bool low, uint64_t nowNs) {
    i2c.sSdaLow = low;
    i2c.sSdaDueNs = addDelayNs(nowNs, std::max<uint64_t>(i2c.sdaHoldNs, 50));
}

/* O primeiro bit do proximo byte que o mestre le. Sem byte: o barramento fica em alto. */
inline void i2cSlaveLoadByte(I2cWire& i2c, uint64_t nowNs) {
    if (i2c.sTx.empty()) {
        i2c.sTxByte = 0xFF;
        i2cSlaveEvent(i2c, kI2cSlaveUnderrun << 8, nowNs);
    } else {
        i2c.sTxByte = i2c.sTx.front();
        i2c.sTx.pop_front();
        i2cSlaveEvent(i2c, i2c.sTxByte | (kI2cSlaveTxTaken << 8), nowNs);
    }
    i2cSlaveDriveSda(i2c, (i2c.sTxByte & 0x80u) == 0, nowNs);
}

/* O escravo segura SCL baixo (o mestre acabou de baixa-lo) e avisa o firmware com a causa. */
inline void i2cSlaveStretch(I2cWire& i2c, uint32_t cause, uint64_t nowNs) {
    i2c.sStretched = true;
    i2c.sclOutputEnabled = true;
    i2c.sclOutputLevel = false;
    i2c.sSclDueNs = LSDN_QEMU_MODULE_NO_WAKEUP;
    i2cSlaveDriveSda(i2c, false, nowNs);
    i2cSlaveEvent(i2c, (kI2cSlaveStretch << 8) | (cause << 12), nowNs);
}

/* O escravo larga SCL 250 ns (o tempo de setup do dado) depois de por SDA. */
inline void i2cSlaveUnstretch(I2cWire& i2c, uint64_t nowNs) {
    i2c.sStretched = false;
    if (i2c.sPhase == I2cSlavePhase::Transmit) i2cSlaveLoadByte(i2c, nowNs);
    const uint64_t sdaNs = i2c.sSdaDueNs == LSDN_QEMU_MODULE_NO_WAKEUP ? nowNs : i2c.sSdaDueNs;
    i2c.sSclDueNs = addDelayNs(sdaNs, 250);
}

/* O escravo larga as linhas (desligado, resetado, ou o mestre se foi). */
inline void i2cSlaveRelease(I2cWire& i2c, uint64_t nowNs) {
    i2c.sPhase = I2cSlavePhase::Idle;
    i2c.sAddressed = i2c.sTenBitSelected = false;
    if (i2c.sSdaLow) i2cSlaveDriveSda(i2c, false, nowNs);
    if (i2c.sStretched) {
        i2c.sStretched = false;
        i2c.sclOutputEnabled = false;
    }
}

/* O byte de endereco em sShift e' para nos? */
inline bool i2cSlaveMatch(I2cWire& i2c) {
    if (!i2c.sAck || i2c.masterActive()) return false;
    const uint8_t byte = i2c.sShift;
    if (i2c.sTenBitAddress != I2cWire::kNoAddress && (byte & 0xF8u) == 0xF0u &&
        ((byte >> 1) & 3u) == ((i2c.sTenBitAddress >> 8) & 3u)) {
        if ((byte & 1u) != 0 && !i2c.sTenBitSelected) return false;
        i2c.sRead = (byte & 1u) != 0;
        i2c.sMatched = 0;
        return true;
    }
    for (size_t i = 0; i < i2c.sAddresses.size(); ++i) {
        if (i2c.sAddresses[i] != (byte >> 1)) continue;
        i2c.sRead = (byte & 1u) != 0;
        i2c.sMatched = static_cast<uint8_t>(i);
        return true;
    }
    return false;
}

inline void i2cSlaveAddressed(I2cWire& i2c, uint64_t nowNs) {
    i2c.sAddressed = true;
    i2c.sLastState = 2;
    i2cSlaveEvent(i2c, (kI2cSlaveAddressed << 8) | (i2c.sRead ? 1u << 12 : 0u) | (uint32_t(i2c.sMatched) << 16), nowNs);
}

/* A descida de SCL que fecha um byte e o seu ACK: o que vem a seguir. */
inline void i2cSlaveByteDone(I2cWire& i2c, uint64_t nowNs) {
    i2c.sClocks = 0;
    const bool address = i2c.sPhase == I2cSlavePhase::Address || i2c.sPhase == I2cSlavePhase::AddressLow;
    if (address && i2c.sPhase == I2cSlavePhase::Address && !i2c.sRead && (i2c.sShift & 0xF8u) == 0xF0u &&
        i2c.sTenBitAddress != I2cWire::kNoAddress) {
        i2c.sPhase = I2cSlavePhase::AddressLow; // o resto do endereco de 10 bits
        i2cSlaveDriveSda(i2c, false, nowNs);
        return;
    }
    if (address) {
        if (i2c.sAfterAck) i2cSlaveAddressed(i2c, nowNs);
        i2c.sPhase = i2c.sRead ? I2cSlavePhase::Transmit : I2cSlavePhase::Receive;
        if (i2c.sStretchEn && (i2c.sRead || i2c.sStretchWrites)) i2cSlaveStretch(i2c, kI2cStretchMasterRead, nowNs);
        else if (i2c.sRead) i2cSlaveLoadByte(i2c, nowNs);
        else i2cSlaveDriveSda(i2c, false, nowNs);
        return;
    }
    if (i2c.sPhase == I2cSlavePhase::Receive) {
        if (i2c.sAfterAck) i2cSlaveEvent(i2c, i2c.sShift | (kI2cSlaveRx << 8), nowNs);
        if (i2c.sRxHeld != UINT32_MAX) ++i2c.sRxHeld;
        if (!i2c.sAcked) i2c.sPhase = I2cSlavePhase::Ignore;
        if (i2c.sStretchEn && i2c.sRxRoom != UINT32_MAX && i2c.sRxHeld > i2c.sRxRoom) i2cSlaveStretch(i2c, kI2cStretchMasterRead, nowNs);
        else i2cSlaveDriveSda(i2c, false, nowNs);
        return;
    }
    if (!i2c.sMasterAck) { // a leitura acabou: espera o STOP
        i2c.sPhase = I2cSlavePhase::Ignore;
        i2cSlaveEvent(i2c, kI2cSlaveMasterNack << 8, nowNs);
    } else if (i2c.sStretchEn && i2c.sTx.empty()) {
        i2cSlaveStretch(i2c, kI2cStretchTxEmpty, nowNs);
    } else {
        i2cSlaveLoadByte(i2c, nowNs);
    }
}

/* Uma borda de SCL ou SDA nos pads, com os niveis de antes. */
inline void i2cSlaveEdge(I2cWire& i2c, bool sclBefore, bool sdaBefore, uint64_t nowNs) {
    const bool scl = i2c.sclInput, sda = i2c.sdaInput;
    if (scl && sclBefore && sda != sdaBefore) {
        if (!i2c.masterActive()) i2cSlaveEvent(i2c, (sda ? kI2cSlaveBusFree : kI2cSlaveBusBusy) << 8, nowNs);
        if (!sda) { // START ou START repetido
            i2c.sPhase = I2cSlavePhase::Address;
            i2c.sClocks = 0;
            i2c.sShift = 0;
        } else { // STOP
            if (i2c.sAddressed)
                i2cSlaveEvent(i2c, (kI2cSlaveStop << 8) | (uint32_t(i2c.sLastState) << 13) | (i2c.sRead ? 1u << 12 : 0), nowNs);
            i2c.sAddressed = i2c.sTenBitSelected = false;
            i2c.sPhase = I2cSlavePhase::Idle;
        }
        if (i2c.sSdaLow) i2cSlaveDriveSda(i2c, false, nowNs);
        return;
    }
    if (scl == sclBefore) return;
    const bool receiving = i2c.sPhase == I2cSlavePhase::Address || i2c.sPhase == I2cSlavePhase::AddressLow ||
                           i2c.sPhase == I2cSlavePhase::Receive;
    if (!receiving && i2c.sPhase != I2cSlavePhase::Transmit) return;
    if (scl) { // subida: amostra
        ++i2c.sClocks;
        if (!receiving) {
            if (i2c.sClocks == 9) {
                i2c.sMasterAck = !sda;
                i2c.sLastState = 6;
            }
            return;
        }
        if (i2c.sClocks <= 8) i2c.sShift = static_cast<uint8_t>((i2c.sShift << 1) | (sda ? 1u : 0u));
        if (i2c.sClocks != 8) return;
        if (i2c.sPhase == I2cSlavePhase::Receive) {
            i2c.sAcked = i2c.sAck;
            i2c.sLastState = 5;
            if (!i2c.sAfterAck) i2cSlaveEvent(i2c, i2c.sShift | (kI2cSlaveRx << 8), nowNs);
            return;
        }
        if (i2c.sPhase == I2cSlavePhase::AddressLow) {
            i2c.sAcked = i2c.sShift == (i2c.sTenBitAddress & 0xFFu);
            i2c.sTenBitSelected = i2c.sAcked;
        } else {
            i2c.sAcked = i2cSlaveMatch(i2c);
        }
        if (!i2c.sAcked) {
            i2c.sPhase = I2cSlavePhase::Ignore; // outro endereco: ate' o proximo START
            return;
        }
        if (!i2c.sAfterAck) i2cSlaveAddressed(i2c, nowNs);
        return;
    }
    // descida: dirige o proximo bit
    if (i2c.sClocks == 9) {
        i2cSlaveByteDone(i2c, nowNs);
    } else if (receiving) {
        if (i2c.sClocks == 8) i2cSlaveDriveSda(i2c, i2c.sAcked, nowNs);
    } else if (i2c.sClocks >= 1 && i2c.sClocks <= 7) {
        i2cSlaveDriveSda(i2c, ((i2c.sTxByte >> (7 - i2c.sClocks)) & 1u) == 0, nowNs);
    } else if (i2c.sClocks == 8) {
        i2cSlaveDriveSda(i2c, false, nowNs); // o ACK e' do mestre
    }
}

// ------------------------------------------------------------------------------------------------- mestre

/* SCL e SDA nao podem mudar no mesmo solve: a ordem entre dois nos nao e' garantida. Um quarto do tempo baixo separa a
 * descida de SCL da troca de SDA, sem mudar o periodo. */
inline uint64_t i2cEdgeSettleNs(const I2cWire& i2c) { return std::max<uint64_t>(1, i2c.lowNs / 4u); }

inline void i2cRecord(I2cWire& i2c, uint32_t word) {
    if (i2c.currentOp.record) i2c.results.push_back(word | (static_cast<uint32_t>(i2c.currentOp.kind) << 9));
}

/* Outro mestre, ou um escravo, segura a linha que este soltou: a fase espera que ela suba (i2cInputAt). */
inline bool i2cLineHeld(I2cWire& i2c, uint64_t nowNs) {
    const bool start = i2c.phase == I2cPhase::StartFall && !i2c.held;
    if (i2c.sclInput && (!start || (i2c.sdaInput && !i2c.busBusy))) {
        i2c.waitSinceNs = 0;
        return false;
    }
    if (i2c.waitSinceNs && i2c.waitLimitNs && nowNs - i2c.waitSinceNs >= i2c.waitLimitNs) {
        i2c.waitSinceNs = 0;
        return false;
    }
    if (!i2c.waitSinceNs) i2c.waitSinceNs = std::max<uint64_t>(nowNs, 1);
    i2c.dueNs = i2c.waitLimitNs ? addDelayNs(i2c.waitSinceNs, i2c.waitLimitNs) : LSDN_QEMU_MODULE_NO_WAKEUP;
    return true;
}

/* O mestre esperava uma linha que subiu: o tempo alto conta daqui. Se esperava o STOP de outro, o barramento antes descansa
 * (t_BUF), como depois de um STOP dele. */
inline void i2cLineFreed(I2cWire& i2c, uint64_t nowNs) {
    const bool start = i2c.phase == I2cPhase::StartFall;
    if (!i2c.waitSinceNs || !i2c.sclInput || (start && !i2c.sdaInput)) return;
    i2c.waitSinceNs = 0;
    i2c.dueNs = addDelayNs(nowNs, start && !i2c.held ? i2c.lowNs : i2c.highNs);
}

/* O mestre larga o barramento sem STOP: perdeu a arbitragem, foi desligado. */
inline void i2cMasterRelease(I2cWire& i2c) {
    i2c.pendingOps.clear();
    i2c.phase = I2cPhase::Idle;
    i2c.held = false;
    i2c.dueNs = LSDN_QEMU_MODULE_NO_WAKEUP;
    i2c.waitSinceNs = 0;
    i2c.sclOutputEnabled = i2c.sdaOutputEnabled = false;
    i2c.sclOutputLevel = i2c.sdaOutputLevel = true;
}

inline void i2cClockLow(I2cWire& i2c, I2cPhase next, uint64_t nowNs) {
    i2c.sclOutputLevel = false;
    i2c.sclFellNs = nowNs;
    i2c.phase = next;
    i2c.dueNs = addDelayNs(nowNs, i2cEdgeSettleNs(i2c));
}

inline void i2cAdvance(I2cWire& i2c, uint64_t nowNs) {
    switch (i2c.phase) {
        case I2cPhase::StartFall:
        case I2cPhase::WriteBitHold:
        case I2cPhase::WriteAckHold:
        case I2cPhase::ReadBitHold:
        case I2cPhase::ReadAckHold:
        case I2cPhase::StopRise:
            if (i2cLineHeld(i2c, nowNs)) return;
            break;
        default:
            break;
    }
    const uint64_t lowRestNs = i2c.lowNs > i2cEdgeSettleNs(i2c) ? i2c.lowNs - i2cEdgeSettleNs(i2c) : 1;
    const auto clockHigh = [&](I2cPhase next) {
        i2c.sclOutputLevel = true;
        i2c.phase = next;
        i2c.dueNs = addDelayNs(nowNs, i2c.highNs);
    };
    const auto afterSda = [&](I2cPhase next) {
        i2c.phase = next;
        i2c.dueNs = addDelayNs(nowNs, lowRestNs);
    };
    switch (i2c.phase) {
        case I2cPhase::Idle:
            return;
        case I2cPhase::RestartClockHigh:
            return clockHigh(I2cPhase::StartFall);
        case I2cPhase::StartFall:
            i2c.sdaOutputLevel = false;
            i2c.phase = I2cPhase::StartSettle;
            i2c.dueNs = addDelayNs(nowNs, i2c.highNs);
            return;
        case I2cPhase::StartSettle:
            i2c.held = true;
            i2cRecord(i2c, 1u << 8);
            return i2cClockLow(i2c, I2cPhase::Idle, nowNs);

        case I2cPhase::WriteBitSetup:
            return clockHigh(I2cPhase::WriteBitHold);
        case I2cPhase::WriteBitHold:
            if (i2c.sdaOutputLevel && !i2c.sdaInput) { // soltou SDA e outro mestre a segura: a vez e' dele
                i2cRecord(i2c, LSDN_I2C_RESULT_LOST);
                i2cMasterRelease(i2c);
                return;
            }
            ++i2c.bitIndex;
            return i2cClockLow(i2c, I2cPhase::WriteBitChange, nowNs);
        case I2cPhase::WriteBitChange:
            if (i2c.bitIndex < 8) {
                i2c.sdaOutputLevel = (i2c.shiftByte & (0x80u >> i2c.bitIndex)) != 0;
                return afterSda(I2cPhase::WriteBitSetup);
            }
            i2c.sdaOutputEnabled = false; // o ACK e' do escravo
            return afterSda(I2cPhase::WriteAckSetup);
        case I2cPhase::WriteAckSetup:
            return clockHigh(I2cPhase::WriteAckHold);
        case I2cPhase::WriteAckHold:
            i2c.lastAck = !i2c.sdaInput;
            i2cRecord(i2c, i2c.lastAck ? 1u << 8 : 0u);
            if (!i2c.lastAck && i2c.currentOp.abortOnNack) {
                i2c.pendingOps.clear();
                i2c.pendingOps.push_back(I2cOp{I2cOpKind::Stop});
            }
            return i2cClockLow(i2c, I2cPhase::WriteAckRelease, nowNs);

        case I2cPhase::ReadBitSetup:
            return clockHigh(I2cPhase::ReadBitHold);
        case I2cPhase::ReadBitHold:
            i2c.shiftByte = static_cast<uint8_t>((i2c.shiftByte << 1) | (i2c.sdaInput ? 1u : 0u));
            if (++i2c.bitIndex == 8) return i2cClockLow(i2c, I2cPhase::ReadAckDrive, nowNs);
            i2cClockLow(i2c, I2cPhase::ReadBitSetup, nowNs);
            i2c.dueNs = addDelayNs(nowNs, i2c.lowNs);
            return;
        case I2cPhase::ReadAckDrive:
            i2c.sdaOutputEnabled = !i2c.pendingNack;
            i2c.sdaOutputLevel = false;
            return afterSda(I2cPhase::ReadAckSetup);
        case I2cPhase::ReadAckSetup:
            return clockHigh(I2cPhase::ReadAckHold);
        case I2cPhase::ReadAckHold:
            i2c.lastReadByte = i2c.shiftByte;
            i2cRecord(i2c, i2c.shiftByte | (i2c.pendingNack ? 0u : 1u << 8));
            return i2cClockLow(i2c, I2cPhase::ReadAckRelease, nowNs);

        case I2cPhase::WriteAckRelease:
        case I2cPhase::ReadAckRelease:
            i2c.sdaOutputEnabled = true;
            i2c.sdaOutputLevel = true;
            i2c.phase = I2cPhase::Idle;
            i2c.dueNs = LSDN_QEMU_MODULE_NO_WAKEUP;
            return;

        case I2cPhase::StopSetup:
            return clockHigh(I2cPhase::StopRise);
        case I2cPhase::StopRise:
            i2cRecord(i2c, 1u << 8);
            i2c.sdaOutputLevel = true;
            i2c.sclOutputEnabled = i2c.sdaOutputEnabled = false; // o pull-up mantem os niveis
            i2c.held = i2c.busBusy = false;
            i2c.freeNs = addDelayNs(nowNs, i2c.lowNs);
            i2c.phase = I2cPhase::Idle;
            i2c.dueNs = LSDN_QEMU_MODULE_NO_WAKEUP;
            return;
    }
}

/* Comeca a proxima operacao, se o motor esta' livre. */
inline void i2cKick(I2cWire& i2c, uint64_t nowNs) {
    while (i2c.phase == I2cPhase::Idle && i2c.dueNs == LSDN_QEMU_MODULE_NO_WAKEUP && !i2c.pendingOps.empty()) {
        i2c.currentOp = i2c.pendingOps.front();
        i2c.pendingOps.pop_front();
        // SDA muda agora, com SCL ja' baixo; SCL sobe ao fim do tempo baixo.
        const uint64_t riseNs = std::max(addDelayNs(i2c.sclFellNs, i2c.lowNs), addDelayNs(nowNs, i2cEdgeSettleNs(i2c)));
        const auto begin = [&](bool drive, bool level, I2cPhase next) {
            i2c.sdaOutputEnabled = drive;
            i2c.sdaOutputLevel = level;
            i2c.bitIndex = 0;
            i2c.phase = next;
            i2c.dueNs = riseNs;
        };
        switch (i2c.currentOp.kind) {
            case I2cOpKind::Restart:
                i2c.sclOutputEnabled = true;
                begin(true, true, i2c.held ? I2cPhase::RestartClockHigh : I2cPhase::StartFall);
                if (!i2c.held) {
                    i2c.sclOutputLevel = true;
                    i2c.dueNs = std::max(addDelayNs(nowNs, 1), i2c.freeNs);
                }
                return;
            case I2cOpKind::Write:
                i2c.shiftByte = i2c.currentOp.byte;
                i2c.sclOutputEnabled = true;
                return begin(true, (i2c.shiftByte & 0x80u) != 0, I2cPhase::WriteBitSetup); // MSB primeiro
            case I2cOpKind::Read:
                i2c.shiftByte = 0;
                i2c.pendingNack = i2c.currentOp.nack;
                return begin(false, true, I2cPhase::ReadBitSetup); // SDA e' do escravo
            case I2cOpKind::Stop:
                if (i2c.held) return begin(true, false, I2cPhase::StopSetup);
                i2cRecord(i2c, 1u << 8); // o barramento ja' esta' livre
                break;
        }
    }
}

/* O nivel de SCL ou SDA que chega do pad: o mestre amostra dali; o escravo reage a borda. */
inline void i2cInputAt(I2cWire& i2c, uint32_t index, bool scl, bool level, uint64_t nowNs) {
    const bool sclBefore = i2c.sclInput, sdaBefore = i2c.sdaInput;
    if (scl) i2c.sclInput = level;
    else i2c.sdaInput = level;
    if (sclBefore == i2c.sclInput && sdaBefore == i2c.sdaInput) return;
    static int traced = 0;
    if (i2cSlaveTraceEnabled() && i2c.slaveMode && traced < 80) {
        ++traced;
        std::fprintf(stderr, "[I2C-SLAVE] in i2c%u t=%llu scl=%d sda=%d phase=%d clocks=%u\n", index,
                     static_cast<unsigned long long>(nowNs), i2c.sclInput, i2c.sdaInput, static_cast<int>(i2c.sPhase), i2c.sClocks);
    }
    if (!scl && i2c.sclInput) i2c.busBusy = !level; // START, STOP
    if (i2c.slaveMode) i2cSlaveEdge(i2c, sclBefore, sdaBefore, nowNs);
    if (level) i2cLineFreed(i2c, nowNs);
}

/* O despertar do modulo. */
inline void i2cWakeup(I2cWire& i2c, uint64_t nowNs) {
    if (i2c.sSdaDueNs <= nowNs) {
        i2c.sSdaDueNs = LSDN_QEMU_MODULE_NO_WAKEUP;
        i2c.sdaOutputEnabled = i2c.sSdaLow;
        i2c.sdaOutputLevel = false;
    }
    if (i2c.sSclDueNs <= nowNs) {
        i2c.sSclDueNs = LSDN_QEMU_MODULE_NO_WAKEUP;
        i2c.sclOutputEnabled = false;
    }
    if (i2c.dueNs <= nowNs) {
        i2c.dueNs = LSDN_QEMU_MODULE_NO_WAKEUP;
        i2cAdvance(i2c, nowNs);
    }
    i2cKick(i2c, nowNs);
}

// --------------------------------------------------- a transferencia que o Core manda o mestre fazer (LSDN_I2C_CORE_*)

/* true se `offset` e' um destes registradores. */
inline bool i2cCoreWrite(I2cWire& i2c, uint64_t offset, uint64_t value, uint64_t nowNs) {
    const uint32_t data = static_cast<uint32_t>(value);
    switch (offset) {
        case LSDN_I2C_CORE_PERIOD:
            if (data > 0) i2c.setPeriod(data, value >> 32);
            return true;
        case LSDN_I2C_CORE_OP: {
            I2cOp op{static_cast<I2cOpKind>((data >> 8) & 3u), static_cast<uint8_t>(data & 0xFFu), (data & LSDN_I2C_OP_NACK) != 0};
            op.record = (data & LSDN_I2C_OP_REPORT) != 0 || op.kind == I2cOpKind::Write || op.kind == I2cOpKind::Read;
            op.abortOnNack = op.kind == I2cOpKind::Write && (data & LSDN_I2C_OP_ABORT) != 0;
            i2c.pendingOps.push_back(op);
            i2cKick(i2c, nowNs);
            return true;
        }
        case LSDN_I2C_CORE_NACK:
            if (i2c.phase == I2cPhase::Idle && !i2c.pendingOps.empty()) i2c.pendingOps.front().nack = data != 0;
            else i2c.pendingNack = data != 0;
            return true;
        default:
            return false;
    }
}

inline bool i2cCoreRead(I2cWire& i2c, uint64_t offset, uint64_t& value) {
    switch (offset) {
        case LSDN_I2C_CORE_RESULT_COUNT:
            value = i2c.results.size();
            return true;
        case LSDN_I2C_CORE_BUSY:
            value = i2c.busy() ? 1u : 0u;
            return true;
        case LSDN_I2C_CORE_RESULT:
            value = 0;
            if (!i2c.results.empty()) {
                value = i2c.results.front();
                i2c.results.pop_front();
            }
            return true;
        default:
            return false;
    }
}

} // namespace lasecsimul::adapter
