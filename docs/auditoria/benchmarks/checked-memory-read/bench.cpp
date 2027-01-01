// SPDX-License-Identifier: GPL-3.0-or-later
#include "mcu/lqemu/CheckedMemoryBus.hpp"
#include <algorithm>
#include <array>
#include <chrono>
#include <cstdint>
#include <iostream>
#include <memory>
#include <thread>
#include <vector>

using namespace lasecsimul::mcu::lqemu;

int main() {
    constexpr unsigned words = 4096;
    constexpr unsigned readsPerRun = 4'000'000;
    auto data = std::make_shared<std::array<uint32_t, words>>();
    for (unsigned i = 0; i < words; ++i) (*data)[i] = i * 2654435761u;

    LqMemory* old = lq_memory_create();
    if (!old || lq_memory_map_direct(old, 0x20000000, sizeof(*data), data->data(), LQ_ACCESS_READ) != LQ_MEM_OK)
        return 2;
    CheckedMemoryBus current;
    CheckedMemoryRegion region{0x20000000, sizeof(*data), LQ_ACCESS_READ, data->data(), data};
    current.bind(std::span<const CheckedMemoryRegion>(&region, 1));
    const auto owner = std::this_thread::get_id();

    auto oldRun = [&](unsigned n) {
        uint64_t sum = 0;
        for (unsigned i = 0; i < n; ++i) {
            const uint32_t address = 0x20000000 + ((i * 4051u) & (words - 1)) * 4;
            if (owner != std::this_thread::get_id()) return uint64_t(0);
            if (address % 4) return uint64_t(0);
            void* host = nullptr;
            if (lq_memory_translate(old, address, 4, LQ_ACCESS_READ, &host) != LQ_MEM_OK || !host) return uint64_t(0);
            uint32_t value = 0;
            LqMmioResult result{};
            if (lq_memory_read(old, address, 4, 0, &value, &result) != LQ_MEM_OK) return uint64_t(0);
            sum += value;
        }
        return sum;
    };
    auto currentRun = [&](unsigned n) {
        uint64_t sum = 0;
        for (unsigned i = 0; i < n; ++i) {
            const uint32_t address = 0x20000000 + ((i * 4051u) & (words - 1)) * 4;
            uint32_t value = 0;
            if (current.read(address, 4, value) != LQ_MEM_OK) return uint64_t(0);
            sum += value;
        }
        return sum;
    };
    if (oldRun(100'000) != currentRun(100'000)) return 3;

    std::vector<double> oldMs, currentMs, pairedRatios;
    uint64_t checksum = 0;
    for (unsigned pair = 0; pair < 31; ++pair) {
        double oldPairMs = 0, currentPairMs = 0;
        for (unsigned mode = 0; mode < 2; ++mode) {
            const auto start = std::chrono::steady_clock::now();
            const bool oldMode = pair % 2 == mode;
            const uint64_t sum = oldMode ? oldRun(readsPerRun) : currentRun(readsPerRun);
            const auto stop = std::chrono::steady_clock::now();
            checksum += sum;
            const double ms = std::chrono::duration<double, std::milli>(stop - start).count();
            (oldMode ? oldMs : currentMs).push_back(ms);
            (oldMode ? oldPairMs : currentPairMs) = ms;
        }
        pairedRatios.push_back(oldPairMs / currentPairMs);
    }
    auto median = [](std::vector<double> values) {
        std::sort(values.begin(), values.end());
        return values[values.size() / 2];
    };
    const double oldMedian = median(oldMs);
    const double currentMedian = median(currentMs);
    const double pairedMedian = median(pairedRatios);
    const auto [minRatio, maxRatio] = std::minmax_element(pairedRatios.begin(), pairedRatios.end());
    std::cout << "pairs=" << oldMs.size() << " reads_per_run=" << readsPerRun
              << " old_translate_plus_read_ms=" << oldMedian
              << " current_bus_read_ms=" << currentMedian
              << " median_paired_speedup=" << pairedMedian
              << " paired_range=" << *minRatio << "-" << *maxRatio
              << " checksum=" << checksum << '\n';
    current.release();
    lq_memory_destroy(old);
    return 0;
}
