# Auditoria técnica e arquitetural do LQEMU

Este documento conserva o diagnóstico original. A execução posteriormente autorizada está em [EXECUCAO_ROADMAP.md](EXECUCAO_ROADMAP.md), incluindo serviço/sessões reutilizáveis e [coortes no Scheduler](SCHEDULER_SERVICO_R01.md). Esses avanços parciais não encerram os gates de hardware, tempo, desempenho e distribuição desta auditoria.

## Diretriz global de desempenho (2027-01-01)

A otimização precisa ser planejada para o LasecSimul inteiro. O fator temporal
é propriedade do `Scheduler` compartilhado: 1,00x, 1,50x, 2,00x, 2,50x, 3,00x
e Livre devem avançar o mesmo tempo virtual, preservando frequências internas,
ordem e timestamps de IRQ, DMA, CPU, FPGA, PLC/CLP, áudio, gráficos e demais
saídas. Livre representa o máximo que a máquina consegue sustentar; o fator
atingido pode ficar abaixo do solicitado e deve ser medido separadamente.

O controle global de velocidade e a exclusão de reentrada em sessões checked
já existem. O caminho checked normal também não abre checkpoint por instrução.
Isso não equivale à retirada das APIs experimentais de checkpoint, nem prova
que o executor contínuo sem checkpoint está pronto para todos os consumidores.
O gargalo de IRQ100k continua abaixo de tempo real, e não há resultado que
autorize declarar 3,00x para a carga geral.

**Escopo obrigatório para implementação:** esta diretriz vale para toda a
simulação LasecSimul, não apenas para o LQEMU ou para um teste misto. A
exclusão contínua e a execução sem checkpoint devem ser promovidas como
capacidade do Core compartilhado e adotadas por cada integração de MCU/CPU,
FPGA, PLC/CLP, áudio, gráficos e periféricos agendados. Uma plataforma só pode
usar o caminho contínuo quando declarar e revogar corretamente a estabilidade
das entradas e respeitar a fronteira comum de efeitos. Adaptadores ainda não
migrados devem continuar explicitamente fora do aceite global; não podem
simular sucesso herdando o resultado de outra plataforma.

O aceite global exige a mesma trilha de tempo virtual para todas as plataformas
participantes em 1,00x, 1,50x, 2,00x, 2,50x, 3,00x e Livre, incluindo mudança
de fator durante a execução, pausa/retomada, reset, IRQ, DMA, MMIO, cancelamento
e falha. Deve comparar timestamps, ordem e valores observáveis entre fatores;
também deve medir fator solicitado e fator atingido separadamente. Trabalho
pendente de uma plataforma não pode atrasar ou adiantar as demais em relação à
linha do tempo compartilhada. A matriz R11 atual é evidência funcional de
algumas composições, não aceite de velocidade nem cobertura global; o throughput
medido de 0,257x–0,274x deixa o gate de desempenho aberto.

Para promover execução contínua sem checkpoint, cada produtor de entradas
precisa participar de uma reserva comum que declare até quando CPU, periféricos,
solver e comandos permanecem estáveis. O executor deve parar na menor fronteira
entre MMIO, IRQ, DMA, evento temporizado e observador; efeitos só podem ser
publicados no instante virtual aceito. Sem reserva ou estágio de efeitos, uma
CPU que avance em lote pode observar sinais antigos ou publicar escrita/IRQ
fora de ordem. Por isso, ganhos locais de ARM, uma coorte ou um fixture não são
generalizados por inferência.

A fronteira compartilhada exige que um produtor de `AcceptedInputs` declare
explicitamente `acceptedInputsStableUntil(atNs)` para conceder cobertura. O
padrão é desconhecido; o prazo de periférico sozinho não prova estabilidade
elétrica. STM32 agora deriva a promessa do mesmo horizonte limitado dos
periféricos cuja guarda revoga a declaração antes de mutações de GPIO ou estado
interno, e o fixture correspondente foi adicionado ao CMake. Os demais
produtores continuam desconhecidos até implementarem uma revogação equivalente.
A execução raw passou 30 casos, cobrindo `AcceptedInputs` até 10.000 ns apenas
quando limpo e revogando a promessa nos casos sujos; os limites e comando estão
em [aceite estrito STM32 R11](ACEITE_ENTRADA_ESTAVEL_STM32_R11.md). O modo com
CPU nativa ainda não iniciou com o DLL disponível. Execução futura e
estágio/commit de efeitos seguem pendentes; esta mudança não habilita lote
contínuo nem comprova ganho de velocidade.

A promoção deve ocorrer na fronteira compartilhada do Core e depois ser
habilitada por adaptadores: ARM/F411, Xtensa/ESP32, AVR, SAM3X/Due, FPGA e
PLC/CLP, incluindo os consumidores de áudio e gráficos. Cada adaptador precisa
preservar a mesma trilha temporal sob fatores fixos e Livre, demonstrar
exclusão durante callbacks e provar cancelamento, erro, reset, DMA e MMIO.
Resultados e limitações atuais estão em
[EXCLUSAO_CONTINUA_GLOBAL.md](EXCLUSAO_CONTINUA_GLOBAL.md) e
[PLANO_IRQ_3X.md](PLANO_IRQ_3X.md); esses documentos registram gates ainda
abertos, não aceite global concluído.

Referência: branch `lqemu`, commit `65b04f42df89b7951be18130343d487ce2004690`. Auditoria em 22/12/2026. Implementação anterior permanece pausada. Este pacote propõe decisões; não autoriza nem executa simplificações. A solicitação atual prevalece sobre a ordem antiga do documento 85.

### Implementacao global incremental: fases de preparo e commit

O Core oferece o contrato comum `AcceptedStepParticipant`: primeiro solicita
o mesmo instante virtual aceito a todos os participantes, depois recolhe e
aplica as respostas. Os participantes sao registrados quando muda a lista de
execucao, sem RTTI ou busca de componentes no hot path. FPGA/GHDL usa esse
contrato para deixar processos independentes calcularem em paralelo; as saidas
so sao publicadas antes da continuacao do commit. O caminho serial
`advanceLockstep()` permanece para chamadores isolados.

O PLC executa scans em eventos temporizados, fora de cada passo eletrico, mas
segue a mesma regra de fases: inicia os workers devidos, envia todos os scans
para os processos independentes e so depois coleta resultados e publica as
saidas. `PlcRuntime::scan()` permanece como wrapper sincrono. A API de duas
fases bloqueia uma segunda requisicao na mesma instancia e nao avanca o tempo
aceito ate a resposta ser validada. Testes `plc_runtime` e
`plc_session_integration` passaram, incluindo duas instancias no mesmo
timestamp; o teste do Scheduler e FPGA/GHDL real tambem passou apos a
introducao do contrato comum. O teste da extensao
`npm run test:simulation-speed` passou em `extension/`.

Um diagnostico em `plc_runtime` alternou blocos seriais e sobrepostos para 40
pares de scans em dois workers ja iniciados. Quinze repeticoes passaram com os
outputs esperados. O speedup mediano foi 2,235x (faixa 1,593x..4,694x); tempo
total mediano 216,6 ms serial e 96,7 ms sobreposto. Os dados estao em
[R11 PLC scan overlap](execucao/r11-global-speed-mixed/plc-scan-overlap-alternating.txt).
O microbenchmark exclui inicializacao e cobre dois processos PLC; nao mede um
PLC nem o pacing global da simulacao.

O perfil do Scheduler em [R11](execucao/r11-global-speed-mixed/scheduler-phase-profile-rational1x.txt)
mostrou aproximadamente 1,94 ms de parede por iteracao e 28,8 us de CPU da
thread Scheduler; isso indicou espera externa como alvo de investigacao, sem
provar sozinho que todo o tempo estava no GHDL. A medicao-base do fixture de
duas instancias FPGA no processo serial foi 0,029551x. Com fan-out, o teste
real passou cinco vezes e preservou os resultados funcionais. O throughput foi
0,048195x, 0,040412x, 0,048943x, 0,047870x e 0,048025x (mediana 0,048025x;
+62,52% sobre a amostra-base; menor repeticao +36,75%). A ultima amostra foi
medida apos generalizar o contrato no Core. Os valores e comandos estao em
[R11 FPGA fan-out](execucao/r11-global-speed-mixed/fpga-pipeline-real-ghdl-repeats.txt).
E evidencia inicial de ganho, nao uma campanha A/B alternada: variacao do host
e da composicao dos processos ainda pode influenciar a comparacao. O teste
cobriu duas FPGAs e a matriz de fatores fixos/Livre com mistura FPGA+PLC; nao
estabelece throughput global nem ganhos para MCU/audio/graficos.

Este padrao aplica o requisito global: cada adaptador pode preparar trabalho
para o mesmo horizonte virtual, o Scheduler aguarda a barreira comum e so
entao publica efeitos. A generalizacao para MCU/CPU, PLC/CLP, audio, graficos
e perifericos requer APIs de preparacao/commit proprias a cada backend e
medicao de equivalencia; nem o fan-out FPGA nem o lote de scans PLC cumprem
esses gates por inferencia.

### Regra de globalizacao e ganhos em cascata

Toda mudanca de desempenho deve ser classificada em duas camadas: mecanismo
reutilizavel do Core (tempo virtual, barreiras, filas, cancelamento, medicao e
publicacao de efeitos) e adaptador de plataforma (CPU/ISA, FPGA, PLC/CLP,
audio, graficos ou periferico). Quando a operacao for semanticamente comum,
implementar o mecanismo uma vez no Core e migrar os consumidores; quando o
backend precisar de comportamento proprio, manter a adaptacao atras de uma
interface pequena, sem copiar o escalonador global.

As otimizacoes devem ser avaliadas tambem em conjunto e em cascata. Uma
reducao de travessias Core/backend pode, por exemplo, viabilizar lotes maiores;
um lote maior pode reduzir despertares e sincronizacoes; a publicacao em uma
barreira comum pode entao sobrepor plataformas independentes. Registrar o
ganho isolado e o combinado, incluindo regressao de qualquer plataforma e
composicao mista. Nao somar percentuais isolados nem generalizar resultado de
uma carga para outra.

Estado verificavel em 01/01/2027: `AcceptedStepParticipant` e contrato comum
do Core, adotado pela FPGA/GHDL; PLC aplica fases equivalentes no lote de
scans; MCU checked ainda nao participa dessa barreira e limita o caminho
continuo a uma instrucao por passo aceito. A reserva de entradas estaveis e a
fronteira de efeitos do MCU estao parcialmente instrumentadas, mas a reserva
nao alimenta um executor em lote seguro. Portanto, ainda nao existe uma
implementacao global de exclusao continua sem checkpoint, nem cobertura global
de velocidade. A proxima promocao arquitetural deve ligar reserva, limite de
evento, execucao CPU em lote e commit/cancelamento na fronteira comum antes de
habilitar lotes maiores; so depois deve ser portada para Xtensa, AVR/SAM3X,
FPGA, PLC/CLP, audio e graficos segundo as capacidades de cada backend.

## Resultado executivo

O projeto possui infraestrutura própria aproveitável, um backend ARM experimental e integrações reais com o Core. Ainda não possui um produto Light QEMU validado nas sete plataformas prioritárias. A maior divergência estratégica é que a sequência anterior privilegia F405/F401 e o encerramento do framework QEMU; o novo objetivo privilegia F411, Xtensa e AVR. Completar a sequência antiga integralmente antes de reavaliá-la pode consumir esforço sem entregar os alvos pedidos.

Recomenda-se **estratégia C, híbrida**, sujeita à segunda auditoria: preservar a implementação e os oráculos, decidir primeiro o contrato de ciclo de vida e fazer uma fatia vertical F411. Preservar TCG ARM/Xtensa até existir comparação que justifique substituí-lo. Tratar AVR como decisão experimental separada, não como motivo para reescrever ARM. Não continuar automaticamente a liberação de toda estrutura QOM como se ela fosse condição suficiente ou necessariamente o caminho mais barato para a primeira versão.

## Como ler as conclusões

- **C**: constatação em código/manifest/commit identificado.
- **M-nova**: execução nesta auditoria, com log preservado.
- **M-histórica**: resultado arquivado; não equivale a nova execução nem a desempenho da composição atual.
- **H**: hipótese/proposta; falta medição.
- **G**: indeterminado. Presença em inventário, SPDX ou teste verde não constitui revisão semântica completa.

Foram inventariados mecanicamente 879 arquivos textuais selecionados, 638 arestas de includes resolvidas e 139 relatórios de campanha. A lista completa de arquivos rastreados está no snapshot. Isso **não** significa leitura linha a linha de todo o repositório, de todos os fontes externos QEMU ou cobertura de todos os caminhos. O grafo lexical não resolve callbacks, linkagem, macros e dependências de tempo de vida. Componentes sem demonstração suficiente recebem G/F, em vez de serem aprovados por ausência de evidência.

## Respostas às 14 perguntas da solicitação

1. **Desenvolvido:** API de CPU v1/sintética e v2 ARM experimental; descritores F405/F401; memória/MMIO, fila de eventos e sinais; modelos ST e integração checked no Core; ampla infraestrutura diferencial; retirada progressiva de recursos nativos. Ver [estado](ESTADO_ATUAL.md).
2. **Falta:** concluir ciclo de sessão, distribuição, fidelidade/periféricos e hardware prioritário; F411 não está certificado por testes F401. Ver [matriz](MATRIZ_SUPORTE_HARDWARE.md) e [roteiro](ROADMAP_CONCLUSAO.md).
3. **Quanto é necessário:** não há percentual defensável por linhas/arquivos. CPU, memória, IRQ, tempo, reset e observabilidade são necessários; suas implementações genéricas inteiras não são automaticamente necessárias.
4. **Complexidade excessiva:** bootstrap `qemu_init`, estado global/QOM, filas e modelos de tempo coexistentes, scripts de composição com muitos inputs externos, múltiplos caminhos de integração. A necessidade de cada dependência deve ser provada no artefato ligado.
5. **Candidatos a remoção do perfil:** serviços de VM/servidor, migração, hot-plug de PC, consoles administrativos e arquiteturas sem alvo atual. Muitos já foram excluídos experimentalmente. Excluir novamente não gera ganho. Rede de aplicação ESP32, USB de placas e depuração não podem ser confundidos com esses serviços.
6. **Simplificar/substituir:** composição/build, configuração/bootstrap e domínio de objetos são candidatos. Memória rápida, invalidação de TB e IRQ não devem ser removidas por associação com funcionalidades genéricas. Classes B/C do [inventário](INVENTARIO_COMPONENTES.md).
7. **Preservar do QEMU:** tradutores, helpers arquiteturais necessários, cache/encadeamento de TB, invalidação e mecanismos corretos de exceção. A decisão é por arquitetura e carga, não por origem do código.
8. **Gargalos:** evidência histórica aponta sincronização, MMIO, rearme de timers, bordas observadas e posicionamento de threads; tradução isolada não foi o principal custo nas cargas antigas. Não extrapolar para firmware diferente ou AVR. Ver [desempenho](ANALISE_DESEMPENHO.md).
9. **Arquitetura:** API pequena por capacidades, backend por ISA, modelos por chip/IP, memória especializada e um contrato comum de tempo virtual com o Core. [Diagrama](ARQUITETURA_ALVO.md).
10. **Simplificar ou concluir:** corrigir o direcionamento e validar fronteiras antes de ampliar funcionalidades; evitar tanto reescrita total quanto conclusão indiscriminada do plano antigo. Recomendação ainda contestável.
11. **Preservar conhecimento:** decisões com evidência, alternativas, versões/fontes, modos negativos, limitações e comandos reproduzíveis. Protocolo em [registro](REGISTRO_DECISOES.md).
12. **Sequência:** revisão independente → contrato de sessão/ISA → build reproduzível/licenças → F411 vertical → ampliar cobertura → Xtensa/AVR/Due em trilhas com gates próprios → produto e desempenho global.
13. **Validar por outro agente:** contrato singleton/reinício, custo de concluir teardown versus isolamento, manutenção do TCG, prioridade F411 e critérios de v1. [Handoff](HANDOFF_SEGUNDA_AUDITORIA.md).
14. **Evidência faltante:** benchmark da composição final, execução prolongada/RSS, hardware físico, suporte prioritário, multicore Xtensa determinístico, ciclos físicos e pacote reconstruível sem scratchpad.

## Achados com prioridade

| ID | Gravidade | Evidência e consequência |
|---|---|---|
| A01 | corrigido e compilado/linkado em MSVC e MinGW | `engine/CMakeLists.txt` configura `-municode` para os clientes com `wmain` sob MinGW desde `98facc9f7`. O alvo foi recompilado em MSVC Release e, nesta atualização, configurado de forma limpa em MinGW/UCRT64 com o link final contendo `-municode`. Evidência e hash em [R11 MinGW Unicode](execucao/r11-mingw-unicode/README.md). Não foi executado contra DLL/firmware nesta verificação de build. |
| A02 | bloqueia restart/unload do runtime independente | ARM (`engine/cpu/tcg/arm_runtime.c`) mantém `runtime_claimed` após `close`; Xtensa (`xtensa_runtime.c`) também conserva `claimed`, enquanto ambos dependem de raízes QEMU registradas globalmente. `CheckedCpuSession` mantém os módulos nativos carregados. O serviço reutilizável permite épocas/sessões no caminho próprio, mas não prova reconstrução ou unload do runtime independente. Ver [serviço do Scheduler](SCHEDULER_SERVICO_R01.md) e [exclusão global](EXCLUSAO_CONTINUA_GLOBAL.md). |
| A03 | aceite completo F411 pendente | O piloto vertical parcial já executa HAL/CMSIS F411 reais com RCC/FLASH/PWR, GPIO e SysTick no Core e preserva traces entre fatores; isso supera a etapa de mera viabilidade. Continuam ausentes o aceite da placa completa, timers/AF/UART/DMA F411, USB, firmware arbitrário e bancada. Ver [HAL F411 R03](HAL_F411_R03.md). |
| A04 | risco arquitetural alto | Core Scheduler, `LqEvents` e timers nativos coexistem. O contrato de ordem/fase está sendo ligado experimentalmente; apagar uma fila sem mapear produtores pode perder eventos. |
| A05 | risco de manutenção/distribuição | Composições nativas dependem de manifests/objetos no scratchpad externo e de sobreposições geradas. Hashes verificam identidade; não disponibilizam, por si, todo fonte correspondente em checkout limpo. |
| A06 | risco de comunicação de suporte | Build portátil registra CPU sintética. Sucesso nesse build não aprova o TCG ou os sete chips. READMEs antigos e registros cronológicos usam escopos diferentes. |
| A07 | risco de escopo/licenças | “247 pendências” é estado histórico de auditoria por arquivo, não 247 bibliotecas a reescrever. Renomear/extrair código não altera automaticamente suas obrigações. |
| A08 | proveniência do pacote distribuído ainda aberta | O notice-audit histórico aceito mantém `version.rc_version.o` em `unresolvedObjects`. Um perfil experimental posterior identifica `version.rc` e registra dependências observadas, mas o depfile foi serializado para inventário, inclui `config-host.h` externo ao pacote e não substitui o delta de notices/fontes da composição distribuível. Ver o resultado [R10 recurso do produtor](../../engine/integration/qemu-static/results/2026-12-21-arm-core-ptimer-producer-resource.json) e [inventário](INVENTARIO_COMPONENTES.md). |

## Estratégias comparadas

Estimativas H para um **piloto vertical F411 delimitado**, um engenheiro experiente com revisão disponível, sem promessa de fidelidade completa, rádio/USB completo ou todos os chips. Faixas não foram calibradas por produtividade medida; o esforço total multiarquitetura é G e deve ser reestimado após os experimentos.

| Critério | A: simplificar já | B: concluir plano antigo | C: híbrida | D: núcleo novo |
|---|---|---|---|---|
| Esforço até piloto, semanas-pessoa H | 4–8 | 8–20 | 3–6 | 12–24 |
| Retrabalho | médio/alto | alto se fronteiras mudarem | baixo/médio se gates forem respeitados | alto |
| Regressão/perda de conhecimento | alta/média | média/baixa | média/baixa | alta/alta |
| Dependência QEMU | reduz antes da prova | mantém trajetória atual | retém partes medidas e isola genéricas | menor só após implementação extensa |
| Funcionalidades pendentes | ficam paradas | cobertas na ordem antiga | fatias de produto priorizadas | precisam ser reconstruídas |
| Desempenho | desconhecido | melhora apenas onde medido | otimização guiada por perfis | desconhecido; código pequeno não garante ganho |
| Manutenção e custo futuro | migração abrupta cara | complexidade herdada pode persistir | dois caminhos temporários exigem prazo de convergência | ISA/depuração/temporização sob nossa responsabilidade |
| Validação incremental/reuso | possível, com rupturas | alto reuso, entrega tardia dos novos alvos | alto reuso e comparações pequenas | exige novos oráculos e longo período de referência |

Contra C: manter dois caminhos pode perpetuar duplicação; mudanças de contrato podem atrasar também o piloto. B pode ser melhor se houver prova de que completar a limpeza restante custa menos que introduzir outro contrato. D pode ser melhor para AVR se o protótipo diferencial demonstrar vantagem. Nenhuma dessas alternativas está tecnicamente eliminada.

## Dependências e licenciamento

O núcleo C portátil é diferente do provedor nativo QEMU/GLib e do Core C++/Windows. A frase histórica “sem dependências” aplica-se ao primeiro, não ao produto integrado. O [inventário](INVENTARIO_COMPONENTES.md) identifica essa separação.

Manter notices, origem/commit, patches, scripts de build e fontes correspondentes da distribuição. A distinção entre GPLv2-only e GPLv2-or-later precisa ser feita por componente efetivamente ligado; o [guia oficial GNU](https://www.gnu.org/licenses/quick-guide-gplv3.pdf) condiciona a compatibilidade entre versões à concessão aplicável. Este pacote não reaprova juridicamente a distribuição nem trata ausência de SPDX como ausência de obrigação. Dependências indiretas, arquivos gerados, linkagem estática/dinâmica e dados/ROMs/firmwares precisam de revisão própria.

## Entrega e limites

Os dez documentos complementares fazem parte desta auditoria. Dados reproduzíveis ficam em `evidencias/`; o coletor é somente de leitura do produto. Nenhuma recomendação foi implementada. A etapa seguinte é crítica independente, com liberdade de rejeitar as conclusões. Medições antigas não foram repetidas como benchmark atual; a execução portátil e seus resultados estão explicitados no [plano de testes](PLANO_TESTES_REGRESSAO.md).

### Atualizacao da barreira global de passo aceito (R13, 2027-01-01)

`AcceptedStepParticipant` agora separa request, coleta, preparacao da
publicacao e publicacao staged. `executeAcceptedStepParticipants()` percorre
todos os participantes em cada fase e cancela todos quando request, coleta ou
preparacao falha. A publicacao final e `noexcept`; FPGA/GHDL valida as saidas e
reserva o dirty-set antes da primeira publicacao. Cancelar uma rodada nativa
iniciada encerra a FPGA em estado Faulted, pois GHDL nao pode retroceder.
Teste hermetico de ordem/falha passou e o fixture GHDL real passou nos fatores,
pausa, troca dinamica e mistura FPGA+PLC. Evidencia e limites: [R13 - barreira
global](execucao/r13-accepted-step-publish/README.md).

Isto amplia o mecanismo comum, mas nao promove a execucao continua global.
MCU ainda nao e participante; PLC possui protocolo equivalente proprio; audio,
graficos e DMA ainda precisam de contratos/adaptadores e verificacao. Nenhum
ganho de vazao foi atribuido a esta mudanca.

### Adocao PLC da barreira compartilhada (R14, 2027-01-01)

Os scans de PLC foram migrados para `executeAcceptedStepParticipants()` do
Core, alinhando request/coleta/publicacao staged com FPGA. As saidas PLC ainda
sao aplicadas pelo `SimulationSession` depois da barreira. As falhas esperadas
continuam isoladas por instancia; falhas inesperadas escapam para cancelamento
comum. CTest `plc_session_integration`, `accepted_step_participant` e o fixture
FPGA/GHDL com composicoes PLC passaram. Evidencia: [R14 - barreira PLC
compartilhada](execucao/r14-plc-shared-barrier/README.md).

A adocao e parcial e funcional: nao ha ganho de vazao medido; MCU checked ainda
nao e participante em lote seguro e audio/graficos/DMA permanecem sem migracao.

### Preparacao global antes de publicar efeitos (R16, 2027-01-01)

A barreira comum ganhou uma fase que valida e reserva recursos de publicacao
para todos os participantes antes de liberar a primeira mutacao. Request,
coleta e preparacao podem falhar: qualquer falha cancela toda a rodada sem
publicacao. O metodo final de publicacao e `noexcept`; FPGA/GHDL verifica que
cada saida staged existe e reserva o dirty-set antes do commit, contendo uma
falha local como estado Faulted. PLC usa o contrato compartilhado e valida os
destinos e conversoes das saidas ligadas ao Signal Engine antes de qualquer
publicacao; sinais e saidas eletricas sao aplicados dentro da fase de
publicacao. O lote reserva capacidade do dirty-set antes da coleta. O teste
injeta falha de preparacao e comprova cancelamento de todos sem publicar.
Build MSVC Release e CTest passaram para o contrato, PLC e GHDL real. Evidencia
e limites: [R16 - preparacao global de efeitos](execucao/r16-global-publish-prepare/README.md).

Isso fortalece a ordenacao e o tratamento de falha entre participantes; nao
prova rollback atomico depois de uma falha inesperada dentro de uma publicacao
`noexcept`, nem acelera throughput. MCU, DMA, graficos e a exclusao continua
global seguem gates separados.

### Matriz global de pacing de áudio (R15, 2027-01-01)

`audio_capture_test` agora integra o CTest para todos os fatores de produto:
1,00x, 1,50x, 2,00x, 2,50x, 3,00x e Livre. Em cada fator, a mesma captura
de 250 ms virtuais foi executada duas vezes, com dois assinantes independentes.
As seis configurações passaram e produziram 11.026 amostras por época, com o
mesmo hash de traço `f0a9b87136d79daaa41ad39a1a2521aae8cd5095d84dc837315bc720e025b476`.
Isso verifica cadência, timestamps e valores do áudio sob mudança do pacing
global; não mede nem promete throughput de áudio acima do tempo real.
Comando, escopo e limites: [R15 - matriz de áudio](execucao/r15-audio-speed/README.md).

Esta cobertura é transversal ao Core, mas não fecha o aceite global: FPGA e PLC
já têm cenários de fator/traço próprios; MCU checked segue limitado no IRQ100k;
DMA e gráficos ainda não têm adaptadores e traços equivalentes nessa matriz.
Cada plataforma e subsistema precisa passar a mesma classe de verificação e
medição antes de ser contado como globalmente promovido.

### Perfil de despachos nativos checked (R17, 2027-01-01)

Uma janela diagnostica F405 de 500 ms virtuais/50.000 IRQs registrou 600.000
chamadas nativas (12 por IRQ), 8.000.000 ciclos e 600.000 instrucoes. Nenhuma
chamada retornou sem trabalho: o caminho atual concede exatamente uma instrucao
guest por chamada nativa nessa carga. O tempo dentro das chamadas foi 778,430 ms.
Uma unica amostra sem profiling atingiu 0,251873x; a amostra instrumentada
atingiu 0,202819x e nao deve ser comparada causalmente com a primeira. O achado
quantifica o corte local e reforca a necessidade de janelas temporais seguras;
nao prova que um lote futuro seja seguro nem que o custo se transfira a FPGA,
PLC, audio ou graficos. Evidencia, hashes e limites: [R17 - perfil nativo]
(execucao/r17-native-dispatch-profile/README.md).

### Regra de promocao global, sem checkpoint por bloco

O controle de ritmo pertence ao `Scheduler` compartilhado: `realTimeRate=1`
representa tempo real, valores maiores pedem mais tempo virtual por segundo de
parede e `0` libera o pacing. Esse relogio comum ja coordena o avanco da sessao;
isso, por si so, nao prova que cada executor consiga sustentar o fator pedido.
As frequencias configuradas de CPU/perifericos permanecem invariantes e os
tracos virtuais de IRQ, DMA, MMIO, audio, video e demais saidas precisam manter
instantes e ordem.

Por decisao de escopo, a promocao e global ao Core e nao pode ser declarada
concluida por um ganho isolado no MCU. CPU checked (ARM, Xtensa e AVR/SAM3X),
FPGA, PLC/CLP, solver, DMA e consumidores de audio/graficos devem participar do
contrato compartilhado de janela aceita ou declarar incapacidade e forcar o
fallback seguro. Cada janela precisa limitar o trabalho pelo primeiro evento
visivel, incluindo observadores quietos, entradas, comandos, MMIO e publicacao
de efeitos; mudancas concorrentes devem interromper o lote antes de ultrapassar
essa fronteira. A barreira de passo aceito atual continua util para ordenar
publicacoes no mesmo instante, mas nao equivale a uma lease de intervalo.

O caminho normal deve continuar sem checkpoint por bloco. A existencia de APIs
experimentais de checkpoint nao muda esse fato nem prova que possam ser
apagadas globalmente. A remocao so pode ocorrer quando cada backend e
participante tiver exclusao continua, cancelamento/terminalidade seguros e
evidencia de equivalencia de traco em falhas e eventos concorrentes. Ate la,
qualquer participante sem declaracao completa usa processamento por unidade.
O atual gargalo R17 e MCU-only (uma instrucao por chamada); logo a proxima
mudanca de codigo deve introduzir e consumir uma janela compartilhada de
execucao, sem aumentar esse lote por uma excecao local. O aceite final exige
medicoes pareadas e tracos invariantes nas composicoes mistas, alem de
demonstrar a capacidade de 3,00x ou reportar claramente que a maquina nao a
sustentou.

### Ligacao das declaracoes checked do MCU (R18, 2027-01-01)

O caminho que prepara janelas do MCU agora publica tambem a estabilidade do
produtor `NativeCpu` associado ao guard de acesso aceito. O produtor de
propriedade de memoria declara estabilidade quando nao ha memoria emprestada;
quando existe memoria, a declaracao continua condicionada a armazenamento
gerenciado e pronto. A declaracao de entradas/perifericos continua limitada
pelos respectivos prazos e a janela resultante e recusada se algum produtor
falhar.

O alvo `checked_cpu_scheduler_test` compilou em MSVC Release apos essa ligacao.
Os testes hermeticos `scheduler_input_domain` e `scheduler_prepared_inputs`
tambem compilaram e passaram. O executavel checked exige provider/descritor
externos e nao esta registrado no CTest; portanto, a compilacao nao e teste de
runtime do publisher. Isto corrige produtores que antes permaneciam
desconhecidos e torna possivel uma amostra mais completa do dominio checked.
Ainda nao conecta a janela a um
executor normal sem checkpoint: o callback de preparacao continua dentro do
caminho de especulacao/fence, e a execucao checked regular permanece no
fallback por unidade. Nao ha ganho de vazao medido nesta etapa, nem promocao
global para Xtensa, AVR/SAM3X, FPGA, PLC/CLP, DMA, audio ou graficos.

Depois, o fixture integrado `checked_peripheral_inputs_test` foi recompilado e
executado com provider ARM real e descritor F405 composto a partir dos XMLs do
repositorio. Os modos sem memoria gerenciada, totalmente gerenciado e misto
passaram em duas epocas cada. Todos cobriram `NativeCpu`; entradas sujas
continuaram descobertas, memoria nao gerenciada/mista continuou bloqueando
fechamento, e nenhum caso reportou falha/alteracao de trace. Mesmo no modo
totalmente gerenciado e limpo, `globalWindowClosed=0`: ainda faltam declaracoes
de outros hooks/participantes do Core. Esse runtime comprova a ligacao do
publisher e os fallbacks locais, nao um lote futuro ou aumento de velocidade.

O diagnostico do caso limpo registrou `requiredKinds=16383`,
`coveredKinds=163`, `missingKinds=16220`, cinco produtores e zero produtores
desconhecidos. Portanto, a recusa atual nao vem de lacunas restantes entre os
produtores do MCU. Faltam contratos para `Settle`, `StepBegin`, `StepCommit`,
`StableStep`, `AdvanceLimits`, `BeforeExecution`, `TimeSettled`, `Rest`,
`Artifact` e `FlowControl`. Sao atividades/hooks que precisam ser coordenados
no avanco aceito; marca-los como inalterados seria uma promessa incorreta. A
proxima promocao precisa dar a esses trabalhos uma fase compartilhada de
participacao/execucao por intervalo e manter os produtores de entrada como
limites de estabilidade separados.

### Integracao dos hooks consumidos e FlowControl sem perda (R19, 2027-01-01)

O callback `BeforeExecution` agora e tratado como pendente ate sua execucao
bem-sucedida. Apos consumir a preparacao do ciclo, ele deixa de ser uma entrada
necessaria para fechar a janela daquele ciclo; se o callback falhar, a
declaracao continua pendente. O teste hermetico cobre a execucao unica e a
retirada do bit correspondente, sem remover os outros requisitos do Scheduler.

O Core publica `FlowControl` como incondicionalmente pronto somente enquanto
nao houver assinatura lossless do gravador. A entrada e invalidada antes e
depois da mutacao efetiva de adicionar/remover assinatura, e permanece
desconhecida durante a vida de uma assinatura lossless. Isso fecha essa fonte
no caso sem consumidores lossless, mas nao atesta a capacidade de uma assinatura lossless de aceitar dados durante
uma janela futura.

Evidencia em MSVC Release: `scheduler_input_domain_test` compilou e passou
(CTest 1/1). O fixture `checked_peripheral_inputs_test`, com provider ARM real,
passou no modo `runtime-owned`, mantendo recusas de memoria e perifericos e sem
falha latched. A auditoria do caso limpo mudou de cinco para seis produtores;
`requiredKinds=15871`, `coveredKinds=8355`, `missingKinds=7516` e
`unknown=0`. A reducao inclui `BeforeExecution` consumido e `FlowControl`
declarado. A janela global continua fechada: ainda faltam `Settle`, `StepBegin`,
`StepCommit`, `StableStep`, `AdvanceLimits`, `TimeSettled`, `Rest` e `Artifact`.
Nao foi implementado ou medido lote de execucao, portanto esta integracao nao
representa ganho de throughput nem promocao sem checkpoint.

### Retirada de Rest da mascara de entradas futuras (R20, 2027-01-01)

`Rest` nao participa do intervalo que `runUntil` esta processando. O Scheduler
chama esse callback depois do retorno do avanco ou durante a pausa, quando o
tempo virtual nao progride; na sessao, ele publica o snapshot da UI. A mascara
de estabilidade deixou de exigir `Rest`, sem remover o callback nem pular sua
publicacao. Alterar o callback ainda invalida a revisao ativa do dominio e
cancela uma janela em andamento.

O teste `scheduler_input_domain` agora instala o callback e verifica que
`BeforeExecution` consumido e `Rest` ausente nao sao requisitos para fechar a
janela. Isso reduz mais um hook de ciclo de vida, sem declarar estaveis sinais,
limites, eventos QEMU ou participantes de passo aceito. A integracao global
continua sem lote de execucao e sem ganho de vazao medido. Em MSVC Release,
`scheduler_input_domain` passou (CTest 1/1) e o fixture F405 ARM integrado
passou em `runtime-owned`, mantendo as recusas de memoria/perifericos. O
diagnostico agora registra `requiredKinds=13823`, `coveredKinds=8355`,
`missingKinds=5468`, seis produtores e `unknown=0`; a janela ainda esta
fechada.

### Gate do caminho MMIO para batching normal (R21, 2027-01-01)

A sessao ainda cria todo MCU checked com `Inputs::Continuous` em
`McuComponentChecked.cpp`. Nesse modo, `CheckedCpuScheduler::step()` limita o
grant a uma unidade. O callback checked de `McuComponentChecked` permite
leitura futura apenas com preview puro e recibo de commit. Escritas futuras
sao enfileiradas pelo `CheckedCpuScheduler` e chegam ao callback da placa no
instante aceito (`Scheduler::nowNs()==at`). Os testes `CheckedCpuContinuousTest` e
`CheckedAvrSchedulerTest` validam essa ordem entre settle, leitura, escrita,
IRQ e ciclo.

Portanto, trocar a sessao para `Inputs::Discrete` ou elevar `m_maximum` nao e
uma promocao valida: o modo discreto pode executar ate um evento futuro e o
callback da placa atual nao tem staging geral de leitura/escrita para esse
tempo. A proxima etapa de throughput precisa acrescentar um recibo transacional
de MMIO no Core: leitura antecipada pura quando o dispositivo a declarar,
mutacao side-effectful staged no timestamp exato, e interrupcao/retorno antes
de qualquer evento ou observador concorrente. Dispositivos que nao implementem
essa capacidade devem continuar no caminho unitario. A mesma interface deve
servir a ARM, Xtensa, AVR e SAM3X no adapter checked comum; a session so pode
selecionar batching quando solver/sinais/consumidores tambem declararem a
fronteira. Essa promocao ainda nao esta implementada e precisa provar traco e
throughput em campanhas pareadas antes de retirar o fallback. Evidencia
reconstruida em MSVC Release: `checked_cpu_continuous_test` passou com o
provider ARM real a 16 MHz, confirmando read em 125 ns, write em 188 ns,
settle/rollback adaptativo e tres ciclos contabilizados. O alvo nao e CTest e
foi executado diretamente com o descritor F405 de fixture.

### Contrato inicial de preview puro para leitura MMIO (R22, 2027-01-01)

As interfaces privadas `CheckedTimedModule` e `CheckedSubwordModule` agora
oferecem preview opt-in para leitura futura. O default retorna `nullopt`, entao
modulos legados continuam sem permissao para lookahead. O contrato exige que o
preview nao altere o estado e que o Core repita uma unica leitura no timestamp
aceito, conferindo o valor antes de liberar o CPU. O modulo de controle de
clock FLASH/PWR do STM32 implementa esse preview para o registrador suportado.

O callback checked do MCU agora aceita uma leitura futura somente quando o
modulo oferece preview. Ele devolve ao scheduler uma leitura com commit que
executa no timestamp aceito e verifica a igualdade. Larguras ou enderecos sem
capacidade continuam recusados. O teste `checked_stm32_rcc_test` ganhou um modo
isolado `preview-only`; em MSVC Release, compilou e passou com provider ARM real
e descriptor F411, imprimindo `pure=verified replay=stable`.

Isto prova a propriedade local do preview e do replay, mas ainda nao prova uma
janela de execucao: a sessao continua em `Inputs::Continuous`, nao ha lease
compartilhada de solver/sinais, e nenhum benchmark mediu aumento de vazao.
Tambem nao ha previews implementados para timers, USART, DMA ou as demais
familias/plataformas. O gate R21 permanece aberto; este contrato e uma base
transacional, nao uma promocao de batching ou da remocao de checkpoint.

### Passagem do recibo futuro pelo scheduler checked (R23, 2027-01-01)

O scheduler checked deixou de rejeitar uma leitura futura antes de chamar o
adapter. A permissao agora depende do callback do Board: ele precisa retornar
um valor de preview e um commit para o instante MMIO. O commit continua na fila
do Scheduler, e o stop de MMIO impede que o CPU execute a proxima instrucao ate
o evento de confirmacao. O caminho de escrita e a politica de grants continuaram
inalterados.

O fixture `checked_cpu_continuous_test` ganhou a variante `lookahead`, usando
grant discreto e um recibo MMIO com timestamp futuro. Em MSVC Release, ela
passou com provider ARM: preview no ciclo 2 (`125 ns`), commit no instante
aceito e escrita no ciclo 3 (`188 ns`), com tres ciclos/instrucoes e lease
retirada. A variante continua tambem passou com os mesmos tres ciclos e
timestamps, cobrindo a nao regressao do caminho continuo.

Esse teste exercita o scheduler com um Board de fixture. Separadamente, o
callback concreto de `McuComponentChecked` implementa preview e commit
verificado para leituras futuras. A sessao HAL real executa `HAL_GPIO_ReadPin`,
mas ainda em grants de uma unidade; a janela global continua sem contrato de
solver, sinais, comandos e observadores. Portanto nao ha ganho de desempenho
medido e nao foi aberta a promocao global nem para MCU nem para outras
plataformas.

### Recibo obrigatorio para leitura futura (R24, 2027-01-02)

Depois de permitir que o adapter avalie uma leitura MMIO futura, o scheduler
agora exige que essa leitura devolva um commit. Se a leitura ocorrer depois do
tempo Core aceito e nao houver recibo, a chamada falha antes de o CPU poder
continuar. Isso impede que uma implementacao de Board entregue apenas o valor
preview e deixe sem confirmacao a leitura efetiva no timestamp do hardware.

A variante `lookahead` de `checked_cpu_continuous_test` compilou e passou de
novo em MSVC Release com provider ARM: leitura futura a 125 ns, commit no
instante aceito e escrita a 188 ns. A variante continua ja tinha passado em
R23. O recibo obrigatorio ainda nao tem um caso negativo dedicado. A
integracao concreta existe no callback de `McuComponentChecked`, mas nao era
exercitada pelo teste HAL end-to-end. O lease global de solver/sinais e a
janela de batch continuam pendentes. Nenhum aumento de throughput foi medido.

### Preview puro e acesso subword de GPIO STM32 (R25, 2027-01-02)

O adapter checked de GPIO STM32 agora declara suporte a leitura temporizada e
larguras de 8, 16 e 32 bits nos registradores implementados. O LCKR continua
restrito a word: sua leitura altera a sequencia de trava, entao o preview roda
em uma copia do estado GPIO e a leitura efetiva marca a mutacao antes de
avancar essa sequencia. Escritas subword passam pelo mesmo guard de acesso,
atualizam AF e invalidam os snapshots de entradas/captura.

O modo `preview-only` do teste do adapter repetiu previews em 15
combinacoes de modulo/largura, confirmou estabilidade entre chamadas e
comparou o replay no timestamp aceito. Os firmwares HAL reais F411 e F401
tambem executaram uma escrita byte no BSRR e preservaram a forma de onda
observada; os oraculos agora verificam essa operacao positiva separadamente
das escritas word periodicas. A validacao foi compilada em MSVC Release com o
provider ARM real.

R25 amplia a cobertura local de MMIO, mas nao cria uma janela de batch na
sessao real, nao implementa lease global de solver/sinais e nao mede aumento
de throughput. O caminho da sessao continua sem prova de equivalencia global;
FPGA, CLP, audio, graficos e outras familias MCU seguem sem validacao de fator
acelerado. Portanto esta etapa nao fecha os gates de execucao sem checkpoint
nem demonstra 1,5x–3,0x.

### Estado real do recibo no callback MCU (R26, 2027-01-02)

A auditoria de R23/R24 dizia que a integracao concreta no callback MCU ainda
faltava. A leitura atual de `McuComponentChecked.cpp` corrige essa afirmacao:
quando `at>Scheduler::nowNs()`, o callback encontra o modulo, exige capacidade
de preview puro, retorna valor e recibo; o `CheckedCpuScheduler` enfileira o
recibo e nao retoma a CPU ate o commit. O commit executa a leitura efetiva no
instante aceito e falha se o valor divergir. O caminho tambem trata leituras
subword por `CheckedSubwordModule` e word por `CheckedTimedModule`.

Foi adicionado ao perfil do `CheckedCpuScheduler` o par de contadores
`futureReadReceipts`/`committedFutureReadReceipts`. Os testes HAL F411/F401
compilados e executados em MSVC Release afirmam que ambos ficam em zero no
modo de sessao atual. O firmware chama `HAL_GPIO_ReadPin`, mas o grant de uma
unidade evita que seu timestamp fique a frente de `now`; o callback concreto
ainda nao foi exercitado end-to-end com lookahead. O recibo resolve a
seguranca daquela leitura quando usado, mas nao abre batching. Escritas
futuras ja tem staging por acesso no scheduler; ainda falta prova end-to-end
de que o commit futuro foi exercitado, e GPIO/FLASH/PWR sao os unicos previews
STM32 exercitados aqui. O proximo trabalho deve habilitar o lote ao horizonte global
reservado e provar um recibo concreto positivo, sem inferir seguranca de
preview MMIO como estabilidade de solver/sinais.

### MCU ainda fora da barreira AcceptedStepParticipant (R27, 2027-01-02)

A fronteira comum do Core nao inclui o MCU checked. Em
`SimulationSession.cpp`, `m_acceptedStepParticipants` e populado por
`dynamic_cast<simulation::AcceptedStepParticipant*>`; `FpgaComponent` declara
e implementa essa interface. Os scans PLC fazem uma rodada propria de
request/collect/publication. `McuComponent` nao implementa o contrato e seu
`CheckedCpuScheduler` continua sendo armado como timer settled, com grant de
uma unidade no modo `Inputs::Continuous`.

A barreira FPGA/PLC prepara e publica respostas de processos externos em um
passo aceito, mas nao constitui por si uma reserva de entradas para a CPU MCU.
Para incluir MCU, a preparacao precisa limitar ciclos ao horizonte compartilhado
de `AcceptedInputs`, solver, comandos, observadores e eventos; MMIO de leitura
futura precisa de preview e recibo. Escritas ja sao enfileiradas por acesso,
mas o lote precisa provar que essa fila, IRQ e DMA preservam staging e ordem
ate o commit. Cancelamento e falha entre request,
collect e prepare precisam impedir publicacao parcial entre plataformas.

Existe um mecanismo candidato documentado em
[RENDEZVOUS_MMIO_R10.md](RENDEZVOUS_MMIO_R10.md): 164 processos nativos
passaram e o fixture de 43 instrucoes reduziu chamadas `run` de 44 para 10,
parando antes do callback MMIO nao admitido e retomando a instrucao sem
repetir seus efeitos. Essa prova usa DLL diagnostica/host MMIO de teste, nao
esta integrada ao Scheduler de producao e nao mediu throughput do circuito.

Esse e o proximo gate de implementacao: integrar uma capability por instancia
ao driver MCU, limitada pela menor fronteira de CPU, entradas aceitas,
periferico, solver, comando, observador e evento. O rendezvous deve parar antes
de qualquer MMIO nao admitido; a continuacao precisa preservar contador/clock,
IRQ e estado TCG sem snapshot por instrucao. Escritas ja usam commits
agendados, mas a sequencia de commits, IRQ e DMA precisa ficar ordenada ate a
publicacao aceita. A prova deve repetir traces MMIO/RAM completos e IRQ100k
com o scheduler real, incluindo negativos, cancelamento e falha. So depois a
capability pode sair do perfil experimental e ser adotada por Xtensa,
AVR/SAM3X e os demais consumidores globais.

### Reconstrucao do host e limite da janela de entradas (R28, 2027-01-02)

O alvo `checked_mcu_group_test` foi recompilado no build MSVC
`build/global-position` contra o Core atual. O executavel nao esta registrado
no CTest desse build (`ctest -R checked_mcu_group_test` encontrou zero testes),
entao a fixture precisa ser chamada diretamente com provider, descritor,
firmware, fator e clock. A variante `--clock-refused` passou, confirmando
recusa terminal e liberacao de leases; a rota normal de dois cores ainda
termina com `checked service is terminal after execution shutdown`, ja
registrado no resultado R10 para retry apos recusa parcial. Nenhum desses
resultados e uma medida de throughput.

A leitura do caminho atual tambem fecha uma ambiguidade do gate R27:
`publishAcceptedInputWindow()` publica uma promessa por produtor, mas o pump
continuo usa grant de uma instrucao e nao observa uma revogacao durante uma
chamada nativa. `speculationInputWindow()` oferece validacao e poll somente
sob fence privado do Scheduler; nao e seguro reaproveita-lo como lease no
caminho normal sem rollback/retomada da CPU. A proxima alteracao de lote deve
adicionar uma revogacao efetiva observavel pelo native run, preservar efeitos
MMIO/IRQ/DMA em diario ordenado e limitar o grant pela menor fronteira aceita.
Subir `maximumCycles` ou trocar `Inputs::Continuous` isoladamente nao atende
essas condicoes e pode adiantar efeitos sobre o Core.

### Admissao de MMIO em lote: ganho e gate de tempo (R29, 2027-01-02)

Foi reproduzido um defeito que impedia sequer exercitar o opt-in
`LASECSIMUL_LQEMU_DISCRETE_ADMISSION=1`: `initializeTimer()` instalava outra
vez o mesmo accepted-access guard quando o Scheduler substituia o timer.
Agora o produtor e o guard sao instalados uma vez; a segunda inicializacao
troca somente o timer. `checked_mcu_session_test` passou no caminho normal e
com o opt-in, ambos a 16 MHz e origem zero, preservando exatamente escrita em
188 ns, leitura em 250 ns e eco em 313 ns.

Uma campanha privada comparou a configuracao continua de producao com uma
variante de benchmark que construiu `McuComponentChecked` em `Inputs::Discrete`
e ativou o guard de MMIO. Cada caso rodou 500 ms virtuais, 100 ms de warmup e
50.000 interrupcoes a 100 kHz; foram sete rodadas por frequencia. Em 100 kHz,
a mediana mudou de 0,2891x para 0,5083x (1,76x sobre a base). Em 10 kHz,
2,878x para 4,846x; em 1 kHz, 24,18x para 32,36x. No diagnostico de 100 kHz,
as chamadas `run` cairam de 600 mil para 150 mil, o tempo nativo medido de
648 ms para 343 ms e o custo de settle de 56,8 ms para 22,6 ms. A reducao de
chamadas e real e aponta para o despacho por instrucao/MMIO como custo
dominante restante.

Esse resultado nao promove a variante: o teste de IRQ comprova contagem e
frequencia da rotina, mas nao cobre produtores assincronos, solver analogico,
DMA real, leituras futuras com recibos, nem interacao FPGA/PLC/audio/graficos.
O trace privado de leitura futura continua em zero. A variante ainda usa
`Inputs::Discrete` somente no benchmark; producao permanece continua. O
proximo gate e comparar traces completos de RAM/MMIO/IRQ/DMA e eventos aceitos
sob fronteira global e cancelamento/revogacao, mantendo os timestamps. O alvo
de 3,00x continua aberto.

### Experimento de escrita MMIO futura (R30, 2027-01-02)

Foi criada uma segunda variante privada do benchmark. Ela conserva o modo
`Inputs::Discrete`, mas remove a recusa de escrita MMIO cujo timestamp de
conclusao ainda esta no futuro e permite que o grant nativo avance ate o
orcamento calculado para a proxima fronteira do Scheduler. As escritas ainda
passam por `commit(ns, ...)`, portanto sao enfileiradas no timestamp virtual
calculado pelo ciclo da instrucao. A alteracao existe apenas como fonte
temporaria gerada pelo benchmark; nenhum codigo de producao foi promovido.

Smoke e campanha de sete rodadas passaram com 50.000 IRQs a 100 kHz e as
contagens esperadas em 1 kHz e 10 kHz. Na campanha, as medianas foram 35,47x,
5,745x e 0,6058x, respectivamente. A comparacao com a variante discreta de
R29 mostra melhoria adicional de aproximadamente 19% em 100 kHz (0,5083x para
0,6058x). O diagnostico contabilizou 120.007 chamadas nativas contra 150.000
em R29. A verificacao do harness confirma contagem de IRQ e encerramento, mas
nao verifica a ordem integral de RAM/MMIO nem a coincidencia de todos os
timestamps com a variante de producao. Logo, este resultado e evidencia de
desempenho experimental, nao prova de equivalencia temporal ou de seguranca
para produtores assincronos.

O teste de sessao foi entao linkado contra os mesmos objetos candidatos e
executado a 16 MHz. Ele nao alcancou a pausa esperada em 20 segundos e falhou
no limite de espera do teste. A variante permite escrita MMIO futura, mas o
contrato atual de admissao aplica um unico `allowed_cycle` a leituras e
escritas. Assim, ela tambem admite uma leitura futura, embora o callback de
leitura ainda nao tenha recibo de commit futuro. Isso impede aprovar esta
variante e identifica o proximo trabalho: separar a fronteira de admissao de
leitura e escrita no contrato experimental, manter leituras limitadas ao
timestamp aceito, e somente entao repetir o teste integral de escrita/leitura,
IRQ e RAM nos timestamps de fronteira. Depois ainda faltam revogacao de grants
e entradas externas concorrentes. A variante permanece fora da producao e nao
altera a decisao arquitetural global.

### Fronteiras separadas e staging por instrucao (R31, 2027-01-02)

O contrato experimental foi atualizado para a versao 2: leitura e escrita
MMIO carregam limites de ciclo independentes. O Scheduler limita leituras ao
ciclo ja aceito e pode admitir escritas ate o budget da fronteira seguinte.
Uma escrita futura nao e publicada durante o callback nativo: fica staged ate
o Scheduler contabilizar a aposentadoria do ciclo da instrucao. Se uma leitura
for adiada nesse ciclo, todas as escritas staged do mesmo ciclo sao descartadas
antes da repeticao. Isso preserva o efeito externo da instrucao como unidade e
evita duplicar a escrita quando o Core autoriza a leitura depois.

O alvo `lasecsimul-core` e `checked_mcu_session_test` recompilou com a nova
estrutura e o cliente C de admissao compilou com os campos separados. Ainda
nao ha validacao runtime para este contrato: o provider de receita nativa
disponivel nesta maquina nao implementa o clock do provider atual, portanto o
teste para em `set_hz` antes de chegar a MMIO. Nao se deve usar esse resultado
como aprovacao nem como regressao de tempo do candidato. O proximo gate e
reconstruir o provider a partir da mesma receita/linhagem do provider usado na
campanha R15, confirmar o API v2, e entao repetir os traces completos e a
campanha de desempenho. O caminho continua experimental e nao esta promovido.

### Gate de provider R31: receita congelada inclui checkpoint (R32, 2027-01-02)

A receita R15 foi localizada e seu hash corresponde ao provider usado na
campanha. As tres unidades de admissao recompilaram, mas o link da API v2
falhou: objetos congelados de `m_helper.c` e `cputlb.c` referenciam
`lq_tcg_arm_checkpoint_before_helper_memory` e
`lq_tcg_arm_checkpoint_before_mmio`. O provider pai tambem ja exporta
`lq_cpu_checkpoint_api` e `lq_cpu_io_admission_api`; portanto esta receita
contém checkpoint e uma versao anterior da API de admissao.

A implementacao atual das barreiras inclui `arm_checkpoint.inc`, que depende
de `direct_checkpoint_capture.h`; esse header e a receita-fonte completa nao
estao no checkout atual. O overlay nao pode reconstruir esses simbolos com
fidelidade a partir dos objetos congelados. Stubs fariam o link passar, mas
quebrariam checkpoint em runtime, entao foram descartados. O build da API v2
continua sem provider validado e nenhuma medicao R31 de runtime ou desempenho
foi aceita. O proximo gate e recuperar/versionar a fonte completa de
checkpoint e sua receita, ou gerar um provider pai alinhado com o checkout;
depois repetir a sessao e a campanha de IRQ antes de qualquer promocao.

Como ajuste de ferramenta, `pin_io_admission_exports.py` e
`build_io_admission.py` agora preservam a tabela de exports quando a API de
admissao ja existe no provider pai, em vez de assumir que ela sempre sera um
export novo. Isso corrige uma premissa antiga da ferramenta, mas nao contorna
o bloqueio de link descrito acima.

### Correcao do gate R32 e composicao completa do provider (R33, 2027-01-02)

A conclusao R32 de que `direct_checkpoint_capture.h` nao estava no checkout
estava errada. O header e as fontes de checkpoint estao versionados. O erro
real era o overlay R31 recompilar unidades base sem recompor os includes e
owners experimentais de checkpoint que a receita congelada usava. O R32
continua valido quanto ao link quebrado daquele overlay, mas nao quanto a
ausencia da fonte.

`build_io_admission.py` agora recompõe os owners de instancia, engine,
snapshot, NVIC e ptimer e registra os fechamentos e hashes. O provider foi
linkado preservando 716 dos 722 objetos da receita R15 e todos os 205 exports
do pai. O provider v2 resultante tem SHA-256
`026773e7cdc4c3369d3a953a17f27d6907f484cad1170dbf10aac642694657ab`.
O relatorio verificavel fica em
`execucao/r29-split-mmio-provider/report.json` e
`execucao/r29-split-mmio-provider/native-report.json`.

A matriz `execucao/r31-io-admission-v2-matrix/report.json` passou 96 processos:
duas frequencias, oito variantes de firmware, backends exclusive/service e
referencia legada, admissao desabilitada e habilitada. A referencia v1 e
tratada como controle sem a capability v2. A sessao checked com staging v2
passou no firmware sintetico a 16 MHz: escrita em 188 ns, leitura em 250 ns e
eco em 313 ns, com IRQ diferida, encerramento e leases retirados. O firmware
externo que falhou antes usa escrita byte num fixture sem capability subword;
esse caso nao valida staging e nao foi contado como falha do contrato v2.

### Campanha pareada do staging MMIO v2 (R34, 2027-01-02)

Foram executadas sete rodadas de 500 ms virtuais em cada frequencia com o
mesmo Core, provider, clock, fixture e afinidade. Em 100 kHz, a configuracao
de producao mediu mediana `0,25338x` (faixa `0,23358x–0,25949x`) e a variante
com limites separados e staging por instrucao mediu `0,60156x`
(`0,58232x–0,61244x`), ganho relativo de `2,37x`. Em 10 kHz, as medianas
foram `2,56328x` e `5,76367x` (`2,25x` relativo); em 1 kHz, `21,58988x` e
`36,79555x` (`1,70x` relativo). Cada rodada de 100 kHz processou 50.000 IRQs
no intervalo virtual de 500 ms.

No perfil de diagnostico de 100 kHz, as chamadas nativas cairam de 600.000
para 100.000 e o tempo nativo de 702,4 ms para 250,1 ms; o custo medido de
admissao foi 41,3 ms, contra 98,1 ms de settle na producao. O ganho de
chamadas Core/native foi preservado pela versao v2, sem read receipts futuros
nesse fixture. A mediana de `0,60156x` ainda fica abaixo do tempo real e muito
abaixo de `3,00x`; a variante segue experimental e o aceite global nao esta
fechado. Dados completos: `execucao/r33-split-mmio-full/report.json` e
`execucao/r34-split-mmio-production-full/report.json`.

O gargalo restante a atacar e a propria passagem nativa por janela curta:
mesmo com seis instrucoes medias por `run`, o caminho v2 fez 100.000 chamadas
e consumiu cerca de 250 ms de CPU nativa para 500 ms virtuais. Uma proxima
otimizacao precisa reduzir trabalho por fronteira com um request nativo
combinado de configuracao/admissao/execucao/recibo, mantendo limite de leitura,
staging atomico de escrita, IRQ e timestamp aceito. Isso ainda precisa ser
provado contra os mesmos traces e contra revogacao concorrente antes de ser
generalizado a Xtensa, AVR/SAM3X, FPGA, PLC/CLP, audio e graficos.

### Request nativo combinado de admissao e execucao (R35-R43, 2027-01-02)

Foi acrescentado ao fim da tabela opcional `LqCpuIoAdmissionApi` um ponteiro
opcional `run_admitted`. O caminho ARM exclusivo e o servico ARM executam
configuracao, uma chamada `run`, captura do recibo e desativacao dentro de um
unico despacho do proprietario. Consumers antigos continuam aceitos pelo
prefixo de `struct_size`; providers sem o campo usam o fluxo v2 anterior.
O Scheduler ainda consulta generation/revision antes do request, de modo que
resta uma travessia para consulta; a configuracao/run/recibo/desativacao deixa
de fazer quatro despachos independentes. A admissao segue opt-in, desabilitada
fora do request e limitada ao backend ARM que implementa a capability.

O provider candidato preservou os 205 exports, reutilizou 716 dos 722 objetos
da receita e recompilou seis unidades. SHA-256:
`c950477f4d3ae78a788c6f003524d64b4d9deb419e744cb91246a1407b89d654`.
A matriz funcional passou em 128 processos, incluindo 32 requests atomicos,
32 controles com provider legado, ARM exclusivo/servico, duas frequencias e
oito firmwares. Eventos, estados e RAM coincidiram com os controles; o teste
tambem verificou que a admissao estava desabilitada ao sair do request. Os
relatorios estao em `execucao/r35-atomic-mmio-run/native-report.json` e
`execucao/r37-atomic-mmio-run-matrix/report.json`.

Campanha pareada de sete rodadas, mesma compilacao do Core e mesmo provider,
clock, fixture e afinidade. As medianas candidato/producao foram `37,0066x` /
`26,0652x` em 1 kHz, `6,5025x` / `3,1594x` em 10 kHz e `0,67593x` / `0,31460x`
em 100 kHz. Em 100 kHz, o ganho relativo foi `2,15x`. Ambos processaram
50.000 IRQs, 8.000.000 ciclos medidos e 600.000 instrucoes no intervalo de
500 ms virtuais. No perfil diagnostico, as chamadas de run cairam de 600.000
para 100.000 e o tempo nativo medido caiu de 644,6 ms para 252,0 ms; admissao
combinada custou 16,1 ms. Os dados estao em
`execucao/r42-atomic-mmio-candidate-full/report.json` e
`execucao/r43-atomic-mmio-production-full/report.json`.

Este ganho reduz o custo de travessia para a carga IRQ ARM, mas o candidato
permanece em `0,67593x` a 100 kHz: abaixo de tempo real e de `3,00x`. Ele nao
implementa reserva de intervalo no Core, execucao sem checkpoint para entradas
continuas, DMA, nem recibo de leitura futura neste fixture. Nao e autorizada
promocao para producao ou generalizacao a Xtensa, AVR/SAM3X, FPGA, PLC/CLP,
audio ou graficos. O gate seguinte, consulta de generation/revision, foi
atacado em R44-R49 abaixo; continuam necessarios equivalencia sob
revogacao/IRQ concorrentes e reserva global de entradas, limite de eventos e
commit antes de migrar os demais adaptadores.

### Reutilizacao da revisao final no recibo atomico (R44-R49, 2027-01-02)

O recibo de `run_admitted` agora conserva os campos do run e devolve
`generation/revision` do estado ja desabilitado ao terminar. O Scheduler faz a
consulta inicial uma vez, envia essa revisao na configuracao seguinte e
atualiza o cache somente depois de receber o novo estado desabilitado. A
configuracao continua protegida pela comparacao nativa de generation/revision;
uma divergencia falha fechada. O cache vive no driver/handle proprietario e o
Core nao permite mutacao paralela do handle durante a execucao. A cobertura
repetida de 128 processos passou em ARM exclusivo e servico, com dois rates e
oito firmwares; relatorio:
`execucao/r46-cached-revision-matrix/report.json`.

Nova campanha pareada, sete rodadas, mesma compilacao do Core/provider,
fixture, clock e afinidade. Em 100 kHz, candidato `0,65217x`, producao
`0,28362x`, relacao `2,30x`; em 10 kHz, `6,07384x` e `2,90530x`; em 1 kHz,
`37,41115x` e `24,72457x`. O perfil de 100 kHz manteve 100.000 chamadas de
run contra 600.000 na producao e mediu 9,1 ms na fase de admissao. Os dois
resultados processaram a mesma carga virtual, mas o throughput absoluto
tambem variou no controle entre campanhas; portanto, esta rodada confirma o
contrato do cache e a reducao de trabalho de admissao, sem atribuir ao cache
um ganho absoluto isolado. Relatorios:
`execucao/r48-cached-revision-candidate-full/report.json` e
`execucao/r49-cached-revision-production-full/report.json`.

O limite de `0,65217x` ainda fica abaixo de tempo real e muito abaixo de
`3,00x`. O caminho segue experimental e ARM-only. Nao ha reserva global para
execucao continua sem checkpoint, nem matriz de equivalencia com concorrencia
de IRQ/revogacao, DMA ou adaptadores Xtensa, AVR/SAM3X, FPGA, PLC/CLP, audio e
graficos; esses gates continuam abertos.

### Fechamento da closure de licencas do provider ARM (R50, 2027-01-02)

Foi criada uma verificacao reproduzivel que liga o manifesto de dependencias
hashadas do provider R45 a receita de compilacao do provider pai e classifica
notices por SPDX/texto. A receita identificou 721 unidades compiladas e a
closure registrada pelo provider contem 2.197 arquivos. Nenhuma unidade
compilada ou dependencia dessa closure foi classificada como `GPL-2.0-only`.
Foram classificadas cinco unidades compiladas e nove dependencias com a
expressao `(GPL-2.0-only OR GPL-3.0-only)`; esta expressao nao equivale a uma
licenca GPL-2.0-only. O inventario geral do snapshot e mais amplo que o codigo
compilado e nao deve, sozinho, determinar uma reescrita.

A classificacao ainda deixou 541 dependencias em revisao: notices mistos ou
nao resolvidos, expressoes que precisam de avaliacao e arquivos sem notice
explicito que dependem da licenca de origem. Portanto, R50 identifica que nao
ha evidencia de unidade compilada GPL-2.0-only nesta closure, mas nao aprova
redistribuicao, nao resolve a heranca dos notices ausentes e nao substitui
revisao de linkagem, geracao, firmware/ROM e obrigacoes de fontes/notices. O
relatorio completo, incluindo caminhos e hashes classificados, esta em
`execucao/r50-compiled-license-closure/report.json`; a ferramenta e
`../../engine/integration/qemu-static/audit_compiled_license_closure.py`.
Este gate de licencas segue aberto ate a revisao dos 541 casos e a verificacao
das obrigacoes aplicaveis ao artefato distribuido.

### Lease revogavel de produtores para futuras janelas de execucao (R51, 2027-01-02)

`InputDomain` agora oferece `reserve(acceptedNs, requestedNs, requiredKinds)`,
que valida o snapshot e retorna uma lease move-only junto com a evidencia do
horizonte. A mutacao de qualquer produtor invalida a promessa e sinaliza as
leases ativas antes de esperar sua liberacao. Uma lease cancelada bloqueia
novas reservas ate o lote sair; o produtor nao publica a nova entrada ate a
lease anterior terminar. A mutacao tentada pelo proprio dono da lease cancela
o lote e falha sem esperar a si mesma. Isso cria a primitiva de revogacao para
um quantum limitado sem snapshot/checkpoint por instrucao.

O teste `scheduler_input_domain` cobre reserva bem-sucedida, cancelamento por
invalidacao e republicacao concorrentes, espera de mutacao, recusa de nova
reserva durante revogacao e tentativa de mutacao pelo dono. Tambem passaram
`scheduler_prepared_inputs`, `scheduler_accepted_commit`,
`scheduler_borrowed_access` e `scheduler_before_event`, compilados em MSVC
Release no build `build/global-position`.

R51 ainda nao e consumida pelo executor e, isolada, nao cobre a fila de
eventos, hooks/solver, comandos, memoria emprestada sem produtor registrado,
nem mutacoes raw de participantes; por isso nao e uma lease global do Core.
Nenhum caminho MCU/FPGA/PLC/audio/graficos foi migrado e nao ha ganho de
throughput medido.

### Reserva do horizonte de evento no Scheduler (R52, 2027-01-02)

`Scheduler::reserveExecutionWindow()` agora oferece a composicao inicial do
horizonte para o owner: limita o pedido pelo primeiro evento da fila e pelos
intervalos publicados por todos os `InputDomain` kinds exigidos pelos hooks
ativos, e recusa reserva quando ha dirty work, tarefa pendente, pausa, parada,
antes da execucao pendente ou fence experimental ativo. A insercao/rearmacao
externa de timer marca ingresso pendente, cancela leases existentes e espera
que o quantum libere antes de alterar a fila. A checagem do ingresso antes e
depois da reserva fecha a corrida entre publicar uma janela e enfileirar um
evento. `setTimerUnlocked()` tambem falha fechado se houver lease ativa.

O teste `scheduler_input_domain` agora exercita janela ate um observador quieto
em `50 ns`, insercao concorrente de evento em `25 ns`, cancelamento do lease,
bloqueio da alteracao ate a liberacao, recusa com produtores ainda desconhecidos
e reserva seguinte limitada a `25 ns`. Em MSVC Release passaram
`scheduler_input_domain`, `scheduler_prepared_inputs`,
`scheduler_accepted_commit`, `scheduler_borrowed_access` e
`scheduler_before_event`. A API ainda nao e chamada pelo `CheckedCpuScheduler`
nem por FPGA, PLC, audio ou graficos. Ela tambem depende de produtores
registrados cobrirem os hooks ativos; writes raw e participantes sem producer
continuam fora da garantia. Faltam consumir essa janela no quantum nativo,
definir o limite de cancelamento nativo, fechar DMA/MMIO/IRQ e demonstrar traces
iguais e throughput em composicoes mistas. Portanto nao promove execucao global
sem checkpoint nem remove os gates de plataforma.

### Limites de passo, coorte e consumidores na janela (R53, 2027-01-02)

A janela do Scheduler agora exige `runUntil()` ativo e estado settled aceito,
recusa quando `FlowControl` nao permite avancar e intersecta o prazo pedido
com o alvo corrente de `runUntil`, o proximo evento, o limite do passo
adaptativo/configurado, `AdvanceLimitFn` com a mesma folga de pacing usada pelo
loop principal, o limite exato de lockstep e o limite de consumidores. Assim,
um futuro quantum nao pode usar apenas a fronteira da fila para ultrapassar um
passo que o solver ainda precisa integrar ou uma posicao que uma coorte/consumer
nao aceitou.

O teste `scheduler_input_domain` configura passo maximo de `20 ns` com evento
em `25 ns` e confirma que a segunda lease termina em `20 ns`; a primeira
continua limitada pelo evento quieto de `50 ns`. Outra fixture limita um
pedido de `10 ms` a `4 ms` pelo consumer, com teto exato em `5 ms`, teto de
`AdvanceLimitFn` em `6 ms` depois da folga de pacing e passo maximo de `9 ms`;
com `FlowControl=false`, nenhuma lease e concedida. Os cinco testes Scheduler
de R52 passaram em MSVC Release depois desta interseccao.
Isto verifica a aritmetica e a coordenacao Core do horizonte, nao que um
executor nativo respeite a lease. `AdvanceLimits` e os demais hooks continuam
dependentes de produtores declarados; nenhum backend esta habilitado a executar
um lote por esta mudanca. Falta integrar cancelamento a quantum ARM/Xtensa/AVR,
completar os produtores de solver/sinais/DMA/PLC/FPGA/audio/graficos e comparar
traces e velocidade ponta a ponta.

### Interrupcao cooperativa e efeitos internos limitados pela lease (R54, 2027-01-02)

`InputDomain::reserve()` agora aceita uma solicitacao de interrupcao opcional
associada a lease. Durante revogacao, o dominio marca todos os leases como
cancelados, chama os callbacks fora do mutex e aguarda o fechamento antes de
permitir a mutacao. A solicitacao e best effort: excecoes do callback nao
impedem a drenagem. O contrato exige callback thread-safe, nao bloqueante,
idempotente e seguro se o quantum acabou de terminar. `Scheduler` encaminha o
callback ao reservar a janela. Um efeito agendado pelo proprio dono da lease e
aceito apenas se ficar ate seu deadline; os outros ingressos revogam e esperam.

O teste `scheduler_input_domain` cobre chamada do callback na insercao
concorrente de timer e verifica que a mutacao aguarda o fechamento da lease.
O primeiro build detectou uma corrida no teste (a flag de cancelamento pode
ser vista antes de o callback executar); a espera foi corrigida para observar
os dois eventos. R54 ainda nao conecta essa solicitacao a `requestExit()` do
LQEMU: falta um protocolo sem corrida entre saida nativa e proximo `run()`, e
o executor continua limitado a um passo continuo por callback. A mudanca e
uma primitiva de cancelamento, nao um resultado de desempenho nem uma lease
global pronta. Em MSVC Release, `scheduler_input_domain`,
`scheduler_prepared_inputs`, `scheduler_accepted_commit`,
`scheduler_borrowed_access` e `scheduler_before_event` passaram apos a
mudanca. Nao houve campanha de throughput nesta etapa.

### Primeiro consumidor da janela no executor continuo ARM (R55, 2027-01-02)

`reserveExecutionWindow()` agora prepara as entradas pela callback global da
sessao e exige apenas fontes que precisam declarar estabilidade durante o
quantum: NativeCpu, BorrowedMemory, AcceptedInputs quando ativo, Commands
quando ativo e FlowControl quando ativo. Os callbacks internos de settle e
ciclo de passo ficam protegidos pelo limite do proximo evento/passo ja
intersectado na janela; exigir que esses callbacks tambem publicassem leases
duplicava a mesma barreira e tornava a reserva normal impossivel.

O executor `CheckedCpuScheduler` tenta reservar a janela no caminho continuo
quando o provider oferece admissao MMIO. O horizonte e convertido em orcamento
de ciclos ate estritamente antes do deadline. Leituras futuras continuam
adiadas pela admissao, escritas futuras ficam staged e so sao commitadas em
timestamps aceitos; a lease fecha antes de armar o proximo timer. Se a janela
nao fecha ou nao comporta ao menos dois ciclos, o caminho antigo de uma
instrucao permanece. Revogacao por evento espera a saida do lote; avisos de
limite/artifact apenas marcam cancelamento e solicitam saida sem esperar,
pois podem vir com locks de componente segurados. A reserva compara geracoes
monotonicas de limite e artifact antes/depois de instalar a lease; um teste
injeta ambos os avisos durante a avaliacao do limite e confirma recusa, fechando
a corrida entre calcular o prazo e registrar a lease. A sessao registra `windowedBatches` e
`windowedCycles` no diagnostico para a campanha medir se o lote realmente
abriu.

O teste hermetico do Scheduler agora combina callbacks de passo, entradas
aceitas, comandos e flow control, sem cadastrar produtores artificiais para
settle/StepBegin/StepCommit/StableStep; confirma preparacao, limite de evento,
limite de passo e cancelamento concorrente. Em MSVC Release passaram os cinco
testes Scheduler listados em R54, e o executavel `checked_cpu_continuous_test`
compilou. O harness foi executado com a DLL ARM de desenvolvimento
`build/lqemu-dev/f411-main-v9-1bfd9b845683-3170c07b/lqemu-cpu-arm.dll` e o
descriptor clockprofile de 16 MHz: a trilha continua passou e o caminho de
fallback reportou `ioAdmissionAvailable=false`, `windowAttempts=0` e
`windowedBatches=0`. O DLL de distribuicao R11 encontrado neste workspace
recusa a tabela v2 como incompleta/incompativel. Portanto nao existe aqui um
provider compatível com admissao v2 para executar a nova janela; nao ha ainda
evidencia de lote ARM real nem de ganho de throughput. As
notificacoes de AdvanceLimit existentes podem ocorrer apos a atualizacao da
fonte; precisam ser migradas para invalidacao antes da mutacao antes de
considerar a revogacao globalmente linearizavel. Xtensa, AVR/SAM3X, FPGA, PLC,
audio e graficos nao consomem esta janela.

### Reserva habilitada no loop normal do Scheduler e campanha do provider (R56, 2027-01-02)

A primeira tentativa do harness retornou `windowAttempts=0`. A causa no Core
era uma precondicao herdada de `runUntil()`: a sessao de producao executa os
timers no worker normal, sem esse metodo ativo. `reserveExecutionWindow()` nao
exige mais `runUntilActive`; aplica `runUntilTargetNs` somente quando esse modo
esta ativo e, no loop normal, continua limitado por evento, passo maximo/
adaptativo, limites de consumidores e coorte, FlowControl e produtores
registrados. A janela segue exigindo o owner do Scheduler.

O harness foi reconstruido e executado em modo normal e `batch` com a DLL
desenvolvimento `lqemu-cpu-arm.dll` e clockprofile de 16 MHz; os dois casos
preservaram 3 ciclos, 3 instrucoes, leitura em `125 ns`, escrita em `188 ns`
e fechamento. O provider reportou `ioAdmissionAvailable=0`,
`windowAttempts=0`, `windowedBatches=0`; logo, esses runs validam o fallback,
nao o consumo da lease. A DLL R11 de distribuicao falha com tabela v2
incompleta/incompativel. A infraestrutura de batch esta ligada ao consumidor,
mas a campanha ARM com admissao v2 continua sem provider executavel neste
workspace e sem medicao de throughput.

### Janela ARM confirmada com provider v2 e equivalencia do trace (R57, 2027-01-02)

A campanha R57 usou a DLL ARM compatível com admissão v2 arquivada em
`r45-atomic-mmio-run` e o harness `checked_cpu_continuous_test` recém-reconstruído.
Para tornar o lote de 3 instruções visível no fixture, o harness alterou somente
uma cópia em memória do descriptor LQCHIP: `reset_hz=168 MHz`; o descriptor no
repositório não foi modificado. Portanto, este valor não representa uma
configuração validada de placa F411. O teste tem apenas 3 ciclos/instruções e
não mede throughput sustentado.

Em 1,00x, o caminho de passo unitário e o lote produziram exatamente
`sample=110931`, leitura em `12 ns`, escrita em `18 ns` e trace aceito
`1,3,6,12,18 ns`. O lote abriu 2 janelas em 3 tentativas, com 0 recusas e
0 fontes ausentes; o caminho de passo unitário abriu 0 lotes e teve 3 recusas
por falta de cobertura BorrowedMemory. Ambos encerraram com o mesmo estado e
fechamento MMIO. A fixture exige essas propriedades por asserção.

Também foram executadas as entradas `1,00x`, `1,50x`, `2,00x`, `2,50x`,
`3,00x` e `0` (entrada usada para representar Livre no harness). Todas
terminaram com os mesmos ciclos, valor e timestamps virtuais, e abriram 2
janelas sem recusa. Isso confirma determinismo temporal deste fixture nos
fatores exercitados; como a duração é de nanossegundos, não demonstra que
3 segundos virtuais sejam processados em 1 segundo real, nem valida o modo
Livre como máximo da máquina.

Registros reproduzíveis: `execucao/r57-accepted-window-arm/rates.json`, os
logs por fator e `fast-1p00.log`/`batch-1p00.log`. Os cinco testes focados do
Scheduler passaram em MSVC Release. R57 supera a limitação de provider descrita
historicamente em R55/R56 apenas para este ensaio: o provider R45 é compatível
com v2; a DLL de distribuição R11 continua incompatível. Permanecem sem prova
a revogação linearizável de todos os produtores, o ganho sustentado no caso
IRQ de 100 kHz, a aceleração global de IRQ/DMA/solver/FPGA/PLC/áudio/gráficos,
e a validação em mais plataformas.

### Invalidacao anterior a alteracoes dos limites de consumidores (R58, 2027-01-02)

O Core agora fornece `Scheduler::mutateAdvanceLimit(fn)`: serializa alteracoes,
incrementa a geracao de limite, cancela a especulacao e drena qualquer lease
ativa antes de executar a mutacao do estado consultado pelo limite. O chamador
nao pode manter locks necessarios ao executor enquanto entra no metodo. As APIs
de confirmacao/retirada de series e capturas de instrumentos foram migradas
para esta fronteira; a assinatura de captura tambem instala sua guarda de
retencao antes de voltar a permitir execucao.

O teste `scheduler_input_domain` mantem uma janela aberta e tenta alterar o
limite em outra thread. Ele observa o cancelamento, confirma que a mutacao
continua bloqueada enquanto a lease vive e verifica que a escrita acontece
somente depois do fechamento. Em MSVC Release passaram esse teste, os outros
quatro testes focados do Scheduler, `session_execution_identity` e
`command_queue_session` (7/7). `SimulationSession.cpp` foi recompilado pelos
targets de sessao.

R58 fecha a ordem antes/depois para esses caminhos de consumidores; ainda nao
fecha o contrato de todos os produtores. `notifyAdvanceLimitChanged()` continua
existindo para callbacks de owner e pontos legados que avisam depois da
atualizacao; a migracao dos watermarks e eventos no `McuComponent`, dos limites
exatos e de outras fontes precisa ser feita com analise de lock por chamada.
A API tambem pode bloquear ate o executor encerrar seu quantum, por isso nao
pode ser chamada sob locks do componente. Nao houve medicao de throughput e
esta etapa nao muda a conclusao de velocidade R57.

Complemento de validacao de R58: `simulide_sources_meters` e os seis casos
`audio_capture_speed_*` (1,00x, 1,50x, 2,00x, 2,50x, 3,00x e Livre)
tambem passaram depois da migracao. Esses casos exercitam ACK/retirada em
fluxos de series e captura de audio sob todos os fatores de pacing presentes
na bateria; nao medem throughput de CPU nem provam o quantum global sem
checkpoint.

### IRQ100k com janelas aceitas no Core atual (R59, 2027-01-02)

Foi recompilado o harness de IRQ com o Core atual e comparado ao executavel
de producao arquivado em R49. Ambos usaram DLL ARM R45, descriptor F411,
firmware a 100 kHz, clock racional, idle horizon 1, empty pump ignorado,
afinidade CPU 4, aquecimento de 100 ms e 500 ms virtuais medidos; profiling
ficou desligado nos runs de velocidade. Sete pares alternados processaram
50.000 IRQs cada. A mediana baseline foi `0,29568x`, a atual `0,46064x`, e a
mediana das razoes pareadas `1,58395x` (+58,4%; bootstrap 95% `1,50271x` a
`1,59459x`). Tres pares adicionais compararam os 128 KiB inteiros de RAM no
fim do aquecimento e no fim da medicao; todas as seis comparacoes foram
byte-a-byte iguais entre baseline e atual. O verificador reproduz estas
assertivas em [R59 IRQ100k](execucao/r59-current-core-irq100k/README.md).

O profiling diagnostico, separado dos runs de desempenho, confirma que na
janela medida o executor fez 100.000 tentativas, abriu 100.000 lotes, recusou
zero e executou 550.000 ciclos em lote. A bateria de tres runs por fator
mediu medianas `0,4693x` (1,00x), `0,4576x` (1,50x), `0,4660x` (2,00x),
`0,4684x` (2,50x), `0,4534x` (3,00x) e `0,4509x` (Livre). Assim, o ganho
pareado do Core atual e material nesta carga; o fator pedido ainda nao chega
a 3,00x e os fatores fixos continuam limitados a aproximadamente 0,45x.

R59 compara o conjunto desde R49 e nao isola o efeito causal de cada commit
nem da lease. RAM e contador de IRQ sao os oraculos cobertos, nao todos os
MMIOs, DMA, concorrencia de cancelamento, periféricos ou plataformas. O proximo
gargalo e o trabalho restante por IRQ: o lote medio diagnosticado tem cerca
de 5,5 ciclos e a taxa atual ainda precisa de aproximadamente 6,5x de ganho
adicional para atingir o aceite de 3,00x. Fator Livre, outras plataformas,
equivalencia completa, soak/RSS e gates de distribuicao continuam abertos.

### Decomposicao das fronteiras de janela (R60, 2027-01-02)

O profiling temporario do Core agora conta quais fronteiras limitam as reservas
de execucao: evento enfileirado, `runUntil`, passo maximo, limites de pacing,
consumidor e prazo dos produtores; tambem distingue evento `quiet`. Uma amostra
diagnostica com o mesmo fixture de 100 kHz cobriu 100.000 tentativas medidas:
100.000 foram limitadas por evento, 49.990 tambem encontraram o alvo de
`runUntil`, e zero tiveram limite quieto, de passo, pacing, consumidor ou
produtor. O lote continuou com media de 5,5 ciclos. Resultado e comando em
[R60 window-cap profile](execucao/r60-window-cap-profile/README.md).

Isso refina o proximo alvo: nesta carga, remover o teto de passo ou acelerar
apenas o pump vazio nao aumenta o lote, e eventos quiet nao explicam a
fronteira observada. A CPU para na fronteira loud do Scheduler e precisa
entregar entradas/efeitos no tempo aceito. A mudanca arquitetural deve permitir
preparar estado privado para alem dessa fronteira e fazer commit/replay causal
antes de publicar a proxima entrada; manter a barreira atual e a exclusao
continua como fallback. O perfil foi medido com instrumentacao ligada e nao e
comparavel a throughput: seu `0,47x` serve apenas de contexto, nao como nova
medida de desempenho. A amostra identifica a classe da fronteira, mas ainda
nao identifica o produtor/componente que agenda cada evento loud.

### R60 — correlacao com commits de escrita MCU

A instrumentacao de origem foi refinada no mesmo fixture. Das 100.000 fronteiras
loud, 49.999 foram timers e 50.001 callbacks; todas eram Soft. O executor
agendou exatamente 50.000 commits, todos classificados como escrita staged de
MMIO; nao houve commit de leitura, escrita direta nem `afterAdvance`. Assim,
50.000 callbacks de fronteira correspondem a 50.000 publicacoes de escrita do
MCU, uma por IRQ medida. O timer e o commit sao dois handoffs observaveis em
volta de cada IRQ. O `componentIndex` da API de callback e `UINT32_MAX`, entao a
origem periferica individual da escrita ainda nao esta etiquetada.

O proximo corte lucrativo e reduzir custo por commit staged no Core mantendo o
instante e a ordem de cada escrita; nao e seguro juntar callbacks apenas por
terem timestamps iguais, pois sua posicao FIFO perante outros eventos faz parte
da semantica. O detalhamento e os contadores estao no `report.json` de R60.

### R61 — payload compacto de escrita staged sem ganho confirmado

Foi comparada por 21 pares alternados uma variante que guardava campos de
escrita no lugar de `std::function` ate o commit, preservando o callback FIFO
no Scheduler. Sem profiling, baseline mediano `0,37494x`, candidato `0,33856x`,
razao pareada mediana `0,97688x` (-2,31%), bootstrap 95%
`0,96665x..1,01267x`. A alteracao foi retirada; nao demonstrou ganho e nao foi
promovida. Logs, patch exato e verificador: [R61 staged-write payload](execucao/r61-staged-write-payload/README.md).

Isso descarta reduzir apenas o payload C++ como proximo corte de throughput.
A medicao R60 continua apontando um handoff de escrita staged por IRQ. A proxima
hipotese precisa reduzir o custo real do evento no Core ou a quantidade de
handoffs mantendo FIFO e timestamps; a campanha anterior nao justifica coalescer
callbacks com timestamps iguais.
