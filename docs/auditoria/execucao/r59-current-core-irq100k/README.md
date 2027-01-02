# R59 — IRQ a 100 kHz com janelas do Core atual

Campanha alternada entre o executável de produção arquivado em R49 e o
benchmark recompilado contra o Core atual. Ambos usaram a mesma DLL ARM R45,
descriptor F411, firmware, afinidade, aquecimento e variáveis de ambiente.
Cada janela medida avançou 500 ms virtuais e processou 50.000 IRQs a 100 kHz;
profiling ficou desligado nos runs de desempenho.

## Resultado pareado

Em sete pares old/current alternados, a mediana foi `0,29568x` no baseline e
`0,46064x` no Core atual. A mediana das razões pareadas foi `1,58395x`, ou
`58,4%` de ganho; bootstrap percentil de 95% das medianas pareadas:
`1,50271x..1,59459x`. Cada um dos sete pares processou exatamente 50.000 IRQs.
Três pares adicionais salvaram a RAM completa antes e depois: os 128 KiB
coincidiram byte a byte entre baseline e candidato nas duas fronteiras.

O run diagnóstico separado confirmou que o caminho de janela abriu 100.000
tentativas em 100.000, sem recusas, executando 550.000 ciclos em lote durante
os 500 ms medidos. O profiling reduz a taxa observada e por isso esse run é
usado somente para confirmar atividade e contadores, não para comparar
velocidade.

## Fatores de velocidade

Três runs sem profiling por fator, em ordem rotacionada, mediram medianas de
`0,4693x` (1,00x), `0,4576x` (1,50x), `0,4660x` (2,00x), `0,4684x` (2,50x),
`0,4534x` (3,00x) e `0,4509x` (Livre). As faixas se sobrepõem: este fixture
continua limitado pelo trabalho de computação e não alcança a taxa solicitada.
Uma amostra exploratória inicial de 1,00x saiu em `0,313x`; as três amostras
rotacionadas posteriores ficaram em `0,465x..0,471x`, então a amostra inicial
fica registrada em `factor-results.json` e não é usada como estimativa da
mediana.

## Reexecução e alcance

`py -3 verify.py` revalida os sete pares, 18 runs da matriz, hashes disponíveis,
três comparações de RAM e contadores do run diagnóstico. `inputs.json` registra
os hashes do provider e dos executáveis usados; o DLL ARM e os executáveis de
baseline/candidato são artefatos externos e não são duplicados nesta pasta.
Os descritores e firmware usados foram copiados aqui para preservar os bytes da
carga. Os logs por execução, snapshots e JSONs guardam as saídas integrais.

O resultado demonstra uma melhora do conjunto de mudanças do Core entre R49 e
R59, não isola o ganho causal da lease sozinha. O aumento de `0,30x` para
`0,46x` reduz a distância, mas ainda exige aproximadamente `6,5x` de melhoria
adicional para chegar a `3,00x` nesta carga. A RAM e o contador de IRQ são os
oráculos cobertos aqui; os demais MMIOs, DMA, cancelamento concorrente, outras
plataformas, soak/RSS e equivalência global continuam gates separados.
