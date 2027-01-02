# R66 — teste A/B do wake no caminho owner

## Hipotese

`scheduleAtInWindow()` roda no owner dentro de callback ativo. A hipotese era
que `signalWorkAvailable()` gerava um wake redundante, pois o owner continua a
despachar a fila apos o callback. O controle manteve o sinal; a candidata o
removeu. O fonte final preserva o comportamento original porque a medicao nao
demonstrou ganho.

## Medicao

- MSVC Release, fixture checked F411 IRQ100k, 100 ms de aquecimento e 500 ms
  virtuais medidos, clock racional, idle horizon 1, skip empty pump 1, CPU 4.
- 21 pares em ordem alternada, profiling desligado e 50.000 IRQ confirmadas
  por amostra.
- Controle com wake: mediana absoluta 0,379188x.
- Candidata sem wake: mediana absoluta 0,367750x.
- Razao pareada candidata/controle: 1,030772 (+3,08%).
- IC bootstrap 95% da razao: [0,912357; 1,044612].

A faixa inclui regressao de 8,76% e ganho de 4,46%; este ensaio nao demonstra
ganho. A dispersao entre pares foi alta, portanto a hipotese fica sem suporte
causal suficiente. O wake foi restaurado no fonte e esta alteracao nao foi
promovida. A candidata diferia do controle somente pela chamada em
`scheduleAtInWindow()`; `candidate-no-wake.diff` registra a variante medida.

## Arquivos

`campaign.py`, `results.json` e os logs dos 42 processos guardam a campanha.
`build-command.rsp` reconstrui o benchmark de controle contra a biblioteca
Release atual. Binarios e objetos nao fazem parte do registro versionado; para
reproduzir a candidata, aplicar o diff temporario ao Scheduler, reconstruir o
mesmo harness com saida em `benchmark.exe` e apontar `campaign.py` para esse
arquivo. Nenhum estado da simulacao e exportado para alem dos logs do fixture.

O resultado nao altera o gate IRQ100k: o fator mediano permanece bem abaixo de
1,00x, e nao ha evidência de 3,00x ou Livre. O proximo trabalho de desempenho
deve remover travessias/eventos somente quando conseguir amortizar mais de um
efeito por fronteira sem mudar a ordem aceita.
