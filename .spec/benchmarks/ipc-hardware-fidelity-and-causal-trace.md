---
id: BENCH-005
kind: benchmark
status: active
dependsOn: [BENCH-001, ADR-0009, ARCH-003, ARCH-004, ARCH-007, ARCH-009]
supersedes: []
---

# IPC, fidelidade ao hardware e trace causal

## Objetivo

Separar atraso físico/guest-legitimate de overhead exclusivamente host-side/IPC e validar que fast paths preservam o comportamento correspondente ao hardware real sem degradar densidade SharedHost.

## Provenance obrigatória

Cada run registra:

- `session_execution_id`, runtime instance e launch generation;
- Core/runtime/firmware hashes e caminhos efetivamente carregados;
- ABI/protocolo/trace format;
- host, CPU, RAM, SO, toolchain e comando;
- modo `OFF|COUNTERS|DETAILED`.

Baseline e builds instrumentados permanecem identidades históricas separadas.

## Teste A — fixed host wall-clock

Mesma duração de host, após separar `BOOT`, `WARMUP` e `STEADY_STATE`.

Mede:

- virtual time por host second / MCU rate;
- frames por host second;
- UART por host second;
- CPU, waits, eventos, solver calls;
- throughput IPC.

Diferença de bytes/eventos entre modos não é chamada de perda se cada run executou quantidade diferente de trabalho guest.

## Teste B — fixed guest workload

Cada modo completa exatamente o mesmo trabalho, preferindo:

- `N` frames completos após `STEADY_STATE`; ou
- mesmo intervalo de tempo virtual pós-warmup.

Compara wall-clock, CPU e observer effect de `OFF`, `COUNTERS` e `DETAILED`.

UART é validada pelo mesmo trabalho guest: contagem esperada, conteúdo byte-perfect, ordem, duplicação, ausência e timestamps virtuais.

## Teste C — real-hardware fidelity

Executa quando possível o mesmo firmware em ESP32/periférico físico e captura sinais com logic analyzer. Fixtures podem usar GPIO de marcação para delimitar chamadas como `display.display()`, registrando explicitamente observer effect da fixture.

Fontes são rotuladas:

```text
MEASURED_HARDWARE
MEASURED_SIMULATOR
DERIVED_FROM_DATASHEET
```

Para I2C/SSD1306 compara quando observável:

- clock efetivo e limites START/STOP;
- bytes e ACK/NACK;
- GDDRAM/estado final e updates parciais;
- duração da transação/frame;
- comportamento FIFO/refill/IRQ/timer guest-visible;
- cadência UART concorrente.

Pixels acesos/bytes não-zero são somente health checks.

## Trace causal

DETAILED usa records fixos/bounded e buffers separados por processo. O parser rejeita:

- records descartados;
- órfãos/duplicatas;
- dependências inválidas;
- colisões de identidade;
- ordering causal impossível;
- merge de schema/provenance/execução incompatível.

Primeira cadeia I2C:

```text
T0 QemuI2cRequestReady
T1 QemuI2cRequestPublished
T2 CoreI2cEnter
T3 CoreI2cHandled
T4 CoreI2cCompletionPublished
T5 QemuI2cCompletionObserved
```

Os pontos QEMU precisam cobrir cada transporte aprovado. O registro atual do fork foi observado no
caminho legacy `i2cBurstTransfer`; VNEXT_B usa `vnext_b_i2c_submit` e
`vnext_check_i2c_responses`, então esses pontos também devem emitir T0/T1/T5 com a identidade
`{session_execution_id, runtime_instance_id, launch_generation, lane, request_sequence}`. No Core,
o ID causal combina lane e sequência para impedir colisões entre contadores por-lane. O fixture
VNEXT_B não fecha integridade causal enquanto a versão QEMU efetivamente carregada não emitir e
validar as três fases externas.

Distribuições mínimas:

```text
T0->T1
T1->T2
T2->T3
T3->T4
T4->T5
T0->T5
```

com min, mediana, p95, p99 e máximo. Períodos sobrepostos não são somados; a análise reconstrói dependências e caminho crítico.

Cada intervalo é classificado, quando houver evidência, como:

```text
PHYSICAL/GUEST-LEGITIMATE
HOST COMPUTE
IPC OVERHEAD
OS SCHEDULING
INTENTIONAL PACING
MODEL ERROR
UNKNOWN
```

## Observer effect

`OFF`, `COUNTERS` e `DETAILED` são repetidos em ordem alternada. DETAILED pode ter overhead mensurável e ainda servir à causalidade, mas benchmark final de performance usa OFF/COUNTERS conforme custo medido.

Implementação atual do Core: `OFF` não aloca records nem abre arquivo; `COUNTERS` mantém somente
contagens bounded de `I2cEnter`/`I2cHandled`, sem records detalhados ou arquivo; `DETAILED` usa
buffer binário pré-alocado por processo, bounded a 1.000.000 records. A capacidade detalhada pode
ser reduzida por `LASECSIMUL_CAUSAL_TRACE_CAPACITY`; valores fora do intervalo usam o default.
O teste `causal_trace_off|counters|detailed` cobre esses contratos. `written`, `dropped` e
`highWatermark` descrevem somente records detalhados e permanecem zero em `OFF` e `COUNTERS`;
as contagens por evento continuam disponíveis em todos os modos, exceto `OFF`. O validador
`scripts/validate-causal-trace.mjs` rejeita drops, fases faltantes/duplicadas e inversões QPC entre
processos. A nova matriz pós-correção está em `docs/42-causal-trace-microbenchmark-2026-12-03.md`,
com dados por execução em `docs/experiments/causal-trace-i2c-matrix-2026-12-03.json`.

`getPerformanceMetrics` também expõe o snapshot local do recorder: modo, capacidade, records escritos/
descartados, high-watermark e contagens `I2cEnter`/`I2cHandled`. Use os deltas entre o início e o fim
da janela medida para provar que o fixture exercitou o caminho observado; contagem zero não valida
overhead de registro por evento.

O microbenchmark exploratório do fixture LED está em `docs/42-causal-trace-microbenchmark-2026-12-03.md`; isoladamente ele não fecha o gate por não produzir I2C e ter somente duas repetições por modo. A matriz I2C posterior mede CPU, memória e processos, mas BENCH-005 continua aberto até satisfazer também a validação byte-exata de UART/plot, a integridade do trace causal detalhado e os gates de fidelidade/capacidade que se aplicarem.

Reporte record size, capacidade, bytes alocados/commitados e high-watermark. Capacidade experimental grande não vira default SharedHost automaticamente.

## SharedHost density

Uma otimização candidata que altera recursos por sessão é medida em:

```text
1
4
8
20 sessões
```

quando aplicável ao gate de capacidade.

Registrar:

- CPU total e por processo;
- RSS/commit;
- threads/processos/handles;
- context switches e wakeups quando disponíveis;
- IPC rate;
- idle/paused CPU;
- frame timing;
- UART correctness;
- virtual-time fidelity.

Não é necessário executar 20 sessões a cada instrumentação provisória; é obrigatório antes de promover nova arquitetura/footprint como default SharedHost.

## Aceitação

- hardware é a referência final quando disponível;
- fast/reference não podem concordar entre si e divergir silenciosamente do hardware;
- mesmo guest workload permite quantificar observer effect;
- trace causal usado como evidência possui zero drops e integridade válida;
- QPC/wall-clock não altera semântica virtual;
- nenhuma otimização é aceita apenas por reduzir wall-clock se acelerar além do comportamento físico correto;
- nenhuma otimização vira default SharedHost se multiplicar recursos por sessão sem benchmark favorável.

Work in progress: `devices/qemu-esp32/patches/0030-vnext-b-i2c-causal-trace.patch` implements T0/T1/T5 on VNEXT_B using the Core lane+sequence key and a lock around shared QEMU trace writes. The 0011–0030 patch chain applies on the documented 7ead728 base. Still required: compile and install the patched QEMU, run `guest_causal_i2c`, then validate the combined trace for complete transactions, no duplicate phases, no clock-order violations, and zero drops. The current bundled binary does not include 0030.
Reteste em 2026-12-03: o `mcu_i2c_slave` havia sido pulado sem a variável de firmware. Com o `merged.bin` recém-compilado e as DLLs bundled no `PATH`, o modo padrão reproduz resets TG1WDT nos dois guests sem saída da aplicação. Escala WDT 100 elimina os resets mas não faz o firmware progredir; `LEGACY` em janela de 30 s também não mostra os marcadores de setup. O watchdog não é a causa primária provada. O teste expõe timeout diagnóstico `LASECSIMUL_TEST_I2C_SLAVE_TIMEOUT_SECONDS` e override comparativo `LASECSIMUL_TEST_MCU_TRANSPORT`; a causa do silêncio após o boot ROM segue pendente.

Confirmação adicional em 2026-12-03: executei novamente `mcu_i2c_slave` com caminho absoluto para o firmware recém-compilado `vnext_prototype/guest_i2c_slave/.pio/build/esp32dev/merged.bin` (SHA-256 `BCB08011BD0B7F8B0C919F271E9A239F692E2A727145236369EB80354BF483B8`), `VNEXT_B`, escala WDT 100 e timeout de 30 s. O teste falhou em 32,8 s; ambos os guests emitiram apenas o log da ROM, sem `I2CDBG setup-enter` nem saída funcional. O binário usado contém as strings dos marcadores, ao contrário de uma cópia antiga em `%TEMP%`; portanto esta execução elimina a hipótese de a falha observada decorrer somente da cópia temporária desatualizada. A causa permanece aberta entre boot/execução da aplicação e entrega/captura da UART; o teste ainda não prova qual dos dois caminhos falha.
