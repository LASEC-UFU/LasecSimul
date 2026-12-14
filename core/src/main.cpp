#include "app/CoreApplication.hpp"
#include "plc/PlcCompileCli.hpp"
#include "protocols/VirtualSerialPort.hpp"
#ifdef __linux__
#include "network/LabGateway.hpp"
#endif
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <exception>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <timeapi.h>
#pragma comment(lib, "winmm.lib")
namespace {
/* Achado 2026-08-26 (benchmark I2C burst): sem isto, QUALQUER sleep_for()/wait_for() com timeout
 * curto neste processo (ex: McuComponent::runBackgroundPollLoop, pausa de 50us entre checagens da
 * arena) arredonda pra cima ate' a granularidade PADRAO do timer do Windows -- tipicamente ~15.6ms
 * (64Hz) numa maquina sem ninguem pedindo resolucao maior. Medido ao vivo: 85% dos intervalos entre
 * bursts I2C consecutivos caiam a menos de 800us de um MULTIPLO exato de 15625us, custando ~6.2s de
 * 8s de janela so' nessa espera -- nao no protocolo de burst em si (cada handler mede <50us) nem no
 * mutex do Scheduler (ja removido do caminho, ver NativeDeviceProxy::m_deviceMutex). timeBeginPeriod
 * pede resolucao de 1ms pro processo inteiro (== Sleep coarse timer resolution do Windows, mecanismo
 * padrao usado por qualquer software sensivel a latencia nesta plataforma -- nao afeta Linux/macOS,
 * onde clock_nanosleep ja' e' fino por padrao). RAII: garante timeEndPeriod mesmo se app.run()
 * lancar excecao. */
class HighResolutionTimerScope {
public:
    HighResolutionTimerScope() : m_active(timeBeginPeriod(1) == TIMERR_NOERROR) {}
    ~HighResolutionTimerScope() {
        if (m_active) timeEndPeriod(1);
    }
    HighResolutionTimerScope(const HighResolutionTimerScope&) = delete;
    HighResolutionTimerScope& operator=(const HighResolutionTimerScope&) = delete;

private:
    bool m_active;
};
} // namespace
#endif

int main(int argc, char** argv) {
    // Compilação de PLC (botão Compilar do editor IEC): processo curto, sem sessão IPC.
    if (argc == 3 && std::strcmp(argv[1], "--plc-compile") == 0) {
        return lasecsimul::plc::runPlcCompileCli(argv[2]);
    }
#ifndef _WIN32
    // Porta serial virtual: este processo e' o "cabo" entre o outro programa e a simulacao.
    if (argc == 3 && std::strcmp(argv[1], "--virtual-serial-port") == 0) {
        return lasecsimul::protocols::runVirtualSerialPort(argv[2]);
    }
#endif
#ifdef __linux__
    // Gateway da rede do LasecSimul no Linux (packaging/linux-network/lab-network.sh).
    if (argc == 4 && std::strcmp(argv[1], "--network-gateway") == 0) {
        return lasecsimul::network::runLabGateway(argv[2], static_cast<uint16_t>(std::atoi(argv[3])));
    }
#endif
#ifdef _WIN32
    const HighResolutionTimerScope highResolutionTimerScope;
#endif
    try {
        lasecsimul::app::CoreConfig cfg = lasecsimul::app::parseArgs(argc, argv);
        lasecsimul::app::CoreApplication app(std::move(cfg));
        return app.run();
    } catch (const std::exception& e) {
        std::fprintf(stderr, "[Core] erro fatal: %s\n", e.what());
        return 1;
    } catch (...) {
        std::fprintf(stderr, "[Core] erro fatal desconhecido\n");
        return 1;
    }
}
