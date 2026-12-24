// SPDX-License-Identifier: GPL-3.0-or-later
#include "app/CoreApplication.hpp"
#include "components/outputs/AudioOut.hpp"
#include "components/sources/DcVoltageSource.hpp"
#include "components/passive/Resistor.hpp"
#include "components/other/Ground.hpp"
#include "lasecsimul/Sha256.hpp"
#include <cmath>
#include <iostream>
#include <thread>
using namespace lasecsimul;
#define CHECK(x) do{if(!(x))throw std::runtime_error("line "+std::to_string(__LINE__)+": " #x);}while(0)
struct Trace {
    uint64_t generation=0,start=0,cursor=0,rows=0;Sha256 hash;
    void consume(const session::InstrumentCaptureView& view,uint64_t origin,uint32_t rate) {
        CHECK(view.ready && view.snapshot);const auto& s=view.snapshot->stats;const auto& bytes=view.snapshot->state;
        CHECK(s.channels==1 && !s.vectorHistory && s.sampleRateHz==rate && bytes.size()==12+16ull*s.bufferedSamples);
        if(!generation){generation=s.generation;start=cursor=view.startSeq;}
        CHECK(s.generation==generation && s.fromSeq<=cursor && cursor<=s.sealedToSeq);
        for(;cursor<s.sealedToSeq;++cursor){
            const auto index=cursor-s.fromSeq;uint64_t at=0;double value=0;
            std::memcpy(&at,bytes.data()+12+16*index,8);std::memcpy(&value,bytes.data()+20+16*index,8);
            const auto expectedTime=((cursor-start)*1000000000+rate-1)/rate;
            CHECK(at==origin+expectedTime);
            const double expected=expectedTime<75000000?1:expectedTime<150000000?-1:0.25;
            CHECK(std::isfinite(value) && std::abs(value-expected)<1e-6);
            hash.update(reinterpret_cast<const uint8_t*>(&expectedTime),8);hash.update(reinterpret_cast<const uint8_t*>(&value),8);++rows;
        }
    }
};
int main(int argc,char** argv){try{
    if(argc==3 && std::string(argv[1])=="--pipe"){app::CoreApplication host({argv[2]});return host.run();}
    CHECK(argc==4);const std::string factor=argv[1];const auto rate=static_cast<uint32_t>(std::stoul(argv[2]));const uint64_t origin=std::stoull(argv[3]);
    CHECK(rate==44100 || rate==48000);
    app::CoreApplication app({"audio-capture-"+std::to_string(std::chrono::steady_clock::now().time_since_epoch().count())});auto& session=app.sessionForTesting();
    session.components().registerFactory("test.audio.source",[](const registry::ComponentParams&){return std::make_unique<components::DcVoltageSource>(std::array<Pin,2>{Pin{"p"},Pin{"n"}},2);});
    session.components().registerFactory("test.audio.resistor",[](const registry::ComponentParams&){return std::make_unique<components::Resistor>(std::array<Pin,2>{Pin{"p"},Pin{"n"}},8);});
    session.components().registerFactory("test.audio.ground",[](const registry::ComponentParams&){return std::make_unique<components::Ground>(Pin{"p"});});
    const auto source=session.addComponent("test.audio.source",{}),resistor=session.addComponent("test.audio.resistor",{}),ground=session.addComponent("test.audio.ground",{});
    registry::ComponentParams params;params.properties["frequency"]=double(rate);const auto audio=session.addComponent("outputs.audio_out",params);
    session.connectWire(source,"p",resistor,"p");session.connectWire(resistor,"n",audio,"in");session.connectWire(source,"n",ground,"p");session.connectWire(audio,"gnd",ground,"p");
    uint64_t lastGeneration=0;
    for(unsigned epoch=0;epoch<2;++epoch){
        session.setProperty(source,"voltage",2.0);const auto base=origin+epoch*12345;session.scheduler().runUntil(base);
        session.beginExecutionIfNeeded();
        // runUntil starts an execution at its current time, rather than moving
        // the clock without acquisition. Begin a fresh, unsubscribed rate epoch
        // at base before attaching consumers; no pre-capture rows are retained.
        CHECK(!session.setProperty(audio,"frequency",1.0));
        CHECK(!session.setProperty(audio,"frequency",double(rate)));
        const auto fast=session.subscribeInstrumentHistory(audio,"audio-fast"),slow=session.subscribeInstrumentHistory(audio,"audio-slow");
        Trace a,b;unsigned holds=0;
        auto drain=[&](uint32_t id,Trace& trace){const auto view=session.getInstrumentCapture(id);const auto from=trace.generation?trace.cursor:view.startSeq;trace.consume(view,base,rate);
            session.noteInstrumentHistoryDelivered(id,trace.generation,from,trace.cursor);CHECK(session.acknowledgeInstrumentHistory(id,trace.generation,trace.cursor));};
        session.scheduler().scheduleAt(base+75000000,[&]{session.setProperty(source,"voltage",-2.0);});
        session.scheduler().scheduleAt(base+150000000,[&]{session.setProperty(source,"voltage",0.5);});
        if(factor=="switch"){
            session.scheduler().scheduleAt(base+25000000,[&]{session.scheduler().setRealTimeRate(3);});
            session.scheduler().scheduleAt(base+125000000,[&]{session.scheduler().setRealTimeRate(0);});
        }
        session.scheduler().scheduleAt(base+250000001,[&]{session.scheduler().pause();});
        session.scheduler().setRealTimeRate(factor=="switch"?1:std::stod(factor));session.scheduler().start();session.scheduler().resume();
        const auto deadline=std::chrono::steady_clock::now()+std::chrono::seconds(15);
        while(!session.scheduler().isPaused()){
            CHECK(std::chrono::steady_clock::now()<deadline);
            if(session.scheduler().flowControlWaiting()){
                const auto admitted=session.getInstrumentCapture(fast);
                if(!admitted.ready || !admitted.snapshot || admitted.snapshot->stats.bufferedSamples+1<components::AudioOut::kHistoryCapacity){std::this_thread::sleep_for(std::chrono::milliseconds(1));continue;}
                const auto other=session.getInstrumentCapture(slow);if(!other.ready || !other.snapshot)continue;
                const auto& stats=other.snapshot->stats;
                const auto acknowledged=std::min(admitted.acknowledgedToSeq,other.acknowledgedToSeq);
                CHECK(acknowledged<=stats.toSeq);const auto used=stats.toSeq-acknowledged;
                if(used>components::AudioOut::kHistoryCapacity)std::cerr<<"audio occupancy to="<<stats.toSeq<<" ack="<<acknowledged<<" first="<<admitted.startSeq<<" second="<<other.startSeq<<'\n';
                CHECK(used<=components::AudioOut::kHistoryCapacity);
                const auto fence=stats.latestNs+(components::AudioOut::kHistoryCapacity-used)*stats.sampleIntervalNs;
                const auto next=base+((stats.toSeq-std::min(admitted.startSeq,other.startSeq))*1000000000+rate-1)/rate;
                const auto at=session.scheduler().nowNs();
                // flowControlWaiting can still describe the preceding loop.
                // Wait for the computed retention fence and finish any sample
                // due at that same instant before asserting an immutable hold.
                if(at!=fence || next<=at || session.scheduler().consumerAdvanceLimitNs()!=fence)continue;
                std::this_thread::sleep_for(std::chrono::milliseconds(3));CHECK(session.scheduler().nowNs()==at);
                const auto first=session.getInstrumentCapture(fast),again=session.getInstrumentCapture(fast);CHECK(first.ready && first.snapshot && first.snapshot->state==again.snapshot->state);
                CHECK(!session.acknowledgeInstrumentHistory(fast,first.snapshot->stats.generation,first.snapshot->stats.toSeq));
                drain(fast,a);std::this_thread::sleep_for(std::chrono::milliseconds(3));CHECK(session.scheduler().nowNs()==at);
                const auto old=session.scheduler().realTimeRate();session.scheduler().setRealTimeRate(3);std::this_thread::sleep_for(std::chrono::milliseconds(3));CHECK(session.scheduler().nowNs()==at);
                session.scheduler().pause();drain(slow,b);std::this_thread::sleep_for(std::chrono::milliseconds(3));CHECK(session.scheduler().nowNs()==at && session.scheduler().isPaused());
                session.scheduler().setRealTimeRate(old);++holds;session.scheduler().resume();
            }else std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        CHECK(holds && session.scheduler().nowNs()==base+250000001);
        // Lifetime production exceeds one ring, but already acknowledged rows
        // no longer occupy retention credit. The old startSeq formula would
        // reject this valid state deterministically after the first hold.
        const auto finalFast=session.getInstrumentCapture(fast),finalSlow=session.getInstrumentCapture(slow);
        CHECK(finalFast.ready && finalSlow.ready && finalFast.snapshot && finalSlow.snapshot);
        const auto finalAck=std::min(finalFast.acknowledgedToSeq,finalSlow.acknowledgedToSeq);
        CHECK(finalAck>std::min(finalFast.startSeq,finalSlow.startSeq));
        CHECK(finalSlow.snapshot->stats.toSeq-std::min(finalFast.startSeq,finalSlow.startSeq)>components::AudioOut::kHistoryCapacity);
        CHECK(finalSlow.snapshot->stats.toSeq-finalAck<=components::AudioOut::kHistoryCapacity);
        session.stopSimulation();
        CHECK(session.getInstrumentCapture(fast).closed && session.getInstrumentCapture(slow).closed);drain(fast,a);drain(slow,b);
        CHECK(a.rows==rate/4+1 && b.rows==a.rows && a.generation>lastGeneration);lastGeneration=a.generation;
        const auto hash=a.hash.finalizeHex();CHECK(hash==b.hash.finalizeHex());
        CHECK(session.acknowledgeInstrumentHistory(fast,a.generation,a.cursor));CHECK(!session.acknowledgeInstrumentHistory(fast,a.generation+1,a.cursor));
        CHECK(session.unsubscribeInstrumentHistory(fast) && session.unsubscribeInstrumentHistory(slow));
        std::cout<<"audioCapture epoch="<<epoch<<" rate="<<rate<<" rows="<<a.rows<<" hash="<<hash<<" holds="<<holds<<" sealed=1 generations=fresh\n";
    }
    return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
