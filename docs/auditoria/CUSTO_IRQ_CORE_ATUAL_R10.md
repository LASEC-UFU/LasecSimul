# IRQ100k no Core atual e no provedor reconstruído — R10

O provedor de checkpoint reconstruído pela receita completa foi comparado
com o provedor anterior de 204 exports, usando o mesmo Core atual e o
mesmo firmware. A campanha passou em igualdade de MMIO e RAM, mas não
demonstrou ganho prático de velocidade. IRQ100k continua perto de
0,28–0,29x neste computador e nesse programa.

## Comparação sem instrumentação

`build_current_irq_benchmark.py` liga o ponto de entrada do benchmark aos
objetos verificados do main oficial atual, removendo apenas `main.cpp.obj`.
Não recompila unidades de produto. Compila o benchmark e uma unidade
privada de trace, ligada somente ao executável de observação. Mapas de
link e hashes conferem os objetos usados; a DLL de produto não é alterada.

`test_io_admission_performance.py --current-core` usa esse mesmo executável
normal para ambos os provedores. São 14 pares por backend, alternando a
ordem, totalizando 56 janelas. Cada janela confirma 10.000 IRQs, encerramento
e restauração de afinidade. Mantêm-se firmware, descritor, parâmetros,
CPU de afinidade e os grants anteriores. Não há profiling nem compilação
durante a medição de throughput. O logger do PC permaneceu ativo.

| Backend | Mediana da razão nova/anterior | Pares mais rápidos | Intervalo das razões pareadas |
|---|---:|---:|---:|
| Exclusivo | 1,001582 (+0,158%) | 8/14 | 0,942582–1,077028 |
| Serviço | 1,001176 (+0,118%) | 8/14 | 0,896919–1,126534 |

A dispersão impede tratar essas pequenas diferenças como ganho de produto
ou garantia de ausência de regressão em outras cargas. As quatro capturas
de RAM de warmup/final e os quatro streams MMIO dos dois provedores/backends
coincidiram. Firmware/contador incorretos foram recusados nos quatro
controles de execução; os controles do comparador de trace também passaram.

## Amostragem separada no Core

Um executável privado instrumenta somente `CheckedCpuSession` e
`CheckedCpuScheduler`, preservando seus algoritmos e validações. Foram seis
execuções, três por backend, com stride 67. Cinco calibrações de 200 mil
pares de leituras deram mediana de 32,4975 ns para o relógio de medição.
As estimativas descontam esse piso e incluem warmup; não são novos
benchmarks de throughput.

| Operação | Exclusivo, mediana estimada | Serviço, mediana estimada |
|---|---:|---:|
| `pump` | 1.899,8 ns | 1.652,8 ns |
| `run` | 1.497,2 ns | 1.137,1 ns |
| `account` | 113,1 ns | 219,4 ns |
| `idle` | 420,7 ns | 324,4 ns |
| `cycles` | 36,2 ns | somente inicialização |

No processo exclusivo observaram-se 280.015 chamadas a `pump`, 240.008 a
`run`, 40.000 a `idle` e 280.009 a `cycles`. A parcela estimada de `cycles`
dentro de `pump` variou de 1,25% a 1,93% nas três execuções. No serviço,
`cycles` apareceu uma única vez; a verificação coerente de contador/clock
permanece em `sampleTime`, dentro de `account`.

Esses resultados não justificaram priorizar uma API nova apenas para
eliminar a consulta de contador. A validação atual permanece integralmente
ativa. Não se transformou a coincidência dos resultados de um firmware em
permissão para dispensar essa validação.

## Amostragem separada no nativo

Quatro unidades nativas são recompiladas em DLLs privadas para cada stride,
67 e 61, com includes/dependências e objetos reutilizados conferidos.
Depois de encerrar as compilações, executam-se três repetições por backend
e stride: 12 processos. Cada execução confirma as 10.000 IRQs e encerramento.
Uma amostra vazia na própria DLL fornece o piso do relógio em cada processo.

| Fase | Exclusivo, mediana estimada | Serviço, mediana estimada |
|---|---:|---:|
| Fatia total | 1.490,5 ns | 1.484,2 ns |
| Preparação `icount` | 105,2 ns | 103,9 ns |
| Fechamento `icount` | 52,7 ns | 54,1 ns |
| Host preparado | 779,7 ns | 777,1 ns |
| Execução TCG | 601,4 ns | 603,5 ns |

As fases são aninhadas e suas medições incluem perturbação das demais
sondas: não se somam as linhas nem se compara diretamente esse total
com o executável de profiling do Core. São estimativas para localizar
custo. Também não se extrapola o baixo custo de despacho de timers desta
carga para outros firmwares ou timers nativos ativos.

A preparação usa o caminho genérico de `icount` e depois limita o grant à
fatia pedida. A inspeção mostrou que, fora de replay, o argumento
`cpu_budget` não é usado nessa implementação de preparação. Simplesmente
trocar `INT64_MAX` por um não reduziria esse trabalho. Não se fez essa
alteração nem se retiraram preparação, limites ou validações para obter
um número de velocidade melhor.

## Evidência e próximos passos

O [manifesto](execucao/r10-current-irq-cost/manifesto.json) registra 128
entradas textuais. SHA-256 do pacote:
`5dec1f128e3160a8239f7c6aa7a35c62e818b33234a4561e154825f5c9d7af33`.
Contém fontes próprios e cópias instrumentadas, metadados, traces, estados
do firmware e logs funcionais. Não contém binários, corpos externos do SDK,
stdout de compiladores ou telemetria privada do PC.

O builder foi ampliado depois da comparação inicial para gerar o cliente
de profiling. O pacote preserva seus bytes anteriores e registra essa
única vinculação histórica por hash; não ignora divergências de outros
inputs. Uma primeira compilação privada de profiling parou por um nome de
namespace incorreto da sonda; somente a compilação corrigida foi aceita.

O gargalo continua ligado às fatias pequenas, com custo importante em
execução/preparação nativa e sincronização. Lotes maiores ainda exigem
reserva do domínio contínuo e aceitação atômica, incluindo IRQs, DMA e
observadores. Não é correto aumentar grants de boards contínuos apenas
porque os checkpoints passaram. Esta campanha não explica causalmente os
1,11x/1,71x históricos nem resolve IRQ100k, velocidades globais/FPGA/CLP/
áudio/gráficos, plataformas/fidelidade, lifecycle, RSS/soak ou distribuição.
A meta integral da auditoria permanece ativa.
