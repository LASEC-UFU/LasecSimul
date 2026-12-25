# Configuração por fontes integrada ao replay ARM

Continuação: a [receita v8](METADADOS_GERADOS_R02.md) retira as quatro
entradas de metadados restantes e confere os outputs novos da configuração.
Os números abaixo registram a campanha v7, preservada como referência.

A receita v7 integra a [configuração por fontes](CONFIGURACAO_POR_FONTES_R02.md)
à reconstrução do perfil ARM congelado. Os seis headers de configuração
ficam ausentes da tabela de entradas e do pacote físico; reintroduzi-los
recusa o pacote antes do build. A configuração é executada novamente,
offline, em uma área nova, e seus bytes precisam coincidir com os hashes
históricos antes da materialização no diretório de compilação.

São 638 saídas diretas: seis headers de configuração e as 632 saídas de
QAPI/trace, tabelas e decodificadores da [receita v6](REPLAY_DECODIFICADORES_R02.md).
Os 43 intermediários de trace continuam sendo gerados. A tabela passa de
1.651 para 1.645 templates. Restam quatro entradas congeladas de
`out-module`: `compile_commands.json`, `build.ninja`, `block.syms` e
`qemu.syms`. São metadados usados pelo replay/proveniência; não são
dependências C/C++ do compilador. Esse total não conta bibliotecas ou
pendências da auditoria inteira.

## Entradas e execução

O certificado de configuração publicado, o perfil, a receita v6 pai e
os instrumentos próprios são vinculados por hash. O perfil continua
referenciando a receita pai, não uma nova configuração implícita. A árvore
QEMU fornecida precisa coincidir com o inventário completo certificado,
incluindo os 1.515 templates de fontes selecionados. O replay não procura
os fontes ou logs de configuração nos caminhos `origin` históricos.

O build recebe explicitamente a árvore de configuração, o SDK completo de
configuração, o Python externo e a área de trabalho nova. O SDK reduzido
de compilação continua sendo um requisito separado. Os binários de
Bash/Ninja/Python e as 442 entradas do SDK já vinculadas são conferidos;
a closure completa dos outros instrumentos, bibliotecas e subprocessos
ainda não está demonstrada.

O `configure` upstream recusa caminhos de trabalho com espaços. Por isso,
a área de configuração é explícita e precisa estar ausente e sem espaços;
o diretório final do replay e o pacote podem conter espaços. Não são
renomeados diretórios antigos nem reutilizados outputs do configure.

O driver carrega seus módulos próprios diretamente dos bytes verificados,
sem importar caches `.pyc` do pacote. A configuração deve reproduzir os
seis headers e os 2.090 descritores completos do Meson. Os nomes de saída
e caminhos de relocalização são normalizados; flags, macros e ordem de
includes são preservados. Somente depois disso os seis headers são
materializados, com tokens de caminho ajustados para o build nativo.

O modo `generate` v7 também executa probes C/C++ durante o configure. Seu
relatório registra `compilerInvoked=true`, com nenhum objeto do provedor
construído. Isso é diferente das receitas anteriores, que geravam apenas
QAPI/trace/decoders sem chamar GCC nesse modo.

## Verificação da campanha

Passaram 22 controles de configuração, integridade, parâmetros e conteúdo:
pacote relocado verificado com caches inválidos, recusas de `-O`/jobs,
parâmetro ausente/área incompatível, perfil/evidência/pai/instrumento
alterados, header físico reintroduzido, inventário de fontes e Python
incorretos, seis alterações de conteúdo recusadas e verificação positiva
dos headers derivados. As ferramentas independentes também recusaram `-O`.
O pacote original permaneceu intacto, incluindo seu conjunto de arquivos.

A reconstrução completa regenerou os seis headers e as outras 632 saídas,
compilou as 722 unidades sem reutilizar objetos e ligou a DLL candidata
de SHA-256 `653182b620702411d7427c0995dac77fcb650952d539b86a7982464a9bcc9908`.
Preservou o grafo de comandos e as 2.161 dependências do perfil. Dos 2.099
templates originais, 2.091 conservaram os bytes históricos e os oito
decodificadores corresponderam aos hashes canônicos certificados. Os seis
headers de configuração pertencem ao conjunto historicamente idêntico.

Passou o corpus congelado de 147 processos: 20 clientes, 12 Scheduler,
48 Arduino e 67 HAL. Os traces brutos coincidiram em 144 processos; os
três restantes diferiram somente no contador diagnóstico de polling idle
já coberto pelo normalizador. Passaram as 16 observações adicionais dos
quatro cenários diagnósticos e os oito controles negativos do normalizador.
Foram preservados 203 exports, imports e o objeto de recurso. Os clientes
Core não foram recompilados e a DLL não foi promovida aos marcadores atuais.

O host atualizado verificou os pacotes históricos v4, v5 e v6. Esses checks
confirmam compatibilidade de leitura, sem reconstruir essas composições.
Os controles de geração anteriores permanecem como evidência histórica,
sem serem apresentados como novas execuções nesta campanha.

A [evidência textual](execucao/r02-replay-configurado/manifesto.json) contém
1.323 entradas, incluindo os certificados de configuração e decodificadores.
O SHA-256 do ZIP é
`ab002526e4f2869a73bfacc9863d95c2a2caa7509602691fb7e2b7e0d038c132`.
Contém instrumentos próprios, metadados, hashes e logs selecionados; não
contém corpos SDK/terceiros, stdout de probes do compilador, binários ou
logs privados do PC. As versões intermediárias dos instrumentos foram
preservadas, incluindo a correção da indicação de probes no modo generate.

A geração por fontes acrescenta custo de cópia, inventário e configuração
ao build e exige a árvore completa e o SDK de configuração. Isso não é
ganho de desempenho de execução. A etapa substitui as seis entradas prontas
por uma sequência verificável, ainda dependente do provisionamento explícito
dessas entradas externas.

Não há ganho de desempenho medido ou promoção automática do provedor atual.
Provisionamento/fontes/notices/licenças/CI, metadados restantes, variantes,
hardware, lifecycle, precisão, desempenho e velocidades globais continuam
abertos. A meta integral permanece ativa.
