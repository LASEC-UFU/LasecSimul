# Reconhecimento de grants e escolhas de notices no perfil ARM

Continuação da [triagem vinculada à DLL](NOTICES_ARTEFATO_R02.md). A revisão
reproduziu o classificador anterior a partir do snapshot publicado e conferiu
novamente os mesmos 2.161 arquivos e a DLL de referência. Foram preservados
os bytes de todos os inputs compilados; a mudança é no reconhecimento e
na política de notices deste perfil.

## Resultado no mesmo conjunto

| Categoria mecânica | Antes | Depois |
|---|---:|---:|
| Sem atenção adicional nessa triagem | 1.520 | 1.630 |
| Texto incerto ou misto | 276 | 60 |
| Herança a revisar | 206 | 206 |
| Gerados a revisar | 146 | 146 |
| Alternativas/exceções a revisar | 13 | 119 |
| Total ainda sinalizado | 641 | 531 |

Foram esclarecidas 110 entradas: 100 declarações MinGW e dez escolhas
libfdt. Outras 116 passaram de texto incerto para a expressão explícita
GPLv3-or-later com GCC Runtime Library Exception 3.1, mantendo revisão
pendente. Quatro avisos ganharam rótulos mais precisos de mistura/incerteza.
Houve 230 registros alterados, sem alterar fontes ou objetos do produtor.
As contagens são de entradas, não de bibliotecas reescritas ou aprovações
de distribuição.

## Declarações MinGW e exceção GCC

O classificador reconhece somente o bloco inicial completo de declaração
de domínio público MinGW que também remete a `DISCLAIMER.PD`. Texto
adicional de copyright/licença impede sua liberação automática. A revisão
confere ainda o arquivo inteiro para esse caso, evitando que um aviso
depois do prefixo de 12.000 bytes seja ignorado.

Nos 100 casos esclarecidos, o proprietário é o pacote de headers esperado,
e o `DISCLAIMER.PD` foi obtido da árvore Git já verificada dos fontes MinGW,
com commit, export e texto vinculados por hash. O disclaimer completo foi
preservado na prévia privada de notices. O rótulo registra a declaração
explícita; não substitui a revisão global da distribuição.

O grant GCC precisa conter, no mesmo comentário inicial, a concessão
GPLv3-or-later e a permissão adicional na versão exata 3.1. Grant incompleto,
outra versão, termos históricos ou outro aviso continuam em revisão. A
expressão resultante é `GPL-3.0-or-later WITH GCC-exception-3.1`; a
[exceção publicada](https://spdx.org/licenses/GCC-exception-3.1.html) conserva
condições próprias. O classificador não conclui sua aplicação ao produto.
`COPYING3` e `COPYING.RUNTIME` foram obtidos do tarball GCC no pacote-fonte
verificado e preservados na prévia, com hashes e origem registrados.

## Opção BSD para libfdt

[arm-v8-notice-policy.json](../../engine/integration/qemu-static/arm-v8-notice-policy.json)
registra a opção BSD-2-Clause para os dez arquivos libfdt medidos, sob o
hash de cada arquivo e da auditoria-base. A expressão original
`(GPL-2.0-or-later OR BSD-2-Clause)` permanece registrada e não é alterada
nos fontes. A política não se aplica ao programa dtc inteiro nem a outros
arquivos fora dessa lista.

Foram conferidos o `README.license` da versão usada, o texto BSD-2-Clause
e todos os identificadores SPDX de cada arquivo escolhido. Os comentários
de copyright/SPDX desses arquivos e o texto de licença foram preservados
na prévia privada. O [texto BSD-2-Clause](https://spdx.org/licenses/BSD-2-Clause.html)
exige preservação de seus avisos e condições; o resultado não declara a
entrega pública desses materiais já concluída.

As três expressões Linux-syscall-note continuam sinalizadas. O significado
documentado para [UAPI e sua exceção](https://www.kernel.org/doc/html/latest/process/license-rules.html)
não é transformado automaticamente em aprovação de qualquer uso neste
emulador. As 119 expressões pendentes são essas três mais as 116 GCC.

## Controles, evidência e limites

Passaram 17 testes do classificador, preservando os 11 anteriores e cobrindo
referências completas, CRLF, avisos adicionais, concessões incompatíveis no
mesmo comentário, SPDX e termos históricos. Sete controles da política
conferem a escolha exata, mudanças de hash, expressão e opção, contexto
de revisão, arquivos fora da lista e aviso adicional depois do prefixo.

A primeira execução da revisão recusou a comparação de SPDX em comentário
C por conservar espaço antes de `*/`. Foi preservada e corrigida para
normalizar somente espaços externos, como o classificador anterior. A nova
execução confirmou os dez arquivos, sem mudar seus bytes.

[Manifesto](execucao/r02-revisao-notices/manifesto.json) e
[arquivo textual](execucao/r02-revisao-notices/evidencia-texto.zip) publicam
17 entradas. SHA-256 do ZIP:
`b7fe49a03cb94484fa71cb17cdf44215e673aeddcaf84b8e505ab59c4c248e84`.
As seis prévias de notices permanecem privadas, com hashes no relatório.
A evidência não inclui corpos de terceiros, binários ou telemetria do PC.

O ganho é esclarecer 110 entradas na fila e identificar corretamente outras
116 sem descartar a exceção. Permanecem 531 entradas sinalizadas; os rótulos
sem atenção também não equivalem a revisão jurídica completa. Faltam as
aplicações das exceções, avisos mistos, heranças, gerados, revisão por membro
SDK e entrega correspondente completa. Não houve compilação/corpus novo,
promoção de DLL ou ganho de runtime. Bootstrap/CI, variantes e os demais
gates da auditoria continuam abertos. A meta permanece ativa.
