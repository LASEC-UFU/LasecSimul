// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <cstdint>
#include <optional>
namespace lasecsimul::mcu::lqemu {
// Optional checked-only read capability. Public plugin/QemuModule ABI stays intact.
class CheckedTimedModule {
public:
    virtual ~CheckedTimedModule()=default;
    virtual uint64_t readCheckedAt(uint64_t address,uint64_t acceptedNs)=0;
    /** Side-effect-free value preview for a guest read whose Core timestamp is
     * still in the future. Returning a value opts this exact address into
     * lookahead; nullopt keeps the existing accepted-instant-only behavior.
     * The Core must call readCheckedAt() exactly once at acceptedNs before the
     * guest resumes, and verify that it returns the previewed value. */
    virtual std::optional<uint64_t> previewCheckedReadAt(uint64_t,uint64_t) {return std::nullopt;}
};
}
