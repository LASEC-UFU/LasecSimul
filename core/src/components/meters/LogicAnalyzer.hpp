#pragma once

#include <memory>
#include "HistoryRetentionGuard.hpp"
#include <algorithm>
#include <array>
#include <cstring>
#include <optional>
#include <string>
#include <vector>
#include <nlohmann/json.hpp>
#include "lasecsimul/IComponentModel.hpp"
#include "lasecsimul/PropertyDefinition.hpp"
#include "simulation/Scheduler.hpp"
#include "InstrumentTunnels.hpp"

namespace lasecsimul::components {

/** Analisador vetorial: os oito pinos físicos legados continuam válidos, mas cada canal de
 * aquisição é uma SignalSubscription explícita e pode ter largura 1..64. */
class LogicAnalyzer final : public IComponentModel {
public:
    static constexpr size_t kChannelCount = 8;
    static constexpr size_t kHistoryCapacity = 1024;
    static constexpr uint32_t kVectorMagic = 0x3256414c; // "LAV2" little-endian

    struct HistoryStats {
        uint64_t totalRecorded=0, overwritten=0, cleared=0, clockRewinds=0, explicitResets=0;
        uint64_t sampleIntervalNs=0, oldestNs=0, latestNs=0;
        uint32_t bufferedSamples=0;
        uint64_t generation=1,fromSeq=0,toSeq=0,sealedToSeq=0;
        uint32_t channels=0;
        bool vectorHistory=true;
    };

    explicit LogicAnalyzer(simulation::Scheduler& scheduler, std::array<Pin, kChannelCount> pins,
                           double thresholdRising, double thresholdFalling)
        : m_scheduler(scheduler), m_pins(std::move(pins)), m_thresholdRising(thresholdRising),
          m_thresholdFalling(thresholdFalling) { resetLegacyChannels(); }

    const char* typeId() const override { return "meters.logic_analyzer"; }
    void setHistoryRetentionGuard(std::shared_ptr<HistoryRetentionGuard> guard) { m_retention=std::move(guard); }
    size_t maximumHistoryStateSize() const {
        size_t header=16;
        for(const auto& channel:m_channels)
            header+=14+channel.channelId.size()+channel.source.size()+
                (channel.label.empty()?channel.source.size():channel.label.size())+32;
        return header+kHistoryCapacity*(8+m_channels.size()*8);
    }
    std::span<Pin> pins() override { return m_pins; }
    std::optional<std::string> fallbackTunnelNameForPin(std::string_view pinId) const override {
        for (size_t channel = 0; channel < kChannelCount; ++channel)
            if (m_pins[channel].id == pinId) return m_tunnelNames[channel];
        return std::nullopt;
    }

    void stamp(MnaMatrixView& matrix) override {
        for (const Pin& pin : m_pins) matrix.addConductanceToGround(pin, kInputConductance);
    }
    /** Cada canal só carrega a própria rede: os oito não juntam as redes que observam num sistema só. */
    bool pinsElectricallyIndependent() const override { return true; }
    void postStep(uint64_t) override {}

    std::vector<SignalSubscription> signalSubscriptions() const override { return m_channels; }
    bool wantsResolvedSignalSample(uint64_t timestampNs) const override {
        return !m_historyClosed && (m_count == 0 || timestampNs < m_lastObservedClockNs ||
               (timestampNs >= m_lastSampleNs && timestampNs - m_lastSampleNs >= m_sampleIntervalNs));
    }

    // Called only after the Scheduler worker has joined. No synthetic row is
    // needed: the last acquired row becomes immutable when acquisition ends.
    void closeHistory() { m_historyClosed = true; }
    bool historyClosed() const { return m_historyClosed; }
    void beginHistory() {
        if (!m_historyClosed) return;
        clearHistory();
        m_lastObservedClockNs = 0;
        // A stopped producer's pin cleanup was excluded from the closed
        // capture. Its previous wire ownership must not mask the new solver.
        m_wired.clear();
        m_historyClosed = false;
    }

    void onResolvedSignalSample(uint64_t timestampNs, std::span<const ResolvedSignal> values) override {
        if (m_historyClosed) return;
        observeClock(timestampNs);
        // A descriptor change must never reinterpret already sealed packed samples.
        const bool layoutChanged=!m_descriptors.empty() && (m_descriptors.size()!=values.size() ||
            !std::equal(m_descriptors.begin(),m_descriptors.end(),values.begin(),[](const auto& prior,const auto& next) {
                const auto& d=next.descriptor;
                return prior.channelId==d.channelId && prior.source==d.source && prior.label==d.label &&
                    prior.kind==d.kind && prior.width==d.width && prior.msb==d.msb && prior.lsb==d.lsb;
            }));
        if(layoutChanged && !values.empty()) clearHistory();
        if (values.empty() || (m_count > 0 &&
            (timestampNs < m_lastSampleNs || timestampNs - m_lastSampleNs < m_sampleIntervalNs))) return;
        if (m_channelStates.size() != values.size()) m_channelStates.assign(values.size(), 0);
        for (size_t channel = 0; channel < values.size(); ++channel) {
            const uint64_t wired = channel < m_wired.size() ? m_wired[channel] : 0;
            uint64_t packed = 0;
            const size_t width = std::min<size_t>(64, values[channel].elements.size());
            for (size_t bit = 0; bit < width; ++bit) {
                const uint64_t mask = uint64_t{1} << bit;
                const bool held = (m_channelStates[channel] & mask) != 0;
                if ((wired & mask) != 0 ? held : levelOf(values[channel].elements[bit], held)) packed |= mask;
            }
            m_channelStates[channel] = packed;
        }
        record(timestampNs);
        publishLastLevels();
        // Atribuição por cima dos descritores atuais (os mesmos a cada amostra até a topologia
        // mudar): as strings reaproveitam a capacidade em vez de serem destruídas e recriadas.
        m_descriptors.resize(values.size());
        for (size_t channel = 0; channel < values.size(); ++channel) m_descriptors[channel] = values[channel].descriptor;
    }

    bool samplesWires(uint32_t) const override { return true; }
    void onWireLevels(const WireSignals& wires) override {
        if (m_historyClosed) return;
        // Wire batches may repeat older edges. Only the actual Core clock
        // identifies an epoch change; an old edge alone must never clear history.
        observeClock(m_scheduler.nowNs());
        m_wired.resize(m_channels.size(), 0);
        if (m_channelStates.size() != m_channels.size()) m_channelStates.assign(m_channels.size(), 0);
        const auto each = [this](std::span<const WireTap> taps, const auto& apply) {
            for (const WireTap& tap : taps)
                if (tap.channel < m_channels.size() && tap.bit < 64) apply(tap.channel, uint64_t{1} << tap.bit);
        };
        for (const std::span<const WireTap> taps : {wires.clockTaps, wires.dataTaps, wires.frameTaps})
            each(taps, [&](uint32_t channel, uint64_t mask) {
                if (wires.levels.empty()) m_wired[channel] &= ~mask;
                else m_wired[channel] |= mask;
            });
        for (const WireLevels& level : wires.levels) {
            const auto put = [&](std::span<const WireTap> taps, bool high) {
                each(taps, [&](uint32_t channel, uint64_t mask) {
                    uint64_t& state = m_channelStates[channel];
                    state = levelOf(high ? wires.highVolts : 0.0, (state & mask) != 0) ? state | mask : state & ~mask;
                });
            };
            put(wires.clockTaps, level.clock);
            put(wires.dataTaps, level.data);
            put(wires.frameTaps, level.frame);
            // Sem os descritores da primeira aquisição (ou depois de trocar os canais) não há o que gravar.
            if (m_descriptors.empty()) continue;
            if (m_count == 0 || (level.timestampNs >= m_lastSampleNs &&
                level.timestampNs - m_lastSampleNs >= m_sampleIntervalNs)) record(level.timestampNs);
            // Uma borda a menos de um intervalo da última amostra (que pode ter vindo do nó, no fim do passo) não some:
            // a última amostra fica com o nível novo. Sem isto o pulso inteiro sumia (um BCK do I2S a cada ~200).
            else if (m_count > 0 && level.timestampNs >= m_lastSampleNs) refreshLastSample();
        }
        publishLastLevels();
    }

    size_t historyStateSize() const {
        size_t needed = sizeof(uint32_t) * 2 + sizeof(uint16_t) * 2;
        for (const SignalDescriptor& d : m_descriptors)
            needed += sizeof(uint16_t) * 6 + sizeof(uint8_t) * 2 + d.channelId.size() + d.label.size() + d.source.size();
        size_t packedBytesPerSample = sizeof(uint64_t);
        for (const SignalDescriptor& d : m_descriptors) packedBytesPerSample += std::max<size_t>(1, (d.width + 7) / 8);
        needed += sizeof(uint32_t) + m_count * packedBytesPerSample;
        return needed;
    }
    /** V2: legacy latest-mask + magic/version + descritores dimensionais + amostras row-major. */
    size_t getState(uint8_t* out, size_t cap) const override {
        const size_t needed=historyStateSize();
        if (cap < needed) return 0;
        size_t offset = 0;
        auto put = [&](const auto& value) { std::memcpy(out + offset, &value, sizeof(value)); offset += sizeof(value); };
        put(m_lastLevels); put(kVectorMagic);
        const uint16_t version = 2;
        const uint16_t channelCount = static_cast<uint16_t>(m_descriptors.size());
        put(version); put(channelCount);
        for (const SignalDescriptor& d : m_descriptors) {
            const uint16_t idLen = static_cast<uint16_t>(d.channelId.size());
            const uint16_t labelLen = static_cast<uint16_t>(d.label.size());
            const uint16_t sourceLen = static_cast<uint16_t>(d.source.size());
            const uint16_t width = d.width;
            const uint16_t msb = static_cast<uint16_t>(d.msb);
            const uint16_t lsb = static_cast<uint16_t>(d.lsb);
            const uint8_t kind = static_cast<uint8_t>(d.kind), reserved = 0;
            put(idLen); put(labelLen); put(sourceLen); put(width); put(msb); put(lsb); put(kind); put(reserved);
            for (const std::string* text : {&d.channelId, &d.label, &d.source}) {
                std::memcpy(out + offset, text->data(), text->size()); offset += text->size();
            }
        }
        const uint32_t sampleCount = static_cast<uint32_t>(m_count); put(sampleCount);
        for (uint32_t i = 0; i < sampleCount; ++i) {
            const Sample& sample = sampleAt(i); put(sample.timestampNs);
            for (size_t channel = 0; channel < m_descriptors.size(); ++channel) {
                const uint64_t value = channel < sample.values.size() ? sample.values[channel] : 0;
                const size_t byteCount = std::max<size_t>(1, (m_descriptors[channel].width + 7) / 8);
                for (size_t byte = 0; byte < byteCount; ++byte) out[offset++] = static_cast<uint8_t>(value >> (byte * 8));
            }
        }
        return offset;
    }
    size_t getTelemetryState(uint8_t* out, size_t cap) const override {
        if (cap < sizeof(m_lastLevels)) return 0;
        std::memcpy(out, &m_lastLevels, sizeof(m_lastLevels));
        return sizeof(m_lastLevels);
    }
    void setState(const uint8_t* in, size_t len) override {
        if (len < sizeof(m_lastLevels)) return;
        if(m_retention) m_retention->changingHistory();
        std::memcpy(&m_lastLevels, in, sizeof(m_lastLevels));
        ++m_explicitResets;
        clearHistory();
        m_channelStates.assign(m_channels.size(), 0);
        for (size_t i=0;i<std::min<size_t>(32,m_channelStates.size());++i)
            m_channelStates[i]=(m_lastLevels>>i)&1u;
    }
    HistoryStats historyStats() const {
        HistoryStats stats;
        stats.totalRecorded=m_totalRecorded;stats.overwritten=m_totalOverwritten;
        stats.cleared=m_totalCleared;stats.clockRewinds=m_clockRewinds;stats.explicitResets=m_explicitResets;
        stats.sampleIntervalNs=m_sampleIntervalNs;stats.bufferedSamples=static_cast<uint32_t>(m_count);
        stats.generation=m_historyGeneration;stats.fromSeq=m_totalRecorded-m_count;stats.toSeq=m_totalRecorded;
        // Wire edges inside the interval can still refresh the newest row.
        // While open only its preceding prefix is immutable; stopping seals
        // the tail as well, without inventing another acquisition timestamp.
        stats.sealedToSeq=m_totalRecorded-(!m_historyClosed && m_count?1:0);stats.channels=static_cast<uint32_t>(m_descriptors.size());
        if(m_count) {stats.oldestNs=sampleAt(0).timestampNs;stats.latestNs=sampleAt(static_cast<uint32_t>(m_count-1)).timestampNs;}
        return stats;
    }

    std::vector<PropertyDescriptor> propertyDescriptors() override { return toPropertyDescriptors(properties()); }
    std::vector<PropertyDefinition> properties() {
        const auto schemas = propertySchema();
        const auto rising = schemaById(schemas, "thresholdRising");
        const auto falling = schemaById(schemas, "thresholdFalling");
        const auto interval = schemaById(schemas, "sampleIntervalNs");
        const auto tunnels = schemaById(schemas, "tunnels");
        const auto channels = schemaById(schemas, "signalChannels");
        return {
            {rising, [this]{ return PropertyValue{m_thresholdRising}; }, [this,rising](const PropertyValue& v){ if(auto e=validatePropertyValue(rising,v)) return PropertyBindResult{false,*e}; m_thresholdRising=std::get<double>(v); return PropertyBindResult{true,{}}; }},
            {falling, [this]{ return PropertyValue{m_thresholdFalling}; }, [this,falling](const PropertyValue& v){ if(auto e=validatePropertyValue(falling,v)) return PropertyBindResult{false,*e}; m_thresholdFalling=std::get<double>(v); return PropertyBindResult{true,{}}; }},
            {interval, [this]{ return PropertyValue{static_cast<double>(m_sampleIntervalNs)}; }, [this,interval](const PropertyValue& v){
                if(auto e=validatePropertyValue(interval,v)) return PropertyBindResult{false,*e};
                const auto next=static_cast<uint64_t>(std::max(1.0,std::get<double>(v)));
                if(next!=m_sampleIntervalNs && m_retention) m_retention->changingHistory();
                m_sampleIntervalNs=next;return PropertyBindResult{true,{}};
            }},
            {tunnels, [this]{ return PropertyValue{instrument_tunnels::serialize(m_tunnelNames)}; }, [this,tunnels](const PropertyValue& v){ if(auto e=validatePropertyValue(tunnels,v)) return PropertyBindResult{false,*e}; m_tunnelNames=instrument_tunnels::parse<kChannelCount>(std::get<std::string>(v)); return PropertyBindResult{true,{}}; }},
            {channels, [this]{ return PropertyValue{serializeChannels()}; }, [this,channels](const PropertyValue& v){ if(auto e=validatePropertyValue(channels,v)) return PropertyBindResult{false,*e}; return parseChannels(std::get<std::string>(v)); }},
        };
    }

    static ReadoutFormat readoutFormat() { ReadoutFormat f; f.kind = ReadoutKind::VectorHistory; f.channels = kChannelCount; return f; }
    static std::vector<PropertySchema> propertySchema() {
        PropertySchema r{"thresholdRising","Limiar Lógico ↑ (Rising)","Leitura","V",PropertyValueKind::Number,"number",2.5};
        PropertySchema f{"thresholdFalling","Limiar Lógico ↓ (Falling)","Leitura","V",PropertyValueKind::Number,"number",2.5};
        PropertySchema i{"sampleIntervalNs","Intervalo de Amostra","Leitura","ns",PropertyValueKind::Number,"number",50000.0}; i.minValue=1.0;
        PropertySchema c{"signalChannels","Canais de Sinal","Aquisição","",PropertyValueKind::String,"text",std::string{}};
        return {r,f,i,instrument_tunnels::schema(),c};
    }

private:
    struct Sample { uint64_t timestampNs=0; std::vector<uint64_t> values; };
    bool levelOf(double volts, bool held) const {
        if (volts > m_thresholdRising) return true;
        return volts < m_thresholdFalling ? false : held;
    }
    /** Grava o estado atual dos canais. Escreve no slot mais antigo do anel, que mantém a capacidade do
     * vetor: depois da primeira volta (kHistoryCapacity amostras) nenhuma amostra aloca. */
    void record(uint64_t timestampNs) {
        if(m_retention) m_retention->beforeRecord(m_historyGeneration,m_totalRecorded,timestampNs);
        Sample& sample = m_history[m_writeIndex];
        sample.timestampNs = timestampNs;
        sample.values.assign(m_channelStates.begin(), m_channelStates.end());
        ++m_totalRecorded;
        if(m_count==kHistoryCapacity) ++m_totalOverwritten;
        m_lastSampleNs = timestampNs;
        m_writeIndex = (m_writeIndex + 1) % kHistoryCapacity;
        if (m_count < kHistoryCapacity) ++m_count;
    }
    void refreshLastSample() {
        m_history[(m_writeIndex + kHistoryCapacity - 1) % kHistoryCapacity].values.assign(m_channelStates.begin(), m_channelStates.end());
    }
    void publishLastLevels() {
        m_lastLevels = 0;
        for (size_t channel = 0; channel < std::min<size_t>(32, m_channelStates.size()); ++channel)
            if (m_channelStates[channel] & 1u) m_lastLevels |= uint32_t{1} << channel;
    }
    void resetLegacyChannels() {
        m_channels.clear();
        for (size_t i=0;i<kChannelCount;++i) m_channels.push_back({"D"+std::to_string(i),"@self."+m_pins[i].id,"D"+std::to_string(i),SignalValueKind::Digital});
    }
    void clearHistory() {
        if(m_retention) m_retention->changingHistory();
        ++m_historyGeneration;
        m_totalCleared+=m_count;m_count=0;m_writeIndex=0;m_lastSampleNs=0;
    }
    void observeClock(uint64_t timestampNs) {
        if(timestampNs<m_lastObservedClockNs) {++m_clockRewinds;clearHistory();}
        m_lastObservedClockNs=timestampNs;
    }
    void resetChannelHistory() {
        ++m_explicitResets;clearHistory();m_descriptors.clear();m_channelStates.clear();m_wired.clear();
    }
    std::string serializeChannels() const {
        nlohmann::json j=nlohmann::json::array();
        for(const auto& c:m_channels) j.push_back({{"id",c.channelId},{"source",c.source},{"label",c.label},{"kind",c.requestedKind==SignalValueKind::Unsigned?"unsigned":c.requestedKind==SignalValueKind::Analog?"analog":"digital"}});
        return j.dump();
    }
    PropertyBindResult parseChannels(const std::string& raw) {
        if(raw.empty()){ resetLegacyChannels();resetChannelHistory();return {true,{}}; }
        try {
            const auto j=nlohmann::json::parse(raw); if(!j.is_array()||j.empty()||j.size()>32) return {false,"signalChannels deve ser array JSON com 1..32 canais"};
            std::vector<SignalSubscription> next;
            for(const auto& item:j){
                SignalSubscription c; c.channelId=item.value("id",std::string{}); c.source=item.value("source",std::string{}); c.label=item.value("label",c.channelId);
                const std::string kind=item.value("kind",std::string{"digital"}); c.requestedKind=kind=="unsigned"?SignalValueKind::Unsigned:kind=="analog"?SignalValueKind::Analog:SignalValueKind::Digital;
                if(c.channelId.empty()||c.source.empty()) return {false,"cada canal requer id e source"}; next.push_back(std::move(c));
            }
            m_channels=std::move(next);resetChannelHistory();return {true,{}};
        } catch(const std::exception& e){ return {false,std::string("signalChannels JSON inválido: ")+e.what()}; }
    }
    const Sample& sampleAt(uint32_t index) const { const size_t physical=m_count<kHistoryCapacity?index:(m_writeIndex+index)%kHistoryCapacity; return m_history[physical]; }
    static constexpr double kInputConductance=1e-9;
    simulation::Scheduler& m_scheduler;
    std::shared_ptr<HistoryRetentionGuard> m_retention;
    std::array<Pin,kChannelCount> m_pins;
    double m_thresholdRising, m_thresholdFalling;
    uint32_t m_lastLevels=0;
    std::vector<SignalSubscription> m_channels;
    std::vector<SignalDescriptor> m_descriptors;
    std::vector<uint64_t> m_channelStates;
    std::vector<uint64_t> m_wired; // por canal, os bits que vêm de onWireLevels() e não do nó
    std::array<Sample,kHistoryCapacity> m_history{};
    size_t m_writeIndex=0,m_count=0;
    uint64_t m_lastSampleNs=0,m_sampleIntervalNs=50'000;
    uint64_t m_lastObservedClockNs=0;
    uint64_t m_historyGeneration=1;
    bool m_historyClosed=false;
    uint64_t m_totalRecorded=0,m_totalOverwritten=0,m_totalCleared=0,m_clockRewinds=0,m_explicitResets=0;
    std::array<std::string,kChannelCount> m_tunnelNames{};
};
} // namespace lasecsimul::components
