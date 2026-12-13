#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <vector>
#include "lasecsimul/IComponentModel.hpp"
#include "lasecsimul/Types.hpp"

namespace lasecsimul::mcu {

/** SCL e SDA de um barramento I2C cujas transferencias vao direto ao dispositivo (SimulationSession::
 * resolveI2cTransferUnlocked), reconstruidos para os instrumentos: o circuito nao ve essas bordas. Os mesmos
 * tempos que o periferico cobra do firmware: um periodo de START, nove por byte, um de STOP. */
struct McuI2cWire {
    std::vector<IComponentModel::WireLevels> levels; // crescente no tempo; clock = SCL, data = SDA
    size_t next = 0;       // o primeiro que os instrumentos ainda nao viram
    bool shown = false;    // eles seguem o fio (IComponentModel::onWireLevels), nao o no'
    bool held = false;     // a transferencia terminou sem STOP: SCL fica baixo ate' a proxima
    uint32_t clockPin = UINT32_MAX, dataPin = UINT32_MAX;

    bool idle() const { return levels.empty() && !shown && !held; }

    /** Poe no fio a transferencia que comeca em `startNs`. `rx`: os bytes que o dispositivo devolveu. */
    void append(const I2cTransfer& transfer, const I2cTransferResult& result, bool wireStop, bool lastReadNack,
                uint64_t startNs) {
        const uint64_t period = std::max<uint64_t>(transfer.periodNs, 4), quarter = period / 4;
        uint64_t at = levels.empty() ? startNs : std::max(startNs, levels.back().timestampNs);
        const auto put = [this](uint64_t ns, bool scl, bool sda) {
            if (!levels.empty() && levels.back().timestampNs >= ns) levels.back() = {levels.back().timestampNs, scl, sda};
            else levels.push_back({ns, scl, sda});
        };
        // O dado muda um quarto de periodo depois de SCL descer, e SCL fica alto meio periodo.
        const auto bit = [&](bool high) {
            put(at, false, high);
            put(at + quarter, true, high);
            put(at + 3 * quarter, false, high);
            at += period;
        };
        bool nack = false;
        const auto byte = [&](uint8_t value, bool acknowledged) {
            for (int i = 7; i >= 0; --i) bit(((value >> i) & 1u) != 0);
            bit(!acknowledged);
        };
        if (transfer.start) {
            put(at, !held, true);
            put(at + quarter, true, true);
            put(at + 2 * quarter, true, false);
            put(at + 3 * quarter, false, false);
            at += period;
            held = true;
            byte(static_cast<uint8_t>((transfer.address << 1) | (transfer.read ? 1u : 0u)), result.addressAck);
        }
        if (!held) return; // so' o STOP de um barramento que ja' esta' livre
        nack = !result.addressAck && (transfer.start || transfer.txSize != 0);
        // O mestre para no primeiro byte sem confirmacao e solta o barramento com STOP.
        for (uint32_t i = 0; !nack && i < transfer.txSize; ++i) {
            nack = i == result.firstNack;
            byte(transfer.txData[i], !nack);
        }
        if (!nack && transfer.read) {
            const uint32_t received = std::min(result.rxSize, transfer.rxSize);
            for (uint32_t i = 0; i < transfer.rxSize; ++i)
                byte(i < received && transfer.rxData ? transfer.rxData[i] : 0xFF, !(lastReadNack && i + 1 == transfer.rxSize));
        }
        at += result.stretchNs;
        if (wireStop || nack) {
            put(at, false, false);
            put(at + quarter, true, false);
            put(at + 2 * quarter, true, true);
            held = false;
        } else {
            put(at, false, true); // SDA solto entre uma lista de comandos e a seguinte
        }
    }

    /** Reset do chip em `nowNs`: o que ainda nao saiu nao sai mais, e o barramento fica solto. */
    void cut(uint64_t nowNs) {
        while (!levels.empty() && levels.back().timestampNs > nowNs) levels.pop_back();
        next = std::min(next, levels.size());
        held = false;
    }
};

} // namespace lasecsimul::mcu
