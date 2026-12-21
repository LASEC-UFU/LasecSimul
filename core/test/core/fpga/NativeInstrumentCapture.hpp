#pragma once

#include "components/meters/LogicAnalyzer.hpp"
#include "components/meters/Oscope.hpp"
#include "session/SimulationSession.hpp"
#include "mcu/McuComponent.hpp"
#include "lasecsimul/Sha256.hpp"
#include <cstring>
#include <filesystem>
#include <fstream>
#include <thread>

namespace lasecsimul::test {

inline void captureCheck(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(std::string("native capture: ") + message);
}

/** Test-side export, independent of transport pagination. Never acknowledges on read. */
struct NativeTrace {
    uint64_t cursor=0, generation=0, firstNs=0, lastNs=0;
    std::vector<uint8_t> bytes;

    template<class T> static T at(const std::vector<uint8_t>& data,size_t offset) {
        captureCheck(offset<=data.size() && sizeof(T)<=data.size()-offset,"truncated native state");
        T value;std::memcpy(&value,data.data()+offset,sizeof(T));return value;
    }
    template<class T> void append(T value) {
        const auto* raw=reinterpret_cast<const uint8_t*>(&value);bytes.insert(bytes.end(),raw,raw+sizeof(T));
    }
    void consume(const session::InstrumentHistorySnapshot& snapshot) {
        const auto& s=snapshot.stats;
        if(!generation) generation=s.generation;
        captureCheck(generation==s.generation,"unexpected epoch change");
        captureCheck(s.fromSeq<=cursor && cursor<=s.sealedToSeq,"unconsumed native rows were lost");
        size_t offset=0,stride=0;
        if(s.vectorHistory) {
            captureCheck(at<uint32_t>(snapshot.state,4)==components::LogicAnalyzer::kVectorMagic,"missing LAV2 schema");
            offset=12;stride=8;
            for(uint32_t ch=0;ch<s.channels;++ch) {
                stride+=(at<uint16_t>(snapshot.state,offset+6)+7)/8;
                offset+=14+at<uint16_t>(snapshot.state,offset)+at<uint16_t>(snapshot.state,offset+2)+at<uint16_t>(snapshot.state,offset+4);
            }
        } else {offset=s.channels*8;stride=8+s.channels*8;}
        captureCheck(at<uint32_t>(snapshot.state,offset)==s.bufferedSamples,"state/stats row mismatch");offset+=4;
        for(uint64_t sequence=cursor;sequence<s.sealedToSeq;++sequence) {
            const size_t index=static_cast<size_t>(sequence-s.fromSeq);
            const uint64_t timestamp=at<uint64_t>(snapshot.state,offset+index*(s.vectorHistory?stride:16));
            captureCheck(bytes.empty() || timestamp>lastNs,"duplicate/backward timestamp");
            if(bytes.empty()) firstNs=timestamp;
            lastNs=timestamp;
            if(s.vectorHistory) {
                captureCheck(offset+(index+1)*stride<=snapshot.state.size(),"truncated digital row");
                bytes.insert(bytes.end(),snapshot.state.begin()+offset+index*stride,snapshot.state.begin()+offset+(index+1)*stride);
            } else {
                append(timestamp);
                for(uint32_t ch=0;ch<s.channels;++ch) {
                    const size_t position=offset+(ch*s.bufferedSamples+index)*16;
                    captureCheck(at<uint64_t>(snapshot.state,position)==timestamp,"analog channel clocks differ");
                    append(at<double>(snapshot.state,position+8));
                }
            }
        }
        cursor=s.sealedToSeq;
    }
};

/** Real native instruments wired to the three-engine fixture, with two independent digital readers. */
class NativeInstrumentCapture {
public:
    NativeInstrumentCapture(session::SimulationSession& session,uint32_t mcu,uint32_t plc,uint32_t fpga,
                            uint32_t clock,bool retained,std::filesystem::path output)
        : m_session(session),m_retained(retained),m_output(std::move(output)) {
        std::filesystem::create_directories(m_output);
        session.components().registerFactory("meters.oscope",[&session](const registry::ComponentParams&) {
            return std::make_unique<components::Oscope>(session.scheduler(),
                std::array<Pin,5>{Pin{"ch1"},Pin{"ch2"},Pin{"ch3"},Pin{"ch4"},Pin{"G"}});
        });
        session.components().registerFactory("meters.logic_analyzer",[&session](const registry::ComponentParams&) {
            std::array<Pin,8> pins;for(size_t i=0;i<pins.size();++i)pins[i].id="d"+std::to_string(i);
            return std::make_unique<components::LogicAnalyzer>(session.scheduler(),std::move(pins),1.65,1.65);
        });
        m_analog=session.addComponent("meters.oscope",{});
        m_logic=session.addComponent("meters.logic_analyzer",{});
        session.setProperty(m_analog,"sampleIntervalNs",100'000.0);
        session.setProperty(m_logic,"sampleIntervalNs",100'000.0);
        session.connectWire(mcu,"PB1",m_analog,"ch1");session.connectWire(plc,"do0",m_analog,"ch2");
        session.connectWire(fpga,"ack_echo",m_analog,"ch3");session.connectWire(fpga,"count(0)",m_analog,"ch4");
        for(unsigned bit=0;bit<4;++bit)session.connectWire(fpga,"count("+std::to_string(bit)+")",m_logic,"d"+std::to_string(bit));
        session.connectWire(mcu,"PB1",m_logic,"d4");session.connectWire(plc,"do0",m_logic,"d5");
        session.connectWire(fpga,"ack_echo",m_logic,"d6");session.connectWire(clock,"out",m_logic,"d7");
        if(m_retained) {
            m_analogLease=session.subscribeInstrumentHistory(m_analog,"mixed-analog");
            m_fastLease=session.subscribeInstrumentHistory(m_logic,"mixed-fast");
            m_slowLease=session.subscribeInstrumentHistory(m_logic,"mixed-slow");
        }
        // Same virtual checkpoints in both modes; the baseline copies before
        // wrap, while retained readers deliberately wait for exhausted credits.
        for(uint64_t time=100'000'000;time<=800'000'000;time+=100'000'000)
            session.scheduler().scheduleAt(time,[this] {
                if(!m_retained) {
                    m_a.consume(m_session.getInstrumentHistorySnapshot(m_analog));
                    m_fast.consume(m_session.getInstrumentHistorySnapshot(m_logic));
                }
            });
    }

    void pump(mcu::McuComponent& mcu,uint32_t commandComponent) {
        auto& scheduler=m_session.scheduler();
        if(!m_retained || !scheduler.flowControlWaiting() || scheduler.isPaused())return;
        const uint64_t held=scheduler.nowNs();
        const auto guest=mcu.pacingPositionNs();
        const auto grant=mcu.lockstepGrantedUntilNs();
        captureCheck(guest && grant && *guest<=held && *grant<=held,"guest/grant crossed native consumer deadline");
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
        captureCheck(scheduler.nowNs()==held && mcu.pacingPositionNs()==guest,"unacknowledged reader did not retain producer");
        m_session.setProperty(commandComponent,"voltage",3.3);
        drain(m_fastLease,m_fast);
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
        captureCheck(scheduler.nowNs()==held,"fast reader bypassed slow reader credits");
        scheduler.pause();
        drain(m_slowLease,m_slow);drain(m_analogLease,m_a);
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
        captureCheck(scheduler.nowNs()==held && scheduler.isPaused() && mcu.pacingPositionNs()==guest,"ACK bypassed pause");
        ++m_holds;
        std::printf("MCU_NATIVE_HOLD t=%llu guest=%llu grant=%llu fast=%llu slow=%llu commands=1 paused=1\n",
            static_cast<unsigned long long>(held),static_cast<unsigned long long>(*guest),static_cast<unsigned long long>(*grant),
            static_cast<unsigned long long>(m_fast.cursor),static_cast<unsigned long long>(m_slow.cursor));
        scheduler.resume();
    }

    void finish() {
        // An event callback can pause and notify the host before its enclosing
        // accepted-step publication. A command drained inside settle is not a
        // barrier for that publication; wait for the owner to report it done.
        const auto deadline=std::chrono::steady_clock::now()+std::chrono::seconds(2);
        for(;;) {
            if(m_session.scheduler().synchronized([this] {
                return m_session.runtimeState().virtualTimeNs==m_session.scheduler().nowNsUnlocked();
            }))break;
            captureCheck(std::chrono::steady_clock::now()<deadline,"final accepted step was not published");
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        const auto beforeA=m_session.getInstrumentHistorySnapshot(m_analog),beforeL=m_session.getInstrumentHistorySnapshot(m_logic);
        m_session.stopSimulation();
        const auto afterA=m_session.getInstrumentHistorySnapshot(m_analog),afterL=m_session.getInstrumentHistorySnapshot(m_logic);
        write("analog-before-stop.state",beforeA.state);write("analog-after-stop.state",afterA.state);
        write("logic-before-stop.state",beforeL.state);write("logic-after-stop.state",afterL.state);
        captureCheck(beforeA.state==afterA.state && beforeL.state==afterL.state,"Stop changed final native sample bytes");
        if(m_retained) {
            m_session.removeComponent(m_analog);m_session.removeComponent(m_logic);
            drain(m_analogLease,m_a);drain(m_fastLease,m_fast);drain(m_slowLease,m_slow);
            captureCheck(m_fast.bytes==m_slow.bytes,"digital readers differ");
            captureCheck(m_holds>=7,"native retention was not exercised seven times");
            m_session.unsubscribeInstrumentHistory(m_analogLease);m_session.unsubscribeInstrumentHistory(m_fastLease);
            m_session.unsubscribeInstrumentHistory(m_slowLease);write("logic-slow.bin",m_slow.bytes);
        } else {m_a.consume(afterA);m_fast.consume(afterL);}
        write("analog.bin",m_a.bytes);write("logic.bin",m_fast.bytes);
        printTrace("analog",m_a);printTrace("logic",m_fast);
        std::printf("MCU_NATIVE_DONE mode=%s holds=%u stopped=1 finalBytes=1 readers=1\n",m_retained?"retained":"baseline",m_holds);
    }

private:
    void drain(uint32_t id,NativeTrace& trace) {
        const auto view=m_session.getInstrumentCapture(id);
        captureCheck(view.ready && view.startSeq==0 && view.snapshot,"capture did not begin at initial accepted frame");
        const uint64_t from=trace.cursor;trace.consume(*view.snapshot);
        m_session.noteInstrumentHistoryDelivered(id,trace.generation,from,trace.cursor);
        captureCheck(m_session.acknowledgeInstrumentHistory(id,trace.generation,trace.cursor),"native ACK rejected");
    }
    void write(const std::string& name,const std::vector<uint8_t>& bytes) {
        const auto path=m_output/name;captureCheck(!std::filesystem::exists(path),"trace file already exists");
        std::ofstream output(path,std::ios::binary);output.write(reinterpret_cast<const char*>(bytes.data()),bytes.size());
        captureCheck(output.good(),"trace write failed");
    }
    void printTrace(const char* kind,const NativeTrace& trace) {
        const auto path=m_output/(std::string(kind)+".bin");
        std::printf("MCU_NATIVE_TRACE kind=%s rows=%llu first=%llu last=%llu sha=%s\n",kind,
            static_cast<unsigned long long>(trace.cursor),static_cast<unsigned long long>(trace.firstNs),
            static_cast<unsigned long long>(trace.lastNs),Sha256::hashFile(path).c_str());
    }
    session::SimulationSession& m_session;
    bool m_retained;
    std::filesystem::path m_output;
    uint32_t m_analog=0,m_logic=0,m_analogLease=0,m_fastLease=0,m_slowLease=0;
    unsigned m_holds=0;
    NativeTrace m_a,m_fast,m_slow;
};

} // namespace lasecsimul::test
