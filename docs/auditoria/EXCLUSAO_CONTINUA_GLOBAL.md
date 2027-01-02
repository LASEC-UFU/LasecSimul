# Exclusion guard shared across CPU paths

## Scope and intent

Performance and execution-safety changes are to be generalized at the shared
Core boundary wherever the same contract applies. The target is all checked CPU
sessions, then each platform adapter and device family that can use that
boundary: Black Pill F411, ESP32 LX6/LX7, AVR, SAM3X8E, FPGA and PLC, with the
same virtual-time contract for audio, graphics and other scheduled outputs.
This is a work direction, not a claim that all these backends are already
implemented or validated.

At speed factor `x`, one real second advances `x` virtual seconds. Configured
device frequencies remain unchanged. IRQ, DMA, MMIO, audio and graphics events
must retain their virtual timestamps and ordering while the Core processes the
same interval in less wall-clock time. A free/max mode may use available host
capacity, but it must preserve this event contract and report when the host
cannot sustain the requested rate.

## Implemented shared guard

`CheckedCpuSession` marks native execution as active around `beginStep`,
`finishStep` and `cancelStep`, matching the protection already applied to
`run`/`idle`. Calls that re-enter guarded session APIs from a native callback
are refused with `-EBUSY`. This closes a gap where AVR scheduler execution ran
through the step API and could otherwise permit callback re-entry.

The guard is owned by the shared `CheckedCpuSession` boundary, so checked
providers using that boundary inherit it; it is not an AVR- or ARM-specific
optimization. The active-run flag is inspected only after the owner-thread
check. A foreign `close()` is therefore refused with `-EPERM` before it reads
owner-only run state, and checkpoint entry points use the same owner-then-active
gate. This avoids an unsynchronized read of the non-atomic run flag and gives
callback exclusion one ordering rule across APIs.

The Core scheduler fixture now checks the foreign-close case from a live MMIO
callback. It verifies same-thread re-entry returns `-EBUSY`, foreign-thread
close returns `-EPERM`, and the accepted write/read/IRQ timestamps remain
unchanged. This exercises the shared wrapper against one ARM provider; it is
not yet a matrix for every provider or a thread-sanitizer proof.

Normal checked execution does not create or resolve a checkpoint. Checkpoint
capabilities remain optional experimental APIs for explicit experiments; they
are not part of the production continuous run path. Removing those capabilities
or promoting checkpoint-free batching globally still requires lifecycle,
MMIO, IRQ, timer, DMA and failure evidence for every backend. The shared guard
does not prove that arbitrary future work can run ahead safely.

The AVR callback regression now attempts checkpoint creation, IRQ mutation and
session close from an MMIO read callback. The three operations must all return
`-EBUSY`; the normal read/write/IRQ/cancel result and event timestamps must
still match their expected values.

## Shared cycle receipt on exclusive sessions

`CheckedCpuSession` now accumulates the exact cycle deltas returned by successful
`run`, `idle` and planned-step completions. On an exclusive session, the first
absolute cycle query seeds the receipt; later `cycles()` reads return the
accumulated value without dispatching a second call into the native owner after
each one-instruction run. Reset, load, checkpoint/restore, overflow and native
errors invalidate the receipt, so the next read falls back to the provider.
The checked multi-core service deliberately keeps querying its coherent
provider sample because a peer can advance shared native time.

The MSVC host target rebuilt and the full checked session fixture passed at
16 MHz, at a fractional 12 MHz origin, and with its invalid-width negative
control. The test checks exact MMIO timestamps and lifecycle while Scheduler
accounting reads the cycle counter after each completion. These results verify
the common exclusive-session contract; they do not measure IRQ100k throughput.
The current two-core service fixture now drains the owner-task closure before
checking leases. That lease assertion passes, but the next launch after the
intentionally refused partial open is refused because the service is terminal.
The same result occurs with the current ARM DLL. Service sessions bypass this
receipt, so this is an open service lifecycle gate, not a cycle-cache pass or
regression. Evidence and logs are in
[`execucao/r10-cycle-receipt-cache/`](execucao/r10-cycle-receipt-cache/).

Evidence from 2027-01-01 is in
[`execucao/r07-avr-step-reentry-20270101/manifesto.json`](execucao/r07-avr-step-reentry-20270101/manifesto.json)
and [`execucao/r07-avr-step-reentry-20270101/evidencias.zip`](execucao/r07-avr-step-reentry-20270101/evidencias.zip).
The campaign passed 112 scheduler cases: two AVR models, GCC/MinGW and MSVC,
four modes (`rc`, `odd`, `irq`, `cancel`) and seven rate settings. Re-entry was
exercised and rejected in all 84 non-cancel cases. The full loader campaign
also reported 24 passing negative controls and no ARM host regressions. GCC's
existing build tree was reused; MSVC rebuilt in the campaign output. The report
does not claim board-runtime support.

An ARM-specific continuation was rebuilt against the current Core object graph.
It checks continuous owner execution and absence of an active checkpoint once
at frame entry; if either condition fails, the normal per-word checkpoint
barrier remains. The recipe-driven comparison passed 49 one-second virtual
windows, 14 full state/trace comparisons and 48 live-corpus processes. Its
combined ARM fixture median was 1.955424x; this guard contributed 0.848%
paired over the previous variant, with two negative pairs. The [v8 manifest](execucao/r10-frame-irq-v8/manifesto.json) records
`coreSchedulerIntegration=false`, `productionPromotion=false`, and untested MPU
and code-dirty negatives. The measurement supports this ARM optimization only;
it does not establish a cross-platform speedup.

## Owner-thread ordering and ARM callback matrix (2027-01-01)

The shared adapter now checks owner-thread identity before reading the
non-atomic active-run state. During a live native MMIO callback, the F411
scheduler fixture proves same-thread `close()` returns `-EBUSY`, foreign-thread
`close()` returns `-EPERM`, and the expected write/input/read/IRQ trace is
preserved. The SAM3X session campaign repeats callback reentry and foreign
close checks in 48 processes: GCC/MinGW and MSVC, 4/12/84 MHz, ELF and BIN,
exclusive and service sessions, and main/worker ownership. All 48 passed; the
96 service firmware epochs completed, and each callback reported
`callbackReentryBlocked=1 foreignCloseBlocked=1`.

See [`r10-sam3x-global-guard/manifesto.json`](execucao/r10-sam3x-global-guard/manifesto.json)
and its [`evidencias.zip`](execucao/r10-sam3x-global-guard/evidencias.zip).
This is cross-session evidence for the common checked Core boundary on two ARM
providers. SAM3X is another Cortex-M backend, not a new ISA. The result does
not establish throughput, complete SAM3X/Arduino Due acceptance, or callback
coverage for Xtensa, AVR, FPGA, PLC, DMA and every device family. The global
speed target and checkpoint retirement gates remain open.

## Xtensa LX6/LX7 callback matrix (2027-01-01)

The checked Xtensa session fixture now maps the firmware signature word as
real MMIO. Its guest load and store enter the provider host callbacks. Each
callback verifies same-thread `cycles()` reentry is refused with `-EBUSY`
without changing the output buffer, and foreign-thread `close()` is refused
with `-EPERM`. The original value, store result, watchpoint, instruction
count, clock, storage lease and teardown assertions remain active.

The rebuilt native provider passed 16 session processes: LX6/ESP32 and
LX7/ESP32-S3, even and odd ELF entry, GCC/MinGW and MSVC, and owner on the main
thread or a worker. The cold loader separately passed 87 cases with four native
plans. See [`r10-xtensa-global-guard/manifesto.json`](execucao/r10-xtensa-global-guard/manifesto.json)
and [`evidencias.zip`](execucao/r10-xtensa-global-guard/evidencias.zip).
Seven changed native units were rebuilt against current source hashes in an
isolated provider copy; the previous provider and archived evidence were left
untouched.

Together, the shared guard now has callback evidence in AVR, F411/SAM3X ARM,
and Xtensa LX6/LX7. These are checked session paths, not full board acceptance.
They do not prove throughput or coverage of every Xtensa peripheral, DMA,
FPGA, PLC, audio or graphics. The global speed and full audit gates remain open.

## Globalization gates

1. Keep callback exclusion and terminal-session rules in the shared Core
   adapter, not as AVR-specific behavior. Apply the guard to every API capable
   of entering native code or mutating session state, including future DMA and
   peripheral callback paths.
2. For each ISA/backend, prove that callbacks cannot recursively run, close,
   reset, change IRQ state, checkpoint or release mapped storage while the
   native executor is active. Test valid and refused paths on GCC and MSVC
   where supported.
3. Retire checkpoint/rollback APIs from experimental status only after
   every MMIO, IRQ, timer, DMA and failure path has a continuous exclusion
   contract with safe cancellation and cleanup. The ARM frame experiment proves
   one owner-run/no-checkpoint interval; it does not retire the experimental
   checkpoint capability for the product or other architectures. Until then,
   keep the normal checked path checkpoint-free and experiments behind their
   capability gate.
4. Put speed selection and wall/virtual clock mapping in the shared scheduler
   contract. Keep hardware frequency parameters at their configured values;
   scale elapsed virtual time and batch work without changing event order.
5. Measure each target separately. A shared abstraction is not evidence of
   functional fidelity, speed-up, complete board support, or licensing/build
   readiness for F411, LX6/LX7, AVR, SAM3X8E, FPGA or PLC.

The next architecture work should look for multiplicative gains across layers:
reduce per-instruction Core/native crossings, combine event/IRQ queries, batch
MMIO and scheduler handoffs where semantics permit, and remove repeated
checkpoint/copy work from the steady-state path only after the guards above
make it unnecessary. Preserve the exact virtual event trace as the acceptance
oracle. Benchmark throughput and wall time separately from correctness.


## Estado de integracao do executor continuo (2027-01-01)

A revisao do codigo atual separa tres coisas que nao devem ser tratadas como
uma promocao unica:

- `SimulationSession` instala o callback de publicacao de janelas, e
  `McuComponentChecked` publica readiness para entradas, perifericos e memoria
  gerenciada quando as condicoes locais permitem.
- `Scheduler::guardSpeculation` chama a publicacao e permite consultar o
  `InputDomain`, mas os call sites de `guardSpeculation`/`speculationPoll` no
  produto ainda nao compoem uma execucao futura de MCU. Os usos encontrados
  estao em fixtures e probes de teste.
- `CheckedCpuScheduler::step` continua limitando o caminho `Continuous` a uma
  unidade por chamada. Os callbacks de IO ainda exigem que o evento esteja no
  instante Core aceito. Portanto, o guard comum validado em AVR/ARM/Xtensa nao
  promoveu o executor de bloco ao Scheduler normal e nao mudou o throughput.

Esta e uma lacuna concreta da integracao global. A proxima promocao requer
compor um owner de execucao futura com as leases reais de entrada/memoria,
hand-off antes de MMIO/IRQ/DMA/observadores e resolucao de falhas/retomada sem
usar checkpoint como trabalho de cada bloco normal. Deve manter fallback por
unidade quando algum produtor/observador nao concede uma janela. A regra vale
para a Engine comum e cada backend que se ligue ao Core; FPGA/CLP e o solver
continuam com contratos proprios, embora compartilhem o relogio Core.

Nao houve mudanca funcional nesta anotacao. As campanhas de callback guard
F411/SAM3X/Xtensa e a campanha AVR provam exclusao na fronteira checked; nao
provam execucao futura, promocao sem checkpoint, cobertura integral de
perifericos ou velocidade de 3x. Evidencia de codigo: [SimulationSession](../../core/src/session/SimulationSession.cpp),
[McuComponentChecked](../../core/src/mcu/lqemu/McuComponentChecked.cpp),
[Scheduler](../../core/src/simulation/Scheduler.cpp) e
[CheckedCpuScheduler](../../core/src/mcu/lqemu/CheckedCpuScheduler.cpp).


## Gate de tempo aceito para qualquer lote futuro

A API atual `Scheduler::commitSpeculationAt` rejeita `acceptedNs != m_nowNs` e
explicita que nunca avanca o tempo aceito. Portanto, uma janela fechada de
`InputDomain` e uma execucao nativa concluida nao bastam para promover o bloco:
o commit atual so valida estado no instante Core existente. Em paralelo, os
passos aceitos da simulacao podem atualizar fios/pinos, FPGA, CLP e sinais antes
do proximo evento discreto; esses passos e seus consumidores precisam entrar no
contrato de janela temporal comum.

O proximo contrato precisa admitir um intervalo futuro somente quando o Core
puder processar ou provar inalterado cada participante nesse intervalo, com a
fila de eventos e empates preservados. IRQ/MMIO/DMA/entradas devem interromper
ou encerrar o lote no ciclo exato, e o handoff tem de ocorrer antes de qualquer
mutacao externa. Sem essa primitiva de tempo aceito, aumentar `maximumCycles`
ou trocar o modo continuo por discreto nao e uma otimizacao global correta.

## Revalidacao da barreira comum (2027-01-01)

Na arvore atual, os alvos `accepted_step_participant_test`,
`plc_session_integration_test` e `fpga_component_real_ghdl_test` foram
reconstruidos em Release; `ctest` passou 3/3, incluindo a integracao PLC e a
fixture GHDL real. Isso revalida o contrato comum de preparo/coleta/publicacao
ja adotado por FPGA e PLC. Nao e uma nova prova de throughput nem de execucao
continua sem checkpoint: MCU ainda nao participa da barreira, e as plataformas
de audio/graficos nao foram exercitadas por esta rodada. O proximo trabalho
continua sendo implementar uma fronteira temporal futura comum que inclua
produtores, eventos quiet, DMA/MMIO e efeitos staged, preservando o caminho
por unidade quando algum participante nao concede uma janela segura.
