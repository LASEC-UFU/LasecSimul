// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <cstdint>
namespace lasecsimul::mcu::lqemu {
// Optional checked-only read capability. Public plugin/QemuModule ABI stays intact.
class CheckedTimedModule {
public:
    virtual ~CheckedTimedModule()=default;
    virtual uint64_t readCheckedAt(uint64_t address,uint64_t acceptedNs)=0;
};
}
