// Passo 5 do plano FPGA/VHDL (golden-puzzling-quasar.md): prova de ponta a ponta de VERDADE --
// SimulationSession + Scheduler reais, componentes eletricos built-in reais (Clock/Rail) fiados a
// um FpgaComponent real, rodando GHDL de verdade via TimeStepCommitFn. Isto e o que os Casos A
// (combinacional) e B (sequencial, clock real) do plano pedem. Mesma convencao de self-skip das
// outras rodadas reais.
#include "components/sources/Clock.hpp"
#include "components/sources/Rail.hpp"
#include "fpga/FpgaComponent.hpp"
#include "fpga/GhdlBackend.hpp"
#include "plugins/GlobalPluginCache.hpp"
#include "session/SimulationSession.hpp"
#include "lasecsimul/Sha256.hpp"
#include "mcu/McuComponent.hpp"
#include "mcu/lqemu/CheckedStm32RccAdapter.hpp"
#include "NativeInstrumentCapture.hpp"
#include "MixedAudioCapture.hpp"
#include "NativeAdmissionTest.hpp"

#include <chrono>
#include <array>
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

using namespace lasecsimul;
using namespace lasecsimul::fpga;
namespace fs = std::filesystem;

#define TEST_CHECK(expr)                                                                                             \
    do {                                                                                                             \
        if (!(expr)) throw std::runtime_error(std::string("check failed: ") + #expr + " (line " + std::to_string(__LINE__) + ")"); \
    } while (false)

namespace {

std::string uniqueSuffix() {
    return std::to_string(std::chrono::steady_clock::now().time_since_epoch().count());
}

#if defined(_WIN32)
constexpr const char* kVpiModuleRelativePath = "/fpga/ghdl-vpi/build/win-x64/lasecsimul_vpi.dll";
#elif defined(__APPLE__)
constexpr const char* kVpiModuleRelativePath = "/fpga/ghdl-vpi/build/macos-universal/liblasecsimul_vpi.dylib";
#else
constexpr const char* kVpiModuleRelativePath = "/fpga/ghdl-vpi/build/linux-x64/liblasecsimul_vpi.so";
#endif

bool ghdlAvailable() {
    fpga::GhdlProcessManager probe;
    try {
        probe.start(fpga::GhdlLaunchSpec{"ghdl", {"--version"}, {}, {}, {}});
    } catch (const std::exception&) {
        return false;
    }
    const std::optional<int> exitCode = probe.waitForExit(std::chrono::seconds(3));
    if (!exitCode) {
        probe.kill();
        return false;
    }
    return probe.logs().find("GHDL") != std::string::npos;
}

void registerCommon(registry::ComponentRegistry& reg) {
    reg.registerFactory("sources.rail", [](const registry::ComponentParams& p) {
        return std::make_unique<components::Rail>(Pin{"out"}, p.property("voltage", 0.0));
    });
}

struct FpgaPacedSample {
    uint64_t timestamp;
    unsigned count;
    bool combinational;
    int64_t plcScanTimestamp = -1;
    bool plcOutput = false;
    bool plcAcknowledged = false;
    bool mcuOutput = false;
    bool peerOutput = false;
    bool operator==(const FpgaPacedSample&) const = default;
};

plc::PlcNativeModule pacingPlcModule() {
    plc::PlcNativeModule module;
#if defined(_WIN32)
    module.targetPlatform = "windows";
#elif defined(__APPLE__)
    module.targetPlatform = "darwin";
#else
    module.targetPlatform = "linux";
#endif
#if defined(__aarch64__) || defined(_M_ARM64)
    module.targetArch = "arm64";
#elif defined(_WIN64) || defined(__x86_64__)
    module.targetArch = "x64";
#else
    module.targetArch = "unknown";
#endif
    module.workerProtocolVersion = 1;
    module.programName = "hello";
    module.nativeBinaryRef = LASECSIMUL_TEST_PLC_WORKER_HELLO_BINARY;
    module.artifactHash = Sha256::hashFile(module.nativeBinaryRef);
    module.exportedIo = {{"di0", "di0", "input", "BOOL"}, {"do0", "do0", "output", "BOOL"}};
    return module;
}

std::vector<FpgaPacedSample> testCombinationalAndSequentialAgainstRealScheduler(
    const std::string& vpiModulePath, double hostRate = -1, bool changeRate = false,
    bool mixedPlc = false, bool mixedMcu = false) {
    std::vector<FpgaPacedSample> samples;
    const char* checkedMode = std::getenv("LASECSIMUL_TEST_MIXED_CHECKED");
    const bool checked = mixedMcu && checkedMode;
    TEST_CHECK(!checked || std::string(checkedMode)=="exclusive" || std::string(checkedMode)=="service");
    unsigned checkedCycles=1;
    if(const char* cycles=std::getenv("LASECSIMUL_TEST_MIXED_CHECKED_CYCLES")){
        checkedCycles=static_cast<unsigned>(std::stoul(cycles));
        TEST_CHECK(checked && std::string(checkedMode)=="service" && checkedCycles>=1 && checkedCycles<=16);
    }
    unsigned checkedPeers=1;
    if(const char* peers=std::getenv("LASECSIMUL_TEST_MIXED_CHECKED_PEERS")){
        checkedPeers=static_cast<unsigned>(std::stoul(peers));
        TEST_CHECK(checked && std::string(checkedMode)=="service" && checkedPeers==2);
    }
    const char* mcuInput = checked ? "PA0" : "PB0";
    const char* mcuOutput = checked ? "PC13" : "PB1";
    std::optional<mcu::CheckedFirmware> checkedImage;
    std::optional<mcu::CheckedFirmware> peerImage;
    std::vector<uint8_t> checkedDescriptor;
    uint8_t* checkedRam = nullptr;
    std::weak_ptr<void> checkedRamLease;
    uint8_t* peerRam=nullptr;
    std::weak_ptr<void> peerRamLease;
    uint64_t peerGeneration=0,previousPeerGeneration=0;
    uint64_t checkedGeneration = 0;
    uint64_t previousExecution=0,previousGeneration=0;
    std::thread::id checkedOwner;
    std::vector<FpgaPacedSample> firstEpoch;
    if (checked) {
        const char* library=std::getenv("LASECSIMUL_TEST_CHECKED_LIBRARY");
        const char* descriptor=std::getenv("LASECSIMUL_TEST_CHECKED_DESCRIPTOR");
        const char* firmware=std::getenv("LASECSIMUL_TEST_MIXED_MCU_FIRMWARE");
        TEST_CHECK(library && descriptor && firmware);
        mcu::CheckedFirmwareFile file;file.library=library;file.descriptor=descriptor;file.firmware=firmware;
        checkedImage=mcu::loadCheckedFirmwareFile(file);checkedDescriptor=checkedImage->descriptor;
        for (const auto& map:checkedImage->memory) if(map.base==0x20000000){checkedRam=static_cast<uint8_t*>(map.host);checkedRamLease=map.owner;}
        TEST_CHECK(checkedRam && checkedImage->model=="cortex-m4f");
    }
    const auto loadPeer=[&]{
        if(checkedPeers==1)return;
        mcu::CheckedFirmwareFile file;file.library=std::getenv("LASECSIMUL_TEST_CHECKED_LIBRARY");
        file.descriptor=std::getenv("LASECSIMUL_TEST_CHECKED_DESCRIPTOR");
        const char* firmware=std::getenv("LASECSIMUL_TEST_MIXED_PEER_FIRMWARE");TEST_CHECK(firmware);file.firmware=firmware;
        peerImage=mcu::loadCheckedFirmwareFile(file);peerRam=nullptr;
        for(const auto& map:peerImage->memory)if(map.base==0x20000000){peerRam=static_cast<uint8_t*>(map.host);peerRamLease=map.owner;}
        TEST_CHECK(peerRam && peerRam!=checkedRam && peerImage->descriptor==checkedDescriptor);
    };
    loadPeer();
    const fs::path workDir = fs::temp_directory_path() / ("lasecsimul-fpga-component-" + uniqueSuffix());
    const fs::path cacheDir = workDir / "cache";
    const fs::path vhdlFile = workDir / "component_test.vhd";
    fs::create_directories(workDir);
    {
        // Um único entity cobrindo os dois casos de aceite do plano: `led_and` é combinacional
        // (Caso A), `count` é um contador de 4 bits avançado por um clock REAL do Scheduler
        // (Caso B) -- um compile só, dois comportamentos verificados.
        std::ofstream out(vhdlFile);
        out << "library ieee;\n"
               "use ieee.std_logic_1164.all;\n"
               "use ieee.numeric_std.all;\n"
               "entity component_test is\n"
               "    port (\n"
               "        clk     : in  std_logic;\n"
               "        sw0     : in  std_logic;\n"
               "        sw1     : in  std_logic;\n"
               "        plc_ack : in  std_logic;\n"
               "        ack_echo: out std_logic;\n"
               "        led_and : out std_logic;\n"
               "        count   : out std_logic_vector(3 downto 0)\n"
               "    );\n"
               "end entity;\n"
               "architecture rtl of component_test is\n"
               "    signal counter : unsigned(3 downto 0) := (others => '0');\n"
               "begin\n"
               "    led_and <= sw0 and sw1;\n"
               "    ack_echo <= plc_ack;\n"
               "    process(clk)\n"
               "    begin\n"
               "        if rising_edge(clk) then\n"
               "            counter <= counter + 1;\n"
               "        end if;\n"
               "    end process;\n"
               "    count <= std_logic_vector(counter);\n"
               "end architecture;\n";
    }

    plugins::GlobalPluginCache cache;
    if (mixedMcu && !checked) {
        const char* adapter = std::getenv("LASECSIMUL_TEST_MIXED_MCU_ADAPTER");
        TEST_CHECK(adapter && fs::exists(adapter));
        cache.setActiveMcuModule("st.stm32f405", cache.loader().loadMcuPlugin(adapter));
    }
    session::SimulationSession session(cache);
    registerCommon(session.components());

    session.components().registerFactory("sources.clock", [&session, hostRate, mixedPlc](const registry::ComponentParams&) {
        return std::make_unique<components::Clock>(session.scheduler(), Pin{"out"}, 3.3,
                                                   hostRate < 0 ? 1'000'000.0 : mixedPlc ? 10.0 : 100.0, true);
    });

    // ComponentRegistry::Factory só recebe ComponentParams -- neste teste direto (sem IPC, mesma
    // convenção de bus_test.cpp/simulide_sources_meters_test.cpp) o caminho do VHDL/top/standard
    // são fechados por referência no lambda em vez de passados via properties (produção real usa
    // os campos estruturados de ComponentParams, Step 6 -- fora de escopo aqui). `compile()`+
    // `start()` acontecem AQUI DENTRO, antes de devolver a instância, e `fpgaComponentPtr` é
    // capturado pra o corpo do teste conseguir logs/controller sem precisar de um accessor que
    // SimulationSession não expõe publicamente.
    FpgaComponent* fpgaComponentPtr = nullptr;
    session.components().registerFactory(
        "digital.generic_fpga", [&session, &vpiModulePath, &cacheDir, &vhdlFile, &fpgaComponentPtr](
                                    const registry::ComponentParams&) {
            FpgaComponentConfig config;
            config.ports = {
                PortSpec{"clk", true, 1, true},      PortSpec{"sw0", true, 1, true}, PortSpec{"sw1", true, 1, true},
                PortSpec{"plc_ack", true, 1, true}, PortSpec{"ack_echo", false, 1, true},
                PortSpec{"led_and", false, 1, true}, PortSpec{"count", false, 4, true},
            };
            config.sources = {vhdlFile.string()};
            config.topEntity = "component_test";
            config.standard = "08";
            config.vcc = 3.3;

            GhdlBackendOptions options;
            options.ghdlBinary = "ghdl";
            options.vpiModulePath = vpiModulePath;
            options.cacheRootDir = cacheDir.string();
            auto backend = std::make_unique<GhdlBackend>(options);

            auto component = std::make_unique<FpgaComponent>(session.scheduler(), std::move(backend), config);
            fpgaComponentPtr = component.get();
            component->start(); // lança se compile() falhar -- propaga por addComponent()

            return component;
        });

    const uint32_t fpga = session.addComponent("digital.generic_fpga", {});
    TEST_CHECK(fpgaComponentPtr != nullptr);
    FpgaComponent& fpgaComponent = *fpgaComponentPtr;

    registry::ComponentParams railHigh;
    railHigh.properties["voltage"] = 3.3;
    const uint32_t clock = session.addComponent("sources.clock", {});
    const uint32_t sw0 = session.addComponent("sources.rail", railHigh);
    const uint32_t sw1 = session.addComponent("sources.rail", railHigh);

    session.connectWire(clock, "out", fpga, "clk");
    session.connectWire(sw0, "out", fpga, "sw0");
    session.connectWire(sw1, "out", fpga, "sw1");
    std::optional<uint32_t> plcIndex;
    std::optional<uint32_t> mcuIndex;
    std::optional<uint32_t> peerIndex;
    mcu::McuComponent* mcuPtr = nullptr;
    mcu::McuComponent* peerPtr = nullptr;
    if (mixedPlc) {
        plcIndex = session.addComponent("plc.instance", {});
        session.loadPlcArtifact(*plcIndex, pacingPlcModule());
        session.setPlcTaskIntervalNs(*plcIndex, 100'000'000);
        session.connectWire(fpga, "led_and", *plcIndex, "di0");
        if (mixedMcu) {
            if (!checked) session.registerKnownMcuTypes();
            session.components().registerFactory("mcu.mixed-stm32", [&](const registry::ComponentParams&) {
                auto component = std::make_unique<mcu::McuComponent>(
                    checked ? mcu::lqemu::makeCheckedStm32RccAdapter(checkedDescriptor) :
                              session.mcus().create("st.stm32f405"), session.scheduler());
                if(!mcuPtr)mcuPtr = component.get();else peerPtr=component.get();
                return component;
            });
            mcuIndex = session.addComponent("mcu.mixed-stm32", {});
            session.connectWire(*plcIndex, "do0", *mcuIndex, mcuInput);
            if(checkedPeers==2){
                peerIndex=session.addComponent("mcu.mixed-stm32",{});TEST_CHECK(peerPtr && peerPtr!=mcuPtr);
                session.connectWire(*mcuIndex,mcuOutput,*peerIndex,mcuInput);
                session.connectWire(*peerIndex,mcuOutput,fpga,"plc_ack");
            }else session.connectWire(*mcuIndex, mcuOutput, fpga, "plc_ack");
        } else session.connectWire(*plcIndex, "do0", fpga, "plc_ack");
    } else {
        const uint32_t low = session.addComponent("sources.rail", {});
        session.connectWire(low, "out", fpga, "plc_ack");
    }
    std::unique_ptr<test::NativeInstrumentCapture> nativeCapture;
    std::unique_ptr<test::MixedAudioCapture> mixedAudio;
    if(const char* audio=std::getenv("LASECSIMUL_TEST_MIXED_AUDIO");audio && std::string(audio)=="1") {
        TEST_CHECK(checked && mixedPlc && mcuIndex && checkedCycles==1);
        mixedAudio=std::make_unique<test::MixedAudioCapture>(session,*mcuIndex,*plcIndex,fpga);
    }
    const char* nativeMode=std::getenv("LASECSIMUL_TEST_NATIVE_CAPTURE");
    if(nativeMode && std::string(nativeMode)!="none") {
        TEST_CHECK(mixedMcu && mixedPlc && !checked && (std::string(nativeMode)=="baseline" || std::string(nativeMode)=="retained"));
        const char* output=std::getenv("LASECSIMUL_TEST_NATIVE_CAPTURE_DIR");TEST_CHECK(output);
        nativeCapture=std::make_unique<test::NativeInstrumentCapture>(session,*mcuIndex,*plcIndex,fpga,clock,
            std::string(nativeMode)=="retained",output);
    }
    // Sem componente Ground: todo pino aqui (Clock/Rail/FpgaComponent) crava via
    // addConductanceToGround/addCurrentToGround, já referenciado à terra global diretamente --
    // não existe malha de dois terminais precisando de um retorno físico explícito neste circuito
    // (diferente do teste de bateria+resistor em simulide_sources_meters_test.cpp).

    try {
        // Assenta a rodada inicial (aplica sw0/sw1 no FPGA, delta cycle resolve led_and) --
        // Caso A: combinacional, sw0=sw1=3.3V (One) -> led_and deveria virar One.
        for (int i = 0; i < 20 && session.settleStep(); ++i) {
        }
        if (!mixedMcu) session.scheduler().runUntil(1);

        const double ledVoltage = session.nodeVoltageOfPin(fpga, "led_and");
        if (!mixedMcu) TEST_CHECK(ledVoltage > 1.65);
        std::printf("OK: Caso A (combinacional) -- sw0=sw1=3.3V produz led_and alto via Scheduler real\n");

        // Caso B: contador avancando por clock REAL do Scheduler (1MHz, half-period=500ns) --
        // roda tempo suficiente pra varias bordas de subida, confere que o contador saiu de zero.
        std::vector<std::chrono::steady_clock::time_point> sampleWallTimes;
        if (hostRate >= 0) {
          for(unsigned epoch=0;epoch<checkedCycles;++epoch){
            samples.clear();
            sampleWallTimes.clear();
            std::array<uint32_t,4> peerWords{};
            if(epoch){
                TEST_CHECK(session.scheduler().hasOwnerWorker() && !session.scheduler().isRunning() && session.scheduler().nowNs()==0);
                session.loadPlcArtifact(*plcIndex,pacingPlcModule());session.runFpga(fpga);
                mcu::CheckedFirmwareFile file;file.library=std::getenv("LASECSIMUL_TEST_CHECKED_LIBRARY");
                file.descriptor=std::getenv("LASECSIMUL_TEST_CHECKED_DESCRIPTOR");file.firmware=std::getenv("LASECSIMUL_TEST_MIXED_MCU_FIRMWARE");
                checkedImage=mcu::loadCheckedFirmwareFile(file);checkedRam=nullptr;
                for(const auto& map:checkedImage->memory)if(map.base==0x20000000){checkedRam=static_cast<uint8_t*>(map.host);checkedRamLease=map.owner;}
                TEST_CHECK(checkedRam && checkedImage->descriptor==checkedDescriptor);
                loadPeer();
            }
            auto& scheduler = session.scheduler();
            const auto mcuPosition = [&]() -> std::optional<uint64_t> {
                if (!mcuPtr) return std::nullopt;
                // This fixture starts at zero. Checked progress is relative to
                // its acquisition origin, while legacy pacing is absolute.
                return checked ? std::optional<uint64_t>(mcuPtr->latestVirtualTimeNs()) : mcuPtr->pacingPositionNs();
            };
            scheduler.configureAdaptiveTimeStep(nativeCapture?100'000:1'000'000, 1, false);
            scheduler.setMaximumTimeStepNs(nativeCapture?100'000:1'000'000);
            scheduler.setRealTimeRate(hostRate);
            const bool consumerFence=mixedMcu && std::getenv("LASECSIMUL_TEST_CONSUMER_FENCE") &&
                std::string(std::getenv("LASECSIMUL_TEST_CONSUMER_FENCE"))=="1";
            TEST_CHECK(!nativeCapture || !consumerFence);
            TEST_CHECK(!mixedAudio || !consumerFence);
            const auto consumerLimit=std::make_shared<std::atomic<uint64_t>>(50'000'000);
            if(consumerFence) scheduler.setConsumerAdvanceLimitCallback([consumerLimit] {
                const uint64_t value=consumerLimit->load(std::memory_order_acquire);
                return value==UINT64_MAX ? std::optional<uint64_t>{} : std::optional<uint64_t>{value};
            });
            std::atomic<unsigned> completed{0};
            // Stop/join before local callback state is destroyed on any failure.
            struct StopWorker {
                session::SimulationSession& session;
                std::optional<uint32_t> mcuIndex;
                std::optional<uint32_t> peerIndex;
                bool checked;
                ~StopWorker() {
                    if (checked) session.scheduler().pause();
                    try { if (mcuIndex) session.stopMcuFirmware(*mcuIndex); } catch (...) {}
                    try { if (peerIndex) session.stopMcuFirmware(*peerIndex); } catch (...) {}
                    if (!checked) session.scheduler().stop();
                }
            } stopWorker{session, mcuIndex, peerIndex, checked};
            static constexpr double rates[] = {1, 1.5, 2, 2.5, 3, 0, 1.5, 1};
            for (unsigned i = 0; i < 8; ++i) {
                const uint64_t offset = mixedMcu ? 5'000'001 : 1'000'001;
                const uint64_t timestamp = mixedPlc ? (i + 1) * 100'000'000ULL + offset
                                                   : i * 10'000'000ULL + 1'000'001;
                scheduler.scheduleAt(timestamp, [&, i] {
                    unsigned count = 0;
                    for (unsigned bit = 0; bit < 4; ++bit) {
                        if (session.nodeVoltageOfPin(fpga, "count(" + std::to_string(bit) + ")") > 1.65)
                            count |= 1u << bit;
                    }
                    samples.push_back({scheduler.nowNs(), count,
                                       session.nodeVoltageOfPin(fpga, "led_and") > 1.65});
                    sampleWallTimes.push_back(std::chrono::steady_clock::now());
                    if (plcIndex) {
                        samples.back().plcScanTimestamp = session.plcLastAcceptedScanTimeNs(*plcIndex);
                        samples.back().plcOutput = session.nodeVoltageOfPin(*plcIndex, "do0") > 2.5;
                        samples.back().plcAcknowledged = session.nodeVoltageOfPin(fpga, "ack_echo") > 1.65;
                        if (mcuIndex) samples.back().mcuOutput = session.nodeVoltageOfPin(*mcuIndex, mcuOutput) > 1.65;
                        if (peerIndex) samples.back().peerOutput = session.nodeVoltageOfPin(*peerIndex, mcuOutput) > 1.65;
                    }
                    if (changeRate && i < 7) scheduler.setRealTimeRate(rates[i + 1]);
                    if (i == 3 || i == 7) scheduler.pause();
                    completed.store(i + 1, std::memory_order_release);
                });
            }
            if (mixedMcu) {
                const char* qemu = std::getenv("LASECSIMUL_TEST_MIXED_MCU_QEMU");
                const char* firmware = std::getenv("LASECSIMUL_TEST_MIXED_MCU_FIRMWARE");
                TEST_CHECK(firmware && fs::exists(firmware) && (checked || (qemu && fs::exists(qemu))));
                session.beginExecutionIfNeeded();
                scheduler.pause();scheduler.start();
                McuDebugOptions debug;debug.startPaused = false;
                if (checked) {
                    if (std::string(checkedMode)=="service") {
                        std::vector<mcu::CheckedMcuLaunch> launches;
                        launches.push_back({*mcuIndex,std::move(*checkedImage)});
                        if(peerIndex)launches.push_back({*peerIndex,std::move(*peerImage)});
                        auto ids=session.loadCheckedMcuFirmwareGroup(std::move(launches));
                        TEST_CHECK(ids.size()==checkedPeers);checkedGeneration=ids[0].launchGeneration;
                        if(peerIndex){peerGeneration=ids[1].launchGeneration;TEST_CHECK(peerGeneration>previousPeerGeneration);previousPeerGeneration=peerGeneration;}
                    } else checkedGeneration=session.loadCheckedMcuFirmware(*mcuIndex,std::move(*checkedImage)).launchGeneration;
                    TEST_CHECK(checkedGeneration && !mcuPtr->arenaBridge().isOpen());
                    if(peerPtr)TEST_CHECK(peerPtr->firmwareRunning() && !peerPtr->arenaBridge().isOpen());
                    if(checkedCycles>1){
                        TEST_CHECK(checkedGeneration>previousGeneration && session.runtimeState().sessionExecutionId &&
                                   session.runtimeState().sessionExecutionId!=previousExecution);
                        previousGeneration=checkedGeneration;previousExecution=session.runtimeState().sessionExecutionId;
                        scheduler.submitOwnerTask([&]{if(!epoch)checkedOwner=std::this_thread::get_id();else TEST_CHECK(checkedOwner==std::this_thread::get_id());}).get();
                    }
                } else session.loadMcuFirmware(*mcuIndex, firmware,
                    "lasecsimul-mixed-mcu-" + uniqueSuffix(), qemu, debug);
                TEST_CHECK(scheduler.nowNs() == 0);
                if(mixedAudio)mixedAudio->begin();
                scheduler.resume();
            } else scheduler.start();
            const auto waitFor = [&](unsigned count) {
                const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(mixedAudio?120:20);
                while (completed.load(std::memory_order_acquire) < count &&
                       std::chrono::steady_clock::now() < deadline)
                {
                    if(nativeCapture) nativeCapture->pump(*mcuPtr,sw0);
                    if(mixedAudio)mixedAudio->pump(*mcuPtr);
                    std::this_thread::sleep_for(std::chrono::milliseconds(1));
                }
                if (completed.load(std::memory_order_acquire) < count) {
                    std::fprintf(stderr,
                        "MIXED_SAMPLE_TIMEOUT requested=%u completed=%u coreNs=%llu mcuNs=%llu running=%d paused=%d guest=%d plc=%d\n",
                        count, completed.load(std::memory_order_acquire),
                        static_cast<unsigned long long>(scheduler.nowNs()),
                        static_cast<unsigned long long>(mcuPosition().value_or(0)),
                        scheduler.isRunning(), scheduler.isPaused(),
                        mcuPtr && mcuPtr->firmwareRunning(), plcIndex.has_value());
                }
                return completed.load(std::memory_order_acquire) >= count;
            };
            if(consumerFence) {
                for(const uint64_t limit:{50'000'000ULL,250'000'000ULL}) {
                    const auto deadline=std::chrono::steady_clock::now()+std::chrono::seconds(20);
                    while(!(scheduler.flowControlWaiting() && scheduler.nowNs()==limit) &&
                          std::chrono::steady_clock::now()<deadline)
                        std::this_thread::sleep_for(std::chrono::milliseconds(1));
                    if(!(scheduler.flowControlWaiting() && scheduler.nowNs()==limit))
                        std::fprintf(stderr,"MIXED_FENCE_TIMEOUT limit=%llu now=%llu first=%llu second=%llu running=%d paused=%d waiting=%d firstLive=%d secondLive=%d\n",
                            static_cast<unsigned long long>(limit),static_cast<unsigned long long>(scheduler.nowNs()),
                            static_cast<unsigned long long>(mcuPosition().value_or(0)),
                            static_cast<unsigned long long>(peerPtr?peerPtr->latestVirtualTimeNs():0),
                            scheduler.isRunning(),scheduler.isPaused(),scheduler.flowControlWaiting(),
                            mcuPtr && mcuPtr->firmwareRunning(),peerPtr && peerPtr->firmwareRunning());
                    TEST_CHECK(scheduler.flowControlWaiting() && scheduler.nowNs()==limit);
                    TEST_CHECK(mcuPtr && mcuPosition().has_value());
                    const uint64_t guest=mcuPosition().value();
                    const auto grant=mcuPtr->lockstepGrantedUntilNs();
                    TEST_CHECK(guest<=limit);
                    if(peerPtr)TEST_CHECK(peerPtr->latestVirtualTimeNs()<=limit && peerPtr->firmwareRunning());
                    if (!checked) TEST_CHECK(grant && *grant<=limit);
                    else TEST_CHECK(!grant && !mcuPtr->arenaBridge().isOpen() && mcuPtr->firmwareRunning());
                    const auto commandStart=std::chrono::steady_clock::now();
                    session.setProperty(sw0,"voltage",PropertyValue{3.3});
                    TEST_CHECK(std::chrono::steady_clock::now()-commandStart<std::chrono::seconds(2));
                    scheduler.pause();
                    consumerLimit->store(limit==50'000'000 ? 250'000'000 : UINT64_MAX,std::memory_order_release);
                    scheduler.notifyAdvanceLimitChanged();
                    std::this_thread::sleep_for(std::chrono::milliseconds(10));
                    TEST_CHECK(scheduler.nowNs()==limit && scheduler.isPaused() && mcuPosition().value()<=limit);
                    if(peerPtr){
                        TEST_CHECK(peerPtr->latestVirtualTimeNs()<=limit);
                        std::printf("CHECKED_PEER_FENCE limit=%llu core=%llu position=%llu paused=1\n",
                            static_cast<unsigned long long>(limit),static_cast<unsigned long long>(scheduler.nowNs()),
                            static_cast<unsigned long long>(peerPtr->latestVirtualTimeNs()));
                    }
                    if (checked) std::printf("CHECKED_CONSUMER_FENCE limit=%llu core=%llu position=%llu commands=1 paused=1\n",
                        static_cast<unsigned long long>(limit),static_cast<unsigned long long>(scheduler.nowNs()),
                        static_cast<unsigned long long>(guest));
                    else std::printf("MCU_CONSUMER_FENCE limit=%llu core=%llu guest=%llu grant=%llu commands=1 paused=1\n",
                        static_cast<unsigned long long>(limit),static_cast<unsigned long long>(scheduler.nowNs()),
                        static_cast<unsigned long long>(guest),static_cast<unsigned long long>(*grant));
                    scheduler.resume();
                }
            }
            TEST_CHECK(waitFor(4));
            const auto paused = scheduler.nowNs();
            const auto pausedMcu = mcuPosition();
            const auto pausedPeer=peerPtr?peerPtr->latestVirtualTimeNs():0;
            std::this_thread::sleep_for(std::chrono::milliseconds(20));
            TEST_CHECK(scheduler.isPaused() && scheduler.nowNs() == paused &&
                       completed.load(std::memory_order_acquire) == 4);
            if (mixedMcu) TEST_CHECK(mcuPosition() == pausedMcu);
            if(peerPtr)TEST_CHECK(peerPtr->latestVirtualTimeNs()==pausedPeer);
            scheduler.resume();
            TEST_CHECK(waitFor(8));
            TEST_CHECK(sampleWallTimes.size() == 8);
            const auto activeWall = (sampleWallTimes[3] - sampleWallTimes[0]) +
                                    (sampleWallTimes[7] - sampleWallTimes[4]);
            const auto activeWallNs = std::chrono::duration_cast<std::chrono::nanoseconds>(activeWall).count();
            TEST_CHECK(activeWallNs > 0);
            const double achievedFactor = 600'000'000.0 / static_cast<double>(activeWallNs);
            if(peerPtr)std::memcpy(peerWords.data(),peerRam,sizeof(peerWords));
            if (mixedMcu) {
                TEST_CHECK(mcuPtr && mcuPosition().value_or(0) >= 800'000'000);
                const auto logs = mcuPtr->qemuLogs();
                if (checked) {
                    auto word=[&](unsigned offset){uint32_t v;std::memcpy(&v,checkedRam+offset,4);return v;};
                    TEST_CHECK(mcuPtr->firmwareRunning() && word(0)==1 && word(4)==22 && word(8)==1 && word(12)==0x411ce);
                    std::printf("MCU_MIXED_CHECKED mode=%s generation=%llu exti0=1 input=1 signature=411ce arena=absent\n",
                        checkedMode,static_cast<unsigned long long>(checkedGeneration));
                } else {
                TEST_CHECK(logs.find("timing=exact no-instruction-dilation") != std::string::npos);
                const bool rational = logs.find("clock=rational-ps") != std::string::npos;
                const char* clock = std::getenv("LASECSIMUL_LQEMU_CLOCK");
                TEST_CHECK(clock && rational == (std::string(clock) == "rational"));
                std::printf("MCU_MIXED_CLOCK requested=%s rational=%d\n", clock, rational);
                }
                if(mixedAudio)mixedAudio->finish();
                if(nativeCapture) nativeCapture->finish();
                else if(consumerFence) {
                    const uint64_t held=scheduler.nowNs();
                    consumerLimit->store(held,std::memory_order_release);
                    scheduler.notifyAdvanceLimitChanged();scheduler.resume();
                    const auto deadline=std::chrono::steady_clock::now()+std::chrono::seconds(2);
                    while(!scheduler.flowControlWaiting() && std::chrono::steady_clock::now()<deadline)
                        std::this_thread::sleep_for(std::chrono::milliseconds(1));
                    TEST_CHECK(scheduler.flowControlWaiting() && scheduler.nowNs()==held && mcuPtr->firmwareRunning());
                    const auto stopStart=std::chrono::steady_clock::now();
                    session.stopMcuFirmware(*mcuIndex);
                    TEST_CHECK(std::chrono::steady_clock::now()-stopStart<std::chrono::seconds(2));
                    TEST_CHECK(!mcuPtr->firmwareRunning() && scheduler.nowNs()==held);
                    if(peerPtr){
                        TEST_CHECK(peerPtr->firmwareRunning() && peerPtr->latestVirtualTimeNs()<=held);
                        session.stopMcuFirmware(*peerIndex);
                        TEST_CHECK(!peerPtr->firmwareRunning() && scheduler.nowNs()==held);
                        std::printf("CHECKED_PEER_STOP first=retired second=independent both=retired time=%llu\n",
                            static_cast<unsigned long long>(held));
                    }
                    std::printf("MCU_CONSUMER_STOP t=%llu now=%llu stopped=1\n",
                        static_cast<unsigned long long>(held),static_cast<unsigned long long>(scheduler.nowNs()));
                } else
                session.stopMcuFirmware(*mcuIndex);
            }
            if (checked) scheduler.pause();else scheduler.stop();
            TEST_CHECK(samples.size() == 8);
            for (size_t i = 0; i < samples.size(); ++i) {
                TEST_CHECK(samples[i].timestamp == (mixedPlc ? (i + 1) * 100'000'000ULL + (mixedMcu ? 5'000'001 : 1'000'001)
                                                            : i * 10'000'000ULL + 1'000'001));
                TEST_CHECK(samples[i].combinational);
                if (i) TEST_CHECK(samples[i].count == (samples[i - 1].count + 1) % 16);
                if (mixedPlc) {
                    TEST_CHECK(samples[i].plcScanTimestamp == static_cast<int64_t>((i + 1) * 100'000'000ULL));
                    TEST_CHECK(samples[i].plcOutput == (i >= 5));
                    const bool acknowledged = peerPtr ? samples[i].peerOutput
                        : mixedMcu ? samples[i].mcuOutput : samples[i].plcOutput;
                    TEST_CHECK(samples[i].plcAcknowledged == acknowledged);
                    if (mixedMcu) TEST_CHECK(samples[i].mcuOutput == samples[i].plcOutput);
                    if(peerPtr)TEST_CHECK(samples[i].peerOutput == samples[i].plcOutput);
                }
                std::printf("%s rate=%.2f dynamic=%d mixed=%d t=%llu count=%u comb=%d scan=%lld plc=%d ack=%d mcu=%d\n",
                            mixedMcu ? "MCU_MIXED_SAMPLE" : "FPGA_SAMPLE", hostRate, changeRate, mixedPlc,
                            static_cast<unsigned long long>(samples[i].timestamp),
                            samples[i].count, samples[i].combinational,
                            static_cast<long long>(samples[i].plcScanTimestamp),
                            samples[i].plcOutput, samples[i].plcAcknowledged, samples[i].mcuOutput);
                if(peerPtr)std::printf("CHECKED_PEER_SAMPLE t=%llu output=%d\n",
                    static_cast<unsigned long long>(samples[i].timestamp),samples[i].peerOutput);
            }
            if(peerPtr){
                TEST_CHECK(peerWords[0]==1 && peerWords[1]==22 && peerWords[2]==1 && peerWords[3]==0x411cf);
                std::printf("CHECKED_PEER_RAM generation=%llu exti0=1 input=1 signature=411cf independent=1\n",
                    static_cast<unsigned long long>(peerGeneration));
            }
            std::printf("%s rate=%.2f dynamic=%d samples=%zu pause=1\n",
                        mixedMcu ? "MCU_MIXED_PACING" : mixedPlc ? "FPGA_PLC_PACING" : "FPGA_PACING",
                        hostRate, changeRate, samples.size());
            if (mixedMcu && mixedPlc) {
                std::printf("MCU_MIXED_THROUGHPUT requested=%.2f dynamic=%d virtualNs=600000000 activeWallNs=%lld achievedFactor=%.9f\n",
                            hostRate, changeRate, static_cast<long long>(activeWallNs), achievedFactor);
            }
            if(checkedCycles>1){
                if(!epoch)firstEpoch=samples;else TEST_CHECK(samples==firstEpoch);
                session.stopSimulation();
                TEST_CHECK(!scheduler.isRunning() && scheduler.hasOwnerWorker() && scheduler.nowNs()==0 &&
                           scheduler.pendingEventCount()==0 && checkedRamLease.expired() && !fpgaComponent.controller().isRunning());
                if(peerPtr)TEST_CHECK(peerRamLease.expired() && !peerPtr->firmwareRunning());
                scheduler.submitOwnerTask([&]{TEST_CHECK(std::this_thread::get_id()==checkedOwner);}).get();
                std::printf("CHECKED_MIXED_RESTART epoch=%u execution=%llu generation=%llu owner=stable leases=retired origin=zero\n",
                    epoch+1,static_cast<unsigned long long>(previousExecution),static_cast<unsigned long long>(checkedGeneration));
            }
          }
        } else session.scheduler().runUntil(5500); // 5.5 periods of the original 1MHz fixture.
        if(!nativeCapture && !checked) for (int i = 0; i < 20 && session.settleStep(); ++i) {
        }

        double countValue = 0.0;
        const auto readCounter = [&] {
        for (int bit = 0; bit < 4; ++bit) {
            const std::string pinId = "count(" + std::to_string(bit) + ")";
            const double bitVoltage = session.nodeVoltageOfPin(fpga, pinId);
            if (bitVoltage > 1.65) countValue += (1 << bit);
        }
        };
        // Public telemetry may defer while the paused worker owns the lock.
        // Read on that owner instead of treating a permitted deferral as failure.
        if (checked && session.scheduler().hasOwnerWorker())
            session.scheduler().submitOwnerTask(readCounter).get();
        else readCounter();
        TEST_CHECK(countValue > 0.0);
        std::printf("OK: Caso B (sequencial) -- contador avancou via clock real do Scheduler (count=%.0f)\n", countValue);
        if (checked) session.shutdown();
    } catch (const std::exception& e) {
        const std::string logs = fpgaComponent.controller().logs();
        if (checked) session.shutdown();
        else {session.scheduler().stop();fpgaComponent.stop();}
        throw std::runtime_error(std::string(e.what()) + "\n--- logs do processo GHDL ---\n" + logs);
    }

    fpgaComponent.stop();
    std::error_code ec;
    fs::remove_all(workDir, ec);
    return samples;
}

void requestedSpeedsPreserveFpgaSamples(const std::string& vpiModulePath) {
    const auto reference = testCombinationalAndSequentialAgainstRealScheduler(vpiModulePath, 1);
    for (double rate : {1.5, 2.0, 2.5, 3.0, 0.0})
        TEST_CHECK(testCombinationalAndSequentialAgainstRealScheduler(vpiModulePath, rate) == reference);
    TEST_CHECK(testCombinationalAndSequentialAgainstRealScheduler(vpiModulePath, 1, true) == reference);
    const auto mixed = testCombinationalAndSequentialAgainstRealScheduler(vpiModulePath, 1, false, true);
    for (double rate : {1.5, 2.0, 2.5, 3.0, 0.0})
        TEST_CHECK(testCombinationalAndSequentialAgainstRealScheduler(vpiModulePath, rate, false, true) == mixed);
    TEST_CHECK(testCombinationalAndSequentialAgainstRealScheduler(vpiModulePath, 1, true, true) == mixed);
}

/** Duas instâncias `digital.generic_fpga` compilando a MESMA entity/fontes/cacheRootDir ao mesmo
 * tempo -- a segunda instância bate cache (Cache vNext, `.spec/features/fpga-ghdl.md`), e por isso
 * `start()` das duas precisa materializar diretórios de execução PRÓPRIOS a partir da MESMA entrada
 * publicada (`GhdlBackend::materializeRunDir`) -- sem isso, os dois processos GHDL disputariam os
 * mesmos arquivos `work-obj08.cf`/artefatos de biblioteca no mesmo diretório de trabalho. Prova que
 * as duas rodam de forma independente (entradas diferentes -> saídas diferentes, cada uma
 * observada só na sua própria instância) e que `stop()` de uma não afeta a outra. */
void testMultipleFpgaInstancesOfSameCompilation(const std::string& vpiModulePath) {
    const fs::path workDir = fs::temp_directory_path() / ("lasecsimul-fpga-multi-" + uniqueSuffix());
    const fs::path cacheDir = workDir / "cache"; // MESMO cacheRootDir pras duas instâncias -- de propósito
    const fs::path vhdlFile = workDir / "multi_test.vhd";
    fs::create_directories(workDir);
    {
        std::ofstream out(vhdlFile);
        out << "library ieee;\n"
               "use ieee.std_logic_1164.all;\n"
               "entity multi_test is\n"
               "    port (a : in std_logic; y : out std_logic);\n"
               "end entity;\n"
               "architecture rtl of multi_test is\n"
               "begin\n"
               "    y <= a;\n"
               "end architecture;\n";
    }

    plugins::GlobalPluginCache cache;
    session::SimulationSession session(cache);

    std::vector<FpgaComponent*> instances;
    session.components().registerFactory(
        "digital.generic_fpga", [&session, &vpiModulePath, &cacheDir, &vhdlFile, &instances](const registry::ComponentParams&) {
            FpgaComponentConfig config;
            config.ports = {PortSpec{"a", true, 1, true}, PortSpec{"y", false, 1, true}};
            config.sources = {vhdlFile.string()};
            config.topEntity = "multi_test";
            config.standard = "08";
            config.vcc = 3.3;

            GhdlBackendOptions options;
            options.ghdlBinary = "ghdl";
            options.vpiModulePath = vpiModulePath;
            options.cacheRootDir = cacheDir.string(); // MESMO cache pras duas -- ver comentário acima
            auto backend = std::make_unique<GhdlBackend>(options);

            auto component = std::make_unique<FpgaComponent>(session.scheduler(), std::move(backend), config);
            instances.push_back(component.get());
            component->start(); // 1a: cache miss (compila de verdade); 2a: cache hit (ver Cache vNext)
            return component;
        });

    const uint32_t fpgaA = session.addComponent("digital.generic_fpga", {});
    const uint32_t fpgaB = session.addComponent("digital.generic_fpga", {});
    TEST_CHECK(instances.size() == 2);

    registry::ComponentParams railHigh, railLow;
    railHigh.properties["voltage"] = 3.3;
    railLow.properties["voltage"] = 0.0;
    registerCommon(session.components());
    const uint32_t sourceHigh = session.addComponent("sources.rail", railHigh);
    const uint32_t sourceLow = session.addComponent("sources.rail", railLow);

    // Entradas DIFERENTES pras duas instâncias -- se elas estivessem compartilhando estado por
    // engano (arena/processo cruzado), as saídas colidiriam.
    session.connectWire(sourceHigh, "out", fpgaA, "a");
    session.connectWire(sourceLow, "out", fpgaB, "a");

    try {
        for (int i = 0; i < 20 && session.settleStep(); ++i) {
        }
        session.scheduler().runUntil(1);
        for (int i = 0; i < 20 && session.settleStep(); ++i) {
        }

        const double yA = session.nodeVoltageOfPin(fpgaA, "y");
        const double yB = session.nodeVoltageOfPin(fpgaB, "y");
        TEST_CHECK(yA > 1.65); // a=1 -> y=1
        TEST_CHECK(yB < 1.65); // a=0 -> y=0
        const auto batchStart=std::chrono::steady_clock::now();
        constexpr uint64_t batchSteps=20, batchStepNs=1'000'000;
        for(uint64_t i=2;i<=batchSteps+1;++i){
            session.scheduler().runUntil(i*batchStepNs);
            TEST_CHECK(session.nodeVoltageOfPin(fpgaA,"y")>1.65);
            TEST_CHECK(session.nodeVoltageOfPin(fpgaB,"y")<1.65);
        }
        const auto batchWallNs=std::chrono::duration_cast<std::chrono::nanoseconds>(
            std::chrono::steady_clock::now()-batchStart).count();
        TEST_CHECK(batchWallNs>0);
        std::printf("FPGA_MULTI_THROUGHPUT instances=2 virtualNs=%llu activeWallNs=%lld achievedFactor=%.9f\n",
            static_cast<unsigned long long>(batchSteps*batchStepNs),static_cast<long long>(batchWallNs),
            static_cast<double>(batchSteps*batchStepNs)/static_cast<double>(batchWallNs));
        std::printf("OK: duas instancias FPGA da MESMA compilacao (cache vNext) rodam de forma independente\n");
    } catch (const std::exception& e) {
        const std::string logsA = instances[0]->controller().logs();
        const std::string logsB = instances[1]->controller().logs();
        instances[0]->stop();
        instances[1]->stop();
        throw std::runtime_error(std::string(e.what()) + "\n--- logs A ---\n" + logsA + "\n--- logs B ---\n" + logsB);
    }

    // stop() de UMA não pode afetar a outra -- confere que B continua respondendo depois de A parar.
    instances[0]->stop();
    TEST_CHECK(!instances[0]->controller().isRunning());
    TEST_CHECK(instances[1]->controller().isRunning());
    session.stopSimulation();
    TEST_CHECK(!instances[1]->controller().isRunning());
    std::printf("OK: stop() de uma instancia nao afeta a outra; Stop global encerra a remanescente\n");

    std::error_code ec;
    fs::remove_all(workDir, ec);
}

} // namespace

int main() {
    const auto dumpConsumerTrace = [] {
        const char* enabled = std::getenv("LASECSIMUL_MCU_CONSUMER_TRACE");
        if (enabled && *enabled && *enabled != '0')
            mcu::McuComponent::dumpConsumerTraceToFileForTesting();
    };
    if (const char* admission = std::getenv("LASECSIMUL_TEST_CAPTURE_ADMISSION");
        admission && std::string(admission) == "1") {
        try {
            lasecsimul::test::testNativeAdmission();
            return 0;
        } catch (const std::exception& e) {
            std::fprintf(stderr, "FALHOU: %s\n", e.what());
            return 1;
        }
    }
    const char* mcuRate = std::getenv("LASECSIMUL_TEST_MIXED_MCU_RATE");
    if (!ghdlAvailable()) {
        std::printf("PULADO: GHDL nao encontrado no PATH -- ver docs/fpga-vhdl.md pra instalar.\n");
        return 0;
    }

    const fs::path repoRoot = fs::path(__FILE__).parent_path().parent_path().parent_path().parent_path().parent_path();
    const char* overrideVpi=std::getenv("LASECSIMUL_TEST_VPI_LIBRARY");
    const fs::path vpiModule = overrideVpi ? fs::path(overrideVpi) : fs::path(repoRoot.string() + kVpiModuleRelativePath);
    if (!fs::exists(vpiModule)) {
        std::printf("PULADO: modulo VPI nao encontrado em %s -- rode 'npm run build:fpga-vpi' primeiro.\n",
                   vpiModule.string().c_str());
        return 0;
    }

    try {
        if (mcuRate) {
            char* end = nullptr;
            const double rate = std::strtod(mcuRate, &end);
            TEST_CHECK(end && *end == '\0' && (rate == 0 || rate == 1 || rate == 1.5 ||
                       rate == 2 || rate == 2.5 || rate == 3));
            const char* change = std::getenv("LASECSIMUL_TEST_MIXED_MCU_DYNAMIC");
            testCombinationalAndSequentialAgainstRealScheduler(vpiModule.string(), rate,
                                                              change && std::string(change) == "1", true, true);
            dumpConsumerTrace();
            std::puts("MCU_MIXED_DONE");
            return 0;
        }
        testCombinationalAndSequentialAgainstRealScheduler(vpiModule.string());
        testMultipleFpgaInstancesOfSameCompilation(vpiModule.string());
        requestedSpeedsPreserveFpgaSamples(vpiModule.string());
        dumpConsumerTrace();
    } catch (const std::exception& e) {
        std::fprintf(stderr, "FALHOU: %s\n", e.what());
        return 1;
    }

    std::printf("\nOK: FpgaComponent + Scheduler real + GHDL real (Casos A e B) passou.\n");
    return 0;
}
