# Compilação ARM a partir do pacote de fontes

Esta etapa integra os [fontes reconstruíveis](FONTES_RECONSTRUIVEIS_R02.md)
ao caminho de compilação da receita v8. `native_source_packet.py` prepara
uma semente sem os 1.515 payloads de `fs/native/src-module/` e os repõe
exclusivamente a partir do pacote de fontes. O diretório desses payloads
precisa estar ausente da semente, inclusive quando vazio.

## Fluxo e identidade

`slim --packet ORIGINAL --output SEMENTE` é uma preparação única que
valida o pacote v8, copia seus outros arquivos e exclui todos os payloads
de fontes nativos. A semente ensaiada tem 150 arquivos de suporte e
metadados, além de seu novo descriptor. Seu inventário completo, a receita
e a identidade da ferramenta ficam vinculados em `source-seed.json`.

`hydrate --packet SEMENTE --source-package FONTES --source-output ARVORE
--output PACOTE` primeiro valida os metadados e a compatibilidade do
pacote de fontes com a receita. Restaura os 11.214 arquivos em destino
novo, confere seu inventário e copia 1.515 deles para os caminhos de
compilação declarados. Todos coincidem com os templates sem transformação
de bytes ou caminhos. Por fim, o verificador v8 valida o pacote completo.

A receita não muda: SHA-256
`9fdcdd26bfc5624eca2b2396759f50f7d6224acf42a034ddd4ce9a3c865628ad`.
Permanecem 1.641 entradas na tabela; a diferença é a procedência demonstrada
dos 1.515 payloads nativos. Os outros 126 templates continuam explícitos,
incluindo código e metadados próprios. Não se declara que todos os inputs
de build foram eliminados.

O build usa `PACOTE/replay.py build`, recebendo o SDK reduzido de compilação,
`--configuration-source-root ARVORE`, SDK completo e Python de configuração,
área nova sem espaços para configure e `--jobs 2`. O destino final e o
pacote foram exercitados com espaços. O replay não recebe o pacote original
ou a antiga árvore de fontes como argumentos: lê os payloads que acabaram
de ser derivados do pacote reconstruível. Os certificados históricos
continuam oráculos explícitos de identidade e comportamento.

## Controles da entrada

`probe_native_source_packet.py` ensaia nove recusas antes de criar a árvore
restaurada: arquivo da semente alterado; arquivo inesperado; diretório de
fontes reintroduzido; identidade da ferramenta alterada; descriptor de
fontes alterado; receita incompatível; inventário de fontes incompatível;
destino final existente; Python com `-O`. O destino existente conserva seu
sentinela. Os controles não copiam os grandes payloads privados.

## Validação da cadeia completa

A campanha concluiu configuração nova, geração, conferência de dependências,
compilação das 722 unidades em área vazia e link, sem objetos nativos antigos.
Foram conferidas 2.161 dependências, seis headers de configuração, 2.090
descritores de compilação, 287 comandos de geração, 632 saídas diretas de
geradores e 1.427 grafos de decodificadores. A conferência de 1.515 templates
de fontes não precisou de sobreposições. A assinatura dos descritores segue
a referência v8; nenhuma flag foi descartada para obter igualdade.

A verificação da DLL e do corpus aprovou 203 exports, imports e objeto de
recurso preservados, 20 clientes, 12 cenários do Scheduler, 48 Arduino SAM
e 67 HAL F411: 147 processos. Houve 144 traces brutos iguais; três diferiram
somente no contador de CHECKs de idle. Os quatro casos de idle continuam
identificados como diagnósticos, inclusive aquele cujo bruto coincidiu
nesta execução. Dezesseis processos testemunhas e oito corrupções recusadas
verificaram o tratamento limitado desse contador.

SHA-256 da DLL candidata:
`53f70dc15377636dd6c91a38b4cffe240e0ebab4207f22afd896bfe9113ffabb`.
Ela não foi promovida ao provedor atual. Os clientes Core do corpus não
foram recompilados. O resultado não demonstra ganho de runtime, memória,
tamanho ou fidelidade física.

[Manifesto](execucao/r02-build-fontes-reconstruidos/manifesto.json) e
[arquivo textual](execucao/r02-build-fontes-reconstruidos/evidencia-texto.zip)
publicam 31 entradas, incluindo inventários, relatórios, controles e
ferramentas próprias. SHA-256 do ZIP:
`96d061274d23077342086fa2425ee8eb86386ceacb07f82c2eb8c27e8163e102`.
Não são publicados payloads de fontes/patch/SDK, binários, stdout do
compilador ou telemetria do computador. A evidência anterior conserva os
commits-base e o inventário do pacote de fontes, vinculados por hash.

## Limites restantes

A semente e o pacote de fontes continuam privados. A preparação `slim`
lê o pacote v8 original uma vez; isso é distinto da restauração e do build.
Não há alegação de reconstrução a partir de checkout público isolado.
Ainda faltam provisionamento completo/legal de fontes e SDK, revisão de
notices/licenças, CI e variantes. A mesma receita preserva o contrato
experimental ARM; não certifica as sete plataformas, hardware físico,
desempenho, velocidade global ou lifecycle integral.

O ganho demonstrado é integrar fontes reconstruídos à compilação real,
sem exigir os 1.515 payloads originais na semente de entrada. O custo é
manter bases/patch, preparar a semente e restaurar/verificar os arquivos
antes do build. Os templates derivados são materializados no pacote final;
a tabela v8 não foi reduzida nem convertida em uma nova receita. A meta
integral da auditoria permanece ativa.
