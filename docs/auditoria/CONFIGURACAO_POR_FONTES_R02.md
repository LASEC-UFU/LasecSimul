# Configuração nativa reproduzida a partir dos fontes

Continuação: o [replay v7](REPLAY_CONFIGURADO_R02.md) integra esta configuração
à reconstrução e ao corpus do perfil ARM. Os resultados abaixo registram
a investigação anterior, preservada como referência.

A investigação reproduziu os seis headers ainda congelados da
[receita v6](REPLAY_DECODIFICADORES_R02.md) usando `configure`, Meson 1.5.0,
Kconfig e os geradores originais em diretórios novos. Os seis arquivos
coincidiram com os hashes históricos: `config-host.h`,
`arm-softmmu-config-target.h`, `arm-softmmu-config-devices.h`,
`config-poison.h`, `qemu-version.h` e `qemu-options.def`.

Também foram reproduzidos os 2.090 descritores de compilação do Meson
completo, preservando fontes, agrupamento por destino, ordem dos argumentos,
includes e macros. A comparação normaliza somente relocalização e nomes de
objetos/dependências nas opções de saída. Não descarta flags. Esse grafo
completo não substitui a seleção de 722 unidades e os wrappers/bridges do
perfil nativo reduzido; sua integração continua pendente.

## Fontes e escolhas explícitas

A semente local contém 11.214 arquivos, excluídos Git e caches de bytecode.
A primeira checagem recusou um fonte diferente do pacote congelado:
`accel/tcg/lqemu-rational-clock.inc`. A materialização seguinte sobrepôs
explicitamente esse único arquivo com os bytes do pacote v6 e conferiu
1.515 templates selecionados. Nenhum fonte original foi alterado.
Não se trata de um checkout limpo do QEMU upstream: a semente tem alterações
locais, registradas por hashes e metadados Git, sem publicar seus corpos.

Na reprodução final, a entrada foi essa árvore materializada mais um
`profile.json` explícito, vinculado ao hash da receita. Os 1.515 templates
coincidiram sem novas sobreposições. O modo explícito obtém as opções pelo
perfil fornecido, sem consultar os caminhos `origin` da receita para ler
os logs antigos. Os hashes históricos desses logs permanecem como metadados
de procedência no perfil.

O `configure` cria uma nova venv e instala o Meson pelo wheel local copiado
com os fontes. Downloads ficam desabilitados. O DTC é selecionado como
`internal`, escolha confirmada no log de referência. A tentativa anterior
revelou que `nodownload` desabilita a resolução automática desse fallback
mesmo com seus fontes locais presentes. Tornar a escolha explícita preservou
os seis headers; não foi necessário alterar Meson ou seus templates.

O `pkg-config` acrescentava o include geral do SDK em 2.077 comandos quando
invocado no ambiente Windows novo. A consulta de GLib confirmou esse efeito.
A reprodução fixa `PKG_CONFIG_SYSTEM_INCLUDE_PATH` com as formas canônica
e relativa ao executável do diretório de headers do SDK. Assim ele mantém
a política de diretórios implícitos observada na referência. Todos os 2.090
comandos coincidiram sem remover a flag no comparador. A tentativa anterior,
com somente 13 comandos idênticos, ficou preservada como evidência da diferença.

## Controles e limites

Passaram 19 controles: seis alterações de header recusadas, seis mudanças de
grafo/flags recusadas, renomeação de objeto permitida, alteração de macro que
contém nome de objeto recusada e cinco recusas antes da criação de diretórios
de saída para jobs inválidos, perfil ausente/incompatível e seleção FDT errada.
O comparador foi restringido às opções `-o`, `-MF`, `-MQ` e `-MT` para
identificadores de saída. Os valores de macros não são tratados como nomes
de objeto. O resultado dos 2.090 comandos foi recalculado com essa restrição
e permaneceu igual. As versões anteriores dos instrumentos estão identificadas.

A [checagem adicional das origens](execucao/r02-configuracao-nativa/origens-declaradas.json)
não encontrou os diretórios históricos de fonte/build nem a semente anterior
nos inputs declarados pelo Meson ou nos 2.090 descritores de compilação.
Isso não é uma auditoria de todas as aberturas de arquivo dos subprocessos.
Continuam necessários inventário completo de SDK, pkg-config, scripts shell,
DLLs, runtime Python e provisionamento reproduzível em outra máquina.

O Ninja executou somente os três alvos de headers, com no máximo dois jobs;
os outros três headers foram produzidos durante a configuração. Não houve
rebuild da DLL nem nova execução do corpus Core nesta campanha. Os fontes
de entrada e as dependências verificadas conservaram seus hashes.

A [evidência textual](execucao/r02-configuracao-nativa/manifesto.json) tem
40 entradas e SHA-256 do ZIP
`0ab6b22c4186e9e98dc1d5d87988508b2cbe9a3130a39cd417049a32a440839d`.
Contém instrumentos próprios, perfis, inventários de hashes, descritores e
metadados das tentativas. Não inclui headers/fontes SDK, stdout de probes
do compilador, binários ou logs privados do PC.

Esta etapa fornece o caminho de geração para os seis headers, mas ainda
não o integra à receita. O total de arquivos congelados nela continua dez.
Não há ganho de desempenho medido; R02 e os demais gates integrais da
auditoria permanecem abertos.
