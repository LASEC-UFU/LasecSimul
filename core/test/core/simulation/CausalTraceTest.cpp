#include "lasecsimul/CausalTrace.hpp"

#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <string>
#ifdef _WIN32
#include <windows.h>
#else
#include <unistd.h>
#endif

using lasecsimul::trace::EventType;
using lasecsimul::trace::Mode;
using lasecsimul::trace::Record;
using lasecsimul::trace::Recorder;
using lasecsimul::trace::kVnextTraceLaneCount;
using lasecsimul::trace::kVnextTraceSequenceMask;
using lasecsimul::trace::vnextI2cTraceTransaction;

namespace {
struct Header {
    char magic[8];
    uint32_t version;
    uint32_t recordSize;
    uint64_t runId;
    uint64_t qpcFrequency;
    uint64_t qpcStart;
    uint64_t written;
    uint64_t dropped;
    uint64_t highWatermark;
};
static_assert(sizeof(Header) == 64);

bool setEnvironment(const char* key, const std::string& value) {
#ifdef _WIN32
    return _putenv_s(key, value.c_str()) == 0;
#else
    return setenv(key, value.c_str(), 1) == 0;
#endif
}

int fail(const char* message) {
    std::fprintf(stderr, "FAIL: %s\n", message);
    return 1;
}
}

int main(int argc, char** argv) {
    if (vnextI2cTraceTransaction(0, 1) != 1 ||
        vnextI2cTraceTransaction(1, 1) != (UINT64_C(1) << 56) + 1 ||
        vnextI2cTraceTransaction(1, 1) == vnextI2cTraceTransaction(0, 1) ||
        vnextI2cTraceTransaction(kVnextTraceLaneCount, 1) != 0 ||
        vnextI2cTraceTransaction(0, 0) != 0 ||
        vnextI2cTraceTransaction(0, kVnextTraceSequenceMask + 1) != 0)
        return fail("VNEXT_B causal transaction IDs must be unique across lanes and reject invalid values");

    if (argc != 2) return fail("expected off, counters, or detailed mode");
    const std::string mode = argv[1];
    if (mode != "off" && mode != "counters" && mode != "detailed") return fail("unknown mode");
    const auto tracePath = std::filesystem::temp_directory_path() /
        ("lasecsimul-causal-trace-" + mode + "-" + std::to_string(
#ifdef _WIN32
            GetCurrentProcessId()
#else
            static_cast<unsigned long long>(getpid())
#endif
        ) + ".bin");
    std::error_code ignored;
    std::filesystem::remove(tracePath, ignored);
    if (!setEnvironment("LASECSIMUL_CAUSAL_TRACE", mode)) return fail("could not set trace mode");
    if (!setEnvironment("LASECSIMUL_CAUSAL_TRACE_PATH", tracePath.string())) return fail("could not set trace path");
    if (!setEnvironment("LASECSIMUL_CAUSAL_TRACE_CAPACITY", mode == "detailed" ? "2" : ""))
        return fail("could not set trace capacity");

    Recorder& recorder = Recorder::instance();
    if (mode == "off") {
        if (recorder.mode() != Mode::Off || recorder.capacity() != 0) return fail("OFF must allocate no record buffer");
        recorder.record(EventType::I2cEnter, 1);
        if (recorder.written() != 0 || recorder.dropped() != 0) return fail("OFF must ignore records");
        recorder.flush();
        if (std::filesystem::exists(tracePath)) return fail("OFF must not create a trace file");
    } else if (mode == "counters") {
        if (recorder.mode() != Mode::Counters || recorder.capacity() != 0) return fail("COUNTERS must not allocate detailed records");
        recorder.record(EventType::I2cEnter, 1);
        recorder.record(EventType::I2cEnter, 2);
        recorder.record(EventType::I2cHandled, 1);
        recorder.record(EventType::QemuI2cRequestReady, 1);
        if (recorder.written() != 0 || recorder.dropped() != 0 || recorder.highWatermark() != 0)
            return fail("COUNTERS must keep aggregate event totals without detailed records");
        if (recorder.eventCount(EventType::I2cEnter) != 2 || recorder.eventCount(EventType::I2cHandled) != 1 ||
            recorder.eventCount(EventType::QemuI2cRequestReady) != 0)
            return fail("COUNTERS event totals are incorrect");
        recorder.flush();
        if (std::filesystem::exists(tracePath)) return fail("COUNTERS must not write detailed trace files");
    } else {
        if (recorder.mode() != Mode::Detailed || recorder.capacity() != 2) return fail("DETAILED must use its configured bounded capacity");
        recorder.setRuntimeIdentity({17, 3, 2});
        recorder.record(EventType::I2cEnter, 1);
        recorder.record(EventType::I2cHandled, 1, 1);
        recorder.record(EventType::I2cEnter, 2);
        if (recorder.written() != 2 || recorder.dropped() != 1 || recorder.highWatermark() != 2)
            return fail("DETAILED capacity and drop counters are incorrect");
        recorder.flush();
        if (!std::filesystem::exists(tracePath)) return fail("DETAILED did not write its trace");
        std::ifstream input(tracePath, std::ios::binary);
        Header header{};
        input.read(reinterpret_cast<char*>(&header), sizeof(header));
        if (!input || std::string(header.magic, 8) != "LSCTRCE1" || header.version != 2 ||
            header.recordSize != sizeof(Record) || header.written != 2 || header.dropped != 1 ||
            header.highWatermark != 2 || std::filesystem::file_size(tracePath) != sizeof(Header) + 2 * sizeof(Record))
            return fail("DETAILED trace header or payload size is invalid");
    }
    std::filesystem::remove(tracePath, ignored);
    return 0;
}
