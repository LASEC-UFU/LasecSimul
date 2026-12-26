# Perfil de fontes da admissão — preflight R02

Atualização posterior: a [reconstrução completa e o replay funcional](PERFIL_ADMISSAO_REBUILD_R02.md) foram aceitos. O registro abaixo conserva o escopo e os gates pendentes no momento do preflight.

O [perfil anterior de cinco fontes](PACOTE_REPLAY_PROPRIO_R02.md) foi ampliado para incorporar a [capacidade opcional de MMIO por instância](ADMISSAO_MMIO_R10.md). Este documento aceita somente o fechamento do perfil, sua relocação, os controles anteriores à compilação e a varredura de dependências. **O rebuild completo e o replay funcional ainda não estão aceitos.**

## O que mudou

O perfil v3 contém **14 payloads próprios**: os cinco anteriores de recuperação/cache/fila, quatro arquivos modificados da admissão, quatro headers/arquivos incluídos novos e uma definição explícita de exports. O carregador fixa os hashes antes/depois dos arquivos existentes e os hashes exatos das inclusões. Não aceita uma atualização arbitrária acompanhada apenas de um novo hash declarado.

O driver materializa as quatro inclusões na árvore de fontes antes de gerar e conferir a closure do compilador. O empacotador distingue inclusões sem referência anterior de substituições com snapshot de referência. O builder de desenvolvimento também passou a inventariar os quatro arquivos novos e `arm_service_cpu.inc`; isso melhora sua proveniência sem habilitar a capacidade em sua definição legada de exports.

`arm_checked_admission.def` conserva os 203 nomes/ordinais antigos e acrescenta o lookup no ordinal 204, usando os mesmos bytes da composição incremental já validada. A nova capacidade continua desligada por padrão. O perfil seleciona sua disponibilidade na DLL, não amplia grants e não habilita o caminho contínuo do Scheduler.

Os perfis v1/v2 continuam disponíveis. O pacote-base e os pacotes anteriores permanecem intactos; os snapshots/artefatos aceitos não foram substituídos.

## Evidência já concluída

| Gate | Resultado |
|---|---|
| Perfil antigo v2 | 13 alterações inválidas recusadas; relocação equivalente |
| Perfil novo v3 | 21 alterações inválidas recusadas; relocação equivalente |
| Pacote | Dez corrupções/parâmetros/destinos recusados antes de invocar compiladores; pacote aceito intacto |
| Cópia relocada | Inventário de 1.694 arquivos validado em caminho com espaços |
| Configuração | Seis headers regenerados, 2.090 descritores e 287 comandos conferidos |
| Geração | 632 saídas diretas e 1.427 grafos de decodificadores conferidos |
| Dependências | 722 unidades varridas; closure congelada de 2.165 dependências |

Os controles adicionais do perfil incluem fonte alterado com hash recalculado, referência indevida numa inclusão, header removido, caminho de escape, ordinais modificados, identidade de provedor incorreta e digest de relatório malformado. Os 44 controles são anteriores ao aceite da compilação nativa.

SHA-256 do manifesto do perfil: `d997c8f7a5f675fa7dda8fdf5a782cbf1157b0155e0d85a2114f0ad0eb4d4b79`.
SHA-256 do manifesto do pacote relocável: `819429732dca36afc6d616e1672b3a0439b85a67e4bdc3efc2805c78ca37f36d`.

## Reconstrução em andamento e aceite pendente

A reconstrução usa diretórios novos, no máximo dois workers e nenhuma reutilização de objetos nativos. Configuração e geração passaram; a compilação integral de 722 unidades está em andamento. O recebimento de objetos ainda não é aceite do link ou da DLL.

Depois do link será necessário conferir os 204 exports/ordinais, imports e recurso Windows; religar os mesmos objetos com a definição antiga para conferir a superfície de 203 exports; executar clientes C/C++, corpus anterior, Scheduler e aplicativo/editor com a DLL reconstruída. O verificador e o runner C++ receberam suporte para esse próximo aceite e para snapshots exatos de fontes históricas do Scheduler; esses ramos ainda aguardam execução nesta campanha.

A preparação é reproduzida por:

```text
python native_owned_update.py --packet V8 --reference-native REFERENCIA --io-admission --admission-native REFERENCIA_ADMISSAO --output PERFIL
python native_owned_bundle.py pack --packet V8 --update PERFIL/owned-update.json --output PACOTE
python PACOTE/rebuild.py verify
```

O build usa os mesmos parâmetros explícitos de SDK/Python/fontes/configuração do pacote anterior. SDK e fontes de configuração continuam externos; a área de configuração continua exigindo caminho sem espaços. Não há prova nova de instalação independente, fechamento de syscalls, CI limpo, fontes correspondentes/notices/licenças ou distribuição.

## Publicação e limites

O [manifesto de preflight](execucao/r02-admission-profile-preflight/manifesto.json) e o [pacote textual](execucao/r02-admission-profile-preflight/evidencia-texto.zip) têm 48 entradas: perfil e fontes próprios, catálogo do pacote, controles e metadados congelados das dependências. SHA-256 do ZIP: `3191b7ea168332ce77dc7af7df8d63c2f72b99a6a1c568265f05a27d6ab0cba4`. O manifesto marca `nativeBuildAccepted=false` e `functionalReplayAccepted=false`.

Não foram publicados binários, objetos, fontes SDK, stdout de compiladores ou logs privados do PC. Não há medição de throughput nesta etapa nem correção de IRQ100k. A reserva de entradas contínuas/rollback, velocidades globais, sete plataformas/fidelidade/periféricos, lifecycle completo, soak/RSS e os demais gates continuam abertos. **A meta integral permanece ativa.**
