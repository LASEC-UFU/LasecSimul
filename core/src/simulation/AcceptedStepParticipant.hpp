#pragma once

#include <cstdint>
#include <functional>

namespace lasecsimul::simulation {

/** Optional shared Core contract for components backed by an independently executing engine.
 *
 * On an accepted virtual-time step, the session runs three global phases: request work from every
 * participant, collect every result, then publish every staged result. Implementations may use the
 * request/collect gap to run independent engines concurrently. They must not publish effects before
 * publishAcceptedStep(). If request or collection fails, cancelAcceptedStep() is called for every
 * participant so backends can retire in-flight work and enter a safe terminal state. Components
 * that cannot safely prepare work ahead of the barrier must not implement this contract.
 */
class AcceptedStepParticipant {
public:
    virtual ~AcceptedStepParticipant() = default;
    virtual void requestAcceptedStep(uint64_t previousNs, uint64_t nextNs) = 0;
    virtual void finishAcceptedStep() = 0;
    /** Publish a result staged by finishAcceptedStep(). Called only after every participant has
     * finished collection for this accepted timestamp. */
    virtual void publishAcceptedStep() = 0;
    /** Cancel staged or in-flight work after any participant fails. Must not throw. */
    virtual void cancelAcceptedStep() noexcept = 0;
};

/** Run one accepted timestamp through the shared prepare/collect/publish barrier.
 * `participantOf` maps each range entry to its AcceptedStepParticipant pointer. */
template<class Range,class ParticipantOf>
void executeAcceptedStepParticipants(const Range& entries,ParticipantOf&& participantOf,
                                     uint64_t previousNs,uint64_t nextNs) {
    try {
        for(const auto& entry:entries) std::invoke(participantOf,entry)->requestAcceptedStep(previousNs,nextNs);
        for(const auto& entry:entries) std::invoke(participantOf,entry)->finishAcceptedStep();
    } catch(...) {
        for(const auto& entry:entries) std::invoke(participantOf,entry)->cancelAcceptedStep();
        throw;
    }
    for(const auto& entry:entries) std::invoke(participantOf,entry)->publishAcceptedStep();
}

} // namespace lasecsimul::simulation
