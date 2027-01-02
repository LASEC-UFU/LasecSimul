# R14 - adocao PLC da barreira compartilhada do Core

## Mudanca

O lote de scans PLC agora usa `executeAcceptedStepParticipants()` do Core para
solicitar todos os scans, coletar todos os resultados e marcar o lote pronto
para publicacao depois da coleta. A aplicacao das saidas eletricas e dos sinais
continua no `SimulationSession`, depois que a barreira termina. Assim, PLC e
FPGA compartilham a ordem request/coleta/publicacao do Core.

O start de workers continua em fase previa para que todos estejam prontos antes
de qualquer request. Falha PLC tratada como `PlcRuntimeError` segue isolada por
instancia, preservando a politica existente; falha inesperada que escape de
request/coleta chama cancel em todos os participantes e encerra workers com
scan em voo.

## Verificacao

- Build MSVC Release de `plc_session_integration_test`,
  `fpga_component_real_ghdl_test` e `accepted_step_participant_test`.
- CTest `plc_session_integration`: passou.
- CTest `accepted_step_participant`: passou, cobrindo ordem de fases e cancelamento.
- `fpga_component_real_ghdl_test.exe` com GHDL real: passou. A matriz integrada
  exercita FPGA+PLC nos fatores fixos, Livre e troca dinamica e confere timestamps,
  valores, pausa e retomada.

## Limite

A mudanca reduz duplicacao de protocolo e padroniza a barreira; nao mede ganho de
throughput. A publicacao PLC dos sinais segue depois da marcacao staged no
lote. MCU ainda nao pode entrar nesta barreira como executor em lote porque
MMIO, entradas analogicas e observadores dependem do estado aceito do Scheduler.
Audio, graficos, DMA e demais consumidores seguem pendentes de integracao e
aceite por plataforma.
