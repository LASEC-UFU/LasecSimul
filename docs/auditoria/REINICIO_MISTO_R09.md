# Reinício do relógio e do circuito misto — R01/R04/R09

O serviço checked executou três épocas consecutivas do mesmo circuito F411 + FPGA/GHDL + CLP, nos seis fatores solicitados e na troca de velocidade. Passaram sete cenários, 21 épocas, 168 amostras e 42 retenções do consumidor. As oito amostras de cada época são iguais entre reinícios e fatores. A auditoria integral continua ativa.

## Defeito corrigido

`Scheduler::reset()` elimina a fila e incrementa sua geração. O componente `Clock` conservava `m_toggleScheduled=true`, embora seu callback tivesse sido eliminado. Um novo stamp deixava de agendar a próxima borda. O plano do circuito também pode sobreviver ao Stop, sem uma mudança de topologia que force outro stamp.

O Clock agora associa seu agendamento à geração da fila. Quando identifica um reset, permite um novo agendamento. `SimulationSession::beginExecutionIfNeeded()` chama o hook do Clock para marcar o componente como dirty na nova execução, inclusive com plano reutilizado. O estado elétrico, a frequência e a condição ligado/desligado são preservados. Start repetido durante a mesma execução mantém a borda que já estava agendada.

O teste anterior à correção compilou com MSVC e foi rejeitado pela asserção de um evento pendente após reset. O mesmo contrato passou depois da correção em GCC e MSVC: 20 resets por compilador, borda em 500.000 ns, ausência de duplicação e manutenção do relógio desligado. O teste usa o Scheduler real; sua matriz de teste apenas recebe os stamps. Uma tentativa inicial com callback de settle que não limpava o dirty set foi descartada como erro do próprio harness; a reprodução aceita usa o callback corrigido e timeout explícito.

Um segundo cliente usa `SimulationSession`, plano e solução elétrica reais. Passaram 20 execuções sem editar componentes ou fios. A identidade do plano permaneceu igual; os IDs de execução mudaram. Em cada época, a tensão manteve o nível anterior até 499.999 ns, alternou em 500.000 ns e foi preservada no Stop. Esse teste cobre o caminho com plano reutilizado, que o recarregamento de CLP do corpus misto não comprovaria sozinho.

## Contrato ensaiado no circuito misto

O circuito e os oito pontos de observação são os de [MISTO_CHECKED_R09.md](MISTO_CHECKED_R09.md). O novo parâmetro `--cycles 3` executa três épocas no mesmo processo, na mesma sessão e na mesma thread proprietária do serviço de um core. A campanha usa 1x, 1,5x, 2x, 2,5x, 3x, Livre e troca durante a execução.

Entre épocas, o teste chama `stopSimulation()`, recarrega explicitamente o artefato CLP, reinicia o FPGA pela API existente e carrega uma nova imagem checked. Verifica:

- tempo virtual zero, fila vazia e FPGA parado após Stop;
- liberação do lease de RAM da imagem anterior;
- nova geração de lançamento e novo ID de execução;
- preservação da thread proprietária antes/depois do Stop;
- timestamps, contador FPGA, scan/saída CLP, eco MCU e reconhecimento FPGA iguais nas três épocas;
- retenções em 50/250 ms, comandos durante a retenção, pausa/Resume e parada em 805.000.001 ns em cada época.

Os recibos `CHECKED_MIXED_RESTART` registram os 21 ciclos concluídos. O Stop fica no nível baixo do clock de 10 Hz deste fixture; o teste separado da sessão alterna o nível preservado entre épocas. O controle negativo remove a escrita PC13 do firmware privado e é rejeitado pela asserção de reconhecimento. O original permanece intacto.

O reinício de FPGA/CLP aqui é explícito. A campanha não implementa retomada automática de todos os backends pelo botão Start. O encerramento final usa `SimulationSession::shutdown()` para fechar o serviço na thread proprietária antes de encerrá-la.

A regressão final com uma época passou nos dois modos, exclusivo e serviço: 14 cenários, 112 amostras iguais, 28 retenções e dois controles negativos. A campanha de três épocas tem seu próprio controle negativo. Cada uma das duas campanhas também passou na regressão sem MCU, com 112 amostras, sete traces FPGA e sete FPGA/CLP no respectivo cliente novo.

## Composição e evidências

As mudanças de produção exigiram um Core novo, compilado em pasta privada com até dois jobs. A campanha completa passou: 60 épocas GPIO AVR, 256 épocas Timer0 positivas mais oito controles de falha/recusa, 60 épocas C de relógio, 60 de lógica, 32 IPC, 56 de captura temporal e 12 casos F411. O encoder IPC passou em seus 1.029 casos. Os providers AVR e ARM de referência foram preservados por hash.

Os clientes da sessão e do circuito misto reutilizam os 80 objetos comuns desse Core novo. O circuito misto usa o provider nativo aceito de SHA-256 `92959c25b003717e4045d48776643eb1431f0914b748240cd055ba93c92f7b87`, também preservado. GHDL, VPI e worker CLP são os artefatos anteriores identificados por hash. Nenhum build aceito foi recompilado.

A regressão adicional expôs uma leitura concorrente no próprio teste: após validar as oito amostras em serviço/2,5x, a leitura final do contador recebeu `simulacao ocupada; telemetria adiada`. A API pública usa try-lock e pode adiar telemetria mesmo com a worker pausada. O cliente passou a fazer essa leitura na thread proprietária, mantendo as asserções de contador e a coleta anterior. O log recusado e o fonte correspondente são preservados como preflight. Essa correção posterior muda somente `FpgaComponentRealGhdlTest.cpp`; o runner misto declara seus hashes anterior/atual em `coreTestOnlySourceDelta` e verifica os demais inputs do Core. A sessão sem alterações foi validada antes dessa diferença exclusiva do teste; sua reprodução estrita exige os inputs do manifesto correspondentes.

Os relatórios, comandos, fontes relevantes, controles e logs ficam em [r09-reinicio-misto](execucao/r09-reinicio-misto/). Os hashes da publicação distinguem bytes originais e texto normalizado para LF. O pacote conserva somente texto; os diagnósticos privados do PC e os binários ficam fora dele.

Os 390 logs publicados incluem a reprodução anterior esperada e a tentativa recusada de telemetria, identificadas separadamente das campanhas finais aprovadas.

Reprodução:

```text
python engine/integration/qemu-static/test_clock_restart.py --output <pasta-nova>
python engine/integration/qemu-static/test_clock_session_restart.py --core-manifest <report-Core-novo> --output <pasta-nova>
python engine/integration/qemu-static/test_checked_three_engine_speed.py --core-manifest <report-Core-novo> --native-manifest <report-build-nativo> --worker <plc_worker_driver_hello.exe> --cycles 3 --output <pasta-nova>
```

`--before` no teste focado exige o Clock anterior e aceita somente a falha esperada. Os snapshots dessa reprodução estão no pacote de evidências. Os manifests e seus artefatos locais continuam necessários; a distribuição reconstruível a partir de checkout limpo permanece no gate R02.

## Limites

São execuções finitas com um MCU, origem zero e observações discretas. Os fatores são pedidos de pacing. Faltam soak misto, múltiplos MCUs, áudio no circuito misto, consumidor gráfico completo, desempenho sustentado, bancada e os demais gates de ISA/periféricos/hardware/distribuição. A regressão IRQ100k permanece aberta. Esta etapa corrige o reinício do Clock e amplia a evidência de ciclo de vida; não certifica 3x sustentado ou toda a funcionalidade global de velocidade.
