# Invalidação agrupada do frame — R10

Continuação: [reuso da ausência de checkpoint](GUARD_CHECKPOINT_FRAME_R10.md)
chegou a 1,973748x, mais 1,5003% pareado sobre esta composição.

A ablação do frame mostrou oito invalidações de código/dirty separadas por
exceção. A variante nova preserva os oito stores little endian em ordem e
agrupa a invalidação do intervalo contíguo de 32 bytes depois do último store.
No mesmo cliente/provedor da ablação anterior, a mediana subiu de **1,902950x**
para **1,961958x**. A razão pareada foi **1,029780**: ganho de 2,9780%; seis
pares positivos e um negativo de 1,63%.

O `MemoryRegionCache` continua limitado a RAM direta, contígua e de mapeamento
estável. O fast path segue restrito a frame básico Cortex-M v7 não seguro com
MPU desabilitada. Os oito valores são escritos por `stl_le_p`, evitando
suposição sobre endian nativo do host; depois `address_space_cache_invalidate`
recebe uma faixa única. Leituras usam `ldl_le_p`. Permanecem os oito pontos de
checkpoint no laço, embora o fast path exija checkpoint inativo.

A comparação executou 42 janelas adicionais de 1 s virtual, além das 35 da
ablação anterior, sempre com mesmo candidato e ordem rotacionada. Os seis
modos foram: provedor anterior, fallback no candidato, permissão agrupada,
tradução física em cache, combinação anterior e invalidação agrupada. Todos os
estados comparados ao Core passaram: dez na campanha anterior e doze nesta,
incluindo seis opções no IRQ100k e seis no laço ocupado. As 48 regressões do
corpus vivo passaram novamente.

A ablação omite a invalidação por palavra e faz uma invalidação no final. O
fixture não executa o handler com a pilha sobre código ativo. Portanto, ela
não verifica SMC da pilha nem que a próxima instrução após invalidar o TB em
execução seja observada no instante correto. A variante continua experimental;
não promover até exercitar esse caso, MPU ativa, fault no meio da região, ROM,
frames FPU/lazy e região mapeada que possa se aposentar.

O ganho é incremental: fator 1,96x no fixture, abaixo de 3x. IRQs, frequências,
DMA, áudio, gráficos e dados conservam seus instantes virtuais. Não aplicar
agrupamento de invalidação a outras memórias só por serem contíguas; cada
consumidor precisa demonstrar o mesmo contrato de SMC, dirty, checkpoint e
observação. A entrada G13 foi adicionada ao [catálogo transversal](../desempenho/REGISTRO_GANHOS_REUTILIZAVEIS.md).

## Evidência

[Manifesto](execucao/r10-frame-irq-v4/manifesto.json) e pacote com 526 entradas
em [evidências](execucao/r10-frame-irq-v4/evidencias.zip), SHA-256
`32350e2163d9dcae8a4e9e37168637ad842d7548c0848c0487df4e74f896f665`.
Composição anterior preservada junto do incremento novo. Relatórios, logs,
fontes próprios e RAM em hex; nenhum DLL/OBJ ou SDK empacotado.
