# Atualização sem instruções pendentes — experimento R10

A candidata privada preservou MMIO/RAM no fixture IRQ100k, mas **não foi
incorporada à produção**. A mediana pareada ficou cerca de 0,6% acima da
referência, com dispersão alta e oito pares favoráveis em catorze por
caminho. Esse resultado não demonstra uma correção de desempenho estável.
IRQ100k continua perto de 0,30×, abaixo de tempo real.

## Hipótese e mudança privada

Quando um orçamento termina, o TCG pode já ter contabilizado as instruções
antes de retornar. `lq_tcg_run_prepared_retractable()` chama novamente
`icount_update()`. Mesmo sem instruções novas, essa função também concilia
o relógio global; por isso não se pode simplesmente suprimi-la em todos
os casos ou tratá-la como um contador local sem outros efeitos.

O experimento gera uma cópia de `prepared_run.c`. Mantém a chamada quando
há instruções pendentes, CPU halted/stop/stopped, outra CPU inicial ou
peer seguinte. Evita a repetição somente com CPU única ativa e orçamento
já contabilizado. A finalização `icount_process_data()` continua
inalterada. Não muda grants, consulta de deadline, contador bruto de
instruções, retração de allowance, execução TCG ou processamento da fila
de trabalho. Não foi medida separadamente a quantidade de acertos do
novo guarda; os dados de throughput vêm da DLL sem sondas.

A referência é a DLL completa do [perfil próprio v2](PACOTE_REPLAY_PROPRIO_R02.md),
SHA-256 `07754d767720afd56cf81ddcfe74a6548dcb53fa56da8d7720051462ceb71fc7`.
A candidata recompilou **uma unidade** e reutilizou 721 objetos vinculados
por hash. Dependências foram conferidas pelo comando real do compilador;
o link usa resposta própria e verifica os artefatos antes/depois.
Não é um rebuild limpo. A DLL candidata tem SHA-256
`f04826909755eeb0ac36d5b4053e239fac0e8c06e1ca7c6e2e8d09dcf6b4b0ac`.

## Equivalência selecionada e medição

Quatro processos de trace, referência/candidata × exclusivo/serviço,
preservaram as 20.006 escritas MMIO aceitas pelo Core, seus timestamps e
ordem, e os snapshots de RAM em 100/200 ms virtuais. Passaram sete controles
do comparador — tempo, endereço, largura, valor, perda, duplicação e ordem —
e quatro execuções recusaram o firmware com incremento incorreto antes
da janela medida. O fixture não lê MMIO e não cobre o trace interno completo
de NVIC/entrega de IRQ.

Depois das compilações, passaram **56 janelas**, catorze pares por caminho.
A ordem das variantes e dos caminhos alterna a cada par. Cada processo
aquece 100 ms virtuais e mede mais 100 ms, com HSI nominal de 16 MHz,
TIM2/IRQ100k, Livre, idle por deadline e guarda de pump vazio. Todas as
janelas confirmaram dez mil atendimentos, afinidade do owner restaurada,
shutdown concluído, ausência de profiling e de snapshot de estado no
caminho medido. Owner fixado na CPU lógica 4; nenhum compilador executou
durante essas janelas.

| Caminho | Mediana referência | Mediana candidata | Mediana da razão pareada | Pares favoráveis |
|---|---:|---:|---:|---:|
| Exclusivo | 0,291397× | 0,294659× | 1,006023 (+0,60%) | 8/14 |
| Serviço | 0,290995× | 0,293416× | 1,006829 (+0,68%) | 8/14 |

Nos dois blocos de sete pares, as medianas absolutas referência→candidata
foram 0,291775→0,293358 e 0,290411→0,295619 no exclusivo;
0,291605→0,293138 e 0,290384→0,295868 no serviço.
As razões individuais, porém, variaram de **0,679197 a 1,466321** e de
**0,662218 a 2,310045**, respectivamente. Nenhum outlier foi retirado.
Frequência efetiva, temperatura e carga concorrente não foram isoladas;
esta rodada não inclui uma conferência própria do plano de energia.
Não se atribui toda a variação à candidata ou à causa histórica de 1,71×.

## Decisão, evidência e próximo gate

O ganho observado é pequeno diante da dispersão e do déficit para tempo
real. Somam-se dúvidas que o fixture não resolve: transições de timeline,
concorrência, múltiplos cores, callbacks internos e demais clocks/timers.
Não se justifica ampliar a complexidade do produto com base nesse ensaio.
O corpus integral de 147 processos e uma reconstrução completa desta
candidata não foram executados; não se declara equivalência geral.
O fonte canônico, o perfil v2 e a DLL instalada permanecem inalterados.

[Manifesto e evidência textual](execucao/r10-prepared-account-guard/manifesto.json):
80 entradas, ZIP SHA-256
`4509b9964760e8ace292efcc4a93502619c544c3dc87c61e641c866f4a9b5b7e`.
Inclui todos os pares, traces, estados, fontes próprios de referência e
candidata, comandos, receitas e hashes. Binários, corpos de terceiros,
saída bruta de compilador e logs/sensores privados do PC não foram publicados.

```text
python engine/integration/qemu-static/experiment_prepared_account_guard.py --native RELATORIO_DLL_V2 --benchmark RELATORIO_ACCOUNT_EDGE --output PASTA_NOVA
python engine/integration/qemu-static/publish_prepared_account_guard.py --report PASTA_NOVA/report.json --output EVIDENCIA_NOVA
```

O comparador usa o grafo/cliente anterior aceito, conferido por hashes;
esses inputs externos ainda são necessários. A redução de chamadas por
instrução continua candidata a investigação arquitetural, mas ampliar
grants exige resolver o rendezvous antes de MMIO e provar entradas aceitas,
IRQ, DMA, clocks e instrumentos, em vez de executar I/O no futuro.
Este experimento não implementa esse mecanismo nem autoriza relaxar suas
fronteiras. IRQ100k, causalidade de 1,11×/1,71×, plataformas/fidelidade,
velocidades globais, soak, lifecycle terminal e fonte/build/CI/licenças
independentes continuam abertos. A meta integral permanece ativa.
