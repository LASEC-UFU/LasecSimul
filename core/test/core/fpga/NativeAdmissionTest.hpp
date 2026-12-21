#pragma once

#include "NativeInstrumentCapture.hpp"
#include "components/sources/Rail.hpp"
#include <atomic>

namespace lasecsimul::test {

/** A real already-running MCU, with a recording window smaller than an old grant.
 * Separate native process per launch; this isolates admission from FPGA IPC cost. */
inline void testNativeAdmission() {
    const char* adapter=std::getenv("LASECSIMUL_TEST_MIXED_MCU_ADAPTER");
    const char* qemu=std::getenv("LASECSIMUL_TEST_MIXED_MCU_QEMU");
    const char* firmware=std::getenv("LASECSIMUL_TEST_MIXED_MCU_FIRMWARE");
    const char* output=std::getenv("LASECSIMUL_TEST_CAPTURE_ADMISSION_DIR");
    const char* rateText=std::getenv("LASECSIMUL_TEST_MIXED_MCU_RATE");
    const char* clock=std::getenv("LASECSIMUL_LQEMU_CLOCK");
    captureCheck(adapter && qemu && firmware && output && rateText && clock,"admission test inputs missing");
    const double rate=std::stod(rateText);
    const bool dynamic=std::getenv("LASECSIMUL_TEST_MIXED_MCU_DYNAMIC") &&
        std::string(std::getenv("LASECSIMUL_TEST_MIXED_MCU_DYNAMIC"))=="1";
    const std::filesystem::path folder(output);std::filesystem::create_directories(folder);
    plugins::GlobalPluginCache cache;
    cache.setActiveMcuModule("st.stm32f405",cache.loader().loadMcuPlugin(adapter));
    session::SimulationSession session(cache);
    session.registerKnownMcuTypes();
    mcu::McuComponent* engine=nullptr;
    session.components().registerFactory("mcu.admission",[&](const registry::ComponentParams&) {
        auto component=std::make_unique<mcu::McuComponent>(session.mcus().create("st.stm32f405"),session.scheduler());
        engine=component.get();return component;
    });
    session.components().registerFactory("sources.rail",[](const registry::ComponentParams&) {
        return std::make_unique<components::Rail>(Pin{"out"},3.3);
    });
    session.components().registerFactory("meters.oscope",[&](const registry::ComponentParams&) {
        return std::make_unique<components::Oscope>(session.scheduler(),
            std::array<Pin,5>{Pin{"ch1"},Pin{"ch2"},Pin{"ch3"},Pin{"ch4"},Pin{"G"}});
    });
    session.components().registerFactory("meters.logic_analyzer",[&](const registry::ComponentParams&) {
        std::array<Pin,8> pins;for(size_t i=0;i<pins.size();++i)pins[i].id="d"+std::to_string(i);
        return std::make_unique<components::LogicAnalyzer>(session.scheduler(),std::move(pins),1.65,1.65);
    });
    const auto mcu=session.addComponent("mcu.admission",{}),rail=session.addComponent("sources.rail",{});
    const auto analog=session.addComponent("meters.oscope",{}),logic=session.addComponent("meters.logic_analyzer",{});
    session.connectWire(rail,"out",mcu,"PB0");
    session.connectWire(mcu,"PB1",analog,"ch1");session.connectWire(mcu,"PB1",analog,"ch4");
    session.connectWire(rail,"out",analog,"ch2");session.connectWire(rail,"out",analog,"ch3");
    session.connectWire(mcu,"PB1",logic,"d0");
    for(unsigned bit=1;bit<8;++bit)session.connectWire(rail,"out",logic,"d"+std::to_string(bit));
    for(auto id:{analog,logic})session.setProperty(id,"sampleIntervalNs",100'000.0);
    auto& scheduler=session.scheduler();
    scheduler.configureAdaptiveTimeStep(100'000,1,false);scheduler.setMaximumTimeStepNs(100'000);
    scheduler.setRealTimeRate(rate);
    std::atomic<bool> ran{false};
    scheduler.scheduleAt(10'000'001,[&] {ran.store(true,std::memory_order_release);});
    struct Stop {
        session::SimulationSession& session;
        ~Stop(){try{session.stopSimulation();}catch(...){}}
    } stop{session};
    session.beginExecutionIfNeeded();scheduler.pause();scheduler.start();
    McuDebugOptions debug;debug.startPaused=false;
    session.loadMcuFirmware(mcu,firmware,"native-admission-"+
        std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()),qemu,debug);
    // A smaller publication cannot erase a permission already made visible.
    engine->publishLockstepTime(0,UINT64_MAX,UINT64_MAX);
    const auto firstGrant=engine->lockstepGrantedUntilNs();
    captureCheck(firstGrant && *firstGrant>0,"test needs an initial future grant");
    engine->publishLockstepTime(0,UINT64_MAX,UINT64_MAX,UINT64_MAX,std::nullopt,0);
    const auto reduced=engine->lockstepGrantedUntilNs(),issued=engine->lockstepIssuedUntilNs();
    captureCheck(reduced && issued && *reduced<*firstGrant && *issued>=*firstGrant,"older grant was forgotten after a lower publication");
    scheduler.resume();
    const auto runningDeadline=std::chrono::steady_clock::now()+std::chrono::seconds(10);
    while(!ran.load(std::memory_order_acquire) && std::chrono::steady_clock::now()<runningDeadline)
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    captureCheck(ran && engine->firmwareRunning() && engine->pacingPositionNs().value_or(0)>=10'000'000,
        "MCU was not already executing before registration");
    // 125 ns is 21 cycles at 168 MHz. Its 1023-row free window cannot
    // absorb the earlier millisecond-scale grant without deferred admission.
    for(auto id:{analog,logic})session.setProperty(id,"sampleIntervalNs",125.0);
    const uint64_t registered=scheduler.nowNs();
    const auto a=session.subscribeInstrumentHistory(analog,"late-analog");
    const auto fast=session.subscribeInstrumentHistory(logic,"late-fast");
    const auto slow=session.subscribeInstrumentHistory(logic,"late-slow");
    const auto initial=session.getInstrumentCapture(fast);
    const auto initialData=session.getInstrumentHistorySnapshot(logic);
    captureCheck(!initial.ready && initialData.stats.bufferedSamples>0 &&
        initialData.stats.latestNs+(components::LogicAnalyzer::kHistoryCapacity-1)*125<initial.requiredUntilNs,
        "real pending admission with existing data was not exercised");
    std::printf("CAPTURE_ADMISSION_PENDING rate=%.2f dynamic=%d registered=%llu required=%llu latest=%llu oldGrant=%llu reduced=%llu\n",
        rate,dynamic,static_cast<unsigned long long>(registered),static_cast<unsigned long long>(initial.requiredUntilNs),
        static_cast<unsigned long long>(initialData.stats.latestNs),static_cast<unsigned long long>(*firstGrant),
        static_cast<unsigned long long>(*reduced));
    NativeTrace ta,tf,ts;
    const auto drain=[&](uint32_t id,NativeTrace& trace) {
        const auto view=session.getInstrumentCapture(id);
        captureCheck(view.ready && view.snapshot,"admission did not become ready");
        if(!trace.generation)trace.cursor=view.startSeq;
        trace.consume(*view.snapshot);
        session.noteInstrumentHistoryDelivered(id,trace.generation,view.deliveredToSeq,trace.cursor);
        captureCheck(session.acknowledgeInstrumentHistory(id,trace.generation,trace.cursor),"admission ACK rejected");
    };
    const auto waitDigitalHold=[&] {
        const auto deadline=std::chrono::steady_clock::now()+std::chrono::seconds(10);
        while(std::chrono::steady_clock::now()<deadline) {
            if(scheduler.flowControlWaiting()) {
                const auto view=session.getInstrumentCapture(fast);
                if(view.ready && view.snapshot->stats.toSeq-view.acknowledgedToSeq==components::LogicAnalyzer::kHistoryCapacity)
                    return scheduler.nowNs();
                const auto av=session.getInstrumentCapture(a);
                if(av.ready)drain(a,ta); // A smaller analog deadline must not mask digital admission.
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        throw std::runtime_error("native admission did not reach digital retention");
    };
    const uint64_t held=waitDigitalHold();
    const auto firstSample=session.getInstrumentCapture(fast).snapshot->stats.latestNs;
    const auto guest=engine->pacingPositionNs(),lastGrant=engine->lockstepGrantedUntilNs(),high=engine->lockstepIssuedUntilNs();
    std::printf("CAPTURE_ADMISSION_HOLD core=%llu guest=%llu grant=%llu issued=%llu\n",
        static_cast<unsigned long long>(held),static_cast<unsigned long long>(guest.value_or(UINT64_MAX)),
        static_cast<unsigned long long>(lastGrant.value_or(UINT64_MAX)),static_cast<unsigned long long>(high.value_or(UINT64_MAX)));
    captureCheck(guest && lastGrant && high && *guest<=held && *lastGrant<=held && *high<=held,
        "issued work crossed the admitted recording window");
    const auto ready=session.getInstrumentCapture(fast);
    captureCheck(ready.requiredUntilNs>=initial.requiredUntilNs && ready.startSeq>0,
        "admission forgot earlier work or promised discarded prehistory");
    drain(a,ta);drain(fast,tf);
    std::this_thread::sleep_for(std::chrono::milliseconds(10));
    captureCheck(scheduler.nowNs()==held && engine->pacingPositionNs()==guest,"fast reader bypassed admitted slow reader");
    scheduler.pause();drain(slow,ts);
    if(dynamic)scheduler.setRealTimeRate(rate==0?3:0);
    std::this_thread::sleep_for(std::chrono::milliseconds(5));
    captureCheck(scheduler.nowNs()==held && scheduler.isPaused() && tf.bytes==ts.bytes,"admission ACK bypassed pause");
    scheduler.resume();const uint64_t final=waitDigitalHold();
    const auto before=session.getInstrumentCapture(fast).snapshot;
    const auto finalSample=before->stats.latestNs;
    captureCheck(final>held && finalSample-firstSample==1023*125 &&
        final>=finalSample && final-finalSample<125,"released digital credits changed acquisition cadence");
    const auto logs=engine->qemuLogs();
    captureCheck(logs.find("timing=exact no-instruction-dilation")!=std::string::npos &&
        (logs.find("clock=rational-ps")!=std::string::npos)==(std::string(clock)=="rational"),"admission clock configuration mismatch");
    session.stopSimulation();
    captureCheck(session.getInstrumentCapture(fast).closed && session.getInstrumentCapture(fast).snapshot->state==before->state,
        "Stop changed admitted final data");
    session.removeComponent(analog);session.removeComponent(logic);
    drain(a,ta);drain(fast,tf);drain(slow,ts);
    captureCheck(tf.bytes==ts.bytes,"admitted readers differ after final tail");
    captureCheck(tf.bytes.size()==2047*16 && tf.firstNs>=registered && tf.lastNs==finalSample,"admitted digital row range is incomplete");
    for(size_t offset=0;offset<tf.bytes.size();offset+=16) {
        captureCheck(NativeTrace::at<uint64_t>(tf.bytes,offset)==tf.firstNs+(offset/16)*125,"admitted sample grid has a gap");
        for(size_t bit=0;bit<8;++bit)captureCheck(tf.bytes[offset+8+bit]==1,"real MCU GPIO level differs from the admitted trace");
    }
    for(auto id:{a,fast,slow})session.unsubscribeInstrumentHistory(id);
    const auto write=[&](const char* name,const std::vector<uint8_t>& data) {
        const auto path=folder/name;captureCheck(!std::filesystem::exists(path),"admission output already exists");
        std::ofstream file(path,std::ios::binary);file.write(reinterpret_cast<const char*>(data.data()),data.size());
        captureCheck(file.good(),"admission output write failed");
    };
    write("analog.bin",ta.bytes);write("logic.bin",tf.bytes);write("logic-slow.bin",ts.bytes);
    std::printf("CAPTURE_ADMISSION_DONE rate=%.2f dynamic=%d firstHold=%llu final=%llu first=%llu rows=%zu required=%llu clock=%s sha=%s pending=1 stopped=1 readers=1 holdCore=%llu finalCore=%llu\n",
        rate,dynamic,static_cast<unsigned long long>(firstSample),static_cast<unsigned long long>(finalSample),
        static_cast<unsigned long long>(tf.firstNs),tf.bytes.size()/16,static_cast<unsigned long long>(ready.requiredUntilNs),clock,
        Sha256::hashFile(folder/"logic.bin").c_str(),static_cast<unsigned long long>(held),static_cast<unsigned long long>(final));
}

} // namespace lasecsimul::test
