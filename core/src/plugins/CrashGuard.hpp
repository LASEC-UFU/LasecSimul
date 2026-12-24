#pragma once

#include <cstdio>
#include <functional>
#include <string>
#include <utility>
#include <type_traits>
#include <memory>

#if defined(_WIN32)
// NOMINMAX: sem isto, windows.h define macros `max`/`min` que quebram TODA chamada `std::max`/
// `std::min` em qualquer tradução unit que inclua este header (transitivamente, via
// QemuModuleProxy.hpp -- ex: SimulationSession.cpp usa std::max extensivamente). Antes deste
// header incluir <windows.h> diretamente, `CrashGuard.cpp` já incluía sem NOMINMAX, mas isolado
// (nada ali chama std::max/min); mover a inclusão pro .hpp (pra viabilizar o template abaixo)
// tornou a poluição de macro visível em qualquer lugar que inclua este header.
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <csetjmp>
#endif

namespace lasecsimul::plugins {

#if defined(_WIN32) && !defined(_MSC_VER)
namespace detail {
// A separate Win64 frame supplies SEH without placing handwritten handler
// metadata inside a C++ function that also needs an exception personality.
bool callWindowsSeh(void (*invoke)(void*), void* context, unsigned long* code);
}
#endif

/**
 * Contencao de falha best-effort para chamadas a plugins nativos sem sandbox.
 * No Windows, SEH captura falhas de acesso a memoria e o simulador continua com o componente marcado
 * faulted. No POSIX (desde 2026-12-12, paridade com o Windows) o sinal SINCRONO da falha (SIGSEGV, SIGBUS,
 * SIGFPE, SIGILL) volta por siglongjmp ao ponto de entrada do plugin, com a mesma garantia do SEH: o que o
 * plugin estava fazendo fica pela metade (destrutores dele nao rodam) e ele nao e' mais chamado. Um sinal
 * fora de uma chamada de plugin segue o caminho normal e derruba o processo. Estouro de pilha nao e' contido.
 */
#if !defined(_WIN32)
namespace detail {
/** Ponto de retorno da chamada de plugin em andamento nesta thread (encadeado: plugin -> host -> plugin). */
struct CrashFrame {
    sigjmp_buf env;
    CrashFrame* previous;
    CrashFrame() noexcept;
    ~CrashFrame();
    CrashFrame(const CrashFrame&) = delete;
    CrashFrame& operator=(const CrashFrame&) = delete;
};
void reportCrash(const std::string& typeId, int signal) noexcept; // signal 0: excecao C++
} // namespace detail
#endif

class CrashGuard {
public:
    /** Retorna false se a chamada falhou e foi contida; true se completou normalmente.
     * Overload NÃO-template histórico (implementado em CrashGuard.cpp) -- mantido só pra quem já
     * tem um `std::function<void()>` construído em mãos; todo call site que passa uma lambda
     * direto (o caso comum, ex: QemuModuleProxy/NativeDeviceProxy) prefere o template abaixo via
     * resolução de sobrecarga (correspondência exata > conversão definida pelo usuário pra
     * `std::function`), então não precisou mudar nenhum call site pra ganhar a otimização. */
    static bool call(const std::string& typeId, const std::function<void()>& fn);

    /** Bug real de desempenho encontrado 2026-07-19 perfilando um circuito com MCU ativo:
     * `QemuModuleProxy` chama isto uma ou duas vezes por pino a CADA `stamp()` (centenas de
     * milhares de vezes por segundo numa simulação MCU-driven) -- construir um `std::function<void()>`
     * a cada chamada, mesmo sem alocar no heap (o buffer pequeno do MSVC cabe uma lambda com
     * poucas capturas por referência), ainda tem custo real de apagamento de tipo (vtable de
     * type-erasure, cópia pro buffer, destrutor via ponteiro de função) que a suíte não conseguia
     * enxergar por não perfilar contra QEMU real. Medido: ~3,7µs por chamada, dominando 95% do
     * custo de `stamp()` do MCU. Um template permite inline completo através da fronteira, zero
     * apagamento de tipo -- mesma proteção SEH, só sem a indireção. */
    template <class Fn>
    static bool call(const std::string& typeId, Fn&& fn) {
#if defined(_WIN32) && defined(_MSC_VER)
        __try {
            std::forward<Fn>(fn)();
            return true;
        } __except (EXCEPTION_EXECUTE_HANDLER) {
            std::fprintf(stderr, "[CrashGuard] plugin '%s' raised SEH 0x%08lX — marcando faulted\n",
                         typeId.c_str(), static_cast<unsigned long>(GetExceptionCode()));
            return false;
        }
#elif defined(_WIN32)
        struct Context { std::remove_reference_t<Fn>* fn; bool cppFailed; } context{std::addressof(fn),false};
        unsigned long code=0;
        const bool completed=detail::callWindowsSeh([](void* opaque) {
            auto& call=*static_cast<Context*>(opaque);
            // C++ exceptions are handled in the C++ frame; the SEH bridge
            // does not mix a language personality with its native scope table.
            try { std::forward<Fn>(*call.fn)(); } catch (...) { call.cppFailed=true; }
        },&context,&code);
        if(!completed || context.cppFailed) {
            std::fprintf(stderr,"[CrashGuard] plugin '%s' faulted (SEH 0x%08lX, C++ %u)\n",
                         typeId.c_str(),code,unsigned(context.cppFailed));
            return false;
        }
        return true;
#else
        detail::CrashFrame frame;
        // Sem salvar a mascara de sinais (o tratador nao bloqueia nenhum): custa poucos ns por chamada.
        if (const int signal = sigsetjmp(frame.env, 0)) {
            detail::reportCrash(typeId, signal);
            return false;
        }
        try {
            std::forward<Fn>(fn)();
        } catch (...) { // o SEH do Windows tambem contem a excecao C++ que escapa do plugin
            detail::reportCrash(typeId, 0);
            return false;
        }
        return true;
#endif
    }
};

} // namespace lasecsimul::plugins
