#pragma once

#include <cstdint>
#include <vector>

namespace lasecsimul::session {

/** Counters captured on the same owner-thread frame as a native history state. */
struct ComponentTelemetryHistoryStats {
    uint64_t totalRecorded = 0;
    uint64_t overwritten = 0;
    uint64_t cleared = 0;
    uint64_t clockRewinds = 0;
    uint64_t explicitResets = 0;
    uint64_t sampleIntervalNs = 0;
    uint64_t oldestNs = 0;
    uint64_t latestNs = 0;
    uint32_t bufferedSamples = 0;
    uint64_t generation = 1, fromSeq = 0, toSeq = 0, sealedToSeq = 0;
    uint32_t channels = 0;
    bool vectorHistory = false;
    uint32_t sampleRateHz = 0; // nonzero for rational audio acquisition
};

struct InstrumentHistorySnapshot {
    std::vector<uint8_t> state;
    ComponentTelemetryHistoryStats stats;
};

} // namespace lasecsimul::session
