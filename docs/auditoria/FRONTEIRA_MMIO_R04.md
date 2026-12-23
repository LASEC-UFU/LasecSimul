# Fronteira MMIO dos grants ARM - R04/R10 parcial

O cliente isolado de grants ganhou um corpus de seis instrucoes Thumb:
prepara 42, carrega endereco, escreve MMIO, le MMIO e incrementa outro
registrador. Os dois callbacks pedem exit. Nenhuma politica do Core muda.

[Evidencia](execucao/r04-fronteira-mmio/manifesto.json): grants 1/2/4/16/64/256
passaram com escrita no ciclo de indice 3 e leitura no indice 4. Ao retornar
da escrita, PC=0x108 e o registrador de leitura ainda contem o sentinela.
Ao retornar da leitura, PC=0x10a e o registrador ja contem 99, fornecido pelo
callback. Nenhuma instrucao posterior a esse acesso executou na mesma chamada.
Uma chamada posterior executa a sexta instrucao, tambem conferida.

Isso prova yield **apos** o acesso neste corpus, nao uma pausa anterior ao
MMIO. Callback exit nao revoga a leitura nem fornece protocolo para entregar
sua resposta depois. O teste verifica registradores fora do callback, sem
reentrada proibida na API. Saidas iniciais EXIT sem ciclos sao drenadas com
limite e somente antes de qualquer instrucao/acesso; nao contam como fronteira
MMIO. Uma tentativa inicial que nao aceitava essa drenagem foi corrigida.

Os 35 casos anteriores sem MMIO tambem passaram novamente, mantendo resultados
de estado e amortizacao: aproximadamente 810 ns/instrucao em grant 1 e 8,1 ns
em 256. Os tempos continuam sendo do cliente isolado, nao do circuito.

## Requisitos para execucao em blocos no circuito

1. A leitura deve aguardar o instante aceito do Core antes de consumir dados
   do dispositivo. A API atual executada adiantada nao satisfaz esse requisito.
2. Uma escrita precisa preservar instante, ordem e visibilidade perante outros
   produtores; yield apos escrita, sozinho, nao valida adiantamento.
3. Um limite de grant deve considerar deadlines nativos e externos, IRQ, DMA,
   clock e entradas aceitas. Ausencia de MMIO no inicio nao prova todo o bloco.
4. RAM compartilhada e estado depuravel tambem sao observaveis. Nao se deve
   expor estado futuro enquanto o Core ainda pode aceitar/rejeitar um passo.
5. Uma futura capacidade de parada anterior/suspensao de acesso precisa
   definir token, resposta, cancelamento, reset, falha e instrucao multipla
   com efeitos parciais. Ausencia da capacidade deve manter fallback atual.
6. O aceite exige traces contra grants por instrucao, inclusive chegadas de IRQ
   e alteracoes eletricas durante o bloco, sem aumentar tolerancia temporal.

Esses itens sao requisitos derivados da evidencia; **a nova capacidade ainda
nao foi implementada**. Nao se acrescentou uma tabela ABI vazia nem suporte
simulado. O proximo experimento precisa verificar onde o backend pode suspender
um acesso antes de consumir seus efeitos, incluindo instrucoes com mais de um
acesso, antes de habilitar batching no Core.

Reproduzir com `benchmark_native_grants.py --library <dll> --descriptor <chip>
--output <pasta-nova>`; hashes, compilador, comandos e resultados no manifesto.
So logs/JSON sao publicados. IRQ100k, precisao, demais arquiteturas/perifericos,
velocidades globais e todos os gates restantes da auditoria continuam ativos.
