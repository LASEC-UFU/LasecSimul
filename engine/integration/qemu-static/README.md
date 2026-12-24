# Perfil estático: substituir a infraestrutura dentro do QEMU

O [perfil checked Xtensa no Core](../../../docs/auditoria/XTENSA_CHECKED_CORE_R06.md)
é gerado por `test_tcg_xtensa_run.py --checked-provider` com os pré-requisitos
owned/retire/direct/instance. Gera DLL privada com relógio racional e RCU
adiado até start; o relatório de build não equivale ao aceite funcional.
`test_xtensa_checked.py` verifica sessão/loader e `test_xtensa_core.py`
exercita o circuito real e a regressão Core. Todos exigem saída nova;
não recompilar na referência aceita. O perfil é um core 0/boot por processo,
com módulo fixado após ativação, sem restart/unload aceito.

A mesma receita agora publica o [serviço reutilizável Xtensa](../../../docs/auditoria/XTENSA_SERVICO_CORE_R06.md)
para um core 0, com frequência fixa. `test_xtensa_service.py` exercita épocas
na sessão real do Core; `test_xtensa_service_core.py` verifica três firmwares
por circuito e repete as regressões; `analyze_xtensa_service.py` valida os
hashes e arquiva somente evidência textual. Reutilizar firmware não autoriza
repetir o bootstrap nativo nem descarregar o módulo depois de ativar.

O [perfil de dois núcleos/RAM coerente](../../../docs/auditoria/XTENSA_DOIS_CORES_R06.md)
usa a mesma receita com vistas de um RAMBlock por backing integral. O opt-in
`--separate-shared-control` cria somente um controle negativo, não um provider
funcional aprovado. `test_xtensa_dual.py` verifica host/shared-TB/fechamento;
`test_xtensa_dual_core.py` verifica coortes no circuito e regressões;
`analyze_xtensa_dual.py` publica a evidência textual vinculada por hashes.

`--seal-qom-instances` inclui a retirada da sentinela estática anônima de
physmem e fecha a admissão de instâncias QOM depois de zerar vidas e
finalizações pendentes. Os hooks centrais cobrem objetos sem pai e embutidos;
o registro só libera seu mutex quando não há outras operações. A fixture
mantém um órfão e pausa seu callback de liberação em outra thread para testar
as retomadas. `analyze_tcg_qom_instances.py` audita esse domínio, inclusive
as 11 falhas de realização. A tabela de tipos e outros registros continuam
vivos; essa opção ainda não autoriza unload/restart nem promoção pública.

`--retire-qom-roots` fecha as árvores pública/interna de contêineres QOM
após máquina/reset. Confere a posse de todos os nós antes de modificar caches,
recusa tipos/propriedades/referências inesperados e libera filhos antes dos
pais sem finalização recursiva da árvore. Os accessors ficam fechados depois
da operação; a tabela de tipos permanece disponível. A fixture profunda usa
128 níveis, `--qom-public-only` cobre ausência da raiz interna e
`--qom-native-tree` cobre a árvore mínima do bootstrap. Os probes são
sequenciais para isolar cada recusa. `analyze_tcg_qom_roots.py` audita esses
casos, as 11 falhas de realização e os controles negativos. Outros objetos,
tipos/raízes, adoção pública e recriação/unload seguem pendentes.

`--integrate-roots` compõe a sequência de raízes no próprio
`lq_tcg_arm_runtime_close()`. Os recibos de shutdown/join ficam no estado
do runtime para retomar um close bloqueado por pins externos sem reenviar
pedidos à thread de I/O encerrada. A fixture apenas devolve referências e
observa frees/joins; não dirige as fases. `--caller-fiber` cobre um chamador
já convertido em fibra. `--runtime-failure` também retira as raízes nas
11 falhas de realização cobertas. `--failure-matrix` reutiliza um único
binário para os estágios 0–11 nos dois relógios, em processos independentes.
O caminho vazio exige os recibos nativos de I/O concluído e RCU ainda aberto;
uma primeira retirada depois do encerramento de RCU é recusada. O auditor
`analyze_tcg_failed_roots.py` confere também os arquivos estáticos explícitos
e seus membros thin. Ainda faltam promoção da DLL, outras raízes/tipos,
falhas fora desses pontos e recriação/unload. O auditor anterior preserva
o histórico da integração que cobria apenas o fechamento anterior nos erros.

`--retire-reset-root` usa a implementação própria `reset-container-owned.c`
e encerra o singleton de reset após retirar a máquina. O callback nativo
de ROM só é removido com lista vazia, identidade/inscrição exatas e sem
pins, filhos ou reset ativo. A raiz e o callback são liberados; o array é
devolvido à GLib. A fixture confere a ordem dos callbacks, reset recursivo,
referências emprestadas e bloqueio de chamadas tardias. O auditor
`analyze_tcg_reset_root.py` mantém esse aceite separado de adoção pública,
limpeza das demais raízes/tipos e recriação/unload.

`test_tcg_arm_machine.py --retire-machine` acrescenta a retirada terminal da
máquina privada, três contêineres, barramento padrão e acelerador, após a
conclusão de RCU/TCG e a liberação das regiões. Confere todas as referências
antes de modificar objetos, remove o registro nativo de reset do barramento,
limpa o cache de `qdev_get_machine()` e bloqueia getters após o fechamento.
`analyze_tcg_terminal_machine.py` audita a matriz e os controles negativos.
Raízes/tipos QOM, bootstrap parcial, adoção pública e recriação/unload seguem
fora desse aceite privado.

O probe privado `test_tcg_arm_machine.py --retire-regions` inclui a retirada
dos espaços/vistas e, após parar o runtime, finaliza as regiões globais de
memória e I/O. `physmem-global-regions-retire.inc` confere os dois objetos
antes de modificá-los, exige a thread original/BQL, recusa pins QOM e limpa
os ponteiros globais antes dos dois frees. A composição preserva o physmem
aceito e congela fontes, dependências e objetos efetivamente ligados.
`analyze_tcg_global_regions.py` audita a matriz nativa e seus controles
negativos. Isso ainda não libera máquina, barramento, acelerador ou tipos
QOM, nem autoriza recriação/unload ou adoção pela DLL pública.

## Entrada composta para os arquivos sobrepostos

Use `stage_mcu_profile.py <worktree>` para montar, em uma única operação,
memória/lifecycle e os perfis sem HMP, transportes/canais de migração e
persistência de snapshots. Ele calcula o resultado final das três camadas
antes de conferir/gravar arquivos, aceitando somente upstream, outputs já
registrados ou o resultado final exato. Uma edição desconhecida em qualquer
arquivo impede a gravação de todo o plano. Isso é preflight do plano inteiro,
não uma garantia de rollback se o sistema de arquivos falhar durante escrita.

`--check` recompõe e exige que todos os arquivos instalados sejam exatamente
os esperados, sem gravação ou aceitação de versões intermediárias. O manifesto
`.lqemu-mcu-profile.json` registra commit, fontes do projeto e outputs.
Na composição atual, o perfil contém 134 outputs e 71 entradas de exclusão.
O conteúdo instalado em `system/memory.c` agora vem integralmente de
`memory-runtime.c`, com suas 26 inclusões próprias enumeradas nesse fonte.
O compositor instala esses bytes diretamente; os recortes históricos de
implementações de memória saíram do plano atual. Outros cabeçalhos e backends
de QOM/memória ainda são dependências externas pendentes. A fronteira pública
agora usa `include/exec/memory.h`, `lqemu-memory-{types,api,inline}.h` e
`address-spaces.h` próprios. `memory-internal.h` e os templates de load/store
continuam identificados como dependências externas.
`no-dirty-bitmap.c` não registra handlers VMState,
não aloca estado e recusa mapeamentos não vazios; um mapeamento vazio é aceito.
Isso não remove as APIs gerais de bitmap do subsistema de bloco.
Registro/clock/AIO/UART/sockets e os demais estágios independentes continuam
como pré-requisitos do build completo; esta entrada compõe os arquivos que
as três exclusões compartilham com memória/lifecycle.

`profile_staging_test` confere preflight sem escritas em conflito tardio,
completude do modo check e aceitação de upstream/outputs conhecidos.
`verify_mcu_profile.py` cruza a recomposição, 109 outputs compilados, exclusões,
inventário e hashes de DLL/executável/Core. Ele reutiliza a evidência funcional
anterior apenas para binários idênticos; não anuncia nova campanha de execução.
`--dirty-bitmap <controle.json>` acrescenta a conferência da rejeição QMP,
dos parâmetros preservados e da ausência do fonte antigo no inventário.
Resultados em `results/2026-12-18-mcu-profile{,-reproduction}.json`.

Uma reprodução a partir dos objetos Git locais, sem checkout e sem manifestos
intermediários, produziu o mesmo manifesto e os mesmos 60 outputs. Isso prova
o staging desse conjunto, sem afirmar uma compilação integral em máquina nova.
Os instaladores individuais abaixo permanecem úteis para investigação de
etapas históricas; prefira a entrada composta ao atualizar o perfil atual.

## Perfil sem persistência de snapshots

`stage_no_snapshot.py` é aplicado depois do perfil sem transportes. Exclui
`migration/channel-block.c`, sua inclusão em savevm, persistência de snapshots,
jobs de snapshot e o helper síncrono agora sem consumidores. As fronteiras
save/load/delete e os comandos correspondentes reportam erro explícito antes
de criar jobs ou abrir arquivos. As fronteiras de persistência Xen também
foram retiradas; registro/stream de VMState continuam na implementação antiga.

O manifesto `.lqemu-no-snapshot.json` registra os fontes e as saídas; reaplicar
produz o mesmo resultado e recusa modificações desconhecidas. Como ele altera
`migration/meson.build`, mantenha-o por último: não reaplique o estágio anterior
isolado por cima desse arquivo. Use a composição em uma árvore apropriada.

`test_no_hmp.py --no-migration --no-snapshot` cobre recusa de `-loadvm`, comandos
save/load/delete via QMP e ausência de jobs depois das tentativas, junto dos
controles de execução/migração anteriores. `verify_no_snapshot.py` confere os
fontes compilados, ausência do canal/cabeçalho, exclusão de parser/jobs de
snapshot, 56 comparações, seis recargas e executa os seis casos GDB. Evidência
em `results/2026-12-18-no-snapshot.json`. O perfil continua com 723 objetos:
uma unidade saiu e a unidade própria de rejeição entrou.

## Perfil sem transportes de migração

Depois de `stage_no_hmp.py`, aplique `stage_no_migration_transport.py` por
último. Ele exclui `migration/{exec,fd,socket,file,tls,channel}.c` das listas
Meson e substitui os cabeçalhos exec/fd/socket/channel por declarações
independentes. Os cabeçalhos compatíveis de arquivo/TLS permanecem. A unidade própria não abre
sockets, descritores ou subprocessos: reporta indisponibilidade. Os pontos
de início/recuperação/postcopy e a entrada CLI são recusados antes de alterar
o estado da migração. O restante da máquina de estados e de VMState continua
ligado, incluindo multifd, snapshots e canal de bloco; isso não constitui
exclusão completa de migração. Fronteiras retidas que reportam erro fazem isso
explicitamente; os caminhos internos sem retorno de erro abortam caso sejam
alcançados após a proibição de início, em vez de simular sucesso assíncrono.

O manifesto `.lqemu-no-migration-transport.json` confere entradas/saídas e
reaplicação; após esse passo, não reaplique o instalador sem HMP isoladamente
sobre `migration/meson.build`. Para refazer o perfil, preserve a composição e
use uma árvore apropriada. Arquivos com alterações não registradas são recusados.

`test_no_hmp.py --no-migration` confere CLI, 13 recusas QMP, estado de migração
vazio e controles preservados. `verify_no_migration_transport.py` exige fontes
ausentes no inventário, cabeçalhos próprios compilados, 56 comparações de firmware,
seis recargas e executa os seis casos GDB. `--qmp` também exige a campanha de
117 comandos de ação preservados. O resultado inicial de três transportes
está em `results/2026-12-18-no-migration-transport.json` (726 objetos).
O perfil atual, com arquivo/TLS/channel excluídos, está em
`results/2026-12-18-no-migration-channels.json`: **723 objetos ligados**.

## Formatação de diagnóstico

`stage_hexdump.py <worktree>` instala `hexdump.c` próprio em `util/hexdump.c`;
o manifesto `.lqemu-static-hexdump.json` recusa modificações desconhecidas e
registra a origem da substituição. Preserva formato, espaços dos agrupamentos,
append em strings, offsets e coluna ASCII. Não consulta relógios nem altera
execução de CPU/periféricos.

`test_hexdump.py <build> --output ...` compara a implementação original e a
instalada com o mesmo modelo independente: 502.178 verificações por versão.
O fixture usa a DLL GLib para inicialização TLS normal; a DLL de produção QEMU
continua estática. `verify_hexdump.py` cruza contratos, fontes instalados,
inventário real e as 56 execuções diferenciais. O escopo é somente o formatador,
sem aprovação geral das dependências do LQEMU.

## Perfil sem console HMP

`stage_no_hmp.py <worktree>` compõe os patches de memória/lifecycle e deve ser
aplicado por último nos arquivos compartilhados. Remove das listas Meson os
fontes dedicados a HMP, seu parser e suas tabelas; recusa o console interativo
e `human-monitor-command` com erro explícito. QMP e seu núcleo de monitor
permanecem nesta etapa. O GDB conserva controle de execução/memória, mas não
cria um terminal HMP e responde `qRcmd` como operação não suportada.

`stage_mmio.py` agora expõe `payloads_mmio()` para essa composição. Não reaplique
o instalador de memória isolado por cima do perfil sem HMP: ele recusará os
arquivos sobrepostos; use o compositor. O manifesto `.lqemu-no-hmp.json`
registra entradas/saídas e a lista de exclusões; a seleção usa a árvore Git
original e continua idêntica nas reaplicações.

No build Windows medido, 20 fontes HMP antes ligados e dois stubs deixaram
a ligação; duas unidades próprias fornecem a recusa explícita e a seleção de
CPU ainda utilizada pelo QMP/NMI. O cabeçalho HMP próprio contém somente as
declarações necessárias a arquivos mistos ainda ligados. **Não se trata da
remoção completa do monitor/QMP nem de todas as funções HMP em arquivos mistos.**

`test_no_hmp.py` confere recusa do console e de comandos HMP via QMP, preservando
capabilities/status/reset/quit. `scripts/test-stm32-gdb.mjs --no-hmp` confere que
um comando de monitor recusado não impede o passo seguinte nem escrita/leitura
de RAM. `verify_no_hmp.py` exige inventários antes/depois, fontes compilados,
56 comparações de firmware, seis recargas, os 117 comandos QMP e executa o GDB
real. Evidência em `results/2026-12-18-no-hmp.json`: **728 objetos**, contra 748.

Ao regenerar o build no MSYS2, mantenha os diretórios relativos (`.` e
`../src-module`) e passe `-Dprefix=C:/qemu -Dwerror=false` sem conversão MSYS de
argumentos ao Meson. Caminhos absolutos com separadores Windows na configuração
podem mudar os nomes dos cabeçalhos de trace gerados. O `ninja` normal precisa
da conversão de caminhos MSYS; não propague a exceção de conversão para ele.

O destino é a biblioteca no Core. Estes arquivos substituem componentes da
compilação MCU usando implementações novas GPL-3.0-or-later. O QEMU de referência
continua inteiro. Cada substituição deve ser compilada na árvore de desenvolvimento
e validada com a DLL e os firmwares reais, além dos testes isolados.

O primeiro componente é o registro de inicializadores. O motor em
`../../core/src/init_registry.c` usa armazenamento da instância, fases e ordem
de registro. A camada `module.c` e `include/qemu/module.h` atende aos chamadores
da compilação estática. Não há carregador DSO; a compilação falha se módulos
dinâmicos estiverem habilitados. O limite de 4096 registros produz erro de partida
se excedido. `lqemu_static_registry_count()` permite medir o número real na DLL.

`stage.py <worktree>` escreve os dois substitutos e o cabeçalho do motor em uma
árvore QEMU preparada. Use uma worktree própria: o script recusa sobrescrever
modificações não registradas. `.lqemu-static-registry.json` registra o commit de
base e os hashes das fontes e dos arquivos instalados. O `util/module.c` resultante
é gerado exclusivamente das fontes novas, sem o texto do arquivo substituído.

Para o protótipo P5, configure a árvore com o perfil estático documentado em
`../inproc/README.md`, compile com `ninja -j6`, e ligue a DLL com `mkdll.py`. O
ligador produz `lqemu.map`. Depois salve `ninja -t deps` em `deps.txt` e execute:

```
python engine/integration/inproc/library_inventory.py <build> <src> \
  --extra-source lqemu-dll.obj=<src>/system/lqemu-dll.c \
  --extra-depfile lqemu-dll.obj=<build>/lqemu-dll.d --output <inventario.json>
```

Esse inventário usa os objetos ligados, `compile_commands.json` e as dependências
reais do compilador. Inclui hashes e identificadores SPDX encontrados; entradas
sem origem e código gerado permanecem explícitos para revisão. Ele não transforma
a presença de alguns arquivos próprios em aprovação de distribuição: as outras
dependências listadas em `../inproc/REPLACEMENTS.md` ainda precisam ser tratadas.

## Sockets do hospedeiro no perfil Windows

`stage_sockets.py <worktree>` substitui `util/qemu-sockets.c` por `sockets.c`
próprio, GPL-3.0-or-later. O manifesto `.lqemu-static-sockets.json` registra
commit, entrada e saída; o instalador recusa alterações desconhecidas e não
reescreve arquivos iguais. Não instala uma versão POSIX.

O serviço implementa endereços, TCP IPv4/IPv6/dual stack, UDP, sockets Unix
nativos do Windows, faixas de portas e descritores. Mantém a formatação URI
anterior, inclusive sua apresentação de IPv6. Agora rejeita opções desconhecidas
e portas numéricas fora do intervalo; falhas de validação não fecham descritores
numéricos emprestados. Um caminho Unix existente só é removido se for um ponto
de reparsing AF_UNIX, preservando arquivos comuns. Descritores nomeados continuam
delegados ao monitor por declarações opacas; o monitor permanece na DLL.

`test_sockets.py <build> --reference --output ...` compila o fonte upstream
preservado e executa o mesmo fixture contra os objetos reais. Sem `--reference`,
use `--strict` para incluir as verificações adicionais da implementação própria.
O runner usa depfiles próprios, sem sobrescrever os de produção. Os contratos
incluem dados bidirecionais, keepalive, dual stack, UDP com bind local, Unix com
reuso/cleanup, faixa ocupada, clone profundo e 100 ciclos sem aumento de handles.

`verify_sockets.py` cruza esses relatórios, manifesto, inventário compilado,
56 execuções diferenciais, seis recargas e AIO com sockets reais. Também executa
as cinco regressões do GDB do guest com a DLL/Core informados. A evidência medida
está em `results/2026-12-18-sockets.json`. Isso aceita somente essa substituição
no perfil Windows; memória, migração, monitor e as demais dependências continuam
pendentes. Não há promoção de binários nem alegação de ganho de desempenho.

`verify_registry.py` cruza os hashes instalados com o inventário, carrega a DLL
para medir os callbacks e exige a campanha diferencial completa, com execução
em fibra confirmada e partidas no tempo zero. O estado medido está em
`results/2026-12-17-registry.json`: o perfil compilou, registrou 216 callbacks e
passou nos funcionais, mas o diferencial de duas placas continua variando também
na referência. **O verificador rejeitou o aceite; a DLL não foi promovida.**

## Ponte experimental de relógio

`stage_clock.py <worktree>` instala `time.c`, a ponte `icount-rational.inc` e os
hooks no TCG. O manifesto `.lqemu-rational-clock.json` registra os hashes e o
script recusa alterações desconhecidas. Ative com
`LASECSIMUL_LQEMU_CLOCK=rational`; o padrão continua sendo o relógio anterior.
A fila de timers antiga permanece, assim como sua fronteira de ns.

`stage_uart.py <worktree>` requer essa ponte e liga o motor independente
`signal/src/uart.c` à transmissão real da USART STM32. Ative somente para
desenvolvimento com `LASECSIMUL_LQEMU_UART=rational`; a duração dos quadros e
os timers TX passam a usar o clock/divisor exatos, conservando a fase entre
quadros consecutivos. O timer antigo ainda recebe o prazo arredondado para ns.
`LASECSIMUL_LQEMU_UART_TRACE=<arquivo>` registra quadros e bordas JSONL.

`verify_uart.py` cruza o inventário, fontes instalados, DLL/Core/firmware,
seis recargas com trace e o diferencial completo do modo padrão. Recalcula
bordas e prazos por frações racionais e reconstrói a saída do firmware.
O resultado histórico `results/2026-12-18-uart.json` valida apenas o TX, antes
da migração do fio/RX. O passo seguinte está em `results/2026-12-18-uart-wire.json`:
o adaptador STM32 passou a usar o mesmo motor no fio e relógios racionais nas
amostras RX; a USART calcula também seus intervalos de recepção/IDLE com o
divisor exato. `--adapter ... --observer ...` verifica o artefato do adaptador
e 56 comparações com/sem analisador, além das 56 comparações do modo padrão.
O transporte ABI 3.13 não carrega fase e é recusado no modo racional, que segue
pelas bordas. O passo `results/2026-12-18-uart-paced.json` acrescenta break no
fio e cadência racional do monitor, com pressão de fila e atraso de despacho.
`--paced-firmware ... --paced-legacy ... --paced <relatório>` (repetido para
0/1/1,5/2/2,5/3) valida a soma de ciclos no firmware contra BRR, cruzando os
mesmos adaptador/Core/DLL. Isso não mede velocidade efetiva nem implementa
SBK do STM32. Outros casos de reconfiguração/recepção ainda estão pendentes;
o modo continua desligado por padrão e sem aceite completo.

O script também corrige idle warp enquanto todas as CPUs estão paradas: o
laço de E/S podia adiantar 5 ms antes da primeira instrução. CPUs retomadas em
WFI continuam elegíveis. `LASECSIMUL_RX_TRACE=<arquivo>` habilita os instantes de
recepção e arquivos `.warp-<pid>` para diagnóstico; sem a variável não há I/O.

A campanha `../../benchmarks/results/2026-12-17-stopped-warp-fixed-differential.json`
tem 56 execuções: as duas placas ficaram repetíveis e iguais entre os relógios,
mas os três casos de uma placa ainda diferem entre eles. **Não há aceite do
relógio racional.** Autoteste com recarga, HAL e regressões diretas de GDB passaram.

## Notificações próprias

`notify.c` e `include/qemu/notify.h` implementam as duas famílias de listeners
com armazenamento intrusivo, sem alocação ou travas internas. A ordem é a inversa
do registro; callbacks podem remover e liberar o próprio listener. A família
com retorno interrompe a chamada no primeiro erro e encaminha `Error **`.
Listeners futuros devem permanecer vivos até sua chamada, como exige o contrato
dos chamadores existentes. A serialização pertence ao chamador.

`stage_notify.py <worktree>` instala as fontes novas e registra seus hashes em
`.lqemu-notify.json`. A versão instalada do cabeçalho mantém um include de
`qemu/queue.h` (BSD), necessário aos chamadores que recebem essas macros por
inclusão indireta. Os testes independentes não usam esse include nem QEMU.

`verify_notify.py --inventory ... --source ... --dll ... --differential ...
--output ...` exige hashes correspondentes, ausência de entradas mais recentes
que os objetos, dependências do objeto extra da DLL, 56 execuções controladas e
linhas idênticas. O verificador recompõe a igualdade a partir das linhas; um
campo `passed` isolado não basta. Seu escopo é somente essa substituição.

## Bitmap e spin hint próprios

`stage_bitmap.py <worktree>` instala o motor `core/src/bitmap.c`, seu cabeçalho,
a camada de contratos `bitmap.c` e `include/qemu/processor.h` próprio. O último
usa instruções/intrínsecos do compilador para a espera curta e uma barreira de
compilador. O cabeçalho `qemu/bitmap.h`, LGPL-2.1-or-later, permanece; quem foi
substituído é o fonte GPL-2.0-only `util/bitmap.c`.

Os bitsets não alocam. Operações em intervalos preservam os bits externos; as
atômicas usam RMW sequencialmente consistente. A camada conserva o contrato de
AND/ANDNOT do cabeçalho existente, cujo retorno também observa o padding físico.
O motor próprio considera somente os bits válidos ao calcular seu retorno.

`test_bitmap_reference.py <objeto-antigo> --qemu-build <build> --output <json>`
renomeia símbolos de uma cópia do objeto antigo preservado e compara com um
modelo bit a bit e o motor novo. O objeto antigo não entra na DLL. O teste
registra um defeito antigo da limpeza não atômica: quando o intervalo atravessa
palavras, sua máscara inicial pode deixar bits finais intactos. A versão própria
limpa todo o intervalo; o único chamador atual no QEMU limpa um bit, caso conferido
em todas as posições. O teste não exige reproduzir esse defeito, e o diferencial
de firmware continua exigindo igualdade exata das linhas.

Os testes originais de bitmap do QEMU também são executados, ligando somente
os objetos test/bitmap/bitops. A ligação padrão do alvo completo de testes no
perfil P5 depende de sua indireção de logging e não é usada por esse harness.
O resultado registra os hashes dos objetos e das fontes efetivamente testados.

`verify_bitmap.py` cruza esses resultados, o manifesto, o inventário e as 56
execuções controladas. A evidência está em `results/2026-12-17-bitmap-processor.json`.
Esse aceite cobre somente os dois componentes no perfil Windows medido.

## Buffers fragmentados próprios

`iov.c` e `include/qemu/iov.h` implementam a interface de buffers fragmentados:
cópia/preenchimento, vistas, descarte reversível, vetores externos/embutidos/dinâmicos,
fatias e clonagem de descritores com as relações de sobreposição preservadas.
Operações de memória não alocam; gerenciamento de vetores dinâmicos e clonagem
alocam seus descritores. O caminho Windows de transferência usa os wrappers
existentes de sockets e continua transferências parciais, sem alocar/copiar payload.
Os sockets existentes ainda precisam de sua substituição própria na auditoria.

`stage_iov.py <worktree>` instala os dois arquivos novos e registra hashes em
`.lqemu-static-iov.json`. `test_iov_reference.py <objeto-antigo> --qemu-build <build>
--output <json>` compara os contratos com uma cópia de símbolos renomeados do
objeto antigo preservado. O objeto antigo não entra na DLL. O teste inclui um
backend controlado para transferências curtas, EINTR, bloqueio, erro fatal e EOF,
além de um backend WinSock real com sockets locais. O remetente novo encerra um
retorno zero sem progresso; o antigo repete a chamada, condição interrompida no
fixture depois de duas observações para evitar um laço infinito.

Os seis testes originais do QEMU são ligados com a implementação de memória
independente. O teste original de sockets é vazio no Windows; o WinSock próprio
confere separadamente envio/recepção, 8 KiB fragmentados, bloqueio, transferência
parcial e EOF. A evidência não aprova POSIX ou datagramas. O backend de hexdump
continua sendo o helper compatível existente do QEMU.

`verify_iov.py` exige contratos e WinSock reais aprovados, hashes correspondentes,
inventário completo e as 56 execuções diferenciais controladas. A evidência está
em `results/2026-12-17-iov.json`; o cabeçalho próprio entrou em 200 objetos.

## Campos de registradores próprios

`core/include/lqemu/field.h` fornece helpers C11 de máscara, extração com/sem
sinal e escrita de campos de até 64 bits. A extração com sinal não depende de
deslocar inteiros negativos nem de converter valores unsigned fora da faixa signed.
O teste bit a bit cobre as 2.080 combinações não vazias de posição/comprimento,
com 32 amostras por combinação, além de campos vazios e entradas fora da faixa.

`include/hw/registerfields.h` é a fachada GNU para as declarações e macros dos
modelos existentes. Preserva os identificadores, os índices por largura de
registrador, máscaras, campos compartilhados, avaliação de valor antes do storage
e os diagnósticos de constantes conferidos no compilador. Os helpers do motor
são C11 testados em MSVC/GCC; a fachada é compilada no perfil GNU do QEMU.

`stage_fields.py <worktree>` instala os dois cabeçalhos e registra hashes em
`.lqemu-static-fields.json`. A versão instalada mantém o include transitivo de
`qemu/bitops.h` (LGPL-2.1-or-later) requerido por alguns chamadores.

`test_fields_reference.py --source <src> --build <build> --reference <cabeçalho-antigo>
--output <json>` compila 60 declarações em 256 rodadas contra ambas as fachadas,
compara os checksums e confere avaliação de argumentos e diagnósticos constantes.
O cabeçalho antigo declara as macros signed de 8/16 bits, mas seus helpers
`sextract8/16` não existem nesse perfil; o teste confirma a falha antiga de
compilação e confere as macros novas contra um modelo bit a bit. O teste não
apresenta essas duas macros como equivalentes a uma implementação antiga funcional.

`verify_fields.py` cruza contratos, fontes, inventário e as 56 execuções de
firmware. Evidência: `results/2026-12-17-register-fields.json`, com cabeçalhos
próprios em 71 objetos. Esse aceite não cobre comportamento de periféricos.

## SSI e quadros SPI próprios

`signal/{include/lqemu/spi.h,src/spi.c}` aplica seleção por polaridade, callback
raw, atualização de CS e combinação síncrona das respostas. `ssi.c` liga essas
regras ao QOM, às propriedades e aos dispositivos existentes. Sem alocação no
despacho; preserva a ordem dos filhos e a combinação OR do SSI anterior.
O cabeçalho SSI existente permanece. A descrição de migração de CS permanece
como compatibilidade até a retirada da migração do perfil MCU.

`stage_ssi.py <worktree>` instala o fonte montado exclusivamente dos componentes
próprios e registra os hashes. O teste opt-in `LASECSIMUL_SSI_SELFTEST=1` cria
dispositivos QOM reais e confere 21 contratos: barramento vazio, lookup, polaridade,
callback raw, mudança de CS, combinação de respostas, endereço duplicado e remoção.
Sem essa variável não registra os tipos de teste nem cria dispositivos.

Para comparar o mesmo fixture ao SSI antigo, `--reference-contract-only` monta
uma versão **somente de teste**, com o fonte antigo mais o fixture. O manifesto
marca essa condição; `verify_ssi.py` a rejeita como substituição. Preserve esse
executável separado e volte a executar `stage_ssi.py` sem a opção antes de
compilar/ligar a candidata. `test_ssi_contracts.py` compara os dois executáveis
instrumentados, registra hashes e encerra apenas seus processos após a coleta.

`stm32-spi-library-diff.mjs` compara três linhas completas de firmwares existentes
SPI byte a byte, DMA-WFI e HAL. A campanha complementar não inclui instrumento de
display nem representa um benchmark de desempenho. A campanha geral de 56
execuções continua exigindo os quatro casos UART, início zero e fibra confirmada.
`verify_ssi.py` cruza os dois resultados, contratos, fontes e inventário. Evidência
em `results/2026-12-17-ssi.json`; o aceite não conclui o motor de sinais ou os gates
gerais da biblioteca e não aprova migração, contenção elétrica ou distribuição.

## Política própria de ações de ciclo de vida

`runstate-action.c` e `include/sysemu/runstate-action.h` substituem os componentes
incompatíveis da seleção de reboot, shutdown, panic e watchdog. A política padrão
continua reset/poweroff/shutdown. Somente opções presentes alteram seu estado;
o callback de watchdog vê reboot/panic atualizados antes do shutdown, e seus
efeitos em outras políticas permanecem. Não usa o parser antigo de opções.

`stage_actions.py <worktree>` instala os dois arquivos e registra hashes.
`test_actions_contracts.py --source <src> --build <build> --output <json>` compara
as 1.792 combinações de flags/valores contra os componentes antigos obtidos de
HEAD em arquivos temporários, fora da DLL. O watchdog de teste confere ordem,
encaminhamento de `Error **` e preservação de efeitos do callback.

`test_actions_qmp.py --reference <exe> --candidate <exe> --output <json>` executa
117 comandos por binário via QMP TCP local: capacidades, flags de ações, reset,
estado e quit. Todos os processos do teste são encerrados por seu próprio handle.
Isso testa a compatibilidade de desenvolvimento com QMP; não mantém monitor/QMP
como requisito da arquitetura final MCU.

`verify_actions.py` exige contratos, QMP real, inventário e as 56 execuções
diferenciais. Evidência: `results/2026-12-17-actions.json`. Esse aceite não é uma
prova de descarregamento seguro da DLL: a thread RCU e recursos do TCG continuam
pendentes e o Core ainda conserva o módulo carregado após a recarga.

## Saída cooperativa da fibra

`stage_fiber_exit.py <worktree>` aplica hooks sobre o laço P5 de referência
compatível e registra hashes em `.lqemu-fiber-exit.json`. Não é uma troca de
licença dos fontes existentes: acrescenta a saída cooperativa da vCPU. O Core
descobre a exportação opcional `lqemu_vcpu_prepare_stop`; versões antigas da DLL
continuam aceitas. A saída acontece somente ao retomar na thread dona, antes
do shutdown do laço de E/S. O registro de leitor e o notifier RCU da vCPU são
removidos; a thread de callbacks RCU continua viva.

`stm32-fiber-exit.mjs` e `verify_fiber_exit.py` conferem seis recargas, pausa,
encerramento da sessão, identidade dos binários e o diferencial completo. A
evidência está em `results/2026-12-17-fiber-exit.json`. Nenhum destes testes
aprova descarregamento do módulo ou liberação integral de TCG/RAM.

## Propriedade e saída experimental de RCU

`stage_rcu_exit.py <worktree>` compõe a integração de fibra com os hooks em
`util/rcu.c` e `system/lqemu-dll.c`, preservando as licenças upstream. Não é uma
reescrita ou retirada de RCU. O script usa `payloads()` de `stage_fiber_exit.py`
para gerar uma composição reproduzível e registra tudo em `.lqemu-rcu-exit.json`.
Execute esse compositor por último; os arquivos sobrepostos passam a pertencer
ao manifesto composto e o staging antigo recusa sobrescrevê-los silenciosamente.

O loader e a entrada principal da DLL usam threads diferentes. O leitor do
loader é removido por `lqemu_set_fiber` e o principal registra seu próprio leitor.
A marca TLS detecta registro duplicado e remoção indevida. Ao sair, a entrada
principal remove seu leitor. A thread de callbacks é joinable no perfil Windows
de biblioteca; por padrão continua viva como antes.

Com `LASECSIMUL_LQEMU_RCU_STOP=1`, o encerramento verifica a quiescência da vCPU
e a ausência de leitores externos, pede drenagem e aguarda a thread terminar
sem segurar a BQL. A fila inclui callbacks que publicam novos callbacks. A junção
é recusada se houver leitores fora de sua propriedade. Publicação depois do
join dispara uma asserção de lifecycle, não uma fila silenciosamente abandonada.
`LASECSIMUL_LQEMU_RCU_SELFTEST=1` injeta 128 callbacks em cadeias recursivas e
confere sua conclusão antes do join. Os dois flags são de desenvolvimento.

`verify_rcu_exit.py` exige o fixture com os flags ativos, seis recargas e 31
verificações, a campanha diferencial completa, Core/DLL correspondentes e os
fontes/inclusões do manifesto composto. Evidência em
`results/2026-12-17-rcu-exit.json`. Isso não aprova todos os produtores tardios,
teardown de dispositivos, liberação de TCG/RAM, `atexit` ou `FreeLibrary`.

## Cache executável TCG experimental

`stage_tcg_exit.py <worktree>` compõe `payloads_rcu()` com três hooks novos:
preparação em `tb-maint.c`, retirada de JIT em `tcg.c` e liberação em `region.c`.
Preserva as licenças upstream e registra a composição em `.lqemu-tcg-exit.json`.
Execute esse compositor por último quando usar essa variante; scripts anteriores
recusam sobrescrever os arquivos compostos sem reconhecer seus hashes.

O callback opcional de preparação roda depois da checagem de leitores RCU e antes
da drenagem. Invalida caches de saltos, hash/tabelas de TBs e regiões pelo caminho
normal de flush. Depois do join, as árvores precisam estar vazias. A interface
JIT recebe a notificação de unregister, seu ELF auxiliar é liberado, e o Windows
libera a reserva executável inteira com `VirtualFree(..., MEM_RELEASE)`. As
referências de código dos contextos são limpas. A liberação exige os flags RCU
e TCG juntos; não ocorre no modo padrão nem só com o flag TCG.

`stm32-fiber-exit.mjs` cobre as quatro combinações de opções (17, 23, 31 e 39
verificações nos respectivos fixtures). `stm32-library-memory.mjs` mede privada,
working set e threads por partida/parada em um mesmo Core. A referência também
usa RCU join, isolando a mudança do cache de código. Os logs de cada candidata
confirmam os bytes liberados; a queda de privada observada é conferida pelo
verificador, além da medição de crescimento residual entre instâncias.

`verify_tcg_exit.py` exige inventário, hashes de Core/DLL, campanha diferencial
completa, matriz de opções, lifecycle e as duas campanhas de memória. Evidência
em `results/2026-12-17-tcg-exit.json`. No perfil medido foram liberados 128 MiB por
instância; após cinco paradas restaram cerca de 96 MiB privados, contra 738 MiB
na referência. O crescimento residual mostra que o cleanup não está completo.
O teste de GDB é o protocolo guest do QEMU; não demonstra anexação/desanexação
de um depurador nativo ao Core durante a retirada do JIT.

`stage_cpu_tcg_exit.py` acrescenta a retirada das tabelas TLB/cache de saltos por
CPU antes da drenagem RCU. Exige `LASECSIMUL_LQEMU_CPU_TCG_RELEASE=1` além das
opções de RCU e cache executável; permanece experimental e desligado por padrão.
`LASECSIMUL_LQEMU_CPU_TCG_SELFTEST=1` repete o destrutor para conferir idempotência.
`verify_cpu_tcg_exit.py` cruza os hashes, inventário, diferencial, dependências de
ativação e memória. As tabelas representam 7.864.384 bytes por instância medida;
contextos, CPU, RAM, dispositivos e módulo ainda precisam de encerramento completo.

`stage_mmio.py` compõe o encerramento acima com a primeira região de MMIO do
motor próprio: DBGMCU do STM32F405 (`LASECSIMUL_LQEMU_MEMORY=owned`). A TLB e o
mapa físico antigos permanecem. `LASECSIMUL_LQEMU_MMIO_GENERIC=1` força o caminho
genérico para testar a resolução de subpágina; ambos os caminhos exercem o mesmo
motor C11. `stm32-owned-mmio.mjs` exige firmware real, seis recargas, resultados
completos e contadores de acessos antes da liberação do mapa. O teste GDB opcional
`--owned-mmio` confere compartilhamento do banco com a CPU. `verify_mmio.py`
cruza os artefatos com inventário compilado e diferencial UART.

A ponte agora embute a imagem binária compilada do XML F405. O leitor e
`register_bank.c` instanciam DBGMCU a partir dos registros dessa imagem, sem
parsing XML em runtime. O relatório de boot identifica `descriptor=stm32f405rg`.
Use `verify_mmio.py --descriptor` para exigir que os bytes embutidos coincidam
com uma nova compilação do XML e que as campanhas confirmem essa seleção.
O mapa físico QEMU permanece necessário, assim como a configuração dos outros IPs.

`LASECSIMUL_LQEMU_STORAGE=owned` também usa `chip_memory.c` para os buffers de
flash/SRAM/CCM/system/options da placa, apresentados a RAMBlocks por uma ponte
temporária. Base/tamanho divergentes são recusados. O alias de boot continua
QEMU e compartilha a flash. O armazenamento fica retido após stop, até existir
teardown completo de RAMBlocks/dispositivos. `verify_mmio.py --descriptor
--storage` exige evidências dessas cinco regiões e da retenção explícita; não
aprova retirada da infraestrutura de memória antiga.

Na versão atual da ponte, `lqemu_storage_map` instala as seis regiões, incluindo
o alias de boot, com base/tamanho/destino do descritor. O adaptador só vincula
nomes semânticos aos objetos F405; não compara mais endereços a constantes.
O preenchimento da identidade usa os tamanhos reais das regiões. RAMBlocks,
TLB e a política ARM/MPU de execução continuam sendo os existentes.

`stage_thread_pool.py` substitui o fonte e o cabeçalho do pool de trabalho do
hospedeiro. `test_thread_pool.py` roda os seis contratos reais do QEMU com os
objetos estáticos preparados; `verify_thread_pool.py` cruza os contratos com
inventário, hashes e diferencial de firmware. O componente mantém dependências
transitórias de AIO/BHs/corrotinas. Não constitui uma implementação nova de AIO
nem prova de teardown completo do módulo.

`test_thread_pool_lifecycle.py` exercita limites, redução com fila ativa, timeout
real de aposentadoria, crescimento/recolhimento, callbacks reentrantes e 21
vidas completas do pool. No Windows mede handles em cada ciclo após aquecimento.
`verify_thread_pool.py --lifecycle <relatório>` cruza esses resultados com os
fontes e o binário já auditado; esse teste não descarrega um módulo QEMU.

`stage_aio.py` instala o fonte próprio de prontidão do Windows: eventos por
socket, espera GLib e retirada de handlers protegida por visitantes. O cabeçalho
`block/aio.h` e a implementação async/BH permanecem antigos. `test_aio.py` liga
e executa as suítes originais básica (27 casos) e concorrente (5); a candidata
passou ambas. A referência abortou no timer da suíte básica e isso permanece
registrado. `verify_aio.py` exige os 32 casos da candidata, inventário e
diferencial completo, sem converter a falha da referência em aprovação.

`test_aio_sockets.py` cobre TCP real, substituição/remoção em callbacks, 64
eventos de socket e 100 ciclos com contagem de handles. O staging também corrige
a restauração de `PROTECT_FROM_CLOSE` no helper permissivo `oslib-win32.c`.
`bench_aio_idle.py` compara executáveis do fixture em rodadas intercaladas; seu
resultado é um microbenchmark de poll ocioso, não taxa de execução de firmware.

O staging atual instala também `include/block/aio.h` próprio, com layout de
contexto novo e restrito ao Windows. Todos os dependentes devem ser recompilados;
não há compatibilidade binária com o contexto privado anterior. Use
`verify_aio.py --header` para conferir fonte/cabeçalho, inventário e os hashes do
cabeçalho registrados nos testes. `util/async.c` permanece com seu aviso permissivo.

Com `LASECSIMUL_LQEMU_MEMORY=owned` e `LASECSIMUL_LQEMU_STORAGE=owned`, DBGMCU
compartilha o barramento próprio do armazenamento. Seu estado é desmapeado antes
da liberação do banco; o backing e o barramento de RAM continuam retidos pelas
referências antigas. `verify_mmio.py --descriptor --storage --shared-bus` exige
a confirmação desse caminho nas campanhas de recarga, além dos hashes/inventário.

`LASECSIMUL_LQEMU_TLB=owned` usa a consulta física própria para obter o ponteiro
de backing no preenchimento da TLB. Exige armazenamento próprio; cruza o ponteiro
com os RAMBlocks existentes e recusa divergências. A tradução de seções e os
metadados de dirty/code/watchpoint continuam QEMU, assim como MPU/privilégio ARM.
Não é substituição completa da TLB nem uma política NX nova. O verificador MMIO
aceita `--owned-tlb` para exigir contadores de fills em flash/SRAM na campanha.

`LASECSIMUL_LQEMU_BITBAND=owned` dirige words alinhadas do bit-band de SRAM ao
barramento próprio. Stores usam somente o bit 0 do valor; atualizam os metadados
antigos de dirty/code para preservar código automodificável. Periféricos e
subwords continuam no fallback. O fixture real testa também uma escrita normal
posterior em código da mesma página; `verify_mmio.py --bitband
--bitband-reference <relatório>` exige semântica idêntica na referência e contadores
de 32 leituras/35 escritas no caminho próprio, incluindo a alteração de código.

A imagem embutida padrão é binária v2, com W1C/W1S/read-clear por registrador.
O leitor mantém suporte a v1, e o compilador recusa gerar v1 quando isso perderia
efeitos declarados. O verificador confere os bytes gerados e exige a indicação
`descriptor_format=2` no runtime quando valida a imagem nova. DBGMCU conserva
as máscaras de efeitos zeradas; os efeitos são testados no carregador genérico.

O perfil composto atual exclui também os quatro fontes multifd ligados na
configuração Windows medida. `no-multifd.c` não cria workers e a ativação QMP
é recusada antes de alterar capacidades. `verify_mcu_profile.py --multifd`
confere exclusões e o relatório de controle, junto do aceite runtime da mesma
DLL. Evidência: `results/2026-12-18-no-multifd.json` (63 outputs, 33 exclusões,
720 objetos). VMState e outros componentes de migração permanecem.

`no-qom-control.c` exclui os oito comandos externos de introspecção/mutação
QOM, preservando o modelo de objetos interno dos dispositivos. O compositor
mantém a exclusão anterior de HMP no mesmo `qom/meson.build`.
`test_no_hmp.py --no-migration --no-snapshot --no-qom` cobre as oito recusas
e status/reset/quit posteriores; `verify_mcu_profile.py --qom` cruza esses
controles com o inventário. Evidência atual: `results/2026-12-18-no-qom.json`.

O perfil também substitui `ui/ui-qmp-cmds.c` por `no-display-control.c` e instala
`include/monitor/qmp-helpers.h` independente nos três consumidores. Não há
administração de display remoto; console/input internos permanecem.
`test_no_hmp.py --no-migration --no-snapshot --no-display` cobre os cinco
comandos disponíveis neste build e controles posteriores. Recursos condicionais
VNC/DBus/screendump não tiveram aceite runtime, pois estão desabilitados.
`verify_mcu_profile.py --display` cruza a exclusão, notices e relatório QMP.
Evidência atual: `results/2026-12-18-no-display.json`.

`mcu-control.c` substitui `monitor/qmp-cmds.c`: conserva nome, pausa, retomada,
quit e negociação/registro QMP; recusa add_client antes de adquirir descritores.
`test_no_hmp.py --no-migration --no-snapshot --mcu-control-firmware <elf>`
executa três ciclos de pausa/retomada com firmware carregado e confere o nome.
`verify_mcu_profile.py --mcu-control <relatório> --control-firmware <elf>`
confere identidade do firmware, transições e exclusão do fonte histórico.
Evidência atual: `results/2026-12-18-mcu-control.json`. Runstate, backends de
bloco e a infraestrutura central de monitor ainda são dependências retidas.

No Windows, `file-win32.c` e `win32-aio.c` usam `block/mcu-file-aio.h` próprio;
`async.c` não inclui raw-aio, e `vl.c` só inclui seccomp com CONFIG_SECCOMP.
Os backends permissivos permanecem. `test_file_backend.py --exe <exe> --output
<json>` verifica cópia real de 256 KiB, origem/destino, fechamento e conclusão
nos modos threads e native/IOCP com I/O direto. `verify_mcu_profile.py --file-io`
cruza o relatório com as exclusões dos cabeçalhos e os binários atuais.
Evidência: `results/2026-12-18-platform-headers.json`; sem aceite de Linux.

`no-migration-state.c` exclui `migration/migration.c`. Retém parâmetros QOM,
estado incoming vazio e as fronteiras usadas pelos consumidores; não cria
workers ou recursos de postcopy/retorno. Os registros antigos de RAM VMState,
timers de throttle, cabeçalhos e demais partes de migração permanecem.
`test_migration_state.py <build> --output <json>` liga um fixture com os objetos
completos do MCU e verifica 151 contratos de inatividade, erro e propriedade.
`verify_mcu_profile.py --migration-state <json>` cruza fixture/objeto/DLL e a
exclusão do fonte histórico. Evidência: `results/2026-12-18-no-migration-state.json`.

O perfil atual também exclui ram/page_cache/xbzrle/cpu-throttle de migração.
`no-migration-ram.c` não registra handler RAM VMState nem cria caches ou timers
de throttle; conserva consultas de tamanho via RAMBlocks, fora do motor de
armazenamento/TLB/MMIO normal. `test_migration_state.py --ram` executa 167
verificações, e `test_no_hmp.py --no-migration --no-snapshot --no-ram-migration`
confere rejeição atômica de alteração do cache. `verify_mcu_profile.py
--ram-contracts <json> --ram-control <json>` cruza essas evidências com o build.
Evidência atual: `results/2026-12-18-no-migration-ram.json` (717 objetos).

`no-postcopy.c` substitui postcopy-ram.c por estado NONE e recusas explícitas.
`include/migration/misc.h` e `blocker.h` são declarações próprias nos consumidores
retidos; o cabeçalho central de migração ainda permanece antigo.
`test_migration_state.py --postcopy` inclui contratos RAM e totaliza 185
verificações. `verify_mcu_profile.py --postcopy-contracts <json>` cruza teste,
objeto/DLL, exclusão e proveniência dos dois cabeçalhos.
Evidência atual: `results/2026-12-18-no-postcopy.json` (717 objetos, 719 inclusões).

`no-colo.c` exclui COLO/failover e mantém estado NONE. A ativação COLO/multifd
é recusada no validador comum, incluindo propriedades de inicialização.
`test_migration_state.py --colo` inclui os contratos anteriores e totaliza
197 verificações. `test_no_hmp.py --no-migration --no-snapshot --no-colo`
confere QMP atômico, ações recusadas e startup por -global.
`verify_mcu_profile.py --colo-contracts <json> --colo-control <json>` cruza
essas evidências. Resultado atual: `results/2026-12-18-no-colo.json` (715 objetos).
Replicação em bloco/rede e o restante do registro/stream VMState permanecem.

O perfil atual exclui também o driver/lista de replicação e os módulos
colo/colo-compare/filter-rewriter de rede. `net/colo-compare.h` próprio expõe
somente cleanup sem estado. Filtros gerais e backends normais permanecem.
`test_migration_state.py --replication` verifica 203 contratos, incluindo as
classes/driver ausentes e filtros preservados. `test_file_backend.py
--no-replication` confirma recusa do driver sem nós parciais e cópia normal
posterior em threads e IOCP. `verify_mcu_profile.py --replication-contracts
<json> --file-io <json>` cruza essas evidências com a composição.
Resultado atual: `results/2026-12-18-no-replication.json` (710 objetos).

`migration/migration.h` agora é próprio, com estruturas menores e outro layout
privado. Todos os 11 consumidores devem ser recompilados; não misture objetos
anteriores. No fixture Windows, outgoing passou de 888 para 552 bytes e
incoming de 504 para 328; os parâmetros QMP padrão permaneceram iguais.
`verify_mcu_profile.py --migration-header <contratos> --header-reference
<contratos-anteriores> --header-reference-dll <dll> --header-reference-parameters
<controle-QMP-anterior>` confere layout, mesma fixture, identidade e parâmetros.
O stream legado ainda exige membros inertes de incoming, sem suporte ativo.
Resultado atual: `results/2026-12-18-migration-header.json` (710 objetos).

`memory-topology.inc` substitui somente o renderizador da vista física dentro
de memory.c, usando candidatos em ordem de prioridade e fronteiras de intervalos.
O restante do framework e seu aviso histórico permanecem. `test_memory_topology.py
<build> --output <json>` exercita mapas e despacho real; `--reference` troca
somente o objeto de memória por uma compilação upstream no mesmo runtime.
Passaram 140.169 verificações/75 snapshots, incluindo aliases encadeados, 2^64,
clipping, atributos e ROMD. `verify_mcu_profile.py --topology-contracts <json>
--topology-reference <json>` confere seleção, fonte compilado e comparação.
Resultado atual: `results/2026-12-18-memory-topology.json`; não é exclusão integral
de memory.c/MemoryRegion nem aceite de desempenho a 3,00×.

`memory-view.inc` substitui armazenamento, retenção/liberação e consolidação
das FlatViews. Usa CAS sem adquirir contagem zero e aposentadoria pela fila
RCU existente. O fixture atual inclui vista retida durante remapeamento e
quatro leitores concorrentes/128 atualizações, com mínimo de 256 ciclos por
leitor; passou nas mesmas 141.397 verificações/76 snapshots do upstream.
`verify_mcu_profile.py --view-contracts <json>` exige os contratos comparados
de topologia e a cobertura concorrente. Resultado atual:
`results/2026-12-18-memory-view.json`; restante do framework ainda antigo.

`memory-lookup.inc` substitui a busca antiga nas vistas por uma busca binária
do primeiro intervalo sobreposto. O fixture compara região, tamanho e offsets
com um oráculo linear para consultas vazias, fronteiras, lacunas, vários ranges
e extremos de 64 bits: 171.579 verificações/76 snapshots em ambas implementações.
Use `--lookup-contracts` junto a `--topology-contracts`, `--topology-reference`
e `--view-contracts`. Composição atual: 84 outputs, 65 compilados, 51 exclusões;
inventário: 710 objetos, 709 fontes, 721 inclusões. O restante de memory.c e
a integração completa ao Core continuam pendentes.

Resultado desta rodada: `results/2026-12-18-memory-lookup.json`, com 56/56
comparações de firmware, seis recargas/109 verificações, seis casos GDB,
controles básicos e 21 testes do motor. Controles opcionais ampliados de
migração não foram reexecutados para esta DLL.

`memory-publication.inc` fornece seleção da raiz compartilhável, geração,
cache e publicação RCU próprios das vistas. O fixture compara dois espaços
compartilhando vistas, dois listeners, transações aninhadas, lote vazio e
retenção de mapa antigo: 171.609 verificações/76 snapshots em candidata e
upstream. Use `--publication-contracts` junto aos contratos comparados de
topologia/vistas/busca. Composição atual: 85 outputs, 66 compilados, 51 exclusões;
inventário: 710 objetos, 709 fontes e 722 inclusões. Dispatcher físico, protocolo
RCU, listeners e partes restantes de memory.c continuam existentes.

Resultado atual: `results/2026-12-18-memory-publication.json`, com 56/56
comparações de firmware, seis recargas/109 verificações, seis casos GDB,
duas placas e 21 testes do motor. Controles ampliados e contratos anteriores
foram reexecutados para a DLL atual; não é aceite integral do LQEMU.

`memory-updates.inc` substitui diferenças entre mapas e transações. Duas
passagens lineares preservam ordem de remoções, adições/nop e dirty logging;
lotes só de eventfd não trocam o mapa. O fixture confere dois listeners de
prioridades distintas, máscaras de logging, alterações em múltiplos ranges e
eventfds: 171.748 verificações/76 snapshots em candidata e upstream. Use
`--update-contracts` junto aos contratos comparados anteriores. Composição
atual: 86 outputs, 67 compilados, 51 exclusões; inventário: 710 objetos,
709 fontes e 723 inclusões. Restante do framework/cabeçalhos ainda pendente.

Resultado atual: `results/2026-12-18-memory-updates.json`. Passaram 56/56
comparações de firmware, seis recargas/109 verificações, seis casos GDB,
duas placas, controles ampliados, contratos anteriores e 21 testes do motor.
O resultado ainda não conclui a integração ao Core ou o aceite até 3,00×.

`memory-listeners.inc` substitui associação, replay e remoção de listeners.
O fixture inclui três listeners, prioridades iguais estáveis, replay com
logging/MMIO coalescido/eventfd, re-registro e remoção idempotente/em lote:
171.899 verificações/76 snapshots em candidata e upstream. Use
`--listener-contracts` junto aos contratos comparados anteriores. Composição
atual: 87 outputs, 68 compilados, 51 exclusões; inventário: 710 objetos,
709 fontes e 724 inclusões. Funções globais de logging, filas/macros,
despacho coalescido/eventfds e restante do framework ainda existentes.

Resultado atual: `results/2026-12-18-memory-listeners.json`. Passaram 56/56
comparações de firmware, seis recargas/109 verificações, seis casos GDB,
duas placas, controles ampliados, contratos anteriores e 21 testes do motor.
Integração completa ao Core e aceite de velocidade até 3,00× ainda pendentes.

`memory-query.inc` substitui aquisição/enumeração de vistas, consultas relativas,
presença e cópia/liberação de seções. O fixture valida cópia retida após
remapeamento, quatro formatos de cópia, consultas na folha/container, atributos,
clipping, presença, parada da enumeração e mapa vazio: 171.926 verificações/76
snapshots em candidata e upstream. Use `--query-contracts` junto aos contratos
comparados anteriores. Composição atual: 88 outputs, 69 compilados, 51 exclusões;
inventário: 710 objetos, 709 fontes e 725 inclusões. RCU/QOM, demais partes de
MemoryRegion e framework/cabeçalhos ainda existentes.

Resultado atual: `results/2026-12-18-memory-query.json`. Passaram 56/56
comparações de firmware, seis recargas/109 verificações, seis casos GDB,
duas placas, controles ampliados, contratos anteriores e 21 testes do motor.
Ainda não é aceite completo do LQEMU no Core ou de velocidade até 3,00×.

`memory-eventfd-key.inc`/`memory-eventfds.inc` substituem matching/ordenação,
registros, projeção por aliases e notificações de eventfds. O fixture inclui
duplicatas, tamanho zero, filtro, big-endian, quatro sinais por MMIO real e
desativação/reativação: 172.193 verificações/76 snapshots em candidata/upstream.
Use `--eventfd-contracts` junto aos contratos comparados anteriores. Composição
atual: 90 outputs, 71 compilados, 51 exclusões; inventário: 710 objetos,
709 fontes e 727 inclusões. EventNotifiers do host, restante do dispatcher,
MemoryRegion e demais partes do framework continuam existentes.

Resultado atual: `results/2026-12-18-memory-eventfds.json`. Passaram 56/56
comparações de firmware, seis recargas/109 verificações, seis casos GDB,
duas placas, controles ampliados, contratos anteriores e 21 testes do motor.
Integração completa ao Core e aceite até 3,00× ainda pendentes.

`memory-region-state.inc` substitui refs do dono, finalização, metadata básica
e readonly/nonvolatile/ROMD. O fixture usa dois donos QOM reais, cópias de seção,
remoção do mapa e drenagem RCU, verificando finalização/destrutor uma única vez:
172.263 verificações/76 snapshots no fixture completo. Use
`--region-state-contracts` junto aos contratos anteriores. Composição atual:
93 outputs, 74 compilados, 51 exclusões; inventário: 710 objetos, 709 fontes,
730 inclusões. QOM, RAM, inicialização e demais partes do framework permanecem.

Resultado atual: `results/2026-12-18-memory-region-state.json`. Passaram 56/56
comparações de firmware, seis recargas/109 verificações, seis casos GDB,
duas placas, controles ampliados, contratos anteriores e 21 testes do motor.
Integração completa ao Core e aceite até 3,00× ainda pendentes.

`memory-coalesced.inc` substitui registros, clipping, notificações e flags de
flush do MMIO coalescido. Corrige uma omissão reproduzida no upstream: intervalo
fora do alias encerrava o replay antes de outro válido. O fixture distingue
explicitamente replay completo na candidata e `legacy-gap` na referência;
172.206 verificações/76 snapshots não significam equivalência desses callbacks.
Use `--coalesced-contracts` junto aos contratos anteriores. Composição atual:
91 outputs, 72 compilados, 51 exclusões; inventário: 710 objetos, 709 fontes,
728 inclusões. Buffer de flush e demais partes do framework ainda existentes.

Resultado atual: `results/2026-12-18-memory-coalesced.json`. Passaram 56/56
comparações de firmware, seis recargas/109 verificações, seis casos GDB,
duas placas, controles ampliados, contratos anteriores e 21 testes do motor.
O gate exige evidência específica da omissão/correção do replay; integração
completa ao Core e aceite até 3,00× ainda pendentes.

`memory-graph.inc` substitui alterações da hierarquia: inclusão/remoção,
prioridades, movimento, enable, tamanho, alias offset e unmergeable. Casos novos
validam desempate por ordem recente, fallback, aliases encadeados/contagens,
movimentos, noops e tamanhos zero/2^64. Fixture completo: 172.246 verificações/76
snapshots; mantém explícita a diferença de replay coalescido da rodada anterior.
Use `--graph-contracts` junto aos contratos anteriores. Composição atual:
92 outputs, 73 compilados, 51 exclusões; inventário: 710 objetos, 709 fontes,
729 inclusões. Estruturas/inicialização/acessos e restante do framework pendentes.

Resultado atual: `results/2026-12-18-memory-graph.json`. Passaram 56/56
comparações de firmware, seis recargas/109 verificações, seis casos GDB,
duas placas, controles ampliados, contratos anteriores e 21 testes do motor.
Integração completa ao Core e aceite até 3,00× ainda pendentes.

`memory-region-init.inc` substitui construção comum, bootstrap, escape de nomes
e propriedades de regiões. Fixture completo: 172.291 verificações/76 snapshots,
incluindo nomes reservados/duplicados/vazios/UTF-8, defaults, propriedade de
container, prioridade negativa, size máximo e propriedades de leitura. Use
`--region-init-contracts` junto aos contratos anteriores. Composição atual:
94 outputs, 75 compilados, 51 exclusões; inventário: 710 objetos, 709 fontes,
731 inclusões. IOMMU específico, construtores RAM/ROM/IO e demais partes do
framework permanecem existentes.

Resultado atual: `results/2026-12-18-memory-region-init.json`. Passaram 56/56
comparações de firmware, seis recargas/109 verificações, seis casos GDB,
duas placas, controles ampliados, contratos anteriores e 21 testes do motor.
Integração completa ao Core e aceite até 3,00× ainda pendentes.

`memory-region-builders.inc` substitui construtores IO/alias/RAM/ROM/backing
externo/RAM device/ROMD/resizeable e classificação de larguras de IO. Fixture
completo: 172.347 verificações/76 snapshots, com dez configurações de IO,
acessos reais, proteção ROM, alternância ROMD, resize e buffers externos após
teardown. Use `--region-builders-contracts` junto aos contratos anteriores.
Composição atual: 95 outputs, 76 compilados, 51 exclusões; inventário: 710
objetos, 709 fontes e 732 inclusões. RAMBlock e callbacks de RAM device permanecem;
POSIX e falhas de alocação não foram exercitados neste build Windows.

Resultado atual: `results/2026-12-18-memory-region-builders.json`. Passaram 56/56
comparações de firmware, seis recargas/109 verificações, seis casos GDB,
duas placas, controles ampliados, contratos anteriores e 21 testes do motor.
Integração completa ao Core e aceite até 3,00× ainda pendentes.

`memory-address-space.inc` substitui criação/cleanup de espaços e libera entradas
de cache sem raiz ativa, preservando vistas compartilhadas/retidas. Quatro ciclos
com espaços embutidos e um caso de dono com mapa vazio validam cleanup e refs.
O fixture distingue a retenção antiga do upstream da liberação na candidata;
172.398 verificações/76 snapshots não significam equivalência desse lifetime.
Use `--address-space-contracts` junto aos contratos anteriores. Composição atual:
96 outputs, 77 compilados, 51 exclusões; inventário: 710 objetos, 709 fontes,
733 inclusões. RCU/locks/map clients e restante do framework permanecem existentes.

Resultado atual: `results/2026-12-18-memory-address-space.json`. Passaram 56/56
comparações de firmware, seis recargas/109 verificações, seis casos GDB,
duas placas, controles ampliados, contratos anteriores e 21 testes do motor.
O gate exige a correção explícita da retenção do cache; integração completa
ao Core e aceite até 3,00× ainda pendentes.

O bloco HMP de árvore de memória/`mtree_info` foi excluído de memory.c. Seu único
consumidor C no worktree é hmp-cmds.c, já excluído. Use `--no-memory-tree` com
`--memory-tree-reference-dll`/`--memory-tree-reference`: o gate confirma símbolo
presente na DLL antes aceita e ausente no objeto/DLL/EXE atuais, exigindo símbolo
de memória retido para validar as tabelas. Composição: 96 outputs, 77 compilados,
51 exclusões de fontes; inventário: 710 objetos, 709 fontes, 733 inclusões.
Fixture completo: 172.398 verificações/76 snapshots; restante do framework e
aceite completo do LQEMU no Core até 3,00× continuam pendentes.

Resultado atual: `results/2026-12-18-no-memory-tree.json`. Passaram 56/56
comparações de firmware, seis recargas/109 verificações, seis casos GDB,
duas placas, controles ampliados, contratos anteriores e 21 testes do motor,
com ausência do símbolo confirmada no objeto/DLL/EXE atuais.

`memory-access-policy.inc` substitui validação MMIO, fallback unassigned e
callbacks RAM device. Fixture final: 172.741 verificações/76 snapshots, vinte
casos de política/atributos, troca de ops em accepts e RAM device 1/2/4/8 bytes
em oito offsets desalinhados. Use `--access-policy-contracts` junto aos contratos
anteriores. Composição: 97 outputs, 78 compilados, 51 exclusões; inventário:
710 objetos, 709 fontes, 734 inclusões. Restante do dispatcher e RAMBlock
permanecem existentes; não é aceite completo no Core até 3,00×.

Resultado final: `results/2026-12-18-memory-access-policy.json`. Passaram 56/56
comparações de firmware, seis recargas/109 verificações, seis casos GDB,
duas placas, controles ampliados, contratos anteriores e 21 testes do motor.
Integração completa ao Core e aceite até 3,00× ainda pendentes.

`memory-access-engine.inc`/`memory-dispatch.inc` substituem despacho MMIO,
endianness, chunks/callbacks, OR de erros e guards/abandono de acessos. Fixture
final: 174.430 verificações/76 snapshots, matriz de 128 combinações e testes
de reentrada/longjmp com dois dispositivos. Use `--dispatch-contracts` junto
aos contratos anteriores. Composição: 99 outputs, 80 compilados, 51 exclusões;
inventário: 710 objetos, 709 fontes, 736 inclusões. KVM e tracing habilitado
não exercitados; dirty tracking/IOMMU/wrappers/cabeçalhos ainda existentes.

Resultado dessa etapa: `results/2026-12-18-memory-dispatch.json`. Passaram 56/56
comparações de firmware, seis recargas/109 verificações, seis casos GDB,
duas placas, controles ampliados, contratos anteriores e 21 testes do motor.
Integração completa ao Core e aceite até 3,00× ainda pendentes.

`memory-dirty.inc` substitui máscaras/refcount de logging por região, travessia
de listeners para sync/clear e wrappers de snapshot/reset. Fixture final:
174.713 verificações/76 snapshots, dois aliases, três listeners, nesting,
clipping/filtros, last_stage, ordem sync/clear/after-sync, dados de três snapshots
e reset seletivo. Use `--dirty-contracts` junto aos contratos anteriores.
Composição: 100 outputs, 81 compilados, 51 exclusões; inventário: 710 objetos,
709 fontes, 737 inclusões. Lifecycle global de logging, bitmaps físicos,
RAMBlock, IOMMU, wrappers restantes e cabeçalhos permanecem dependências.

Resultado dessa etapa: `results/2026-12-18-memory-dirty.json`. Passaram 56/56
comparações de firmware, seis recargas/109 verificações, seis casos GDB,
duas placas, controles ampliados, contratos anteriores e 21 testes do motor.
Esta camada não altera o tempo virtual. Integração completa ao Core,
desligamento completo e aceite até 3,00× permanecem pendentes.

`memory-dirty-global.inc` substitui o lifecycle global de logging, incluindo
rollback, motivos simultâneos, parada adiada/cancelamento e sync/after-sync.
Fixture final: 174.815 verificações/76 snapshots, falhas em dois listeners,
stop-only no rollback, três motivos, replay ativo e notificações de runstate
sem iniciar a vCPU. Use `--global-dirty-contracts` junto aos contratos anteriores.
Composição: 101 outputs, 82 compilados, 51 exclusões; inventário: 710 objetos,
709 fontes, 738 inclusões. Runstate, bitmaps físicos, RAMBlock, IOMMU,
wrappers restantes e cabeçalhos continuam externos ou pendentes.

Resultado dessa etapa: `results/2026-12-18-memory-dirty-global.json`. Passaram 56/56
comparações de firmware, seis recargas/109 verificações, seis casos GDB,
duas placas, controles ampliados, contratos anteriores e 21 testes do motor.
Integração completa ao Core, desligamento completo e aceite dos fatores
1,00×/1,50×/2,00×/2,50×/3,00× continuam pendentes.

`memory-ram.inc` substitui a ponte por região de RAM: aliases/ponteiro/fd,
host lookup, endereço, resize/sync e construtores RAM/ROM com registro VMState.
Fixture final: 174.899 verificações/76 snapshots, aliases encadeados, tradução
host em cinco offsets, três resize, dois erros sem alteração de estado/mapa
e seis registros RAM/ROM com/sem dono DeviceState. Use `--ram-services-contracts`
junto aos contratos anteriores. Composição: 102 outputs, 83 compilados,
51 exclusões; inventário: 710 objetos, 709 fontes, 739 inclusões.
Backends físicos/VMState continuam externos. guest_memfd/KVM, falha de alocação
e persistência de backing file/pmem não receberam aceite runtime específico.

Resultado dessa etapa: `results/2026-12-18-memory-ram.json`. Passaram 56/56
comparações de firmware, seis recargas/109 verificações, seis casos GDB,
duas placas, controles ampliados, contratos anteriores e 21 testes do motor.
Integração completa ao Core, desligamento completo e aceite dos fatores
1,00×/1,50×/2,00×/2,50×/3,00× continuam pendentes.

`memory-iommu.inc` substitui bootstrap/construção, registro/flags de notifiers,
filtros/ordem/recorte, replay e métodos opcionais da região IOMMU. Fixture final:
174.999 verificações/76 snapshots, dois tipos concretos, aliases encadeados,
rejeição de registro, seis observers e quatro replays, incluindo wrap de 64 bits.
Use `--iommu-contracts` junto aos contratos anteriores. Composição: 103 outputs,
84 compilados, 51 exclusões; inventário: 710 objetos, 709 fontes, 740 inclusões.
Tradução física, discard managers, QOM/TypeInfos/cabeçalhos e backends permanecem
pendentes. Esta campanha não é aceite de dispositivo IOMMU real nem de KVM.

Resultado dessa etapa: `results/2026-12-18-memory-iommu.json`. Passaram 56/56
comparações de firmware, seis recargas/109 verificações, seis casos GDB,
duas placas, controles ampliados, contratos anteriores e 21 testes do motor.
Integração completa ao Core, desligamento completo e aceite dos fatores
1,00×/1,50×/2,00×/2,50×/3,00× continuam pendentes.

`memory-discard.inc`/`memory-iommu-translate.inc` substituem a ponte de managers
e a validação/exportação de traduções físicas para RAM. Fixture final:
175.670 verificações/76 snapshots, replay/erro/listener com manager QOM concreto,
seis traduções com 16 combinações de saídas opcionais e cinco recusas. Os três
outputs de dados só mudam após sucesso; presença de manager é informação separada.
Use `--discard-contracts` junto aos contratos anteriores. Composição: 105 outputs,
86 compilados, 51 exclusões; inventário: 710 objetos, 709 fontes, 742 inclusões.
Managers e busca/alocação/descarte físicos continuam backends. Estruturas,
helpers, QOM/TypeInfos e cabeçalhos continuam pendentes; sem aceite de manager
ou dispositivo IOMMU real/KVM nesta campanha.

Resultado dessa etapa: `results/2026-12-18-memory-discard.json`. Passaram 56/56
comparações de firmware, seis recargas/109 verificações, seis casos GDB,
duas placas, controles ampliados, contratos anteriores e 21 testes do motor.
Integração completa ao Core, desligamento completo e aceite dos fatores
1,00×/1,50×/2,00×/2,50×/3,00× continuam pendentes.

`memory-private.inc`/`memory-notifications.inc` substituem intervalos/mapas/eventos
privados, conversão de seções e macros variádicas por notificações tipadas.
Layouts privados reorganizados; cabeçalhos públicos preservados nesta etapa.
Fixture final: 175.838 verificações/76 snapshots, dois espaços, callbacks ausentes,
payload/ordem de mapping/logging/coalescing/eventfd e quatro posições de evento
zero nas bordas do intervalo. Use `--support-contracts` junto aos anteriores.
Composição: 107 outputs, 88 compilados, 51 exclusões; inventário: 710 objetos,
709 fontes, 744 inclusões. Getters/registro de tipos/globais, cabeçalhos e
backends continuam pendentes; não é aceite de desempenho ou ABI pública nova.

Resultado dessa etapa: `results/2026-12-18-memory-support.json`. Passaram 56/56
comparações de firmware, seis recargas/109 verificações, seis casos GDB,
duas placas, controles ampliados, contratos anteriores e 21 testes do motor.
Integração completa ao Core, desligamento completo e aceite dos fatores
1,00×/1,50×/2,00×/2,50×/3,00× continuam pendentes.

`memory-runtime.c` passa a ser o conteúdo integral de `system/memory.c`, com
tabela própria de registro dos três tipos QOM, estado e 26 inclusões próprias.
Getters restantes estão na unidade de estado. Fixture final: 175.862
verificações/76 snapshots, hierarquia/abstração QOM, instância concreta,
alinhamento default e associação/visibilidade de aliases desabilitados.
Use `--runtime-contracts` junto aos anteriores; o gate exige igualdade de bytes
com o fonte do projeto e seu hash no manifesto/inventário. Composição continua
em 107 outputs, 88 compilados, 51 exclusões; inventário: 710 objetos, 709 fontes,
744 inclusões. `exec/memory.h` continua em 137 objetos e `memory-internal.h` em
três; cabeçalhos e backends seguem pendentes de aprovação integral.

Resultado dessa etapa: `results/2026-12-18-memory-runtime.json`. Passaram 56/56
comparações de firmware, seis recargas/109 verificações, seis casos GDB,
duas placas, controles ampliados, contratos anteriores e 21 testes do motor.
Integração completa ao Core, desligamento completo e aceite dos fatores
1,00×/1,50×/2,00×/2,50×/3,00× continuam pendentes.

Os cinco cabeçalhos próprios de memória/raízes físicas substituem a antiga
fronteira pública. Oráculo específico: 853 verificações, digest
875b1312ae3e3db3 e 170 medidas de layout iguais ao produtor anterior preservado;
inclui caches/endian, resultados/NULL, RAM/MMIO/erros e leitura constante/variável.
Contratos completos continuam com 175.862 verificações/76 snapshots, usando o
cabeçalho novo em candidata/upstream; a prova dos inlines vem do oráculo separado.
Use `--memory-api-contracts`, referência/aceite/diretório do produtor anterior.
`verify_memory_api.py` reexecuta o fixture anterior e verifica hashes/layouts e
cinco fontes compilados. Composição: 112 outputs, 93 compilados, 51 exclusões;
inventário: 710 objetos, 709 fontes, 747 inclusões. Os três templates LGPL-2.1-or-later,
memory-internal.h e backends permanecem identificados como dependências externas.

Resultado desta etapa: `results/2026-12-18-memory-api.json`. Passaram oráculo anterior
reexecutado, layouts/853 verificações de API, 56/56 comparações de firmware,
seis recargas/109 verificações, seis casos GDB, duas placas, controles ampliados,
contratos anteriores e 21 testes do motor. Integração completa ao Core,
desligamento completo e aceite de 1,00×/1,50×/2,00×/2,50×/3,00× continuam pendentes.

## Protocolo NBD excluído do perfil MCU

Resultado atual: `results/2026-12-18-no-nbd.json`. Seis fontes de cliente,
servidor e driver, o trace gerado e três cabeçalhos do protocolo saíram do
inventário: 704 objetos, 703 fontes e 744 inclusões. `no-nbd.c` recusa os quatro
comandos de servidor sem recursos; o registro de export e o driver NBD foram
retirados. As duas declarações geradoras de wrappers de conexão também saíram.
Bloco e exports genéricos permanecem externos.

`test_file_backend.py --no-nbd --no-replication` cobre 18 recusas nos modos
threads/IOCP, preservação de nós/exports, porta reutilizável e cópias posteriores
de 256 KiB. `--nbd-reference` mede exports positivos no produtor anterior.
`verify_mcu_profile.py --nbd-reference <relatório> --nbd-reference-dir <diretório>
--nbd-reference-acceptance <aceite>` exige ambos os produtores e cruza esses
contratos com manifesto, inventário e símbolos reais de EXE/DLL.

Passaram 56/56 comparações de firmware, seis recargas/109 verificações, seis
casos GDB, duas placas, 175.862 contratos de memória/76 snapshots, 853 de API
com 170 medidas de layout, controles e 21 testes do motor. Não é aceite de
distribuição, integração completa ao Core ou velocidade efetiva de 3,00×.

## Frontend Cortex-M sem runtime/decoder NEON

`stage_mcu_neon.py`, chamado pelo compositor, exclui `neon_helper.c` e
`translate-neon.c`, suas três entradas decodetree e 158 declarações de helpers.
O frontend exige Cortex-M sem NEON na realização da CPU. Os textos retidos de
tradução preservam suas licenças; `gengvec.c` conserva os quatro geradores de
arredondamento escalar e os geradores insert usados por MVE. Não há emulação
substituta de NEON nem sucesso silencioso para instruções inválidas.

Compile `make -C engine/benchmarks/firmware/stm32 build/cpu-profile.elf`.
`test_cpu_profile.py --reference <exe> --candidate <exe> --output <json>` compara
três rodadas de FPU/DSP/faults e biquad/raiz/divisão nos dois produtores, em
modo biblioteca/fibra. O firmware confere três operações FPU, duas DSP e três
falhas com status exato: UNDEFINSTR, UNDEFINSTR e NOCP. Cortex-A9, a variante sem
NEON/VFP-D32 e ARM926 realizam na referência e são recusados na candidata.

`verify_mcu_profile.py --cpu-profile <json> --cpu-reference-dir <diretório>
--cpu-reference-acceptance <aceite>` confere os binários anteriores, o inventário
arquivado e seu hash no aceite anterior, o cabeçalho anterior medido, as 158
declarações removidas, fontes e símbolos antigos/atuais, os fixtures/firmwares e
as 12 execuções. O diretório anterior precisa guardar EXE/DLL, `inventory.json`
e `target/arm/helper.h`. Dados em `2026-12-18-no-neon-*`; inventário atual com
702 objetos, 701 fontes e 744 inclusões. MVE não recebeu aceite runtime próprio;
esta etapa não aprova toda a ISA, a biblioteca inteira ou a taxa efetiva de 3,00×.

## CXL/eBPF/SMBIOS fora do perfil MCU e auditoria de avisos

`stage_mcu_platform.py` exclui os stubs de CXL host, CXL Type 3, eBPF RSS e
SMBIOS. A unidade própria `no-cxl.c` recusa os oito comandos QMP; o startup
recusa `-smbios`. As inclusões de PC e virtio usadas somente para nomes de
tipos QOM saíram; tabelas de compatibilidade conservam esses nomes formais.
Bloco, rede genérica, PCI e outros cabeçalhos ainda são dependências externas.

`test_mcu_platform.py --reference <exe> --candidate <exe> --output <json>`
compara 16 operações CXL por produtor, com e sem argumentos opcionais, e
controle MCU. O produtor anterior tinha seis sucessos silenciosos nas três
injeções de eventos; a candidata recusa todos, sem alterar os nós de bloco.
`verify_mcu_profile.py --platform-contracts <json> --platform-reference-dir <dir>
--platform-reference-acceptance <aceite>` cruza produtores, fonte do fixture,
requisições/respostas, símbolos reais e ausência de fontes/cabeçalhos.
Resultado atual: `results/2026-12-18-mcu-platform.json`, com 699 objetos,
698 fontes, 725 inclusões, 104 outputs compilados e 63 entradas de exclusão.
A interface de memória permanece em 134 objetos e as raízes físicas em 31:
o gate reconhece somente o delta adicional explícito da saída do stub CXL host.

`engine/integration/inproc/audit_notices.py` audita todos os fontes e cabeçalhos
do inventário aceito, exigindo hashes idênticos aos compilados e aos binários.
O classificador compartilhado preserva a alternativa explícita GPL versão 3,
exceções SPDX e casos sem aviso/resolução. `licencas2.py` também usa essa
correção, mas o auditor novo evita inferir fontes a partir de nomes de objetos.
Execute `python engine/tests/license_notices_test.py` para os seis contratos
de versões/alternativas/LGPL/exceções/cláusula histórica/avisos ausentes.
Os relatórios são classificação de avisos, sem aprovação integral da biblioteca.

Relatórios anterior/posterior: `results/2026-12-18-notice-audit.json` e
`results/2026-12-18-mcu-platform-notice-audit.json`. No posterior há uma fonte
(AT24C) e 12 cabeçalhos com avisos restritos à GPL v2; exceções, avisos sem
resolução, herança e gerados permanecem separados. O auditor exige argumentos
`--inventory`, `--source`, `--build`, `--acceptance`, `--dll`, `--exe` e `--output`.
O aceite composto desta etapa passou 56/56 comparações, seis recargas/109
verificações, seis casos GDB, duas placas, controles, I/O, contratos de memória
e migração/API, 12 execuções específicas de CPU e 21 testes do motor.

## Grafo privado PCI/virtio e layouts de registradores excluídos

`stage_mcu_pci.py` retira ui/util.c, pci-stub.c, virtio-md-stubs.c e
vhost-stub.c. Seus símbolos privados não tinham consumidores entre os objetos
ligados, exceto query-pci. `no-pci.c` mantém a lista vazia dessa consulta QMP.
O stub KVM compatível conserva suas funções usadas e perde somente a rota MSI
sem consumidores e a inclusão de layouts PCI. O register.c antigo já não era
ligado: os quatro consumidores indiretos de register.h eram essas fronteiras,
e não os modelos STM32, que usam os campos próprios.

`test_no_pci.py --reference <exe> --candidate <exe> --output <json>` compara
três consultas PCI vazias e 15 recusas virtio por produtor.
`verify_mcu_profile.py --pci-contracts <json> --pci-reference-dir <diretório>
--pci-reference-acceptance <aceite>` exige a ausência dos quatro fontes, dez
layouts do inventário e 24 símbolos privados, com presença dos símbolos na
DLL anterior e query-pci mantido nos artefatos atuais. O gate também confere
identidades, proveniência, fixture e respostas. Ensaios negativos com o fonte
PCI ou register.h reinseridos falham.

Resultado atual: `results/2026-12-18-no-pci.json`, inventário com 696 objetos,
695 fontes e 715 inclusões. A API de memória tem 130 consumidores; as raízes
físicas, 27. Os deltas são específicos: quatro fontes retirados deixam de
consumir memory.h; para address-spaces.h são três deles e o stub KVM sem MSI.
Os hashes, inlines, layouts e oráculo anterior continuam exigidos.
Outros cabeçalhos PCI/virtio, EEPROM AT24C, revisão de avisos, integração ao Core
e aceite de velocidade efetiva até 3,00× continuam pendentes.

O aceite passou 56/56 comparações, seis recargas/109 verificações, seis casos
GDB, duas placas, controles, I/O, contratos de memória/API/migração, 12 execuções
específicas de CPU e 21 testes do motor. A auditoria de avisos atual está em
`results/2026-12-18-no-pci-notice-audit.json`: uma fonte e oito cabeçalhos com
aviso restrito à GPL v2, além dos grupos de revisão ainda não resolvidos.

## Serviços de VM sem consumidores MCU

`stage_mcu_vm_services.py` exclui balloon.c, cryptodev.c, cryptodev-builtin.c e
stats-qmp-cmds.c. Fora desses quatro objetos, somente os cinco comandos QMP
referenciavam seus símbolos. `no-vm-services.c`, próprio, mantém esses comandos
como recusas explícitas, sem backend, handlers de balloon ou registro de providers.
Essa exclusão é dos dispositivos/serviços de VM, sem retirar primitivas de
criptografia usadas por outros subsistemas nem modificar métricas do Core.

`test_vm_services.py --reference <exe> --candidate <exe> --output <json>` inicia
um cryptodev-backend-builtin real no produtor anterior, verifica seu objeto,
schema e quatro contadores e compara duas passagens por 13 operações QMP.
A candidata recusa todas as 26, com CPU e nós de bloco preservados, e recusa o
backend também pelo startup. Balloon inativo na referência é conferido como tal.

`verify_mcu_profile.py --vm-services-contracts <json>
--vm-services-reference-dir <diretório> --vm-services-reference-acceptance <aceite>`
cruza identidades, fixture, fonte própria, exclusões, respostas e símbolos reais.
São 16 símbolos privados presentes na DLL anterior e ausentes nos artefatos
atuais, com os cinco comandos mantidos. Ensaios negativos com cryptodev.c ou
stats.h reinseridos falham. Resultado atual: `results/2026-12-18-no-vm-services.json`.

Inventário: 693 objetos, 692 fontes e 708 inclusões. Saíram sete cabeçalhos,
incluindo os três avisos restritos à GPL v2 de balloon.h, stats.h e virtio.h.
A API de memória conserva 129 consumidores, e as raízes físicas, 27. O único
delta adicional reconhecido pelo gate de memória é o consumidor cryptodev.c,
condicionado à exclusão completa dos quatro fontes; os contratos de API e seu
oráculo anterior permanecem exigidos. Outros avisos, integração ao Core,
teardown e aceite do sistema inteiro até 3,00× continuam pendentes.

## HostIOMMU opaco e caminhos Xen condicionais

`stage_mcu_host_platform.py` retira a inclusão de host_iommu_device.h de pci.h:
os consumidores precisam somente do ponteiro HostIOMMUDevice. O tipo passa a
ser declarado opaco, sem copiar layouts ou fornecer operações de host.
Em physmem.c, o cabeçalho mapcache e seus cinco trechos de uso ficam sob
CONFIG_XEN_IS_POSSIBLE, assim como a variável local usada somente por eles.
O código restante e os avisos de licença originais são preservados.

`verify_mcu_profile.py --host-platform-contracts <contratos-atuais>
--host-platform-reference-contracts <contratos-anteriores>
--host-platform-reference-dir <diretório> --host-platform-reference-acceptance <aceite>`
confere o inventário anterior pelo hash do aceite, bytes anteriores/atuais,
ausência dos dois cabeçalhos e o tipo opaco. Usa o comando real de compilação
de physmem.c em modo somente preprocessador, sem escrever objetos/depfiles,
para exigir Xen e mapcache ausentes nessa configuração. Forçar CONFIG_XEN em
um ensaio negativo foi recusado pelo gate. Não é teste de execução com Xen ativo.

O diretório anterior contém EXE/DLL, inventory.json, os bytes de physmem.c e
pci.h anteriores e lqemu-memory-topology-test.exe. Este último é conferido pelo
hash do relatório anterior, que por sua vez está vinculado ao aceite; o gate
o reexecuta e compara com os contratos atuais: 175.862 checks, 76 snapshots e
digest b1138635a3d32dad. O teste de referência somente de memory.c continua
separado e não substitui esse oráculo do backend físico anterior completo.

Resultado atual: `results/2026-12-19-host-platform.json`; 693 objetos, 692 fontes
e 706 inclusões, com 134 outputs/109 compilados/71 exclusões. A API de memória
continua em 129 consumidores e as raízes em 27. A auditoria atual aponta uma
fonte e três cabeçalhos com aviso restrito à GPL v2; grupos de revisão e as
demais etapas de integração ao Core continuam pendentes.

## Registro privado, EEPROM e auxiliares de rede

`stage_mcu_interfaces.py` instala `include/migration/register.h` próprio e
recompila savevm.c/slirp.c com um layout privado reorganizado. Exclui AT24C e
net/checksum.c e projeta net/eth.c para a função de padding original, mantendo
seu aviso de licença. Não fornece uma EEPROM nova nem migração ativa.

`verify_mcu_profile.py --profile-interface-contracts <atual>
--profile-interface-reference-contracts <anterior>
--profile-interface-reference-dir <diretório>
--profile-interface-reference-acceptance <aceite>` exige os produtores por
hash, o inventário anterior, os bytes antigos do cabeçalho/fonte e o fixture
completo preservado. Reexecuta o produtor antigo, compara 2.138.451 checks,
17 callbacks e 8.256 casos de padding; exige os dois consumidores reais,
ausência de fontes/cabeçalhos excluídos, projeção de símbolos e recusa AT24C.
O layout privado anterior não é ABI binária suportada.

Resultado: `results/2026-12-19-profile-interfaces.json`, 691 objetos/690 fontes/
704 inclusões, 137 outputs/111 compilados/73 exclusões. Memória: 129 consumidores;
raízes físicas: 27. A auditoria de avisos não lista mais gpl2-only/historical-gpl2
simples; grupos de revisão, heranças, gerados e expressões continuam pendentes.

A primeira campanha CPU/FP apresentou uma divergência de linhas; a repetição
sequencial com captura de saídas passou 12 execuções, sem explicar a ocorrência
inicial. Ver `2026-12-19-profile-interfaces-validation-observations.json` nos
benchmarks. Os demais gates passaram, mas isso não conclui determinismo,
licenciamento integral, teardown ou a execução do sistema inteiro até 3,00×.

## Captura CPU/FP e thread principal

O Core agora aguarda a thread nativa de lqemu_main antes de liberar a instância.
Ver `../inproc/README.md` e `test_main_thread_lifecycle.py`: o teste controlado
passa no Core atual e falha no componente anterior; a DLL real passou oito
junções em 42 verificações de lifecycle. O módulo permanece carregado.

`test_cpu_profile.py` salva resultados parciais antes de validar e usa
`stm32-exato.mjs --usage 0`, com `LASECSIMUL_UART_MONITOR_TRACE=1`. O gate exige
identidade do Core realmente iniciado, amostras de captura sem descartes e
ausência de coleta síncrona de uso de CPU. O teste de falha do runner entrou
no CTest do motor, agora com 22 testes.

Uma campanha diagnóstica reproduziu caracteres corrompidos em duas das 16
execuções da referência. Uma campanha instrumentada posterior passou 16/16
com zero descartes. A causa anterior permanece sem explicação; esses dados
não provam uma correção da corrupção ou determinismo completo.
O aceite experimental atual está em `results/2026-12-19-main-join.json`.

## Retirada de armazenamento dos contextos TCG

`stage_tcg_context_exit.py` integra `tcg-context-exit.inc` ao compositor MCU.
`LASECSIMUL_LQEMU_TCG_CONTEXT_RELEASE=1` exige RCU_STOP=1, TCG_RELEASE=1 e
CPU_TCG_RELEASE=1, com o mesmo prefixo. A retirada continua desligada por
padrão e foi validada em Windows x64 nativo/system, sem plugins/TCI.
Limpa TLS na dona da fibra e retira contextos, pools, mapas e restrições
de argumentos após cache/RCU. Uma cadeia grande no inicializador recusa a
retirada por propriedade não demonstrada.

`stm32-fiber-exit.mjs --expect-context-release 1` exige a retirada real;
TCG_CONTEXT_SELFTEST=1, com o prefixo acima, cobre compartilhamento e repetição.
`test_tcg_context_modes.py --exe <executável> --output-prefix <prefixo>` executa
os quatro controles: opção desligada e cada pré-requisito ausente.

`verify_mcu_profile.py` aceita --tcg-context-lifecycle,
--tcg-context-reference-lifecycle, --tcg-context-reference-dir,
--tcg-context-reference-acceptance e os quatro --tcg-context-off/no-rcu/no-code/no-cpu.
O gate vincula os produtores ao inventário, mede ordem/contabilidade e exige a
configuração do objeto TCG realmente ligado, usando seu comando preprocessado.
A variante user não ligada é um controle negativo.

Resultado: `results/2026-12-19-tcg-context.json`; 73 checks de lifecycle,
50 no produtor anterior e quatro controles com duas recargas cada.
691 objetos/690 fontes/705 inclusões, 138 outputs/112 compilados/73 exclusões.
Os 6.524/103.020 bytes conhecidos por instância não incluem todos os gastos
GLib nem medem a privada do processo. CPUs, RAM, dispositivos, outros metadados
e descarregamento da DLL continuam pendentes.

## Liberação diferida dos espaços por CPU

`stage_cpu_address_space.py` preserva o aviso de physmem.c e troca a segunda
submissão do nó RCU embutido no AddressSpace por um nó próprio, cuja callback
libera a alocação após a destruição. Não muda a API/layout de memória.

`test_cpu_address_space.py <build> --expect-duplicate 0 --output <json>`
compila um probe ligado aos objetos reais, com interceptação de call_rcu1.
O lote seguro é entregue à RCU real; exige callbacks de destruição/liberação
concluídos em ordem. A referência inválida é observada e retida, sem submetê-la
duas vezes à fila. `--reference-physmem <fonte preservado>` reconstrói somente
o componente antigo, mantendo os demais objetos atuais. `--fixture` permite
usar o fonte congelado em `reference/cpu-address-space-before-drain.c`.

`verify_mcu_profile.py` exige --cpu-address-space-contracts,
--cpu-address-space-reference-contracts, --cpu-address-space-reference-component,
--cpu-address-space-reference-dir e --cpu-address-space-reference-acceptance.
Reexecuta os três probes, verifica identidades e limita a mudança do harness
à espera positiva que agora usa drain_call_rcu para liberar a BQL.

Resultado: `results/2026-12-19-cpu-address-space.json`, nove checks na candidata
e sete em cada testemunha anterior. São 691 objetos/690 fontes/706 inclusões,
139 outputs/113 compilados/73 exclusões. O teste usa CPU parada, sem firmware,
e descarta seu trabalho de inicialização controlado. Não autoriza descarte de
trabalho síncrono nem ativa retirada completa de CPUs, RAM ou módulo.

## Trabalho pendente no encerramento da fibra

`stage_cpu_work.py` inclui `cpu-work-drain.inc` no contexto privado de
cpu-common.c e chama a drenagem na própria CPU antes de desassociar a fibra.
Usa process_queued_cpu_work existente, incluindo conclusão de pedidos
síncronos; conserva as implementações e os avisos LGPL originais.

`LASECSIMUL_LQEMU_CPU_WORK_SELFTEST=1` injeta quatro callbacks reais por
instância: assíncrono, exclusivo, síncrono de outra thread e assíncrono
aninhado. `verify_cpu_work.py` vincula os relatórios aos produtores e ao
harness, exige assertions ativas no objeto ligado e compara o modo normal.
São 88 checks com autoteste, 81 sem ele e 73 no controle anterior de
compatibilidade. O controle anterior não reproduz uma falha de fila.

O gate recebe --cpu-work-lifecycle, --cpu-work-default,
--cpu-work-reference, --cpu-work-reference-dir e
--cpu-work-reference-acceptance. Não considera drenada a CPU sem fibra
criada. Produtores ainda podem enfileirar trabalho após a drenagem;
fechamento da fila, retirada da CPU e unload permanecem pendentes.

## Encerramento de I/O no caminho do Core

`LASECSIMUL_LQEMU_IO_CLEANUP=1` habilita qemu_cleanup após a saída da fibra,
antes da RCU final. `stage_simul_cleanup.py` compõe os caminhos vNext-B e
legado, preservando avisos e o rastreamento RX da etapa de clock. Não executar
stage_clock isoladamente sobre esta composição.

O vNext-B retira seus dois timers, callback de estado e observador de doorbell.
O legado retira o heartbeat e hook antes de seu unmap. O predicado de saída
é verificado antes de reconhecer CPUs como paradas, inclusive se a fibra nunca
foi executada. created não distingue essa situação.

`stm32-io-cleanup.mjs` verifica fechamento de conexão GDB e liberação/reuso da
mesma porta em seis recargas reais. Produtor anterior e opção desativada retêm
conexão/listener. `stm32-legacy-cleanup.mjs` cobre seis cargas sem entrar na
fibra; execução normal no legado não passou no produtor anterior nem no atual.

`verify_mcu_profile.py` recebe --io-cleanup-lifecycle/off/reference,
--io-cleanup-reference-dir/acceptance, --io-cleanup-sockets/reference-sockets/
off-sockets e --io-cleanup-legacy. Verifica produtores preservados, fontes,
includes próprios compilados, lifecycle e sockets. Resultado:
`results/2026-12-19-io-cleanup.json`, 146 outputs/120 compilados/73 exclusões,
691 objetos/690 fontes/710 inclusões. Mapeamentos/handles vNext-B, timers
emprestados, fila/retirada integral de CPUs, RAM e unload continuam pendentes.

## Atendimento de CPU durante a limpeza de I/O

O Core negocia `lqemu_stop_protocol() == 2` quando
`LASECSIMUL_LQEMU_DRAIN_THROUGH_IO=1` e IO_CLEANUP=1. A fibra para o firmware,
mas atende callbacks enquanto o I/O limpa seus serviços. A thread de I/O
espera a drenagem final e desassociação da dona antes de retornar. O Core
mantém a instância em timeout e permite nova tentativa na dona. Hosts/DLLs
anteriores ou o pré-requisito ausente mantêm o protocolo anterior.

`stm32-stop-protocol.mjs` cobre carga sem executar firmware, seis recargas,
sessão pausada e junções nativas: 107 checks com dois pedidos run_on_cpu
reais por instância e 99 sem essa injeção de I/O. O teste controlado Windows
compara o Core anterior, exige callback da dona durante I/O bloqueado e
timeout seguido de nova tentativa. `test_stop_protocol_interop.py` cobre
Core/DLL anteriores e ausência de IO_CLEANUP.

O gate recebe --stop-protocol-lifecycle/normal/native/interop/legacy,
--stop-protocol-reference-dir e --stop-protocol-reference-acceptance.
Reexecuta os contratos nativos e vincula produtores, fontes, objetos,
assertions ativas e ordem I/O → drenagem/detach → RCU. Resultado em
`results/2026-12-19-stop-protocol.json`: 149 outputs/123 compilados/73 exclusões,
691 objetos/690 fontes/713 inclusões. A barreira contra todos os produtores,
retirada completa de CPU/dispositivos/RAM, transporte e unload seguem pendentes.

## Vista e handles do transporte Windows

`LASECSIMUL_LQEMU_TRANSPORT_RELEASE=1` retira a vista e três handles próprios
da DLL após sincronização CPU/I/O, junção RCU e shutdown MMIO.
`stage_vnext_release.py` compõe a retenção explícita do handle de mapping e
`vnext-release.inc`. O Core mantém sua vista e seus handles independentes até
VnextBAttachment::stop concluir. A opção permanece experimental.

`test_vnext_release.py --exe <atual> --reference-exe <anterior>
--output-prefix <prefixo>` executa sete casos com sete instâncias cada.
O probe Windows usa os nomes efetivos registrados pelo Core com
LASECSIMUL_LQEMU_TRANSPORT_TRACE=1. Abre e fecha imediatamente os objetos
antes/depois da parada, sem reter referências durante stop. São 56 checks no
modo com autoteste de repetição, 56 sem ele e 42 em cada controle anterior,
desligado, sem RCU, sem protocolo e sem IO_CLEANUP.

Usar um prefixo exclusivo, como `transport-release-kernel-`, para evitar colisão
com normal/off dos contratos de TCG e lifecycle. O gate recebe
--vnext-release-objects/reference-dir/reference-acceptance e confere produtor,
objetos realmente compilados, assertions, nomes, hashes e ordem de retirada.
Resultado em `results/2026-12-19-transport-release.json`: 151 outputs/125
compilados/73 exclusões, 691 objetos/690 fontes/715 inclusões. Falhas de
inicialização, Linux, CPU/dispositivos/RAM e unload continuam pendentes.

## Espaços de endereço da CPU no encerramento coordenado

`LASECSIMUL_LQEMU_CPU_AS_RELEASE=1` exige protocolo 2, IO_CLEANUP, RCU_STOP,
TCG_RELEASE e CPU_TCG_RELEASE. O backend instala hooks privados durante
cpu_address_space_init. A nova unidade retira todos os listeners, aguarda
barreiras reais na dona e só depois chama a destruição dos espaços/arrays.
Isso atende o último tcg_commit_cpu produzido pelo próprio unregister antes
de liberar seu ponteiro opaque. Arrays parcialmente destruídos são recusados.

Após a junção RCU, são conferidos os callbacks de armazenamento executados,
arrays e aliases nulos. CPUState e RAM continuam vivos. CPU_AS_TRACE=1 registra
os slots retidos nos controles. Nenhuma implementação de hook é inserida no
backend histórico usado pelo controle de componente.

`test_cpu_address_space_exit.py --exe <atual> --reference-exe <anterior>
--output-prefix <prefixo exclusivo>` cobre oito instâncias principais/107
checks, oito desligadas/107, compatibilidade anterior/107 e cinco controles
de pré-requisitos, com sete instâncias/49 checks cada. O fixture de transporte
aceita --expect-log para aguardar observações de retenção/recusa.

O gate recebe --cpu-as-exit-contracts/reference-dir/reference-acceptance.
Resultado: `results/2026-12-19-cpu-as-exit.json`, 153 outputs/127 compilados/
73 exclusões, 691 objetos/690 fontes/717 inclusões. O aceite é do perfil
STM32F405 normal; fechamento geral de produtores, hot-unplug genérico,
objetos CPU/dispositivos/RAM e unload permanecem pendentes.

## Checkpoint de unrealize da CPU

CPU_UNREALIZE=1 retira reset ARMv7M, VMState, lista global e array GDB após
retirada AS/TCG e antes da RCU. Mantém o objeto CPU no mesmo pai QOM.
`test_cpu_unrealize.py` executa nove casos com recargas e pré-requisitos
desativados; `verify_cpu_unrealize.py` vincula os resultados aos produtores,
fontes e assertions do objeto ligado. Resultado restrito em
`results/2026-12-19-cpu-unrealize-registrations.json`. Integração ao gate
composto e nova auditoria consolidada ainda pendentes. A opção permanece
experimental e desligada por padrão.

O checkpoint CPU unrealize foi integrado ao gate composto em
`results/2026-12-19-cpu-unrealize.json`, com auditoria correspondente:
160 outputs/134 compilados/73 exclusões e 691 objetos/690 fontes/722 inclusões.
Os limites do checkpoint sobre CPUState/RAM/dispositivos/unload permanecem.

O probe CPU-AS agora usa duas barreiras reais na dona, incluindo a última
atualização produzida por memory_listener_unregister. A candidata conclui
12 checks e o backend anterior recompilado como controle de componente,
10 checks. A dupla submissão antiga continua observada e retida. O harness
anterior com uso após free fica preservado por hash e não é reexecutado;
cpuAddressSpaceFrozenOracleReplayed é explicitamente false. O gate compara
o fonte congelado em reference/cpu-address-space-before-owner-barrier.c e
preserva todas as verificações originais de identidade RCU/callbacks.

### Tabelas MPU da CPU retirada (componente experimental)

`LASECSIMUL_LQEMU_ARM_MPU_RELEASE=1` libera os três arrays privados do PMSAv7
somente depois da retirada de registros CPU e da conclusão RCU. Permanece
desligado por padrão. Requer os gates de CPU-unrealize/AS/TCG, parada coordenada
de dona/I/O e RCU. CPUState, dispositivos, RAM e módulo continuam retidos.
Só Cortex-M4 foi medido; V8 e estados parciais são recusados pelo preflight.
`ARM_MPU_TRACE=1` e `ARM_MPU_SELFTEST=1`, com o mesmo prefixo
`LASECSIMUL_LQEMU_`, habilitam observação e repetição da limpeza das tabelas.

O compositor instala `arm-mpu-exit.inc` e `cpu-mpu-exit.inc`, preservando os
corpos/notices anteriores de CPU. O novo consumidor da interface privada ARM
é conferido por hash antes de aceitar a contagem de sete consumidores.

```sh
python engine/integration/qemu-static/test_arm_mpu_exit.py --exe <candidata.exe> --reference-exe <CPU-unrealize-anterior.exe> --output-prefix <prefixo>
python engine/integration/qemu-static/verify_arm_mpu_exit.py --source <src> --inventory <inventario> --exe <candidata.exe> --core <Core.exe> --reference <diretorio-anterior> --acceptance engine/integration/qemu-static/results/2026-12-19-cpu-unrealize.json --contracts <prefixo>contracts.json --output <componente.json>
```

O diretório congelado inclui EXE/DLL, inventário, `target/arm/cpu.c`,
`cpu-target.c`, `lqemu-cpu-unrealize.inc` e `include/lqemu/cpu-lifecycle.h`.
Dez variantes aprovadas observaram 96 bytes por CPU na candidata, oito
liberações e controles de pré-requisitos. A referência antiga não contém o
probe de ponteiros MPU; o relatório não afirma observação desse estado nela.

O gate composto aceita `--arm-mpu-contracts`, `--arm-mpu-reference-dir` e
`--arm-mpu-reference-acceptance`. O resultado
`results/2026-12-19-arm-mpu-component.json` é um aceite de componente.
A campanha composta posterior passou em `results/2026-12-19-arm-mpu-full.json`,
com runtime e auditoria correspondentes: 56 execuções diferenciais, seis GDB,
seis recargas MMIO, duas placas, CPU/FPU, contratos de memória/API/interfaces,
I/O/Windows e gates históricos de ciclo de vida. Foram conferidos 162 outputs,
136 compilados, 73 exclusões e 691 objetos/690 fontes/724 inclusões.

As oito liberações de tabelas (768 bytes) foram vinculadas aos mesmos bytes
de EXE/DLL/Core do aceite composto. O padrão continua sem liberação MPU.
CPUState, dispositivos/RAM, fechamento de produtores e unload permanecem
pendentes. Esse aceite experimental não conclui o LQEMU nem autoriza promoção
de binários ou distribuição sem concluir os demais gates e a revisão de licenças.

### Listas de depuração da CPU (componente experimental)

`LASECSIMUL_LQEMU_CPU_DEBUG_RELEASE=1` remove as listas de break/watchpoints
na dona depois do I/O negociado e do drain, antes do destacamento e da
liberação da TLB. Desligado por padrão; só o M-profile anterior a V8 é admitido.
Limpa também aliases ARM e `watchpoint_hit`. CPUState/GDBState/dispositivos,
RAM e módulo continuam retidos. Não é fechamento de todos os produtores.
`LASECSIMUL_LQEMU_CPU_DEBUG_SELFTEST=1` exercita flags de diferentes proprietários,
dois aliases ARM, hit sintético e repetição; `CPU_DEBUG_TRACE=1`, com o mesmo
prefixo, observa os nós restantes depois do destacamento.

```sh
python engine/integration/qemu-static/test_cpu_debug_exit.py --exe <candidata.exe> --reference-exe <MPU-anterior.exe> --output-prefix <prefixo>
python engine/integration/qemu-static/verify_cpu_debug_exit.py --source <src> --inventory <inventario> --exe <candidata.exe> --core <Core.exe> --reference <diretorio-anterior> --acceptance engine/integration/qemu-static/results/2026-12-19-arm-mpu-full.json --contracts <prefixo>contracts.json --output <componente.json>
```

O diretório anterior guarda EXE/DLL, inventário e os fontes CPU comum,
RR, DLL e ARM. As seis variantes aprovadas usam 36 conexões GDB reais
(`Z0`/`Z2`), incluindo opção desligada e ausência de protocolo/I/O cleanup.
Alternam parada pausada e após `continue`, conferindo avanço do relógio MCU.
O normal removeu os 12 nós GDB; o modo selftest removeu 48 nós ao todo e
12 aliases. A referência histórica não tem o novo inspetor de ponteiros.
Uma campanha adicional de quatro instâncias cobre também retirada sem
execução inicial (tempo zero), recargas e parada final pausada.

`results/2026-12-19-cpu-debug-component.json` vincula os resultados às quatro
units/interfaces próprias, assertions e ordem de retirada. O gate composto
aceita `--cpu-debug-contracts`, `--cpu-debug-reference-dir` e
`--cpu-debug-reference-acceptance`. A regressão composta posterior passou em
`results/2026-12-19-cpu-debug-full.json`, com runtime e auditoria correspondentes.
A campanha MPU foi recoletada para os novos binários; os relatórios antigos
não foram tratados como evidência do produtor novo.

### Observador de sockets do gate I/O

O cliente do probe drena os pacotes GDB para não esconder EOF atrás de dados
pendentes no readable do Node. Antes da parada, exige resposta RSP e conexão
aberta; limpa o texto do firmware a cada recarga para exigir um `[PRONTO]`
novo. Continua exigindo `close` real em até dois segundos e porta liberada.
Receber dados não autoriza marcar a conexão como fechada.

```sh
node engine/tests/socket_close_observer_test.mjs --output <controle.json>
```

O gate composto de I/O exige `--io-cleanup-observer-control <controle.json>`
e confere hashes do helper, teste e relatórios. São quatro casos TCP reais,
incluindo peer que recebe/envia dados e permanece aberto. A observação da
falha anterior e o probe RSP com 18 bytes pendentes ficam preservados nos
resultados `2026-12-19-cpu-debug-socket-*.json`; não demonstram uma correção
no QEMU. A causa específica da falha original não foi comprovada.

O aceite composto de debug concluiu 16 fases, preservando a tentativa falha
do observador e repetindo o gate corrigido. Inclui 56 diferenciais, seis GDB,
seis recargas MMIO, duas placas, CPU/FPU, memória/API/interfaces, MPU e contratos
históricos de ciclo de vida. Inventário: 166 outputs/140 compilados/73 exclusões,
691 objetos/690 fontes/728 inclusões. CPUState/dispositivos/RAM, referências
globais, fechamento de produtores e unload continuam pendentes; as opções de
retirada MPU/debug seguem desligadas por padrão. Não é conclusão do LQEMU nem
aprovação de distribuição/licenças.

### Reconhecimento de avisos GNU completos

`integration/inproc/license_notices.py` reconhece a cláusula completa GNU
que termina em “any later version.”, mantendo avisos incompletos e textos
mistos em revisão. Os testes do parser fazem parte do CTest do motor.
O relatório `results/2026-12-19-complete-gnu-notice-audit.json` reclassificou
216 avisos presentes nos mesmos bytes compilados; cinco avisos GNU/permissivos
passaram a pedir revisão. A contagem atual é 1.166 sem atenção adicional e
252 pendentes (47 textos, 142 heranças, 57 gerados, seis expressões).

`integration/inproc/verify_notice_reclassification.py` reexecuta a auditoria,
confere o produtor aceito, preserva o conjunto/hashes dos inputs e exige os
avisos reconhecidos nos comentários iniciais. A comparação está em
`results/2026-12-19-complete-gnu-notice-delta.json`. Os relatórios anteriores
permanecem preservados. Reconhecer um aviso não é reescrever uma biblioteca,
resolver compatibilidade de licenças ou aprovar distribuição.

### Exclusão de áudio do hospedeiro

`stage_mcu_host_audio.py` faz parte da composição única. Retira nove fontes
do áudio/replay de áudio do hospedeiro, mantendo somente a fronteira própria
de consulta vazia, ajuda, inicialização sem recursos e recusas explícitas.
Não fornece implementações silenciosas de `AUD_read`/`AUD_write`. Os modelos
de sinais do MCU e o áudio do Core são requisitos separados; I2S STM32,
DMA e o aceite integral das cinco velocidades até 3× continuam pendentes.

```sh
python engine/integration/qemu-static/test_host_audio.py --reference <anterior.exe> --candidate <novo.exe> --output <contratos.json>
python engine/integration/qemu-static/verify_host_audio.py --source <src> --inventory <inventario> --exe <novo.exe> --dll <nova.dll> --host-audio-contracts <contratos.json> --host-audio-reference-dir <anterior> --host-audio-reference-acceptance <aceite-anterior.json> --output <componente.json>
```

A referência preserva EXE/DLL, inventário e `audio/meson.build`,
`hw/audio/meson.build`, `replay/meson.build`. O verificador vincula proveniência,
projeção de build, símbolos, comandos e respostas reais aos produtores.
O gate composto exige os três argumentos `--host-audio-*` acima quando essa
fronteira estiver compilada. `results/2026-12-19-host-audio-component.json`
é um aceite de componente, separado do aceite composto dos novos bytes.
O teste não declara executar os helpers internos de propriedades: QOM
externo já era indisponível e a máquina STM32 não possui `audiodev`.

O aceite composto posterior está em `results/2026-12-19-host-audio-full.json`:
18 fases, 56 diferenciais, memória/API/interfaces, MPU/debug e controles
históricos de ciclo de vida. A contagem de consumidores das interfaces de
memória foi projetada pela retirada exata de `soundhw.c`; a primeira recusa
do gate foi preservada e a verificação foi reexecutada. Os controles negativos
mantêm a exigência das contagens exatas, hashes e exclusão completa dos fontes.
O inventário passou a 682 objetos/681 fontes/720 inclusões, 169 outputs,
141 compilados e 82 exclusões declaradas. A auditoria correspondente cobre
1.401 entradas: 1.154 sem atenção adicional e 247 pendentes. Nenhum desses
números é quantidade de bibliotecas reescritas ou conclusão do LQEMU.

### Comparação de IRQ e observação do hospedeiro

`benchmark_owned_irq.py --build-report <json> --lifecycle-campaign <json>
--output-prefix <novo>` alterna três repetições de nativo, próprio e controles
anteriores na mesma DLL. O gate fica falso se o próprio não alcançar 95% da
mediana nativa; os passes funcionais são registrados separadamente. Não
compilar nem iniciar outros benchmarks durante a campanha. A afinidade e a
carga do host também precisam ser registradas para interpretar diferenças.

O fixture `stm32-system-speed.mjs` aceita `--host-telemetry 1` e, opcionalmente,
`--host-frequency 1`, no Windows. Um processo observador consulta a thread
existente identificada no log, sem código injetado e sem mudar os binários
medidos. `--owner-cpu <índice>` testa uma afinidade explícita somente na thread
do Core filho e a restaura antes do encerramento. É controle de benchmark,
não política automática do produto. O processador ideal reportado não prova
em qual CPU uma thread sem afinidade executou. Os ciclos reportados por
[QueryThreadCycleTime](https://learn.microsoft.com/en-us/windows/win32/api/realtimeapiset/nf-realtimeapiset-querythreadcycletime)
não são convertidos para tempo ou GHz. PDH fornece indicadores do Windows.

`build_owned_runner.py --pc-sample` cria uma DLL diagnóstica separada, com
amostragem de PC da thread dona no Windows x64. O diagnóstico suspende
brevemente a thread e perturba a execução; não serve como medição de taxa.
`analyze_pc_samples.py` resolve os endereços contra a DLL vinculada por hash.
Essa composição é incompatível com `--gate-probe` e não entra na DLL normal.
O controle `test_tcg_arm_idle.py --clock rational --control next` exercita a
transação própria de espera contra o oráculo Thumb, incluindo prioridade de
timer nativo, ausência de cobrança de instruções e conservação de fase.
### Early ARM realization rollback

`test_tcg_arm_core.py --rollback-empty --owned-ptimer` injects failures before
CPU allocation, retains graph pins and the runtime reservation until actual
disposal, then realizes the same name and executes the normal instance oracle.
Run `analyze_arm_empty_rollback.py --prefix <campaign-prefix> --output <new-json>`
against final, negative-runtime, negative-nodes, negative-pin and regression
campaigns. It verifies pre-build snapshots, executable/link-map hashes and both
clocks. Native BusChild references retire through RCU; retries must release BQL.
CPU-bearing failures, runtime recreation and the public factory remain open.

`--rollback-empty` also covers an allocated CPU before its own realization:
the third fault refuses the native ARMv7M `vfp` property. The private
`rollback_unstarted` APIs require no registered CPU or realized CPU resources,
exclusive QOM ownership and no native `env.nvic` realization marker. Both CPU
and graph pins defer disposal; the runtime reservation survives until the
graph is actually freed. A simulated marker tests refusal, not cleanup of a
CPU whose realization has started. `analyze_arm_unstarted_rollback.py` audits
the final/negative-pin/negative-marker/regression campaigns and a five-entry
preserved-hash manifest. The public factory and later failure rollback remain
unfinished.

The fourth `--rollback-empty` fault requests 256 PMSAv7 MPU regions. Native
CPU realization rejects it after TCG CPU/list/VMState/cache initialization,
before AS/vCPU creation. `rollback_registered` retires these registrations
and five generic CPU timers, retaining the CPU through an RCU receipt before
delegating graph disposal. A real reader checks the old CPU/cache while the
epoch is held; five timer frees are also checked on normal instance closure.
`analyze_arm_registered_rollback.py` audits final, negative-grace,
negative-unregister, negative-timers, negative-normal-timers and regression
campaigns. Later AS/vCPU/device failure cleanup and the public factory remain
open. This private path does not promote or change accepted native binaries.

`--failed-owner` tests terminal closure of a fully realized CPU/AS/vCPU after
a native NVIC IRQ-count refusal. Before native machine completion,
`prepare_failed` retains and detaches unrealized device roots without changing
AS/memory. The owner then calls `close_failed_owner`; after permanent owner
exit, `try_dispose` retires CPU/graph and terminal runtime cleanup follows.
Both normal and failed owner closure explicitly stop the CPU, including an
awake CPU. Failed instances never publish READY or run guest code. The probe
checks the native instruction counter stays zero, five timer frees, late
requests and a core pin, and accepts a context with no translation pool.
`analyze_arm_failed_owner.py` audits final, negative-memory, negative-clock,
negative-prepare, negative-as, regression-instance and regression-core cases.
Later partial devices, CPU recreation and the public runtime/factory remain
unfinished.

`--failed-matrix --owned-ptimer` now exercises six partial M4 shapes with one
frozen executable, two clocks per shape. `--failed-stage 5..10` selects one:
NVIC refusal, before/inside SysTick, before/inside DWT, or after all native
children finish. Only the NVIC error is a natural configuration refusal;
later points inject handler errors. Preparation tracks initialized devices
and the exact supported mapped regions (1/3/3/4/4/6), including already retired
bitbands at the native tail. Owner closure cancels/frees a deliberately armed
SysTick timer, disconnects IRQs/clocks and removes every recorded overlay.
`analyze_arm_partial_devices.py` audits first, seven negative-* cases and the
two regression campaigns. Unknown regions, other CPU failure shapes and
runtime recreation remain unsupported; the public factory is still open.

`--failed-stage 11` injects an error after the native CPU handler creates
AS/vCPU, before qdev marks CPU realization successful. It is included in
`--failed-matrix`. Shutdown validates the complete fixed M4 resources (AS,
cache, NVIC, CPU list, two VMState entries and 96 MPU bytes), refuses an
incomplete AS shape, and explicitly unregisters CPU/TCG after owner exit.
Generic `qdev_unrealize` would do nothing for that CPU. A CPU pin holds the
object/MPU after cache/VMState/list retirement until the test releases it.
`analyze_arm_cpu_handler.py` audits final, negative-shape, negative-unregister,
regression-registered-control, regression-instance and regression-core cases.
Unsupported CPU states, empty runtime shutdown, recreation and public factory
integration remain open.

`--empty-matrix` tests no CPU and four early rollbacks with no vCPU owner,
both clocks. The inventory-bound RR `runtime_empty.inc` provides begin/done
around actual `qemu_cleanup` on the same IO thread, with no fiber switch.
Live graph counts and a terminal closing gate protect fresh/failed objects
and reject subsequent core construction. Done then permits common RCU/TCG
retirement. `--empty-reject-started --failed-stage 11` verifies the empty path
rejects an existing/past CPU owner even after CPU/graph disposal.
`analyze_arm_empty_runtime.py` audits final, started-owner, negative-graph,
negative-thread, negative-history and the three regression campaigns.
This does not authorize DLL unload, prove all QEMU/GLib roots retired or
provide runtime recreation/public factory integration.

`--runtime-bridge --owned-ptimer` exercises `arm_runtime.c` with its own IO
thread and native owner fiber. The private `lqemu-owned-arm` machine consumes
the copied v3 descriptor rather than the historical STM32 board. Owner calls
execute map/run/IRQ/reset on the caller's stack between native pairs; only
`request_exit` accepts foreign threads. Close preserves the handle on retries,
coordinates IO/owner detach, retires CPU/maps/graph and joins terminal RCU/TCG.
The test holds an actual core reference through CPU retirement, observes CPU,
core and instance frees, checks executable memory retirement with VirtualQuery
and retains caller-owned flash/RAM until disposal succeeds.

`--runtime-failures` injects stages 1..11 through this bootstrap, with both
clocks. A failed start retains a closable handle and never exposes READY or
executes guest instructions. Controls `bridge-owner`, `bridge-reentry` and
`bridge-copy` deliberately remove thread ownership, callback reentry or the
descriptor copy. `analyze_arm_runtime_bridge.py --prefix <campaign-prefix>
--preserved <five-hash-manifest> --output <new-report.json>` verifies these
campaigns, frozen source/executable/map identities and CPU/empty/instance/core
regressions. This remains a private lifecycle prerequisite: the public CPU
table and actual Core integration, descriptor/time configuration, runtime
recreation and complete global cleanup are still unfinished.

`--runtime-no-assertions` suppresses assertions only in the runtime unit,
after the native osdep header. Native QEMU rejects `G_DISABLE_ASSERT`; this
probe does not enable or advertise that unsupported global configuration.
The successful/failure matrices also pass this local probe, showing required
lifecycle calls are independent of assertions. The final analyzer records
48 positive cases, six negative controls and 24 regressions, with 130 frozen
sources in the ordinary build, plus unchanged production/reference hashes.

`--runtime-operations --owned-ptimer` exercises the checked instance methods
through the owned runtime: integer/FP/system GDB registers, debug RAM/flash
access without MMIO, break/watch stops, warmed code invalidation and native
v2/Core-bound v3 snapshot application. The composed GDB dispatchers use their
inventory-bound original compile commands; only the previously unimplemented
M-system setter is replaced with the existing owned helper. The checked
methods retain explicit status and enforce owner/READY/outside-BQL entry.
Save/load retain their existing phase, producer and external-line policies;
RAM is excluded. Public factory, descriptor/time configuration and complete
Core integration still require implementation and acceptance.

`--public-engine --owned-ptimer` links the complete experimental checked v2
table and its registry, then drives the CPU through `cpu_checked.h`. It checks
descriptor copy, version/model refusals, competing start refusal, all table
methods, explicit unknown native service, SysTick programmed by guest stores,
WFI/idle wakeup, elapsed idle cycles without instruction charge, bounded/zero/
overflow/host-stop cases and retained-handle terminal cleanup. V1 lookup and
layout remain separate. `--public-failures` repeats the eleven startup failure
boundaries through create/start/close. Default portable CPU builds do not link
the native provider; its registry is conditional on `LQEMU_WITH_TCG_ARM_CHECKED`.

`--public-hz 168000000 --public-rational` exercises fractional-ps completion.
The `api-ceil`/`api-no-publish` controls break the caller quantum/phase; other
`api-*` controls break versioning, unknown-service reporting, retained-handle
close, idle accounting and the distinction between internal TB kicks and host
exit requests. `analyze_arm_public_engine.py` verifies snapshots, native and
portable v1 tests and reference hashes. The provider currently owns an
exclusive native timer queue; production Core linkage, owned Core queue,
multiple/recreated runtimes and full stage/performance acceptance remain open.

`build_checked_arm_library.py --build <accepted-native-build> --candidate
<public-normal-report.json> --acceptance <accepted.json> --inventory
<inventory.json> --dist <new-directory> --output <new-report.json>` builds
`lqemu-cpu-arm.dll` using the passing public candidate's unchanged objects.
The fixture and legacy DLL wrapper are absent; original main is restored.
Only the owned TLB adapter and fixed-library environment policy are wrapped.
The two public lookups and inherited Pixman/Slirp/static-registry exports
are recorded. This is an experimental local artifact, not a production update.

`test_checked_arm_library.py --library <library-report.json> --build
<MSVC-engine-build> --descriptor <16MHz-v3.lqchip> --fractional
<168MHz-v3.lqchip> --dist <new-client-directory> --output <new-report.json>`
builds the public-header-only `cpu_checked_dll_client` and runs nine cases.
It uses dynamic lookup, no QEMU includes/objects/import library, host-CRT
buffers and foreign thread calls. Clean/contradictory internal environments
exercise both clocks and rational 168 MHz. Malformed descriptors and missing
DLLs have explicit refusal checks. `analyze_checked_arm_library.py` verifies
immutable-source/object provenance and the external ABI results. Library
unload/global-root retirement and actual Core/owned-queue integration remain
unfinished; clients keep the module loaded for process lifetime.

`test_checked_arm_scheduler.py --library <library-report.json> --descriptor
<16MHz-v3.lqchip> --build <MSVC-Core-build> --dist <new-directory> --output
<new-report.json> --preserved <five-baseline-artifacts.json>` freezes and
builds the Core `checked_cpu_scheduler_test`. It uses `CheckedCpuSession`
and the actual Scheduler worker. Loading/creating occurs on that worker,
not the constructing UI thread; otherwise the loader's RCU registration
prevents full close. Mapped storage is retained and MMIO exceptions are
captured at the C boundary. Concurrent exit during startup is exercised.
Fourteen cases preserve exact virtual timestamps across 1/1.5/2/2.5/3/free
and both clocks, including callback failures. The analyzer retains the
failed cross-thread-loading campaign and verifies the final source snapshots,
MSVC project and protected artifacts. This does not select the provider in
McuComponent, compute general grants, replace native timers or establish
sustained rate acceptance. The DLL must first load on its owner thread.

`test_checked_arm_driver.py` takes the same library/build/descriptor/preserved
arguments plus `--fractional <168MHz-descriptor>`. It builds the actual Core
automatic driver and runs 28 driver cases plus 14 session regressions.
`--smoke` runs one diagnostic; `--control equal-deadline|eager-write|ignore-due-input`
builds a frozen mutation in an isolated MSVC project and requires its rejection.
No mutation touches the repository or accepted DLL. The driver uses exact
clock budgets, the next loud queue deadline and deferred MMIO transactions;
it drains same-time inputs and handles idle, breakpoint, cancel and callback
failures. Read sampling is pure; an optional read commit runs at its virtual
edge. `analyze_checked_arm_driver.py` checks full traces, provenance and exact
controls. Producers must serialize discrete inputs on the worker. Continuous
solver frontiers, McuComponent selection, active RCC changes, native-timer
replacement and sustained rate acceptance remain unfinished.

`test_checked_arm_continuous.py` accepts the same library/descriptor/fractional/
build/dist/output/preserved arguments. It freezes the RC component, matrix,
Scheduler and Eigen dependency before building. Fourteen continuous-input
cases plus 42 native regressions and the Scheduler suite passed. The driver
uses `Inputs::Continuous` and `makeSettledTimer`: execution/idle stay within
accepted, converged, published solver time. Ordinary same-time work runs
before settled timers; pause retains them and reset clears them. The real
Capacitor/CircuitGroup RC fixture rolls back a step, then executes firmware
MMIO sampling; the analyzer recomputes its voltage with exact fractions.
Full input ZIPs remain local; review evidence contains manifests and logs.
The three native clients share a compiled Scheduler library. Full-session
MCU selection/lifecycle, stable-input lookahead and throughput acceptance
remain open; continuous execution currently advances one cycle at a time.

`test_checked_mcu_session.py` exercises the explicit owned-image API through
the actual SimulationSession/McuComponent, adapter modules, physical pins and
electrical solver. It takes the same library/descriptor/fractional/build/dist/
output/preserved arguments; `--smoke` builds/runs only the new session target.
The full matrix has 76 cases, including 18 complete-session cases, previous
native regressions and Scheduler/legacy-MCU suites. Owner tasks load while
paused outside the Core mutex; existing session stop commands retire on the
worker. Abort invalidates weak callbacks without taking the Scheduler lock.
Module reads occur at accepted time; read-generated IRQs are deferred until
the native call returns, before newer pin/wakeup changes. The clock updates
atomically and failures surface in component health/logs. The source/compiled
object manifests allow incremental reuse, and builds use two project workers.
The analyzer preserves the initial test's invalid paused-removal observation
and verifies final timestamps, artifacts, RC fractions and protected hashes.
This is a C++ loaded-image API, not a frontend/ELF loader or full STM32-board
acceptance. It requires compatible 32-bit modules, fixed frequency and the
terminal native profile; native timers, other architectures, licensing,
restart/unload and sustained-rate acceptance remain pending.

`test_checked_mcu_session.py --dma-burst` includes the previous USART DMA,
M2M and temporal campaigns and adds INCR4/8/16 firmware, packing, a 60-byte
tail, FIFO configuration error and cancellation. It compares six host rates
and two virtual origins. `checked_dma_burst_oracle.py` independently checks
memory and nominal IRQ deadlines; `analyze_checked_dma_burst.py` checks
retained regressions and frozen provenance. `test_checked_dma_model.py`
also exercises bursts with GCC at O0/O2. Silicon bus timing and sustained
3x throughput remain outside this acceptance.

`--usart-burst` extends `--dma-burst` with USART memory INCR4/INCR8 and
INCR4 circular/double-buffer firmware on both physical serial directions.
The probe records DMA register programming separately from USART/GPIO;
the oracle checks configuration, bytes, full wire geometry and completion
IRQs. Stop uses the INCR8 firmware. `analyze_checked_usart_burst.py` checks
the complete rate/origin matrix and retained regressions. Peripheral DR
remains fixed with single requests; USART INCR16 and silicon arbitration
latencies are not established by these cases.

`--stm32-f401` includes the retained USART-burst campaign and adds the
independent STM32F401RE LQFP64 descriptor, GPIO/EXTI native cases at HSI
16MHz, and cold-loader memory-limit fixtures. It uses the existing production
adapter/provider. Exact ROM/option tails require the generic memory bus to
bound partial final pages; `test_checked_memory_tail.py` freezes and tests
all tail lengths with GCC O0/O2 and existing bus regressions. Backing padding
is initialized but does not extend the logical map; the loader budgets the
padded allocation. `analyze_checked_f401.py` checks literal topology, native
GPIO/EXTI behavior, provenance and retained timing oracles. This does not
establish HAL, 84MHz, all peripherals or full second-chip acceptance.

`--stm32-f401-clock` adds descriptor-backed RCC maxima, PLLN minimum and
GPIO/fixed AHB1 masks for F401 to the retained F401 campaign. Native firmware
changes HSI/PLL/HCLK/HSE through 16/84/42/8/16MHz, exercises readiness IRQ,
SysTick, cancellation and explicit 168MHz refusal. The same generic model
retains legacy F405 defaults. `checked_f401_clock_oracle.py` derives deadlines
with exact fractions; `analyze_checked_f401_clock.py` verifies the full matrix
and provenance. The C-model runner now runs 24 build/test commands including
the independent RCC-limit enumeration, all with GCC O0/O2 and Werror.
FLASH/VOS, analog/silicon timing, full HAL and sustained throughput remain open.

`--stm32-f401-hal` builds the pinned real STM32Cube HAL/CMSIS fixture already
present under `vnext_prototype/guest_stm32_hal/vendor`, checking its Git pins
and freezing its source inputs. Guest binaries/vendor source ZIPs remain
local; review evidence contains hashes, logs and license notices. Selected
FLASH_ACR/PWR_CR controls guard RCC frequency changes at nominal 3.3V, and
an explicit RCC_CR bit-band alias follows the same clock transaction. Only
FLASH_ACR opts into private subword MMIO; other modules stay word-only.
The real HAL exercises 84MHz clocks, GPIO electrical input/output and
SysTick/HAL_Delay, including invalid latency/VOS, restricted subword writes
and cancellation. `checked_f401_hal_oracle.py` checks data and trace geometry
with declared 1us voltage sampling; `analyze_checked_f401_hal.py` retains all
earlier proofs and checks provenance. This is not full HAL-peripheral,
Flash-programming, analog-power or silicon-timing acceptance.

Controls `ops-ignore-owner`, `ops-skip-watch`, `ops-skip-invalidate` and
`ops-skip-load` omit instance guards/forwarding. The independent
`analyze_arm_instance_ops.py` audits snapshots and native replacements,
positive/negative cases and runtime/failure/prepared/restore regressions.

`test_tcg_arm_machine.py` reuses the immutable accepted ARM native objects
to observe global machine roots after the actual private runtime closes.
It requires `--library`, `--candidate`, `--build`, `--inventory`, `--preserved`,
`--dist` and `--output`; the candidate is the native probe from which the
checked library was linked. Every output directory must be fresh.

`--retire-spaces` composes three replacement test objects (fixture, runtime,
memory) to retire the global memory/I/O address spaces and view cache before
RCU shutdown. Initial pin/listener refusals preserve state; accepted teardown
is terminal, retains partial progress and waits for real RCU readers and late
pins. It checks two watched view frees, both space-name frees, cleared static
descriptors and idempotence. The private runtime's original owner guard still
runs before this phase. This does not release the machine, global regions,
bus, accelerator or QOM type roots, and does not enable restart or unload.

`--control ignore-pin`, `--control skip-grace` and `--control keep-empty`
deliberately remove one protection/release. A negative case passes only when
the native executable fails at its specific expected assertion, never on a
timeout or an unrelated error. Header dependencies are discovered with the
actual preprocessing flags and frozen before compilation; known native inputs
are matched against the accepted inventory. The original objects, DLL and
protected artifacts remain unchanged. `analyze_tcg_arm_machine.py` verifies
both clock modes, native timing, frozen inputs, linked objects, controls and
the retained observation baseline, producing text-only review evidence.

The optional memory composition now instruments every owned FlatView
creation/destruction with `memory-live-views.inc`. Retirement requires exact
live membership, including historical views outside the current map/cache;
a late historical pin also blocks cache retirement. The registry's nodes
and mutex are released only after every tracked view has been disposed.
The native test retains a real replaced I/O view and a view borrowed by an
RCU reader, checks both refusals, and confirms the final counts. Additional
controls `ignore-history` and `ignore-late-history` remove those guards.
All newly compiled test units use `-Werror`. The extended audit is
`analyze_tcg_historical_views.py`; the earlier audit remains the historical
acceptance of the previous source snapshot. Machine/type retirement,
partial-bootstrap integration and public-provider adoption remain separate
requirements before restart/unload can be accepted.
