#pragma once

#include <chrono>
#include <cstddef>
#include <span>
#include <string>

namespace lasecsimul::mcu::qemu {

/**
 * Campainha entre threads e entre processos (Core <-> QEMU), por nível: continua tocada até quem
 * espera por ela limpar. Limpe ANTES de olhar o trabalho: um toque durante o trabalho acorda a
 * próxima espera em vez de se perder.
 *
 * Windows: Event de reset manual, com nome quando o QEMU precisa abri-lo.
 * Linux: eventfd, que o QEMU herda (`QemuLaunchSpec::inheritedDescriptors`) -- sem nome, nada fica
 * para trás se um dos lados for morto.
 */
#ifdef _WIN32
using HostEvent = void*; // HANDLE, sem trazer windows.h para quem só guarda a campainha
inline constexpr HostEvent kNoHostEvent = nullptr;
#else
using HostEvent = int;
inline constexpr HostEvent kNoHostEvent = -1;
#endif

/** `windowsName` é ignorado no Linux. Devolve `kNoHostEvent` se o sistema recusar, ou se o nome já existir: um Event
 * com esse nome é de outro processo, e tocá-lo misturaria as duas partidas. */
HostEvent createHostEvent(const std::string& windowsName = {}) noexcept;
void closeHostEvent(HostEvent& event) noexcept;
bool signalHostEvent(HostEvent event) noexcept;
bool clearHostEvent(HostEvent event) noexcept;

struct HostWaitResult {
    enum class Status { Signaled, Timeout, Failed } status = Status::Failed;
    /** A primeira campainha tocada, na ordem recebida. Só vale com `Signaled`. */
    size_t index = 0;
};

inline constexpr std::chrono::milliseconds kWaitForever{-1};
/** Teto de campainhas por espera (`MAXIMUM_WAIT_OBJECTS` no Windows). */
inline constexpr size_t kMaxHostWaitEvents = 64;

/** Não limpa a campainha: quem chama decide quando. */
HostWaitResult waitHostEvents(std::span<const HostEvent> events, std::chrono::milliseconds timeout) noexcept;

/** Motivo da última falha das funções acima nesta thread (GetLastError/errno), para o log. */
unsigned long lastHostEventError() noexcept;

} // namespace lasecsimul::mcu::qemu
