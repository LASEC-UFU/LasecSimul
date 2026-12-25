# Atualização dos fontes próprios na reconstrução ARM

Atualização posterior: o [guarda da fila de trabalho vazia](FILA_CPU_VAZIA_R10.md)
acrescenta um perfil v2 fechado de cinco fontes. O perfil v1 de quatro
fontes e os resultados de reconstrução completa descritos abaixo
permanecem distintos e preservados.

O [pacote reconstruível anterior](BUILD_FONTES_RECONSTRUIDOS_R02.md)
conserva uma fotografia anterior à recuperação de falhas parciais de dois
cores. Usá-lo sem atualização também restauraria o orçamento antigo de
cache. Esta entrega integra as duas mudanças ao caminho de reconstrução
completa, sem modificar a receita v8 aceita.

## Composição explícita

`native_owned_update.py` prepara o perfil fechado
`arm-service-recovery-cache64-v1`. Ele aceita somente quatro fontes
próprios: `arm_core.c`, `arm_runtime.c`, `arm_service.h` e
`arm_service.inc`. A referência é o provedor de recuperação de dois cores
`6a62e74826a91982ee28427a20e1181d2f0ac53e720be6ca20aec93bf6217aeb`.
Os quatro snapshots têm hashes fixos no validador; a preparação verifica
o relatório nativo e exige que o resultado coincida com os fontes atuais.

O core e o header conservam os bytes da referência. O runtime e o include
de serviço recebem a alteração exata de `tcg,thread=single` para
`tcg,thread=single,tb-size=64`, com normalização de CRLF para LF. Não é uma
interface para substituir fontes arbitrários. O carregador verifica os
bytes anteriores contra os templates v8 e os bytes novos contra essa
transformação restrita da referência aprovada.

O perfil registra a receita-base, os snapshots e os payloads por SHA-256.
`native_packet_sdk.py build --owned-update PERFIL/owned-update.json`
aplica os quatro arquivos antes da configuração, geração e conferência
de dependências. O pacote-base continua intacto. `build-recipe.json`
identifica a combinação de receita-base e perfil; o relatório final usa
seu hash como identidade da reconstrução. O hash-base permanece separado.

O driver verifica novamente seus próprios bytes e os dez inputs do
perfil ao encerrar. Compilação e geração continuam submetidas às guardas
anteriores: pacote e SDK verificados, Python de geração fixado, fechamento
das dependências e até dois workers.

## Controles e configuração

Passaram dez corrupções: versão, tipo, receita-base, arquivo ausente,
arquivo extra, hash anterior, hash posterior, fuga de diretório, código
extra com hash recalculado e orçamento de 128 MiB com hash recalculado.
O perfil também preservou identidade e payloads após relocação para um
diretório com espaços. Esses controles não invocam o compilador.

A configuração nova confirmou seis headers, 2.090 descritores de
compilação e 287 comandos de geração. A geração confirmou 632 saídas
diretas e 1.427 grafos de decodificadores. A conferência fechou 2.161
dependências para as 722 unidades nativas.

Dois pré-flights foram recusados antes de criar uma saída de build:
runtime de geração diferente do Python 3.12.5 fixado e diretório de
configuração com espaços. Os argumentos foram corrigidos; a campanha usa
diretório de configuração sem espaços, mantendo espaços no pacote,
perfil e destino nativo. Não houve remoção dessas verificações.

## Escopo da validação

`verify_native_owned_build.py` confere a reconstrução completa, os quatro
fontes aplicados, as identidades da receita e do driver, exports, imports
e recursos. `test_arm_cache_candidate.py` compara o resultado com o corpus
congelado, os traces MMIO/RAM, clientes de serviço e janelas IRQ100k.

O corpus antigo identifica o driver anterior por hash. A opção explícita
`--historical-driver` exige seu snapshot com o hash exato, exclusivamente
para essa entrada histórica de fonte; ele não é executado. Não se ignora
nenhuma divergência de cliente, firmware, descritor, log ou outro input.
As normalizações continuam limitadas ao tamanho esperado do cache no
registro de fechamento e ao contador diagnóstico de tentativas do cliente
idle já documentado.

A primeira consulta do objeto de recurso assumia que a referência
incremental listava todos os comandos de compilação. Ela lista apenas as
duas unidades recompiladas. O verificador foi corrigido para localizar o
objeto pelo hash no inventário completo protegido da referência, exigindo
uma única correspondência. O resultado parcial foi preservado; a
verificação corrigida passou sem repetir a reconstrução.

Foram executadas 722 compilações distintas em área nova, sem reutilização
de objetos nativos. Os 2.322 arquivos materializados e gerados ficaram
vinculados por hash no relatório. Coincidiram os 203 exports e sua ordem,
os 22 imports, os metadados de recurso e os bytes do objeto de recurso.

SHA-256 da DLL candidata:
`6fdd148776a97467ee8dc0d8a6c71ff0a091f5d34f029dd445b96aecbfdd9e16`.
Identidade da composição, SHA-256 de `build-recipe.json`:
`dc91ee88c43fab65462ee7df9d369956811686cae56cef17a5bcfe628e8be789`.

Passaram os 147 processos do corpus: 20 clientes, 12 Scheduler, 48 Arduino
SAM e 67 HAL F411. Os clientes existentes foram reutilizados; não houve
recompilação completa do Core. Quatro traces de IRQ100k mantiveram os
mesmos acessos MMIO e estados de RAM. Passaram sete controles de corrupção
de trace e quatro recusas de firmware incorreto. Os 12 processos
comparativos GCC/MSVC de serviço também passaram nos modos normal,
fronteira e exceção.

Em 56 janelas IRQ100k, a mediana das razões pareadas foi **0,994503** no
exclusivo e **0,985060** no serviço: quedas observadas de **0,55%** e
**1,49%**. A candidata foi mais rápida em somente 6/14 e 3/14 pares,
respectivamente. As medianas absolutas da candidata ficaram em
**0,292439x** e **0,291075x**, abaixo do tempo real. Os dois blocos de cada
caminho também tiveram medianas menores que a referência. A comparação
envolve reconstrução completa mais perfil próprio; não isola causalmente
o tamanho do cache nem explica o resultado histórico de 1,71x. Não se
declara correção de desempenho ou ausência de regressão.

O compromisso privado dos processos caiu de aproximadamente
1.048–1.049 MiB para 86–88 MiB. Os dados brutos de recursos permanecem
privados; a publicação contém somente as seis comparações agregadas.
O provedor instalado não foi substituído pela candidata.

## Evidência publicada

O [manifesto](execucao/r02-fontes-recuperacao-cache64/manifesto.json) e o
[arquivo textual](execucao/r02-fontes-recuperacao-cache64/evidencia-texto.zip)
publicam **258 entradas**, incluindo os quatro fontes próprios anteriores
e posteriores, ferramentas, relatórios, metadados de configuração/geração
e logs funcionais. Os 12 registros brutos de recursos foram removidos dos
logs publicados, conservando recibos dos hashes originais e filtrados.
Não são publicados corpos de terceiros, SDK, binários, stdout de
compilação nem logs do PC.

SHA-256 do ZIP:
`e4024421446013cadaa7242b2e5424c0706bb08c7eab08c192f5b277e0a6eaad`.

## Limites

O perfil não modifica Xtensa, grants, timestamps ou os fatores de
velocidade. As medidas de memória comparam compromisso privado do
processo, não memória física ocupada nem a causa dos travamentos do PC.
Esta campanha não repete a matriz de injeção de falhas parciais: incorpora
os mesmos fontes aprovados dessa correção e executa regressões funcionais.

Permanecem abertos o reinício/unload nativo, a reconstrução independente
sem áreas privadas, SDK/fontes/notices/licenças/CI/distribuição, IRQ100k em
tempo real, soak integrado prolongado, fidelidade e as sete plataformas.
A velocidade global de 1,00x a 3,00x e Livre continua exigindo os mesmos
dados, ordem e timestamps virtuais em FPGA, CLP, gráficos e áudio. Esta
entrega não encerra a auditoria integral.
