# Desempenho, precisão e custo

Atualizacao do MCU checked: `CheckedCpuScheduler` expoe a mesma posicao
atomica exata que ja mantem para o componente. `McuComponent::latestVirtualTimeNs()`
le essa fonte enquanto a sessao esta ativa, removendo o callback de progresso
e a segunda escrita atomica executados a cada retorno da CPU. Ao encerrar, o
valor final continua publicado no cache do componente. A compilacao Release
dos fixtures ARM, Xtensa-servico e Xtensa-dual passou; o teste ARM passou com
origem zero e `123456789 ns`, em 1,00x e 3,00x, e com origem zero em Livre
(`setRealTimeRate(0)`), mantendo os timestamps de escrita/leitura/eco e
`clockNs()` exatos. Esta mudanca cobre os backends MCU que usam o Scheduler
checked comum; FPGA, PLC, audio e graficos nao usam essa fonte. Nao foi feita
campanha A/B de IRQ100k para esta alteracao, portanto nenhum ganho numerico e
atribuido a ela ainda.
Comandos, saidas e hashes estao em [R12 - posicao compartilhada do MCU](execucao/r12-mcu-position-source/README.md).

Atualização IRQ100k: a [preparação limitada a uma unidade](PREPARACAO_LIMITADA_IRQ_R10.md)
preservou RAM e contador no fixture, mas não mostrou ganho consistente.
Em 56 janelas, a mediana pareada foi −1,486% no exclusivo e +1,034% no serviço,
com dispersão e apenas 3/14 pares mais rápidos no exclusivo. Três unidades
foram recompiladas em DLL privada; a referência completa do SDK restaurado
permanece aceita. A candidata não foi promovida. O teste conserva consulta
de deadlines e não amplia grants; reserva/rollback de entradas contínuas
e IRQ100k em tempo real continuam pendentes.

Atualização arquitetural IRQ100k: a [prova nativa de rendezvous antes de MMIO](RENDEZVOUS_MMIO_R10.md) preservou estados/flags/clock e RAM em 164 processos, incluindo IRQ pendente e prazo externo no meio de ALU. No programa base, foram 44→10 chamadas run para o mesmo trabalho, com recusas repetidas de propósito. São contagens de chamadas, não throughput ou fator de aceleração. A capability ainda não está no Scheduler; grants de produção continuam conservadores. Esse mecanismo permite investigar amortização maior sem executar callback no futuro, mas depende de horizonte correto de entradas/eventos e admissão serializada. IRQ100k e demais gates seguem abertos.

Atualização IRQ100k: o [experimento de contabilização preparada](CONTABILIZACAO_PREPARADA_R10.md) preservou MMIO/RAM no fixture, mas não foi promovido. Em 56 janelas, a mediana pareada observada foi +0,60% no exclusivo/+0,68% no serviço, com 8/14 pares melhores e razões muito dispersas. A candidata ficou em 0,294659x/0,293416x; não demonstra ganho estável ou solução de tempo real. A DLL completa v2 e os fontes de produção permanecem intactos; corpus geral, transições de timeline/concorrência e causalidade histórica não foram provados por esse teste.

Atualização IRQ100k: o [guarda da fila de CPU vazia](FILA_CPU_VAZIA_R10.md) evita locks no caso vazio sem alterar grants. Em 56 janelas, a mediana pareada melhorou 1,92% no exclusivo e 1,51% no serviço; 12/14 e 10/14 pares melhores, com medianas melhores nos dois blocos. Passaram corpus de 147 processos, MMIO/RAM e sondas de trabalho pendente/chegada por outra thread/grants zero e um. A candidata ficou em 0,297319x/0,295729x: ganho modesto do recorte, sem resolver tempo real ou a comparação causal histórica. Fonte e perfil v2 incorporam a mudança; a DLL instalada não foi substituída.

Atualização IRQ100k: [LTO em sete unidades próprias da fronteira ARM](LTO_FRONTEIRA_NATIVA_R10.md) preservou MMIO/RAM e verificações, mas não demonstrou ganho consistente: mediana pareada −0,291% no exclusivo e +0,358% no serviço, com medianas absolutas piores em ambos os blocos. Não foi incorporado à recipe/provider de produção. A taxa desta composição ficou perto de 0,31x; não se atribui a diferença frente a campanhas anteriores à candidata ou à causa histórica de 1,714x.

Atualização FPGA/áudio: a [consulta limitada](CONSULTA_LIMITADA_FPGA_R10.md) foi incorporada após gates de protocolo e dados. A [medição de 120 segundos por fator](SUSTENTACAO_FPGA_AUDIO_R10.md) observou 2,999998x solicitado a 3x e 6,931994x em Livre, com 59.370.790 amostras e agregados Core/GHDL. Não representa ganho de IRQ100k nem soak prolongado/throughput do sistema completo.

Atualização FPGA: as [notificações Core/GHDL](NOTIFICACOES_FPGA_R09.md)
observaram mediana pareada de 201,001x no transporte isolado e reduziram
um processo misto de 156,95 s para 2,11 s, incluindo partida/pausas/ACKs/Stop.
Os 14 cenários de fatores/troca preservaram os hashes de áudio e instrumentos.
São escopos diferentes: não representam ganho de IRQ100k nem aprovação
de 3x sustentado na aplicação inteira.

Atualização experimental: [reutilizar a posição contabilizada](CONTABILIZACAO_POSICAO_R10.md)
preservou MMIO/RAM no fixture, mas não mostrou ganho consistente. Em 14 pares
por caminho, a mediana das razões candidata/referência foi 1,017044 no
exclusivo e 0,995254 no serviço, com dispersão alta e piora no segundo bloco.
A candidata privada não foi incorporada ao produto; IRQ100k continua aberto.

Atualização funcional: o [trace integral de MMIO IRQ100k](TRACE_MMIO_IRQ_R10.md)
comparou 20.006 escritas aceitas pelo Core em seis modos exclusivo/serviço,
com guarda de pump desligada, ligada e padrão. Sequência, timestamps e RAM
coincidiram; sete controles negativos passaram. O firmware não lê MMIO e
o trace não cobre NVIC interno ou entrega completa de IRQ. A instrumentação
não mede ganho de throughput nem resolve a regressão histórica.

Atualização posterior: a [comparação dos caminhos da ABI por grant](CAMINHOS_GRANTS_NATIVOS_R10.md)
amplia o ensaio isolado anterior para GCC/MSVC e serviço de um core, com
196 janelas de execução, 28 consultas e controles de contador incorreto.
O custo por slice pequeno permanece alto; a consulta simples à DLL é muito
mais barata que run. Esses custos não são uma decomposição exata nem taxas
do circuito. A leitura vinculada ao fonte original de 1,714x confirma
6,705873 instruções por slice e que `native` conta despacho de timers.
A causa exata da amostra histórica e IRQ100k em tempo real seguem abertos.

Atualização posterior: a [comparação exata/fonte canônico do relógio](COMPARACAO_RELOGIOS_R04.md)
passou no oráculo e nas regressões, mas não demonstrou ganho de IRQ100k.
Em 14 repetições das quatro composições Core/provedor, a combinação nova
ficou em 0,283972x/0,285215x nas medianas dos dois blocos, ante
0,287342x/0,288074x da referência: aproximadamente -1,17%/-0,99% observados.
O provedor também recebeu o atalho zero já existente no Core, pois seu
prefixo embutido estava defasado. Esta entrega alinha geração e equivalência;
não encerra a regressão nem aprova velocidades sustentadas. Todas as janelas
comprovam contagem exata, e os resultados piores permanecem publicados.

Atualização posterior: o [experimento de armazenamento de chamadas](ARMAZENAMENTO_CHAMADAS_R10.md)
reduziu `Call` privado de 240 para 88 bytes. Em 14 pares IRQ100k, as variações
das medianas dos dois blocos foram +0,3844%/+0,5134%, com candidata mais rápida
em 7/14 pares. Os 20 clientes nativos passaram, mas a alteração não foi
promovida: o resultado não demonstra ganho consistente para justificar a
complexidade de aliases. O provider/Core de produção permaneceu inalterado.

Atualização posterior: a [promoção do rearme sem trabalho](PUMP_PADRAO_R10.md)
habilita por padrão o guarda corrigido no perfil checked exclusivo contínuo.
Na composição atual, 14 pares por frequência observaram 22,75266x→24,63933x
a 1 kHz, 2,60084x→2,88866x a 10 kHz e 0,256635x→0,289351x a 100 kHz.
São ganhos observados de 8,29%/11,07%/12,75%, com dois pares mais lentos
a 100 kHz. A matriz atual de observadores/Stop passou nos três modos,
incluindo o padrão, em 1.152 processos. IRQ100k em tempo real, a comparação
causal com 1,11x/1,71x históricos e o aceite global sustentado permanecem abertos.

Atualização de execução: a [baseline checked/Core](BASELINE_IRQ_CHECKED_R10.md) mede outro caminho, com firmware HSI de 16 MHz e contagem exata de IRQ. Expõe idle por ciclo como gargalo (mediana 0,02461x a 100 kHz), sem atribuir comparação causal aos números históricos de 1,11x/1,71x abaixo. A correção de desempenho permanece aberta.

A [comparação posterior de idle](IDLE_PLANEJADO_R04.md) usa o mesmo binário e alterna somente o controle por ciclo/deadline. A mediana a 100 kHz passou de 0,03610x para 0,25908x; a 10 kHz foi 2,57816x e a 1 kHz 22,57133x. Esse ganho do recorte WFI não encerra a regressão histórica de outro backend, nem entrega tempo real a 100 kHz ou aceite global de 3x.

Atualização R01/R04/R10: a [barreira de acessos sincronizados](ACESSO_ACEITO_SCHEDULER_R10.md)
impede que os callbacks protegidos consultem ou alterem RAM futura antes
do rollback de um probe. Passaram 166 processos e a regressão do editor,
com históricos preservados. É um requisito de isolamento para lotes:
não houve benchmark, aumento de grant, aceitação atômica ou demonstração
de correção de IRQ100k. Outros produtores/observadores ainda precisam
participar da reserva completa antes da integração de desempenho.

## Medido versus proposto

| Evidência | Resultado | O que não comprova |
|---|---|---|
| doc 84, referência de dezembro | tradução abaixo de 0,5% nas cargas então medidas; execução/helpers 17–56%; MMIO, sincronização e bordas relevantes | perfil de qualquer novo firmware, host ou ISA |
| `2026-12-20-irq-owner-rearm-pinned-index.json` | medianas: próprio 1,759299x; nativo 1,724419x; rearme anterior 1,432138x; ganho 22,84% sobre o anterior | 3x sustentados, composição atual inteira ou causa exata da amostra histórica isolada 1,714x |
| campanhas recentes de close QOM | descarte de recursos e recusa de liberações inseguras, com hashes e negativos | melhoria de throughput, RSS final nulo ou restart/unload |
| auditoria atual | 46 testes portáteis, 2,84 s CTest no log; build agregado falhou | benchmark TCG/CPU guest; tempo CTest não é taxa de simulação |

O ensaio IRQ fixou owner na CPU lógica 4, intercalou três repetições por caminho e usou a mesma DLL/Core/firmware. Não comparar diretamente com 1,11x de outra composição para atribuir um ganho causal. Não somar casos nem percentuais entre campanhas cumulativas. A composição experimental de rearme ainda não equivale a promoção de produção.

## Auditoria do caminho de instruções

O backend ARM passa por `engine_run` → invoke/owner → `lq_tcg_arm_instance_run` → executor TCG. Prepared run limita orçamento; icount/contadores e publicação em MMIO exigem distinção entre instruções, unidades de orçamento e ciclos físicos. `cpu.h` expõe `cycles_per_instruction_exact`; precisão temporal nominal não significa exatidão microarquitetural.

TCG traduz blocos e reutiliza código/cache; encadeamento evita retornos desnecessários ao laço. Mudanças relevantes de estado/IRQ e escrita em código exigem saídas e invalidação corretas. Essas otimizações estão descritas na [documentação do tradutor QEMU](https://www.qemu.org/docs/master/devel/tcg.html). Reduzir verificações de IRQ/estado sem identificar seu papel pode quebrar firmware mesmo quando um laço aritmético fica mais rápido.

Não foi feito profiling novo de TB, chamadas indiretas, misses de cache, instruções guest por TB ou alocações por fatia. São lacunas, não custos já quantificados. A invalidação deve cobrir escrita CPU, DMA em região executável e reprogramação de Flash; a memória de Harvard AVR exige domínio Flash separado de dados e instruções próprias de programação.

## Gargalos e experimentos necessários

| Caminho | Evidência/risco | Experimento reproduzível proposto |
|---|---|---|
| rearme de timer/MMIO | campanha anterior isolou pedido de saída redundante; não era tradução | repetir A/B intercalado na composição final, com fases/prazos e contagem de TB exits |
| espera e IPC | Scheduler mantém política de spin condicionada; processo separado tem sincronização | WFI sem eventos, SysTick 1k/10k, polling sem efeitos e clear-on-read; CPU ocupado/ocioso e host saturado |
| bordas, UART e gráficos | observação pode dominar CPU; agrupar altera instante de disponibilidade | sem observador/com analisador/gráfico lento; comparar dados completos, timestamps, backlog e RSS |
| memória e alocação | registros de ownership têm custo; cache JIT reservado não equivale a RSS | medir commit/reserva/RSS e alocações depois de aquecimento, executar 1000 ciclos de sessão |
| locks, owner e multicore | BQL/fibers e global singleton; Xtensa dual-core ainda não aprovado | dois núcleos com memória/IRQ compartilhados; determinismo e saídas concorrentes antes de paralelizar |
| mapa MMIO | dispatch e modelos por acesso | separar lookup, callback e periférico, coletar histograma por endereço; não presumir que menos camadas é sempre mais rápido |

Protocolo: hashes de binário/firmware/descritivo/entradas; máquina, compiler, plano de energia e afinidade registrados/restaurados; warmup separado; pelo menos sete pares intercalados e mediana/dispersão. Não medir throughput com tracing pesado misturado à execução normal. Mostrar tempo guest/tempo real, CPU do host, instruções, eventos, backlog e perdas. Limite de regressão deve ser aprovado por carga; ponto inicial H é tolerância de 5% na mediana com investigação de dispersão, nunca aceitar erro funcional por esse limite.

## Estratégias de execução por ISA

| Mecanismo | Potencial | Custo/risco e decisão |
|---|---|---|
| interpretação direta | bootstrap simples, stepping claro | dispatch por instrução; não há medida AVR local que a aprove |
| interpretação otimizada | tabelas/pré-decode e agrupamento podem reduzir dispatch | invalidação/Flash e interrupções limitam blocos; protótipo AVR diferencial obrigatório |
| tradução dinâmica | blocos amortizam decode em trechos quentes | JIT/cache/exceções e manutenção; ARM já tem evidência funcional |
| TCG seletivo | preserva ISA/cache maduros, troca a plataforma em volta | extrair sem runtime genérico não é automaticamente pequeno ou barato |
| híbrida | escolhe backend por ISA/capacidade e compartilha periféricos | deve manter uma semântica de tempo, debug e orçamento |
| por família | ARM/Xtensa TCG provisório; AVR em comparação; Due reaproveita ISA ARM se perfil suportar | nenhum vencedor AVR/SAM foi medido nesta auditoria |

O [MTTCG](https://www.qemu.org/docs/master/devel/multi-thread-tcg.html) tem sincronização própria e restrições de execução; o runtime atual seleciona single-thread/icount. Não extrapolar seus resultados para ESP32 dual-core nem ligar paralelismo sem contrato determinístico.

## Fidelidade proposta

**Funcional:** ISA/registradores/efeitos laterais corretos; tempos nominais explicitamente limitados. **Temporal:** clocks, fase, eventos, IRQ e comunicações observáveis coerentes, sem afirmar caches/wait states/arbitragem de silício completos. **Detalhada:** modelos adicionais por IP/carga somente após comparação física. Os níveis são proposta H, não opções já disponíveis.

Nunca trocar silenciosamente de nível para sustentar 3x. API/UI devem publicar capacidades/limitações por chip e modelo. Livre remove pacing do host, não eventos, amostras ou resolução virtual. Taxa solicitada e obtida devem ser distintas; backpressure pode reduzir taxa real, preservando os dados.

R02/R10: [admissão MMIO por instância](ADMISSAO_MMIO_R10.md) acrescenta capacidade ABI 1 experimental, opcional e desligada, com geração/revisão, restauração anterior ao callback e wrappers C++ com fallback. A composição opt-in preserva 203 ordinais e acrescenta 204; a definição legada conserva exatamente 203 exports. Passaram 96 processos C, 23 C++ (12 recusas antes de criar CPU), 147 do corpus e oito do editor com 28 épocas/14 históricos HAL idênticos. Recompiladas três unidades nativas/719 objetos reutilizados e Session/Service do Core. Em 56 janelas IRQ100k, razões pareadas medianas +0,164% exclusivo/−0,931% serviço, com dispersão alta: não há ganho nem correção do requisito, ainda perto de 0,29x. Scheduler mantém grants de um ciclo; reserva de fronteira, matriz ligada ampliada e integração do pacote de fontes permanecem pendentes. Publicadas 382 entradas textuais por pacote, com versão inicial preservada e publicador final normalizado. Sete plataformas, fidelidade, lifecycle global, rebuild/CI/licenças, soak e velocidades globais continuam abertos; a meta integral permanece ativa.

R10: [Scheduler discreto com MMIO assentado](SCHEDULER_ADMISSAO_MMIO_R10.md) integra a capacidade opcional por instância ao contrato de entradas previamente agendadas, com timer pós-assentamento, primeira borda e respeito a observadores quietos/arredondamento em ns. A opção permanece desligada; circuitos contínuos, serviços/coortes e AVR conservam os caminhos anteriores. Passaram 432 processos/5.616 observações quietas (nove programas, dois clocks, duas origens, seis fatores), seis controles negativos e oito processos do editor/28 épocas com históricos HAL idênticos. Foram observadas 312 recusas e lotes ALU de até 13 unidades antes do primeiro I/O, sem medição de throughput ligado. Três unidades de produto foram recompiladas/89 objetos reutilizados; a DLL nativa permaneceu fixa. No caminho desligado, 56 janelas IRQ100k deram mediana pareada −0,516% exclusivo/+0,776% serviço, com dispersão; todas confirmaram 10.000 IRQs e a carga continua perto de 0,29x. Publicadas 545 entradas textuais. Reserva contínua/entradas tardias, matriz ligada ampliada, desempenho sustentado, sete plataformas, fidelidade, lifecycle, soak, rebuild/CI/licenças/distribuição e velocidades globais permanecem abertos. A meta integral continua ativa.

R10: [contador coerente de serviço](CONTADOR_SERVICO_R10.md) remove a consulta `cycles()` duplicada em `account()` de serviços, conservando o contador absoluto da amostra e os checks de geração/clocks; acrescenta validação de tamanho/índice/bound/reservado. Exclusivo mantém sua consulta. Recompilada uma unidade, 91 objetos reutilizados por composição e provedor nativo intacto. Em 56 janelas IRQ100k/14 pares por backend, todas com 10.000 IRQs, mediana pareada +4,558% serviço (13/14) e −0,380% exclusivo (5/14), com dispersão alta e medianas do serviço perto de 0,30x. RAM e quatro controles de firmware passaram. Mais 237 processos MSVC cobrem oito amostras corrompidas recusadas na unidade 1, duas CPUs/idle/clocks fracionários e 24 cenários Xtensa; oito processos do editor/28 épocas conservaram os históricos HAL. Publicadas 339 entradas textuais. Não há aumento de grant, mudança de ABI ou lookahead contínuo. Tempo real/IRQ100k, comparação causal histórica, sete plataformas/fidelidade, lifecycle, soak/velocidades globais e SDK/CI/licenças/distribuição continuam abertos; a meta integral permanece ativa.
