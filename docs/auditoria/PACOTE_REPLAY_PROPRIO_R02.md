# Replay relocável do perfil próprio de cinco fontes

Esta etapa integra o [perfil de recuperação, cache e fila de CPU](FILA_CPU_VAZIA_R10.md)
à entrada de reconstrução. O pacote v8 anterior conserva seu `replay.py`
histórico; ele não conhece a nova opção de perfil. `native_owned_bundle.py`
prepara uma entrada separada, com o driver atualizado e o carregador do
perfil congelados dentro do próprio pacote.

## Conteúdo e execução

`pack --packet V8 --update PERFIL/owned-update.json --output PACOTE` valida
a receita e o perfil antes de copiar. O resultado contém `packet/`,
`update/`, `tools/native_packet_sdk.py`, `tools/native_owned_update.py` e
`rebuild.py`. O manifesto cobre **1.680 arquivos** por SHA-256. Os cinco
payloads próprios e seus cinco snapshots de referência pertencem ao
inventário; o pacote-base permanece byte a byte intacto.

O launcher usa somente os dois módulos locais de `tools/`, verificando
também seus caminhos efetivos de importação. Remove `PYTHONPATH` e
`PYTHONHOME` do ambiente do subprocesso. O build executa com diretório de
trabalho fora do repositório. O Python usado para configuração ainda é um
runtime explicitamente fornecido em `build/qemu/windows/python/`; não se
declara que nenhum caminho do workspace foi lido pelo interpretador.

O pacote foi copiado para um novo diretório com espaços. Original e cópia
passaram em `verify` com o mesmo SHA-256 do manifesto:
`48f24b3e51931e896711856d44ca200c7778ade762add53004014fc52cdf3220`.

O build recebe SDK de compilação, Python de geração, fontes/SDK/Python de
configuração e área de configuração explicitamente. Esses componentes
não estão incluídos no pacote. A receita v8 continua conferindo suas
identidades e as dependências reais. O diretório de configuração precisa
continuar sem espaços, embora pacote e saída nativa tenham espaços.

```text
python native_owned_bundle.py pack --packet V8 --update PERFIL/owned-update.json --output PACOTE
python PACOTE/rebuild.py verify
python PACOTE/rebuild.py build --sdk-root SDK --output SAIDA --jobs 2 --generator-python PYTHON_GERACAO --configuration-source-root FONTES_CONFIG --configuration-sdk-root SDK_CONFIG --configuration-python PYTHON_CONFIG --configuration-work-root CONFIG_SEM_ESPACOS
```

Destinos dentro do pacote são recusados. O launcher não escreve bytecode
local, verifica novamente o inventário ao terminar e grava o recibo de
execução ao lado da saída. O recibo registra o hash do manifesto, comando,
cwd, retorno e hash do relatório. O pacote aceito não recebe logs ou
arquivos gerados durante o build.

## Controles antes de compilar

Passaram dez recusas: carregador alterado, payload alterado, arquivo extra,
schema alterado com hash do manifesto recalculado, jobs zero, jobs três,
Python com `-O`, destino existente, saída dentro do pacote e área de
configuração dentro dele. O destino existente conserva seu sentinela.
Os testes conferem a mensagem correspondente e a ausência de recibo de
subprocesso para as recusas anteriores à execução. Não invocam o compilador.

As cópias diagnósticas usam hardlinks somente para arquivos que não serão
alterados; os alvos de mutação são copiados com `copy2` antes da escrita.
O inventário do pacote aceito foi conferido novamente ao final. A primeira
série permaneceu preservada; a série final corrigiu um texto esperado do
runner para a mensagem de recusa de `-O`, sem mudar essa recusa no produto.

## Reconstrução e identidade

A reconstrução completa do perfil v2 passou com dois workers: **722
compilações distintas**, 2.161 dependências e 2.322 arquivos materializados
e gerados vinculados por hash. O destino era novo e não houve reutilização
de objetos nativos anteriores. A configuração confirmou seis headers,
2.090 descritores e 287 comandos; a geração confirmou 632 saídas diretas
e 1.427 grafos de decodificadores.

O pacote permaneceu intacto após configuração, geração, compilação e link.
Nenhuma das 2.161 dependências efetivas do compilador ficou dentro da
árvore original `C:/SourceCode/LasecSimul`; os fontes e headers usados
pertencem à árvore materializada e ao SDK declarado. Isso não equivale
a auditoria de todos os syscalls ou dos acessos do interpretador.
O verificador confirmou os cinco payloads exatos e preservação dos 203
exports e sua ordem, dos 22 imports e do recurso Windows. A DLL candidata
tem SHA-256
`07754d767720afd56cf81ddcfe74a6548dcb53fa56da8d7720051462ceb71fc7`.

Passaram **147 processos** com a DLL reconstruída: 20 clientes, 12
Scheduler, 48 Arduino SAM e 67 HAL F411. O replay usa executáveis Core
existentes, sem recompilar o aplicativo completo. Os logs conservaram os
bytes esperados, com as duas normalizações restritas já documentadas:
cache de 64 MiB no fechamento e contador diagnóstico de tentativas do
cliente idle. Os logs de referência e os inputs foram novamente conferidos
por hash; o driver histórico usa seu snapshot exato, sem ser executado.

SHA-256 da identidade de composição em `build-recipe.json`:
`4c90b23935e34606a9815f7772940d56ffc7de0c52d40fdffb068ee584a528e0`.

O driver agora usa a identidade da composição de receita-base e perfil
também no `prebuild.json`, conservando o hash-base em campo separado. O
modo `generate` registra explicitamente a identidade do perfil e do driver;
esses campos já constavam do relatório de build. O verificador de build
aceita um carregador relocável somente quando seus bytes coincidem com o
carregador de referência, sem dispensar os hashes de manifesto e payloads.

## Evidência publicada

O [manifesto](execucao/r02-replay-perfil-v2/manifesto.json) e o
[arquivo textual](execucao/r02-replay-perfil-v2/evidencia-texto.zip)
conservam **203 entradas**, incluindo catálogo do pacote, ferramentas,
perfil e seus fontes próprios, relatórios de build/configuração/geração,
recibos de execução, controles e logs do corpus. Os 1.680 arquivos do
pacote não são publicados como payloads: seus hashes ficam no catálogo.
Também ficam privados binários, SDK, stdout de compilação e logs do PC.

SHA-256 do ZIP:
`b7900e41205582dace5a04c8187ac3a3324cd1c3f93e338aee72a603d41b2cc8`.

A candidata não substituiu a DLL instalada. Não houve nova medição de
throughput ou repetição da matriz de injeção de falhas nesta etapa; a
recuperação e o guarda usam os mesmos cinco payloads aprovados anteriormente.

## Limites

O pacote completo continua privado porque inclui os templates de fontes
de terceiros da receita v8. A evidência pública deve conservar somente
metadados, hashes, fontes próprios e logs funcionais. O trabalho não é
aprovação de redistribuição, revisão jurídica ou reconstrução independente
do SDK. Os SDKs, fontes de configuração e runtimes precisam estar disponíveis.

O objetivo desta etapa é fechar a execução relocável e a reconstrução do
perfil v2, não declarar concluído o R02. Permanecem abertos checkout/CI
independentes, fontes/notices/licenças/distribuição, lifecycle nativo,
fidelidade e sete plataformas, IRQ100k em tempo real, velocidades globais
1,00x–3,00x/Livre e soak integrado prolongado. A meta integral permanece ativa.

Evolução posterior: o [preflight do perfil de admissão](PERFIL_ADMISSAO_PREFLIGHT_R02.md) incorpora os fontes novos e a definição de exports. Seu rebuild completo e replay funcional ainda aguardam aceite.

Aceite posterior: a [reconstrução completa do perfil de admissão](PERFIL_ADMISSAO_REBUILD_R02.md) passou em 722 unidades e no replay funcional. Isso fecha o perfil próprio da capacidade, mantendo os gates de SDK independente/CI/licenças e integração contínua abertos.
