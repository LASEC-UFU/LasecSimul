# R02: recurso Windows próprio do provedor CPU

O provedor ARM experimental ainda carregava o recurso do executável QEMU:
tipo de arquivo aplicação, produto QEMU, versão 9.2.2 e ícone NSIS. A leitura
foi feita pelas APIs de versão/recursos do Windows, mapeando a DLL como dados,
sem executar seu DllMain. Esta campanha substitui somente esse recurso por
uma definição textual própria e verifica sua reconstrução. A campanha
delimitada passou em 24/12/2026; R02 e a auditoria completa continuam abertos.

## O que muda

O fonte [provider_version.rc](../../engine/cpu/platform/windows/provider_version.rc)
declara um módulo DLL experimental LasecSimul LQEMU, versão de produto
0.1.0-experimental, idioma inglês/Unicode e comentário que explicita a
presença de componentes QEMU e seus fontes/notices correspondentes.
Não contém ícone ou outro asset binário. A versão 0.1.0 identifica o módulo
LQEMU, em coerência com o Core; não muda a versão 9.2.2 do QEMU retido.

O preparador gera uma receita privada a partir do pacote aceito de SHA de
provedor `e1c2c17c2ea091f483b3ca191d131f3971bdbb3f06f743360c8913e637ec3848`.
Preserva exatamente as outras 915 unidades, a ordem dos objetos/arquivos,
os fontes/configurações congelados e os notices presentes. Troca a unidade
de recurso e retira do novo pacote `version.rc` e `pc-bios/qemu-nsis.ico` do
executável QEMU. Acrescenta o RC próprio: são 2.099 arquivos de fonte/apoio
na receita. O pacote e a DLL anteriores permanecem intactos.

O recurso deixa de depender de `config-host.h` para obter a identidade do
aplicativo upstream. Esse cabeçalho continua onde necessário para as unidades
CPU/QEMU; não se afirma que seus geradores foram eliminados ou regenerados.
O cabeçalho Winver e seus includes do SDK são inventariados por uma varredura
real do pré-processador e vinculados por hash. As dependências instaladas
continuam externas e sujeitas aos gates de provisionamento/distribuição.

O replay preparado usa dois jobs por padrão e recusa valores acima de dois.
O replay herdado não continha a guarda de `-O` acrescentada depois ao
helper publicado. A nova receita inclui essa recusa explícita na entrada,
além de limite de jobs que não depende de assert. Os verificadores de
identidade, dependências, compilação e link são preservados.
Isso não modifica a receita histórica nem reduz silenciosamente
as unidades recompiladas. A campanha usa diretórios novos com espaços no
caminho e exige recompilar todas as 916 unidades, sem objetos nativos antigos.

## Recurso, interface e execução são gates separados

O inspetor usa `GetFileVersionInfoW`, `VerQueryValueW` e enumeração de tipos
com `LOAD_LIBRARY_AS_DATAFILE | LOAD_LIBRARY_AS_IMAGE_RESOURCE`. Confere tipo
DLL, prerelease, versão, tradução e strings, e ausência dos tipos ICON/GROUP_ICON.
Também confere a leitura de uma cópia com nome/caminho Unicode. Não carrega o
provedor como código para obter apenas seus metadados.

Referência: [Microsoft, VERSIONINFO resource](https://learn.microsoft.com/en-us/windows/win32/menurc/versioninfo-resource).

O RC é compilado por GNU windres e por RC/CVTRES do SDK MSVC. A segunda
variante liga o recurso MSVC usando o mesmo conjunto de objetos/arquivos
nativos do build GCC novo. São 915 unidades de compilação não relacionadas
ao recurso; nem todos os membros dos arquivos precisam entrar no link.
Isso testa interoperabilidade do recurso COFF e sua leitura pelo Windows;
**não** é uma reconstrução MSVC do tradutor/provedor nativo completo.

Os nomes exportados e sua ordem precisam coincidir com a referência. Os
clientes nativos GCC/MSVC existentes exercitam as duas variantes de recurso,
incluindo os modos de clock e contratos de sessão/debug/IRQ. O corpus real
SAM/Arduino também usa ambas, com GPIO/ADC, WFI/IRQ37 e comparação de todos
os traces/estados à DLL aceita. Esses testes não substituem a aceitação de
outros backends ou o benchmark sustentado da composição final.

Controles negativos verificam recusa de jobs=3, Python `-O`, fonte alterado
sem identidade nova e include fora do pacote/SDK declarado. As duas provas
de recurso usam receitas mínimas de uma unidade para exercitar o mesmo
preflight, sem repetir 915 scans sem relação com o controle. Não podem criar
objetos nativos nem chegar ao prebuild. Não são builds positivos de uma unidade.

## Resultado aceito nesta campanha

| Verificação | Resultado |
|---|---|
| Reconstrução GCC em diretório novo | 916 unidades, nenhum objeto nativo antigo reutilizado |
| Receita preparada | 2.099 arquivos de fonte/apoio; 915 receitas de unidades não relacionadas ao recurso idênticas |
| Fechamento observado pelo compilador | 2.462 dependências, dentro do pacote/SDK declarado |
| Recurso GNU em caminhos diferentes | objeto COFF byte a byte igual entre preview e build completo |
| Metadados GNU e MSVC RC/CVTRES | DLL prerelease, versão 0.1.0, strings esperadas, tradução 0409/1200, somente tipo VERSIONINFO |
| Cópia com caminho Unicode | leitura pelo Windows passou |
| Exports | 203 nomes na mesma ordem da referência atual `e1c2…` |
| Clientes GCC/MSVC nas duas variantes | 40 casos passaram; legacy/rational e cinco modos de contrato |
| Core real com Arduino, ADC/GPIO e IRQ37 | 16 casos/32 épocas passaram, traces e estados iguais aos aceitos |
| Fatores e controles do corpus | 3x/Livre, exclusive/service, idle desabilitado/habilitado; origem zero |
| Controles negativos | jobs=3, Python `-O`, fonte sem nova identidade e include fora da closure recusados |

A candidata GCC tem SHA256
`b21eebccdb61efb5979e1cdd99c88d5b89c5a5c5608affff160bb4c875521ac1`.
A referência `e1c2…`, seus pacotes e os firmwares/clientes aceitos mantiveram
os hashes. Os 199 exports da campanha histórica `f01d…` no documento R02
anterior pertencem àquela baseline; não são a referência deste ensaio.

O [manifesto](execucao/r02-provider-resource/manifesto.json) vincula
[1.939 entradas textuais](execucao/r02-provider-resource/evidencia-texto.zip):
receitas, preflight, relatórios, comandos, logs e fontes próprios. Não há
DLLs, objetos, fontes SDK, imagens ou logs privados de saúde do PC. Os
fontes próprios novos coincidem com o commit; o helper já existente conserva
os bytes usados, permitindo apenas comparar CRLF/LF com o índice existente.
Foram 66 comandos de teste; quatro terminaram em recusa esperada. Não houve
recompilação do Core ou firmware durante essas comparações funcionais.

## Como repetir

Antes do replay, o diretório `bin` do SDK registrado em `recipe.link[0]`
precisa estar no `PATH` do processo. O caminho absoluto do compilador não
provisiona suas DLLs auxiliares. Os testes configuram esse PATH explicitamente.
Os campos entre `<...>` abaixo indicam caminhos a substituir.

```powershell
python engine/integration/qemu-static/prepare_provider_resources.py --packet <pacote-nativo-aceito> --baseline <build-nativo-aceito/report.json> --output <novo-pacote>
python <novo-pacote>/replay.py build --packet <novo-pacote> --output <build-relocado-novo> --jobs 2
python engine/integration/qemu-static/test_provider_resources.py --baseline <campanha-nativa-aceita/report.json> --native <build-relocado-novo/report.json> --packet <novo-pacote> --corpus <corpus-ADC-editor/report.json> --output <testes-novos>
```

A pré-verificação inicial revelou que fixar `--preprocessor` no windres
remove suas opções implícitas: o driver tentou linkar em vez de pré-processar.
O preparador agora passa `-E`, `-xc` e `-DRC_INVOKED` explicitamente. O build
inválido que havia iniciado foi interrompido; o fonte do preparador e o log
da tentativa ficam preservados. A repetição exige primeiro compilar o
recurso isolado e só então inicia o build completo. Referências aceitas
não são modificadas para corrigir uma tentativa privada.

O primeiro driver da variante MSVC substituiu incorretamente também as
respostas `@block.syms`/`@qemu.syms` e causou definições duplicadas no link.
A correção troca somente a resposta de objetos, mantém as duas respostas
de símbolos e usa o diretório de trabalho registrado no build nativo.
O script anterior e o erro ficam preservados; a DLL parcial não é aceita.

O controle `-O` posterior revelou a ausência da guarda no replay congelado:
a execução criou o diretório de saída, mas não deixou registro terminal
do comando nem relatório aceito. O timeout configurado era de 180 segundos;
sem log bruto da exceção, sua causa terminal não é afirmada como observada.
Não criou `prebuild.json` ou objetos.
Os comandos gravados até então, a observação dos artefatos e os dois
scripts anteriores ficam preservados. Não há log bruto da exceção do
processo pai; não se afirma uma recusa normal dessa tentativa. O preparador
corrigido gera outro pacote, testa a recusa antes de criar saída e exige
uma reconstrução completa nova. Nenhum compilador ficou ativo após a
falha. Uma primeira invocação dessa reconstrução também falhou no scan
inicial porque o PATH do SDK não havia sido propagado; seu log fica
preservado e a repetição usa saída nova e PATH explícito.

## Limites

Remover o ícone e corrigir a identidade do módulo não remove QEMU/GLib,
não troca licenças de tradutores e não aprova redistribuição. A origem técnica
do recurso passa a ser própria e textual; revisão de obrigações/notices e
fontes correspondentes do conjunto permanece pendente. Nenhuma contagem de
"247 bibliotecas" é decrementada: este trabalho trata um recurso, não 247 libs.

Ainda faltam os geradores/configurações regeneráveis, provisionamento e
fontes/notices de todo o SDK instalado, pacote disponível em checkout/CI
limpos, revisão completa das licenças e os demais backends. A receita usa
snapshots locais e requisitos externos vinculados, sem aprovar o fechamento
de todos os processos auxiliares do toolchain por chamadas de sistema.

R01/restart/unload/rollback globais, placas/IPs/corpus completos das sete
plataformas, precisão física, clocks independentes, soak/RSS, desempenho
sustentado/IRQ100k e observação global FPGA/CLP/áudio/gráficos continuam nos
seus gates. A nova DLL é candidata de validação; os marcadores de provedores
aceitos das campanhas anteriores não são promovidos silenciosamente.
A meta integral permanece ativa.
