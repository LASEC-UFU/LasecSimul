# Atualizacao de status da auditoria — 01/01/2027

Este adendo atualiza somente os gates com evidencia posterior ao diagnostico de
22/12/2026 em [AUDITORIA_ARQUITETURAL_LQEMU.md](AUDITORIA_ARQUITETURAL_LQEMU.md).
Ele nao aprova a auditoria integral nem converte resultados experimentais em
suporte de produto.

## A01 — entrada Windows `wmain`

**Estado observado: corrigido no alvo MinGW verificado.** O CMake atual aplica
`-municode` a `cpu_checked_dll_client`, `cpu_service_dll_client` e
`cpu_checked_lifecycle_probe` quando `MINGW` esta ativo. Em 01/01/2027 foi
configurado um build novo, fora dos diretorios de build anteriores, com GCC
16.2.0 e Ninja, e o alvo `cpu_checked_dll_client` compilou e linkou:

```text
cmake -S engine -B %TEMP%\lqemu-a01-clean-20270101 -G Ninja
  -DCMAKE_C_COMPILER=C:/SourceCode/tools/msys64/ucrt64/bin/gcc.exe
cmake --build %TEMP%\lqemu-a01-clean-20270101
  --target cpu_checked_dll_client --parallel 2
```

Resultado: GCC/MinGW e MSVC configuraram e compilaram a Engine em diretorios
novos; cada build completou 224 acoes e cada CTest passou em 80/80.
`cpu_checked_dll_client.exe` foi criado sem referencia pendente a `WinMain`.
Os [manifestos GCC](execucao/r02-clean-engine-20270101/manifesto.json) e
[MSVC](execucao/r02-clean-msvc-engine-20270101/manifesto.json) e seus logs
normalizados vinculam commit, CMakeLists, toolchain, comandos e hashes. Isso
fecha a falha de entrada Unicode e confirma o build/CTest da Engine portatil
em ambas as toolchains, com warnings preservados. Ainda faltam o provedor
QEMU reconstruivel em checkout independente,
provisionamento sem scratchpad, cadeia integral de notices/fontes e pacote
distribuivel; portanto R02 e A05 continuam abertos.

## Estado das demais decisoes

### Verificacao global do Core e diagnostico ARM — 01/01/2027

Os testes `plc_session_integration` e `simulide_sources_meters` passaram no
build Release atual do Core. Eles cobrem os fatores fixos, Livre, alteracao
dinamica, pausas e preservacao dos timestamps para PLC e sinais/medidores.
Essa evidencia confirma somente esses consumidores; nao aprova ESP32, AVR,
SAM3X, FPGA, IRQ/DMA, audio/graficos nem a taxa atingida em cargas pesadas.

Na mesma verificacao, `mcu_scheduler_pacing_sync` passou. O teste com QEMU real
`mcu_scheduler_pacing_sync_real_qemu` tambem passou uma janela sustentada de
90 s: o maior intervalo observado sem progresso foi 85 ms, tanto para o MCU
quanto para `Scheduler::nowNs()`. `audio_out` passou depois de construir o alvo
Release que nao existia no diretorio. A primeira verificacao marcou a prova
FPGA real como skipped porque GHDL nao estava no `PATH`; o complemento abaixo
resolveu o ambiente local e repetiu esse teste com GHDL/VPI reais.
Esses resultados verificam sincronizacao/estabilidade e preservacao funcional,
nao demonstram throughput de 3,00x nem cobertura integral por plataforma.

### FPGA real e Scheduler global — complemento posterior

O GHDL estava instalado em `C:\SourceCode\tools\msys64\ucrt64\bin`; o CTest
somente nao herdava esse diretorio no `PATH`. Com o caminho incluido apenas no
processo de teste, `plc_session_integration` e `fpga_component_real_ghdl`
passaram juntos em modo verbose. A matriz inclui seis taxas fixas/Livre,
mudanca de taxa, pausa/retomada e comparacao exata de amostras. O fixture FPGA
usa GHDL/VPI reais e compara FPGA isolado e circuito FPGA↔PLC sob um Scheduler.
Log e hashes reproduziveis estao em
[evidencia R11 FPGA/PLC](execucao/r11-global-speed-mixed/README.md).

O teste composto FPGA+PLC+MCU passou a 1,00x ao reproduzir o transporte
`VNEXT_B` e os mesmos binários históricos; os repros anteriores sem essa
variável usavam o transporte legado e nao demonstravam regressao. A amostra,
os hashes e a limitacao de throughput (0,257x–0,274x atingido) estao em
[R11](execucao/r11-global-speed-mixed/README.md). Com consumer fence, a posicao
do guest fica 1 ns alem de 50 ms apos pausa; o build isolado `a2e4260` tambem
falhou a mesma assercao sem registrar o valor, enquanto o relatorio R09 marcou
50 ms exatos. Esse gate precisa de reproducao mais fiel. A matriz positiva
FPGA/PLC permanece valida; velocidade global sustentada continua sem aceite.

No provider ARM, `arm_runtime.c` e `arm_service.inc` agora reportam o objeto
`Error` detalhado quando a realizacao de um chip falha. Antes, ambos liberavam
o erro e deixavam disponivel apenas o status numerico, como o `-135` observado
na tentativa nativa. O provider ainda precisa ser recomposto com esses fontes
e a campanha nativa precisa ser repetida; a Engine/Core portable nao compila
esses arquivos e os testes acima nao validam essa mudanca.

- R00 tem o parecer independente em
  [REVISAO_INDEPENDENTE_R00.md](REVISAO_INDEPENDENTE_R00.md). Continuam abertas
  a consolidacao da lista finita de variantes/capacidades e a decisao final
  de lifecycle/escopo v1; o parecer nao encerra esses gates.
- R01 continua parcial: servico Core, sessoes e ensaios de instancias existem,
  mas restart/unload nativo e recuperacao geral de falha nao estao aprovados.
- R02 tem builds e clientes GCC/MSVC medidos em campanhas anteriores, e A01
  recebeu confirmacao isolada nova com GCC 16.2. Receita integral de checkout
  limpo, provisionamento independente e pacote distribuivel continuam abertos.
- A08 tem origem tecnica do recurso Windows demonstrada em perfis medidos,
  inclusive inventario posterior sem objeto sem origem. A cobertura por
  variante e a revisao/entrega integral dos notices continuam pendentes.
- R03 a R10 continuam parciais conforme a matriz por chip e os documentos de
  execucao. Nao inferir aceite de F411 completo, ESP32 completo, placas AVR,
  SAM3X, FPGA/CLP, fidelidade fisica ou velocidade global a partir de uma fatia.
- A02 a A07 permanecem gates abertos ate evidencia especifica provar cada
  criterio descrito na auditoria principal. A01 esta fechado somente no alvo
  MinGW testado; A08 esta parcialmente mitigado, nao fechado.

## Proxima sequencia de trabalho

1. Obter revisao independente R00 e registrar divergencias com evidencia.
2. Fechar R01 lifecycle/restart/falha parcial antes de ampliar claims de backend.
3. Fechar R02 com receita e dependencias reconstruiveis, todos os clientes,
   notices e ambiente limpo; A01 sozinho nao basta.
4. Avancar a fatia vertical F411 e consolidar contrato temporal compartilhado,
   mantendo gates distintos para LX6/LX7, AVR, SAM3X e extensoes FPGA/CLP.
5. Executar os gates de fidelidade, desempenho, soak, RSS e distribuicao da
   auditoria; publicar suporte por perfil e capacidade efetivamente testados.

## Guarda comum de callbacks AVR — campanha adicional

Em 01/01/2027, a campanha AVR checked confirmou uma lacuna no caminho de
execucao por etapas: `beginStep`, `finishStep` e `cancelStep` nao marcavam a
execucao nativa ativa. Agora os tres usam a mesma guarda RAII de `run`/`idle`,
impedindo reentrada em APIs da sessao durante callbacks nativos.

A campanha passou 112 casos do Scheduler (ATmega328P e ATmega32U4, GCC/MinGW
e MSVC, quatro modos e sete velocidades). Em 84 callbacks MMIO os testes
tentaram criar checkpoint, alterar IRQ e fechar a sessao; todas as operacoes
foram recusadas com `-EBUSY`. Os demais 28 casos exercitaram cancelamento antes
de callback. Tambem passaram 24 controles negativos; nao houve regressao ARM
do host. O perfil nao demonstra runtime completo de placa. Os detalhes e logs
estao em [EXCLUSAO_CONTINUA_GLOBAL.md](EXCLUSAO_CONTINUA_GLOBAL.md) e no
[manifesto da campanha](execucao/r07-avr-step-reentry-20270101/manifesto.json).

Este resultado generaliza uma garantia da fronteira Core compartilhada; nao
declara suporte integral para F411, ESP32 LX6/LX7, SAM3X8E, FPGA ou CLP. A
retirada de checkpoints experimentais da execucao de producao segue condicionada
a uma prova equivalente para IRQ, DMA, timers, MMIO, cancelamento e falhas em
cada perfil. A regra global de velocidade e timestamps esta registrada em
[EXCLUSAO_CONTINUA_GLOBAL.md](EXCLUSAO_CONTINUA_GLOBAL.md).

## R10 — frame ARM sob exclusão contínua

Uma nova campanha recompilou as quatro variantes do provedor ARM com uma
consulta de exclusão no início do frame. Com CPU dona executando e sem
checkpoint ativo, as consultas por palavra são omitidas; fora dessa condição,
as barreiras existentes permanecem. O Main foi recompilado serialmente e um
cliente novo foi ligado ao grafo atualizado. Passaram 49 janelas pareadas de
1 s virtual, 14 comparações completas e 48 processos do corpus. Mediana do
fixture combinado: 2,111233x; ganho incremental pareado da variante sem
consultas repetidas: 1,387%.

A alteração segue privada: `productionPromotion=false` e
`coreSchedulerIntegration=false`. Os negativos de MPU/dirty e alguns estados
de falha/frames ainda estão abertos. O resultado não substitui o gate de IRQ
100 kHz nem valida ESP32, AVR, SAM3X8E, FPGA ou CLP. Evidência: [manifesto v7](execucao/r10-frame-irq-v7/manifesto.json) e [pacote](execucao/r10-frame-irq-v7/evidencias.zip).


### Revalida??o pela receita atual (v8)

A campanha repetida a partir do preparador idempotente passou 49 janelas, 14 compara??es funcionais completas e 48 regress?es. A mediana do fixture combinado foi 1,955424x. O ganho pareado do guard sobre a variante anterior foi 0,848%, com dois pares negativos; a campanha v7 havia medido 2,111233x e 1,387%. Esse incremento ? pequeno e varia com o host.

A receita agora recomp?e quatro provedores, substitui o helper existente sem duplicar includes/exports e mant?m a barreira normal quando o predicado cont?nuo n?o vale. A promo??o segue bloqueada por MPU/dirty negativos, falhas de frame e aus?ncia de integra??o ao Scheduler de produto. Evid?ncia atual: [manifesto v8](execucao/r10-frame-irq-v8/manifesto.json) e [pacote](execucao/r10-frame-irq-v8/evidencias.zip).

## Guarda contínua comum — correção de ordem de acesso

O limite compartilhado `CheckedCpuSession` foi ajustado para validar a thread proprietária antes de ler o estado não atômico de execução ativa. `close()` de uma thread externa agora retorna `-EPERM` sem observar esse estado; as entradas de checkpoint usam o gate comum owner-then-active. O caminho checked normal continua sem criar/recuperar checkpoint. Isso vale para quem usa o adaptador compartilhado e não habilita o executor ARM experimental nem declara suporte de F411, ESP32, SAM3X, FPGA ou CLP.

Validação desta alteração: `cmake --build core/build --target checked_cpu_scheduler_test --config Debug --parallel 2` passou. O teste executado com o provider ARM da campanha MMIO possuído e descritor STM32F411 verificou reentrada no callback (`-EBUSY`), close externo (`-EPERM`) e o trace esperado. `npm run build:core` configurou o projeto e compilou a biblioteca, mas o build amplo foi interrompido ao começar a compilar dezenas de executáveis não relacionados. Falta a matriz de reentrada/falha por backend e uma prova com ThreadSanitizer antes de ampliar o aceite.


## Guarda compartilhada: evidencia AVR, ARM e Xtensa

A ordem de validacao da sessao foi corrigida no adaptador comum: a thread
proprietaria e verificada antes de ler o estado nao atomico de execucao ativa.
No callback MMIO F411, reentrada da thread dona retorna `-EBUSY`, fechamento
por thread externa retorna `-EPERM`, e o trace temporal esperado permanece.
A matriz SAM3X ampliou a mesma evidencia para 48 processos aprovados: GCC/MinGW
e MSVC; 4, 12 e 84 MHz; ELF e BIN; sessoes exclusiva e de servico; owner na
thread principal e em worker. Foram concluidas 96 epocas de firmware. Cada
callback confirmou `callbackReentryBlocked=1` e `foreignCloseBlocked=1`.

Em Xtensa, o firmware executou um load/store real na palavra remapeada como
MMIO. Os callbacks verificaram reentrada `cycles()` recusada com `-EBUSY` e
fechamento por thread externa recusado com `-EPERM`. Passaram 16 sessoes em
LX6/ESP32 e LX7/ESP32-S3, entradas ELF pares/impares, GCC/MinGW e MSVC, owner
main/worker. O loader atual passou 87 casos e quatro planos nativos.

Evidencia: [manifesto SAM3X](execucao/r10-sam3x-global-guard/manifesto.json),
[pacote SAM3X](execucao/r10-sam3x-global-guard/evidencias.zip),
[manifesto Xtensa](execucao/r10-xtensa-global-guard/manifesto.json) e
[pacote Xtensa](execucao/r10-xtensa-global-guard/evidencias.zip). Junto da
campanha AVR ja registrada, isso amplia prova da guarda compartilhada em AVR,
ARM e Xtensa; nao fecha placa/perifericos completos, FPGA/CLP nem throughput.
A meta global de velocidade permanece aberta; a matriz exata de plataformas e
os gates da auditoria principal continuam sendo a fonte de aceite.


## Estado de integracao do executor continuo (2027-01-01)

A revisao do codigo atual separa tres coisas que nao devem ser tratadas como
uma promocao unica:

- `SimulationSession` instala o callback de publicacao de janelas, e
  `McuComponentChecked` publica readiness para entradas, perifericos e memoria
  gerenciada quando as condicoes locais permitem. A interface compartilhada
  agora exige prazo estrito para `AcceptedInputs`; o STM32 encaminha o prazo
  limitado dos perifericos sob a guarda que revoga antes de mutacao. O alvo
  `checked_peripheral_inputs_test` foi registrado no CMake, compilou em MSVC e
  passou 30 casos raw com a janela `AcceptedInputs` coberta quando limpa e
  revogada antes de mutacao. O modo runtime nativo recebe `-135` de
  `CheckedCpuSession::start()` antes de mapear RAM/reset com o DLL disponivel.
  Evidencia e comando em
  [aceite estrito STM32 R11](ACEITE_ENTRADA_ESTAVEL_STM32_R11.md).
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

Houve uma mudanca funcional localizada no contrato de estabilidade. As campanhas
de callback guard F411/SAM3X/Xtensa e a campanha AVR provam exclusao na fronteira checked; nao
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

## A/B de batching VNEXT_B e matriz global (2027-01-01)

O runner oficial MCU/PLC/FPGA passou 14 casos no limiar default de 10 us e os
mesmos 14 com 20 ms, cobrindo clocks legacy/rational, fatores fixos, Livre e
troca dinamica. Os oito samples funcionais passaram em todos os casos. Com
fontes, firmware e binarios de entrada iguais, a media de throughput foi
0,500642x no default e 0,500541x em 20 ms; o resultado por caso foi misto e
incluiu regressao de 9,554%. O limiar de 20 ms nao foi promovido. O log por
execucao, timestamps/valores e hashes estao em
[A/B do batching](execucao/r11-global-speed-mixed/batching-ab.json).

Esse resultado usa a carga oficial com firmware em `WFI` e nao deve ser
misturado com os 0,257x–0,274x do fixture `spin` da matriz R11 anterior. Ambos
continuam abaixo de tempo real e nao aprovam 3x. O proximo alvo e reduzir o
custo estrutural do handoff e do solver no Core compartilhado, preservando
efeitos/entradas causais e medindo cada plataforma; ainda nao ha consumidor
global para execucao futura sem checkpoint.
