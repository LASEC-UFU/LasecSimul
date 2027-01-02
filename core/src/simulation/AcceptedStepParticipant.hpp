#pragma once

#include <cstdint>
#include <functional>

namespace lasecsimul::simulation {

/** Optional shared Core contract for components backed by an independently executing engine.
 *
 * On an accepted virtual-time step, the session requests and collects every result, prepares every
 * publication, then publishes staged results. Implementations may use the request/collect gap to
 * run independent engines concurrently. They must not publish effects before publishAcceptedStep().
 * Potentially failing publication checks and allocations belong in
 * prepareAcceptedStepPublication(), before the first participant publishes. If request, collection,
 * or preparation fails, cancelAcceptedStep() is called for every participant so backends can retire
 * in-flight work and enter a safe terminal state. The final publication operation is noexcept;
 * participants contain local backend faults. Components that cannot safely prepare work ahead of
 * the barrier must not implement this contract.
 */
class AcceptedStepParticipant {
public:
    virtual ~AcceptedStepParticipant() = default;
    virtual void requestAcceptedStep(uint64_t previousNs, uint64_t nextNs) = 0;
    virtual void finishAcceptedStep() = 0;
    /** Validate and reserve every resource needed by publishAcceptedStep(). */
    virtual void prepareAcceptedStepPublication() = 0;
    /** Publish a result staged by finishAcceptedStep(). Called only after every participant has
     * finished collection and preparation for this accepted timestamp. Must contain backend errors. */
    virtual void publishAcceptedStep() noexcept = 0;
    /** Cancel staged or in-flight work after any participant fails. Must not throw. */
    virtual void cancelAcceptedStep() noexcept = 0;
};

/** Run one accepted timestamp through the shared prepare/collect/publish barrier.
 * `participantOf` maps each range entry to its AcceptedStepParticipant pointer. */
template<class Range,class ParticipantOf>
void executeAcceptedStepParticipants(Range& entries,ParticipantOf&& participantOf,
                                     uint64_t previousNs,uint64_t nextNs) {
    try {
        for(auto& entry:entries) std::invoke(participantOf,entry)->requestAcceptedStep(previousNs,nextNs);
        for(auto& entry:entries) std::invoke(participantOf,entry)->finishAcceptedStep();
        for(auto& entry:entries) std::invoke(participantOf,entry)->prepareAcceptedStepPublication();
    } catch(...) {
        for(auto& entry:entries) std::invoke(participantOf,entry)->cancelAcceptedStep();
        throw;
    }
    for(auto& entry:entries) std::invoke(participantOf,entry)->publishAcceptedStep();
}

} // namespace lasecsimul::simulation
