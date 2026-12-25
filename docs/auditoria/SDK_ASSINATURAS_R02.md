# Verificação das assinaturas antes de provisionar o SDK

Continuação: o [SDK de configuração restaurado](SDK_CONFIGURACAO_R02.md)
reproduz configure/Meson com Bash, SDK e Python base em área nova,
combinando 45 archives verificados e 16 conjuntos locais explícitos.
Reobtenção, fontes/notices, confiança e CI continuam pendentes.

Continuação do [SDK por pacotes MSYS2](SDK_PACOTES_R02.md). O novo caminho
`provision_signed_native_sdk.py` verifica as assinaturas de todos os archives
antes de criar o diretório do SDK. As 19 assinaturas passaram contra o
keyring MSYS2 fornecido localmente; os 442 arquivos restaurados continuam
iguais aos requisitos do build nativo aceito.

Esse resultado valida assinaturas contra as chaves fornecidas. Não
estabelece uma nova âncora externa de confiança nem conclui a auditoria
de confiança/revogação do keyring. Esses limites permanecem explícitos
nos relatórios e na pendência de distribuição.

## Fluxo integrado

O comando recebe `--package`, `--gpg`, `--gpgv`, `--keyring` e `--output`.
Requer Python 3.14 com zstd para a extração. Em área nova:

1. O verificador confere os hashes do descriptor, de cada archive e de
   sua assinatura, já vinculados ao pacote de provisionamento anterior.
2. Copia somente o keyring público para uma área privada nova. Quando
   necessário, `gpg --dearmor` converte sua representação ASCII em keyring
   binário. Caminhos relativos evitam que o GPG MSYS interprete a letra
   de unidade Windows como uma URL.
3. Executa `gpgv` para cada par archive/assinatura. Exige retorno zero,
   exatamente um `GOODSIG` e um `VALIDSIG`, sem estados de erro, assinatura
   ou chave expirada/revogada. Registra os fingerprints e os hashes dos
   status, ferramentas e keyring usados.
4. Somente depois das 19 verificações executa o restaurador de pacotes,
   que repete os hashes e extrai os 442 arquivos, sem scripts de instalação.
5. Vincula os relatórios de verificação e restauração por SHA-256 e confere
   que arquivos e ferramentas de entrada não mudaram.

Não há importação de chaves para o keyring instalado, busca automática de
chaves ou download neste fluxo. O keyring original permanece inalterado.
Os arquivos públicos de chaves não são incluídos na evidência publicada.

O extrator genérico continua disponível para as campanhas anteriores de
identidade. Seu relatório declara que ele próprio não verifica assinaturas.
No novo fluxo, a verificação é uma etapa anterior, documentada nos relatórios
`provision` e `signatures`; o relatório do extrator permanece uma evidência
separada da operação de extração. Não se declara que todos os caminhos
históricos de cópia/extração ganharam esse requisito.

## Validações executadas

A campanha verificou novamente as 19 assinaturas e restaurou os 442 arquivos
em caminho com espaços. Repetiu a prova executável do SDK: compilação e
linkagem de DLL própria com bibliotecas estáticas GLib/pixman, headers slirp,
recurso Windows e conferência dos seis auxiliares do GCC. Um processo novo
carregou a DLL, executou as chamadas próprias e aprovou o resultado; `.rsrc`
continuou presente. Não houve rebuild do provedor nativo ou novo corpus de
147 processos nesta etapa.

`probe_native_sdk_signatures.py` passou 13 controles:

- seis recusas de integração: descriptor alterado; archive com hash errado;
  archive alterado cujo descriptor foi recalculado, ainda recusado por
  `gpgv`; keyring sem a chave necessária; assinatura de outro pacote;
  Python com `-O`. Em todos, o diretório do SDK permaneceu ausente;
- sete controles sintéticos do leitor de status: formato válido; estado
  expirado; revogado; falha; retorno não zero; assinatura duplicada;
  ausência de `GOODSIG`.

Os controles com archives/assinaturas alterados usam cópias privadas e
preservam os originais. Os controles sintéticos verificam a interpretação
do protocolo, sem substituir as 19 verificações reais com GnuPG.

## Evidências e pendências

[Manifesto](execucao/r02-sdk-assinaturas/manifesto.json) e
[arquivo textual](execucao/r02-sdk-assinaturas/evidencia-texto.zip) contêm
42 entradas de relatórios, status GnuPG, comandos e ferramentas próprias.
SHA-256 do ZIP:
`e571cd8c27724764985015af6f6487d3ee7be50d19bf912f380e5ebe28978849`.
Archives de pacotes, keyrings, binários e telemetria do computador ficam
fora dessa publicação.

O ganho é acrescentar verificação real das assinaturas ao provisionamento,
com recusa anterior à criação do SDK. O custo é executar GnuPG sobre os
19 archives e manter ferramentas/keyring explícitos. Não há novo ganho
de runtime, alteração do provedor atual ou conclusão de licenças.

Continuam abertos a âncora externa e política de confiança/revogação,
reobtenção/disponibilização dos archives, fontes correspondentes e notices,
SDK completo de configure e runtimes. Configure ainda usa o SDK UCRT64
completo, `usr/bin` do MSYS2 e Python explícito, além do subconjunto de
compilação provisionado aqui. A integração em checkout limpo/CI, variantes
e os demais gates da auditoria permanecem pendentes. A meta segue ativa.
