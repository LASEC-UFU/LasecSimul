# AVR no host e Scheduler do Core — R07 parcial

Atualização posterior: [confirmação explícita de IRQ concluída](AVR_CONFIRMACAO_IRQ_R07.md) acrescenta metadados opcionais por token e entrega ao Board no instante aceito. É pré-requisito para periféricos como Timer0; não implementa esses periféricos nem altera os ABIs anteriores.

Atualização posterior: o [perfil GPIO no McuComponent/circuito](AVR_GPIO_CORE_R07.md) já exercita o caminho elétrico de laboratório e Stop/Start no Core MSVC. Esta etapa de Scheduler é histórica; o aceite de placas e do produto continua aberto.

O Core agora seleciona `avr-experimental` para os dois modelos finitos, carrega a capacidade opcional de planejamento e executa instruções multiciclo no Scheduler real. Esta etapa liga `CheckedCpuSession` e `CheckedCpuScheduler` ao provider; ainda não registra um `McuComponent` AVR nem certifica Uno/Leonardo.

## Por que foi necessário planejar a conclusão

O modo contínuo anterior concede um ciclo de cada vez, apropriado ao perfil ARM contado por instrução ensaiado. Uma instrução AVR de dois a quatro ciclos retornaria sem avanço indefinidamente. Aumentar o grant para executá-la antes de seus inputs elétricos estarem aceitos poderia amostrar o passado ou admitir retroativamente uma IRQ nova.

A capacidade adicional [`cpu_step.h`](../../../engine/cpu/include/lqemu/cpu_step.h) conserva a tabela checked v2. `begin` decodifica o custo, congela o estado da instrução e a decisão de admissão IRQ, sem executar, cobrar ciclos, modificar backing ou chamar I/O. O Core agenda a conclusão na borda racional correspondente, deixando solver e eventos externos avançarem nesse intervalo. `finish` executa a instrução uma vez, após a aceitação das entradas desse instante; o acesso externo conserva seu timestamp de último ciclo. Cada conclusão devolve o controle ao host antes da próxima preparação.

O provider mantém apenas um plano por handle. Tokens são monotônicos através dos resets; tokens errados/repetidos são recusados. Durante o plano, getters/debug de leitura podem observar o último estado concluído; run, reset, escrita de registradores/backing e edição de breakpoints são recusados. IRQs atualizam os níveis externos para a próxima admissão, sem substituir uma instrução ou retirar uma entrada IRQ já reservada. Cancelar/fechar antes da conclusão descarta o plano sem executar I/O ou inventar ciclos. O cliente conserva Flash/SRAM estáveis durante o plano: DMA e arbitragem de memória no meio de uma instrução continuam fora deste modelo.

O helper de custo do intérprete tornou-se consulta pura e é compartilhado com a execução, mantendo os testes independentes de ciclos do corpus. Não se executa uma cópia especulativa da instrução para descobrir seu custo. A precisão anunciada permanece `cycles_per_instruction_exact=false`: são conclusões atômicas de instrução/entrada IRQ, não certificação física dos barramentos/periféricos do chip.

## Host, lifecycle e compatibilidade

`CheckedCpuSession` seleciona os nomes de engine por modelo finito. AVR requer a nova capacidade para entrar neste host; uma DLL AVR anterior, sem planejamento, é recusada em vez de cair no grant de um ciclo. As funções opcionais de clock/idle permanecem ausentes no provider AVR. A capacidade de planejamento pode faltar no ARM, que mantém a rota anterior.

Após `close` bem-sucedido, o host libera os leases e sua referência à DLL AVR. Falhas de bootstrap também têm caminho de fechamento; falha de unload conserva o módulo para retry/quarentena. O tratamento ARM continua deliberadamente retendo seu módulo, pois os roots nativos não foram declarados removidos por este trabalho. A aposentadoria AVR não é prova de unload do QEMU ARM/Xtensa.

## Testes executados

O runner ampliado recompila fontes reais de Session/Service/Scheduler do Core em diretório isolado, além dos clientes e da DLL AVR. Usa o Scheduler e o modelo de capacitor/solver do produto; não substitui o algoritmo de escalonamento por mock.

```powershell
python engine/integration/qemu-static/test_avr_loader.py --output <novo-diretorio> --avr-checked --arm-provider <dll-arm-existente>
python engine/integration/qemu-static/test_avr_experiment.py --output <outro-diretorio-novo>
```

GCC e MSVC passaram em **63/63 testes** com AVR ligado. As quatro adições exercitam a capacidade nova nos dois modelos, por link estático e DLL: pureza de begin, inputs I/O alterados entre begin/finish, congelamento de IRQ, cancelamento, tokens, recusas de mutação e ausência do módulo após unload.

O cliente `CheckedAvrSchedulerTest.cpp` passou em **112 execuções**: dois compiladores, dois modelos, quatro cenários e sete modos de velocidade (1/1,5/2/2,5/3/Livre, mais troca em execução). Um circuito RC é integrado com o capacitor do produto, conferido por recorrência independente e com um passo realmente rejeitado/rollback antes da primeira borda CPU. O board de ensaio devolve um byte calculado da tensão RC; isso é um teste de fronteira temporal, não um modelo ADC ou um adaptador GPIO elétrico de placa.

| Cenário | Resultado exigido |
|---|---|
| LDS/STS de dois ciclos | leitura somente aos 125 ns; escrita aos 250 ns; quatro ciclos/duas instruções |
| NOP inicial e fase de 62,5 ns | leitura aos 188 ns; escrita aos 313 ns, aplicando ceil ao relógio do Core; cinco ciclos/três instruções |
| IRQ chega aos 60 ns durante LDS | LDS conclui aos 125 ns; entrada IRQ já admitida conclui aos 375 ns mesmo após a retirada do nível aos 200 ns; seis ciclos/uma instrução, SP só muda na conclusão |
| Cancelamento aos 60 ns | nenhum acesso I/O, ciclo ou instrução publicados; leases liberados e módulo ausente após fechamento |

O teste exige que a leitura ocorra no instante aceito/publicado do solver, que sua consequência seja assentada antes da escrita e que não haja efeitos de um passo rejeitado. São microtraces: não medem capacidade sustentada de 1x..3x/Livre, desempenho host ou todos os consumidores gráficos.

Foram repetidas **38.912 execuções CRT** e **152 GPIO** pelo carregador real e pela API, além dos 42 casos AVR/41 ARM do loader por compilador. Quatorze controles negativos de ABI/provider foram compilados e rejeitados por comportamento, incluindo execução indevida em begin e admissão IRQ recalculada na conclusão. A campanha separada do intérprete repetiu o corpus C/CRT/GPIO, testes portáteis **55/55** em ambos os compiladores e **dezesseis controles negativos**. O controle de custo de branch agora usa custo tomado incorreto de três ciclos, mantendo uma variante compilável com warnings como erros após a extração do helper.

Também passaram **42 regressões ARM** com o host novo: cliente Session/Scheduler normal, exceção de callback e RC contínuo; seis fatores no clock racional e 1x no modo legado, em ambos os compiladores. Usam a DLL ARM previamente aceita, SHA-256 `38b1f70ed7f02cf2f94425bf1268f4b7c8bd1d06ce3948e24f3cdff41f422f27`, sem reconstruí-la ou promover esse ensaio a validação de toda placa/serviço ARM.

[Manifesto Core/Scheduler](execucao/r07-avr-planned/manifesto.json) e [regressão ISA](execucao/r07-avr-planned-isa/manifesto.json) preservam comandos, hashes e logs. Binários, ELFs e runtime de terceiros ficam fora do pacote público. Os fontes novos preparados para commit foram comparados aos bytes usados nas campanhas. Os caches Eigen/json e toolchains instalados continuam pré-requisitos; R02 não está concluída.

## Próximas fronteiras de R07

Faltam adaptador `IMcuAdapter`/`McuComponent`, pinos e solver elétrico de placa, fontes/controladores IRQ e os demais periféricos, fluxo de projeto/UI, firmware Arduino real, variantes finitas e comparação independente/TCG para decidir o backend. Também faltam corpus misto, pausa/reinício e consumidores do produto com esta nova rota AVR, desempenho/soak e aceites completos. Os demais alvos, áudio, IRQ100k e distribuição da auditoria inteira continuam abertos.
