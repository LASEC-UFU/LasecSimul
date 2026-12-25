# Triagem de notices vinculada à DLL ARM medida

Continuação: a [revisão de grants e escolhas](REVISAO_NOTICES_R02.md)
esclarece 110 das 641 entradas no mesmo conjunto de arquivos e mantém 531
sinalizadas. O quadro abaixo conserva o resultado inicial; não é aprovação
de licenças ou distribuição.

Esta etapa usa a DLL experimental do [build com fontes reconstruídos](BUILD_FONTES_RECONSTRUIDOS_R02.md),
SHA-256 `53f70dc15377636dd6c91a38b4cffe240e0ebab4207f22afd896bfe9113ffabb`,
e a procedência dos [pacotes-fonte do SDK](FONTES_SDK_R02.md). Produz uma
triagem por arquivo e um inventário por membro de archive. Não aprova
licenças ou distribuição e não promove a DLL ao provedor atual.

## Vínculo com o artefato

Um relink diagnóstico usou os objetos e bibliotecas protegidos da campanha
aceita. A nova imagem coincidiu integralmente com a referência depois de
normalizar somente COFF timestamp, checksum PE e export timestamp, conforme
o comparador existente. Image base e flags DLL foram preservados. O mapa
novo foi vinculado por hash ao resultado, e seu conjunto de entradas LOAD
coincidiu com os hashes registrados no build aceito.

Assim, a auditoria usa o mapa recém-gerado dessa comparação, em vez de
confiar apenas no arquivo histórico de mapa. Reutilizar objetos nesta etapa
é uma operação diagnóstica: não constitui nova compilação das 722 unidades.

| Medição | Quantidade |
|---|---:|
| Unidades nativas com fonte/objeto vinculados | 722 |
| Membros dos dois archives nativos | 265 |
| Archives SDK com membros selecionados | 21 |
| Membros SDK selecionados e medidos | 776 |
| Objetos SDK independentes, de startup | 3 |
| Pacotes SDK com membros/startup no link | 9 |
| Arquivos do SDK incluídos pelo compilador | 384 |
| Total de dependências únicas medidas | 2.161 |

O recurso Windows próprio tem fonte `.rc` e hash do objeto vinculados,
incluindo sua presença no conjunto de dependências. O antigo objeto de
recurso sem origem do notice-audit histórico não é tratado como resolvido
em todas as variantes; esta evidência vale para o perfil medido.

## Origem dos membros do SDK

Os nomes abaixo omitem `mingw-w64-ucrt-x86_64-`. Cada archive/objeto é
associado ao pacote binário proprietário, sua receita de fonte vinculada
a `.BUILDINFO` e suas declarações de licença em `.PKGINFO`. Essas declarações
são do pacote; a licença de cada membro ainda requer revisão individual.

| Pacote | Membros selecionados | Startup independente |
|---|---:|---:|
| crt | 580 | 1 |
| gcc | 5 | 2 |
| gettext-runtime | 39 | 0 |
| glib2 | 73 | 0 |
| libiconv | 1 | 0 |
| libslirp | 30 | 0 |
| pixman | 29 | 0 |
| winpthreads | 9 | 0 |
| zlib | 10 | 0 |

Outro pacote, `headers`, fornece 163 headers medidos sem membros/startup
nessa seleção. Os demais 51 pacotes do ambiente não foram observados como
membros, startup ou includes neste conjunto. Isso delimita o link e as
dependências medidos, sem concluir todos os acessos possíveis em runtime.
Um pacote pode fornecer simultaneamente ferramentas de compilação e código
de runtime, como acontece com GCC/libgcc.

Todos os 776 membros extraídos foram reconhecidos como COFF. Em 509 deles,
o inspetor identificou seções `.idata`. O inventário registra essa indicação
de importação, sem atribuir aos stubs a implementação das DLLs do Windows.

## Resultado da triagem textual

Foi reutilizado o classificador existente nos primeiros 12.000 bytes de
cada dependência medida, preservando SPDX, alternativas e exceções. Foram
vinculados também os outputs dos geradores e os seis headers de configuração.

| Categoria mecânica | Entradas |
|---|---:|
| Sem atenção adicional emitida pelo classificador | 1.520 |
| Aviso textual incerto ou misto | 276 |
| Herança de licença a revisar | 206 |
| Arquivo gerado a revisar | 146 |
| Expressão alternativa/exceção a revisar | 13 |

Há 641 entradas que o scanner deixa para revisão. As outras 1.520 também
não equivalem a 1.520 aprovações jurídicas. As 13 expressões incluem três
headers Linux com Linux-syscall-note e dez arquivos libfdt com alternativa
GPL/BSD. A triagem não escolhe a alternativa nem conclui sua aplicação.
Este escopo inclui fontes próprios, QEMU, gerados e headers do SDK;
não é comparável por subtração às 247 pendências do antigo perfil host-audio.

## Controles e correções preservadas

Passaram 15 controles próprios para parsing do mapa, caminhos com espaços,
duplicação/ausência de membros, origem relativa de fonte, recurso, COFF,
runtime mínimo, Python otimizado, preservação de bytes e escape de membro.
Os 11 testes existentes do classificador também passaram.

As tentativas preservadas incluem a chamada inicial com Python 3.12, recusada
por não suportar zstd, e a resolução inicial de um fonte relativo fora do
cwd de compilação. A entrada agora exige Python 3.14, e os caminhos de fonte
são resolvidos a partir do cwd registrado em cada comando.

A conferência COFF revelou ainda que `ar p` deste SDK transforma LF em CRLF
em stdout. No caso inspecionado, 605 bytes do membro tornavam-se 606 no pipe.
Os hashes dessa tentativa não foram aceitos como hashes de objetos. O
auditor passou a usar `ar x` em diretórios privados novos, conferir os arquivos
extraídos e calcular o hash dos bytes em disco. O controle de LF cobre a
regressão. Nenhum objeto extraído é publicado.

## Evidências e pendências

[Manifesto](execucao/r02-notices-artefato/manifesto.json) e
[arquivo textual](execucao/r02-notices-artefato/evidencia-texto.zip) publicam
21 entradas. SHA-256 do ZIP:
`7a5d1fc5954199c32a88f85e0836addba31a9b69d9c349c727b3a540dd7f970c`.
São relatórios, hashes, metadados e ferramentas próprias, sem corpos de
terceiros, DLLs, objetos ou telemetria do computador.

O ganho é uma seleção de componentes e uma fila de revisão vinculadas à DLL
medida, incluindo SDK e recurso. O custo é o relink diagnóstico e a extração
privada dos membros. Não houve novo corpus funcional, promoção, redução de
dependências ou ganho de runtime medido. As revisões semânticas, eleição de
licenças quando cabível, notices completos e entrega correspondente seguem
pendentes, junto a bootstrap/CI, variantes e demais gates integrais.
A meta da auditoria permanece ativa.
