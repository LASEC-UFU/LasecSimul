# Prompt de auditoria global e redesenho do LQEMU

Copie o texto abaixo para o agente que fará a auditoria independente.

---

## Missão

Faça uma auditoria técnica, arquitetural e de desempenho do LasecSimul com foco
na arquitetura de execução do LQEMU e na sua integração ao Core. Trabalhe do
macro ao micro: comece pelo produto e pelos contratos observáveis que o usuário
precisa; só depois examine filas, eventos, instruções, MMIO, IRQ, DMA, chamadas
nativas, locks e custos de CPU.

Não trate a arquitetura atual como destino obrigatório. Você pode recomendar
uma reestruturação profunda ou um desenho novo se as evidências mostrarem que
isso atende melhor ao produto. Também não presuma que reescrever tudo é melhor:
compare explicitamente o custo, o risco, os ganhos e o que pode ser reaproveitado
em cada opção. O objetivo é descobrir o desenho correto para a demanda completa,
e não defender o trabalho já feito.

Produza uma auditoria baseada em evidências. Não implemente mudanças, não remova
arquivos, não altere submódulos e não faça commit/push durante esta auditoria.
Separe fatos observados, hipóteses, inferências e recomendações. Quando faltar
prova, marque o requisito como não verificado; não o considere atendido por
estar documentado ou por um teste estreito ter passado.

## Requisitos do produto que não podem ser reduzidos

1. A velocidade é uma propriedade da simulação compartilhada do LasecSimul, não
   apenas do emulador de MCU. Deve servir a MCU/CPU, ESP32, FPGA, PLC/CLP, DMA,
   sinais, áudio, gráficos e periféricos agendados.
2. O usuário poderá escolher `1,00x`, `1,50x`, `2,00x`, `2,50x`, `3,00x` ou
   `Livre`. `Livre` tenta obter o máximo sustentável pela máquina; fator
   solicitado e fator atingido precisam ser valores distintos e mensuráveis.
3. Em `Nx`, um segundo de parede corresponde a N segundos virtuais. As
   frequências configuradas de cada hardware permanecem as mesmas. IRQ, DMA,
   MMIO, áudio, gráficos e demais saídas avançam nos timestamps virtuais
   corretos e mantêm ordem e valores observáveis. Acelerar não significa mudar
   o clock nominal dos dispositivos.
4. A mesma carga determinística deve produzir a mesma trilha virtual observável
   em todos os fatores, salvo diferenças explicitamente justificadas pelo
   contrato do produto. Mudanças de fator em execução, pausa/retomada, reset,
   cancelamento e falhas também precisam de semântica definida.
5. O caminho de produção desejado executa continuamente sem abrir/restaurar um
   checkpoint por bloco ou instrução. A exclusão entre execução nativa e
   callbacks/mutações deve proteger toda sessão e todos os adaptadores. APIs
   experimentais de checkpoint só podem ser removidas quando equivalência,
   cancelamento, erro e lifecycle tiverem cobertura suficiente.
6. O desenho deve reduzir custo real em conjunto: travessias Core/backend,
   lock/unlock, consultas, despacho de eventos, sincronizações, cópias e
   trabalho repetido. Avalie efeitos em cascata e composição, não apenas ganhos
   isolados. Não aceite um ganho local se ele atrasar outras plataformas ou
   mudar a semântica temporal.
7. A distribuição deve ser sustentável: build reproduzível, dependências
   identificadas, proveniência clara e plano de licenças compatível, incluindo
   o problema de bibliotecas GPL 2.0 que motivou refazer componentes para
   integrar o LQEMU no Core. Diferencie obrigações confirmadas de questões que
   exigem parecer jurídico.

## Material e fontes que você deve investigar

Leia integralmente, pelo menos:

- `docs/auditoria/AUDITORIA_ARQUITETURAL_LQEMU.md`
- `docs/auditoria/EXECUCAO_ROADMAP.md`
- `docs/auditoria/PLANO_IRQ_3X.md`
- `docs/auditoria/EXCLUSAO_CONTINUA_GLOBAL.md`
- `docs/auditoria/ESTADO_ATUAL.md`
- `docs/85-lqemu-etapas.md`
- o diretório `docs/project-lqemu-dev` (todos os documentos relevantes)
- os relatórios de cada campanha e seus logs/artefatos referenciados, não só os
  resumos dos READMEs

Inspecione também o código atual do Scheduler/Core, `AcceptedStepParticipant`,
`InputDomain`, execução e commits checked, adaptadores MCU, FPGA/GHDL, PLC/CLP,
sinais/solver, áudio e gráficos, runtimes nativos, scripts de build e manifests
de dependências/licenças. Leia histórico de commits quando ele for necessário
para resolver conclusões que mudaram.

Faça inventário das evidências de desempenho. Preserve parâmetros, backend,
host, perfil ligado/desligado, warmup, amostras pareadas, comandos e estado do
árvore usados em cada resultado. Diferencie perfil diagnóstico de throughput
de produto. Não compare campanhas incompatíveis como se fossem A/B.

## Perguntas obrigatórias

### A. Produto e modelo de tempo

- Escreva o contrato operacional de 1,00x até 3,00x e Livre sem ambiguidade.
- Como o Scheduler deve relacionar relógio de parede, tempo virtual, deadlines,
  pacing, fatores alterados em execução e fator realmente atingido?
- Quais eventos são rígidos, suaves, quiet, observáveis ou podem ser
  preparados em paralelo? Como são preservados FIFO, empates e timestamps?
- Qual é o modelo de progresso quando um participante está atrasado, não concede
  janela, falha ou precisa cancelar?

### B. Arquitetura de referência

- Desenhe a arquitetura-alvo do produto, desde interface do usuário até
  Scheduler, barreira de participantes, backends nativos e publicação das
  saídas.
- Defina uma unidade comum de execução/commit e quem é dono de estado, tempo,
  exclusão, cancelamento e falha.
- Compare ao menos: evolução incremental do Scheduler atual; executor comum
  novo mantendo backends; redesenho mais amplo. Inclua também uma opção de
  substituir/reduzir dependência de QEMU onde fizer sentido.
- Para cada opção, mostre ganhos potenciais, limites, risco temporal, custo,
  licenças, plataformas cobertas e o que precisa ser reescrito.
- Diga qual opção recomenda e por quê, incluindo quais evidências poderiam
  invalidar sua recomendação.

### C. Gargalos e otimização em cascata

- Localize os custos dominantes com medição e call paths, não por intuição.
- Separe custo da CPU emulada, cruzamentos Core/nativo, consultas de IRQ/DMA,
  staging/commit de MMIO, eventos, solver, GHDL/PLC, áudio e renderização.
- Modele quais otimizações se multiplicam: por exemplo, menos travessias podem
  permitir lotes maiores, que reduzem despertares e sincronização, que podem
  liberar fan-out entre participantes.
- Para cada hipótese, defina baseline, mudança, métricas, workloads, critério
  de equivalência, ganho mínimo, regressões admissíveis e condição de rollback.
- Explique o número de blocos/lotes observado nas campanhas e se a unidade
  contada é semanticamente a mesma entre os relatórios.

### D. Sem checkpoint e exclusão contínua

- Liste todo estado que checkpoints atuais protegem ou restauram e cada caminho
  de observação/efeito que atravessa execução nativa.
- Defina um contrato que permita execução em lote sem checkpoint, com reserva
  de entradas estáveis, limite causal, efeitos staged, confirmação atômica,
  cancelamento e fallback correto.
- Prove como IRQ, DMA, MMIO, timers, sinais do solver, comandos, observers,
  callbacks, reset, unload e falha interrompem ou limitam o lote no timestamp
  certo.
- Distinga claramente exclusão contra reentrada da garantia mais forte de
  estado e efeitos consistentes durante execução futura.
- Identifique quais APIs/checkpoints experimentais podem ser apagados agora,
  quais precisam migrar e quais devem ficar até um gate formal ser satisfeito.

### E. Cobertura de plataformas

Para ARM/F411, Xtensa LX6/LX7/ESP32, AVR, SAM3X/Due, FPGA/GHDL e PLC/CLP, além
de solver/sinais, áudio e gráficos, preencha uma matriz com:

- backend e estado real de integração no produto;
- contrato de relógio/frequência e limite de execução;
- declaração e revogação de entradas estáveis;
- fronteiras de IRQ/DMA/MMIO/observação e commit de efeitos;
- exclusão, cancelamento, reset, erro, restart e unload;
- equivalência temporal comprovada;
- desempenho medido e condições da medição;
- builds/hosts suportados, dependências e licenças;
- gaps e evidência que falta para promover a plataforma.

Não transfira aceite de uma plataforma para outra por compartilharem uma
interface.

### F. Inconsistências que devem ser resolvidas

Audite conflitos entre código, documentos e campanhas. Em particular, explique
com evidências a divergência entre R60, R69 e R70: as contagens de callbacks e
staged writes parecem próximas, a atribuição de componente não coincide e o
R70 classifica a fronteira por `scheduleAt` genérico. Identifique o produtor
real, timestamp e ordem dos eventos antes de recomendar remover/desagrupar
eventos. Verifique ainda se o harness, bibliotecas estáticas, DLL e Core usados
na campanha correspondem ao checkout descrito no log.

Confira também claims de “experimental”, “global”, “sem checkpoint”, “3x”,
“Livre”, lifecycle e build/licença. Rebaixe qualquer claim cujo escopo de teste
seja mais estreito que o escopo da frase.

### G. Licenças, build e produto

- Construa um mapa de dependência por alvo distribuível, incluindo bibliotecas
  refatoradas/substituídas e objetos ainda sem proveniência resolvida.
- Diferencie código GPL 2.0, GPL 2.0-or-later, LGPL, permissivas e artefatos de
  teste; não conclua compatibilidade só pelo nome do projeto.
- Avalie que partes do QEMU/TCG podem permanecer, quais APIs/cabeçalhos precisam
  ser eliminados ou reimplementados, e impactos sobre ARM/Xtensa e debugging.
- Proponha build limpo e reproduzível de cada alvo, inventário de notices e
  verificação de fontes/objetos incluídos na distribuição.

## Forma do relatório final

Entregue um novo relatório versionável, em português, com estas seções:

1. Resumo executivo com recomendação arquitetural inequívoca e grau de
   confiança.
2. Requisitos de produto formalizados e critérios de aceite verificáveis.
3. Diagrama da arquitetura-alvo e contratos entre Core e adaptadores.
4. Mapa do fluxo atual, pontos de cruzamento e gargalos medidos.
5. Matriz completa por plataforma/subsistema.
6. Inventário de evidências, incluindo campanhas inválidas, inconclusivas ou
   não comparáveis e os motivos.
7. Resolução das contradições R60/R69/R70 com rastreamento de fonte, timestamp
   e sequência, ou lista explícita do que impede resolvê-las.
8. Decisão sobre reaproveitar, refatorar ou reescrever, arquivo/subsistema por
   arquivo/subsistema, com risco de regressão e impacto em licença.
9. Plano de implementação por fases e dependências, desde a arquitetura-base
   até promoção global, com entregas que possam ser verificadas sem declarar
   prematuramente sucesso.
10. Matriz de testes e benchmarks: equivalência temporal, velocidades, cargas
    isoladas e mistas, soak/RSS, cancelamento, falhas e lifecycle.
11. Registro de decisões e riscos residuais, com dono lógico, prova necessária
    e critério para fechar cada gate.

Use links para caminhos e linhas do código e documentos. Toda afirmação sobre
estado atual deve apontar para código, log, commit ou comando reproduzível.
Informe data, branch, commit e estado sujo/limpo do checkout auditado. Liste
arquivos que leu e evidências que não conseguiu acessar.

Não finalize com uma lista genérica de recomendações. Termine com uma decisão
que responda: **qual é o menor desenho coerente que atende o produto global
inteiro, qual trabalho atual merece ser mantido, o que deve ser descartado, e
qual é a primeira fatia vertical que valida a arquitetura sem hipotecar as
demais plataformas?**

---
Há também uma medição de trabalho local posterior ao R70, ainda não registrada
na trilha versionada: uma etiqueta explícita para o callback de limite de
sinais contabilizou zero fronteiras, enquanto `scheduleAt` genérico permaneceu
com 60.008 no acumulado. Trate isso como pista diagnóstica, não como conclusão:
confira o checkout/build efetivamente usado, audite os caminhos de `McuComponent`
e da biblioteca nativa e reproduza com callsite, timestamp e sequência.
