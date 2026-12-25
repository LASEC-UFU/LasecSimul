# Geradores auxiliares no replay ARM

A receita v5 amplia o [replay QAPI/trace](GERADORES_NATIVOS_R02.md)
com 20 saídas auxiliares: 17 tabelas de teclado, dois arquivos de block e
um arquivo C de descrições XML do GDB. Preserva o perfil congelado de
722 unidades ARM. Não promove automaticamente uma DLL ao produto atual.

São 624 saídas regeneradas por 279 comandos, com 175 entradas adicionais
de schemas, dados e geradores. A tabela de templates passa de 2.099 na
receita v3 para 1.650 na v5, ante 1.658 na v4. Há ainda 43 intermediários
de trace também gerados. Os bytes são conferidos contra a receita v3,
substituindo somente os tokens de caminhos de relocalização existentes.

## Execução

O executor continua usando Python `-I -S -B` e fontes copiados e vinculados
por hash. A receita vincula também 93 arquivos observados do runtime
Python. As novas saídas usam uma lista de arquivos exatos permitidos para
escrita. Quando o gerador escreve em stdout, o executor captura o stream
nesse arquivo, sem executar Meson ou um shell. Também admite o diretório
do gerador keycodemapdb copiado. Mantém a auditoria de leitura e a recusa
de subprocessos e sockets; isso não prova isolamento host adversarial nem
closure completa de chamadas de sistema ou provisionamento do Python.

O executor oferece `exit`/`quit` equivalentes a `sys.exit`, sem carregar
`site`. Essa compatibilidade foi necessária na tentativa com decodetree.
As saídas prontas selecionadas ficam ausentes do pacote de entrada.

## Decodificadores ainda pendentes

Continuação: a [investigação da ordem determinística](ORDEM_DETERMINISTICA_DECODERS_R02.md)
verifica a permutação de campos e seus efeitos, sem ainda integrar ou retirar
os oito snapshots da receita descrita aqui.

A primeira tentativa abrangia outras oito saídas de decodificadores ARM.
Ela foi rejeitada. O gerador local implementa ordenação topológica com
iteração de conjuntos Python: campos sem dependências podem aparecer em
ordens diferentes. Nos oito arquivos observados, tamanho e multiconjunto
de linhas coincidiram, mas os bytes e hashes divergiram. Essa observação
não prova equivalência semântica nem autoriza aceitar C reordenado.

Os oito snapshots permanecem como entradas na receita v5. Não houve
normalização de linhas, mudança dos hashes esperados ou alteração do
gerador de terceiros para fazê-los passar. As duas tentativas anteriores
ficaram preservadas localmente; a evidência pública inclui apenas seus
metadados e scripts próprios. Uma etapa específica deve resolver a
reprodutibilidade dos decodificadores e testar suas dependências.

Restam 18 entradas congeladas de `out-module`: os oito decodificadores,
`compile_commands.json`, `build.ninja`, `block.syms`, `qemu.syms`,
`config-host.h`, `arm-softmmu-config-target.h`, `config-poison.h`,
`qemu-version.h`, `qemu-options.def` e `arm-softmmu-config-devices.h`.
Esse número conta arquivos deste perfil, não bibliotecas pendentes do
projeto inteiro.

## Validação e limites

A preparação regenerou as 624 saídas e conferiu todos os bytes. Passaram
14 controles: os 12 anteriores e mais uma saída auxiliar deliberadamente
corrompida, recusada antes da compilação, e uma escrita fora do arquivo
de saída declarado, recusada mesmo dentro do diretório QAPI. As entradas
e o conjunto de arquivos do pacote original permaneceram intactos.

A reconstrução relocada regenerou as 624 saídas e compilou as 722
unidades sem reutilizar objetos. As 2.161 dependências e o grafo de
comandos coincidiram com a referência após substituição dos caminhos.
Todos os 2.099 templates da receita v3 foram reproduzidos no novo
diretório de fontes, incluindo as saídas regeneradas. A DLL candidata
tem SHA-256 `01e9a02c308645a175d74afce0566d23dbf669e676603771fb8dcd2de40820ed`.

Passaram 147 processos do corpus congelado ARM/Core: 20 clientes,
12 Scheduler, 48 Arduino e 67 HAL. Foram preservados os 203 exports,
imports e objeto de recurso. Houve 143 traces brutos idênticos; os quatro
restantes diferiram somente no contador diagnóstico de polling idle já
tratado pelo normalizador anterior. Passaram ainda 16 observações desse
contador e oito controles negativos do normalizador. Os clientes Core
não foram recompilados e a DLL não foi promovida aos marcadores atuais.

A [evidência textual](execucao/r02-geradores-auxiliares/manifesto.json)
contém 1.946 entradas. O SHA-256 do ZIP é
`c0401b002cad5d84537d845862f1d9a112835742b8b4e5dfb6608758fdf08665`.
Contém scripts próprios, metadados, hashes e logs selecionados, sem
corpos SDK/geradores de terceiros, binários ou logs privados do PC.

Continuam abertos provisionamento e fontes correspondentes do SDK,
notices/licenças, CI independente do scratchpad, demais variantes e os
gates integrais de hardware, lifecycle, precisão, desempenho sustentado e
velocidades globais. Esta etapa não mede ganho de desempenho nem encerra
R02 ou a auditoria. Logs privados do PC e corpos/binários de terceiros
não fazem parte da evidência pública.
