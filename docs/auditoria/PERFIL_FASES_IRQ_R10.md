# Perfil de fases IRQ100k - R10 parcial

Continuação: o [ensaio isolado de grants nativos](CAMINHOS_GRANTS_NATIVOS_R10.md)
executou o comparador sem MMIO/IRQ de guest proposto abaixo. Confirma forte
amortização por slice e vincula a interpretação dos contadores históricos,
sem ampliar o grant do Core ou demonstrar ganho de IRQ100k.

O runner `profile_checked_irq.py` compila copias privadas instrumentadas de
CheckedCpuSession, CheckedCpuScheduler e McuComponentChecked, ligadas aos objetos
comuns do Core aceito. Nenhum fonte de producao, provider, instalacao, clock ou
fronteira de MMIO e alterado. A compilacao diagnostica usa MSVC e duas tarefas.

A instrumentacao mede pump, fronteira run/idle/queryIdle/cycles da Session,
account, beforeRun, afterIo e acceptedInputs. Sao contagens exatas de chamadas
e duracoes amostradas de escopos inclusivos. Run inclui owner/validacao,
execucao do provider e callbacks MMIO que ocorram dentro da chamada; nao e uma
medida isolada do TCG. Account inclui cycles; nao se devem somar categorias.

## Evidencia e resultado

- [Amostragem a cada 67 chamadas](execucao/r10-perfil-fases-67/manifesto.json).
- [Repeticao a cada 61 chamadas](execucao/r10-perfil-fases-61/manifesto.json).

Tres processos por intervalo passaram no oraculo do benchmark: 100 ms virtuais
de aquecimento e 100 ms medidos, IRQ100k, 16 MHz nominal, Livre e owner na CPU
logica 4. Cada processo confirmou 10.000 atendimentos na janela medida.
As contagens de fase abrangem a vida inteira do owner, inclusive aquecimento,
inicializacao e parada, e nao apenas a janela medida.

As contagens por processo foram 480.017 pump, 240.008 run, 280.008 account,
280.009 cycles, 240.009 beforeRun, 20.006 afterIo, 40.000 idle e 20.002 queryIdle.
AcceptedInputs teve zero chamadas neste fixture STM32; nao foi validado por
este perfil. Linhas TLS de outras threads sem chamadas ficam preservadas no
manifesto e nao entram nas estimativas.

Medianas das estimativas, em milissegundos para toda a vida do owner:

| Escopo inclusivo | Intervalo 67 | Intervalo 61 |
|---|---:|---:|
| pump | 838,780 | 599,985 |
| run | 534,241 | 387,520 |
| beforeRun | 66,061 | 49,374 |
| account | 58,058 | 40,303 |
| cycles, incluido em account | 27,257 | 19,218 |
| afterIo | 44,100 | 33,455 |
| idle | 26,194 | 18,421 |
| queryIdle | 6,690 | 4,427 |

A estimativa usa soma das duracoes amostradas multiplicada pela razao entre
chamadas e amostras. Os valores absolutos variaram significativamente entre
campanhas: nao se infere estabilidade de frequencia/carga do host. A razao
run/pump ficou em aproximadamente 64% nas duas; beforeRun/pump em 8%, e
account/pump em 7%. Sao razoes entre estimativas inclusivas, nao uma particao
exata do tempo total. Nao se extrapolam para outro firmware ou backend.

Uma tentativa inicial usou intervalo 64, que pode se alinhar com o periodo
observado de chamadas por IRQ. Ela foi substituida por dois intervalos primos
coprimos aos periodos observados de 12/24 chamadas. Isso reduz esse risco
especifico, sem provar ausencia de todo vies de amostragem. Os resultados
instrumentados nao sao benchmarks de ganho de throughput.

O runner verifica hashes de fontes, objetos, arquivo estatico, provider e ELF,
alem de exigir exercicio dos oito escopos usados neste fixture. O arquivo de
produto nao recebe flags ou instrumentacao. Os fontes modificados gerados
podem ser reconstruidos pelo script; apenas logs/manifests sao arquivados.

## Proximo gate

A [comparação posterior de compiladores e preparação nativa](IRQ_COMPILADORES_PREPARACAO_R10.md) acrescenta os escopos de preparação/finalização do slice e uma comparação intercalada GCC/MSVC. Os números e limites desta campanha permanecem históricos; a nova medição não encerra IRQ100k em tempo real.

A proxima investigacao deve separar custo de entrada/saida da API nativa e
trabalho efetivo dentro dela, inicialmente variando o tamanho de grant em um
cliente nativo isolado sem MMIO. Isso sera diagnostico, nao autorizacao para
aumentar grants no circuito: qualquer alteracao de fronteiras no Core exige
prova de equivalencia para entradas aceitas, MMIO, DMA, IRQ e mudancas de clock.
O perfil tambem mostra quase duas chamadas pump por run, cujo caminho sem
orcamento merece estudo sem perder compromissos pendentes no mesmo instante.

IRQ100k continua abaixo de tempo real. Nao se resolveu a comparacao historica
1,11x/1,71x nem os gates globais de velocidades, precisao, soak, hardware,
corpus, periféricos e distribuicao. A auditoria integral permanece ativa.
