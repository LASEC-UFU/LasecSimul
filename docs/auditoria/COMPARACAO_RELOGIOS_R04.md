# Comparação exata e fonte canônico do relógio

A comparação de instantes racionais conserva a validação existente e passa
a evitar divisões em dois casos: denominadores iguais e pelo menos uma fase
zero. A parte inteira já era comparada primeiro. Os casos restantes conservam
o algoritmo anterior de frações contínuas, sem produtos com risco de overflow.

O contrato portátil, a reconstrução nativa e as regressões selecionadas
passaram em 24/12/2026. A comparação de IRQ100k **não demonstrou ganho de
throughput**; a composição completa nova teve medianas aproximadamente
1,17%/0,99% menores nos dois blocos. O ganho desta entrega é alinhar a geração
do trecho nativo ao fonte canônico e verificar sua equivalência, com atalhos
exatos na comparação. Não se declara corrigida a regressão de velocidade,
nem encerrados R02/R04/R10 ou a auditoria integral.

## Exatidão e consumidor

O instante é `now_ps + phase/hz`, com fase menor que o denominador.
Após validar ambos os relógios e comparar a parte inteira:

- Com o mesmo denominador positivo, a ordem é a ordem das fases.
- A fração zero é menor que qualquer fração válida não nula, seja qual for
  seu denominador; duas fases zero representam a mesma fração.
- Frações não nulas com denominadores diferentes usam o caminho anterior.

A implementação compara booleanos, sem subtrair inteiros de 64 bits que
poderiam transbordar. Mantém a recusa de clocks inválidos, incluindo timestamp
reservado, denominador zero, período fora do domínio e fase inválida.
Não muda período, orçamento, grant, despacho de IRQ, resolução ou timestamp.

O consumidor inclui a ordenação do Core/Scheduler e os relógios racionais do
provedor. O objetivo é remover trabalho repetido mantendo os instantes exatos;
não trocar fidelidade por uma taxa anunciada.

## Divergência encontrada no pacote nativo

O provedor de referência `b21e…` não compila `engine/core/src/time.c` como
unidade independente. Seu corpo estava copiado no início de
`accel/tcg/lqemu-rational-clock.inc`, seguido da ponte racional nativa.
Essa cópia era anterior ao retorno rápido validado de avanço por zero ciclos
que o Core já continha. A diferença era de otimização; o contrato de avanço
zero deve continuar equivalente, inclusive em fases fracionárias e perto
do timestamp reservado. Não se atribui a ela a regressão histórica inteira.

O preparador agora compõe o prefixo a partir do fonte canônico do repositório
e preserva exatamente o sufixo da ponte do pacote aceito. Confere antes que
o prefixo antigo corresponde ao fonte de referência sem o atalho zero,
e que a nova mudança de comparação é a única diferença no fonte do Core.
Registra os hashes do fonte canônico, prefixo antigo, ponte e geração.

É alterado um template de fonte em uma receita nova: 2.099 arquivos e as
mesmas 916 receitas de unidades. O replay, o recurso próprio da DLL e as
outras entradas continuam iguais. O pacote anterior permanece intacto.
Esse gerador delimitado não resolve os demais snapshots/configurações,
provisionamento, notices, fontes SDK e checkout/CI limpos de R02.

## Oráculo independente e controles

O runner `test_clock_compare.py` compila três corpos em GCC e MSVC: fonte
anterior do Core, prefixo nativo anterior e fonte novo. O oráculo Python
compara os instantes completos por multiplicação cruzada com inteiros de
precisão arbitrária; não usa float nem o algoritmo C como referência.

São 200.448 pares e **1.202.688 comparações**, com denominadores comuns,
fase zero, frações não nulas, partes inteiras diferentes, frações equivalentes,
frações próximas além da precisão de float, limites, inválidos e ponteiros
nulos. Foram também **41.208 verificações** de advance/edge por zero ciclos,
conferindo os bytes de entrada e a preservação da saída recusada.

Três corpos deliberadamente incorretos são detectados: ignorar diferenças
de fase com denominador comum, ignorar a outra fase quando uma é zero e
retirar a validação de relógio. Não são ligados ao produto.

O primeiro contrato usou quatro variantes, antes de identificar a cópia
nativa. O contrato ampliado preserva seu próprio fonte executado. O runner
publicado acrescenta uma referência Git explícita para poder ser repetido
após o commit. Sua primeira repetição falhou ao gravar o relatório, porque
o loop de casos sobrescrevia a variável dos argumentos. Essa tentativa não
tem relatório aceito. Corrigida a captura da referência antes do loop, o
contrato completo foi repetido e passou com o runner publicado. Não houve
mudança dos corpos C usados na reconstrução nativa entre essas fases.
Os snapshots e hashes de cada fase permanecem distintos.

## Gates de integração e medição

A campanha recompilou as 916 unidades, com 2.462 dependências observadas
dentro das fontes/SDK declarados. Nenhum objeto nativo antigo foi reutilizado.
A candidata tem SHA256
`b60dbb5ca5c37beb17d131d1ecf9fb4d6c804d19c93225d96002c7a6040743fe`.
Os 203 exports e sua ordem, o VERSIONINFO próprio e o objeto de recurso
permaneceram iguais aos da referência `b21e…`.

O Core foi recomposto em diretório novo. O Ninja executou 126 passos,
incluindo a recompilação dos 80 objetos comuns e dos 37 objetos da bridge.
Não houve reaproveitamento byte a byte desses objetos. A guarda inicial
parou antes dos testes ao constatar hashes diferentes; ela não foi removida
para aceitar diferenças de programa indiscriminadamente.

A investigação identificou caminhos de objeto diferentes em CodeView e
checksums COFF. Em cópias privadas, `objcopy --strip-debug` removeu informação
de depuração; `.chks64` só foi removida após conferir os flags
`LNK_INFO|LNK_REMOVE` e ausência de flags de memória/código/dados. A data de
compilação do cabeçalho COFF também foi zerada nessas cópias. As 80 identidades
normalizadas coincidem, e na bridge somente `time.c.obj` permanece diferente.
Objetos originais mantêm seus hashes brutos e **nenhuma cópia normalizada
foi ligada**. A referência para o significado de `LNK_REMOVE` é a
[especificação PE/COFF da Microsoft](https://learn.microsoft.com/en-us/windows/win32/debug/pe-format).

Uma sonda separada confirmou que `copy2` conserva conteúdo, mtime e validade
do registro de dependências no objeto examinado. O comando expandido desse
objeto também coincide entre árvores. Isso não identifica uma causa única
para toda a invalidação incremental; o custo adicional do build permanece
registrado, sem atribuí-lo a mudança de código nos 80 objetos comuns.
O build concluído foi retomado após validar essas identidades, com fonte do
runner anterior e comandos preservados, sem recompilar novamente o conjunto.

| Gate funcional | Resultado |
|---|---|
| Clientes nativos GCC/MSVC, legacy/rational | 20 casos passaram |
| Scheduler nos seis fatores, normal/exceção | 12 casos passaram |
| Corpus Arduino ADC/GPIO/IRQ37 | 48 casos/96 épocas, traces e estados iguais |
| HAL F411/F401, incluindo clock/DMA/Stop | 67 casos, traces selecionados iguais |

A medição de IRQ100k usou quatro composições: Core anterior/novo cruzado
com provedor anterior/novo. Isso separa o efeito do Core do conjunto nativo;
o provedor novo inclui tanto a comparação quanto a propagação do atalho
zero já existente no fonte canônico. Não atribuir todo ganho exclusivamente
à comparação. Foram 14 repetições por composição, ordem alternada, 100 ms
virtuais de aquecimento e 100 ms medidos por processo. Todas as 56 janelas
confirmaram 10.000 IRQs e afinidade restaurada na CPU lógica 4, com Livre,
idle/pump explícitos e sem compilação/profiling concorrentes. O contador
deliberadamente duplicado foi recusado. O plano de energia foi preservado;
frequência efetiva e interferência externa do host não foram controladas.

| Core / provedor | Mediana bloco 1 | Mediana bloco 2 |
|---|---:|---:|
| anterior / anterior | 0,287342x | 0,288074x |
| anterior / novo | 0,289157x | 0,289300x |
| novo / anterior | 0,288753x | 0,286399x |
| novo / novo | 0,283972x | 0,285215x |

A composição completa nova ficou abaixo da referência nos dois blocos;
essas amostras foram mantidas. Não se infere que a correção de fonte canônico
resolve o gargalo, nem se descarta a queda como ruído sem evidência adicional.
O benchmark atual continua muito abaixo de tempo real. A comparação causal
com 1,11x/1,71x de outro caminho permanece aberta. Os provedores anteriores
e seus marcadores não foram substituídos silenciosamente.

O [manifesto](execucao/r04-clock-compare/manifesto.json) vincula
[2.336 entradas textuais](execucao/r04-clock-compare/evidencia-texto.zip):
receitas, relatórios, comandos, logs, controles e fontes próprios. Não há
DLLs/objetos/ELFs, corpo da ponte nativa, fontes SDK, imagens ou logs privados
de saúde do PC. Os resultados de fases antigas são preservados por hash;
não são somados como novos casos do contrato publicado.

## Repetição e limites

`test_clock_compare.py --native-packet <pacote-b21e> --output <pasta-nova>`
usa por padrão a referência Git
`7f1ee6ff75434bc961c7ce8d7ec75a99f97e5110`; `--baseline-ref` permite indicar
explicitamente outra referência aprovada. O preparador recebe `--packet`,
`--native`, `--contract` e `--output`, todos apontando às entradas registradas.
O replay deve usar o diretório bin do SDK no PATH e no máximo dois jobs.

Esta alteração não certifica ciclos físicos, todas as sete plataformas,
periféricos completos, USB/Arduino/ESP-IDF arbitrários, clocks independentes,
restart/unload/rollback global, soak/RSS, IRQ100k em tempo real, fatores
sustentados ou distribuição/licenças. A meta integral permanece ativa.
