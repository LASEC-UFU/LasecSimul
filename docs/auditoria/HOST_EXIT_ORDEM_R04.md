# R04: ordem lógica preservada nas saídas nativas sem progresso

A correção mantém a vez lógica de uma CPU quando `run()` retorna `EXIT`
sem ciclos, instruções ou MMIO. Antes, essa saída recolocava o timer da CPU
na fila e podia deixar um peer publicar sua IRQ primeiro. O comportamento
guest passava a depender de uma saída administrativa do provedor.

O contrato é FIFO da vez já admitida. Não é uma ordenação de timers nativos
pelo índice da CPU. A regra anterior para a primeira unidade após publicação
de entradas externas simultâneas continua separada, conforme
[GPIO no Core](ESP32_GPIO_CORE_R06.md).

## Reprodução e relação com o histórico

Uma DLL de encaminhamento exclusiva de teste injeta respostas pela API
pública, sem executar a CPU nativa, modificar RAM, relógio ou contador.
O mesmo provedor ARM real executa todas as demais chamadas. As respostas
injetadas têm zero ciclos/instruções e `STOP_EXIT`, ou representam uma
fronteira real de serviço para o controle oposto.

Nos executáveis congelados anteriores à correção, injetar uma saída no
core 0 inverte o primeiro publicador de SysTick nos clocks de 16 e 12 MHz,
em GCC/MSVC, com idle comum e planejado. A mesma injeção no core 1 conserva
a ordem. Com a correção, os traces completos coincidem com a referência
sem injeção, incluindo os timestamps, em todas as posições/rajadas aceitas.

O executável R04 mais antigo ainda produz sua ordem histórica, com o
core 1 primeiro. Uma reconstrução da sua coleção completa de fontes também
reproduziu esse resultado; substituir arquivos isolados no fixture recente
não reproduziu a mesma ordem. Uma observação somente de encaminhamento do
binário antigo registrou duas saídas nativas sem progresso por CPU/época e
nenhuma fronteira nativa de serviço. Isso confirma a presença dessa classe
de saída, mas não registra a posição exata de cada saída original.

Portanto, a dependência de saídas administrativas foi demonstrada e
corrigida por um experimento causal. Não se declara reconstruída a sequência
exata responsável por cada diferença da campanha antiga. O trace antigo é
evidência histórica, não um oráculo que imponha o core 1 como vencedor.
O novo oráculo exige invariância perante saídas administrativas sem efeito
guest e mantém as fronteiras observáveis.

## Limites da repetição na mesma vez

O host só repete `run()` se o retorno for exatamente uma saída `EXIT`
sem unidades guest nem MMIO, com status/tempo válidos. O contador nativo e
o relógio do binding continuam verificados em cada retorno. A repetição
cede quando há cancelamento, entrada pendente, tarefa da thread dona,
comando, artefato, pausa, parada ou evento observável devido. Erros de
callback continuam sendo propagados. Fronteiras `RUN_SERVICE/FRONTIER`
cedem a vez e não entram na contagem `nativeRetries`.

O limite existente de 16 retornos consecutivos sem progresso é preservado.
Uma rajada de 17 termina com erro explícito, sem fabricar instruções ou
tempo; o outro core conclui e os mapas, leases e serviço são retirados.
O caminho AVR de admissão/conclusão por token não foi alterado.

## Evidências e regressões

O [manifesto](execucao/r04-host-exit/manifesto.json) e o
[arquivo textual](execucao/r04-host-exit/evidencia-texto.zip) vinculam fontes,
objetos, executáveis, DLLs utilizadas, comandos e logs por SHA-256. Nenhum
provedor nativo foi recompilado nesta entrega. As DLLs de encaminhamento
são ferramentas de teste e não entram no produto.

| Campanha | Resultado |
|---|---|
| Clientes atuais GCC/MSVC | 24 processos de preparação, clocks inteiro/fracionário, seis modos |
| Injeções EXIT | 336 processos, 2.016 sessões lógicas; sete posições/rajadas, dois compiladores, dois clocks, seis modos e idle ligado/desligado |
| Fronteiras reais de serviço | 16 processos; cada CPU exclui as injeções FRONTIER de `nativeRetries`, oito grupos demonstram mudança observável de ordem |
| Binários anteriores sem correção | Oito grupos, cada um com referência e duas injeções; detectam reordenação |
| Limite sem progresso | Oito processos com rajada de 17, três épocas por processo; erro limitado e retirada completa |
| Idle ARM nos seis fatores | 144 pares / 288 processos, 1.728 sessões lógicas, traces exatos entre os caminhos |
| ESP32 LX6/LX7 no Core | 168 processos, incluindo 48 GPIO e 48 matriz/IRQ; seis fatores, duas origens e idle ligado/desligado |
| Regressão ARM/AVR/áudio/IPC | 280 processos |
| Dois F411 + FPGA/GHDL + CLP | Sete cenários / 21 épocas; 168 amostras e 42 fences por MCU, dois controles negativos |

O runner `test_service_run_exit.py` exige um relatório de clientes atuais
e outro congelado anterior à correção. `test_service_idle_pairs.py`
reutiliza os clientes atuais nos seis fatores. O analisador
`analyze_service_run_exit.py` revalida fontes/artefatos, traces e logs, e
verifica separadamente os contadores de cada CPU nos controles FRONTIER.
Os diretórios aceitos permanecem intactos; cada build novo nasce de uma
cópia em pasta nova, com no máximo dois jobs de compilação.

## Ganho e pendências

O ganho demonstrado é determinismo temporal perante saídas nativas sem
efeito guest. A repetição evita a reinserção desnecessária do timer nesse
caso, mas não há medição nova de throughput, consumo de RAM ou IRQ100k.
Uma sequência que não progride continua sendo recusada, agora sem ceder
artificialmente a vez até atingir o limite. Os testes não constituem prova
exaustiva de todas as corridas entre produtores externos.

Este fechamento do defeito R04 não certifica boot ESP-IDF/ROM/Flash,
periféricos completos, placa/UI, sete famílias, restart/unload/rollback,
distribuição recompilável/licenças, soak/RSS ou velocidades sustentadas com
gráficos/áudio/FPGA/CLP. A meta integral da auditoria permanece ativa.
