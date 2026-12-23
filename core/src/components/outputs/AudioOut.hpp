// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <array>
#include <cmath>
#include <cstring>
#include <limits>
#include <memory>
#include <stdexcept>
#include <unordered_map>
#include "lasecsimul/IComponentModel.hpp"
#include "lasecsimul/PropertyDefinition.hpp"
#include "simulation/Scheduler.hpp"
#include "components/meters/HistoryRetentionGuard.hpp"

namespace lasecsimul::components {

/** Differential resistive audio input. Samples only accepted Core instants;
 * the current timestamp's tail stays mutable until time advances or Stop.
 * Raw volts are retained, independently of wall pacing or playback policy. */
class AudioOut final : public IComponentModel {
public:
    static constexpr size_t kHistoryCapacity=8192;
    static constexpr const char* kTypeId="outputs.audio_out";
    struct HistoryStats {
        uint64_t totalRecorded=0,overwritten=0,cleared=0,clockRewinds=0,explicitResets=0;
        uint64_t sampleIntervalNs=0,oldestNs=0,latestNs=0;
        uint32_t bufferedSamples=0;
        uint64_t generation=1,fromSeq=0,toSeq=0,sealedToSeq=0;
        uint32_t channels=1;bool vectorHistory=false;uint32_t sampleRateHz=0;
    };
    AudioOut(simulation::Scheduler& scheduler,std::array<Pin,2> pins,double impedance=8,uint32_t rate=48000)
        :m_scheduler(scheduler),m_pins(std::move(pins)) {setImpedance(impedance);setRate(rate);}
    static std::unique_ptr<AudioOut> create(simulation::Scheduler& scheduler,std::span<const Pin> pins,
        const std::unordered_map<std::string,PropertyValue>& properties) {
        if(pins.size()>2)throw std::invalid_argument("audio requer dois terminais");
        std::array<Pin,2> terminals{Pin{"in"},Pin{"gnd"}};
        for(size_t i=0;i<pins.size();++i){terminals[i]=pins[i];if(terminals[i].id.empty())terminals[i].id=i?"gnd":"in";}
        auto result=std::make_unique<AudioOut>(scheduler,std::move(terminals));
        for(auto& d:result->propertyDescriptors()) {
            const auto found=properties.find(d.name);
            const auto& value=found==properties.end()?d.schema.defaultValue:found->second;
            if(const auto error=validatePropertyValue(d.schema,value))throw std::invalid_argument(d.name+": "+*error);
            d.set(value);
        }
        return result;
    }
    const char* typeId() const override {return kTypeId;}
    std::span<Pin> pins() override {return m_pins;}
    void stamp(MnaMatrixView& m) override {m.addConductance(m_pins[0],m_pins[1],1/m_impedance);}
    void postStep(uint64_t) override {} // acquisition is owned by the accepted-step callback
    bool observesSolution() const override {return true;}
    bool observeSolution(const MnaMatrixView& m) override {
        const double value=m.getNodeVoltage(m_pins[0])-m.getNodeVoltage(m_pins[1]);
        m_candidate=value;m_hasReading=true;return false;
    }
    void beginHistory() {
        if(!m_closed)return;
        clearHistory(m_scheduler.nowNs());m_closed=false;m_hasReading=false;
    }
    void closeHistory(){m_closed=true;m_sealed=m_recorded;}
    bool historyClosed() const {return m_closed;}
    void setHistoryRetentionGuard(std::shared_ptr<HistoryRetentionGuard> guard){m_guard=std::move(guard);}
    uint32_t sampleRateHz() const {return m_rate;}
    std::optional<uint64_t> nextSampleNs() const {
        if(m_closed)return std::nullopt;
        const uint64_t whole=m_index/m_rate,remainder=m_index%m_rate;
        constexpr auto max=UINT64_MAX-1;
        if(whole>(max-m_origin)/1000000000)return std::nullopt;
        const uint64_t integral=m_origin+whole*1000000000;
        const uint64_t numerator=remainder*1000000000;
        const uint64_t fraction=numerator/m_rate+(numerator%m_rate!=0);
        if(fraction>max-integral)return std::nullopt;
        return integral+fraction;
    }
    void sampleAcceptedAt(uint64_t now) {
        if(!m_closed && now<m_observed){++m_rewinds;clearHistory(now);}
        if(!m_closed)m_observed=now;
        if(m_hasReading) {
            if(!std::isfinite(m_candidate))throw std::runtime_error("audio recebeu tensao aceita nao finita");
            m_voltage=m_candidate;
        }
        if(m_closed)return;
        if(m_count && now>latest().timestampNs)m_sealed=m_recorded;
        if(!m_hasReading)return;
        if(m_count && latest().timestampNs==now) {
            if(m_guard)m_guard->beforeRecord(m_generation,m_recorded-1,now);
            latest().value=m_voltage;return;
        }
        const auto due=nextSampleNs();if(!due)return;
        if(now<*due)return;
        if(now!=*due)throw std::logic_error("audio ultrapassou uma fronteira de amostragem");
        if(m_recorded==UINT64_MAX)throw std::overflow_error("sequencia audio esgotada");
        if(m_guard)m_guard->beforeRecord(m_generation,m_recorded,now);
        m_history[m_write]={now,m_voltage};m_write=(m_write+1)%kHistoryCapacity;
        if(m_count==kHistoryCapacity)++m_overwritten;else ++m_count;
        ++m_recorded;++m_index;
    }
    HistoryStats historyStats() const {
        HistoryStats s;s.totalRecorded=m_recorded;s.overwritten=m_overwritten;s.cleared=m_cleared;
        s.clockRewinds=m_rewinds;s.explicitResets=m_resets;s.sampleIntervalNs=1000000000/m_rate;
        s.bufferedSamples=static_cast<uint32_t>(m_count);s.generation=m_generation;
        s.sampleRateHz=m_rate;
        s.fromSeq=m_recorded-m_count;s.toSeq=m_recorded;s.sealedToSeq=m_closed?m_recorded:m_sealed;
        if(m_count){s.oldestNs=sampleAt(0).timestampNs;s.latestNs=sampleAt(m_count-1).timestampNs;}
        return s;
    }
    size_t historyStateSize() const {return sizeof(double)+4+m_count*16;}
    size_t maximumHistoryStateSize() const {return sizeof(double)+4+kHistoryCapacity*16;}
    size_t getState(uint8_t* out,size_t cap) const override {
        const size_t needed=historyStateSize();if(cap<needed)return 0;
        std::memcpy(out,&m_voltage,8);const auto count=static_cast<uint32_t>(m_count);std::memcpy(out+8,&count,4);
        size_t pos=12;for(size_t i=0;i<m_count;++i){const auto& s=sampleAt(i);std::memcpy(out+pos,&s.timestampNs,8);std::memcpy(out+pos+8,&s.value,8);pos+=16;}
        return needed;
    }
    size_t getTelemetryState(uint8_t* out,size_t cap) const override {if(cap<8)return 0;std::memcpy(out,&m_voltage,8);return 8;}
    void setState(const uint8_t* in,size_t len) override {
        if(len<8)return;
        requireReconfigurationAllowed();
        double v=0;std::memcpy(&v,in,8);if(!std::isfinite(v))throw std::invalid_argument("estado audio nao finito");
        clearHistory(m_scheduler.nowNs());++m_resets;m_voltage=v;m_hasReading=false;
    }
    std::vector<PropertyDescriptor> propertyDescriptors() override {
        const auto schemas=propertySchema();
        return {
            {"impedance","Ohm",[this]{return PropertyValue{m_impedance};},[this](const PropertyValue& v){setImpedance(std::get<double>(v));},schemas[0]},
            {"frequency","Hz",[this]{return PropertyValue{double(m_rate)};},[this](const PropertyValue& v){
                const double rate=std::get<double>(v);if(!std::isfinite(rate) || rate<1 || rate>192000 || std::floor(rate)!=rate)throw std::invalid_argument("taxa audio requer inteiro entre 1 e 192000 Hz");
                setRate(static_cast<uint32_t>(rate));},schemas[1]}
        };
    }
    static std::vector<PropertySchema> propertySchema() {
        PropertySchema impedance;impedance.id="impedance";impedance.label="Impedancia";impedance.group="Eletrica";impedance.unit="Ohm";
        impedance.valueKind=PropertyValueKind::Number;impedance.editor="number";impedance.defaultValue=8.0;impedance.minValue=0.1;impedance.maxValue=1e12;impedance.step=0.1;
        PropertySchema frequency;frequency.id="frequency";frequency.label="Taxa de amostragem";frequency.group="Audio";frequency.unit="Hz";
        frequency.valueKind=PropertyValueKind::Number;frequency.editor="number";frequency.defaultValue=48000.0;frequency.minValue=1;frequency.maxValue=192000;frequency.step=1;
        return {impedance,frequency};
    }
    static ReadoutFormat readoutFormat(){ReadoutFormat f;f.kind=ReadoutKind::ChannelHistory;f.channels=1;return f;}
private:
    struct Sample{uint64_t timestampNs=0;double value=0;};
    const Sample& sampleAt(size_t i) const {
        const size_t oldest=m_count==kHistoryCapacity?m_write:0;
        return m_history[(oldest+i)%kHistoryCapacity];
    }
    Sample& latest(){return m_history[(m_write+kHistoryCapacity-1)%kHistoryCapacity];}
    void clearHistory(uint64_t now) {
        if(now==UINT64_MAX || m_generation==UINT64_MAX)throw std::overflow_error("epoca audio esgotada");
        // A pending reader has no rows yet; it binds the first real epoch.
        // Existing data or an admitted prefix must be frozen before mutation.
        if(m_guard && (m_count || m_guard->retaining))m_guard->changingHistory();
        ++m_generation;m_cleared+=m_count;m_count=m_write=0;m_origin=m_observed=now;m_index=0;m_sealed=m_recorded;
    }
    void setImpedance(double value){if(!std::isfinite(value) || value<0.1 || value>1e12)throw std::invalid_argument("impedancia audio invalida");m_impedance=value;}
    void requireReconfigurationAllowed() const {
        if(!m_closed && m_count && m_guard && m_guard->watching)
            throw std::runtime_error("pare a captura antes de reconfigurar o audio");
    }
    void setRate(uint32_t value){
        if(!value || value>192000)throw std::invalid_argument("taxa audio invalida");
        if(value==m_rate)return;
        requireReconfigurationAllowed();clearHistory(m_scheduler.nowNs());++m_resets;m_rate=value;m_hasReading=false;
    }
    simulation::Scheduler& m_scheduler;std::array<Pin,2> m_pins;
    std::array<Sample,kHistoryCapacity> m_history{};std::shared_ptr<HistoryRetentionGuard> m_guard;
    double m_impedance=8,m_voltage=0,m_candidate=0;uint32_t m_rate=48000;bool m_closed=true,m_hasReading=false;
    size_t m_count=0,m_write=0;uint64_t m_origin=0,m_observed=0,m_index=0;
    uint64_t m_generation=1,m_recorded=0,m_overwritten=0,m_cleared=0,m_rewinds=0,m_resets=0,m_sealed=0;
};
} // namespace lasecsimul::components
