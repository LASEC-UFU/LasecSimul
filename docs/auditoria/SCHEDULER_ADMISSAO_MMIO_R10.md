# Scheduler discreto com MMIO assentado — R10

A [capacidade por instância](ADMISSAO_MMIO_R10.md) agora é usada pelo Scheduler no contrato existente de entradas discretas. A opção experimental `LASECSIMUL_LQEMU_DISCRETE_ADMISSION=1` é lida no início de uma execução discreta sem planejamento de instrução AVR. Fica **desligada por padrão** e exige um provedor com a capacidade; a ausência é recusada antes de executar instruções. Os circuitos contínuos do aplicativo, serviços/coortes e o planejamento AVR preservam seus caminhos anteriores.

Este avanço não substitui a integração contínua: todos os produtores de entradas do caminho discreto precisam ter seus prazos agendados no worker. Não há rollback para uma entrada inesperada descoberta pelo solver depois de a CPU avançar. É por isso que a opção ainda não habilita lotes nas placas do editor.

## Caminho implementado

Na partida, a ABI inclusiva não representa uma janela vazia: o Scheduler espera a primeira borda aceita antes de admitir o ciclo zero. Depois disso, pode executar ALU/RAM até o quantum ou o próximo evento conhecido e recusar o primeiro MMIO cuja conclusão ainda está no futuro. A instrução recusada fica restaurada, e o timer é armado na borda de conclusão dessa instrução (`ciclo zero-based + 1`). O solver e os eventos ordinários chegam primeiro; somente depois o timer pós-assentamento permite o acesso. Leituras com efeito e commits de escrita conservam o instante aceito, sem consumir um periférico futuro.

A configuração nativa é desativada após cada chamada, antes de devolver o controle aos callbacks do board, à invalidação de memória ou a transações de clock. Um relatório incoerente ou erro de consulta/desativação encerra o driver. A recepção de IRQ continua independente da admissão de MMIO. O teste também invalida memória em cada `beforeRun`, verificando que a capacidade não fica ligada entre essas chamadas.

O limite considera **todos os eventos, inclusive observadores quietos**. Um observador pode ler registradores/RAM e precisa conservar seu lugar antes da CPU no mesmo instante. A comparação usa a borda inteira do Core: uma unidade cuja borda fracionária arredonda para o nanossegundo de um evento fica excluída desse lote. Comparar somente o valor em picosegundos admitiria uma unidade cedo demais, inclusive a 12 MHz.

## Matriz funcional

Passaram **432 processos**, com a DLL nativa reutilizada por hash: nove programas próprios × 16/12 MHz × origens 0/12.345 ns × seis fatores (Livre, 1x, 1,5x, 2x, 2,5x e 3x) × referência contínua de uma instrução/opção discreta ligada. Cada processo cobre 30 µs virtuais; os fatores exercitam correção de pacing, não provam taxa sustentada.

Os oito padrões anteriores cobrem ALU, pós/pré-incremento, IT, STM/LDM, leitura antes de escrita e IRQ externa durante ALU ou MMIO pendente. O nono começa com uma leitura MMIO, seguida de escrita e WFI: seus acessos ocorreram exatamente nas bordas 1 e 2, nunca no instante inicial.

Foram iguais, em cada par, os eventos com endereço/valor/largura/direção/instante, as instruções executadas e a RAM final completa de 4.096 bytes. Os **5.616 observadores quietos** também conservaram contador, R0–R15/xPSR, RAM completa e número de eventos. Todos os callbacks positivos verificaram o tempo atual e a publicação estável. Registradas **312 recusas** e avanço de até **13 unidades antes do primeiro I/O** entre publicações `beforeRun`, contra no máximo uma na referência; esses contadores demonstram o uso do mecanismo, não ganho de throughput.

## Controles que rejeitam implementações incorretas

Seis processos, em duas frequências, desafiaram três versões privadas recompiladas somente para o teste:

| Versão incorreta | Detecção |
|---|---|
| Admite qualquer ciclo MMIO | O guarda do Core recusa callback futuro, antes de chamar o board |
| Usa o nanossegundo arredondado como limite inclusivo | Os estados nos observadores quietos divergem da referência |
| Ignora os eventos quietos ao limitar o lote | Os observadores veem contador/registradores/RAM adiantados |

As duas últimas variantes conseguem terminar o programa e são recusadas pela comparação independente de estados, mesmo com saída de processo zero. Fontes alterados, comandos e logs estão no pacote. Nenhuma dessas variantes foi promovida.

## Aplicativo real e composição

O executável principal recomposto passou nas sete sequências de fatores/troca do editor: **28 épocas**, 14 HAL e 14 GPIO, mais um processo negativo GPIO no lugar de HAL. Os 14 históricos HAL digitais e analógicos, com 601 linhas por histórico, conservaram os hashes anteriores. A superfície VS Code foi simulada e a opção discreta estava desligada. Isso verifica o caminho contínuo atual, sem alegar integração de lotes nele ou teste de throughput do editor.

Foram recompiladas três unidades de produto que incluem o header alterado (`CheckedCpuScheduler`, `McuComponentChecked` e `SessionChecked`), reutilizando 89 objetos do aplicativo e a biblioteca fixa. O teste final recompilou somente sua unidade. Mapas de link verificaram a seleção dos objetos novos no aplicativo; a seleção do Scheduler também foi conferida nos dois executáveis do benchmark. Não houve recompilação da DLL nativa, substituição do provedor instalado ou rebuild limpo global.

Tentativas anteriores foram preservadas na campanha privada. O ensaio encontrou e levou à correção do uso de timer comum em vez de timer pós-assentamento. No teste, foram corrigidos o índice de xPSR (25, não 16), a limpeza após falha, a exigência indevida de recusa em cada padrão e a IRQ mantida em nível alto em vez do pulso alto/baixo usado pelo oráculo. A primeira falha de getter encerrou o processo de teste; não é evidência de travamento físico do PC. Somente a matriz e os controles finais descritos foram aceitos.

## Custo do caminho desligado

O mesmo fonte/objeto do benchmark IRQ100k foi ligado aos grafos anterior e novo, com a mesma DLL, firmware, descritor, CPU de afinidade e parâmetros. Houve 14 pares por backend, em ordem alternada: **56 janelas**, sem profiling nem compilação concorrente. Cada janela confirmou 10.000 IRQs e afinidade restaurada. Quatro controles de firmware/contador foram recusados; quatro capturas de RAM de warmup/final foram iguais entre os grafos e backends.

| Backend | Mediana da razão pareada nova/anterior | Pares mais rápidos | Medianas dos blocos anterior → nova |
|---|---:|---:|---|
| Exclusivo | 0,994841 (−0,516%) | 6/14 | 0,288371x → 0,286314x; 0,287748x → 0,288923x |
| Serviço | 1,007762 (+0,776%) | 10/14 | 0,288374x → 0,291474x; 0,288797x → 0,291467x |

Razões individuais de 0,8193 a 1,0375 no exclusivo e de 0,9100 a 1,0396 no serviço. Há dispersão e pequena perda observada no exclusivo; não se afirma ausência de regressão ou ganho universal. **IRQ100k continua perto de 0,29x**. O throughput com admissão ligada não foi medido, e o resultado não explica causalmente os 1,11x/1,71x históricos.

## Próximos gates

O próximo contrato contínuo precisa reservar a fronteira antes de o solver confirmar o tempo e tratar entradas elétricas/IRQs descobertas dentro do intervalo. Não é válido habilitar esta opção em um board contínuo ou apenas aumentar seu grant. Ainda faltam timers nativos/DMA/atomics/debug na matriz ligada, mudança de clock durante lotes, coortes e entradas tardias, integração contínua, desempenho sustentado/IRQ100k e preservação global de gráficos/áudio/FPGA/CLP nos fatores 1,00x–3,00x e Livre.

Continuam abertos sete plataformas/periféricos/fidelidade física, ciclo terminal/unload/restart, soak integrado/RSS, pacote independente de fontes/configuração/SDK, notices/licenças, CI e distribuição. **A meta integral permanece ativa.**

O [manifesto](execucao/r10-scheduler-io-admission/manifesto.json) e o [pacote textual](execucao/r10-scheduler-io-admission/evidencia-texto.zip) têm 545 entradas: fontes próprios, relatórios, hashes, comandos, oráculos e logs funcionais selecionados. SHA-256: `69ef86d33a1a49d11ecef284531174725291a34190b7b8b8c0f040d741378572`. Não contêm executáveis, objetos, fontes SDK ou logs privados do PC.
