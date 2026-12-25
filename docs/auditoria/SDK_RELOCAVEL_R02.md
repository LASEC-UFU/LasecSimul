# SDK relocado para reconstrução nativa

Continuação posterior: o [SDK por pacotes MSYS2](SDK_PACOTES_R02.md)
reproduz os mesmos 442 arquivos a partir de 19 archives de pacote fixados,
dispensando a instalação local durante a restauração. Isso ainda não
encerra fontes correspondentes, notices/licenças, SDK de configure ou CI.

Continuação posterior: o [perfil ARM derivado do mapa de link](PERFIL_LINK_ARM_R02.md)
recompilou 722 das 916 unidades, preservando todos os fontes e requisitos
de SDK deste ensaio. Passaram os 147 processos funcionais e os controles
de integridade do perfil. Essa redução é específica da DLL congelada e
não fecha os gates de distribuição, geradores e CI descritos abaixo.

Continuação de [R02](RECONSTRUCAO_NATIVA_R02.md) e do
[recurso próprio](RECURSO_PROVEDOR_R02.md). O objetivo desta campanha é
remover o vínculo do build nativo com o endereço absoluto do SDK instalado.
A meta integral da auditoria continua ativa; este trabalho não fecha R02.

## Entradas e contrato

A referência é o provedor ARM
`b60dbb5ca5c37beb17d131d1ecf9fb4d6c804d19c93225d96002c7a6040743fe`,
da [comparação de relógios](COMPARACAO_RELOGIOS_R04.md). Seu pacote conserva
2.099 arquivos e 916 receitas de unidades nativas. As identidades do
provedor, objetos, fontes, dependências e requisitos anteriores são
conferidas antes da preparação. O pacote e o SDK aceitos não são editados.

Os 421 requisitos externos anteriores ficam sob o UCRT64 local. O novo
preparador inclui executáveis auxiliares do GCC, plugin LTO e DLLs importadas
por esses executáveis, resolvendo recursivamente as que pertencem ao SDK.
São 442 arquivos, cerca de 129 MiB, no conjunto materializado desta campanha.
Isso é um subconjunto vinculado ao perfil congelado, não o provisionamento
completo de todas as funcionalidades do SDK.

`native_packet_sdk.py prepare` gera uma receita v2 com caminhos `@@SDK@@`
e identidades relativas à raiz do SDK. Quatro templates contêm substituições
de prefixo do SDK; não se troca o código dos tradutores. As receitas recebem
o parâmetro explícito de sysroot, e o recurso Windows recebe a configuração
de preprocessor descrita abaixo. `clone-sdk` copia os requisitos usando
`copy2`, confere os hashes e registra a raiz de origem e a nova raiz.
Os diretórios novos da fonte, SDK e build contêm espaços no ensaio.

O replay valida os templates, suas identidades e os requisitos do SDK antes
de criar a saída. Caminhos declarados não podem escapar de suas raízes.
O ambiente remove CPATH, LIBRARY_PATH, COMPILER_PATH, GCC_EXEC_PREFIX e
variantes equivalentes; o PATH do build contém a cópia do SDK e diretórios
do Windows. Os caminhos informados pelo driver para cc1, collect2, as, ld,
lto-wrapper e lto1 precisam resolver para os auxiliares declarados na cópia.

As varreduras de includes são confrontadas com os arquivos permitidos.
O mapa do linker é conferido após o link, e as identidades são repetidas
antes de aprovar o relatório. Nenhum objeto nativo anterior é entrada do
novo build. O limite de jobs é dois e o replay recusa Python `-O` antes
de criar a saída. O Windows continua sendo requisito de execução.

## Dependência oculta encontrada

A primeira tentativa do preparador falhou ao consultar `SystemRoot` em
um dicionário copiado do ambiente. No Windows, as chaves estavam normalizadas
para maiúsculas. A consulta passou a usar `os.environ`, que conserva o
comportamento de consulta por nome do ambiente Windows. Não criou pacote
nem executou compilador nessa tentativa.

A primeira varredura com o SDK copiado recusou includes de libc, como
stddef/stdarg/stdint e sys/types. A hipótese inicial de atalhos internos
ausentes foi investigada e não se confirmou: não foram observadas junctions
nos diretórios examinados. Os logs verbosos mostraram a dependência real:
o GCC MSYS2 instalado infere o sysroot a partir do nome/layout UCRT64 e,
após renomear a raiz, passou a procurar `/ucrt64/include`.

O teste de preprocessamento passou com `--sysroot=<cópia-do-sdk>`. O
parâmetro foi incorporado explicitamente em dependências, compilação,
link e argumentos do preprocessor do recurso. Não são criados atalhos
de diretório para disfarçar a dependência de localização. A tentativa
falha e a atualização do diagnóstico são preservadas separadamente.

O `windres` também falhou no teste isolado com o caminho completo do
preprocessor contendo espaços, tanto com aspas manuais quanto sem elas.
O caso aprovado usa `--preprocessor=cc.exe` e o PATH restrito, cuja resolução
de `cc.exe` é conferida contra o binário vinculado da cópia. O argumento
`--preprocessor-arg=--sysroot=<sdk>` é passado sem inserir aspas manuais no
valor. Há um preflight do recurso em saída distinta antes da compilação
integral; o recurso da receita é recompilado novamente entre as 916 unidades.
O [manual GNU do windres](https://sourceware.org/binutils/docs/binutils/windres.html)
descreve as opções usadas; os logs locais comprovam as combinações ensaiadas.

## Controles e campanha

Passaram oito controles negativos e onze observações no total:

- Python otimizado, jobs zero e jobs três recusados antes de criar saída;
- alteração de um header em cópia privada do SDK, mantendo os demais inputs;
- escape de diretório declarado para requisito do SDK e para template;
- alteração do template próprio do recurso Windows;
- SDK incompleto, sem recorrer silenciosamente ao SDK instalado.

A verificação positiva foi repetida após os controles, com hashes originais
preservados. A primeira versão do relatório contava sete controles, embora
as oito recusas tivessem passado; o contador passou a ser derivado dos
resultados e a campanha de controles foi repetida. Não se afirma que
compiladores nativos foram executados por esses controles de identidade.

A varredura do build corrigido conferiu 916 unidades e 2.462 dependências.
A compilação integral passou nas 916 unidades, sem objetos nativos antigos,
com fontes e SDK relocados. A DLL produzida tem SHA256
`4a0145c5dbb9ad3f5e1fd91443761692a4e49008cabe38a52d50f096b619997e`.
Não se exige identidade byte a byte da DLL após mudar caminhos/metadados.
A campanha funcional também passou, no escopo descrito abaixo.

A campanha repetiu 20 clientes GCC/MSVC, 12 ensaios Scheduler, 48 Arduino
SAM e 67 HAL F411 usando os executáveis aceitos vinculados por hash.
Os 147 processos passaram: 143 traces brutos foram idênticos e quatro
compararam separadamente o contador diagnóstico explicado abaixo, com
todos os demais bytes iguais. Essa repetição não recompila esses clientes
ou o aplicativo Core inteiro. Compara ainda os 203 nomes/ordinais exportados,
o VERSIONINFO lido como dados e a identidade do objeto de recurso próprio.
Essas verificações de metadados passaram; os 22 imports também são iguais.
Os 16 processos adicionais da testemunha diagnóstica são registrados
separadamente dos 147 processos do corpus.

### Contador diagnóstico do cliente de idle

A primeira comparação bruta parou no quinto cliente: a execução terminou
com sucesso, mas o total de `CHECK`s era 271 em vez de 257. Os demais bytes
do log eram iguais. O fonte próprio do cliente incrementa esse total também
nas tentativas de `run_to` e no fechamento retomável com espera entre polls;
ele não é uma contagem fixa de operações guest.

Dezesseis execuções exploratórias pareadas dos mesmos executáveis e DLLs
confirmaram a variação em cada provedor. A referência registrou 253–267
checks, e a candidata 255–269 nessa observação, sem mudar os demais campos.
Esses intervalos não são limites de aceite nem benchmark de desempenho.
O relatório recusado e os logs brutos permanecem preservados.

O verificador passou a exigir byte a byte os demais dados e a registrar
separadamente somente esse campo, nos quatro casos do executável
`idle-client.exe`. Não normaliza timestamps, ciclos, instruções, dados de
registradores, I/O, IRQ, ABI ou cleanup. A cada campanha produz outras
16 observações pareadas, exige a variação observada nos dois provedores
e preserva os valores originais. O número de traces brutos idênticos é
registrado separadamente da equivalência dos dados observáveis.

Oito corrupções de trace (guest, MMIO, SysTick, snapshot, handle, ABI, idle
e mensagem de cleanup) foram rejeitadas pela regra nova. O status de cada
processo e os asserts do cliente compilado continuam obrigatórios. Esses
controles da comparação são distintos dos oito controles de identidade
do pacote/SDK. O resto do corpus mantém comparação bruta integral.

## Repetição e limites

```text
python native_packet_sdk.py prepare --packet <pacote-v1> --native <relatorio-nativo> --sdk-root <sdk-original> --output <pacote-v2>
python <pacote-v2>/replay.py clone-sdk --packet <pacote-v2> --sdk-root <sdk-original> --output <sdk-copiado>
python <pacote-v2>/replay.py build --packet <pacote-v2> --sdk-root <sdk-copiado> --output <build-novo> --jobs 2
python test_native_packet_sdk.py --packet <pacote-v2> --sdk-root <sdk-copiado> --output <controles>
python test_native_sdk_equivalence.py --native <build-novo>/report.json --parent-native <relatorio-nativo> --core-baseline <relatorio-core-aceito> --baseline-archive <evidencia-r04-clock-compare.zip> --sdk-root <sdk-copiado> --output <equivalencia>
python collect_native_sdk.py --root <campanha> --history <tentativa-anterior> --output <evidencia-textual>
```

Os entry points próprios ficam em `engine/integration/qemu-static`. Cada
output é novo. As compilações e os ensaios funcionais são sequenciais.
O SDK copiado e os corpos do pacote nativo continuam privados, fora do Git;
as evidências publicáveis são textuais e não incluem logs privados do PC.

[Manifesto e evidência textual](execucao/r02-sdk-relocavel/manifesto.json)
preservam comandos, relatórios, diagnósticos, fontes próprios e hashes;
os corpos nativos/SDK e seus binários continuam fora desse pacote público.

A declaração de includes e entradas de link não é interceptação de todas
as chamadas de sistema. O SDK original continua instalado durante o ensaio;
o isolamento demonstrado deve ser lido com o PATH, os auxiliares, o fechamento
do compilador/linker e as identidades explicitamente verificados. Isso não
substitui CI em máquina limpa. DLLs de sistema Windows são declaradas como
requisitos do host, sem reempacotá-las como fontes próprias.

Ainda faltam geradores de snapshots/configurações regeneráveis, provisionamento
versionado e fontes/notices correspondentes do SDK, disponibilização aprovada
do pacote em checkout/distribuição e CI limpa. Não há revisão integral de
licenças nem decremento de uma contagem de bibliotecas a reescrever.
Esta campanha não muda clocks/grants ou apresenta ganho de throughput;
IRQ100k/1,71x, lifecycle global, fidelidade/placas/corpus das sete plataformas,
soak/RSS e velocidades globais FPGA/CLP/gráficos/áudio continuam abertos.
