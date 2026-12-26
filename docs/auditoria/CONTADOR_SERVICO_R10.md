# Contador coerente de serviço sem consulta duplicada — R10

O Core agora usa o contador absoluto já presente na amostra coerente de serviço, eliminando uma consulta nativa duplicada em `account()`. A mediana da razão pareada IRQ100k melhorou **4,558% no serviço**, com 13 de 14 pares mais rápidos. O modo exclusivo continua consultando seu contador. Os grants, a checked v2, as bibliotecas nativas e as regras de tempo do circuito permanecem os mesmos; esta mudança não habilita lookahead contínuo.

## Por que a verificação continua existindo

O caminho anterior fazia `m_cpu.cycles()` e depois `sampleTime()`, comparando os dois contadores com `m_result.cycles`. Na implementação ARM, ambos leem `lq_tcg_arm_instance_cycles()` da instância vinculada. A amostra já reúne contador, geração e clocks sob uma transação BQL. Essas chamadas são diretas no owner; não eram duas trocas de fibra adicionais.

O caminho de serviço mantém a comparação de `sample.session_cycles` com o total acumulado e a validação de geração/clocks, acrescentando tamanho mínimo, índice do core, `bound==1` e campo reservado zero. Uma recusa ou divergência continua encerrando o driver. No caminho exclusivo, sem amostra de serviço, a consulta `cycles()` e sua comparação continuam obrigatórias. Nenhuma validação foi substituída por uma estimativa de contador ou tempo de parede.

Foi recompilada uma unidade de produto (`CheckedCpuScheduler.cpp`), sem mudar seu header. Os consumidores puderam reutilizar 91 objetos fixados por hash em cada composição. Os mapas de link conferiram a seleção da unidade nova; a DLL ARM reconstruída no [perfil R02](PERFIL_ADMISSAO_REBUILD_R02.md) foi reutilizada, com SHA-256 `eab6045f4f599b12a8d470a877dcd815423a29762dfea8697f7397d3f118be1d`.

## Medição pareada

O mesmo fonte/objeto de benchmark foi ligado aos grafos anterior e candidato. Mesmo provedor, descritor, firmware, afinidade e parâmetros; 100 ms virtuais de warmup e 100 ms medidos, em 14 pares por backend e ordem alternada. Nenhuma compilação ou profiling concorreu com as 56 janelas. Todas confirmaram **10.000 IRQs**, encerramento limpo e afinidade restaurada.

| Backend | Mediana da razão pareada nova/anterior | Pares mais rápidos | Medianas por bloco anterior → nova |
|---|---:|---:|---|
| Exclusivo | 0,996204 (−0,380%) | 5/14 | 0,289930x → 0,287913x; 0,288562x → 0,289624x |
| Serviço | 1,045580 (+4,558%) | 13/14 | 0,285584x → 0,299401x; 0,284304x → 0,296870x |

Os pares individuais variaram de 0,6337 a 1,2417 no exclusivo e de 0,7824 a 1,4166 no serviço. Os outliers foram conservados. Há dispersão alta e pequena perda observada no exclusivo; não se afirma ausência de regressão ou ganho universal. Ambos os blocos do serviço melhoraram, com medianas ainda perto de **0,30x**, abaixo de tempo real.

Quatro controles com firmware de contador incorreto foram recusados. Quatro capturas de RAM de warmup/final foram iguais entre grafos/backends. Esta medição não demonstra 1x–3x sustentados, não resolve a regressão histórica inteira e não identifica a causa dos 1,11x/1,71x antigos.

## Controles e serviços

Passaram **237 processos** nesta matriz MSVC, com provedores nativos reutilizados por hash:

- Um controle positivo do circuito real de IRQ.
- Oito corrupções privadas da amostra, todas recusadas na primeira unidade executada: contador, geração, bound zero, tamanho, índice, reservado, bound fora de 0/1 e clock.
- 204 cenários ARM em 16/12 MHz e seis fatores: duas CPUs, três coortes/seis bindings por processo, cancelamento, exceções de leitura/commit, SysTick/IRQ externa, peers e idle planejado desligado/ligado. São 1.224 bindings lógicos ARM.
- 24 cenários de circuito Xtensa LX6/LX7, com três épocas cada: 72 épocas de firmware, incluindo CCOMPARE e pinos elétricos.

As versões corrompidas alteram somente uma cópia privada de `CheckedCpuService.cpp`, depois que o contador fica positivo. Assim a partida permanece válida e o teste atinge `account()` após a primeira unidade. O convidado para nesse ponto, e leases/serviço são retirados com encerramento limpo. Os fontes de corrupção estão no pacote; a implementação de serviço aceita permanece intacta.

Os testes de duas CPUs mantêm seus oráculos próprios de ordem, traces, tempo, rejoin e libertação dos mapas; não são somente testes de retorno zero. Essa matriz recompilou as unidades de teste contra o grafo novo. Não houve rebuild nativo ou execução GCC desses consumidores nesta etapa; não se amplia o resultado MSVC para ambos os compiladores.

## Aplicativo/editor

O executável principal novo passou em oito processos do editor: sete sequências positivas nos fatores/troca, totalizando **28 épocas (14 HAL e 14 GPIO)**, e um controle negativo GPIO no lugar de HAL. Os 14 históricos HAL digitais/analógicos de 601 linhas conservaram os hashes anteriores. A superfície VS Code foi simulada; o Core e o provedor eram reais.

Tentativas intermediárias foram preservadas: inclusão de um helper de teste ausente na primeira compilação Xtensa e controle positivo interrompido em 10 µs, antes do primeiro ISR escrever o marcador. O include foi acrescentado ao runner e o fim do controle passou a 20 µs; as recusas continuam sendo exigidas na unidade 1. O runner também passou a vincular a DLL Xtensa pelo hash de provedor do relatório, antes de compilar. Somente a matriz final é aceita.

## Evidência e trabalho restante

O [manifesto](execucao/r10-service-counter/manifesto.json) e o [pacote textual](execucao/r10-service-counter/evidencia-texto.zip) conservam **339 entradas**: fonte anterior/novo do Scheduler, fontes dos controles, ferramentas, relatórios, comandos, RAM e logs funcionais selecionados. SHA-256: `2e039a9cddbbc99c3b16b255bdca8d18806103ca2d5d2e13cc2b1530c823063a`. Não incluem executáveis, objetos, fontes SDK, stdout de compilação ou logs privados do PC.

IRQ100k em tempo real, comparação causal histórica, lookahead/reserva de entradas contínuas, fatores globais 1,00x–3,00x/Livre para CPU/FPGA/CLP/áudio/gráficos, desempenho e soak integrados, sete plataformas/fidelidade/periféricos, lifecycle terminal/unload/restart e SDK/CI/notices/licenças/distribuição permanecem abertos. **A meta integral continua ativa.**
