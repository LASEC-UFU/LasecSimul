# Roteiro até uma primeira versão estável

Este roteiro substitui a prioridade automática de “terminar etapas 0–11” como proposta, aguardando revisão. Não altera o código ou o status formal das etapas antigas. Prioridades P0 bloqueiam decisões/distribuição; P1 formam a primeira versão; P2 ampliam escopo. Complexidade baixa/média/alta é estimativa H, não prazo contratado.

## Caminho crítico

Revisão independente → definição finita de v1 e ciclo de vida → build reproduzível/API → piloto F411 → aceite de fidelidade/velocidade e distribuição. Se v1 exigir simultaneamente todas as plataformas solicitadas, os gates Xtensa/AVR/SAM também pertencem ao caminho crítico; não chamar piloto F411 de conclusão multiarquitetura.

| ID / prioridade | Objetivo e atividades; arquivos afetados | Dependências / complexidade | Risco e aceite objetivo / testes / recuperação |
|---|---|---|---|
| R00 P0 | segunda auditoria e decisão registrada; docs/auditoria | nenhuma; média | estratégia errada; parecer independente com divergências resolvidas, escopo de v1 explícito; preservar commit e rejeitar recomendações sem mexer no produto |
| R01 P0 | contrato sessão/processo/contexto, concorrência, close e capacidades; cpu_checked.h, runtime, CheckedCpuSession | R00; alta | singleton e registries terminais; duas sessões sequenciais, duas instâncias e falha parcial sem UAF/estado cruzado; baseline legado recuperável |
| R02 P0 | recipe reconstruível e corrigir futuramente entrada Windows; CMake, scripts, notices | R00; média/alta | dependências externas ocultas; build/test/package limpos em máquina sem q9 e duas toolchains acordadas; publicar fontes/avisos; rollback da recipe por versão |
| R03 P1 | vertical F411: descritor, loader, mapa, clock, IRQ, GPIO, timer e UART; chips/ip/Core | R01/R02; alta | F405 indevidamente renomeado; firmware F411 real, endereços inválidos e reset/clock/fase; comparação corpus/ref/hardware; fallback explícito |
| R04 P1 | consolidar tempo/memória/IP compartilháveis; events, arm_events, CheckedCpuScheduler | R01, paralelo a R03 por contratos; alta | perda de causalidade; mesmos traces com reset, cancelamento, WFI, IRQ, DMA e mudança de clock; reter caminho anterior selecionável até gate |
| R05 P1 | completar perfil finito F411: DMA, Flash, watchdog/baixo consumo e IPs usados pelo corpus | R03/R04; alta | flags/clock/AF incorretos; matriz por IP, erros e HAL real, limitações publicadas; rollback por módulo/descritor |
| R06 P1 | Xtensa LX6 e LX7 em trilhas separadas; backend/SoC/adaptadores | R01/R02; muito alta | multicore/memória/boot; ESP-IDF real, intercore/IRQ, compartilhamento, debug e determinismo; referência legada preservada |
| R07 P1 | AVR: protótipos interpretador/TCG e escolha; cpu/avr, ATmega descriptors/IP | R01/R02; muito alta | flags/Harvard/SPM/EEPROM; instruções diferenciais, IRQ/timers, Arduino Uno e Leonardo, USB conforme perfil; trocar backend sem mudar API |
| R08 P1 | SAM3X/Due: perfil M3, IPs e Arduino SAM | R01/R02; alta | tratar SAM como STM32; mapas/clock/IRQ/PIO/PDC próprios e corpus real; reverter descritor/IP isoladamente |
| R09 P1 | suporte de gráficos/FPGA/CLP/áudio, fatores e Livre; Scheduler/SignalEngine/extensão | R04 + backends pertinentes; alta | throughput aparente por descarte; dados/timestamps/ordem idênticos, taxa real, pausa/troca/backpressure; restaurar pacing anterior sem alterar tempo virtual |
| R10 P1 | validação prolongada, debug, RSS, falhas e distribuição assinada/versionada conforme projeto | R02/R05/R06/R07/R08/R09 se todos em v1; alta | green unitário sem produto; corpus completo, 1000 ciclos de sessão e soak, ABI/capability incompatível recusada, rebuild independente e notices; release candidate anterior recuperável |
| R11 P2 | precisão detalhada e IPs opcionais adicionais | v1 aprovada; variável | complexidade sem consumidor; demanda concreta + bancada/oráculo + benchmark por funcionalidade; módulo opcional |

R02 pode avançar em paralelo ao experimento de R01. R06/R07/R08 podem ser paralelos após contratos, mas devem gerar evidências próprias. Não exigem concluir todo modo avançado de timer ST. Otimização global depende de perfis reais: não antepor uma reescrita do TCG aos gates de produto sem prova.

## Pendências transversais

- **CPU:** conformidade e instruções por ISA; orçamento não significa ciclos físicos exatos. Critério: corpus/oráculos versionados, exceções/IRQ, debug e invalidação.
- **Chips/IP:** matriz de registradores/mapas/pinos/clocks/reset e capacidades; variantes finitas de ATmega e Black Pill definidas. Critério: firmware real mais testes negativos, não boot isolado.
- **Infraestrutura:** memória, leases, filas, lifecycle e concorrência. Critério: isolamento entre sessões, close retomável/falhas sem corrupção e todos os produtores identificados.
- **Desempenho:** mediana/dispersão, CPU/RSS/backlog e comportamento observado; recursos compartilhados não podem ser afinados apenas para microbenchmark.
- **Testes/documentação:** executar corpus por capacidade; registrar limitações e origem, promover somente após revisão.
- **Build/licenças:** fontes correspondentes completas, recipes, ferramentas, dependências transitivas e ROM/firmware redistribuível; excluir incompatibilidade comprovada por arquitetura, não por contagem de arquivos.

## Critério de versão estável

Escopo assinado por placa/capacidade, API publicada e sem dependência de tipos internos QEMU, ciclo de sessão suportado e testado, package reproduzível, notices revisados, corpus de firmware e limites de fidelidade visíveis. Para cada taxa, mostrar resultado real; capacidade insuficiente é um estado suportado, erro temporal silencioso não é. Desempenho não tem meta universal de 3x em qualquer PC/carga.

As estimativas da auditoria principal referem-se apenas a piloto delimitado. Não existe base honesta para um prazo total das sete plataformas com fidelidade aberta. Reestimar após R01/R03/R06/R07; registrar capacidade da equipe, corpus e riscos restantes.

## Progresso posterior: serviço público/Core

O [replay relocável do perfil v2](PACOTE_REPLAY_PROPRIO_R02.md) congela as
ferramentas e cinco fontes, preserva o pacote-base e conclui 722 compilações
novas pela entrada empacotada, mais 147 processos do corpus com a DLL
resultante. SDK, fontes de configuração e runtimes continuam explícitos e
externos; checkout/CI independentes e distribuição/licenças seguem abertos.

A [atualização dos fontes próprios na reconstrução ARM](ATUALIZACAO_FONTES_PROPRIOS_R02.md)
integra a recuperação de falhas parciais de dois cores e o orçamento de
cache de 64 MiB à receita de reconstrução completa, por um perfil fechado
de quatro arquivos. O pacote v8 anterior permanece intacto. Este avanço
de R02 não encerra os gates restantes de produto e distribuição.

A [entrega parcial R01](SERVICO_PUBLICO_CORE_R01.md) implementou a capacidade de serviço opcional, o bootstrap próprio e o host de baixo nível no Core. Reconstrução nativa completa, 390 sessões lógicas GCC/MSVC, ABI para um e dois cores e regressões do caminho legado passaram. R01 continua aberto para Scheduler/tempo, falhas parciais, corpus e lifecycle; R03–R10 mantêm seus gates. Este marco não encerra a auditoria, não aprova novos chips e não mede a vazão de IRQ 100 kHz ou fatores/Livre.

## Atualização global de tempo virtual (R09)

A preferência global da extensão oferece `1,00x`, `1,50x`, `2,00x`, `2,50x`, `3,00x` e `Livre` (`realTimeRate=0`). O valor limita a velocidade do relógio virtual comum no Scheduler; não reconfigura clocks de MCU, FPGA ou periféricos. Em `Livre`, o Scheduler não espera pelo relógio de parede. Em qualquer fator solicitado, um host que não consiga acompanhar avança mais devagar; a interface informa as taxas observadas do circuito e do MCU separadamente.

Para manter o ESP32 no mesmo domínio temporal, a extensão agora sempre inicia o caminho de produto com `LASECSIMUL_ESP32_TIMING=exact`. A configuração antiga `lasecsimul.mcu.esp32Timing` foi removida e valores salvos `realtime`/`mttcg` são apagados na ativação. A dilatação de instruções alterava a relação entre o MCU e o restante da simulação sob carga, portanto não pode coexistir com a promessa de escala global. Experimentos diretos de backend ainda podem configurar o ambiente fora da extensão.

Verificação: `npm run test:simulation-speed` compilou a extensão e passou nos cinco fatores, Livre, medição, troca/cancelamento e reset. Com GHDL encontrado em `C:\SourceCode\tools\msys64\ucrt64\bin`, `fpga_component_real_ghdl` passou com FPGA real e worker PLC: amostras iguais em 1,00x, 1,50x, 2,00x, 2,50x, 3,00x e Livre, além de troca dinâmica. A mesma fixture com MCU checked F411, FPGA e PLC passou em seis taxas fixas e numa execução que percorreu dinamicamente a matriz; cada execução verificou os oito timestamps, contagem sequencial e igualdade entre saída PLC, acknowledge FPGA e pino MCU. O teste de série gráfica sobre Core real passou nas seis taxas, com 15 samples por fator, flow control, pause, retry de ACK e restart. O teste de áudio passou em 44,1/48 kHz para as seis taxas: 24 épocas, hash idêntico por sample rate, e backpressure/holds confirmados. Logs, manifesto e verificador estão em [evidência R09 global](execucao/r09-global-speed-live/manifest.json).

R09 continua aberto. A campanha funcional preserva timestamps/conteúdo de F411, FPGA/GHDL, CLP, áudio e séries nos seis fatores. Dezoito janelas fixas do circuito misto deram mediana efetiva 0,326522x (faixa 0,310654–0,344721); três trocas dinâmicas deram mediana 0,329102x. O Scope Webview em Chromium reteve e pintou 100.000 amostras por execução em 18 execuções; as medianas por fator foram 0,963x/1,454x/1,888x/2,325x/2,841x/Livre 38,760x e a pintura final levou no máximo 21,8 ms. A IRQ100k isolada mediu 0,272420x. A renderização Scope não inclui Core/IPC/VS Code ao vivo. Vazão por outros backends, tela integrada e durações maiores ainda faltam.


### Aceite global da velocidade: taxa realizada e coer?ncia entre plataformas

O fator selecionado ? uma meta de pacing do rel?gio virtual compartilhado.
Todos os subsistemas devem consumir o mesmo avan?o virtual: MCU/ESP32, FPGA,
CLP, timers, DMA, ?udio, gr?ficos, entradas e observadores. As frequ?ncias
configuradas dos modelos permanecem iguais. Um evento n?o pode ser descartado,
reordenado ou deslocado para que a interface pare?a atingir o fator pedido.

Para declarar o aceite global, cada backend precisa passar a mesma matriz de
fatores fixos, Livre e troca din?mica, comparando sequ?ncia, timestamps e
conte?do de amostras com a refer?ncia. Al?m disso, a UI deve distinguir o fator
solicitado do fator efetivo e expor atraso/backlog quando o host ficar abaixo
da meta. Os testes funcionais existentes provam coer?ncia temporal de v?rias
combina??es; ainda n?o provam vaz?o sustentada nem renderiza??o gr?fica total
em todas as plataformas.

O primeiro recibo de vaz?o sustentada est? em
[medi??o R10 IRQ100k](execucao/r10-global-speed-measurement/manifest.json):
18 janelas v?lidas no fixture checked F405, mediana efetiva 0,272420x e
aproximadamente 36,72 ?s de CPU por IRQ. Os valores pouco variaram entre
fatores pedidos, evidenciando limite de computa??o neste circuito. ? um dado
de uma carga e de um host, n?o uma estimativa para as demais plataformas.
R09 e R10 seguem abertos at? medi??es por backend/subsistema e uma composi??o
global de produto demonstrar fidelidade e taxa efetiva.
