# SDK de configuração sem cópias da instalação local

Continuação: os [pacotes-fonte do SDK](FONTES_SDK_R02.md) foram recuperados
e suas 59 receitas vinculadas aos 61 pacotes binários, com assinaturas,
inputs declarados e cinco exports Git conferidos. Entrega correspondente,
rebuild, notices/licenças e CI permanecem pendentes.

Continuação do [SDK de configuração restaurado](SDK_CONFIGURACAO_R02.md).
Os 61 archives e suas assinaturas foram reobtidos nas versões exatas dos
índices oficiais [MSYS](https://repo.msys2.org/msys/x86_64/) e
[UCRT64](https://repo.msys2.org/mingw/ucrt64/). O pacote v2 não contém
`local-runtime.tar`, nem payloads de fallback de arquivos instalados.

| Entrada do ambiente | Campanha anterior | Campanha atual |
|---|---:|---:|
| Pacotes | 61 | 61 |
| Archives com assinaturas verificadas | 45 | 61 |
| Conjuntos dependentes de cópias locais | 16 | 0 |
| Arquivos de fallback local | 5.942 | 0 |
| Arquivos restaurados | 17.970 | 17.970 |

A lista de arquivos e seus hashes não mudou. A alteração é a procedência
demonstrada dos bytes dos 16 conjuntos, agora reproduzidos dos archives.
Não se trata de 16 bibliotecas reescritas ou removidas.

## Recuperação e preparação

`reobtain_configuration_sdk.py` recebe o descriptor anterior e um destino
novo. Recupera cada versão e assinatura por HTTPS, registra URLs, tamanho,
hashes e metadados HTTP, e conserva recusas como resultados explícitos.
Não substitui versões. Para os 45 archives já fixados, bytes e assinaturas
precisam coincidir com os hashes aceitos anteriormente.

`archive_only_configuration_sdk.py` prepara o descriptor v2 usando esses
downloads. Confere nome, versão e arquitetura em `.PKGINFO`, resolução
dos arquivos selecionados e cobertura dos 61 pacotes. Mantém os 17.970
hashes esperados, retira os campos de tar local e marca a seleção inteira
como proveniente de archives. A preparação não executa scripts de pacotes.

O leitor aceita os formatos v1 e v2. No v2, campos de tar local, arquivos
locais, origens instaladas e seleções parciais de archive são recusados.
Antes da extração, GnuPG verificou as 61 assinaturas contra o keyring local
fornecido. A extração repetiu os hashes de todos os arquivos. A conclusão
de confiança permanece limitada às chaves fornecidas; a âncora externa
e a política completa de confiança/revogação continuam abertas.

Também foi preparada uma segunda cópia usando uma semente de apenas dois
arquivos, descriptor e fingerprint, extraídos da evidência textual já
publicada do marco anterior. Sem payloads antigos nessa semente, a
preparação com os downloads novos gerou o descriptor v2 byte a byte igual
ao usado no ensaio. Isso demonstra que o pacote de SDK pode ser preparado
de metadados publicados e archives recuperados; os archives continuam
privados nesta evidência, sem uma nova aprovação de redistribuição.

## Verificações executadas

- Recuperação de 61 archives e 61 assinaturas, sem substituição de versão.
- Verificação das 61 assinaturas antes de criar o SDK e restauração exata
  dos 17.970 arquivos, sem `local-runtime.tar` nem fallback instalado.
- Oito controles de regressão do formato v1 e cinco recusas novas:
  arquivos locais, tar local, origem instalada, seleção de archive diferente
  da seleção declarada e recuperação incompleta.
- Configure/Meson novo com Bash, Python base e SDK restaurados, perfil
  explícito, wheel Meson 1.5.0 local e dois jobs: seis headers, 2.090
  descritores completos e 287 comandos de geração coincidiram com a v8.
- 11.214 fontes e 1.515 templates conferidos sem sobreposições; SDK
  inalterado após configuração e prova executável, com referências de
  runtime inspecionadas sem os prefixos antigos.
- DLL própria compilada, ligada com recurso Windows e executada com chamadas
  GLib/pixman, headers slirp e auxiliares do GCC conferidos.

## Evidências, ganhos e pendências

[Manifesto](execucao/r02-sdk-reobtido/manifesto.json) e
[arquivo textual](execucao/r02-sdk-reobtido/evidencia-texto.zip) publicam
45 entradas de metadados, recibos HTTP, relatórios, controles, descritores
de comandos e ferramentas próprias. SHA-256 do ZIP:
`530052387dabcca988efeb3a441006bf8d04edfafdf5461d1e50db1436bd8370`.
Não publicam archives, corpos de runtimes/fontes/headers de terceiros,
binários, stdout de compiladores ou telemetria do computador.

O ganho demonstrado é eliminar os 16 conjuntos de cópias locais do caminho
de provisionamento do SDK de configuração, preservando o ambiente aceito.
O custo acrescentado é recuperar e verificar os archives. A recuperação
é uma observação desta campanha, sem promessa de retenção futura pelos
servidores. Não houve rebuild das 722 unidades, novo corpus nativo de
147 processos, promoção da DLL ou ganho de runtime medido.

Continuam pendentes fontes correspondentes e notices/licenças do SDK,
âncora externa, bootstrap Python/GPG, publicação e fluxo de CI integrado,
fechamento completo de acessos a arquivos/processos e variantes. O pacote
de fontes QEMU/patches ainda precisa de sua entrega correspondente.
Sete plataformas, fidelidade física, lifecycle, soak/RSS, IRQ e velocidade
global permanecem nos gates integrais. A meta continua ativa.
