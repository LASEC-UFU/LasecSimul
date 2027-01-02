# R61 — compactacao do payload de escrita staged

R61 avaliou substituir `std::function<void()>` dentro de cada `StagedWrite` por
campos (`cycle`, `ns`, endereco, valor e tamanho), criando o callback do Core
somente no momento de commit. O objetivo era remover uma camada de type-erasure
por escrita futura sem alterar timestamp, ordem ou semantica de cancelamento.

A comparacao usou sete pares inicialmente e mais 14 pares alternados, sempre
com profiling desligado, DLL ARM R45, descriptor F411, o mesmo ELF de 100 kHz,
500 ms virtuais medidos, 100 ms de aquecimento, clock racional, idle horizon 1,
empty pump 1 e afinidade CPU 4. Baseline: executavel R60 anterior a mudanca;
candidato: build R61 com a alteracao. Os dois binarios sao externos e seus
hashes estao em `inputs.json`.

Com 21 pares, o baseline mediu mediana `0,37494x`; o candidato `0,33856x`. A
mediana das razoes pareadas foi `0,97688x` (-2,31%), bootstrap percentil 95%
`0,96665x..1,01267x`. A variacao do host foi grande e o intervalo inclui 1, mas
nao ha ganho demonstrado. A alteracao de codigo foi retirada do worktree e nao
foi promovida. Guardar os dados em vez da funcao nao reduziu de forma confiavel
o custo dominante do processo.

A campanha valida 50.000 IRQs por run e mantém os logs individuais. Reexecute
`py -3 verify.py` para validar resultados, intervalos e hashes disponiveis.
`candidate.patch` preserva a variante avaliada. A proxima otimizacao precisa
reduzir quantidade/custo dos handoffs de escrita com prova de ordem FIFO no
Scheduler, e sera medida como nova variante independente.
