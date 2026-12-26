// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "CheckedFirmware.hpp"
#include <optional>
namespace lasecsimul::mcu {
struct CheckedFirmwareFile {
    enum class Format { Auto,Elf,Raw };
    std::filesystem::path library,descriptor,firmware;
    Format format=Format::Auto;
    std::optional<uint32_t> rawBase;
    size_t maximumFileBytes=64u*1024*1024;
    uint64_t maximumMemoryBytes=256u*1024*1024;
    // Internal owner boundary. Session file loads always enable this; direct
    // legacy callers retain their existing host mappings unless requested.
    bool managedMemory=false;
};
struct CheckedMcuFileLaunch {uint32_t componentIndex;CheckedFirmwareFile file;};
// Bounded cold read of validated CPU descriptor metadata; no native library.
std::vector<uint8_t> readCheckedChipDescriptorFile(const std::filesystem::path&);
// Cold path: validates the complete load plan, physical placement and M4
// vectors, finite AVR reset/storage, or exact direct Xtensa ELF entry before
// publishing an image. Xtensa raw/ROM/SPI boot is a separate pending path.
// Never loads/executes the provider DLL or establishes runtime support.
CheckedFirmware loadCheckedFirmwareFile(const CheckedFirmwareFile&);
}
