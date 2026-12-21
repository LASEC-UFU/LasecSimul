#pragma once

#include <cstdint>
#include <cstring>
#include <optional>
#include <span>
#include <stdexcept>
#include <vector>

namespace lasecsimul::app {

/** Preserve native packed values exactly; only slice the chronological sample range.
 * `vectorHistory` is LAV2 (row-major, variable-width unsigned channels), otherwise
 * the legacy channel-major analog layout. Caller binds kind/shape to native frame metadata. */
inline std::vector<uint8_t> sliceInstrumentHistory(std::span<const uint8_t> state,bool vectorHistory,
                                                  uint32_t channels,uint32_t first,uint32_t kept,
                                                  uint32_t expectedSamples) {
    const auto invalid=[] {throw std::invalid_argument("historico binario incompativel com metadados");};
    if(channels>32 || first>expectedSamples || kept>expectedSamples-first) invalid();
    if(!vectorHistory) {
        const size_t header=static_cast<size_t>(channels)*8;
        if(!channels || state.size()<header+4) invalid();
        uint32_t count=0;std::memcpy(&count,state.data()+header,4);
        if(count!=expectedSamples || state.size()!=header+4+static_cast<size_t>(count)*16*channels) invalid();
        std::vector<uint8_t> out(header+4+static_cast<size_t>(kept)*16*channels);
        std::memcpy(out.data(),state.data(),header);std::memcpy(out.data()+header,&kept,4);
        for(size_t ch=0;ch<channels;++ch)
            std::memcpy(out.data()+header+4+ch*kept*16,
                        state.data()+header+4+(ch*count+first)*16,static_cast<size_t>(kept)*16);
        return out;
    }
    if(state.size()<16) invalid();
    uint32_t magic=0;uint16_t version=0,countChannels=0;
    std::memcpy(&magic,state.data()+4,4);std::memcpy(&version,state.data()+8,2);std::memcpy(&countChannels,state.data()+10,2);
    if(magic!=0x3256414c || version!=2 || countChannels!=channels) invalid();
    size_t offset=12,rowBytes=8;
    for(uint32_t ch=0;ch<channels;++ch) {
        if(state.size()-offset<14) invalid();
        uint16_t descriptor[6]{};std::memcpy(descriptor,state.data()+offset,12);
        if(descriptor[3]<1 || descriptor[3]>64) invalid();
        const size_t strings=static_cast<size_t>(descriptor[0])+descriptor[1]+descriptor[2];
        if(strings>state.size()-offset-14) invalid();
        offset+=14+strings;rowBytes+=(descriptor[3]+7)/8;
    }
    if(state.size()-offset<4) invalid();
    uint32_t count=0;std::memcpy(&count,state.data()+offset,4);
    if(count!=expectedSamples || (!channels && count) ||
       state.size()-offset-4!=static_cast<size_t>(count)*rowBytes) invalid();
    std::vector<uint8_t> out(offset+4+static_cast<size_t>(kept)*rowBytes);
    std::memcpy(out.data(),state.data(),offset);std::memcpy(out.data()+offset,&kept,4);
    std::memcpy(out.data()+offset+4,state.data()+offset+4+first*rowBytes,static_cast<size_t>(kept)*rowBytes);
    return out;
}

/** Resultado de `filterChannelHistorySince`: o estado no MESMO layout, só com as amostras novas. */
struct FilteredHistory {
    std::vector<uint8_t> bytes;
    /** Timestamp da amostra gravada por último (0 se vazio): menor que `sinceNs` = relógio voltou.
     * Não é o máximo: depois de Parar o Oscope não limpa o buffer, e as amostras novas (t pequeno)
     * entram depois das antigas -- o máximo continuaria sendo o da execução anterior. */
    uint64_t latestNs = 0;
};

/**
 * Janela expandida do Oscope por deltas (docs/54 §5 item 1): em vez do histórico inteiro a cada
 * quadro, só as amostras com timestamp > `sinceNs`. Layout `channelHistory` (o mesmo de
 * `Oscope::getState` e de `decodeInstrumentHistory` na Extension): `channels` doubles (última
 * leitura), uint32 contagem, e por canal `contagem` amostras {uint64 timestampNs, double valor}.
 * Os canais são amostrados juntos, então o corte é o mesmo índice em todos. Estado que não bate com
 * o layout devolve `nullopt` (quem chama manda o estado inteiro, como antes).
 */
inline std::optional<FilteredHistory> filterChannelHistorySince(std::span<const uint8_t> state, uint32_t channels, uint64_t sinceNs) {
    constexpr size_t kSampleBytes = 16;
    const size_t header = static_cast<size_t>(channels) * 8;
    if (channels == 0 || channels > 64 || state.size() < header + 4) return std::nullopt;
    uint32_t count = 0;
    std::memcpy(&count, state.data() + header, 4);
    if (state.size() != header + 4 + static_cast<size_t>(count) * kSampleBytes * channels) return std::nullopt;
    const uint8_t* samples = state.data() + header + 4;
    const auto timestampAt = [&](uint32_t channel, uint32_t index) {
        uint64_t value = 0;
        std::memcpy(&value, samples + (static_cast<size_t>(channel) * count + index) * kSampleBytes, 8);
        return value;
    };
    FilteredHistory result;
    if (count > 0) result.latestNs = timestampAt(0, count - 1);
    // The simulation clock restarts at zero. When the newest retained sample
    // moved behind the caller's cursor, return the new epoch's whole buffer so
    // the caller can replace its previous plot and cursor.
    const bool clockRewound = count > 0 && result.latestNs < sinceNs;
    uint32_t first = 0;
    if (!clockRewound) {
        for (uint32_t index = 0; index < count; ++index) {
            if (timestampAt(0, index) <= sinceNs) first = index + 1;
        }
    }
    const uint32_t kept = count - first;
    result.bytes.resize(header + 4 + static_cast<size_t>(kept) * kSampleBytes * channels);
    std::memcpy(result.bytes.data(), state.data(), header);
    std::memcpy(result.bytes.data() + header, &kept, 4);
    for (uint32_t channel = 0; channel < channels; ++channel)
        std::memcpy(result.bytes.data() + header + 4 + static_cast<size_t>(channel) * kept * kSampleBytes,
                    samples + (static_cast<size_t>(channel) * count + first) * kSampleBytes, static_cast<size_t>(kept) * kSampleBytes);
    return result;
}

} // namespace lasecsimul::app
