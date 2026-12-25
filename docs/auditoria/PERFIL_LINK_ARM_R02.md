# Perfil ARM derivado do mapa de link

Continuação: a [receita v4 com geradores QAPI/trace](GERADORES_NATIVOS_R02.md)
preserva este perfil de 722 unidades e regenera 604 de suas entradas de
out-module. Os resultados abaixo conservam a receita v3 anterior; os demais
geradores/configurações, provisionamento, fontes/notices e CI seguem abertos.

Continuação do [SDK relocado](SDK_RELOCAVEL_R02.md). A receita congelada
compilava 916 unidades: 457 explícitas e 459 membros de dois arquivos
estáticos. O mapa da DLL aceita seleciona 259 de 449 membros do primeiro
arquivo e seis de dez do segundo. As outras 194 unidades não entram nessa
DLL. Elas não são classificadas como removíveis em todas as variantes.

O objetivo desta etapa é compilar 722 unidades para produzir o mesmo
perfil ARM, preservando fontes, SDK, registradores de tipos, APIs e corpus.
Não se retira funcionalidade para reduzir o teste. Não são 194 bibliotecas
reescritas ou licenças resolvidas; são unidades de compilação fora desse
artefato. Os 2.099 arquivos de fontes e os 442 requisitos de SDK continuam
preservados. A meta integral da auditoria permanece ativa.

## Prova antes da reconstrução

`native_archive_profile.py` confere a receita e o relatório aceitos, deriva
o conjunto pelo mapa real e copia os 722 objetos selecionados por hash.
Essa primeira etapa é um **relink diagnóstico com reutilização de objetos**,
não uma reconstrução limpa. Os arquivos estáticos são recriados em saída
nova com os mesmos membros selecionados e mesma ordem relativa; os 457
objetos explícitos são mantidos. O build, os objetos e a DLL aceitos ficam
intactos.

O linker desta configuração calcula a base preferencial a partir do nome
de saída, incluindo seu caminho. O teste conserva explicitamente a base
da referência ao mudar o diretório de saída. Não desativa ASLR, high-entropy
VA ou NX: o campo de características da DLL é comparado integralmente.

A DLL obtida foi comparada em todos os bytes após separar apenas três
campos: timestamp COFF, checksum PE e timestamp do diretório de exports.
Os valores e offsets originais desses campos são registrados. Não se
normalizam código, dados, RVAs, imports, exports, recursos ou símbolos de
debug. Os dois arquivos originais não são modificados. O hash da imagem
nessa comparação foi igual:
`b25dbd3fe08aad430b25fbb181425fc13b867aa599b21251813d6bc454f163e6`.

Como controle, retirou-se também um membro que o mapa selecionava. O link
recusou referências não resolvidas. Seu log é preservado e nenhuma DLL
desse controle recebe aceite. O conjunto selecionado do relink positivo
também é conferido contra o mapa de origem.

A primeira invocação da sonda falhou ao procurar um hash usando uma chave
de caminho normalizada pelo Windows, diferente da grafia com barras mistas
do relatório. O acesso passou a usar a chave original. Essa tentativa não
chegou ao link; a cópia inicial e o script anterior são preservados.

## Receita v3 e controles

`prepare_native_archive_profile.py` exige a prova anterior e valida os
objetos, logs, mapas e imagens. As cópias dos fontes Python efetivamente
executados permitem conferir a época anterior do helper, que depois ganhou
suporte ao novo formato, sem alterar o relatório histórico.

A receita v3 conserva uma cópia identificada da receita pai v2 e de seu mapa.
O replay deriva novamente o conjunto e recusa alterações na lista de
unidades, objetos explícitos, membros dos arquivos, fontes, SDK ou comando
de link. O único parâmetro de link adicional fixa a base preferencial já
usada pela referência; os flags de proteção permanecem.

São mantidos os nomes de saída originais dos objetos. Os índices das listas
de unidades são remapeados para as listas de arquivos e de objetos explícitos.
Cada unidade selecionada precisa ser compilada novamente. O replay antigo
v2 continua com seu conjunto de 916 unidades; o v3 valida o perfil de 722.

Passaram 12 controles negativos e 15 observações: os oito controles de
SDK/fontes/caminhos/Python/jobs já existentes, mais alterações na lista de
unidades, lista explícita, membros de arquivos e mapa pai. As recusas
acontecem antes de criar a saída do build. Esses testes não invocam
compiladores nativos.

## Reconstrução limpa e corpus

A varredura da receita reduzida conferiu 722 unidades e 2.161 dependências,
contra 916 e 2.462 na referência. A compilação limpa passou nas 722 unidades,
sem reutilizar objetos nativos. A DLL tem SHA256
`0982d8b7878fa7846db4bddf9accb8b3f547c20daba804f957ba15c4e0067580`.
Seu mapa selecionou o mesmo conjunto de componentes. O relink diagnóstico
foi validado separadamente dessa reconstrução e do corpus funcional.

A validação funcional passou nos 147 processos: 20 clientes, 12 Scheduler,
48 Arduino SAM e 67 HAL F411, com hashes e traces vinculados. Reaproveitou
os executáveis aceitos; não recompilou todo o Core. Foram 143 traces brutos
idênticos. Preserva a distinção do
[contador diagnóstico de idle](SDK_RELOCAVEL_R02.md): os quatro totais de
CHECKs são registrados separadamente, com testemunhas pareadas e controles
da comparação; os demais bytes e o status de cada cliente coincidiram.
Passaram as 16 testemunhas pareadas e os oito controles de corrupção de
trace que protegem essa distinção.

Coincidiram os 203 nomes/ordinais de exports, os 22 imports e o objeto do
recurso próprio, além dos metadados VERSIONINFO. A referência imediata de build é a DLL do
SDK relocado; o corpus funcional conserva sua referência canônica ARM.

## Ganho e limites demonstrados

O relink preservou a imagem fora dos três campos de metadados declarados.
A reconstrução limpa eliminou 194 compilações, cerca de 21,2% das unidades,
e passou no corpus delimitado. Isso não prova redução proporcional do tempo de build, nem ganho
de execução do simulador. As unidades omitidas já estavam fora da DLL, então
não se atribui a elas redução nova de tamanho ou memória em execução.

O SDK, snapshots/configurações e corpos do pacote nativo continuam privados;
reconstrução por geradores, fontes/notices correspondentes, disponibilização
aprovada do pacote e CI limpa ainda são gates de R02. Outros perfis/configurações
precisam de seus próprios mapas e provas. Não se amplia esse corte para
Xtensa, AVR, outras plataformas ARM ou funcionalidades futuras por associação.

R01/restart/unload globais, hardware/periféricos/corpus completos, fidelidade
física, IRQ100k/causalidade de 1,71x, soak/RSS e velocidades globais com dados
coerentes em FPGA/CLP/gráficos/áudio continuam no escopo integral aberto.

## Evidências

O [manifesto](execucao/r02-perfil-link-arm/manifesto.json) identifica os
relatórios, comandos, logs, mapas e scripts próprios preservados no
[arquivo de texto](execucao/r02-perfil-link-arm/evidencia-texto.zip).
O conjunto de dependências de compilação caiu de 2.462 para 2.161 e foi
conferido como subconjunto da referência. Os logs da primeira falha de
caminho e as épocas dos scripts também foram conservados. A prova de
relink declara reutilização de objetos; a reconstrução limpa declara
explicitamente sua ausência. Corpos nativos/SDK, binários e logs privados
do computador não entram nesse arquivo.

## Regeneração sem cópia manual das épocas

A primeira campanha preservou manualmente `executed-source/` e
`source-aliases.json`. A sonda passou a gerar esses arquivos por conta
própria, antes do relink, registrando os três scripts Python de entrada
como artefatos com hash. O preparador exige o conjunto exato, o caminho
local de cada cópia e sua identidade, mesmo quando o arquivo de trabalho
ainda coincide com a época registrada. Continua recusando alterações
inesperadas nas entradas; a exceção histórica para o helper tem cópia e
hash obrigatórios. Suas próprias dependências Python também entram no
relatório da preparação.

`test_native_archive_regeneration.py` executou uma nova sonda e uma nova
preparação em diretórios novos, usando as entradas v2 preservadas. A
receita v3 resultante, o replay, o mapa pai e os 2.099 arquivos copiados
coincidiram com o pacote aceito. A identidade da receita liga essa prova
à reconstrução limpa anterior; não houve outra compilação nativa nem
outro aceite de corpus nesta campanha. O relink diagnóstico voltou a
preservar a imagem nos termos já delimitados e recusou o membro usado
ausente.

Cinco controles, em cópias privadas dos metadados, recusaram o arquivo de
épocas ausente, uma entrada ausente, uma cópia alterada, um caminho fora
do diretório previsto e um hash divergente. Todos recusaram antes da
criação do pacote de saída, sem compilador ou linker nos controles de
metadados. Os pacotes, fontes e DLLs aceitos ficaram intactos.

Com as entradas correspondentes aos hashes registrados e diretórios novos:

```text
python native_archive_profile.py --packet <pacote-v2> --native <relatorio-v2> --sdk-root <sdk-copiado> --output <prova-nova>
python prepare_native_archive_profile.py --packet <pacote-v2> --native <relatorio-v2> --proof <prova-nova/report.json> --output <pacote-v3-novo>
```

O [manifesto da regeneração](execucao/r02-regeneracao-perfil-arm/manifesto.json)
e seu [arquivo de texto](execucao/r02-regeneracao-perfil-arm/evidencia-texto.zip)
conservam comandos, logs, scripts e metadados. Essa correção elimina uma
etapa manual oculta do procedimento congelado; não regenera as
configurações/snapshots nativos, não publica os corpos privados e não
substitui os gates de fontes correspondentes, notices e CI limpa de R02.
