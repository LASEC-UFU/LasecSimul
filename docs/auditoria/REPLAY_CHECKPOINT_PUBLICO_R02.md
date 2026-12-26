# Replay do checkpoint público na receita nativa — R02/R10

O perfil sem comandos privados ganhou um overlay fechado para a receita
v8 já verificada. `native_checkpoint_update.py` compõe 23 alterações sobre
o perfil v3 de recuperação/cache/admissão, preservando o pacote-base. São
34 payloads na combinação, devido às alterações que substituem arquivos
do perfil herdado. O novo manifesto é fixado pelo carregador por SHA-256:
`872f82aae5032e5595d3620ef559e1028e088cfc2be8d86a05979113b1dee3e4`.

O overlay contém inserções/substituições e os includes próprios novos,
com hashes dos bytes anteriores e posteriores. Não guarda novamente os
corpos externos dos arquivos alterados. A normalização de CRLF é explícita;
o patch do relógio contém 68 bytes inseridos. Includes novos em unidades
nativas apontam para a árvore materializada por `@@SOURCE@@`, sem depender
do diretório privado usado pela campanha de checkpoint.

`native_owned_update.py` reconhece esse perfil separado. O bundle congela
também o novo carregador, verifica seus caminhos efetivos de importação e
preserva o perfil herdado com seus payloads/referências. O launcher usa
somente os módulos congelados, remove `PYTHONPATH`/`PYTHONHOME` do filho e
executa fora do repositório. Python, SDK de compilação, fonte/SDK/Python de
configuração e diretório de configuração continuam explícitos e externos.

O pacote original e sua cópia em outro caminho com espaços têm 1.720
arquivos e o mesmo hash de manifesto:
`8e294c5d9c139c4a120ccc231973902ec00496e66ba7c606a23237a8ac1b0436`.
O pacote é conferido novamente depois da execução, sem receber saídas de
build ou bytecode. A receita-base e os artefatos anteriores são preservados.

## Reconstrução e validação

A conferência fechou 2.177 dependências para as 722 unidades, incluindo os
headers novos do checkpoint, dentro do pacote e do SDK declarados.

A reconstrução final `native rebuilt v4 with spaces` recompilou as 722
unidades do provedor sem reutilizar seus objetos. Passou a verificação de
um comando de compilação bem-sucedido por unidade, fontes/dependências e
link, configuração nova dos seis headers e replay dos geradores. O overlay
materializou os bytes fixados após expansão dos tokens. A DLL resultante
tem SHA-256
`8e80568a2f1cddec59c0df009f00a55906dee5b115f252122fd0f4681ebe6524`.

`verify_native_owned_build.py` reconhece a combinação e exige os 205
exports/ordinais, os imports anteriores e os mesmos recursos, além de
ausência dos nomes `LQEMU_TEST_*`. O loader executado e o carregador do
checkpoint congelado devem coincidir com os fontes confiáveis da revisão.

`test_rebuilt_checkpoint.py` reaplicou à DLL reconstruída os 160 processos
do corpus que usam o provedor público normal, e todos passaram. São 146 comparações de
estado e RAM (incluindo oito execuções com variáveis privadas definidas)
e 14 guardas de exceção/stack/vetor. Exige igualdade com a composição de
referência, RAM de 128 KiB, registradores/xPSR, relógio/fase e trace MMIO,
além de encerramento com RCU drenado. Os casos de tabelas malformadas,
ausência e mutantes permanecem nas campanhas próprias; não são contados
como execuções dessa DLL normal.

O [manifesto da evidência](execucao/r02-checkpoint-recipe/manifesto.json)
registra 220 entradas textuais, incluindo o overlay, ferramentas próprias,
metadados da reconstrução e logs funcionais. Não contém corpos externos
do SDK, DLLs, stdout de compiladores nem telemetria privada do PC. SHA-256:
`e6243c800002c26c28df27a09b5ba127615c4dadc18d31cb0496f8cd865b3c11`.

Passaram 17 controles de recusa antes da compilação do provedor: 11 do
bundle e seis do overlay, incluindo corrupção do carregador novo, patch,
manifesto herdado/payload, fuga de diretório e patch com hashes recalculados.
As recusas preservaram os pacotes e não invocaram compilador.

## Tentativas de desenvolvimento

A primeira execução parou depois da configuração: o SDK original tinha
221 arquivos extras de cache Python, sem arquivos declarados ausentes.
Os 17.970 arquivos declarados passaram nos hashes. Uma cópia isolada de
733.096.338 bytes foi criada só com esses arquivos; o SDK original não foi
limpo ou alterado. A execução seguinte foi cancelada para melhorar a
representação CRLF do overlay, antes de compilar unidades do provedor.

Outra execução parou na conferência de dependências: `cputlb.c` não
localizava o novo header. Corrigiram-se os includes para a árvore de
fontes materializada e passaram os probes das oito unidades alteradas,
usando os comandos da receita. Essas tentativas não são aceites; fontes
diagnósticos alterados nelas não são reutilizados no build final.

O build final usa um compilador por vez, `PYTHONDONTWRITEBYTECODE=1` e uma
área nova de configuração sem espaços. Pacote e saída nativa têm espaços.
Configuração inclui seus próprios probes de compilador; não se afirma que
as tentativas anteriores não executaram esses probes.

## Comandos e limites

```text
python -B native_checkpoint_update.py --packet V8 --base-update PERFIL_V3 --native SDK_NATIVE_REPORT --campaign PUBLIC_CHECKPOINT_REPORT --output PERFIL_V4
python -B native_owned_bundle.py pack --packet V8 --update PERFIL_V4/owned-update.json --output BUNDLE
python -B BUNDLE/rebuild.py verify
python -B BUNDLE/rebuild.py build --sdk-root SDK --output SAIDA --jobs 1 --generator-python PYTHON_GERACAO --configuration-source-root FONTES_CONFIG --configuration-sdk-root SDK_CONFIG --configuration-python PYTHON_CONFIG --configuration-work-root CONFIG_SEM_ESPACOS
```

O preparador aceita a referência fechada revisada; não é um carregador de
substituições arbitrárias. A expansão e o build do bundle não precisam
ler os diretórios das campanhas de checkpoint que forneceram a referência.
Isso não prova independência de todos os caminhos lidos pelo runtime
Python/SO nem uma imagem de CI limpa. SDKs/fontes/notices, distribuição e
rebuild independente em outro ambiente continuam com seus gates.

Esta entrega também não aceita tempo futuro no Scheduler, amplia grants
ou mede IRQ100k. Reserva integral/aceitação atômica/lotes, velocidades e
observação global FPGA/CLP/áudio/gráficos, plataformas/fidelidade, lifecycle
e RSS/soak permanecem na meta integral da auditoria.
