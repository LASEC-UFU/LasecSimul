# FIFO de observadores e rearme da CPU — R04/R10

Atualização posterior: [PUMP_PADRAO_R10.md](PUMP_PADRAO_R10.md) registra
a promoção no perfil exclusivo atual, com três modos no mesmo binário e
contadores que verificam a seleção padrão. As campanhas e a seleção
desligada por padrão descritas abaixo são o histórico deste experimento.

O experimento `6f9685575` não era equivalente para todos os consumidores:
um temporizador quiet settled, criado pelo progresso da primeira instrução,
rearmava-se periodicamente antes do pump vazio. Ao remover esse pump,
a CPU entrava na fila da próxima borda antes do observador. No mesmo instante
de 125 ns, o modo anterior mostrava ciclo 1/PC 0x102, e o experimental ciclo
2/PC 0x100. O observador apenas lia estado; não alterava entradas da CPU.

A opção estava desligada por padrão. O resultado refuta a interpretação
de que ausência de evento loud basta para remover o callback sem mudar a
ordem observável. Os testes HAL/SysTick anteriores não cobriam esse caso.

## Correção

`Scheduler::nextEventSnapshotNs()` expõe a leitura do snapshot já publicado
da fila inteira. O guarda de elisão exige agora ausência de **qualquer evento**
no instante atual, incluindo quiet. Não adiciona locks nem altera ordenação,
grant, MMIO ou a representação de tempo. Se há observador no mesmo instante,
o caminho anterior é preservado; quando ele rearma a próxima amostra, a CPU
continua atrás dele na fila, como antes.

## Ensaio

`test_empty_pump_ordering.py` constrói `core_empty_pump.cpp` com os fontes reais
de Session/Service/Scheduler, usa o mesmo binário para as duas configurações
e compara traces completos de progresso e observação. Um laço Thumb próprio
permite conferir r0, PC e ciclos por um oráculo independente do modo.

São observadores periódicos comuns/settled, Stop solicitado no callback
de progresso e Stop enfileirado como evento ordinário no mesmo instante.
Cada execução exige exatamente 16 instruções, parada na borda 16, fechamento
no owner e liberação dos buffers. A matriz cobre GCC/MSVC, 16/12 MHz,
origens 0/123456789 ns, fatores 1/1,5/2/2,5/3 e Livre: 192 pares,
384 processos. Os traces ligados/desligados foram iguais após a correção;
ver [matriz corrigida](execucao/r04-empty-ordering-fixed/manifesto.json).

O [ensaio anterior à correção](execucao/r04-empty-ordering-before/manifesto.json)
registra quatro pares MSVC/Livre/16 MHz,
com uma diferença no observador settled. É evidência de falha real,
não uma campanha aceita. Os outros três cenários eram equivalentes.

## Regressão integrada e desempenho da correção

O [Core reconstruído](execucao/r04-empty-fifo-core/manifesto.json) passou em
60 épocas GPIO AVR, 264 Timer0, 60 do relógio C, 32 IPC e 12 casos F411.
Passaram também [67 HAL](execucao/r04-empty-fifo-hal/manifesto.json),
[12 entradas e controle negativo](execucao/r04-empty-fifo-inputs/manifesto.json)
e [52 SysTick](execucao/r04-empty-fifo-systick/manifesto.json).
O runner de entradas passou a registrar a opção por comando e no relatório.
Compilações usaram dois jobs e diretórios isolados, sem substituir a instalação.

Após o [smoke funcional](execucao/r04-empty-fifo-smoke/manifesto.json),
foram medidos [sete pares por frequência](execucao/r04-empty-fifo-pairs/manifesto.json).
A dispersão justificou [repetir o bloco sem recompilar](execucao/r04-empty-fifo-pairs-repeat/manifesto.json).
Os dois blocos usam o mesmo executável/ELF/DLL/descritor, alternando a opção
desligada/ligada, Livre, clock nominal racional 16 MHz e CPU lógica 4.
Não houve compilação concorrente. Monitores de diagnóstico permaneceram ativos.

| IRQ | Bloco 1 desligada → ligada | Bloco 2 desligada → ligada |
|---|---:|---:|
| 1 kHz | 22,0814x → 24,2017x (+9,60%) | 21,8320x → 24,4141x (+11,83%) |
| 10 kHz | 2,49737x → 2,83923x (+13,69%) | 2,54986x → 2,82892x (+10,94%) |
| 100 kHz | 0,231401x → 0,286908x (+23,99%) | 0,256892x → 0,285938x (+11,31%) |

Os percentuais são razões das medianas de cada modo. No segundo bloco a
razão individual ligada/desligada a 100 kHz variou de 0,677 a 1,838: houve
inclusive um par com perda. O tempo de CPU do processo também variou;
os dados não isolam frequência efetiva, interferência, layout/cache ou custo
interno do provider como causa. Não se escolheu apenas o bloco mais favorável.
Assim, esses números não constituem aceite de ganho sustentado nem comparação
causal com 1,11x/1,71x históricos. Não há motivo demonstrado para atribuir toda
a dispersão apenas ao escalonamento do Windows.

Todos os 84 casos medidos preservaram contadores e afinidade. O plano de energia
permaneceu igual. Os quatro diagnósticos separados de profiling registraram
260.002 eventos desligada e 160.002 ligada em cada bloco. Tempos virtuais
medidos por caso: 1 s a 1 kHz, 500 ms a 10 kHz e 100 ms a 100 kHz, sempre
após 100 ms virtuais de aquecimento. IRQ100k continua abaixo de tempo real.

Os [comandos da sequência](execucao/r04-empty-fifo-orchestration/commands.json)
e os manifests vinculam hashes e resultados. `publication.json` registra
hashes dos bytes originais/publicados; foram preservados apenas textos/JSON,
com caminhos substituídos, sem binários, fornecedores ou telemetria privada.

Ainda não é uma prova geral de concorrência externa, todos os observadores,
serviços/coortes, precisão física ou velocidades globais. A opção continua
desligada por padrão e a auditoria permanece ativa.

A [ampliação posterior de Stop externo](CANCELAMENTO_EXTERNO_R04.md) acrescenta
pedidos reais de outra thread em preparação, progresso, MMIO e WFI, com
384 pares e controle negativo de wake. Isso não substitui os limites acima.
