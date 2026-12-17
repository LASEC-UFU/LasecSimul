#pragma once

#include <chrono>
#include <memory>
#include <string>
#include "lasecsimul/Types.hpp"

namespace lasecsimul::mcu::qemu {

class QemuProcessManager {
public:
    QemuProcessManager();
    ~QemuProcessManager();

    QemuProcessManager(const QemuProcessManager&) = delete;
    QemuProcessManager& operator=(const QemuProcessManager&) = delete;

    void start(const QemuLaunchSpec& spec);
    bool stop(std::chrono::milliseconds timeout = std::chrono::milliseconds(1000));
    void kill();
    bool isRunning() const;
    uint64_t processId() const;
    std::string logs() const;
    /** LQEMU P5 (docs/85, etapa 4), com LASECSIMUL_QEMU_INPROC=fiber: o QEMU é uma DLL deste processo e a vCPU, uma fibra da
     *  thread que chama isto (sempre a mesma, a worker do Scheduler). Executa a vCPU até ela devolver a vez. false: não há
     *  QEMU nesse modo, ou ainda não há vCPU, ou a chamada veio de outra thread. */
    bool drive();

private:
    class Inproc;
    std::unique_ptr<Inproc> m_inproc;
    class Impl;
    std::unique_ptr<Impl> m_impl;
};

/** How long a QEMU that is alive may take to report that it is ready, by any transport. It normally answers
 *  in about 0.2 s, but a loaded PC (antivirus scanning the executable and its DLLs, a classroom machine) can take
 *  several seconds: with 5 s the ESP32 started only sometimes. The extension opens each emulator of a project once
 *  when the project opens (`warmMcuRuntimes`), so that scan usually happens before Run (docs/78). A QEMU that dies
 *  is reported at once, without waiting for this. LASECSIMUL_QEMU_HANDSHAKE_TIMEOUT_MS changes it. */
std::chrono::milliseconds handshakeTimeout();

} // namespace lasecsimul::mcu::qemu
