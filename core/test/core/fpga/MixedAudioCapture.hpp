// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "NativeInstrumentCapture.hpp"
#include "components/outputs/AudioOut.hpp"
#include <cmath>

namespace lasecsimul::test {
/** Real native audio/graph consumers on the checked MCU/PLC/GHDL circuit.
 * The slow audio subscriber deliberately retains the producer beyond one ring.
 * No audio playback or Webview is simulated by this fixture. */
class MixedAudioCapture {
public:
    MixedAudioCapture(session::SimulationSession& session,uint32_t mcu,uint32_t plc,uint32_t fpga)
        :m_session(session) {
        session.components().registerFactory("test.mixed.audio",[&session](const registry::ComponentParams&){
            return std::make_unique<components::AudioOut>(session.scheduler(),std::array<Pin,2>{Pin{"in"},Pin{"gnd"}},1e6,48000);
        });
        session.components().registerFactory("test.mixed.scope",[&session](const registry::ComponentParams&){
            return std::make_unique<components::Oscope>(session.scheduler(),
                std::array<Pin,5>{Pin{"ch1"},Pin{"ch2"},Pin{"ch3"},Pin{"ch4"},Pin{"G"}});
        });
        session.components().registerFactory("test.mixed.logic",[&session](const registry::ComponentParams&){
            std::array<Pin,8> pins;for(size_t i=0;i<pins.size();++i)pins[i].id="d"+std::to_string(i);
            return std::make_unique<components::LogicAnalyzer>(session.scheduler(),std::move(pins),1.65,1.65);
        });
        m_audio=session.addComponent("test.mixed.audio",{});
        m_scope=session.addComponent("test.mixed.scope",{});
        m_logic=session.addComponent("test.mixed.logic",{});
        const auto ground=session.addComponent("sources.rail",{});
        session.connectWire(mcu,"PC13",m_audio,"in");session.connectWire(ground,"out",m_audio,"gnd");
        session.connectWire(mcu,"PC13",m_scope,"ch1");session.connectWire(plc,"do0",m_scope,"ch2");
        session.connectWire(fpga,"ack_echo",m_scope,"ch3");session.connectWire(fpga,"count(0)",m_scope,"ch4");
        session.connectWire(ground,"out",m_scope,"G");
        for(unsigned i=0;i<4;++i)session.connectWire(fpga,"count("+std::to_string(i)+")",m_logic,"d"+std::to_string(i));
        session.connectWire(mcu,"PC13",m_logic,"d4");session.connectWire(plc,"do0",m_logic,"d5");
        session.connectWire(fpga,"ack_echo",m_logic,"d6");session.connectWire(ground,"out",m_logic,"d7");
        session.setProperty(m_scope,"sampleIntervalNs",100000.0);session.setProperty(m_logic,"sampleIntervalNs",100000.0);
    }
    void begin() {
        captureCheck(!m_fastId,"audio capture already started");
        m_fastId=m_session.subscribeInstrumentHistory(m_audio,"mixed-audio-fast");
        m_slowId=m_session.subscribeInstrumentHistory(m_audio,"mixed-audio-slow");
        m_scopeId=m_session.subscribeInstrumentHistory(m_scope,"mixed-scope");
        m_logicId=m_session.subscribeInstrumentHistory(m_logic,"mixed-logic");
    }
    void pump(mcu::McuComponent& mcu) {
        auto& scheduler=m_session.scheduler();
        drain(m_scopeId,m_scopeTrace);drain(m_logicId,m_logicTrace);drain(m_fastId,m_fast);
        if(!scheduler.flowControlWaiting() || scheduler.isPaused())return;
        const auto view=m_session.getInstrumentCapture(m_slowId);
        if(!view.ready || !view.snapshot)return;
        const auto& stats=view.snapshot->stats;
        if(stats.toSeq-view.acknowledgedToSeq+1<components::AudioOut::kHistoryCapacity)return;
        const auto held=scheduler.nowNs(),position=mcu.latestVirtualTimeNs();
        const auto limit=scheduler.consumerAdvanceLimitNs();
        if(limit!=held)return;
        captureCheck(position<=held,"checked MCU crossed audio retention fence");
        std::this_thread::sleep_for(std::chrono::milliseconds(3));
        captureCheck(scheduler.nowNs()==held && mcu.latestVirtualTimeNs()==position,"slow audio reader did not retain MCU");
        scheduler.pause();drain(m_slowId,m_slow);
        std::this_thread::sleep_for(std::chrono::milliseconds(3));
        captureCheck(scheduler.isPaused() && scheduler.nowNs()==held && mcu.latestVirtualTimeNs()==position,"audio ACK bypassed pause");
        ++m_holds;scheduler.resume();
    }
    void finish() {
        auto& scheduler=m_session.scheduler();
        const auto deadline=std::chrono::steady_clock::now()+std::chrono::seconds(3);
        while(!scheduler.synchronized([&]{return m_session.runtimeState().virtualTimeNs==scheduler.nowNsUnlocked();})) {
            captureCheck(std::chrono::steady_clock::now()<deadline,"mixed audio final step not published");
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        const auto beforeAudio=m_session.getInstrumentHistorySnapshot(m_audio);
        const auto beforeScope=m_session.getInstrumentHistorySnapshot(m_scope);
        const auto beforeLogic=m_session.getInstrumentHistorySnapshot(m_logic);
        m_session.stopSimulation(); // seals the mutable final graph rows
        captureCheck(beforeAudio.state==m_session.getInstrumentHistorySnapshot(m_audio).state &&
                     beforeScope.state==m_session.getInstrumentHistorySnapshot(m_scope).state &&
                     beforeLogic.state==m_session.getInstrumentHistorySnapshot(m_logic).state,"mixed Stop changed final sample bytes");
        for(auto id:{m_fastId,m_slowId,m_scopeId,m_logicId})captureCheck(m_session.getInstrumentCapture(id).closed,"mixed Stop did not freeze capture");
        drain(m_scopeId,m_scopeTrace);drain(m_logicId,m_logicTrace);drain(m_fastId,m_fast);drain(m_slowId,m_slow);
        captureCheck(m_fast.bytes==m_slow.bytes,"mixed audio consumers differ");
        captureCheck(m_fast.cursor==38641 && m_scopeTrace.cursor==8051 && m_logicTrace.cursor==8051 && m_holds>=4,"mixed audio/graph rows or retention missing");
        for(size_t i=0;i<m_fast.bytes.size()/16;++i) {
            const auto at=NativeTrace::at<uint64_t>(m_fast.bytes,i*16);
            const auto value=NativeTrace::at<double>(m_fast.bytes,i*16+8);
            captureCheck(at==(i*1000000000ULL+47999)/48000,"mixed audio rational sample grid changed");
            captureCheck(std::isfinite(value),"mixed audio non-finite voltage");
            if(at<600000000)captureCheck(std::abs(value)<0.1,"mixed audio rose before PLC timer");
            if(at>=605000000)captureCheck(value>2.5 && value<3.4,"mixed audio missing checked MCU output");
        }
        print("audio",m_fast);print("scope",m_scopeTrace);print("logic",m_logicTrace);
        for(auto id:{m_fastId,m_slowId,m_scopeId,m_logicId})captureCheck(m_session.unsubscribeInstrumentHistory(id),"mixed capture unsubscribe failed");
        std::printf("MIXED_AUDIO_DONE rate=48000 rows=38641 holds=%u fastSlowEqual=1 pause=1 stopSealed=1 finalBytes=1\n",m_holds);
    }
private:
    void drain(uint32_t id,NativeTrace& trace) {
        captureCheck(id!=0,"mixed capture not subscribed");
        const auto view=m_session.getInstrumentCapture(id);
        if(!view.ready)return; // subscription admission waits for an accepted frame
        captureCheck(view.snapshot && view.startSeq==0,"mixed capture did not start at origin");
        const auto from=trace.cursor;trace.consume(*view.snapshot);
        m_session.noteInstrumentHistoryDelivered(id,trace.generation,from,trace.cursor);
        captureCheck(m_session.acknowledgeInstrumentHistory(id,trace.generation,trace.cursor),"mixed capture ACK refused");
    }
    static void print(const char* kind,const NativeTrace& trace) {
        Sha256 hash;hash.update(trace.bytes.data(),trace.bytes.size());
        std::printf("MIXED_AUDIO_TRACE kind=%s rows=%llu first=%llu last=%llu sha=%s\n",kind,
            static_cast<unsigned long long>(trace.cursor),static_cast<unsigned long long>(trace.firstNs),
            static_cast<unsigned long long>(trace.lastNs),hash.finalizeHex().c_str());
    }
    session::SimulationSession& m_session;
    uint32_t m_audio=0,m_scope=0,m_logic=0,m_fastId=0,m_slowId=0,m_scopeId=0,m_logicId=0;
    unsigned m_holds=0;
    NativeTrace m_fast,m_slow,m_scopeTrace,m_logicTrace;
};
}
