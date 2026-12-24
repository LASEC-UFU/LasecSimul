# Publicação sem avanço do relógio — R04/R10

Os gates selecionados desta alteração passaram: reconstrução integral, contrato com controles negativos, clientes nativos e traces HAL no Core atual. O ganho observado de throughput é pequeno e não encerra IRQ100k ou os fatores sustentados. A auditoria integral permanece ativa.

## Contrato da alteração

`lq_tcg_clock_publish_completed_single()` captura e valida o estado do relógio, exige a topologia exclusiva existente e publica apenas tempo concluído da CPU. O candidato retorna sucesso quando o tempo global já cobre esse estado. Nesse caso, a implementação anterior entrava e saía da trava de escrita sem mudar relógio ou projeção. Quando há avanço, o caminho anterior com trava, comparação e atualização permanece.

A comparação racional inclui a fase, mesmo em razões com denominadores diferentes. O modo legado compara os valores double existentes, incluindo suas frações. O ponto da captura e a recusa de múltiplas CPUs continuam anteriores à saída antecipada. Não foram removidas as validações de owner/BQL/estado nativo da captura.

O chamador `lq_tcg_arm_instance_native_sync()` continua despachando timers depois da publicação bem-sucedida. Retornar de uma publicação sem mudança não suprime o despacho. Grants, momento de admissão de MMIO, capacidade dos buffers e precisão temporal permanecem com o contrato anterior.

No caminho run examinado, `icount_process_data()` chama `icount_update()`, que já contabiliza instruções sob a trava de escrita do relógio. A otimização preserva essa contabilização e a captura com leitura consistente; evita somente a seção de escrita posterior que não alteraria valores. Isso explica o limite da mudança, sem substituir os gates de concorrência e soak ainda abertos.

## Perfil nativo privado

`profile_native_irq.py` recompõe DLLs diagnósticas a partir do provider aceito, recompilando três das 916 unidades: `arm_engine.c`, `arm_instance.c` e `arm_run.c`. Os demais objetos, fontes, dependências, bibliotecas e provider aceitos são conferidos por hash e preservados. O script verifica a correspondência dos três fontes atuais com os fontes aceitos, gera cópias privadas e acrescenta contadores amostrados.

Passaram três processos por intervalo, com strides 67 e 61. Cada execução confirmou 10.000 interrupções na janela medida do fixture IRQ100k do Core, com 100 ms virtuais de aquecimento e 100 ms medidos, fator Livre e owner na CPU lógica 4. Os contadores nativos abrangem toda a vida do owner, inclusive aquecimento e fechamento. Por processo foram 240.008 chamadas de run, 280.009 consultas de ciclos e 520.016 operações de publicação/despacho de timers.

Medianas das estimativas inclusivas em milissegundos:

| Escopo | Stride 67 | Stride 61 |
|---|---:|---:|
| Wrapper `engineRun` | 425,986 | 431,960 |
| `instanceRun`, dentro do wrapper | 314,321 | 315,335 |
| Execução TCG, dentro dos escopos anteriores | 148,372 | 149,872 |
| Publicação do relógio | 61,930 | 62,463 |
| Despacho de timers | 16,675 | 16,390 |
| Consulta de ciclos | 11,964 | 10,954 |

Esses escopos se sobrepõem e alguns têm contagens distintas. A instrumentação dos filhos também pode afetar o tempo dos pais; há quantização do contador de alta resolução. Os números não são parcelas exclusivas de CPU, não devem ser somados e não demonstram ganho de throughput. A proximidade entre os dois intervalos sustenta a escolha do próximo experimento, sem transformar o perfil em prova de que os custos restantes estão isolados.

## Experimento privado

`experiment_clock_publication.py` recompôs dois providers privados, alterando somente a unidade de relógio. O anterior e o candidato compartilham os outros 915 objetos. O cliente Core, o ELF, o descritor e os objetos do Core são comuns e vinculados por hash; a instrumentação fica desligada. Foram 14 pares, alternando a ordem anterior/candidato, com dez mil atendimentos exatos por janela e restauração da afinidade.

| Bloco de sete pares | Mediana anterior | Mediana candidata |
|---|---:|---:|
| Primeiro | 0,252597x | 0,257406x |
| Segundo | 0,252839x | 0,257872x |

O aumento observado ficou próximo de 2% nos dois blocos. É um experimento curto do caminho checked atual, ainda abaixo de tempo real. Não resolve a observação histórica de 1,11x/1,71x de outro backend ou os fatores globais sustentados. O runner também permite comparar dois providers completos já construídos, conferindo o manifesto e o fonte do candidato, sem recompilá-los durante a medição.

## Composição e regressão

O build novo recompilou as 916 unidades, sem reutilizar objetos nativos, com dois jobs. A composição relocada verificou 2.462 dependências. A receita difere da referência em um único template: `fs/project/engine/cpu/tcg/clock_restore.inc`. O provider resultante é identificado por SHA-256 `92959c25b003717e4045d48776643eb1431f0914b748240cd055ba93c92f7b87`; o provider anterior e os builds aceitos permaneceram intactos.

Passaram 20 processos de clientes GCC/MSVC nos modos legado e racional: sessões normais, fronteira, callback que lança, ABI e consultas de idle. A recomposição parcial passou separadamente nos oito processos ABI/idle selecionados. Ela recompilou sete unidades e vinculou o include novo ao fonte corrente, preservando os objetos de referência.

`test_clock_publication.py` extrai os corpos reais da função atual e da referência no commit `dfbddc374dcc61a7879fce9829212cc14fc05bda`. O harness C controla captura, armazenamento e travas, comparando status, estado global, projeção e número de capturas/escritas. Passaram 225.000 casos por compilador, GCC/MSVC Release com warnings tratados como erros. O conjunto inclui 16/12 MHz, razões não reduzidas e limites até 10¹⁵, fases diferentes no mesmo ps, origens próximas do timestamp reservado, frações legadas de 0,125 ns, erros de captura e quatro topologias, incluindo CPU nula e pares de CPUs.

Dez controles negativos foram detectados, cinco por compilador: retorno antes da captura, retirada da recusa de topologia, ignorar fase racional, inverter a condição de avanço e truncar fração legada. São corpos privados deliberadamente incorretos; nenhum foi ligado ao produto. Os 450 mil casos são uma comparação diferencial com estado controlado, não prova de concorrência real ou enumeração de todo o domínio.

`replay_checked_hal.py` compilou seis clientes MSVC novos, reutilizando os 80 objetos comuns atuais do Core e seu arquivo estático, todos conferidos por hash. Passaram os 67 casos selecionados de F411/F401, incluindo clocks HAL, GPIO/SysTick, UART/timers/DMA, recusas e Stop. Os traces selecionados de RAM, bordas, MMIO, clock, IRQ e invalidação coincidiram com a referência; as asserções próprias dos clientes também passaram. O replay não configura nem recompila o build aceito. Isso não certifica placa completa, firmware arbitrário ou bancada física.

O runner de serviço inclui agora `clock_restore.inc` nos fontes vinculados e atualizados da receita; a recomposição parcial também redireciona esse include. As duas ramificações passam ao compilador/replay o diretório do compilador nativo no PATH. As primeiras tentativas integral/parcial pararam no scan de dependências. Um diagnóstico com comando e cwd idênticos reproduziu código 1 e saída vazia no PATH herdado, e código 0 ao acrescentar apenas aquele diretório; não foi identificada uma DLL individual. A primeira tentativa de compilar os clientes HAL também expôs includes transitivos ausentes no runner novo; foram acrescentados os includes públicos do target antes da execução aceita. Esses preflights estão preservados separadamente dos gates aprovados.

## Providers completos e evidências

A medição final reutilizou o mesmo cliente Core e ELF, comparando o provider original e o reconstruído, sem compilar durante os pares:

| Bloco de sete pares | Mediana anterior | Mediana nova |
|---|---:|---:|
| Primeiro | 0,252345x | 0,254573x |
| Segundo | 0,253142x | 0,257186x |

As medianas conjuntas foram 0,253073x e 0,256253x, aproximadamente 1,3% de aumento observado. Doze dos catorze pares tiveram candidato mais rápido. As janelas mais lentas, 0,160180x anterior e 0,151045x nova, também foram mantidas. Frequência efetiva, interferência do host e a causa desses valores não foram isoladas. Não se estima ganho universal ou sustentado a partir dessa amostra. Todas as 28 janelas confirmaram 10.000 atendimentos; o padrão da opção experimental de suprimir pump vazio continuou desligado.

[r10-publicacao-relogio](execucao/r10-publicacao-relogio/) preserva relatórios, comandos, fontes diagnósticos, controles, preflights e logs textuais. `publication.json` vincula os bytes originais/publicados, com LF e caminho do repositório normalizados. Os manifests completos dos dois builds nativos usam uma tabela de tokens reversível para os arrays `command`/`dependencies`, mantendo os demais campos. `canonicalPublishedReportSha256` permite verificar o JSON reconstruído, com chaves ordenadas e separadores `(',', ':')`; `originalReportSha256` vincula o arquivo original. O formato conserva flags, dependências, objetos e linkagem. Binários, áudio bruto, perfis de navegador e diagnóstico privado do PC não foram publicados.

Reprodução do contrato: `python engine/integration/qemu-static/test_clock_publication.py --baseline-ref dfbddc374dcc61a7879fce9829212cc14fc05bda --output <pasta-nova>`. Os comandos e hashes da composição, replay HAL, perfil e pares estão nos relatórios correspondentes. A comparação com `--candidate-manifest` exige os dois manifests completos e seus artefatos; o perfil recompõe apenas três unidades privadas. O build integral e seus clientes têm snapshot do runner utilizado; a correção posterior da ramificação parcial também tem fontes e resultados preservados. `runner-lineage.json` vincula os dois hashes e registra a comparação estrutural que confirmou mudanças restritas ao ramo parcial, mantendo o restante do runner igual ao executado no build integral.

O perfil aponta custos de entrada/execução além desta publicação sem mudança. Suspensão antes de MMIO, RAM/estado observável, IRQ/DMA/clock/cancelamento, corpus misto com áudio, 3x sustentado, soak, hardware/ISA/periféricos e distribuição reconstruível continuam no objetivo integral. A ausência desses gates impede encerrar a auditoria.
