# Registro de decisões, alternativas e conhecimento

Orientação transversal do usuário em 01/01/2027: aplicar melhorias também às
outras funcionalidades onde houver ganho verificado e condições compatíveis.
Manter o [registro reutilizável](../desempenho/REGISTRO_GANHOS_REUTILIZAVEIS.md)
como referência para estudos futuros, incluindo resultados negativos e limites.

## Decisões observadas e propostas

| ID | Estado | Evidência / decisão / consequência |
|---|---|---|
| D01 | histórica | docs 84/85 e engine/README: preservar referência QEMU e substituir fronteiras gradualmente; TCG não foi reescrito |
| D02 | histórica experimental | API v1/sintética separada da checked v2 ARM; cpu/README, cpu_checked.h; evita afirmar conformidade de backend não ligado |
| D03 | histórica experimental | XML compilado antes do runtime; chip.c/compile_chip.py; validação e tabelas binárias reaproveitáveis entre chips |
| D04 | histórica medida | rearme IRQ: limitar prazo sozinho não resolveu; consumir notificação específica no owner, preservando saídas pendentes, melhorou campanha controlada; docs85 e índice IRQ |
| D05 | histórica medida | árvore QOM não continha todos os objetos; registro encontrou io_mem_unassigned anônimo; retirement próprio sem g_free do armazenamento estático |
| D06 | histórica medida | opaque de propriedade não implica posse; 25 parâmetros estáticos, fábricas qdev e wrappers próprios receberam tratamento distinto; commit65b04f42d |
| D07 | atual imposta pelo usuário | ferramenta especializada MCU; F411/LX6/LX7/ATmega/SAM prioritários; auditoria antes de refatoração |
| D08 | proposta | estratégia C e contrato de sessão antes de ampliar cleanup; exige parecer independente, não implementada |
| D09 | proposta | AVR decidido por experimento, ARM/Xtensa TCG provisório; nenhuma comparação nova aprova um interpretador AVR |
| D10 | implementação compartilhada, sem aceite de desempenho | exclusão de callback fica em `CheckedCpuSession`, antes da fronteira dos backends; validação do owner precede leitura do estado de execução, e o caminho checked normal não usa checkpoint. A correção de `close` remove leitura cross-thread do flag não atômico. Não promove batching, checkpoint experimental ou suporte de plataforma; exige matriz de callback/falha por backend. Ver [EXCLUSAO_CONTINUA_GLOBAL.md](EXCLUSAO_CONTINUA_GLOBAL.md). |

## Tentativas, problemas e conhecimento recuperável

- Rearme só com rebudget manteve saída extra; causa descrita nos registros e campanhas, não inferida da amostra isolada de 1,71x.
- Ensaios iniciais de timer com ARR=0 e trace incluindo startup falharam por premissas; registros mantidos no doc85, sem relaxar oráculo para passar.
- Liberação de FlatViews exigiu cobrir vistas históricas e callbacks RCU; lista de objetos visíveis não provava quiescência.
- Propriedades de classe exigiram inventário de interfaces sintéticas fora do índice público. Copiar contagem da tabela pública perde descritores reais.
- Teardown recente protegeu órfãos/finalização em andamento. Isso não é prova de que reconstruir todo QOM seja a melhor estratégia Light.
- Nova tentativa de build GCC desta auditoria: falha WinMain, embora CTest portátil passe. O erro permanece aberto; propor correção não autoriza executá-la agora.

Fonte primária de detalhes: commits e `evidencias/historico-engine.tsv`, docs85, campaigns/results. Quando não há motivo documentado, registrar “motivo desconhecido”. Não atribuir retrospectivamente toda exclusão a desempenho ou licença. READMEs podem representar estágio anterior; conflito entre README, fonte e resultado deve ser rastreado, não resolvido por preferência narrativa.

## Protocolo persistente obrigatório para atividade futura

Cada mudança terá um registro com: ID/objetivo; consumidor concreto; chips/capacidades; origem e notices; arquivos e dependências; alternativas e motivo; hipótese de custo/desempenho; método de recuperação; testes/comandos/versões/hashes; resultado e falhas; precisão/limitações; débito; simplificação futura possível. Separar resultado observado, inferência e proposta. A revisão do registro faz parte do gate do PR.

Estrutura sugerida, ainda sem criar framework de produto: `docs/auditoria/` como baseline/revisões; `docs/decisoes/lqemu/ADR-NNN.md` para decisões aprovadas; `engine/integration/qemu-static/results/` para evidência imutável; manifests de perfis e recipes junto ao build; índice curto por chip/ABI. Um novo ADR pode substituir outro explicitamente, sem apagar histórico. Datas/IDs não substituem SHA do artefato.

Template de conteúdo: Contexto → Requisito/consumidor → Alternativas → Evidência → Decisão/estado → Consequências → Aceite/rollback → Questões abertas. Não copiar o diário inteiro em cada ADR e não deixar código descartado comentado nas fontes principais.
