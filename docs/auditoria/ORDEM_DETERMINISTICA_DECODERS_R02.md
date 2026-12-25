# Ordenação determinística dos decodificadores ARM

Continuação: a [receita v6](REPLAY_DECODIFICADORES_R02.md) integra a política
e a verifica em uma reconstrução/corpus completos do perfil congelado.
Os limites e resultados abaixo registram a investigação anterior, preservada.

Esta investigação continua os [geradores auxiliares](GERADORES_AUXILIARES_R02.md).
Resolve parte da evidência necessária para substituir os oito snapshots de
decodificadores, mas **a receita v5 permanece intacta e os oito snapshots
ainda são entradas**. Restam 18 entradas congeladas de `out-module`.

## Origem e alcance da diferença

O gerador congelado ordena campos por dependências, usando conjuntos Python
para desempatar campos independentes. O experimento substitui em memória
somente o método de ordenação por camadas de nós prontos ordenados por nome.
Não altera o arquivo de terceiros. O runner próprio usa `-I -S -B`; ainda
não está integrado à auditoria de arquivos e ao replay de produção.

Foram gerados os oito includes em dois processos/conjuntos de fontes novos,
com os mesmos hashes de saída canônica. A instrumentação registra os limites
dos blocos de atribuição, sem modificar o resultado da geração. Entre a
referência histórica e a saída canônica, os bytes externos a esses blocos
coincidiram. Nos blocos, cada destino manteve exatamente a mesma expressão
e os mesmos bytes de atribuição; mudou somente sua posição.

São 1.427 blocos observados, dos quais 244 mudaram de ordem, com 1.194
atribuições. Os grafos deste perfil não têm dependências entre campos:
as expressões usam a instrução e auxiliares/contexto, sem ler outros campos
decodificados. O suporte a dependências foi exercitado separadamente.

## Verificação do subconjunto C envolvido

O verificador AST examinou as 20 funções auxiliares usadas e as 1.194
expressões. Aceita somente operações escalares, escritas em parâmetros
escalares/variáveis locais e chamadas conhecidas. A única leitura de
contexto encontrada foi `DisasContext.condexec_mask`, declarado como `int`
ordinário no header vinculado. Nenhuma função examinada escreve no contexto
ou na memória dos campos. A constante `MO_32` também foi vinculada ao header.

Foram conferidos os limites constantes das 1.361 chamadas diretas a
`extract32`, `sextract32` e `deposit32`, além das chamadas existentes nos
auxiliares. As 380 declarações de campos das structs geradas são `int`
ordinários, sem qualificadores, ponteiros, arrays ou bitfields. O parser
examina essas declarações completas; não se apresenta como frontend C de
toda a unidade nativa. Os pragmas de diagnóstico conhecidos são reconhecidos
explicitamente; outros diretivos e construções fora do subconjunto recusam.

O resultado sustenta a comutação das atribuições independentes nesse
subconjunto e no domínio em que as expressões C existentes têm comportamento
definido. Não é uma prova de todos os caminhos do compilador, de aliasing de
todos os chamadores, das instruções ARM ou de equivalência de todo o backend.
Não corrige nem descarta eventuais comportamentos indefinidos anteriores.
Esses limites devem acompanhar a futura decisão de integração.

O runtime observado do parser `pycparser` é versão 3.12, com hashes de sete
arquivos Python registrados. Seus corpos não são publicados nem ele se
torna dependência do produto. Provisionamento completo desses instrumentos
continua fazendo parte de R02.

## Controles e comparação compilada

A política coincidiu com uma implementação por camadas usando `graphlib`
nos 1.427 grafos reais, inclusive com inserção de nós/predecessores invertida,
e em 1.024 DAGs sobre cinco nós, com arestas orientadas por uma ordem total.
Há também um caso com predecessor externo. Passaram 18 controles negativos:
nove estruturais/ordenação e nove de auxiliares/expressões. Incluem mudanças
em cabeçalho, trailer e expressão, blocos sobrepostos, remoção/inversão de
uma dependência explícita de teste, ciclos, escrita de contexto, leitura
global, chamada desconhecida, dereferência, incremento e bitfield inválido.

Foram compiladas, primeiro na ordem histórica e depois na canônica, quatro
unidades que consomem os oito includes: `translate-m-nocp`, `translate-mve`,
`translate-vfp` e `translate`. São oito objetos novos, com os mesmos fontes
de base, diretório, SDK e flags, mudando apenas os includes e destinos dos
objetos/dependências. Houve no máximo dois compiladores simultâneos.

**Os quatro objetos diferem em `.text` e `.pdata`**, e dois também em
`.rdata`. Portanto, identidade binária não é evidência disponível de
equivalência. A análise COFF inclui bytes, características e relocações das
seções; exclui apenas seções de debug na comparação de runtime. O primeiro
parser tratou incorretamente o ponteiro de dados zero de `.bss` como offset
no arquivo; a comparação corrigida modela os bytes não inicializados como
zero e conserva os hashes dos objetos. A falsa divergência de `.bss` foi
retirada; as diferenças de código permanecem. Ambos os scripts e relatórios
ficaram identificados por versão na evidência.

## Evidência e próximo aceite

A [evidência textual](execucao/r02-ordem-decodificadores/manifesto.json)
tem 36 entradas, com SHA-256 do ZIP
`fa7c1c7b20cdd1754e1923a60218d6a47e4b36ac40121fa84b183e7716285682`.
Inclui scripts próprios, relatórios, hashes e metadados de campos/grafos.
Não inclui C gerado, fontes/objetos SDK, corpos do parser ou logs privados
do PC. Os fontes e binários de referência permanecem privados e vinculados
à campanha anterior. Tentativas intermediárias recusadas foram preservadas
localmente, incluindo problemas de expansão de caminho e entrada do parser.

O próximo passo é integrar uma política versionada à geração auditada,
vincular a comparação estrutural e os checks de efeitos às entradas
efetivamente usadas, testar recusas e reconstruir/testar uma DLL completa.
A mudança de hashes dos decodificadores precisa ser explícita e condicionada
a esses gates; não pode ser mascarada pelo normalizador de traces.
Esta campanha não religou a DLL, não repetiu o corpus Core, não promoveu
provedor nem mediu ganho de desempenho. A auditoria integral permanece aberta.
