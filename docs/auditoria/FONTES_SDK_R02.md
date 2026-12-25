# Pacotes-fonte do SDK vinculados aos binários

Esta etapa continua o [SDK reobtido](SDK_REOBTIDO_R02.md). Foram recuperados
59 pacotes-fonte para as bases que produzem os 61 pacotes binários do SDK
de configuração. Os archives vêm dos índices oficiais de fontes
[MSYS](https://repo.msys2.org/msys/sources/) e
[MinGW](https://repo.msys2.org/mingw/sources/), nas versões identificadas
nos binários. Os corpos de fontes e patches permanecem privados nesta
campanha; a evidência publicada contém procedência e verificações.

## Vínculo e cobertura observada

| Verificação | Resultado |
|---|---:|
| Pacotes binários mapeados | 61 |
| Pacotes-fonte recuperados | 59 |
| Receitas `PKGBUILD` iguais ao hash de `.BUILDINFO` | 59 |
| Assinaturas dos pacotes-fonte verificadas | 59 |
| Entradas declaradas inspecionadas em `.SRCINFO` | 431 |
| Checksums não `SKIP`, incluindo exports Git | 380 |
| Declarações `SKIP` preservadas como tais | 51 |
| Exports Git verificados offline | 5 |
| Pendências na conferência desses inputs declarados | 0 |
| Controles com fixtures próprias | 15 |

A contagem identifica pacotes-fonte, não bibliotecas reescritas ou decisões
de substituição/licença. Pacotes binários divididos de uma mesma base
compartilham a receita correspondente. Os archives de fontes somam
785.508.465 bytes, além das assinaturas e metadados.

`reobtain_sdk_sources.py` lê `.PKGINFO` e `.BUILDINFO` dos archives binários,
confere a identidade e agrupa base, versão e hash da receita. Procura a
versão exata nos índices de fontes, recupera o archive e sua assinatura,
e inventaria os membros sem executar receitas. `PKGBUILD` precisa coincidir
byte a byte em SHA-256 com `pkgbuild_sha256sum` registrado no binário.

Os tarballs upstream e patches presentes nos pacotes são identificados por
hash. A conferência de `.SRCINFO` cobre as entradas genéricas e `x86_64`,
correspondentes ao host desta campanha. Os 51 `SKIP` permanecem explícitos;
eles não se tornam checksums verificados. A assinatura do pacote-fonte
foi conferida contra o keyring local, sem uma nova validação independente
de todas as assinaturas upstream embutidas.

## Git offline e controles

Cinco entradas são repositórios Git: CRT, headers, winpthreads, libtre e
runtime MSYS2. Um checksum desse tipo é o hash do export determinístico,
conforme o [contrato de fontes VCS do makepkg](https://man.archlinux.org/man/PKGBUILD.5).
A conferência genérica de arquivos inicialmente apontou esses diretórios
como diferenças; o verificador específico resolveu os cinco casos.

`verify_sdk_source_packages.py` valida primeiro as 59 assinaturas com GnuPG.
Para Git, copia somente objetos, refs, HEAD e metadados de referência
necessários para repositórios temporários com configuração própria. Não
usa configurações ou hooks baixados. Bloqueia transportes e lazy fetch,
resolve o commit/tag, verifica gitlinks e calcula o checksum do
`git -c core.abbrev=no archive --format=tar`. Os cinco exports coincidiram
com os valores declarados e não apresentaram submódulos pendentes.
Não se declara prova de todo histórico Git.

Os 15 controles cobrem: vínculo de receita; bytes de fonte errados; fonte
ausente; `.SRCINFO` ausente; arrays incompatíveis; escape em archive; fonte
VCS ainda não conferida pelo leitor genérico; hashes após fechar downloads
pequenos e com cauda em buffer; export Git válido com refs empacotadas;
checksum Git errado; armazenamento externo de objetos; branch não fixado
sem checksum; e gitlink sem fonte correspondente. Nenhum `PKGBUILD` foi
executado.

## Tentativas preservadas

O primeiro coletor de downloads calculava hashes antes de fechar o arquivo.
Isso afetou cinco recibos de archives e os 59 recibos de assinaturas. Os
payloads completos e o descriptor separado usado pelo GnuPG estavam
corretos; a primeira verificação já aprovou as 59 assinaturas. A nova
selagem reutilizou esses bytes, conferiu-os contra aquele descriptor e
registrou 64 correções explícitas de recibo, preservando a tentativa.
Um download HTTPS pequeno foi repetido com o código corrigido para
verificar o caso real, além dos controles locais de buffer.

A reconstrução inicial dos repositórios Git também deixou de criar o
diretório vazio `refs`. O novo teste com refs empacotadas cobre essa falha.
Uma tentativa posterior identificou que o runtime MSYS2 usa o prefixo
`git://`, além de `git+`; a conferência final cobre ambos. As ferramentas
anteriores e o relatório intermediário com pendência foram preservados.

## Evidência e limites restantes

[Manifesto](execucao/r02-fontes-sdk/manifesto.json) e
[arquivo textual](execucao/r02-fontes-sdk/evidencia-texto.zip) contêm 87
entradas. SHA-256 do ZIP:
`1b0ff5a02d553f086658f3cfeeb84f87ea919af873343c6075dd4371330cc554`.
Os [sidecars](execucao/r02-fontes-sdk/sidecars.json) vinculam o relatório das
assinaturas da primeira tentativa e o download HTTPS com arquivo fechado.
Não são publicados corpos de fontes, patches, archives, binários, keyrings
ou telemetria do computador.

O ganho é obter os pacotes-fonte com receitas vinculadas aos binários e
conferir seus inputs declarados, incluindo Git offline. O custo é recuperar,
armazenar e verificar os archives. Não houve recompilação do SDK a partir
desses fontes, novo build/corpus do provedor, promoção de DLL ou ganho de
runtime medido.

Ainda faltam revisão semântica das receitas e de dependências de geração,
rebuild e entrega correspondente do SDK, notices/licenças por componente,
âncora/política de confiança, bootstrap e CI integrado. O pacote QEMU/patches
também continua com sua entrega pendente. A aprovação jurídica e a
correspondência integral de uma distribuição não decorrem desses checks.
Os demais gates das sete plataformas, hardware, lifecycle, soak/RSS,
IRQ e velocidade global seguem ativos. A meta integral permanece aberta.
