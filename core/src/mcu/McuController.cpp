#include "McuController.hpp"

#include <algorithm>
#include <charconv>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <iomanip>
#include <mutex>
#include <random>
#include <optional>
#include <sstream>
#include <stdexcept>
#include <string_view>
#include <thread>

#if defined(_WIN32)
#include <winsock2.h>
#pragma comment(lib, "ws2_32.lib")
#else
#include <arpa/inet.h>
#include <sys/socket.h>
#include <unistd.h>
#endif

namespace lasecsimul::mcu {

namespace {

uint32_t fnv1a(std::string_view text) {
    uint32_t hash = 2166136261u;
    for (const unsigned char ch : text) {
        hash ^= ch;
        hash *= 16777619u;
    }
    return hash;
}

std::optional<unsigned> configuredNetworkNamespace() {
    const char* value = std::getenv("LASECSIMUL_NETWORK_NAMESPACE");
    if (!value || !*value) return std::nullopt;
    unsigned parsed = 0;
    const std::string_view text(value);
    const auto result = std::from_chars(text.data(), text.data() + text.size(), parsed);
    if (result.ec != std::errc{} || result.ptr != text.data() + text.size() || parsed > 255) {
        return std::nullopt;
    }
    return parsed;
}

unsigned componentNetworkSlot(std::string_view arenaName) {
    const size_t separator = arenaName.rfind('-');
    if (separator != std::string_view::npos && separator + 1 < arenaName.size()) {
        unsigned parsed = 0;
        const std::string_view suffix = arenaName.substr(separator + 1);
        const auto result = std::from_chars(suffix.data(), suffix.data() + suffix.size(), parsed);
        if (result.ec == std::errc{} && result.ptr == suffix.data() + suffix.size()) return parsed & 0xffu;
    }
    return fnv1a(arenaName) & 0xffu;
}

unsigned automaticNetworkNamespace(std::string_view arenaName) {
    const size_t separator = arenaName.rfind('-');
    const std::string_view hostPart = separator == std::string_view::npos
        ? arenaName
        : arenaName.substr(0, separator);
    return fnv1a(hostPart) & 0xffu;
}

std::string deterministicNicMacAddress(unsigned networkNamespace, unsigned componentSlot,
                              std::string_view arenaName) {
    // lab-router needs to recover the namespace and slot from an Ethernet frame so
    // that its in-process DHCP server can assign a deterministic address without a
    // lease database. Keep the locally-administered prefix and reserve bytes 2/3
    // for the two routing coordinates; only the low 16 bits remain an identity
    // discriminator. The arena name is still part of the hash when no explicit
    // namespace was supplied, preserving uniqueness between automatically named
    // instances while keeping the routing bytes stable.
    const std::string stableIdentity = configuredNetworkNamespace().has_value()
        ? std::to_string(networkNamespace) + ":" + std::to_string(componentSlot)
        : std::string(arenaName);
    const uint16_t identityHash = static_cast<uint16_t>(fnv1a(stableIdentity) & 0xffffu);
    std::ostringstream mac;
    mac << std::hex << std::setfill('0')
        << "02:4c:" << std::setw(2) << (networkNamespace & 0xffu)
        << ':' << std::setw(2) << (componentSlot & 0xffu)
        << ':' << std::setw(2) << ((identityHash >> 8u) & 0xffu)
        << ':' << std::setw(2) << (identityHash & 0xffu);
    return mac.str();
}

std::string networkModel();  // defined below; selects open_eth vs esp32_wifi

std::string isolatedOpenEthArgument(std::string_view arenaName) {
    const unsigned networkNamespace = configuredNetworkNamespace().value_or(
        automaticNetworkNamespace(arenaName));
    const unsigned componentSlot = componentNetworkSlot(arenaName);
    const std::string prefix = "10." + std::to_string(networkNamespace) + "." +
                               std::to_string(componentSlot);
    return "user,model=" + networkModel() + ",mac=" +
           deterministicNicMacAddress(networkNamespace, componentSlot, arenaName) +
           ",net=" + prefix + ".0/24,host=" + prefix +
           ".2,dhcpstart=" + prefix + ".15,dns=" + prefix + ".3";
}

std::string environmentValue(const char* name, std::string_view fallback) {
    const char* value = std::getenv(name);
    return value && *value ? std::string(value) : std::string(fallback);
}

// Network "frontend" = which emulated NIC the guest firmware talks to, chosen
// independently of the network mode (enabled/disabled/isolated).
// `wifi` is the transparent ESP32 Wi-Fi model (docs/47): a plain Arduino
// WiFi.begin() reaches the backend with no OpenETH in the firmware. `openeth`
// is the legacy Ethernet MAC, kept as a temporary rollback via
// LASECSIMUL_NETWORK_FRONTEND=openeth.
std::string networkFrontend() {
    const std::string frontend = environmentValue("LASECSIMUL_NETWORK_FRONTEND", "wifi");
    if (frontend != "wifi" && frontend != "openeth") {
        throw std::invalid_argument(
            "LASECSIMUL_NETWORK_FRONTEND must be 'wifi' or 'openeth'");
    }
    return frontend;
}

// QEMU NIC model name for the selected frontend. Both frontends share the same
// deterministic MAC, backends and MMIO wiring; only the device model differs.
std::string networkModel() {
    return networkFrontend() == "openeth" ? "open_eth" : "esp32_wifi";
}

unsigned configuredGatewayPort() {
    unsigned gatewayPort = 9011;
    if (const char* configured = std::getenv("LASECSIMUL_GATEWAY_PORT")) {
        unsigned parsed = 0;
        const std::string_view text(configured);
        const auto result = std::from_chars(text.data(), text.data() + text.size(), parsed);
        if (result.ec == std::errc{} && result.ptr == text.data() + text.size() &&
            parsed > 0 && parsed <= 65535) {
            gatewayPort = parsed;
        }
    }
    return gatewayPort;
}

bool gatewayAcceptingConnections(unsigned port) {
#if defined(_WIN32)
    WSADATA winsock{};
    if (WSAStartup(MAKEWORD(2, 2), &winsock) != 0) return false;
    const SOCKET socketHandle = ::socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    const bool socketCreated = socketHandle != INVALID_SOCKET;
#else
    const int socketHandle = ::socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    const bool socketCreated = socketHandle >= 0;
#endif
    if (!socketCreated) {
#if defined(_WIN32)
        WSACleanup();
#endif
        return false;
    }
    sockaddr_in endpoint{};
    endpoint.sin_family = AF_INET;
    endpoint.sin_port = htons(static_cast<uint16_t>(port));
    endpoint.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    const bool connected = ::connect(socketHandle, reinterpret_cast<const sockaddr*>(&endpoint),
                                     sizeof(endpoint)) == 0;
#if defined(_WIN32)
    closesocket(socketHandle);
    WSACleanup();
#else
    ::close(socketHandle);
#endif
    return connected;
}

// A rede do LasecSimul (docs/17): o backend socket do QEMU liga a placa ao gateway desta maquina, um so' para todos os
// usuarios, que entrega 10.42.<n>.15 por DHCP, leva o trafego ao computador pela TAP e traduz o resto para a internet.
// 42 e' a rede que o instalador cria; LASECSIMUL_NETWORK_NAMESPACE troca so' em testes.
// Os ESP32 de uma simulacao veem os pontos de acesso (softAP) uns dos outros; os de outra simulacao -- outro aluno no
// mesmo computador, com o mesmo gateway -- nao. O gateway agrupa pelo LASECSIMUL_NETWORK_GROUP que cada QEMU herda
// deste Core: um numero por Core, sorteado uma vez, a menos que quem abriu o Core ja' tenha dado um.
void ensureNetworkGroup() {
    static std::once_flag once;
    std::call_once(once, [] {
        if (const char* value = std::getenv("LASECSIMUL_NETWORK_GROUP"); value && *value) return;
        const uint32_t group = std::random_device{}() | 1u; // 0 e' "sem grupo"
        const std::string text = std::to_string(group);
#if defined(_WIN32)
        _putenv_s("LASECSIMUL_NETWORK_GROUP", text.c_str());
#else
        setenv("LASECSIMUL_NETWORK_GROUP", text.c_str(), 1);
#endif
    });
}

std::string gatewayNetworkArgument(std::string_view arenaName) {
    ensureNetworkGroup();
    constexpr unsigned kDefaultNamespace = 42;
    const unsigned networkNamespace = configuredNetworkNamespace().value_or(kDefaultNamespace);
    const unsigned componentSlot = componentNetworkSlot(arenaName);
    return "socket,model=" + networkModel() + ",mac=" +
           deterministicNicMacAddress(networkNamespace, componentSlot, arenaName) +
           ",connect=127.0.0.1:" + std::to_string(configuredGatewayPort());
}

// LASECSIMUL_NETWORK_MODE: `enabled` (a extensao) liga ao gateway, e sem ele usa a rede interna do QEMU (SLIRP);
// `disabled` (o padrao do Core, para os testes) nao cria placa de rede; `isolated` usa so' a rede interna (testes).
// `lab-router` e `lab-bridge`, os modos de antes da rede unica, valem como `enabled`.
std::string configuredNetworkMode() {
    const std::string mode = environmentValue("LASECSIMUL_NETWORK_MODE", "disabled");
    if (mode == "enabled" || mode == "lab-router" || mode == "lab-bridge") return "enabled";
    if (mode == "disabled" || mode == "isolated") return mode;
    throw std::invalid_argument("LASECSIMUL_NETWORK_MODE must be 'enabled', 'disabled' or 'isolated'");
}

bool hasNicModel(const char* models, std::string_view model) {
    std::string_view rest = models ? models : "";
    if (rest == "*") return true;
    while (!rest.empty()) {
        const size_t comma = rest.find(',');
        if (rest.substr(0, comma) == model) return true;
        rest = comma == std::string_view::npos ? std::string_view() : rest.substr(comma + 1);
    }
    return false;
}

void configureNetwork(QemuLaunchSpec& spec, std::string_view arenaName, const char* nicModels) {
    const std::string mode = configuredNetworkMode();

    // Rede e' opt-in. O adapter descreve apenas CPU/maquina/flash; assim um Blink sem rede
    // chega ao QEMU sem -nic, sem OpenETH, sem thread/socket e com o mesmo mapa MMIO do caminho
    // historico. Nao se tenta inferir CONFIG_ETH_USE_OPENETH inspecionando o .bin: esse simbolo
    // de compilacao nao faz parte de uma imagem merged e a heuristica seria instavel.
    if (mode == "disabled") {
        spec.diagnostics += "[LasecSimul] network=disabled; no NIC/backend will be created\n";
        return;
    }

    // O modo vale para a sessao toda; um chip sem a placa de rede no QEMU fica fora dela.
    if (!hasNicModel(nicModels, networkModel())) {
        spec.diagnostics += "[LasecSimul] network=unavailable; this chip has no " + networkModel() + " in QEMU\n";
        return;
    }

    spec.args.push_back("-nic");
    spec.args.push_back(mode == "enabled" ? gatewayNetworkArgument(arenaName) : isolatedOpenEthArgument(arenaName));
    spec.diagnostics += "[LasecSimul] network mode=" + mode + " frontend=" + networkFrontend() +
                        " (model=" + networkModel() + ")\n";
}

void setAccelProperty(QemuLaunchSpec& spec, std::string_view key, std::string value) {
    const std::string prefix = std::string(key) + "=";
    for (size_t index = 0; index + 1 < spec.args.size(); ++index) {
        if (spec.args[index] != "-accel") continue;

        std::string& accel = spec.args[index + 1];
        size_t tokenStart = 0;
        while (tokenStart <= accel.size()) {
            const size_t tokenEnd = accel.find(',', tokenStart);
            const size_t tokenSize = (tokenEnd == std::string::npos ? accel.size() : tokenEnd) - tokenStart;
            if (accel.compare(tokenStart, prefix.size(), prefix) == 0) {
                accel.replace(tokenStart, tokenSize, prefix + value);
                return;
            }
            if (tokenEnd == std::string::npos) break;
            tokenStart = tokenEnd + 1;
        }
        accel += "," + prefix + value;
        return;
    }
}


} // namespace

McuController::McuController(const IMcuAdapter& adapter, std::string qemuBinaryOverride)
    : m_adapter(adapter), m_qemuBinaryOverride(std::move(qemuBinaryOverride)) {
    m_arenaBridge.setMemoryRegions(m_adapter.memoryRegions());
}

QemuLaunchSpec McuController::buildLaunchSpec(const std::filesystem::path& firmwarePath,
                                               const std::string& arenaName,
                                               const std::string& callSiteBinaryOverride,
                                               McuDebugOptions debug,
                                               RuntimeLaunchIdentity identity) const {
    QemuLaunchSpec spec = m_adapter.buildLaunchArgs(firmwarePath.string());
    spec.runtimeIdentity = identity;
    // Buffer de código traduzido do TCG (tb-size, em MiB). Achado 2026-12-09 (servidor thin-client
    // com 8-12 estações): o padrão do QEMU é 1 GiB, comprometido no Windows -- ~1,1 GB de memória
    // privada por estação, para um firmware ESP32 que traduz poucos MB (mesmo com a pilha WiFi). Com
    // 128 MiB a estação cai para ~250 MB sem mudar ritmo nem CPU (medido também com 64 e 256); se um
    // firmware enorme encher o buffer, o QEMU só descarta e retraduz. LASECSIMUL_QEMU_TB_SIZE
    // (16..1024) substitui o valor.
    constexpr long kDefaultQemuTbSizeMiB = 128;
    long tbSizeMiB = kDefaultQemuTbSizeMiB;
    if (const char* tbSize = std::getenv("LASECSIMUL_QEMU_TB_SIZE"); tbSize && *tbSize) {
        char* end = nullptr;
        const long mib = std::strtol(tbSize, &end, 10);
        if (end && *end == '\0' && mib >= 16 && mib <= 1024) tbSizeMiB = mib;
    }
    setAccelProperty(spec, "tb-size", std::to_string(tbSizeMiB));
    const auto icountArgIt = std::find(spec.args.begin(), spec.args.end(), "-icount");
    if (icountArgIt != spec.args.end()) {
        // The shift value sits in the argument right after "-icount" (e.g.
        // "shift=4,align=off,sleep=off"); parse it out for the diagnostic line
        // rather than re-deriving it, since configuredIcountShift() lives in
        // the adapter DLL and isn't directly callable from here.
        std::string shift = "?";
        if (const auto next = std::next(icountArgIt); next != spec.args.end()) {
            const std::string& arg = *next;
            const auto pos = arg.find("shift=");
            if (pos != std::string::npos) {
                const auto start = pos + std::string("shift=").size();
                const auto end = arg.find(',', start);
                shift = arg.substr(start, end == std::string::npos ? std::string::npos : end - start);
            }
        }
        spec.diagnostics += "[LasecSimul] execution=deterministic-icount shift=" + shift + "\n";
    } else {
        // O adaptador ESP32 sempre pede -icount (o MTTCG foi retirado em 2026-10-30). Sem ele o
        // relógio do guest segue o do host e não pode ser segurado: o lançamento roda sem lockstep.
        spec.diagnostics += "[LasecSimul] execution=host-clock (no -icount, no lockstep)\n";
    }
    const qemu::QemuArenaProtocol arenaProtocol =
        qemu::QemuArenaBridge::configuredProtocol();
    spec.diagnostics +=
        arenaProtocol == qemu::QemuArenaProtocol::V5
            ? "[LasecSimul] arena=v5 negotiated (default; rollback: "
              "LASECSIMUL_QEMU_ARENA_VERSION=3)\n"
            : "[LasecSimul] arena=v3 legacy rollback\n";
    // Every launch must declare which transport it will use, unambiguously -- see
    // PLAN_MTTCG_VNEXT_B_CAUSALITY.md section 7.2. Read here (not just in start()) so this is
    // visible from buildLaunchSpec() alone, without starting real QEMU.
    const char* selectedTransportForDiag = std::getenv("LASECSIMUL_MCU_TRANSPORT");
    spec.diagnostics +=
        (selectedTransportForDiag && std::string_view(selectedTransportForDiag) == "VNEXT_B")
            ? "[LasecSimul] transport=vnext_b\n"
            : "[LasecSimul] transport=legacy\n";
    configureNetwork(spec, arenaName, m_adapter.guestInterface().nic_models);
    if (std::getenv("LASECSIMUL_TEST_ELF_BOOT")) {
        for (size_t i = 0; i + 1 < spec.args.size(); ++i) {
            if (spec.args[i] == "-drive") {
                spec.args[i] = "-kernel";
                spec.args[i + 1] = firmwarePath.string();
                break;
            }
        }
    }
    const std::string& overridePath = !callSiteBinaryOverride.empty() ? callSiteBinaryOverride : m_qemuBinaryOverride;
    if (!overridePath.empty()) spec.binary = overridePath;
    if (debug.enabled()) {
        if (debug.startPaused) spec.args.push_back("-S");
        spec.args.push_back("-gdb");
        spec.args.push_back("tcp:127.0.0.1:" + std::to_string(debug.gdbPort));
    }
    // O fork consome a chave da arena como argv[1], antes dos argumentos normais do QEMU.
    spec.args.insert(spec.args.begin(), arenaName);
    return spec;
}

void McuController::start(const std::filesystem::path& firmwarePath, const std::string& arenaName,
                          const std::string& callSiteBinaryOverride, McuDebugOptions debug,
                          RuntimeLaunchIdentity identity, std::function<void()> notificationWake,
                          std::function<void()> beforeGuestRelease) {
    // Achado 2026-07-22 (DESATIVADO -- ver achado seguinte): esta chamada calibrava o `-icount
    // shift` medindo a sonda de `QemuIcountCalibrator` (boot ROM genérico, sem firmware real, cada
    // registrador confirmado instantaneamente por um laço síntético -- ver `pumpArenaFor` em
    // QemuIcountCalibrator.cpp). Verificado ao vivo com firmware real: o shift medido por essa
    // sonda (3, neste host) faz uma sessão REAL (que passa por todo o dispatch elétrico/Scheduler
    // por acesso a registrador, custo MUITO maior que o laço síntético da sonda) rodar mais devagar
    // que o shift=4 fixo antigo (0,57s simulados em 15s reais, contra 2,69s com shift=4) e ainda
    // disparou um reset inesperado do firmware (GPIO nunca chegou a alternar) -- a sonda mede um
    // teto de throughput otimista que não existe numa sessão real, então "calibrar" contra ela piora
    // o problema em vez de corrigir. Desligado até uma metodologia de medição que reflita o custo
    // real do dispatch (ou outra abordagem) existir -- `QemuIcountCalibrator`/`EspAdapter.cpp::
    // configuredIcountShift()` continuam prontos (e testados) pra quando isso for retomado, só não
    // chamados aqui. `EspAdapter.cpp` mantém o fallback `shift=4` de sempre.
    m_runtimeIdentity = identity;
    // Sem isto o chip reiniciava para sempre, calado: a ROM nao acha o que iniciar.
    if (!std::getenv("LASECSIMUL_TEST_ELF_BOOT"))
        if (const std::optional<std::string> problem = m_adapter.checkFirmware(firmwarePath.string()))
            throw std::runtime_error("O firmware não roda nesta placa: " + *problem);
    QemuLaunchSpec spec = buildLaunchSpec(
        firmwarePath, arenaName, callSiteBinaryOverride, debug, identity);
    // O backend socket do QEMU encerra qemu_init() quando connect() recebe ECONNREFUSED.
    // Detecte antes de criar a CPU e degrade para SLIRP: firmware OpenETH continua tendo a mesma
    // NIC/MMIO, enquanto um gateway/TAP ausente nunca derruba GPIO, timers ou o processo inteiro.
    if (configuredNetworkMode() == "enabled" && !gatewayAcceptingConnections(configuredGatewayPort())) {
        const std::string socketPrefix = "socket,model=" + networkModel();
        for (std::string& arg : spec.args) {
            if (arg.find(socketPrefix) != std::string::npos) {
                arg = isolatedOpenEthArgument(arenaName);
                spec.diagnostics +=
                    "[LasecSimul] warning: network gateway unavailable; falling back to QEMU's internal network (SLIRP)\n";
                break;
            }
        }
    }
    const bool instructionCountedClock =
        std::find(spec.args.begin(), spec.args.end(), "-icount") != spec.args.end();
    const char* selectedTransport = std::getenv("LASECSIMUL_MCU_TRANSPORT");
    const bool useVnextBTransport =
        selectedTransport && std::string_view(selectedTransport) == "VNEXT_B";
    if (useVnextBTransport) {
        if (!identity.sessionExecutionId || !identity.runtimeInstanceId || !identity.launchGeneration) {
            throw std::runtime_error("VNEXT_B requires a managed runtime identity");
        }
        // E117 (EVIDENCE.md, 2026-09-04): two-phase startup, replacing the old single start()
        // call that used to write RUNNING and signal coreEvent *before* the wait dispatcher was
        // registered and before m_vnextBAttached became true -- QEMU could then produce past the
        // lane's small ring before Core was able to consume a single event (proven with a
        // deterministic RED reproduction in VnextBAttachmentTest.cpp before this fix landed).
        //
        // 1. prepare(): launches QEMU, completes the READY handshake, registers the dispatcher --
        //    all while QEMU remains PRELAUNCH-blocked and cannot produce anything yet.
        // 2. Only on success, m_vnextBAttached becomes true -- the poll path
        //    (McuComponent::pollAndDispatchPendingEvents(), gated on vnextBActive()) can already
        //    reach m_vnextB safely at this point (the object and its mapping are fully valid),
        //    it just has nothing to drain yet.
        // 3. activate(): only now writes core_state=RUNNING and signals coreEvent -- the
        //    dispatcher is already registered and the attachment is already marked usable, so
        //    QEMU cannot get ahead of the consumer by construction, not by timing luck.
        // 4. If activate() throws, roll back m_vnextBAttached and stop() -- never leave the
        //    controller believing an attachment is usable when QEMU was never actually released.
        // The accessor lambda below deliberately reads m_vnextBAttached without synchronization --
        // it is called from the dispatcher's worker thread (a different thread than the one
        // writing m_vnextBAttached here); a torn read of a single-byte bool is not a practical
        // concern on any real target this project builds for.
        // Lockstep exato só com relógio contado por instrução: sem -icount o relógio do QEMU segue o
        // do host e não pode ser segurado.
        const char* lockstepSetting = std::getenv("LASECSIMUL_ESP32_LOCKSTEP");
        const bool lockstep = instructionCountedClock &&
                              !(lockstepSetting && std::string_view(lockstepSetting) == "0");
        // Sem lockstep a fila curta é o que segura o guest perto do Core. Com ele, quem segura é o horizonte
        // publicado, e uma fila de 8 eventos só fazia o guest parar a cada poucas escritas de um barramento
        // rápido (um display SPI, pinos em rajada).
        m_vnextB.setLaneDepth(lockstep ? 256 : 8);
        m_vnextB.prepare(std::move(spec), identity.sessionExecutionId, arenaName, m_adapter.chipId(),
                         std::move(notificationWake), [this] { return m_vnextBAttached; });
        m_vnextBAttached = true;
        // Padrão: tempo real -- quando o host não executa o guest rápido o bastante, o QEMU estica o
        // tempo de cada instrução em vez de a simulação inteira atrasar. "exact": sempre um ciclo por
        // instrução, mesmo que a simulação fique mais lenta que o real.
        const char* timingSetting = std::getenv("LASECSIMUL_ESP32_TIMING");
        const bool realtime = !(timingSetting && std::string_view(timingSetting) == "exact");
        m_vnextB.setLockstep(lockstep, realtime); // antes de activate(), que libera o guest
        // No lockstep o QEMU consome o C2A ao soltar as vCPUs, depois do eco do Core: a campainha de
        // cada publicação no C2A espera pela do tempo (McuComponent::publishLockstepTime).
        m_vnextB.setSignalCoalescing(lockstep);
        if (beforeGuestRelease) beforeGuestRelease();
        m_lockstep.store(lockstep, std::memory_order_release);
        try {
            m_vnextB.activate();
        } catch (...) {
            m_vnextBAttached = false;
            m_vnextB.stop();
            throw;
        }
        return;
    }
    m_arenaBridge.open(qemu::QemuArenaOpenOptions{arenaName, true});
    m_processManager.start(spec);
    if (m_arenaBridge.protocolMajor() == LSDN_QEMU_ARENA_ABI_MAJOR) {
        // QEMU normally answers in ~0.2 s, but a loaded PC (antivirus scanning
        // the executable and its DLLs, parallel builds, a classroom machine)
        // can take several seconds. A 5 s limit made the ESP32 start only
        // sometimes. A QEMU that dies is still reported at once (isRunning).
        const long long handshakeMs = std::clamp(
            std::atoll(environmentValue("LASECSIMUL_QEMU_HANDSHAKE_TIMEOUT_MS", "30000").c_str()), 1000LL, 600000LL);
        const auto deadline =
            std::chrono::steady_clock::now() + std::chrono::milliseconds(handshakeMs);
        while (m_processManager.isRunning() &&
               !m_arenaBridge.peerReady() &&
               std::chrono::steady_clock::now() < deadline) {
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        if (!m_arenaBridge.peerReady()) {
            const std::string logs = m_processManager.logs();
            m_processManager.stop();
            m_arenaBridge.close();
            throw std::runtime_error(
                "QEMU arena ABI v5 handshake failed; verify that Core and "
                "qemu-system-xtensa use the same arena ABI. QEMU logs: " +
                logs);
        }
    }
}

void McuController::stop() {
    m_lockstep.store(false, std::memory_order_release);
    if (m_vnextBAttached) {
        m_vnextB.stop();
        m_vnextBAttached = false;
    }
    m_processManager.stop();
    m_arenaBridge.close();
}
bool McuController::isRunning() const {
    return m_vnextBAttached ? m_vnextB.running() : m_processManager.isRunning();
}
std::string McuController::qemuLogs() const {
    std::string result = m_processManager.logs();
    const std::string vnextLogs = m_vnextB.logs();
    if (!vnextLogs.empty()) {
        if (!result.empty()) result += "\n";
        result += vnextLogs;
    }
    return result;
}

} // namespace lasecsimul::mcu
