# R13 - barreira global de publicacao de passos aceitos

## Mudanca

O contrato `AcceptedStepParticipant` do Core agora executa tres fases para o
mesmo intervalo virtual: solicita trabalho a todos os participantes, recolhe
as respostas de todos e so depois publica as respostas staged. A rotina comum
`executeAcceptedStepParticipants()` tambem chama `cancelAcceptedStep()` em
todos os participantes quando request ou coleta falha; erros sao propagados ao
Scheduler. Isso evita que a resposta de uma FPGA seja aplicada antes que os
outros participantes tenham terminado a coleta daquela borda aceita.

`FpgaComponent` agora mantem `outputChanges` staged entre coleta e publicacao.
Se a rodada GHDL tiver de ser cancelada depois de iniciada, o backend e
encerrado como Faulted porque seu relogio interno nao oferece rollback seguro.
`advanceLockstep()` continua como wrapper sincrono das tres fases.

A abstracao vive no Core compartilhado e pode ser adotada por outros
backends. Nesta alteracao, o consumidor migrado e FPGA/GHDL. MCU ainda nao
participa desta barreira; PLC usa seu protocolo de duas fases em scans
agendados; audio/graficos ainda precisam de integracao e evidencia propria.
Nao ha alegacao de ganho de throughput nesta mudanca.

## Verificacao

- Build MSVC Release: `accepted_step_participant_test` e
  `fpga_component_real_ghdl_test`.
- `ctest --test-dir build/global-position -C Release -R
  '^accepted_step_participant$' --output-on-failure`: passou. O teste verifica
  que ambos os participantes coletam antes da primeira publicacao e que uma
  falha de coleta cancela todos sem publicar.
- `fpga_component_real_ghdl_test.exe` executado com GHDL em
  `C:/SourceCode/tools/msys64/ucrt64/bin`: passou os casos combinacional,
  sequencial, fatores fixos, Livre, troca dinamica, pausa e mistura FPGA+PLC.

## Limite atual

A fase `publishAcceptedStep()` ainda e sequencial. O contrato organiza a
publicacao depois da coleta global, mas nao cria rollback transacional entre
publicacoes ja realizadas se uma implementacao de `publishAcceptedStep()`
lançar excecao. Implementacoes devem manter publicacao curta e sem falha; uma
futura evolucao pode trocar o commit por handles preparados/finalizacao
no-fail. A fronteira de reserva/estabilidade, o executor MCU em lote sem
checkpoint e os gates globais de DMA/MMIO/cancelamento continuam abertos.
