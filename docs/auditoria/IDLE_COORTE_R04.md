# Idle coordenado no serviço de dois MCUs — R01/R04/R09

A versão final passou no replay nativo integral, na matriz Core, nos 144 pares de idle, nos 67 casos HAL e no circuito misto com dois MCUs. A cadeia CLP → F411 A → F411 B → FPGA/GHDL completou 21 épocas nos fatores e na troca de velocidade. Esse avanço finito de R01/R04/R09 mantém a auditoria integral ativa.

## Consumidor e diagnóstico

O consumidor é o circuito CLP → F411 A → F411 B → FPGA/GHDL, nos fatores e em Livre. Cada F411 usa seu próprio espaço de endereços, imagem e SRAM; isso não representa dois núcleos de um mesmo F411 nem valida multicore Xtensa.

O primeiro preflight com dois MCUs não atingiu a retenção de 50 ms virtuais em 20 s de parede. O diagnóstico registrou Core em 581.125 ns e os dois MCUs em 581.063 ns, ambos ativos. O teste recusou essa falha como controle negativo de eco: timeout não comprova detecção do firmware errado.

Havia três restrições encadeadas: o Scheduler limitava o idle planejado a um core; o host carregava a consulta de idle somente nesse caso; e a consulta nativa recusava a presença do segundo CPU. O fallback continuava ciclo a ciclo. Com FPGA real, esses passos pequenos também multiplicavam a sincronização com GHDL. Aumentar o timeout não resolve esse custo.

## Contrato implementado

A consulta nativa permite o contexto proprietário do serviço, mantendo os requisitos de owner, BQL e relógio racional. Ela observa o relógio do CPU e o primeiro deadline nativo compartilhado. Não concede alteração de frequência para dois cores. A seleção da API de clock continua limitada ao serviço de um core.

A coorte registra os drivers na thread proprietária e retira suas referências na destruição, também permitida após join. Um salto exige todos os participantes ativos, dormindo, com consulta suportada, sem cancelamento, entrada pendente, fronteira da placa pendente ou ciclos ainda devidos no instante aceito. Perto de timer/entrada, a coorte volta aos passos curtos, com margem derivada de dois ciclos dos participantes. O intervalo de bookkeeping mantém o limite existente de 1 ms.

Um despertar antecipa peers que ainda aguardam um salto longo. Os callbacks já próximos da fronteira conservam sua posição. A reinserção usa o tempo global já concluído e verifica seu limite contra o Core antes de publicar progresso; não acrescenta instruções ao contador.

As reinserções adicionais desse caminho ficam restritas à coorte planejada com mais de um core. O caminho individual conserva suas condições anteriores de reinserção, evitando consultas nativas adicionais sem necessidade.

Uma primeira tentativa preservou valores, mas trocou os timestamps de IRQ entre os dois MCUs em 2 ns. Foi recusada. O trace mostrou um timer nativo consumindo zero ciclos: faltava drenar outra passagem no mesmo instante antes de saltar. A versão atual termina esses ciclos e os callbacks devidos, conservando o FIFO já estabelecido. A ordem não é substituída pela ordem numérica dos cores.

O caminho anterior continua selecionável por `LASECSIMUL_LQEMU_IDLE_HORIZON=0`. Provedores sem consulta compatível mantêm o fallback; o teste estrito exige a consulta e a ativação efetiva para não aprovar esse fallback como idle planejado.

Atualização posterior: o [GPIO elétrico Xtensa](ESP32_GPIO_CORE_R06.md)
acrescenta uma rodada de publicação para entradas externas pendentes da
coorte e define admissão por índice somente para a primeira unidade guest
de despertares externos simultâneos. A regra numérica não é aplicada aos
timers nativos discutidos nesta campanha. A regressão atual passou em
288 processos ARM, com igualdade entre idle comum/planejado e fatores.
Uma comparação privada com o commit anterior também passou em 12 cenários.
Há duas diferenças de atribuição do primeiro IRQ SysTick em relação a
este histórico antigo, já presentes naquele commit; sua reconciliação
continua no gate R04 e não recebe aceite de preservação histórica.

## Evidência final

- GCC/MSVC, 16/12 MHz, seis fatores e seis modos: 144 pares, 288 processos e 1.728 sessões lógicas, comparando os traces completos entre caminhos, fatores e compiladores.
- SysTick, peer acordado, IRQ externa, cancelamento, timer cancelado, três coortes por processo, leases retirados e fechamento terminal; global monotônico e dentro do Core.
- Cada caso planejado exige seis consultas sem alteração dos contadores/geração/tempo/fase verificados e amostras com o estado de idle planejado ativo nos modos de execução. A primeira comparação que apenas exercitou o fallback não recebe esse aceite.
- Dois controles GCC/MSVC com o provider anterior falham na consulta exigida, sem aceitar timeout ou limpeza em quarentena como detecção.
- Reconstrução nativa integral: 916 unidades a partir das fontes relocadas, sem reutilizar objetos nativos, seguida de 20 clientes GCC/MSVC em clocks legado/racional. SHA-256 do provider: `be3598352ef7d8d2fe109854e96cfcd4257724586a3286cb0f4652e7880197b2`. A recomposição parcial anterior fica como evidência de desenvolvimento.
- Core em cópia isolada: matriz AVR/F411/captura/IPC aprovada. A última composição executou 12 tarefas de build, com 79 dos 80 objetos comuns byte a byte iguais; o arquivo estático checked foi atualizado. O build de origem permaneceu protegido por hashes.
- Regressão HAL: 67 casos F411/F401 com traces iguais à referência, usando clientes privados ligados aos objetos atuais do Core e ao DLL integral.

| Circuito misto | Cenários / épocas | Observações e retenções | Controles de firmware |
|---|---|---|---|
| Dois F411 em serviço | 7 / 21 | 168 amostras de A + 168 de B; 42 limites, com verificação dos dois MCUs | 2: eco de A removido e eco de B removido |
| Um F411 em serviço, reinícios | 7 / 21 | 168 amostras; 42 limites | 1 |
| Um F411, exclusivo/serviço | 14 / 14 | 112 amostras; 28 limites | 2 |

Nos dois MCUs, os endereços de SRAM do guest são iguais, mas os backings e assinaturas são distintos. Cada época verifica novas gerações, thread proprietária preservada, retirada dos dois leases, retorno do Core à origem zero e igualdade das amostras. Na retenção final, parar A mantém B ativo; o teste então para B sem avançar o Core. Isso verifica independência do binding nessa parada, não execução prolongada do peer após o cancelamento. O reinício FPGA/CLP continua explícito pelas APIs existentes.

Cada uma das três campanhas mistas também passou na regressão sem MCU: 112 amostras, sete traces FPGA e sete FPGA/CLP. Os testes recusam sucesso por `PULADO`, timeout genérico ou limpeza em quarentena. Os tempos de parede registrados em `processWallSeconds` incluem bootstrap, pausas e encerramento; não são a taxa sustentada da simulação.

Os números medem os gates descritos. A redução de chamadas no harness não é vazão da aplicação, e fatores solicitados não equivalem a taxas sustentadas.

## Reprodução e recuperação

`test_service_idle.py --planned --smoke` compila clientes privados com até dois jobs. `test_service_idle_pairs.py --reference <report-smoke> --output <pasta-nova>` reutiliza os executáveis congelados e compara os 144 pares, sem recompilar. Os inputs, objetos, executáveis e relatórios são verificados antes e depois.

`test_checked_three_engine_speed.py --peers 2 --cycles 3` prepara a cadeia real, com assinatura `0x411ce` em A e `0x411cf` em B, retenção de ambos, reinícios e controles independentes que removem o eco de A ou B. Exige `--core-manifest`, `--native-manifest`, `--worker` e saída nova. Os manifests e artefatos locais devem corresponder aos hashes. `replay_service_idle.py` permite repetir os clientes já compilados contra outro provider integral verificado, comparando os traces antes de gerar uma referência de replay; não fabrica resultados a partir da troca do caminho do DLL.

O runner misto declara como diferenças possíveis apenas os dois fixtures C++ de teste, fora dos 80 objetos comuns. A rodada final não precisa dessas exceções: seus hashes anterior/atual são iguais. Nenhuma diferença de produção é liberada. As alterações de Scheduler/host foram compiladas na cópia isolada antes da aceitação.

[r04-idle-coorte](execucao/r04-idle-coorte/) conserva os relatórios finais, comandos, fontes próprias, 2.968 logs e hashes de publicação. O [ZIP nativo](execucao/r04-idle-coorte/native-evidence.zip) contém somente os dois JSONs grandes da receita e do build integral; os hashes dos membros e do ZIP estão na publicação. Os preflights são classificados separadamente: fallback sem prova de ativação, consulta recusada, despertar antigo e troca de fase. O trace privado instrumentado é diagnóstico, não o código de produção. Os conteúdos publicados são textuais; binários e logs privados do PC ficam fora do pacote.

As mudanças usam o Core e o provider já existentes, sem dependência externa nova ou alteração de notices. Reverter o commit ou usar o caminho anterior recupera o comportamento de referência. Fontes/receitas e licenças de distribuição continuam no gate R02.

## Pendências

Permanecem clocks independentes no serviço, produtores adicionais/observadores, hot-plug, execução prolongada, RSS, áudio misto, interface completa, desempenho sustentado, IRQ100k, hardware físico e os demais alvos/ISA/periféricos/distribuição da auditoria. O estado de coorte incompleta/peer retirado usa o caminho conservador; esta rodada não aprova sua capacidade sustentada. Os fatores são pedidos de pacing, não uma garantia universal de 3x.

## Correção posterior: saída nativa sem progresso

[HOST_EXIT_ORDEM_R04.md](HOST_EXIT_ORDEM_R04.md) registra o defeito de
reinserção do timer perante `EXIT` sem ciclos/instruções/MMIO. A correção
preserva a vez lógica e mantém o yield de fronteiras reais, entradas,
comandos e parada, com o limite existente de 16 retornos sem progresso.
A nova campanha compara 336 processos com injeções, 144 pares de idle ARM
e o circuito real com dois F411/FPGA/CLP. A referência antiga deste
documento permanece histórica; não se impõe o vencedor de SysTick antigo
como contrato nem se altera seu pacote de evidências.
