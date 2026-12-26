# Configure ARM com SDK e Python restaurados

Atualização posterior: a [reconstrução ARM com runtime do SDK](SDK_RUNTIME_REBUILD_R02.md)
compõe o SDK de archives com o bundle de 14 fontes, recompila 722 unidades
e passa em 706 processos funcionais. O novo perfil usa o Python base e o
compilador restaurados, sem o launcher de configuração do workspace.
Bootstrap externo, fontes/notices, CI e fechamento integral seguem abertos.

Continuação: o [SDK reobtido](SDK_REOBTIDO_R02.md) substitui os 16 conjuntos
locais por archives recuperados e verificados, mantendo os 17.970 arquivos
e reproduzindo novamente a configuração. Os limites abaixo conservam o
estado da primeira campanha; fontes/notices, bootstrap e CI seguem abertos.

Esta etapa continua o [provisionamento assinado do SDK](SDK_ASSINATURAS_R02.md)
e o [build com fontes reconstruídos](BUILD_FONTES_RECONSTRUIDOS_R02.md).
Configure/Meson agora foi executado com uma seleção explícita de ferramentas,
headers, bibliotecas e runtime Python restaurados em área nova. O Python
base deixou de depender do venv que apontava para o UCRT64 instalado.

## Seleção e procedência

`configuration_sdk_provider.py capture` parte dos 19 pacotes do SDK de
compilação, acrescenta Python, Ninja, pkgconf, comandos MSYS de configuração
e o runtime MSYS2, e percorre as dependências declaradas no banco local.
A seleção tem 61 pacotes. Não se afirma cobertura de qualquer SDK Windows:
os prefixos selecionados ficam explícitos no descriptor, incluindo os
auxiliares do GCC. Diretórios de documentação fora desses prefixos e
bytecode Python não são entradas; diretórios de runtime como terminfo
são preservados.

| Origem | Resultado |
|---|---:|
| Pacotes selecionados | 61 |
| Archives disponíveis, com assinaturas verificadas | 45 |
| Pacotes sem archive no cache | 16 |
| Arquivos restaurados | 17.970 |
| Arquivos provenientes dos 16 conjuntos locais | 5.942 |
| Requisitos do SDK de compilação preservados | 442 |

Os 45 archives são vinculados por hash e conferidos com GnuPG contra o
keyring local fornecido antes de extrair o SDK. Os outros 16 conjuntos
são capturados dos arquivos instalados e identificados por pacote,
versão, hashes dos metadados locais e hashes de cada arquivo. Seus bytes
ficam em `local-runtime.tar`, privado. Não se declara que esses arquivos
vieram de archives assinados ou que já podem ser reobtidos independentemente.
Não foram necessárias exceções de aliases para os archives desta campanha.

A primeira captura foi recusada porque o prefixo dos auxiliares `as`/`ld`
do GCC estava ausente. A seleção foi corrigida para incluir esse diretório
e recapturada em destino novo. A tentativa, a ferramenta anterior e o
diagnóstico estruturado foram preservados. A conferência obrigatória dos
442 requisitos detectou essa omissão antes da aprovação.

## Fluxo executado

`capture` recebe o pacote v8, o pacote do SDK de compilação, a instalação
MSYS2 de referência e um destino novo. A instalação é lida nessa preparação,
e sua identidade é conferida antes/depois da cópia. `restore` recebe o
pacote preparado, GPG/GPGv, keyring e destino novo. Ele confere as seleções,
hashes, assinaturas e inventário final. Archives e arquivos locais continuam
privados; não há instalação de pacotes ou execução de seus scripts.

A configuração usou Bash e ferramentas sob o novo `msys64/usr/bin`, SDK
sob `msys64/ucrt64` e seu `bin/python.exe`. Tanto `sys.prefix` quanto
`sys.base_prefix` e os caminhos Python inspecionados pertencem à nova área.
O venv de configure também aponta para essa base. O bootstrap de preparação
continua usando Python/GPG explícitos do ambiente existente; esse requisito
não foi eliminado pelo ensaio de configuração.

Em diretório novo, com fontes reconstruídos, perfil explícito, Meson 1.5.0
de wheel local, downloads desativados e limite de dois jobs, passaram:

- 11.214 arquivos de fontes e 1.515 templates conferidos sem sobreposições;
- seis headers de configuração iguais após normalização de caminhos;
- 2.090 descritores completos com a assinatura v8
  `8000d657451d7daa6c25889f356dbc9319ce3e030230a2d91319b098482c704f`;
- 287 descritores de geração iguais ao plano v8;
- conferência integral dos 17.970 arquivos do SDK após configure e após
  a DLL própria de prova, sem alterações de inventário;
- ausência dos prefixos antigos de UCRT64 e do venv do projeto nos
  comandos/Ninja, configuração do venv, launch e relatório inspecionados.

Oito controles recusaram descriptor alterado, tar local alterado, archive
alterado, assinatura alterada, escape, cobertura incompleta, destino existente
e Python com `-O`, antes de lançar GPG ou extrair SDK. A DLL própria do SDK
voltou a compilar, ligar recurso Windows e executar chamadas GLib/pixman,
com headers slirp e auxiliares do GCC conferidos.

## Evidências e limites

[Manifesto](execucao/r02-sdk-configuracao/manifesto.json) e
[arquivo textual](execucao/r02-sdk-configuracao/evidencia-texto.zip)
publicam 35 entradas, com descriptor, inventários, relatórios, descritores
de comandos e ferramentas próprias. SHA-256 do ZIP:
`41be8f5bf02ba509ab895dee8e2c9447d1a34a0acd412c345f498d11780afdfd`.
Não incluem corpos de pacotes, runtimes, fontes/headers de terceiros,
binários, stdout de compiladores ou telemetria do computador.

O ganho demonstrado é reproduzir o configure ARM com runtime e SDK
restaurados, incluindo Python base, em vez de usar a instalação UCRT64 e
o venv antigos como ferramentas de configuração. O custo é armazenar e
verificar uma seleção maior de arquivos. Não houve novo rebuild das 722
unidades, novo corpus de 147 processos, promoção de DLL ou ganho de runtime
medido. Os resultados do provedor nativo permanecem no marco anterior.

As buscas de referências e os inventários não provam fechamento integral
de acessos a arquivos/processos. A restauração ainda não é uma distribuição
reobtível por checkout limpo: faltam os 16 archives locais, fontes
correspondentes, notices/licenças, âncora/política de confiança, bootstrap
e publicação/CI. Variantes e os demais gates das sete plataformas,
fidelidade física, lifecycle, soak/RSS, IRQ e velocidade global seguem
abertos. A meta integral permanece ativa.
