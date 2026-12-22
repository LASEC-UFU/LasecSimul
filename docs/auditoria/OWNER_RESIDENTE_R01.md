# Stop/Start com owner residente — R01/R10 parcial

O serviço compartilhado pode atravessar o Stop/Start da `SimulationSession` sem perder a thread dona do runtime nativo. Stop retira os bindings, invalida callbacks e zera o relógio local; Start abre outra execução com identidade nova. O shutdown final fecha o serviço no owner e depois faz join da thread. O plano de um ou dois cores permanece fixo durante a vida do serviço.

Isso resolve a limitação de reinício da execução descrita no marco de [integração ao circuito](CIRCUITO_SERVICO_R01.md). Não recria um runtime depois do shutdown terminal, não descarrega a DLL e não reinicializa flags globais. A Session fica terminal depois de `shutdown()`.

## Contrato e implementação

O Scheduler distingue execução lógica de existência física do worker: `isRunning()` fica falso durante a parada residente, enquanto `hasOwnerWorker()` continua verdadeiro. O worker aceita tarefas do owner e comandos para editar o circuito; não executa solver, eventos, callbacks de descanso ou serviço de artefatos enquanto estacionado. Eventos antigos são retirados pelo reset. Uma solicitação explícita de passo é encaminhada ao mesmo owner, preservando a possibilidade já existente de stepping síncrono.

O Stop primeiro pausa o worker para poder interromper um solve não convergente. A retirada de firmware acontece numa tarefa do owner fora do mutex do Scheduler, antes do reset das filas. A finalização dos outros domínios continua sendo realizada pela Session. As notificações e callbacks são desligados antes da destruição dos membros; o destrutor da aplicação finaliza a Session enquanto o servidor IPC ainda existe.

Start reaproveita o worker e executa o hook de início no owner antes de liberar a execução. O reset também invalida a âncora de pacing anterior: voltar o relógio local a zero não pode produzir um atraso calculado com a origem da execução passada. Falha de Start injetada no teste deixa o owner estacionado.

O relógio nativo e sua fase racional continuam entre épocas. A origem visível da nova execução do Core é zero; isso não representa um power cycle físico do chip. O teste de 12 MHz calcula a fase acumulada independentemente e exige as bordas correspondentes em cada reinício. Clock dinâmico no serviço compartilhado permanece recusado.

Os controles de lifecycle são serializados externamente, como o despacho IPC atual. Este marco não oferece Start/Stop/shutdown concorrentes arbitrários nem transforma o Scheduler público numa proteção contra chamadas diretas que destruam o worker com um serviço vivo.

## Validação

O runner `test_resident_owner_session.py` congela fontes e entradas e compila o Core em diretório novo com MSVC. O provedor nativo permanece o do marco de idle, SHA256 `6c903428379f715d40c7b3c20a4b14263379f11f0543167611398ff2e5505200`, sem reutilização de um Core compilado anteriormente.

Passaram 12 casos de coortes anteriores e 12 casos novos de Stop/Start: 16/12 MHz × fatores 1/1,5/2/2,5/3/Livre. Cada caso executa duas MCUs ligadas eletricamente e três rodadas. A matriz verifica owner estável, nova identidade por execução, gerações crescentes, origem local zero, recusa de carga durante Stop, edição do circuito parado, retirada de memórias e shutdown com join. Passaram também seis regressões da carga exclusiva, recusa do clock sem capacidade racional e dez suítes selecionadas do Core, incluindo Session, fila de comandos, biblioteca, Python e CLP.

O teste focado `SchedulerOwnerRetentionTest` e a suíte anterior do Scheduler passaram tanto com GCC quanto com MSVC. Exercitam eventos mantidos durante a parada, exclusão de eventos antigos, comandos no owner, falha de Start, passo explícito e interrupção de solve não convergente. Isso não declara suporte GCC ao aplicativo Windows completo.

A campanha `test_resident_owner_soak.py` passou em 1.000 execuções por combinação: **12.000 execuções e 24.000 bindings válidos**. O aquecimento é de 100 ciclos, com amostragem de memória a cada 100. O maior crescimento observado após aquecimento foi **660 KiB**, abaixo do limite diagnóstico de 8 MiB fixado antes da execução. Os seis processos de teste são independentes e seus tempos não são benchmark de vazão. Um ensaio sequencial anterior foi interrompido para reduzir o tempo da campanha; suas medições parciais não entram no aceite.

Dois controles adicionais, nos mesmos clocks, passaram em oito Stops com bindings ativos, recuperação de Start recusado e dois encerramentos de bindings ativos pelo destrutor. Conferem leases retirados e os recibos de join do RCU/liberação do cache nativo. Esse executável suplementar recompila seu próprio fonte e liga os 80 objetos exatos do grafo Core aceito; não declara outra reconstrução integral do Core ou do provedor. A primeira tentativa de link não incluiu a importação de `FreeSid`; o runner passou a recuperar a lista efetiva de bibliotecas do grafo Ninja, e o link completo passou em diretório novo.

Também passaram **67 regressões HAL F411/F401**, incluindo SysTick/GPIO, TIM2/USART2/DMA1 direto/FIFO, stop, guards e capacidades recusadas. Os seis executáveis foram recompilados contra o mesmo grafo Core, com os objetos comuns conferidos antes/depois. Os traces completos selecionados de RAM, bordas, acessos de IP, IRQ, invalidação e clock coincidem com os marcos anteriores; as entradas binárias e logs de referência têm hashes preservados. Não se trata de novo aceite físico ou benchmark.

Evidência textual, comandos, snapshots e hashes: [manifesto](execucao/r01-resident-owner/manifesto.json) e [ZIP](execucao/r01-resident-owner/evidence.zip). O contador `coreSmoke.rollbackBindings` conserva o escopo das 12 coortes da campanha anterior; `totalSmokeRollbackBindings=48` inclui também os 12 casos curtos de Stop/Start. Os números não incluem as repetições adicionais da campanha de 1.000 ciclos.

## Ganho, custo e limites

O ganho é permitir Stop/Start no mesmo processo e no mesmo serviço, em vez de tornar o serviço terminal a cada Stop. Manter o owner conserva seu TLS/RCU e evita tentar mover a posse nativa para uma thread nova.

O custo é manter thread, serviço e cache JIT durante o período parado. A rodada curta observou aproximadamente 1,1 GB de memória privada e 25 MB de working set por processo: memória privada, reserva virtual e páginas residentes são medidas diferentes. O cache executável configurado registra 1 GiB no fechamento. Esta mudança não reduz esse tamanho nem comprova que todo esse commit é necessário; dimensionamento e perfil de memória continuam pendentes.

R01 ainda precisa de tratamento e recuperação de falhas nativas por fase, seleção na interface, corpus e contratos de reset/clock mais amplos. R10 exige também firmware ativo prolongado, outros chips, debug e distribuição. As repetições desta campanha não fecham R10 nem aprovam gráficos, áudio, FPGA ou CLP acelerados. Não houve novo benchmark da regressão IRQ a 100 kHz, e a auditoria completa permanece aberta.
