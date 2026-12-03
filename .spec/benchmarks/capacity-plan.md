---
id: BENCH-001
kind: benchmark
status: active
dependsOn: [ARCH-001, ADR-0009]
supersedes: []
---

# Plano de benchmarks e capacidade

## Princípio

Não declarar “suporta N alunos/sessões” sem cenário, host, toolchain, perfil e percentis definidos. Build deve partir de checkout limpo.

## Tiers

### A — Core headless

- vazio, passivo, RC/RLC, digital e instrumentos;
- 1/2/N workers;
- muitos grupos pequenos e poucos grupos grandes;
- topologia estável versus mutações.

### B — IPC/Extension

- latência de controle sob telemetria saturada;
- JSON batelado versus binário;
- Webview aberta, oculta e fechada;
- volume e drops por stream.

### C — runtimes externos

- 1/N QEMUs e FPGAs;
- cache GHDL cold/hot/concorrente;
- Python batch, timeout e restart;
- RSS, processos, handles e cleanup.

### D — SharedHost

- 1, 5, 10, 20... sessões no mesmo host;
- startup simultâneo e escalonado;
- fair-share, p95/p99 de controle e taxa virtual;
- encerramento/restart e pressão de memória/disco.

### E — fidelidade/IPC causal

- fixed host wall-clock versus fixed guest workload;
- QEMU/Core request-completion e waits no caminho crítico;
- observer effect `OFF|COUNTERS|DETAILED`;
- backend fast/reference versus hardware/datasheet;
- lifecycle identity sob restart/relaunch/múltiplos runtimes;
- densidade 1/4/8/20 sessões antes de promover footprint/threads/wakeups novos.

O protocolo detalhado está em [BENCH-005](ipc-hardware-fidelity-and-causal-trace.md).

## Métricas

Throughput, latência p50/p95/p99, CPU por máquina e processo, RSS/commit, threads, processos, handles/FDs, context switches/wakeups quando disponíveis, bytes/requests IPC, queue depth/drops, eventos, settles, stamps, fatorações, erro numérico, virtual-time/host-time ratio e erro temporal contra hardware quando houver referência.

## Gates iniciais

- sessão vazia: zero worker adicional;
- fila: crescimento limitado sob consumidor lento;
- determinismo: hash/fixtures equivalentes em 1/2/N workers;
- regressão: mínimo de 10 amostras após warm-up e limiar definido por cenário;
- SharedHost: nenhuma sessão monopoliza todos os CPUs por decisão local;
- trace OFF: zero buffer/arquivo/thread/wake específico;
- causal trace: análise só é válida com zero drops e integridade comprovada.

## Baseline observado

O arquivo `baseline-2026-08-15.json` registra medições exploratórias dos binários Release existentes. Não é baseline oficial porque a árvore local não foi reconstruída do zero.

## Checkout limpo Windows x64 - 2026-12-03

Reexecução a partir de checkout limpo em Windows 11 com Visual Studio 2022 Build Tools 17.13.6, MSVC 19.43.34810, Windows SDK 10.0.22621, CMake 4.4.1 e configuração Release. O preset windows-msvc configurou com sucesso após atualizar seu gerador para Visual Studio 17 2022. A compilação Release completa terminou com código 0. Foram então construídos os plugins e adaptadores exigidos por alguns testes; o teste OpenETH usou o QEMU disponível na extensão VS Code e o firmware já compilado no workspace principal.

Resultado de ctest --test-dir C:/Temp/LasecSimul-clean-build-20261203 -C Release --output-on-failure: **100/100 executados passaram, 0 falharam, 52 foram ignorados** (152 cadastrados). Inclui 44 casos com QEMU externo e cinco com Python externo; OpenETH, UART para LasecPlot e stress/restart de sessão passaram após construir os artefatos de plugins. O teste de integração Python passou com timeout de passo de 10 s e janela de conclusão de 20 s; o limite de 1 s era menor que o cold start observado em Windows. Os testes específicos de watchdog continuam cobrindo timeouts curtos.

Os ignorados dependem de ferramentas/artefatos externos ainda não disponíveis ou de configuração de teste: PLC/GHDL, firmware ESP32 adicional, escala de produção vNext-B e casos de longa duração. Portanto, “100%” se aplica somente aos 100 testes executados; os 52 ignorados não foram validados. O teste OpenETH também não é hermético neste checkout: requer QEMU e firmware compilado distribuídos/configurados à parte. A configuração e a suíte completas foram executadas no diretório temporário, sem modificar os fontes do checkout principal além das duas alterações descritas em core/CMakePresets.json e core/test/core/python/PythonProgramSessionIntegrationTest.cpp.
