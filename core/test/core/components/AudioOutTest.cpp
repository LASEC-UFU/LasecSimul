// SPDX-License-Identifier: GPL-3.0-or-later
#include "components/outputs/AudioOut.hpp"
#include "session/InstrumentHistoryCaptures.hpp"
#include <iostream>
#include <vector>
using namespace lasecsimul;
using components::AudioOut;
using simulation::Scheduler;
#define CHECK(x) do{if(!(x))throw std::runtime_error("line "+std::to_string(__LINE__)+": " #x);}while(0)
struct Matrix final:MnaMatrixView {
    double positive=0,negative=0,conductance=0;
    void addConductance(const Pin& a,const Pin& b,double v) override {CHECK(a.id=="in" && b.id=="gnd");conductance+=v;}
    void addCurrent(const Pin&,const Pin&,double) override {}
    void addVoltageSource(const Pin&,const Pin&,double) override {}
    void addConductanceToGround(const Pin&,double) override {}
    void addCurrentToGround(const Pin&,double) override {}
    double getNodeVoltage(const Pin& p) const override {return p.id=="in"?positive:negative;}
    double getBranchCurrent() const override {return 0;}
};
struct Row{uint64_t ns;double value;};
static std::vector<Row> rows(const AudioOut& audio) {
    std::vector<uint8_t> bytes(audio.historyStateSize());CHECK(audio.getState(bytes.data(),bytes.size())==bytes.size());
    uint32_t count=0;std::memcpy(&count,bytes.data()+8,4);CHECK(bytes.size()==12+16ull*count);
    std::vector<Row> result(count);for(size_t i=0;i<count;++i){std::memcpy(&result[i].ns,bytes.data()+12+16*i,8);std::memcpy(&result[i].value,bytes.data()+20+16*i,8);}return result;
}
template<class F>static void refused(F f){bool thrown=false;try{f();}catch(const std::exception&){thrown=true;}CHECK(thrown);}
int main(){try{
    Scheduler scheduler(1,[]{return false;});Matrix matrix;matrix.negative=3;matrix.positive=8;
    auto audio=AudioOut::create(scheduler,{},{});CHECK(audio->pins().size()==2 && audio->sampleRateHz()==48000);
    audio->stamp(matrix);CHECK(matrix.conductance==0.125);
    audio->beginHistory();audio->observeSolution(matrix);audio->sampleAcceptedAt(0);
    CHECK(rows(*audio).size()==1 && rows(*audio)[0].value==5 && audio->historyStats().sealedToSeq==0);
    matrix.positive=10;audio->observeSolution(matrix);audio->sampleAcceptedAt(0);
    CHECK(rows(*audio)[0].value==7 && audio->historyStats().toSeq==1 && !audio->historyStats().sealedToSeq);
    audio->sampleAcceptedAt(1);CHECK(audio->historyStats().sealedToSeq==1);
    // Speculative solver state changes neither committed rows nor the latest accepted value.
    matrix.positive=std::numeric_limits<double>::quiet_NaN();audio->observeSolution(matrix);
    std::array<uint8_t,8> latest{};CHECK(audio->getTelemetryState(latest.data(),8)==8);double value=0;std::memcpy(&value,latest.data(),8);CHECK(value==7 && rows(*audio)[0].value==7);
    matrix.positive=4;audio->observeSolution(matrix);const auto due=*audio->nextSampleNs();CHECK(due==20834);audio->sampleAcceptedAt(due);
    CHECK(rows(*audio)[1].value==1 && audio->historyStats().sealedToSeq==1);
    audio->closeHistory();CHECK(audio->historyStats().sealedToSeq==2);audio->sampleAcceptedAt(due+1);CHECK(rows(*audio).size()==2);
    const auto oldGen=audio->historyStats().generation;audio->beginHistory();CHECK(audio->historyStats().generation>oldGen && rows(*audio).empty());
    uint64_t checked=0;
    for(uint32_t rate:{1u,1000u,44100u,48000u,192000u}){
        AudioOut stream(scheduler,{Pin{"in"},Pin{"gnd"}},8,rate);stream.beginHistory();
        const uint64_t count=uint64_t(rate)*2+1;
        for(uint64_t n=0;n<count;++n){
            const uint64_t expected=(n*1000000000+rate-1)/rate;
            CHECK(stream.nextSampleNs()==expected);matrix.positive=double(n%113)-20;stream.observeSolution(matrix);stream.sampleAcceptedAt(expected);++checked;
        }
        const auto s=stream.historyStats();const auto data=rows(stream);CHECK(s.toSeq==count && s.sampleRateHz==rate && s.sampleIntervalNs==1000000000/rate);
        CHECK(s.overwritten==(count>AudioOut::kHistoryCapacity?count-AudioOut::kHistoryCapacity:0));
        CHECK(data.back().ns==2000000000 && s.sealedToSeq==count-1);
        for(size_t i=0;i<data.size();++i){const auto n=s.fromSeq+i;CHECK(data[i].ns==(n*1000000000+rate-1)/rate && data[i].value==double(n%113)-23);}
        stream.closeHistory();CHECK(stream.historyStats().sealedToSeq==count);
    }
    AudioOut retained(scheduler,{Pin{"in"},Pin{"gnd"}});retained.beginHistory();auto guard=std::make_shared<components::HistoryRetentionGuard>();
    uint64_t accepted=0;guard->clock=[&]{return accepted;};guard->capacity=AudioOut::kHistoryCapacity;guard->generation=retained.historyStats().generation;guard->retaining=true;retained.setHistoryRetentionGuard(guard);
    for(size_t i=0;i<AudioOut::kHistoryCapacity;++i){accepted=*retained.nextSampleNs();retained.observeSolution(matrix);retained.sampleAcceptedAt(accepted);}
    accepted=*retained.nextSampleNs();refused([&]{retained.sampleAcceptedAt(accepted);});CHECK(!retained.historyStats().overwritten);
    guard->protectedFromSeq=1;retained.sampleAcceptedAt(accepted);CHECK(retained.historyStats().fromSeq==1 && retained.historyStats().overwritten==1);
    AudioOut missing(scheduler,{Pin{"in"},Pin{"gnd"}});missing.beginHistory();missing.observeSolution(matrix);missing.sampleAcceptedAt(0);
    refused([&]{missing.sampleAcceptedAt(*missing.nextSampleNs()+1);});CHECK(missing.historyStats().totalRecorded==1);
    for(double rate:{0.0,192001.0,48000.5,std::numeric_limits<double>::infinity()})refused([&]{AudioOut::create(scheduler,{},{{"frequency",rate}});});
    refused([&]{AudioOut::create(scheduler,{},{{"impedance",-1.0}});});
    audio->closeHistory();auto descriptors=audio->propertyDescriptors();const auto generation=audio->historyStats().generation;
    descriptors[1].set(44100.0);CHECK(audio->historyStats().generation>generation && audio->sampleRateHz()==44100);
    const auto changed=audio->historyStats().generation;descriptors[1].set(44100.0);CHECK(audio->historyStats().generation==changed);
    Scheduler far(1,[]{return false;});far.setMaximumTimeStepNs(UINT64_MAX-1);far.runUntil(UINT64_MAX-10);
    AudioOut edge(far,{Pin{"in"},Pin{"gnd"}},8,192000);edge.beginHistory();edge.observeSolution(matrix);CHECK(edge.nextSampleNs()==UINT64_MAX-10);
    edge.sampleAcceptedAt(UINT64_MAX-10);CHECK(!edge.nextSampleNs());
    AudioOut pending(scheduler,{Pin{"in"},Pin{"gnd"}});session::InstrumentHistoryCaptures captures(1<<20);
    auto stats=[&]{const auto s=pending.historyStats();return session::ComponentTelemetryHistoryStats{s.totalRecorded,s.overwritten,s.cleared,s.clockRewinds,s.explicitResets,s.sampleIntervalNs,s.oldestNs,s.latestNs,s.bufferedSamples,s.generation,s.fromSeq,s.toSeq,s.sealedToSeq,1,false,s.sampleRateHz};};
    auto snapshot=[&]{std::vector<uint8_t> bytes(pending.historyStateSize());CHECK(pending.getState(bytes.data(),bytes.size())==bytes.size());return session::InstrumentHistorySnapshot{std::move(bytes),stats()};};
    auto registration=captures.subscribe(0,AudioOut::kHistoryCapacity,pending.maximumHistoryStateSize(),stats,snapshot,[]{return uint64_t(0);},false,"audio-pending");
    pending.setHistoryRetentionGuard(registration.guard);pending.beginHistory();pending.observeSolution(matrix);pending.sampleAcceptedAt(0);captures.advanceLimit(0,0);
    const auto view=captures.view(registration.id);CHECK(view.ready && !view.closed && view.snapshot && view.snapshot->stats.toSeq==1 && view.snapshot->stats.sealedToSeq==0);
    const auto currentGeneration=pending.historyStats().generation;
    refused([&]{pending.propertyDescriptors()[1].set(44100.0);});CHECK(pending.historyStats().generation==currentGeneration && pending.sampleRateHz()==48000);
    pending.closeHistory();captures.closeAll();CHECK(captures.view(registration.id).snapshot->stats.sealedToSeq==1);
    std::cout<<"Audio unit: rationalSamples="<<checked<<" tail=sealed overflow=bounded retention=guarded candidates=uncommitted\n";return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
