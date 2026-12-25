# Decodificadores determinísticos na receita ARM

Continuação: a [configuração por fontes](CONFIGURACAO_POR_FONTES_R02.md)
reproduz os seis headers restantes e o grafo completo do Meson. Sua
integração à receita ainda está pendente; os números desta campanha v6
permanecem preservados abaixo.

A receita v6 integra a política de ordenação da
[investigação anterior](ORDEM_DETERMINISTICA_DECODERS_R02.md) ao executor
Python auditado. Regenera oito includes de decodificadores além das 624
saídas da [receita v5](GERADORES_AUXILIARES_R02.md). São 632 saídas por
287 comandos, com 184 entradas de geração. Os arquivos gerados selecionados
ficam ausentes da tabela de entradas.

A tabela de templates contém 1.651 arquivos: um a mais que na v5, pois
os oito snapshots retirados dão lugar a nove entradas de gerador/dados.
Restam dez entradas congeladas de `out-module`: `compile_commands.json`,
`build.ninja`, `block.syms`, `qemu.syms`, `config-host.h`,
`arm-softmmu-config-target.h`, `config-poison.h`, `qemu-version.h`,
`qemu-options.def` e `arm-softmmu-config-devices.h`. Esse total conta
arquivos deste perfil, não bibliotecas ou pendências da auditoria inteira.

## Vínculo da evidência e das entradas

O replay confere o SHA-256 fixo da evidência de reordenação publicada,
a identidade do módulo próprio de ordenação e os metadados de referência
de gerador/entradas. A tabela adicional de 184 entradas deve coincidir
com a referência vinculada. Os cinco fontes/headers cobertos pela análise
de efeitos precisam conservar os hashes do certificado.

As 624 saídas anteriores continuam exigindo os bytes históricos. Os oito
decodificadores exigem explicitamente os hashes canônicos certificados,
distintos dos históricos. O pacote conserva os hashes históricos em
`decoderOriginalTargets`, sem normalização de linhas ou de C. O certificado
não passa a afirmar equivalência binária ou validação completa das ISAs.

Cada comando decoder usa Python `-I -S -B`, com leitura/escrita auditadas
e um único arquivo de saída autorizado. O módulo próprio de ordenação é
executado diretamente dos bytes conferidos, antes da instalação do hook
de arquivos, sem importar caches de bytecode. O relatório registra o hash
desse módulo e os grafos efetivamente processados. O gerador de terceiros
é carregado sob a auditoria e seu método de ordenação recebe a política
versionada. Sua cópia em disco permanece intacta.

As garantias e limites do subconjunto C analisado permanecem os do
certificado: atribuições independentes, expressões e auxiliares verificados,
domínio C definido e campos ordinários. Não há prova de todos os chamadores,
aliasing, instruções físicas ou caminhos do compilador. As outras variantes
e o provedor atual não são automaticamente aceitos por este replay congelado.

## Validação da campanha

A preparação passou com os 632 hashes esperados e 1.427 grafos observados.
Passaram 18 controles, incluindo os 14 anteriores e a recusa de política,
evidência e snapshot de decoder alterados, além da ordem deliberadamente
não canônica mesmo com hash do executor atualizado. As saídas divergentes foram
recusadas antes da varredura/compilação C/C++. O pacote original permaneceu
intacto, incluindo seu conjunto de arquivos. Caches inválidos de bytecode
do módulo de replay e da política foram ignorados na verificação do pacote.

O host atualizado verificou também os pacotes históricos v4 e v5 com seus
módulos próprios vinculados. Isso verifica compatibilidade de leitura desses
pacotes; não é uma nova geração/compilação de cada receita histórica.

A reconstrução relocada compilou as 722 unidades sem objetos antigos e
ligou a DLL candidata de SHA-256
`bc5764530321cf30747f2ff42cd6edf66e2e45189543ff2834e96a03aae24597`.
Foram conferidos o mesmo grafo de comandos e as 2.161 dependências.
Dos 2.099 templates da receita v3, 2.091 conservaram os bytes históricos;
os outros oito corresponderam aos hashes canônicos vinculados. O replay
registrou os 1.427 grafos processados sob a nova política.

Passou o corpus congelado ARM/Core de 147 processos: 20 clientes,
12 Scheduler, 48 Arduino e 67 HAL. Foram preservados 203 exports,
imports e o objeto de recurso. Os traces brutos coincidiram em 144
processos; os três restantes diferiram somente no contador diagnóstico
de polling idle tratado pelo normalizador anterior. Os quatro cenários
diagnósticos passaram também por 16 observações adicionais e oito
controles negativos do normalizador. Os clientes Core não foram
recompilados; a DLL não foi promovida aos marcadores do provedor atual.

A [evidência textual](execucao/r02-replay-decodificadores/manifesto.json)
contém 1.986 entradas, incluindo os metadados e scripts próprios da
evidência de reordenação. O SHA-256 do ZIP é
`ba89af406ca064001accfe4a2f3dbc33e0b13afcb158d8170800f01dc8ba7368`.
Não contém C gerado, corpos SDK/terceiros, binários ou logs privados do PC.

Não há ganho de desempenho medido nesta etapa. Permanecem abertos os gates
de provisionamento/fontes/notices/licenças/CI, configurações restantes,
demais plataformas, hardware, lifecycle, precisão, desempenho sustentado
e velocidades globais. A meta integral permanece ativa.
