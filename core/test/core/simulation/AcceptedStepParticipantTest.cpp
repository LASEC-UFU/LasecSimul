#include "simulation/AcceptedStepParticipant.hpp"
#include "simulation/SparseSet.hpp"

#include <array>
#include <iostream>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

using lasecsimul::simulation::AcceptedStepParticipant;
using lasecsimul::simulation::executeAcceptedStepParticipants;

namespace {
struct Participant final : AcceptedStepParticipant {
    std::string name;
    std::vector<std::string>& events;
    bool failOnFinish = false;
    bool failOnPrepare = false;
    Participant(std::string value,std::vector<std::string>& output):name(std::move(value)),events(output) {}
    void requestAcceptedStep(uint64_t previous,uint64_t next) override {
        if(previous!=10 || next!=20) throw std::runtime_error("wrong accepted interval");
        events.push_back(name+".request");
    }
    void finishAcceptedStep() override {
        events.push_back(name+".collect");
        if(failOnFinish) throw std::runtime_error("injected collection failure");
    }
    void prepareAcceptedStepPublication() override {
        events.push_back(name+".prepare");
        if(failOnPrepare) throw std::runtime_error("injected publication preparation failure");
    }
    void publishAcceptedStep() noexcept override { events.push_back(name+".publish"); }
    void cancelAcceptedStep() noexcept override { events.push_back(name+".cancel"); }
};

bool verifiesGlobalPublishBarrier() {
    std::vector<std::string> events;
    events.reserve(16);
    Participant a{"A",events},b{"B",events};
    std::array participants{&a,&b};
    executeAcceptedStepParticipants(participants,[](auto* item){return item;},10,20);
    const std::vector<std::string> expected{"A.request","B.request","A.collect","B.collect",
        "A.prepare","B.prepare","A.publish","B.publish"};
    if(events!=expected) { std::cerr<<"publish barrier order mismatch\n";return false; }
    return true;
}

bool verifiesFailureCancelsWithoutPublishing() {
    std::vector<std::string> events;
    events.reserve(16);
    Participant a{"A",events},b{"B",events};b.failOnFinish=true;
    std::array participants{&a,&b};
    bool threw=false;
    try { executeAcceptedStepParticipants(participants,[](auto* item){return item;},10,20); }
    catch(const std::runtime_error& error) { threw=std::string(error.what())=="injected collection failure"; }
    const std::vector<std::string> expected{"A.request","B.request","A.collect","B.collect","A.cancel","B.cancel"};
    if(!threw || events!=expected) { std::cerr<<"failure cancellation order mismatch\n";return false; }
    return true;
}

bool verifiesPreparationFailureCancelsWithoutPublishing() {
    std::vector<std::string> events;events.reserve(16);
    Participant a{"A",events},b{"B",events};b.failOnPrepare=true;
    std::array participants{&a,&b};bool threw=false;
    try { executeAcceptedStepParticipants(participants,[](auto* item){return item;},10,20); }
    catch(const std::runtime_error& error) { threw=std::string(error.what())=="injected publication preparation failure"; }
    const std::vector<std::string> expected{"A.request","B.request","A.collect","B.collect",
        "A.prepare","B.prepare","A.cancel","B.cancel"};
    if(!threw || events!=expected) { std::cerr<<"preparation cancellation order mismatch\n";return false; }
    return true;
}

bool verifiesDirtySetReservationPreservesMembership() {
    lasecsimul::simulation::SparseSet<uint32_t> dirty(8);
    if(!dirty.insert(2) || !dirty.insert(6)) return false;
    const auto beforeSize=dirty.dense().size();
    const auto beforeFirst=dirty.dense()[0],beforeSecond=dirty.dense()[1];
    dirty.reserveAdditional(3);
    if(dirty.dense().size()!=beforeSize || dirty.dense()[0]!=beforeFirst || dirty.dense()[1]!=beforeSecond) return false;
    return dirty.insert(1) && dirty.insert(3) && dirty.insert(4) && dirty.size()==5;
}
}

int main() {
    if(!verifiesGlobalPublishBarrier() || !verifiesFailureCancelsWithoutPublishing() ||
       !verifiesPreparationFailureCancelsWithoutPublishing() ||
       !verifiesDirtySetReservationPreservesMembership()) return 1;
    std::cout<<"AcceptedStepParticipant global publish barrier passed\n";
    return 0;
}
