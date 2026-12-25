# SDK de compilação reconstruído de pacotes MSYS2

Continuação: a [verificação de assinaturas](SDK_ASSINATURAS_R02.md) acrescenta
um fluxo integrado que verifica os 19 archives com GnuPG antes de restaurar
o SDK. O resultado abaixo conserva a campanha inicial, limitada aos hashes
e à procedência local; confiança externa, fontes/notices e CI seguem abertos.

Esta etapa continua o [build com fontes reconstruídos](BUILD_FONTES_RECONSTRUIDOS_R02.md).
O subconjunto de SDK de 442 arquivos agora pode ser provisionado a partir
de 19 pacotes binários fixados por identidade e hash, sem copiar arquivos
da instalação UCRT64 durante a restauração. O pacote de provisionamento
continua privado; não constitui distribuição pública ou aprovação de licença.

## Procedência por arquivo

Todos os 442 requisitos da receita v8 têm exatamente um proprietário no
banco local do pacman. Os 19 arquivos de pacote correspondentes estavam
disponíveis no cache. O preparador conferiu nome, versão e arquitetura do
banco contra `.PKGINFO`, registrou os hashes desses metadados e vinculou
cada arquivo do SDK ao pacote correspondente.

Os nomes abaixo omitem o prefixo comum `mingw-w64-ucrt-x86_64-`.
A contagem é de arquivos selecionados, não de bibliotecas reescritas.

| Pacote | Versão | Arquivos |
|---|---|---:|
| binutils | 2.47-3 | 7 |
| crt | 14.0.0.r353.g6df76fa52-4 | 20 |
| gcc | 16.2.0-3 | 134 |
| gcc-libs | 16.2.0-3 | 1 |
| gettext-runtime | 1.0-1 | 2 |
| glib2 | 2.88.3-1 | 90 |
| gmp | 6.3.0-2 | 1 |
| headers | 14.0.0.r353.g6df76fa52-2 | 164 |
| isl | 0.28-1 | 1 |
| libiconv | 1.19-1 | 2 |
| libslirp | 4.9.3-1 | 3 |
| libwinpthread | 14.0.0.r353.g6df76fa52-2 | 1 |
| mpc | 1.4.1-1 | 1 |
| mpfr | 4.2.2-3 | 1 |
| pcre2 | 10.48-3 | 1 |
| pixman | 0.46.4-3 | 3 |
| winpthreads | 14.0.0.r353.g6df76fa52-2 | 5 |
| zlib | 1.3.2-2 | 4 |
| zstd | 1.5.7-2 | 1 |

## Restauração e controles

`native_sdk_packages.py capture` recebe pacote v8, SDK de referência,
banco local, cache e destino novo. Valida a referência antes e depois e
copia os arquivos de pacote e assinaturas para a área privada.
`restore --package PACOTE --output SDK` recebe somente esse pacote de
provisionamento e o destino novo. Python 3.14 com `tarfile`/zstd da stdlib
é requisito explícito. Não há chamada a pacman, instalação de pacotes,
execução de scripts de instalação ou download.

Os hashes de todos os archives e a cobertura da seleção são conferidos
antes de criar o destino. A extração percorre os archives, valida caminhos,
resolve aliases internos selecionados como arquivos normais e confere os
bytes contra a receita. Duplicatas, escapes e ciclos de links são recusados.
Ao final, o inventário exato precisa conter os 442 arquivos declarados.

A restauração real em diretório com espaços passou: 135.452.909 bytes,
iguais aos requisitos do build aceito de 722 unidades. Os archives somam
79.591.008 bytes, sem contar assinaturas/metadados. Isso não reduz a memória
ou o tamanho do provedor; é o custo do pacote privado de provisionamento.

`probe_native_sdk_packages.py` aprovou 12 controles com fixtures próprias:
restauração válida com arquivo, hardlink e symlink; descriptor alterado;
archive alterado; seleção incompleta; propriedade duplicada; caminho de
destino com escape; bytes errados; destino existente preservado; Python
com `-O`; escape no archive; ciclo de links; metadados incompatíveis.

## Prova executável e falhas preservadas

`smoke_native_sdk_packages.py` validou novamente os 442 hashes e os seis
auxiliares do GCC, compilou e ligou uma DLL própria com bibliotecas estáticas,
headers GLib/pixman/slirp e recurso Windows. Um processo Python novo carregou
a DLL e executou chamadas GLib/pixman; a seção `.rsrc` foi conferida. O PATH
do compilador é restrito ao SDK restaurado e diretórios do Windows. Foi
usado um job, sem compilação concorrente.

Três tentativas anteriores foram preservadas, incluindo ferramentas
próprias, comandos e diagnósticos estruturados. O primeiro recurso usava
`windows.h` sob `RC_INVOKED`, exigindo `winresrc.h` fora do subconjunto.
O recurso final usa `winver.h`, como o provedor. O include C Windows completo
exigia `cderr.h`; a prova final usa `WIN32_LEAN_AND_MEAN`, também presente no
contrato dos fontes nativos. Por fim, ligar um executável exigia `crt2.o`,
enquanto a seleção aceita atende à DLL. A prova final é uma DLL com função
exportada, usa `GLIB_STATIC_COMPILATION`/`LIBSLIRP_STATIC` e não amplia
silenciosamente a lista de 442 arquivos. Esses resultados mostram que a
seleção não é um SDK Windows geral.

## Evidência e pendências

[Manifesto](execucao/r02-sdk-pacotes/manifesto.json) e
[arquivo textual](execucao/r02-sdk-pacotes/evidencia-texto.zip) publicam 35
entradas. SHA-256 do ZIP:
`e4ac6c103ee39ea9e228eed59eb211cf68313c37fd2f3911213a3e120fce843e`.
Há metadados, hashes, relatórios e ferramentas próprias; não há archives,
headers/fontes de terceiros, bibliotecas, binários ou telemetria do PC.

O coletor confere que os 442 hashes coincidem exatamente com os inputs do
build nativo `53f70dc15377636dd6c91a38b4cffe240e0ebab4207f22afd896bfe9113ffabb`,
cuja evidência e corpus estão no marco anterior. Nesta etapa não houve
novo rebuild das 722 unidades, novo corpus de 147 processos, promoção de
DLL ou medição de desempenho. A prova executável é a DLL própria descrita
acima; a ligação com o build nativo anterior é a identidade exata dos inputs.

As assinaturas `.sig` foram copiadas e identificadas, sem nova validação
de assinatura nesta campanha. Hashes e registros locais não provam por si
a autenticidade externa. Os campos de licença do banco e de `.PKGINFO`
foram preservados como declarações dos pacotes, sem concluir compatibilidade
ou revisar os notices por arquivo.

Permanecem abertos fontes correspondentes do SDK, notices/licenças,
autenticidade/reobtenção dos archives, disponibilização do pacote, SDK
completo de configure, runtimes Python/Bash e sua dependência transitiva,
integração em checkout limpo/CI e variantes. O ganho demonstrado é provisionar
o subconjunto de compilação por pacotes explícitos em vez de copiar a
instalação local. As plataformas, hardware, lifecycle, soak/RSS, IRQ e
velocidade global continuam nos gates integrais. A meta permanece ativa.
