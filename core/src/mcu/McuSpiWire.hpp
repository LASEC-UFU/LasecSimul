#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <vector>
#include "lasecsimul/mcu_abi.h"

namespace lasecsimul::mcu {

/** Os bytes que um SPI mestre anunciou sem bordas (mcu_abi.h, drain_spi_bytes) e que ainda passam pelo fio.
 * Quem consome (a sessao) tira do comeco os que terminaram. */
struct McuSpiWire {
    std::vector<LsdnSpiWireByte> bytes;
    size_t delivered = 0;     // bytes[0..delivered) ja' foram entregues aos escravos
    size_t sampledByte = 0;   // a proxima borda que os instrumentos ainda nao viram
    uint32_t sampledEdge = 0; // dela: 0 = o dado posto no inicio do pedaco, 1..2n = as bordas de SCK
    // Os instrumentos deste par de pinos seguem o fio (IComponentModel::onWireLevels), nao o no'.
    bool shown = false;
    bool dataLevel = false;
    uint32_t shownClockPin = LSDN_SPI_WIRE_NO_PIN, shownDataPin = LSDN_SPI_WIRE_NO_PIN;
    uint32_t shownFramePin = LSDN_SPI_WIRE_NO_PIN; // a linha do quadro (o WS do I2S), ABI 3.9

    /** Ficam so' os `keep` primeiros bytes: o que ainda nao saiu nao sai mais. */
    void cut(size_t keep) {
        bytes.resize(std::min(keep, bytes.size()));
        delivered = std::min(delivered, bytes.size());
        if (sampledByte >= bytes.size()) {
            sampledByte = bytes.size();
            sampledEdge = 0;
        }
    }
};

/** Em que ponto do passo a sessao leva os bytes adiante: num evento (sem o lock do Scheduler), numa iteracao
 * do circuito (com ele, num instante que o passo adaptativo ainda pode desfazer), ou com o instante aceito --
 * o unico em que os instrumentos gravam. */
enum class WireMoment { Event, Settle, AcceptedStep };

/** Instante da borda `edge` (0..2*bits) do pedaco. */
inline uint64_t spiWireEdgeNs(const LsdnSpiWireByte& byte, uint32_t edge) {
    return byte.start_ns + (edge * byte.bit_period_ps / 2u + 500u) / 1000u;
}

/** A linha do quadro do pedaco (o WS do I2S, ABI 3.9), ou LSDN_SPI_WIRE_NO_PIN. */
inline uint32_t spiWireFramePin(const LsdnSpiWireByte& byte) {
    return (byte.flags & LSDN_SPI_WIRE_FRAME) != 0 ? byte.rx_seq : LSDN_SPI_WIRE_NO_PIN;
}

/** A borda em que o escravo amostra o ultimo bit. */
inline uint32_t spiWireLastSampling(const LsdnSpiWireByte& byte) {
    return 2u * byte.bits - ((byte.flags & LSDN_SPI_WIRE_CPHA) != 0 ? 0u : 1u);
}

} // namespace lasecsimul::mcu
