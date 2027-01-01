#pragma once

#include <cstdint>

namespace lasecsimul::simulation {

/** Optional shared Core contract for components backed by an independently executing engine.
 *
 * On an accepted virtual-time step, the session first calls requestAcceptedStep() for every
 * participant, then calls finishAcceptedStep() for every participant. Implementations may use
 * that gap to run independent engines concurrently. They must not publish effects before the
 * finish phase, and both phases receive the same accepted virtual-time boundary. Components that
 * cannot safely prepare work ahead of the barrier must not implement this contract.
 */
class AcceptedStepParticipant {
public:
    virtual ~AcceptedStepParticipant() = default;
    virtual void requestAcceptedStep(uint64_t previousNs, uint64_t nextNs) = 0;
    virtual void finishAcceptedStep() = 0;
};

} // namespace lasecsimul::simulation
