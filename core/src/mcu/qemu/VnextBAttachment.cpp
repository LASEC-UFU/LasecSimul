#include "VnextBAttachment.hpp"
#include "QemuProcessManager.hpp"
#include "simulation/SettleProvenance.hpp"
#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstring>
#include <stdexcept>
#include <string>
#include <thread>
#include <chrono>
#include <cstdlib>
#include <condition_variable>
#include <mutex>

#ifdef _WIN32
#include <windows.h>
#else
#include <cerrno>
#include <sys/mman.h>
#include <sys/syscall.h>
#include <unistd.h>
#endif

namespace lasecsimul::mcu::qemu {
namespace {

/** With the PID, gives every launch of this process its own Windows object names (see prepare()). */
std::atomic<uint64_t> g_launchSerial{0};

uint64_t currentProcessId() {
#ifdef _WIN32
    return GetCurrentProcessId();
#else
    return static_cast<uint64_t>(::getpid());
#endif
}

// E117 Phase 1: test-only, bounded delay between SetEvent(coreEvent) (QEMU is now free to run and
// produce) and g_waitDispatcher::registerArtifactEvent() (Core becomes able to consume) -- exists
// ONLY to build a deterministic reproduction of the startup race hypothesis in
// VnextBAttachmentTest.cpp (small lane depth + QEMU self-test write burst overflowing the ring
// before Core ever registers). Never read outside that one delay site; zero effect unless the env
// var is set, so production behavior (this var never set) is unchanged. Capped at 2000ms like the
// existing QEMU-side self-test delay's own bound.
unsigned testOnlyStartupRaceDelayMs() {
    const char* value = std::getenv("LASECSIMUL_VNEXT_B_SELF_TEST_STARTUP_RACE_DELAY_MS");
    if (!value || !*value) return 0;
    char* end = nullptr;
    const unsigned long delay = std::strtoul(value, &end, 10);
    return end && !*end && delay <= 2000 ? static_cast<unsigned>(delay) : 0;
}

struct TestWaitCallbackBarrier {
    std::mutex mutex;
    std::condition_variable condition;
    bool armed = false;
    bool entered = false;
    bool released = false;
    bool completed = false;
    uint64_t staleRejected = 0;
};

TestWaitCallbackBarrier g_testWaitCallbackBarrier;

VnextBWaitDispatcher g_waitDispatcher;

uint64_t align64(uint64_t value) { return (value + 63u) & ~uint64_t(63u); }
uint32_t configuredLaneDepth(uint32_t fallback) {
    const char* text = std::getenv("LASECSIMUL_VNEXT_B_LANE_DEPTH");
    if (!text || !*text) return fallback;
    char* end = nullptr;
    const unsigned long value = std::strtoul(text, &end, 10);
    if (!end || *end || value < 2 || value > 1024 || (value & (value - 1)) != 0) return fallback;
    return static_cast<uint32_t>(value);
}
std::string safeName(std::string_view text) {
    std::string out;
    for (char c : text) out.push_back((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
                                      (c >= '0' && c <= '9') || c == '-' ? c : '_');
    return out.empty() ? "anonymous" : out;
}

constexpr uint32_t kC2aDepth = 64;

uint64_t makeLayout(uint32_t lanes, uint32_t endpoints, uint32_t responses,
                    uint32_t snapshots, uint32_t laneDepth, uint32_t c2aDepth,
                    std::vector<uint64_t>& q2c) {
    uint64_t at = sizeof(lasec_at_control_page);
    auto add = [&](uint64_t bytes) { at = align64(at); const uint64_t result = at; at += bytes; return result; };
    add(uint64_t(endpoints) * sizeof(lasec_at_endpoint_descriptor));
    const uint64_t laneDescriptors = add(uint64_t(lanes) * sizeof(lasec_at_lane_descriptor));
    const uint64_t laneMetadata = add(uint64_t(lanes) * sizeof(lasec_at_ring_header));
    const uint64_t responsesOffset = add(uint64_t(responses) * sizeof(lasec_at_response_slot));
    const uint64_t snapshotsDesc = add(uint64_t(snapshots) * sizeof(lasec_at_snapshot_descriptor));
    const uint64_t snapshotsOffset = add(uint64_t(snapshots) * sizeof(lasec_at_snapshot));
    const uint64_t c2aDesc = add(sizeof(lasec_at_c2a_descriptor));
    const uint64_t c2aMetadata = add(sizeof(lasec_at_ring_header));
    q2c.clear(); for (uint32_t i = 0; i < lanes; ++i) q2c.push_back(add(uint64_t(laneDepth) * sizeof(lasec_at_event)));
    const uint64_t c2aSlots = add(uint64_t(c2aDepth) * sizeof(lasec_at_event));
    (void)laneDescriptors; (void)laneMetadata; (void)responsesOffset; (void)snapshotsDesc;
    (void)snapshotsOffset; (void)c2aDesc; (void)c2aMetadata; (void)c2aSlots;
    return align64(at);
}

void buildContainer(uint8_t* base, uint64_t total, uint64_t executionId, uint32_t depth) {
    constexpr uint32_t lanes = 2, endpoints = 1, responses = 2, snapshots = 1;
    // Uma sincronização do lockstep pode entregar de uma vez GPIO_IN, GPIO_IN1 e bytes de UART.
    constexpr uint32_t c2aDepth = kC2aDepth;
    std::vector<uint64_t> q2c;
    uint64_t at = sizeof(lasec_at_control_page);
    auto add = [&](uint64_t bytes) { at = align64(at); uint64_t result = at; at += bytes; return result; };
    const uint64_t endpointsOffset = add(sizeof(lasec_at_endpoint_descriptor));
    const uint64_t laneDescOffset = add(lanes * sizeof(lasec_at_lane_descriptor));
    const uint64_t laneMetaOffset = add(lanes * sizeof(lasec_at_ring_header));
    const uint64_t responseOffset = add(responses * sizeof(lasec_at_response_slot));
    const uint64_t snapshotDescOffset = add(sizeof(lasec_at_snapshot_descriptor));
    const uint64_t snapshotOffset = add(sizeof(lasec_at_snapshot));
    const uint64_t c2aDescOffset = add(sizeof(lasec_at_c2a_descriptor));
    const uint64_t c2aMetaOffset = add(sizeof(lasec_at_ring_header));
    for (uint32_t i = 0; i < lanes; ++i) q2c.push_back(add(depth * sizeof(lasec_at_event)));
    const uint64_t c2aOffset = add(c2aDepth * sizeof(lasec_at_event));
    std::memset(base, 0, static_cast<size_t>(total));
    auto* c = reinterpret_cast<lasec_at_control_page*>(base);
    c->magic = LASEC_AT_MAGIC; c->abi_major = LASEC_AT_ABI_MAJOR; c->abi_minor = LASEC_AT_ABI_MINOR;
    c->mapping_bytes = total; c->execution_id = executionId; c->lane_count = lanes;
    c->response_slot_count = responses; c->descriptor_count = endpoints; c->descriptor_capacity = endpoints;
    c->descriptor_offset = endpointsOffset; c->endpoint_count = endpoints; c->snapshot_count = snapshots;
    c->lane_descriptor_offset = laneDescOffset; c->response_slot_offset = responseOffset;
    c->snapshot_descriptor_offset = snapshotDescOffset; c->snapshot_offset = snapshotOffset;
    c->c2a_descriptor_offset = c2aDescOffset;
    auto* ep = reinterpret_cast<lasec_at_endpoint_descriptor*>(base + endpointsOffset);
    ep[0] = {0, 1, q2c[0], 0, snapshotOffset, depth, sizeof(lasec_at_event), LASEC_AT_EVENT_PAYLOAD, 0};
    auto* ld = reinterpret_cast<lasec_at_lane_descriptor*>(base + laneDescOffset);
    for (uint32_t i = 0; i < lanes; ++i) {
        ld[i].metadata = {laneMetaOffset + i * sizeof(lasec_at_ring_header), sizeof(lasec_at_ring_header), sizeof(lasec_at_ring_header), 1};
        ld[i].events = {q2c[i], depth * sizeof(lasec_at_event), sizeof(lasec_at_event), depth};
        ld[i].depth = depth; ld[i].event_stride = sizeof(lasec_at_event);
    }
    auto* sd = reinterpret_cast<lasec_at_snapshot_descriptor*>(base + snapshotDescOffset);
    sd[0].storage = {snapshotOffset, sizeof(lasec_at_snapshot), sizeof(lasec_at_snapshot), 1};
    sd[0].schema_id = 1;
    auto* c2a = reinterpret_cast<lasec_at_c2a_descriptor*>(base + c2aDescOffset);
    c2a->metadata = {c2aMetaOffset, sizeof(lasec_at_ring_header), sizeof(lasec_at_ring_header), 1};
    c2a->events = {c2aOffset, c2aDepth * sizeof(lasec_at_event), sizeof(lasec_at_event), c2aDepth};
    c2a->depth = c2aDepth; c2a->event_stride = sizeof(lasec_at_event);
    c->core_state = LASEC_AT_STARTING;
}

} // namespace

VnextBWaitDispatcherStats VnextBAttachment::waitDispatcherStatsForTesting() {
    return g_waitDispatcher.statsForTesting();
}

void armVnextBTestWaitCallbackBarrier() {
    std::lock_guard lock(g_testWaitCallbackBarrier.mutex);
    g_testWaitCallbackBarrier.armed = true;
    g_testWaitCallbackBarrier.entered = false;
    g_testWaitCallbackBarrier.released = false;
    g_testWaitCallbackBarrier.completed = false;
    g_testWaitCallbackBarrier.staleRejected = 0;
}

bool waitVnextBTestStaleWaitCallbackRejected(std::chrono::milliseconds timeout) {
    std::unique_lock lock(g_testWaitCallbackBarrier.mutex);
    return g_testWaitCallbackBarrier.condition.wait_for(lock, timeout, [] {
        return g_testWaitCallbackBarrier.completed;
    });
}

bool waitVnextBTestWaitCallbackEntered(std::chrono::milliseconds timeout) {
    std::unique_lock lock(g_testWaitCallbackBarrier.mutex);
    return g_testWaitCallbackBarrier.condition.wait_for(lock, timeout, [] {
        return g_testWaitCallbackBarrier.entered;
    });
}

void releaseVnextBTestWaitCallbackBarrier() {
    {
        std::lock_guard lock(g_testWaitCallbackBarrier.mutex);
        g_testWaitCallbackBarrier.released = true;
    }
    g_testWaitCallbackBarrier.condition.notify_all();
}

uint64_t vnextBTestStaleWaitCallbackCount() {
    std::lock_guard lock(g_testWaitCallbackBarrier.mutex);
    return g_testWaitCallbackBarrier.staleRejected;
}


class VnextBAttachment::Impl {
public:
    void* view = nullptr; uint64_t size = 0;
    HostEvent coreEvent = kNoHostEvent, artifactEvent = kNoHostEvent;
    QemuProcessManager process;
    uint64_t waitToken = 0;

    ~Impl() { closeMapping(); }

#ifdef _WIN32
    HANDLE mapping = nullptr;

    /** false se o nome já existia: o mapeamento é de outro processo e não serve. */
    bool openMapping(uint64_t bytes, const std::string& name) {
        size = bytes;
        SetLastError(ERROR_SUCCESS);
        mapping = CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE, DWORD(size >> 32), DWORD(size),
                                     std::wstring(name.begin(), name.end()).c_str());
        if (!mapping) throw std::runtime_error("vNext-B mapping creation failed");
        if (GetLastError() == ERROR_ALREADY_EXISTS) {
            CloseHandle(mapping);
            mapping = nullptr;
            return false;
        }
        view = MapViewOfFile(mapping, FILE_MAP_ALL_ACCESS, 0, 0, size);
        if (!view) throw std::runtime_error("vNext-B mapping view failed");
        return true;
    }

    void closeMapping() {
        if (view) UnmapViewOfFile(view);
        if (mapping) CloseHandle(mapping);
        view = nullptr;
        mapping = nullptr;
    }
#else
    int mapping = -1;

    /** memfd: memória compartilhada sem nome, que some com o último processo que a usa. */
    bool openMapping(uint64_t bytes, const std::string& name) {
        size = bytes;
        mapping = static_cast<int>(::syscall(SYS_memfd_create, name.c_str(), 1u /* MFD_CLOEXEC */));
        if (mapping < 0 || ::ftruncate(mapping, static_cast<off_t>(size)) != 0) {
            throw std::runtime_error("vNext-B mapping creation failed (errno " + std::to_string(errno) + ")");
        }
        void* mapped = ::mmap(nullptr, size, PROT_READ | PROT_WRITE, MAP_SHARED, mapping, 0);
        if (mapped == MAP_FAILED) throw std::runtime_error("vNext-B mapping view failed (errno " + std::to_string(errno) + ")");
        view = mapped;
        return true;
    }

    void closeMapping() {
        if (view) ::munmap(view, size);
        if (mapping >= 0) ::close(mapping);
        view = nullptr;
        mapping = -1;
    }
#endif
};

VnextBAttachment::VnextBAttachment() : m_impl(std::make_unique<Impl>()) {}
VnextBAttachment::~VnextBAttachment() { stop(); }

void VnextBAttachment::start(QemuLaunchSpec spec, uint64_t executionId,
                             std::string_view sessionId, std::string_view mcuId,
                             std::function<void()> notificationWake,
                             std::function<bool()> attachedStateForDiagnostics) {
    prepare(std::move(spec), executionId, sessionId, mcuId, std::move(notificationWake),
            std::move(attachedStateForDiagnostics));
    activate();
}

void VnextBAttachment::prepare(QemuLaunchSpec spec, uint64_t executionId,
                               std::string_view sessionId, std::string_view mcuId,
                               std::function<void()> notificationWake,
                               std::function<bool()> attachedStateForDiagnostics) {
    stop();
    m_state = VnextBLifecycleState::Preparing;
    m_notificationPending.store(false, std::memory_order_release);
    m_artifactRung.store(0, std::memory_order_relaxed);
    const uint64_t attachmentGeneration =
        m_attachmentGeneration.fetch_add(1, std::memory_order_acq_rel) + 1;
    if (!executionId) { m_state = VnextBLifecycleState::Failed; throw std::invalid_argument("vNext-B executionId is zero"); }
    // Windows names are machine-wide. With only session, MCU and execution in them, two identical launches (two test
    // processes at once, or an old QEMU still alive) got the SAME objects without any error: one rebuilt the other's
    // container, erasing its READY, and that launch waited the whole deadline with its QEMU alive and silent. The
    // Core's PID and a per-process serial make every name unique, and a name that already exists is refused.
    const std::string namePrefix = "LasecSimul-vnextb-" + safeName(sessionId) + "-" + safeName(mcuId) + "-" +
                                   std::to_string(executionId) + "-" + std::to_string(currentProcessId()) + "-";
    try {
    std::vector<uint64_t> layoutScratch;
    const uint32_t laneDepth = configuredLaneDepth(m_laneDepth);
    const uint64_t mappingBytes = makeLayout(2, 1, 2, 1, laneDepth, kC2aDepth, layoutScratch);
    for (int attempt = 1;; ++attempt) {
        const std::string prefix = namePrefix + std::to_string(g_launchSerial.fetch_add(1, std::memory_order_relaxed) + 1);
        m_mappingName = prefix + "-mapping";
        m_coreEventName = prefix + "-artifact-to-core";
        m_artifactEventName = prefix + "-core-to-artifact";
        // Both are level-triggered doorbells. The shared dispatcher clears the Artifact->Core one before
        // the callback, so a publication concurrent with callback execution re-signals it safely.
        if (m_impl->openMapping(mappingBytes, m_mappingName)) {
            m_impl->coreEvent = createHostEvent(m_coreEventName);
            m_impl->artifactEvent = createHostEvent(m_artifactEventName);
            if (m_impl->coreEvent != kNoHostEvent && m_impl->artifactEvent != kNoHostEvent) break;
        }
        m_impl->closeMapping();
        closeHostEvent(m_impl->coreEvent);
        closeHostEvent(m_impl->artifactEvent);
        if (attempt == 4) throw std::runtime_error("vNext-B Event creation failed (names in use: " + prefix + ")");
    }
    buildContainer(static_cast<uint8_t*>(m_impl->view), m_impl->size, executionId, laneDepth);
#ifndef _WIN32
    // No names to open here: QEMU inherits the three descriptors and is told their numbers.
    spec.inheritedDescriptors.insert(spec.inheritedDescriptors.end(),
                                     {m_impl->mapping, m_impl->coreEvent, m_impl->artifactEvent});
    m_mappingName = "fd:" + std::to_string(m_impl->mapping);
    m_coreEventName = "fd:" + std::to_string(m_impl->coreEvent);
    m_artifactEventName = "fd:" + std::to_string(m_impl->artifactEvent);
#endif
    if (!vnext::validateMappingView(m_impl->view, m_impl->size, m_view)) throw std::runtime_error("vNext-B mapping validation failed");
    // McuController's common launch builder prepends the legacy arena key. Remove that
    // positional argument before selecting VNEXT_B so the QEMU entry point receives only the
    // vNext mapping key and ordinary QEMU options; the legacy arena is never opened.
    if (!spec.args.empty() && spec.args.front() == std::string(sessionId)) spec.args.erase(spec.args.begin());
    // The adapter also exposes a conventional argv[0] for the legacy launcher. VNEXT_B already
    // supplies the mapping key as argv[1] to vnext_b_main; leaving this executable name in the
    // ordinary QEMU argument vector makes qemu_init interpret it as a positional image path.
    if (!spec.args.empty() && (spec.args.front().rfind("qemu-system-", 0) == 0 ||
                               spec.args.front() == spec.binary)) spec.args.erase(spec.args.begin());
    spec.args.insert(spec.args.begin(), m_mappingName);
    spec.environment.emplace_back("LASECSIMUL_TRANSPORT", "VNEXT_B");
    spec.environment.emplace_back("LASECSIMUL_VNEXT_B_CORE_EVENT", m_coreEventName);
    spec.environment.emplace_back("LASECSIMUL_VNEXT_B_ARTIFACT_EVENT", m_artifactEventName);
    spec.diagnostics += "[LasecSimul] vNext-B mapping/events attached\n";
    m_impl->process.start(spec);
    auto* c = const_cast<lasec_at_control_page*>(m_view.control);
    const auto timeout = handshakeTimeout();
    const auto deadline = std::chrono::steady_clock::now() + timeout;
    while (std::chrono::steady_clock::now() < deadline && m_impl->process.isRunning()) {
        const uint32_t state = std::atomic_ref<uint32_t>(c->artifact_state).load(std::memory_order_acquire);
        if (state == LASEC_AT_READY) break;
        if (state == LASEC_AT_FAILED ||
            std::atomic_ref<uint32_t>(c->artifact_fatal_code).load(std::memory_order_acquire) != 0) {
            throw std::runtime_error("vNext-B QEMU rejected mapping or execution");
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    if (!m_impl->process.isRunning()) {
        throw std::runtime_error("vNext-B QEMU ended before it was ready: " + m_impl->process.logs());
    }
    if (std::atomic_ref<uint32_t>(c->artifact_state).load(std::memory_order_acquire) != LASEC_AT_READY) {
        throw std::runtime_error("vNext-B QEMU READY handshake timeout: not ready after " +
                                 std::to_string(timeout.count()) + " ms: " + m_impl->process.logs());
    }
    std::atomic_ref<uint32_t>(c->core_state).store(LASEC_AT_READY, std::memory_order_release);
    // QEMU's artifact_ready_published also rings this same doorbell (vnext_b.c:
    // vnext_b_main()'s READY announcement) -- reset it here, while the guest is still guaranteed
    // PRELAUNCH-paused and no producer can be mid-publish, so the dispatcher's first real wake
    // corresponds to actual guest-produced data rather than the leftover READY signal. Must not
    // be done once the guest may already be running (see activate()) -- that could discard a
    // genuine concurrent publication.
    clearHostEvent(m_impl->artifactEvent);
    m_impl->waitToken = g_waitDispatcher.registerArtifactEvent(
        m_impl->artifactEvent, [this, attachmentGeneration, notificationWake = std::move(notificationWake),
                                 attachedStateForDiagnostics] {
            {
                std::unique_lock lock(g_testWaitCallbackBarrier.mutex);
                if (g_testWaitCallbackBarrier.armed) {
                    g_testWaitCallbackBarrier.armed = false;
                    g_testWaitCallbackBarrier.entered = true;
                    g_testWaitCallbackBarrier.condition.notify_all();
                    g_testWaitCallbackBarrier.condition.wait(lock, [] {
                        return g_testWaitCallbackBarrier.released;
                    });
                }
            }
            if (m_attachmentGeneration.load(std::memory_order_acquire) == attachmentGeneration) {
                simulation::diag::ProvenanceTracker::instance().recordWakeCallback(/*stale=*/false);
                m_notificationPending.store(true, std::memory_order_release);
                if (notificationWake) notificationWake();
            } else {
                simulation::diag::ProvenanceTracker::instance().recordWakeCallback(/*stale=*/true);
                std::lock_guard lock(g_testWaitCallbackBarrier.mutex);
                ++g_testWaitCallbackBarrier.staleRejected;
                g_testWaitCallbackBarrier.completed = true;
                g_testWaitCallbackBarrier.condition.notify_all();
            }
        });
    if (!m_impl->waitToken) {
        throw std::runtime_error("vNext-B wait dispatcher registration capacity exhausted");
    }
    m_state = VnextBLifecycleState::Ready;
    } catch (...) {
        m_state = VnextBLifecycleState::Failed;
        throw;
    }
}

void VnextBAttachment::activate() {
    if (m_state == VnextBLifecycleState::Running) {
        // Idempotent-by-contract, but logged rather than silently repeated: a second activate()
        // must never rewrite core_state or re-signal coreEvent (vnext_resume()'s own
        // first_core_running latch already makes a duplicate signal harmless QEMU-side, but this
        // class does not rely on that -- see EVIDENCE.md E117 Phase 3 test #9).
        return;
    }
    if (m_state != VnextBLifecycleState::Ready || !m_impl->waitToken || m_impl->coreEvent == kNoHostEvent) {
        throw std::logic_error("vNext-B activate() requires a successful prepare() first");
    }
    if (const unsigned raceDelayMs = testOnlyStartupRaceDelayMs()) {
        // E117 Phase 1/GREEN: the same test-only knob used to reproduce the pre-fix race now
        // proves the fix instead -- QEMU cannot produce a single event until coreEvent is
        // signaled below, and the dispatcher (registered back in prepare()) is already able to
        // drain anything the instant that happens, so an arbitrary delay here is harmless by
        // construction, not by luck.
        std::this_thread::sleep_for(std::chrono::milliseconds(raceDelayMs));
    }
    auto* c = const_cast<lasec_at_control_page*>(m_view.control);
    std::atomic_ref<uint32_t>(c->core_state).store(LASEC_AT_RUNNING, std::memory_order_release);
    signalHostEvent(m_impl->coreEvent);
    m_state = VnextBLifecycleState::Running;
}

void VnextBAttachment::stop() {
    if (!m_impl) return;
    m_state = VnextBLifecycleState::Stopping;
    m_attachmentGeneration.fetch_add(1, std::memory_order_acq_rel);
    if (m_impl->waitToken) {
        g_waitDispatcher.unregister(m_impl->waitToken);
        m_impl->waitToken = 0;
    }
    m_impl->process.stop();
    m_impl->closeMapping();
    closeHostEvent(m_impl->coreEvent);
    closeHostEvent(m_impl->artifactEvent);
    m_view = {};
    m_state = VnextBLifecycleState::Stopped;
}
bool VnextBAttachment::running() const { return m_impl && m_impl->process.isRunning(); }
bool VnextBAttachment::isArtifactFatal() const {
    if (!m_view.control) return false;
    auto* c = const_cast<lasec_at_control_page*>(m_view.control);
    return std::atomic_ref<uint32_t>(c->artifact_state).load(std::memory_order_acquire) == LASEC_AT_FAILED;
}
uint32_t VnextBAttachment::artifactFatalCode() const {
    if (!m_view.control) return 0;
    auto* c = const_cast<lasec_at_control_page*>(m_view.control);
    return std::atomic_ref<uint32_t>(c->artifact_fatal_code).load(std::memory_order_acquire);
}
uint64_t VnextBAttachment::processIdForTesting() const {
    return m_impl ? m_impl->process.processId() : 0;
}
std::string VnextBAttachment::logs() const { return m_impl ? m_impl->process.logs() : std::string{}; }

std::optional<lasec_at_event> VnextBAttachment::consumeLane(uint32_t lane) {
    if (!m_impl || !m_impl->view || lane >= m_view.control->lane_count) return std::nullopt;
    const auto& d = m_view.lanes[lane];
    auto* meta = reinterpret_cast<lasec_at_ring_header*>(static_cast<uint8_t*>(m_impl->view) + d.metadata.offset);
    const uint64_t read = std::atomic_ref<uint64_t>(meta->read_seq).load(std::memory_order_relaxed);
    const uint64_t write = std::atomic_ref<uint64_t>(meta->write_seq).load(std::memory_order_acquire);
    if (read == write) return std::nullopt;
    const auto* slot = reinterpret_cast<const lasec_at_event*>(static_cast<const uint8_t*>(m_impl->view) + d.events.offset) +
                       (read & (d.depth - 1));
    lasec_at_event event = *slot;
    std::atomic_ref<uint64_t>(meta->read_seq).store(read + 1, std::memory_order_release);
    if (m_coalesceSignals.load(std::memory_order_relaxed)) {
        // Quem espera por espaço publicou o evento que encheu a fila antes de olhar read_seq; aqui é o
        // contrário, com a barreira no meio: um dos dois vê o outro. A folga cobre os últimos eventos.
        constexpr uint64_t kNearlyFull = 4;
        std::atomic_thread_fence(std::memory_order_seq_cst);
        const uint64_t written = std::atomic_ref<uint64_t>(meta->write_seq).load(std::memory_order_acquire);
        if (written - read + kNearlyFull < d.depth) return event;
    }
    signalArtifactResume();
    return event;
}

std::optional<lasec_at_event> VnextBAttachment::peekLane(uint32_t lane) const {
    if (!m_impl || !m_impl->view || lane >= m_view.control->lane_count) return std::nullopt;
    const auto& d = m_view.lanes[lane];
    auto* meta = reinterpret_cast<const lasec_at_ring_header*>(static_cast<const uint8_t*>(m_impl->view) + d.metadata.offset);
    const uint64_t read = std::atomic_ref<const uint64_t>(meta->read_seq).load(std::memory_order_relaxed);
    const uint64_t write = std::atomic_ref<const uint64_t>(meta->write_seq).load(std::memory_order_acquire);
    if (read == write) return std::nullopt;
    const auto* slot = reinterpret_cast<const lasec_at_event*>(static_cast<const uint8_t*>(m_impl->view) + d.events.offset) +
                       (read & (d.depth - 1));
    return *slot;
}

std::optional<uint64_t> VnextBAttachment::laneHeadNs(uint32_t lane) const {
    if (!m_impl || !m_impl->view || lane >= m_view.control->lane_count) return std::nullopt;
    const auto& d = m_view.lanes[lane];
    const auto* meta = reinterpret_cast<const lasec_at_ring_header*>(static_cast<const uint8_t*>(m_impl->view) + d.metadata.offset);
    const uint64_t read = std::atomic_ref<const uint64_t>(meta->read_seq).load(std::memory_order_relaxed);
    if (read == std::atomic_ref<const uint64_t>(meta->write_seq).load(std::memory_order_acquire)) return std::nullopt;
    return reinterpret_cast<const lasec_at_event*>(static_cast<const uint8_t*>(m_impl->view) + d.events.offset)[read & (d.depth - 1)]
        .timestamp_ns;
}

std::optional<uint64_t> VnextBAttachment::laneBoundaryNs(uint32_t lane) const {
    if (!m_impl || !m_impl->view || lane >= m_view.control->lane_count) return std::nullopt;
    const auto& d = m_view.lanes[lane];
    const auto* meta = reinterpret_cast<const lasec_at_ring_header*>(static_cast<const uint8_t*>(m_impl->view) + d.metadata.offset);
    const uint64_t read = std::atomic_ref<const uint64_t>(meta->read_seq).load(std::memory_order_relaxed);
    const uint64_t write = std::atomic_ref<const uint64_t>(meta->write_seq).load(std::memory_order_acquire);
    const auto* events = reinterpret_cast<const lasec_at_event*>(static_cast<const uint8_t*>(m_impl->view) + d.events.offset);
    uint64_t dueNs = UINT64_MAX;
    for (uint64_t i = read; i != write; ++i) {
        const lasec_at_event& event = events[i & (d.depth - 1)];
        if ((event.flags & LASEC_AT_FLAG_DEFERRED) == 0 || event.payload_bytes != 3 * sizeof(uint64_t))
            return (std::min)(dueNs, event.timestamp_ns);
        uint64_t untilNs = 0;
        std::memcpy(&untilNs, event.payload + 2 * sizeof(uint64_t), sizeof(untilNs));
        dueNs = (std::min)(dueNs, (std::max)(untilNs, event.timestamp_ns));
        if (i - read >= d.depth / 2) return (std::min)(dueNs, event.timestamp_ns);
    }
    return dueNs == UINT64_MAX ? std::nullopt : std::optional<uint64_t>(dueNs);
}

bool VnextBAttachment::laneHasPending(uint32_t lane) const {
    if (!m_impl || !m_impl->view || lane >= m_view.control->lane_count) return false;
    const auto& d = m_view.lanes[lane];
    auto* meta = reinterpret_cast<const lasec_at_ring_header*>(static_cast<const uint8_t*>(m_impl->view) + d.metadata.offset);
    const uint64_t read = std::atomic_ref<const uint64_t>(meta->read_seq).load(std::memory_order_relaxed);
    const uint64_t write = std::atomic_ref<const uint64_t>(meta->write_seq).load(std::memory_order_acquire);
    return read != write;
}

std::pair<uint64_t, uint64_t> VnextBAttachment::laneRingSeqForTesting(uint32_t lane) const {
    if (!m_impl || !m_impl->view || !m_view.control || lane >= m_view.control->lane_count) return {0, 0};
    const auto& d = m_view.lanes[lane];
    const auto* meta = reinterpret_cast<const lasec_at_ring_header*>(static_cast<const uint8_t*>(m_impl->view) + d.metadata.offset);
    const uint64_t write = std::atomic_ref<const uint64_t>(meta->write_seq).load(std::memory_order_acquire);
    const uint64_t read = std::atomic_ref<const uint64_t>(meta->read_seq).load(std::memory_order_acquire);
    return {write, read};
}

bool VnextBAttachment::hasPendingLaneEvents() const {
    if (!m_impl || !m_impl->view || !m_view.control) return false;
    for (uint32_t lane = 0; lane < m_view.control->lane_count; ++lane) {
        if (laneHasPending(lane)) return true;
    }
    return false;
}

bool VnextBAttachment::publishLaneEventForTesting(uint32_t lane, uint64_t timestampNs, uint32_t kind,
                                                   std::span<const uint8_t> payload) {
    if (!m_impl || !m_impl->view || lane >= m_view.control->lane_count ||
        payload.size() > LASEC_AT_EVENT_PAYLOAD) return false;
    const auto& d = m_view.lanes[lane];
    auto* meta = reinterpret_cast<lasec_at_ring_header*>(static_cast<uint8_t*>(m_impl->view) + d.metadata.offset);
    const uint64_t write = std::atomic_ref<uint64_t>(meta->write_seq).load(std::memory_order_relaxed);
    const uint64_t read = std::atomic_ref<uint64_t>(meta->read_seq).load(std::memory_order_acquire);
    if (write - read >= d.depth) return false;
    auto* slot = reinterpret_cast<lasec_at_event*>(static_cast<uint8_t*>(m_impl->view) + d.events.offset) +
                 (write & (d.depth - 1));
    std::memset(slot, 0, sizeof(*slot));
    slot->timestamp_ns = timestampNs;
    slot->lane_sequence = write;
    slot->kind = kind;
    slot->payload_bytes = static_cast<uint32_t>(payload.size());
    if (!payload.empty()) std::memcpy(slot->payload, payload.data(), payload.size());
    std::atomic_ref<uint64_t>(meta->write_seq).store(write + 1, std::memory_order_release);
    return true;
}

bool VnextBAttachment::publishHeartbeatWatermarkForTesting(uint64_t virtualTimeNs) {
    if (!m_impl || !m_impl->view || !m_view.control) return false;
    auto* control = const_cast<lasec_at_control_page*>(m_view.control);
    std::atomic_ref<uint64_t>(control->artifact_virtual_time_ns)
        .store(virtualTimeNs, std::memory_order_release);
    return true;
}

uint64_t VnextBAttachment::heartbeatWatermarkForTesting() const {
    if (!m_impl || !m_impl->view || !m_view.control) return 0;
    return std::atomic_ref<const uint64_t>(m_view.control->artifact_virtual_time_ns)
        .load(std::memory_order_acquire);
}

bool VnextBAttachment::publishC2aEvent(uint32_t kind, const void* payload, uint32_t bytes) {
    if (!m_impl || !m_impl->view || !m_view.c2a || bytes > sizeof(lasec_at_event::payload)) return false;
    auto* meta = reinterpret_cast<lasec_at_ring_header*>(static_cast<uint8_t*>(m_impl->view) + m_view.c2a->metadata.offset);
    const uint64_t write = std::atomic_ref<uint64_t>(meta->write_seq).load(std::memory_order_relaxed);
    const uint64_t read = std::atomic_ref<uint64_t>(meta->read_seq).load(std::memory_order_acquire);
    if (write - read >= m_view.c2a->depth) return false;
    auto* slot = reinterpret_cast<lasec_at_event*>(static_cast<uint8_t*>(m_impl->view) + m_view.c2a->events.offset) +
                 (write & (m_view.c2a->depth - 1));
    std::memset(slot, 0, sizeof(*slot));
    slot->timestamp_ns = write;
    slot->kind = kind;
    slot->endpoint_id = 0;
    slot->payload_bytes = bytes;
    std::memcpy(slot->payload, payload, bytes);
    slot->lane_sequence = write;
    std::atomic_ref<uint64_t>(meta->write_seq).store(write + 1, std::memory_order_release);
    signalOrDefer();
    return true;
}

void VnextBAttachment::signalOrDefer() {
    if (m_coalesceSignals.load(std::memory_order_relaxed)) m_signalPending.store(true, std::memory_order_release);
    else signalArtifactResume();
}

void VnextBAttachment::flushSignal() {
    if (m_signalPending.exchange(false, std::memory_order_acq_rel)) signalUnlessAwake();
}

void VnextBAttachment::signalUnlessAwake() {
    if (!m_view.control) return;
    // Com a vCPU acordada, o QEMU recolhe sozinho o que chegou na próxima parada (no horizonte, no mais tardar);
    // antes de dormir ele baixa a marca e olha de novo.
    auto* control = const_cast<lasec_at_control_page*>(m_view.control);
    std::atomic_thread_fence(std::memory_order_seq_cst);
    const uint32_t awake = std::atomic_ref<uint32_t>(control->artifact_awake).load(std::memory_order_relaxed);
    if ((awake & 1u) != 0 || (awake != 0 && awake == m_artifactRung.load(std::memory_order_relaxed))) return;
    m_artifactRung.store(awake, std::memory_order_relaxed); // uma campainha por cochilo dele
    signalArtifactResume();
}

bool VnextBAttachment::publishC2A(uint64_t value) {
    return publishC2aEvent(2, &value, sizeof(value));
}

bool VnextBAttachment::publishUartRxByte(uint32_t uart, uint8_t byte, uint8_t errors) {
    // C2A tipo 2: [0] byte recebido, [1] UART (o QEMU antigo só lia [0] e entregava na UART0), [2] os erros
    // que o receptor viu no quadro (bit 0 paridade, 1 quadro, 2 break).
    const uint8_t payload[3] = {byte, static_cast<uint8_t>(uart), errors};
    return publishC2aEvent(2, payload, sizeof(payload));
}

bool VnextBAttachment::publishUartRxByteAt(uint32_t uart, uint8_t byte, uint8_t errors, uint64_t dueNs) {
    // LASEC_AT_C2A_UART_RX_AT: [0..7] o instante (ns do relogio do guest), [8] o byte, [9] a UART, [10] os erros (como no tipo 2).
    uint8_t payload[sizeof(dueNs) + 3];
    std::memcpy(payload, &dueNs, sizeof(dueNs));
    payload[sizeof(dueNs)] = byte;
    payload[sizeof(dueNs) + 1] = static_cast<uint8_t>(uart);
    payload[sizeof(dueNs) + 2] = errors;
    return publishC2aEvent(LASEC_AT_C2A_UART_RX_AT, payload, sizeof(payload));
}

uint32_t VnextBAttachment::c2aFree() const {
    if (!m_impl || !m_impl->view || !m_view.c2a) return 0;
    const auto* meta = reinterpret_cast<const lasec_at_ring_header*>(static_cast<const uint8_t*>(m_impl->view) + m_view.c2a->metadata.offset);
    const uint64_t used = std::atomic_ref<const uint64_t>(meta->write_seq).load(std::memory_order_relaxed) -
                          std::atomic_ref<const uint64_t>(meta->read_seq).load(std::memory_order_acquire);
    return used >= m_view.c2a->depth ? 0u : static_cast<uint32_t>(m_view.c2a->depth - used);
}

void VnextBAttachment::signalCoreRunningForTesting() {
    if (!m_impl || m_impl->coreEvent == kNoHostEvent || !m_view.control) return;
    auto* control = const_cast<lasec_at_control_page*>(m_view.control);
    std::atomic_ref<uint32_t>(control->core_state).store(LASEC_AT_RUNNING,
                                                          std::memory_order_release);
    signalHostEvent(m_impl->coreEvent);
}

bool VnextBAttachment::publishRegisterResult(uint64_t address, uint64_t value) {
    uint8_t payload[sizeof(address) + sizeof(value)];
    std::memcpy(payload, &address, sizeof(address));
    std::memcpy(payload + sizeof(address), &value, sizeof(value));
    return publishC2aEvent(10, payload, sizeof(payload));
}

bool VnextBAttachment::respondToRequest(uint32_t lane, uint64_t responseValue) {
    if (!m_impl || !m_impl->view || lane >= m_view.control->lane_count) return false;
    auto request = consumeLane(lane);
    if (!request || request->kind != 3 ||
        (request->payload_bytes != sizeof(uint64_t) && request->payload_bytes != 2 * sizeof(uint64_t))) return false;
    uint64_t requestSeq = 0;
    std::memcpy(&requestSeq, request->payload, sizeof(requestSeq));
    if (requestSeq == 0) return false;
    return respondToRequest(lane, requestSeq, responseValue);
}

bool VnextBAttachment::respondToRequest(uint32_t lane, uint64_t requestSeq, uint64_t responseValue) {
    if (!m_impl || !m_impl->view || lane >= m_view.control->lane_count || requestSeq == 0) return false;
    auto* slot = const_cast<lasec_at_response_slot*>(m_view.responses + lane);
    const uint64_t oldRequest = std::atomic_ref<uint64_t>(slot->request_seq).load(std::memory_order_acquire);
    if (oldRequest != requestSeq) return false;
    slot->status = 0;
    slot->payload_bytes = sizeof(responseValue);
    std::memcpy(slot->payload, &responseValue, sizeof(responseValue));
    std::atomic_ref<uint64_t>(slot->response_seq).store(requestSeq, std::memory_order_release);
    std::atomic_ref<uint64_t>(const_cast<uint64_t&>(m_view.control->core_progress_ns)).fetch_add(1, std::memory_order_release);
    signalOrDefer();
    return true;
}

bool VnextBAttachment::respondToI2c(uint32_t lane, uint64_t requestSeq, const I2cTransferResult& result,
                                    std::span<const uint8_t> rxData) {
    if (!m_impl || !m_impl->view || lane >= m_view.control->lane_count || requestSeq == 0) return false;
    auto* slot = const_cast<lasec_at_response_slot*>(m_view.responses + lane);
    if (std::atomic_ref<uint64_t>(slot->request_seq).load(std::memory_order_acquire) != requestSeq) return false;
    uint8_t payload[LASEC_AT_EVENT_PAYLOAD]{};
    const uint32_t status = (result.handled ? 1u : 0u) | (result.addressAck ? 2u : 0u);
    const uint32_t rx = std::min<uint32_t>(result.rxSize, 32u);
    std::memcpy(payload, &status, sizeof(status));
    std::memcpy(payload + 4, &result.firstNack, sizeof(result.firstNack));
    std::memcpy(payload + 8, &result.stretchNs, sizeof(result.stretchNs));
    std::memcpy(payload + 16, &rx, sizeof(rx));
    if (rx) std::memcpy(payload + 20, rxData.data(), std::min<uint32_t>(rx, static_cast<uint32_t>(rxData.size())));
    slot->status = 0;
    slot->payload_bytes = 20 + rx;
    std::memcpy(slot->payload, payload, slot->payload_bytes);
    std::atomic_ref<uint64_t>(slot->response_seq).store(requestSeq, std::memory_order_release);
    // I2C completion is authoritative in ResponseSlot. C2A remains reserved for
    // independent asynchronous Core->Artifact events; allocating a requestSeq-only
    // C2A item here would make causal completion depend on unrelated async capacity.
    signalOrDefer();
    return true;
}

bool VnextBAttachment::c2aEmpty() const {
    if (!m_impl || !m_impl->view || !m_view.c2a) return false;
    const auto* meta = reinterpret_cast<const lasec_at_ring_header*>(static_cast<const uint8_t*>(m_impl->view) + m_view.c2a->metadata.offset);
    return std::atomic_ref<const uint64_t>(meta->read_seq).load(std::memory_order_acquire) ==
           std::atomic_ref<const uint64_t>(meta->write_seq).load(std::memory_order_acquire);
}

bool VnextBAttachment::readSnapshot(uint8_t* out, size_t bytes) const {
    if (!m_impl || !m_impl->view || !m_view.snapshots || !out || bytes > LASEC_AT_SNAPSHOT_BYTES) return false;
    const auto& d = m_view.snapshots[0].storage;
    const auto* snapshot = reinterpret_cast<const lasec_at_snapshot*>(static_cast<const uint8_t*>(m_impl->view) + d.offset);
    for (unsigned attempt = 0; attempt < 64; ++attempt) {
        const uint64_t before = std::atomic_ref<const uint64_t>(snapshot->publish_seq).load(std::memory_order_acquire);
        if (before & 1) continue;
        for (size_t i = 0; i < bytes; i += sizeof(uint64_t)) {
            uint64_t word = 0;
            const size_t chunk = (bytes - i) < sizeof(word) ? (bytes - i) : sizeof(word);
            std::memcpy(&word, snapshot->data + i, chunk);
            std::memcpy(out + i, &word, chunk);
        }
        const uint64_t after = std::atomic_ref<const uint64_t>(snapshot->publish_seq).load(std::memory_order_acquire);
        if (before == after) return true;
    }
    return false;
}

bool VnextBAttachment::publishSnapshot(const uint8_t* data, size_t bytes) {
    if (!m_impl || !m_impl->view || !m_view.snapshots || !data || bytes > LASEC_AT_SNAPSHOT_BYTES) return false;
    const auto& d = m_view.snapshots[0].storage;
    auto* snapshot = reinterpret_cast<lasec_at_snapshot*>(static_cast<uint8_t*>(m_impl->view) + d.offset);
    std::atomic_ref<uint64_t> seq(snapshot->publish_seq);
    const uint64_t odd = seq.load(std::memory_order_acquire) | 1u;
    seq.store(odd, std::memory_order_release);
    // Palavras de 64 bits alinhadas: o leitor do QEMU copia 8 bytes por registrador sem checar
    // publish_seq, então cada registrador precisa ser escrito de uma vez só.
    for (size_t i = 0; i < bytes; i += sizeof(uint64_t)) {
        uint64_t word = 0;
        const size_t chunk = (bytes - i) < sizeof(word) ? (bytes - i) : sizeof(word);
        std::memcpy(&word, data + i, chunk);
        std::atomic_ref<uint64_t>(*reinterpret_cast<uint64_t*>(snapshot->data + i)).store(word, std::memory_order_release);
    }
    seq.store(odd + 1, std::memory_order_release);
    return true;
}

void VnextBAttachment::setLockstep(bool enabled, bool realtime) {
    if (!m_view.control) return;
    auto* control = const_cast<lasec_at_control_page*>(m_view.control);
    std::atomic_ref<uint32_t>(control->lockstep_realtime).store(enabled && realtime ? 1u : 0u, std::memory_order_relaxed);
    std::atomic_ref<uint32_t>(control->lockstep).store(enabled ? 1u : 0u, std::memory_order_release);
}

uint64_t VnextBAttachment::artifactSyncSeq() const {
    if (!m_view.control) return 0;
    return std::atomic_ref<const uint64_t>(m_view.control->artifact_sync_seq).load(std::memory_order_acquire);
}

uint32_t VnextBAttachment::artifactMinor() const {
    if (!m_view.control) return 0;
    return std::atomic_ref<const uint32_t>(m_view.control->artifact_minor).load(std::memory_order_relaxed);
}

void VnextBAttachment::setI2cAcceptance(uint32_t bus, uint64_t word) {
    if (!m_view.control || bus >= LASEC_AT_I2C_BUSES) return;
    auto* control = const_cast<lasec_at_control_page*>(m_view.control);
    uint64_t& slot = bus < 2 ? control->core_i2c_accept[bus] : control->core_i2c_accept_more[bus - 2];
    std::atomic_ref<uint64_t>(slot).store(word, std::memory_order_release);
}

bool VnextBAttachment::requestReport(uint64_t artifactNs) {
    if (!m_view.control || artifactMinor() < 5) return false;
    auto* control = const_cast<lasec_at_control_page*>(m_view.control);
    std::atomic_ref<uint64_t>(control->core_report_ns).store(artifactNs, std::memory_order_release);
    // Sem signalUnlessAwake: o QEMU que roda só olharia na próxima sincronização dele, e é ela que se quer adiantar.
    signalArtifactResume();
    return true;
}

void VnextBAttachment::addPeerWait(uint64_t hostNs) {
    if (!m_view.control || hostNs == 0 || artifactMinor() < 5) return;
    auto* control = const_cast<lasec_at_control_page*>(m_view.control);
    std::atomic_ref<uint64_t>(control->core_peer_wait_ns).fetch_add(hostNs, std::memory_order_relaxed);
}

double VnextBAttachment::artifactCpuDilation() const {
    if (!m_view.control) return 1.0;
    const uint32_t q16 = std::atomic_ref<const uint32_t>(m_view.control->artifact_cpu_dilation_q16)
                             .load(std::memory_order_relaxed);
    return q16 < 65536u ? 1.0 : static_cast<double>(q16) / 65536.0;
}

std::optional<uint64_t> VnextBAttachment::lockstepSafeTimeNs() const {
    if (!m_impl || !m_impl->view || !m_view.control) return std::nullopt;
    // O instante primeiro (acquire): todo evento com timestamp <= ele já está visível nas filas.
    uint64_t safeNs = std::atomic_ref<const uint64_t>(m_view.control->artifact_virtual_time_ns)
                          .load(std::memory_order_acquire);
    for (uint32_t lane = 0; lane < m_view.control->lane_count; ++lane)
        if (const auto boundaryNs = laneBoundaryNs(lane)) safeNs = (std::min)(safeNs, *boundaryNs);
    return safeNs;
}

void VnextBAttachment::publishCoreTime(uint64_t syncSeq, uint64_t timeNs, uint64_t horizonNs,
                                       uint64_t inputHorizonNs, uint64_t analogHorizonNs, uint64_t scheduleNs, bool signal) {
    if (!m_view.control) return;
    auto* control = const_cast<lasec_at_control_page*>(m_view.control);
    // Horizonte, tempo e sequência, nesta ordem: quem vê um (acquire) vê os anteriores. Quem só olha o horizonte,
    // sem sincronizar (ABI 1.3), vê com ele o C2A e o horizonte de entrada do mesmo instante; e o tempo que
    // passou de uma escrita dele diz que o horizonte já conta com ela.
    std::atomic_ref<uint64_t>(control->core_realtime_schedule_ns).store(scheduleNs, std::memory_order_relaxed);
    std::atomic_ref<uint64_t>(control->core_input_horizon_ns).store(inputHorizonNs, std::memory_order_relaxed);
    std::atomic_ref<uint64_t>(control->core_analog_horizon_ns).store(analogHorizonNs, std::memory_order_relaxed);
    std::atomic_ref<uint64_t>(control->core_horizon_ns).store(horizonNs, std::memory_order_release);
    std::atomic_ref<uint64_t>(control->core_time_ns).store(timeNs, std::memory_order_release);
    std::atomic_ref<uint64_t>(control->core_sync_seq).store(syncSeq, std::memory_order_release);
    const bool pending = m_signalPending.exchange(false, std::memory_order_acq_rel);
    if (!signal && !pending) return;
    signalUnlessAwake();
}

VnextBAttachment::Activity VnextBAttachment::activity() const {
    Activity now;
    if (!m_impl || !m_impl->view || !m_view.control) return now;
    const lasec_at_control_page& c = *m_view.control;
    const auto load = [](const auto& field) {
        return std::atomic_ref<std::remove_cvref_t<decltype(field)>>(const_cast<std::remove_cvref_t<decltype(field)>&>(field))
            .load(std::memory_order_acquire);
    };
    // Todos só crescem: a soma muda quando qualquer um muda.
    now.provenNs = load(c.artifact_virtual_time_ns);
    now.syncSeq = load(c.artifact_sync_seq);
    now.state = load(c.artifact_state) + load(c.artifact_fatal_code);
    now.stamp = now.provenNs + now.syncSeq + now.state;
    for (uint32_t lane = 0; lane < c.lane_count; ++lane) {
        const auto* ring = reinterpret_cast<const lasec_at_ring_header*>(static_cast<const uint8_t*>(m_impl->view) +
                                                                         m_view.lanes[lane].metadata.offset);
        const uint64_t written = load(ring->write_seq);
        now.stamp += written;
        now.backlog = now.backlog || (written - load(ring->read_seq)) * 4 > m_view.lanes[lane].depth;
    }
    return now;
}

void VnextBAttachment::setCoreAwake(bool awake) {
    if (!m_impl || !m_impl->view || !m_view.control) return;
    std::atomic_ref<uint32_t> flag(const_cast<lasec_at_control_page*>(m_view.control)->core_awake);
    const uint32_t value = flag.load(std::memory_order_relaxed);
    if (((value & 1u) != 0) != awake) flag.store(value + 1u, std::memory_order_relaxed);
    if (!awake) std::atomic_thread_fence(std::memory_order_seq_cst);
}

bool VnextBAttachment::drive() { return m_impl && m_impl->process.drive(); }

void VnextBAttachment::signalArtifactResume() {
    if (m_impl) signalHostEvent(m_impl->coreEvent);
}

uint64_t VnextBAttachment::artifactProgressForTesting() const noexcept {
    if (!m_impl || !m_impl->view || !m_view.control) return 0;
    return std::atomic_ref<const uint64_t>(m_view.control->artifact_progress_ns).load(std::memory_order_acquire);
}

} // namespace lasecsimul::mcu::qemu
