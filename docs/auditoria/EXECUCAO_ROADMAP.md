# Execução da proposta auditada

Circuito R07: [GPIO AVR em McuComponent/Session](AVR_GPIO_CORE_R07.md) acrescenta perfil lógico de laboratório com fonte 5 V, feedback de pad, entradas aceitas e proteção de descritor. Core MSVC novo: 60 inicializações nos modelos/fatores/origens, Stop/Start e DLLs MSVC/GCC, mais 12 referências F411; dois controles semânticos rejeitados. Build completo GCC/Windows falhou em CrashGuard/PythonRuntime preexistentes, com evidência preservada. UI, placas/mux/fuses, periféricos e aceite Arduino continuam pendentes.

Scheduler R07: [conclusão planejada AVR no Core](AVR_SCHEDULER_R07.md) liga Session/Scheduler reais a instruções multiciclo e preserva IRQ admitida, amostragem no instante aceito e cancelamento sem I/O. GCC/MSVC: 63/63 testes opt-in, 112 cenários Core/RC nos fatores e troca em execução, 42 regressões do host ARM, quatorze controles negativos da ponte e regressão ISA 55/55/dezesseis controles. McuComponent, GPIO elétrico de placa, periféricos e comparação de backend continuam pendentes; não é aceite Uno/Leonardo.

CPU/API R07: [provider AVR checked opt-in](AVR_CHECKED_R07.md) liga o carregador ELF do Core ao intérprete pelas rotas estática e DLL. GCC/MSVC: 59/59 testes com a opção ligada, 55/55 no padrão, 38.912 execuções CRT, 152 GPIO e dez controles negativos. Sessões em duas threads, owner/reentrada, saída concorrente e ausência do módulo após FreeLibrary foram verificados. Não atravessa ainda CheckedCpuSession/McuComponent/Scheduler elétrico; comparação de backend e aceite Uno/Leonardo continuam abertos.

Loader R07: [preparação AVR no Core](EXPERIMENTO_AVR_R07.md) carrega ELF/BIN nos dois perfis com Flash/SRAM Harvard distintas, validação finita e armazenamento sem barramento. Por compilador GCC/MSVC: 4 imagens AVR válidas/38 recusas, 8 ARM válidas/33 recusas e 55/55 testes portáteis. Não registra runtime AVR checked nem fecha Uno/Leonardo; ponte CPU/API, causalidade elétrica, periféricos e comparação independente continuam pendentes.

GPIO R07: [I/O e portas AVR](EXPERIMENTO_AVR_R07.md) acrescenta callbacks com ciclo/retorno imediato e modelo digital PIN/DDR/PORT dos dois perfis. Passaram 392 casos válidos de pino e 76 execuções C/CRT com trace de writes/ciclos, além das regressões; builds portáteis 55/55 GCC/MSVC e dezesseis controles negativos. Sem integração elétrica/Core, mux/fuses, PUD/sincronizador ou controle de IRQ de GPIO.

CRT R07: [startup AVR](EXPERIMENTO_AVR_R07.md) executa fonte C própria ligada ao CRT real, com cópia `.data`, limpeza `.bss` e entrada em `main`. Passaram 19.456 execuções com CRT e outras 19.456 de regressão sem CRT; builds portáteis 54/54 GCC/MSVC e doze controles negativos. Arduino/periféricos, loader de produto, comparação externa/TCG e integração continuam pendentes.

C compilado R07: [smoke AVR](EXPERIMENTO_AVR_R07.md) executa fonte própria compilada por avr-gcc para os dois perfis, sem CRT/periféricos. Passaram 19.456 execuções variando entrada/orçamento e 8.388.608 casos SUBI por compilador; builds portáteis 53/53 GCC/MSVC, dez controles negativos. Arduino/boot, loader geral, comparação externa/TCG e integração permanecem pendentes.

Perfis R07: [formas CPU 328P/32U4](EXPERIMENTO_AVR_R07.md) fixam memória e vetores distintos, slots reservados e inicialização/reset de CPU com SRAM preservada. Passaram 32.768 origens e 67 pedidos de vetor por compilador; builds portáteis 52/52 GCC/MSVC. Não são placas registradas; clocks/periféricos/boot, demais variantes, TCG e firmware real seguem pendentes.

IRQ R07: [admissão AVR](EXPERIMENTO_AVR_R07.md) acrescenta BSET/BCLR e RETI com tabela/latch serializados, entrada de quatro ciclos sem instrução aposentada e atraso após SEI/RETI. Passaram 4.096 pares de prioridade e 2.048 pares SREG por compilador; testes portáteis 51/51 GCC/MSVC e oito controles negativos. Não é controlador de chip; reset, regras adicionais, TCG, firmware e integração permanecem pendentes.

Pilha R07: [SP/chamadas AVR](EXPERIMENTO_AVR_R07.md) acrescenta PUSH/POP/RCALL/RET e IN/OUT de SP/SREG. Por compilador: 524.288 casos SP, 2.048 pares I/O e chamada aninhada com sete instruções/19 ciclos. Passaram 50/50 testes portáteis GCC/MSVC e seis controles negativos. IRQ/latências/reset, chips/periféricos, TCG e firmware real continuam pendentes.

Memória R07: [fatia Harvard/dados AVR](EXPERIMENTO_AVR_R07.md) acrescenta LDS/STS e LPM, SRAM emprestada e aliases de registrador/SREG. Por compilador: 262.144 acessos de dados e 98.304 leituras de Flash; builds portáteis 49/49 GCC/MSVC, quatro controles negativos. I/O ausente é recusado; stack/IRQ/chips, TCG, firmware e integração continuam pendentes.

Ampliação R07: [branches e blocos AVR](EXPERIMENTO_AVR_R07.md) acrescenta BRBS/BRBC e execução por orçamento. Por compilador: 1.572.864 branches, 4.096 pares de registradores e 19 partições de orçamento, além da matriz ALU anterior. Passaram 48/48 testes portáteis GCC/MSVC e dois controles negativos. Segue um experimento isolado; dados/IRQ/chips, comparação TCG e firmware real permanecem pendentes.

Início R07: [experimento AVR](EXPERIMENTO_AVR_R07.md) implementa sete instruções isoladas e testa 2.097.152 combinações aritméticas por compilador, mais recusas e controle negativo. Engine portátil: 47/47 GCC e MSVC. Não registra backend ou chip; Harvard/dados/IRQ, comparação com TCG, integração e firmware Uno/Leonardo continuam pendentes.

Campanha mista R09: [MCU/FPGA/CLP e retenção](VELOCIDADE_GLOBAL_R09.md) passou em 14 combinações legado/racional, com 112 amostras idênticas e 28 limites de consumidor respeitados. Usa a rota MCU legada em processo novo; não fecha o mesmo corpus no serviço checked. A inspeção confirmou que o componente Audio Out não fornece ainda o fluxo de amostras necessário; áudio permanece implementação pendente.

Campanha posterior R09: [CLP/FPGA](VELOCIDADE_GLOBAL_R09.md) passou com GHDL real: sete traces CLP, sete FPGA e sete FPGA ligado ao CLP (fatores e troca em execução), com 56/112 amostras verificadas. Objetos comuns do Core e VPI existentes foram identificados e reutilizados explicitamente. Áudio, corpus misto ampliado, bancada e capacidade sustentada continuam pendentes.

Atualização R09: [velocidade global](VELOCIDADE_GLOBAL_R09.md) corrige a espera fixa antiga interferindo nos fatores selecionados. Compilação da extensão, controlador e gráficos com IPC/Core real passaram nos seis fatores, incluindo retenção, pausa e reinício. Aceite FPGA/CLP/áudio e throughput sustentado seguem abertos.

Atualização R01/R04: [clock no serviço](CLOCK_SERVICO_R01.md) integra um core racional com HAL F411 a 100 MHz e Stop/Start. Passaram reconstrução de 916 unidades, 20 clientes de baseline, 20 casos dedicados de clock, Core novo, 39 execuções HAL nos fatores/origens e 67 regressões exclusivas. Clock multicore, demais corpus/produtores, precisão, outros chips e distribuição permanecem pendentes; esta atualização não encerra o roteiro completo.

Objetivo vigente do usuário: entregar o proposto em `AUDITORIA_ARQUITETURAL_LQEMU.md`. A solicitação autoriza avançar no roteiro; não transforma o piloto F411 na conclusão do escopo. Permanecem os alvos F411, LX6, LX7, ATmega328P, ATmega32U4, SAM3X8E e variantes AVR delimitadas, além dos requisitos globais de velocidade/observação. O objetivo inteiro continua aberto.

## R00 — revisão recebida

O agente independente produziu [REVISAO_INDEPENDENTE_R00.md](REVISAO_INDEPENDENTE_R00.md), a partir de inspeção própria, sem alterar o produto. Confirmou A01–A08, limitou a recomendação C a experimento e rejeitou tomar as estimativas de calendário como prazo demonstrado. Identificou também `core_runtime_used` além de `runtime_claimed`; zerar somente um claim não resolveria sessões.

Direção de execução: conduzir experimentos pequenos sob C e preservar TCG/referência. Não executar exclusões nem uma reescrita universal de QOM antes de comparar o custo e comportamento das alternativas de R01. O novo objetivo do usuário autoriza essa continuidade; decisões de arquitetura de produção permanecem condicionadas às provas do roteiro. A revisão entregue não fecha sozinha toda R00: definição finita das variantes/capacidades e decisão definitiva de ciclo de vida ainda precisam ser consolidadas.

## R02 — entrada Windows corrigida, etapa parcial

Mudança: `engine/CMakeLists.txt` configura `-municode` somente no alvo `cpu_checked_dll_client`, quando `MINGW` é verdadeiro. Conserva `wmain` e os caminhos Windows wide, sem alterar o provedor, ABI ou fontes do cliente. O caminho MSVC não recebe essa opção.

Validação em diretórios novos externos ao repositório:

| Gate | GCC/MinGW | MSVC |
|---|---|---|
| configure + build agregado Release | passou | passou |
| CTest portátil | 46/46 | 46/46 |
| cliente carregando a DLL ARM real | passou | passou |
| mesmo cliente com descritor em caminho com espaços/acentos | passou | passou |

O cliente real verificou `guest=39 mmio=2 systick=1 idle=bounded snapshot=1 handleCleared=1`, ABI `32/40/176`. O provedor é o artefato experimental existente de SHA256 `f01df128d0162248af744ccee32f91fbf36f85c4aea23cd4eb694236e40290c2`; não foi recompilado ou promovido. A comparação entre compiladores valida essa fronteira, não equivalência de todos os chips ou unload.

Comandos, logs e hashes: [execucao/r02-windows/manifesto.json](execucao/r02-windows/manifesto.json). A falha inicial da auditoria é preservada como baseline; os documentos anteriores continuam históricos. A01 está resolvido na configuração Windows ensaiada. R02 permanece aberto para reconstrução do provedor sem q9, fontes/geradores/toolchain empacotados, objeto de recurso e notices de distribuição.

## Estado do roteiro completo

| Item | Estado e próxima evidência |
|---|---|
| R00 | parecer independente entregue; consolidar escopo finito e decisões restantes |
| R01 | parcial: serviço/Core, épocas, idle racional/SysTick/IRQ, carga por grupo e Stop/Start com owner residente no circuito/IPC; interface, clock/reset em operação e falhas/corpus completo ainda pendentes |
| R02 | parcial: entrada/link validados; 916 unidades nativas reconstruídas de fontes e repetidas com pacote relocado; 108 casos Core e 12 observações nativas; regeneração/provisionamento/distribuição/licenças pendentes |
| R03 | parcial: perfil CE/UFQFPN48, assembly e HAL F411 a 100 MHz, GPIO/EXTI/SysTick/TIM2/USART2/DMA1 e guards no circuito; ampliar corpus, placa e aceite físico pendentes |
| R04 | parcial: coortes/MMIO, idle racional e por deadline exclusivo, SysTick/IRQ, entradas aceitas e cancelamento exercitados; idle/clock no serviço, demais produtores, precisão e equivalência de filas pendentes |
| R05 | parcial: recorte DMA1/USART2 direto/FIFO e cenários de desconexão/canal/stop exercitados; demais modos/IPs, Flash, watchdog/baixo consumo e erros por recurso pendentes |
| R06 | pendente: LX6/LX7 separados, memória/boot/multicore e ESP-IDF |
| R07 | parcial: ISA/loader/provider, Session/Scheduler, circuito GPIO 5 V, SDK/IPC, persistência e menu/Run de firmware no circuito raiz para 328P/32U4, com carregador da extensão ensaiado no Core real; faltam inserção visual, subcircuitos/Dashboard, placas/mux/fuses, comparação TCG, ISA/periféricos/corpus Arduino; Core MSVC validado, GCC/Windows falhou em código preexistente |
| R08 | pendente: perfil M3/SAM, IP e Arduino Due |
| R09 | pendente: aceite completo de fatores/Livre, gráficos/FPGA/CLP/áudio e backpressure |
| R10 | parcial: 1.000 Stop/Start por clock/fator (12.000 execuções), memória e shutdown no recorte ARM; corpus integral, outros chips, rebuild/distribuição e soak ativo pendentes |
| R11 | posterior: detalhamento por demanda com oráculo |

Próxima ação: contrato e experimento de R01. Não usar o sucesso dos clientes atuais — cada um num processo novo — como prova de duas sessões no mesmo runtime. Não reutilizar os registries terminais reinicializando flags isoladas. Se uma alternativa recusar múltiplas instâncias, isso deve ser medido e descrito como limitação, e não como atendimento ao escopo.

Atualização R01: [CONTRATO_SESSOES_R01.md](CONTRATO_SESSOES_R01.md) especifica a fronteira desejada e o que foi observado, sem alterar o provedor. Próxima ação executável: mapear propriedade do menor contexto nativo e preparar comparação de transporte por horizonte; as sondas de processos não substituem integração ao Core nem fecham o objetivo.

Atualização R02 de 22/12: [RECONSTRUCAO_NATIVA_R02.md](RECONSTRUCAO_NATIVA_R02.md) registra a reconstrução completa da baseline nativa aceita, seguida de compilação a partir de fontes relocadas, sem reutilizar objetos nativos antigos. Isso supera a limitação técnica de depender dos objetos de q9 no ensaio; ainda não entrega uma distribuição pública reconstruível em checkout limpo. A08 ganhou origem técnica comprovada do recurso Windows, sem aprovação jurídica. As afirmações anteriores desta seção sobre “não recompilado” descrevem a rodada inicial e não esta nova evidência.

Próximo passo R01 delimitado no [mapa de propriedade](MAPA_CONTEXTOS_R01.md): separar o serviço global de contextos por CPU, testar dois estados/memórias independentes no mesmo serviço e só depois expandir timers/IRQ/reinício. Nenhuma flag singleton foi zerada para simular atendimento.

Atualização R01 de 22/12: o [experimento de dois contextos](EXPERIMENTO_DOIS_CONTEXTOS_R01.md) executou nove instruções nativas verificadas no mesmo serviço, com estados/backings/callbacks distintos. Três controles negativos passaram; a reconstrução final recompilou 916 unidades, e 12 observações GCC/MSVC confirmaram que a API checked normal continua exclusiva. O close individual retornou `-ENOTSUP` e reteve o contexto; o peer ainda executou. Próxima ação: resolver a propriedade de encerramento por contexto/grupo e a reutilização do serviço, sem promover o fixture privado nem tomar `_exit` como teardown.

Atualização posterior R01: [ENCERRAMENTO_GRUPO_R01.md](ENCERRAMENTO_GRUPO_R01.md) registra owner-close/retirada de mapas e AS do contexto 0, confirmações RCU e buffers inacessíveis, com peer ainda executando; após a saída permanente do owner, os dois objetos e recursos TCG/RCU foram liberados. A reconstrução final recompilou 916 unidades e passou em 22 workers positivos (11 com pin externo) e cinco controles negativos, além das 12 observações da API normal. O experimento corrigiu a posse dos metadados RR compartilhados, incluindo CPUs removidas da lista nativa mas ainda vivas. Não implementou sessões sequenciais no mesmo serviço nem promoveu a capacidade à produção. Próxima ação: fronteira serviço/sessão reutilizável, com os gates restantes de falha, concorrência e tempo. O documento também corrige a interpretação do número literal `-95` no log antigo; a recusa demonstrada era simbólica `ENOTSUP`.

Nova implementação R01: [SESSOES_REUTILIZAVEIS_R01.md](SESSOES_REUTILIZAVEIS_R01.md) descreve `arm_session.h` e a fronteira implementada em `arm_instance.c`: CPU/serviço persistem, bindings/handles têm admissão e drenagem próprias. O fixture recompila o componente real e verifica 64 rebindings por caso positivo, sem reiniciar o serviço, com peer, buffers antigos inacessíveis e handles tardios recusados. Há provas de pin externo, pedido concorrente admitido e preflight de hold recuperável. O harness também passou a respeitar a fronteira temporal do produtor, reescalonando trabalho do peer em vez de repetir chamadas com orçamento zero. A API checked normal continua exclusiva; a próxima ação é integrar o serviço/sessão ao backend/host com capacidades e horizonte de tempo explícitos, antes de alegar multi-MCU do produto. R01 e o objetivo inteiro continuam abertos.

Avanço posterior R01: [SERVICO_PUBLICO_CORE_R01.md](SERVICO_PUBLICO_CORE_R01.md) registra a capacidade pública opcional e `CheckedCpuService`/`CheckedCpuSession` reais, com bootstrap e domínio de propriedade no produto. Reconstrução de 916 unidades, 390 sessões lógicas em seis execuções do Core, clientes C GCC/MSVC para um e dois cores, legado nativo 12, Core legado 108 e CTest portátil 46/46 por compilador passaram. Próxima ação: integração temporal ao Scheduler e gates de falha/soak, preservando o caminho legado. O serviço é terminal após seu shutdown; recuperação de realização nativa parcial ainda não está aprovada. Não houve suporte novo a chips nem medição nova da regressão IRQ.

Origem temporal R01/R04: [TEMPO_SERVICO_R01.md](TEMPO_SERVICO_R01.md) implementa uma extensão opcional de leitura própria/global, fase, ciclos e geração do binding. As 916 unidades foram reconstruídas; 780 sessões lógicas, 1.548 leituras racionais, ABI GCC/MSVC e um oráculo fracionário a 12 MHz passaram. Três corrupções controladas foram detectadas em 18 casos do Core; o novo host também conserva o uso do provedor anterior sem a extensão. Há observabilidade para ancorar a próxima integração ao Scheduler, sem aprovação de despacho temporal, timers/idle/clock ou causalidade do circuito. O objetivo integral permanece ativo.

Coortes R01/R04: [SCHEDULER_SERVICO_R01.md](SCHEDULER_SERVICO_R01.md) liga o serviço ao `CheckedCpuScheduler` existente, com época comum e grants settled. Passaram 340 casos GCC/MSVC: 120 de dois MCUs (720 sessões), 216 legados e quatro recusas de capacidade. O oráculo preserva diferenças de avanço entre cores após cancelar um deles; compara dados/timestamps/ordem por fator e perfil. O provedor nativo foi reutilizado com hash verificado. Próxima ação: integrar a seleção pelo circuito e o conjunto de produtores/idle/timers/IRQ/clock, antes de promover suporte do produto. Não há medição nova de throughput ou conclusão de R01/R04.

Idle R01/R04: [IDLE_SERVICO_R01.md](IDLE_SERVICO_R01.md) implementa idle racional/SysTick/IRQ no serviço, reinserção explícita antes do grant e época baseada no maior instante concluído, com drenagem de trabalho TLB/AS. Corrige o CPU dormente segurando a timeline depois de cancelar uma sessão. A reconstrução de 916 unidades, 144 casos de idle (864 sessões), 316 de regressão do Core, ABI de um core e 12 observações legadas passaram. As 41.832 leituras temporais respeitaram monotonicidade/horizonte; 12 controles negativos foram detectados. R01/R04 seguem abertos para circuito, demais produtores, clock/DMA, falhas e soak. A precisão ns dos timers nativos e a falta de benchmark/aceite físico estão documentadas; o objetivo integral permanece ativo.

Circuito R01/R04: [CIRCUITO_SERVICO_R01.md](CIRCUITO_SERVICO_R01.md) integra grupos à Session/McuComponent e ao IPC. A matriz cobre duas MCUs ligadas eletricamente, três recargas, falha de mapeamento do segundo membro, retirada no owner e regressão da carga exclusiva. O serviço exige clock racional e plano fixo; interface, reinício terminal, clock/reset em operação, outros produtores e soak seguem pendentes. Não há novo aceite de hardware ou benchmark de IRQ/fatores sustentados. O objetivo integral continua aberto.

F411 R03: [FATIA_F411_R03.md](FATIA_F411_R03.md) inicia o alvo prioritário com descritor CE próprio, 128 KiB SRAM sem CCM, pacote finito e firmware RCC/PA0/EXTI0/PC13. Passaram 24 casos nos seis fatores, firmware RCC F405 e três testes do IP; o RCC fixo foi parametrizado para remover a obrigação herdada de CCM apenas quando o perfil assim declara. Não se aprova a placa completa, HAL/PLL, outros periféricos ou fidelidade física por essa fatia. R00–R10 continuam no objetivo integral.

HAL F411 R03: [HAL_F411_R03.md](HAL_F411_R03.md) acrescenta perfil RCC explícito e FLASH/PWR Scale 1, firmware com HAL/CMSIS reais a 100 MHz, SysTick/HAL_Delay e PC13 elétrico. Os 12 traces normais coincidem por fator/origem; passaram quatro recusas, stop, modo sem capacidade, HAL F401 e três suítes de IP. Seis corrupções do oráculo foram detectadas. A mudança de clock no serviço compartilhado continua recusada antes de bootstrap; timers/UART/DMA e outros recursos F411, bancada e o objetivo integral seguem abertos. Não há novo benchmark de IRQ ou vazão sustentada.

IO/DMA F411 R03/R05: [IO_DMA_F411_R03.md](IO_DMA_F411_R03.md) reúne TIM2, USART2 em circuito, DMA1 direto/FIFO e aplicações HAL próprias. Passaram 48 execuções Core, incluindo 36 positivas nos fatores/origens, cinco comportamentos, duas recusas e cinco regressões F401. Os traces completos coincidem por variante e dez corrupções foram detectadas. O oráculo distingue deadline do periférico e admissão na borda de CPU, sem alterar o produto ou deslocar o deadline. Lifecycle da aplicação, clock no serviço, demais capacidades, bancada e o objetivo integral seguem abertos.

Stop/Start R01/R10: [OWNER_RESIDENTE_R01.md](OWNER_RESIDENTE_R01.md) mantém a thread dona do serviço durante a parada lógica. Passaram 1.000 reinícios por combinação nos seis fatores a 16/12 MHz: 12.000 execuções, 24.000 bindings, identidade nova e origem local zero; shutdown fecha o serviço e faz join. O crescimento máximo de memória privada após aquecimento foi 660 KiB. Também passaram dez suítes selecionadas do Core, testes focados GCC/MSVC e controles de Stop/destrutor com bindings ativos. Isso não equivale ao soak com firmware ativo de todos os alvos. O custo de manter cache/serviço e as pendências de falhas nativas, outros chips, velocidades globais e distribuição continuam explícitos.

Desempenho R10: a [baseline checked/Core de IRQ](BASELINE_IRQ_CHECKED_R10.md) confirma atendimentos exatos e mede sete repetições por frequência. A mediana atual a 100 kHz foi 0,02461x; diagnóstico separado encontrou 3,23 milhões de eventos por 100 ms virtuais, com idle por ciclo. O próximo alvo é uma consulta opcional de deadline nativo e salto de idle com despertar externo, preservando causalidade. O resultado não resolve nem compara causalmente a regressão histórica de outro backend.

Idle planejado R04/R10: [IDLE_PLANEJADO_R04.md](IDLE_PLANEJADO_R04.md) implementa a consulta opcional e o salto exclusivo. Nos sete pares no mesmo binário, IRQ 100 kHz passou de 0,03610x para 0,25908x (7,18 vezes), ainda abaixo de tempo real; 10 kHz chegou a 2,57816x e 1 kHz a 22,57133x no recorte WFI. Passaram reconstrução de 916 unidades, 67 regressões HAL, entradas com rejeição adaptativa e controle negativo, 52 casos SysTick e 144 do serviço anterior. Clock dinâmico/idle planejado no serviço, caminhos acordados, outros alvos, precisão, distribuição e velocidades globais permanecem abertos.

AVR R07: [criacao pelo SDK/IPC](AVR_IPC_R07.md) registra o perfil explicito mcu.checked no CoreApplication e no cliente da extensao. Passaram 32 inicializacoes IPC, 60 pelo circuito e 12 casos F411; compilacao da extensao e 16 testes CoreClient passaram. O build incremental reutilizou 80 objetos comuns com hashes inalterados. Persistencia/paleta/UI, placas/perifericos, desempenho sustentado e o objetivo integral continuam abertos.

AVR R07: [perfil no projeto](AVR_PROJETO_R07.md) conserva descritor/pinos, relativiza caminhos e liga os conversores reais do editor ao payload checked. Passaram compilacao host/Webview, serializer/fixtures, ensaio do editor contra IPC mock, 16 testes CoreClient e 18 do modelo esquematico. Paleta, firmware pelo editor, subcircuitos/Dashboard e os demais gates da auditoria permanecem abertos.

AVR R07: [firmware no editor](AVR_FIRMWARE_EDITOR_R07.md) acrescenta provider local explicito, menu ELF/BIN, Run com startPaused e cache ligado a identidade ativa/conteudo. Passaram 32 inicializacoes pelo carregador TypeScript com Core/DLLs reais, alem de 60 do circuito, 32 IPC e 12 casos F411. Testes headless de selecao/cache/falhas/legado e regressao da extensao passaram. Insercao visual, corpus/placas/perifericos, desempenho sustentado e os demais gates seguem abertos; o objetivo integral permanece ativo.
