# R16 - preparacao global antes da publicacao

Data: 2027-01-01  
Escopo: contrato Core `AcceptedStepParticipant`, FPGA/GHDL e scans PLC; MSVC
Release, `build/global-position`.

## Alteracao

A barreira comum agora percorre request, coleta, preparacao e publicacao. Uma
falha em qualquer request, coleta ou preparacao cancela todos os participantes
antes de publicar qualquer resultado. A ultima fase e `noexcept`; um adaptador
precisa conter uma falha local em seu estado de erro.

FPGA/GHDL verifica na preparacao que cada mudanca staged corresponde a uma
saida conhecida e reserva a entrada no dirty-set do Core. A publicacao aplica
somente as mudancas ja validadas; se ainda ocorrer falha, encerra o backend como
Faulted, pois GHDL nao suporta rollback do tempo aceito. O wrapper sincrono
`advanceLockstep()` tambem executa a nova fase.

PLC participa das quatro fases do mesmo contrato. A fase de preparacao agora
valida todos os destinos externos e converte previamente os valores de saida
BOOL/REAL ligados ao Signal Engine e prepara as saidas eletricas. O lote
reserva espaco no dirty-set antes da publicacao. Os valores de sinal e as
saidas eletricas sao aplicados pelo proprio participante dentro da fase global
de publicacao. MCU, DMA e graficos nao foram adicionados a esta barreira.

## Verificacao

Build MSVC Release:

```text
cmake --build build/global-position --config Release --target
  accepted_step_participant_test plc_session_integration_test
  fpga_component_real_ghdl_test -j 8
```

CTest com GHDL real no PATH:

```text
ctest --test-dir build/global-position -C Release -R
  '^(accepted_step_participant|plc_session_integration|fpga_component_real_ghdl)$'
  --output-on-failure
100% tests passed, 0 tests failed out of 3
```

O teste hermetico verifica que todos coletam e preparam antes da primeira
publicacao. Uma falha injetada na preparacao cancela todos sem publicar. O
teste PLC passou, e o fixture real GHDL passou casos combinacionais,
sequenciais, fatores fixos, Livre, troca dinamica, pausa e mistura FPGA+PLC.

## Limite

A fase final impede excecao de escapar de um adaptador, mas nao oferece
rollback entre efeitos ja aplicados se um adaptador encontrar falha inesperada
dentro do metodo `noexcept`. Os valores PLC ligados ao Signal Engine passam
por preflight e sao aplicados dentro da barreira. Nao foi medido ganho de
throughput e isto nao fecha o gate de exclusao continua global.
