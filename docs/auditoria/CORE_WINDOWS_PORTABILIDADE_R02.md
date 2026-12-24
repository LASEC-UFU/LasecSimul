# Portabilidade do Core Windows — R02 parcial

Continuação: o [corpus de firmware e circuitos nas duas toolchains](CORPUS_WINDOWS_GCC_MSVC_R02.md) acrescenta 131 processos por compilador com os providers existentes e traces semânticos iguais. A campanha desta página permanece o marco anterior de compilação, contenção e IPC; nenhum dos dois marcos equivale a placa completa ou distribuição final.

A campanha AVR anterior registrou dois bloqueios reais na compilação completa GCC/Windows: `CrashGuard` usava `__try/__except` do MSVC e `PythonRuntime` tratava `std::thread::native_handle()` como `HANDLE`. Esta etapa corrige essas fronteiras e verifica o executável completo, sem retirar a contenção de plugins ou o encerramento do leitor de stderr.

A compilação ampliada revelou a mesma suposição de handle na espera da thread LQEMU e no cancelamento do leitor GHDL. `WindowsThreadHandle.hpp` conserva handles diretos quando o tipo é compatível e consulta `pthread_gethandle` quando a biblioteca usa winpthreads. É um handle emprestado, válido enquanto a thread continua joinable; o chamador não o fecha. A extensão é uma dependência do toolchain MinGW ensaiado, não uma API C++ universal. Sua [declaração no projeto winpthreads](https://github.com/mingw-w64/mingw-w64/blob/master/mingw-w64-libraries/winpthreads/include/pthread.h) e os hashes dos headers/runtime instalados ficam identificados na evidência.

A espera do LQEMU continua observando o término da thread nativa, inclusive destrutores TLS, antes de permitir unload. Não foi substituída por uma flag de retorno da função principal. O cancelamento GHDL continua sendo o mecanismo anterior, agora com consulta ao handle correto; esta etapa não demonstra recuperação de todo driver de pipe bloqueado.

Também foram declaradas explicitamente no CMake as bibliotecas Windows `ws2_32` e `winmm`, anteriormente solicitadas somente por pragmas MSVC em unidades que o GCC também compila. Inclusões diretas de `<cstring>` e `<cstdint>` corrigem dependências de headers transitivos em `QemuProcessManager` e `PauseExpression`.

## Contenção de plugins

O caminho MSVC conserva o SEH existente e a chamada template direta. MinGW-w64 GCC x64 usa uma função separada, não inline e sem clonagem, com o escopo `__try1/__except1` fornecido pelo header `excpt.h` instalado. O sistema faz o despacho e unwind pelo handler nativo `__C_specific_handler`. O escopo não contém objetos C++ com limpeza nem um segundo handler de linguagem.

Um thunk C++ trata exceções C++ antes que atravessem a ponte. O filtro SEH registra o código nativo na chamada corrente por thread; chamadas aninhadas restauram o destino anterior. Um indicador volatile distingue retorno normal do salto para o fim do escopo durante a contenção. Estouro de pilha segue a busca normal de handlers e não recebe promessa de recuperação. Outras combinações Windows sem MSVC SEH ou MinGW-w64 x64 são recusadas na compilação.

O filtro é marcado `used` e `externally_visible`, pois a referência pelos metadados assembler não participa do grafo de chamadas C++ do LTO. A primeira variante LTO detectou que o linker o descartava; a falha foi conservada. Barreiras de memória impedem que a publicação/restauração do contexto seja movida através dos pontos de entrada e recuperação do escopo. As três variantes precisam passar com a versão final.

Este continua sendo um mecanismo best-effort dentro do processo. Não é sandbox: corrupção silenciosa, falhas de outras threads, fast-fail e demais danos que não atravessam o escopo não são tornados seguros. Não se promete executar todos os destrutores de um plugin após falha nativa. A rota GCC acrescenta uma chamada indireta, sem construir `std::function` para lambdas diretas; não há medição de throughput nesta entrega.

Referências: [SEH por frame](https://learn.microsoft.com/en-us/windows/win32/debug/frame-based-exception-handling), [unwind x64](https://learn.microsoft.com/en-us/cpp/build/exception-handling-x64) e [handler C específico](https://learn.microsoft.com/en-us/windows/win32/devnotes/--c-specific-handler2). O macro usado vem do toolchain instalado, cujo hash integra a campanha; não se copia uma implementação externa para o Core.

## Leitor de stderr do Python

O leitor Windows deixa de solicitar bytes ainda ausentes no pipe. Como é o único leitor desse pipe anônimo em modo byte, consulta os bytes disponíveis e lê no máximo essa quantidade. Sem dados, aguarda 5 ms antes de consultar novamente. O encerramento sinaliza uma flag atômica e faz join antes de fechar os handles restantes; a própria thread fecha seu pipe.

Isso remove a suposição sobre o tipo de handle de `std::thread` e a janela entre cancelar uma operação e a thread iniciar outra leitura bloqueante. Não há chamada a `CancelSynchronousIo` ou conversão de `pthread_t` para handle. A consulta segue o contrato de [PeekNamedPipe](https://learn.microsoft.com/en-us/windows/win32/api/namedpipeapi/nf-namedpipeapi-peeknamedpipe). O handle não é compartilhado com outro leitor nem com I/O pendente; não se generaliza esta técnica para pipes síncronos arbitrariamente compartilhados.

O custo é consulta periódica enquanto stderr fica ocioso e até cerca de um período adicional de latência de leitura, sujeito ao escalonador do sistema. A mudança não altera timestamps do STEP_BATCH, relógio virtual ou pacing. Encerramento forçado ainda não é uma promessa de preservar todos os últimos bytes de log.

## Validação e limites

`test_windows_core_portability.py` compila o alvo oficial `lasecsimul-core` e os testes selecionados, com dois jobs e execução sequencial. Recebe `--compiler gcc|msvc`; saídas são novas e fontes capturados por hash. `--build-base` copia uma fase anterior, verifica seus objetos e conserva snapshots dos fontes alterados. Um novo cache é configurado na cópia. Os builds anteriores permanecem intactos.

O teste dedicado provoca acesso real a uma página `PAGE_NOACCESS`, overload com `std::function`, exceção C++ com destrutor, chamada aninhada, códigos de instrução ilegal/divisão, 128 falhas em duas threads e 4.097 chamadas normais. Um subprocesso sem guarda deve terminar com `0xC0000005`, demonstrando que a contenção não foi instalada globalmente. Os códigos de instrução ilegal e divisão são levantados por `RaiseException`, não por instruções físicas desses tipos.

Os processos de controle `--outside` são encerrados intencionalmente por acesso inválido depois de uma chamada normal à guarda. Seus caminhos de executável temporário e códigos de saída estão registrados nos comandos; eventuais registros de erro desses aplicativos no Windows fazem parte do ensaio. Os logs privados de diagnóstico do PC permanecem separados.

O teste anterior de proxies MCU deve continuar marcando o componente como Faulted. O teste Python cobre STEP_BATCH, isolamento, timeout, crash, restart, seleção de interpretador e oito épocas adicionais com 65.536 bytes em stderr seguidos de encerramento ocioso. Também se executam as regressões da fila do monitor e da drenagem transacional no Core.

O teste de lifecycle do QemuProcessManager conserva asserções também em Release. Seus fixtures DLL próprios verificam a espera por destrutores TLS, timeout/repetição de stop, quiescência e chamadas tardias. Não são o QEMU completo. O teste dedicado compara o ID do handle nativo com o ID observado na thread, exige timeout enquanto ela está viva e sinalização ao terminar. A ponte SEH também recebe variantes GCC sem otimização, Release e LTO, com warnings tratados como erros.

Um cliente Node independente do servidor de teste usa o protocolo público contra `lasecsimul-core.exe`: handshake, circuito real de 3,3 V, sete fatores configurados, 35.000 ns em passos explícitos e shutdown. Como usa avanço explícito, não mede pacing automático, 3x sustentado, firmware nativo ou throughput de IRQ.

Passaram as campanhas **GCC e MSVC**, cada uma com o executável oficial ligado, seis testes executados e um subprocesso de controle terminando com o código esperado. O inventário CTest reconheceu o novo teste como hermético. Passaram separadamente as três variantes GCC Debug/Release/LTO, cada uma também com o controle sem guarda, e os dois clientes IPC dos executáveis oficiais.

O GCC iniciou um build novo e prosseguiu em cópias das fases interrompidas: foram preservadas as falhas de `QemuProcessManager` e do header `PauseExpression`, além da fase funcional anterior ao ajuste LTO. A rodada final executou 13 passos Ninja. O MSVC copiou a referência aceita do monitor e executou 126 passos, reaproveitando objetos válidos. Não se apresentam essas cópias como dois builds limpos independentes. Os originais, objetos e fontes anteriores foram verificados por hash e ficaram intactos. Compilações com no máximo dois jobs; testes sequenciais. O logger privado do PC permaneceu ativo e não integra o pacote.

Evidências: [manifesto](execucao/r02-core-windows-portability/manifesto.json) e [pacote textual](execucao/r02-core-windows-portability/evidencia-texto.zip), **946 entradas**, SHA-256 `84e12ddd10bbc7ad0289eb3fc8d676f33c116e4dbe43647b8a0c084dcea79ba9`. Contém fontes próprios, comandos, hashes, resultados e snapshots das fases anteriores; exclui executáveis, DLLs, objetos, corpos dos SDKs/toolchains e logs privados do PC.

Esta campanha não reconstrói o provedor TCG, não prova checkout limpo em outra máquina e não encerra notices/licenças/CI. Também não repete o corpus completo ARM/AVR/Xtensa/SAM com o novo Core GCC. F411, Xtensa, AVR e SAM completos, desempenho IRQ100k, observação global, fidelidade e demais gates da auditoria continuam abertos. A meta integral permanece ativa.

## Reprodução

Com Eigen/nlohmann-json disponíveis nos diretórios indicados pelo runner, executar em pastas de saída novas:

```text
python engine/integration/qemu-static/test_windows_core_portability.py --compiler gcc --output <gcc>
python engine/integration/qemu-static/test_windows_core_portability.py --compiler msvc --output <msvc>
python engine/integration/qemu-static/test_windows_seh_optimizations.py --output <seh>
python engine/integration/qemu-static/test_windows_core_ipc.py --core-report <gcc>/report.json --output <ipc-gcc>
python engine/integration/qemu-static/test_windows_core_ipc.py --core-report <msvc>/report.json --output <ipc-msvc>
```

Para reutilizar uma fase, fornecer `--build-base <fase>` ao runner principal. `import_windows_core_baseline.py --manifest <manifesto-aceito> --output <referência-nova>` adapta o build MSVC aceito da campanha do monitor ao mesmo contrato de cópia; é uma importação de identidades, sem nova execução do compilador. Os comandos e limites da reutilização ficam publicados. O código-fonte anterior de cada diferença é conservado em snapshot.
