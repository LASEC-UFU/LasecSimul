# Primitiva de execução TCG

`prepared_run.c` implementa uma fatia limitada de execução real do TCG. É uma
peça interna do adaptador em construção, não o backend completo `LqCpuEngine`.
Nenhuma entrada `tcg-arm` foi registrada como se criação, mapeamento,
interrupções, depuração, estado e destruição já estivessem implementados.

O chamador executa `icount_prepare_for_run`, chama `lq_tcg_run_prepared` na
thread dona fora do BQL e termina com `icount_process_data`, inclusive para
orçamento zero. A primitiva conserva o limite preparado pelo scheduler e
aplica o menor entre esse limite e o pedido. Não pode ser chamada durante
uma execução já ativa; replay e contadores inconsistentes são recusados.
Uma recusa não modifica CPU nem resultado. Zero não chama o executor.

O resultado preserva a exceção bruta devolvida pelo TCG. `slots` mede unidades
consumidas do decrementador icount, mesmo quando parte da contagem foi
publicada durante MMIO. O cálculo usa o restante dos contadores, não presume
que `icount_budget` ficou constante durante a execução. Essas unidades podem
incluir avanço intencional por otimização de espera; não são automaticamente
instruções aposentadas nem ciclos físicos. O campo separado `instructions`
agora mede o delta do contador nativo de instruções. `arm_run.c` compõe
contadores, PC e motivos de parada; a integração da API completa continua
pendente.

O teste liga um executável de componente com os objetos do perfil STM32
existente. Substitui somente o `main`, acrescenta a primitiva e intercepta a
chamada de fatia com `--wrap=tcg_cpu_exec`. A chamada real continua executando
instruções Thumb traduzidas pelo TCG na thread dona. Não substitui o EXE/DLL
aceito nem instala a primitiva na composição de produção.

```powershell
python engine/integration/qemu-static/test_tcg_prepared_run.py <build-qemu> --clock legacy --acceptance <aceite.json> --output <legado.json>
python engine/integration/qemu-static/test_tcg_prepared_run.py <build-qemu> --clock rational --acceptance <aceite.json> --output <racional.json>
```

Ambos os modos passaram com o produtor aceito em
`2026-12-19-host-audio-full.json`: 94 verificações e 201.383 unidades por
execução. Dez fatias de zero até 70.001 conferem PC/registrador com oráculos C
e Python. Há passagem real pelo limite de 65.535, pedido de saída pendente,
contextos inválidos, limite preparado de três diante de pedido `UINT64_MAX`,
leitura/escrita MMIO com publicação de contagem no meio da fatia e WFI.
Não comprova IRQ/wakeup, pedido de outra thread durante a execução, os
timestamps `LqCpuHost`, precisão física de ciclos ou a API pública completa.

## Saída por outra thread e IRQ do Cortex-M

`lq_tcg_request_exit` usa o pedido atômico de saída do QEMU. Pode ser chamado
de outra thread enquanto o chamador mantém a CPU viva; não fornece barreira
de admissão/destruição. `lq_tcg_arm_set_irq` exige a thread dona, BQL e CPU
entre fatias. Valida a arquitetura M, o índice externo e o vínculo CPU/NVIC
com um container ARMv7M realizado. Usa as entradas GPIO públicas desse
container: o QEMU transfere o grupo de entradas do NVIC para ele no realize.

```powershell
python engine/integration/qemu-static/test_tcg_prepared_run.py <build-qemu> --probe owner --clock legacy --acceptance <aceite.json> --output <controle-legado.json>
python engine/integration/qemu-static/test_tcg_prepared_run.py <build-qemu> --probe owner --clock rational --acceptance <aceite.json> --output <controle-racional.json>
```

O teste sincroniza uma segunda thread com uma leitura MMIO real do guest.
Ela observa `running`, pede saída e libera a leitura: a fatia retorna após
essa instrução, antes do incremento seguinte. A retomada executa o incremento
uma vez. Depois, WFI dorme; um callback na dona confirma o estado sem avanço
do guest. Outro callback pulsa a IRQ externa 0 pelo NVIC. O Cortex-M executa
o handler em SRAM, faz exception return e retoma o programa interrompido.
O pulso já está baixo quando o guest retoma; o latch de pendência do NVIC
permanece arquiteturalmente válido.

Passaram 41 verificações por relógio, além da regressão das 94 anteriores
com a primitiva atual. Os quatro controles `--owner-control no-exit` e
`--owner-control no-irq` nos dois relógios são **execuções deliberadamente
falhas**: wrappers exclusivos da fixture retornam sucesso sem produzir o
efeito. O teste detecta execução além da fronteira ou ausência de pendência
no NVIC. As funções do adaptador não contêm essas opções de injeção.

Os resultados anteriores da primitiva foram preservados antes de recompilar
os executáveis de componente. Os resultados novos usam prefixos
`2026-12-19-tcg-owner-*`. Os EXE/DLL aceitos do perfil continuam inalterados;
essa camada ainda não foi instalada no driver de produção. A API pública
completa, interrupção durante código arbitrário sem a sincronização MMIO,
latência, teardown e os timestamps `LqCpuHost` continuam pendentes.

Uma repetição racional falhou antes do registro de despertar. O driver
original não persistiu o resultado retornado antes de sua asserção; o código
de retorno e o sinalizador de timeout desse caso não foram registrados. A
observação, fontes e executável foram preservados. Os envios de trabalho da
fixture agora ocorrem sob o mesmo BQL usado pelo predicado/espera do RR, com
marcadores duráveis de WFI, callback e pulso. A causa específica da observação
original continua não comprovada. A fixture final passou em mais dez processos
por relógio, além dos testes de componente. O driver de regressão persiste
cada resultado antes de exigir sucesso.

## Memória de depuração sem MMIO

`lq_tcg_arm_debug_memory` atende Cortex-M anteriores a v8, com um espaço
de endereços, na dona sob BQL entre fatias. Examina o intervalo inteiro pelo
mapa estático antes de transferir dados. Aceita armazenamento comum de RAM,
ROM e ROMD ativa; recusa buracos, MMIO, RAM de dispositivo/protegida, regiões
com descarte/guest-memfd e IOMMU. Uma região elegível no início não autoriza
o restante do pedido. Intervalos que ultrapassam 32 bits são recusados.

As leituras usam um buffer temporário e só publicam o resultado completo.
As escritas de depuração podem programar ROM, usando o caminho de gravação
de backing que invalida traduções e atualiza dirty tracking. Elas não emitem
comandos de programação de periféricos. Zero bytes não aloca nem transfere;
argumentos/contexto inválidos continuam sendo recusados.

```powershell
python engine/integration/qemu-static/test_tcg_prepared_run.py <build-qemu> --probe debug --clock legacy --acceptance <aceite.json> --output <debug-legado.json>
python engine/integration/qemu-static/test_tcg_prepared_run.py <build-qemu> --probe debug --clock rational --acceptance <aceite.json> --output <debug-racional.json>
```

Passaram 107 verificações por relógio: fronteira entre dois RAMs, alias,
ROM/ROMD, sete grupos de recusas com buffer/backing preservados e nenhum
callback MMIO. Um programa Thumb traduzido produz R0=1; após gravação pelo
adaptador no mesmo endereço, produz R0=7. Os controles exclusivos da fixture
`--debug-control read-bypass`, `write-bypass` e `no-invalidation` precisam
falhar. Eles demonstram os callbacks reais da leitura nativa, a escrita
parcial nativa e a execução da tradução antiga sem invalidação.

As evidências usam `results/2026-12-19-tcg-debug-memory-*` no diretório de
integração. O novo código não foi instalado no EXE/DLL do perfil. O backend
completo da API pública, registradores, breakpoints/watchpoints, estado,
criação/mapeamento e destruição ainda precisam ser integrados.

## Registradores pela numeração real do GDB

`registers.inc` acrescenta `lq_tcg_gdb_get_le` e `lq_tcg_gdb_set_le` ao
despachante existente do GDB. A ponte usa seus callbacks registrados, sem
copiar a estrutura privada da tabela ou fixar o índice inicial da FPU.
Aceita valores little-endian de 32/64 bits e exige a dona, BQL e CPU entre
fatias. Leituras recusadas preservam valor/largura; índices inexistentes,
registradores maiores que 64 bits e overflow de escrita de 32 bits são
recusados. Uma escrita que o backend não implementa retorna `-ENOTSUP`.

```powershell
python engine/integration/qemu-static/test_tcg_prepared_run.py <build-qemu> --probe registers --clock legacy --acceptance <aceite.json> --inventory <inventario.json> --output <regs-legado.json>
python engine/integration/qemu-static/test_tcg_prepared_run.py <build-qemu> --probe registers --clock rational --acceptance <aceite.json> --inventory <inventario.json> --output <regs-racional.json>
```

O executável de componente troca somente o `main` e o objeto do despachante.
Esse objeto inclui o fonte original inteiro e a ponte própria. O inventário
aceito identifica o fonte/objeto e o comando de compilação da variante
**system**, distinguindo-a da variante user do mesmo arquivo. Os objetos
originais e os EXE/DLL aceitos não são sobrescritos. O novo objeto e seus
comandos/hashes ficam registrados nos relatórios.

Passaram 185 verificações por relógio: 16 registradores inteiros, D0–D15,
FPSCR, leitura de seis registradores M-system, máscaras de SP/PC e proteção
do campo de exceção do xPSR. Escritas pela ponte conduzem `adds r0,#1` e
`vmov r0,s0` reais, verificando também a interpretação dos bits da FPU.
Um registrador sintético de 128 bits, exclusivo da fixture, verifica recusa
sem chamar seu setter. Os seis controles negativos detectam escrita ignorada,
truncamento de 64 bits e sucesso falso para escrita não suportada.

O callback M-system do backend atual retorna zero para escrita. A ponte
reporta essa limitação, conferida com MSP; não implementa silenciosamente
um setter alternativo. Escritas M-system, backend público completo,
instalação na composição de produção, estado, criação e destruição continuam
pendentes. A implementação GDB original e seus avisos permanecem retidos.

## Escrita M-system no componente ARMv7-M

O probe `system` acrescenta `arm_system.c` e substitui somente o setter
M-system antes vazio em uma cópia composta de `target/arm/gdbstub.c`.
O probe `registers` acima conserva o backend original como referência.
MSP/PSP, PRIMASK, BASEPRI, FAULTMASK e CONTROL agora podem ser escritos
no componente ARMv7-M Main não seguro, excluindo v8-M. O acesso exige
thread dona, BQL, CPU/NVIC vivos e CPU entre fatias. CONTROL preserva
os bancos de pilha, ignora SPSEL em Handler e reconstrói os hflags.

Passaram 203 verificações em cada relógio, legado e racional, com código
Thumb real: restauração de privilégio, troca de pilhas e três máscaras
retendo IRQ pendente até liberação. Um breakpoint na entrada de exceção
confere a pilha MSP ativa e o frame na PSP antes do retorno real.
Oito controles recusam o setter original ausente e três defeitos injetados
somente na fixture: ausência de hflags, troca de pilha perdida e máscara
PRIMASK incorreta. Resultados em `results/2026-12-19-tcg-system-*`.

Esta implementação ainda é um componente separado: não instala a tabela
LqCpuEngine nem altera os EXE/DLL aceitos. O aceite das cinco velocidades,
save/load, criação/mapeamento e destruição continuam pendentes.

## Controle de breakpoints e watchpoints

`debug_points.c/.h` oferecem inserção e remoção nas listas nativas do
debugger, na thread dona sob BQL entre fatias. Inserir a mesma tupla é
idempotente; remover uma tupla inexistente retorna `-ENOENT`. Watchpoints
aceitam leitura, escrita ou ambas, com parada antes do acesso. Tamanho
zero, overflow de 32 bits, EXEC e bits desconhecidos são recusados.
Remover o watchpoint atingido também limpa `watchpoint_hit` antes de
liberar seu nó, para que a retomada não use uma referência liberada.

O probe `points` executa `movs; str; ldr; b .` em TCG real. Confere PC,
registradores, RAM e natureza de cada parada; remove o ponto e retoma
até concluir a leitura. Também verifica duplicação, remoção inexistente,
combinação de acessos, intervalo entre páginas e último byte de 32 bits.
Os controles `--points-control drop-breakpoint`, `drop-write` e `drop-read`
descartam inserções somente na fixture e precisam ser recusados.
Resultados em `results/2026-12-19-tcg-points-*`; a integração da tabela
pública e o ciclo de vida completo continuam pendentes.

## Callbacks públicos de MMIO

`host_io.c/.h` ligam regiões MMIO nativas a `LqCpuHost`, compartilhando
um contexto e contador local por CPU. O wrapper de execução mantém o
pareamento nativo de preparação/processamento icount. Cada acesso recebe
endereço absoluto, tamanho e índice do último ciclo da instrução, desde
zero, conforme a API e seu teste de conformidade. O cálculo usa o saldo
do decrementador e a concessão original da fatia; continua correto depois
de atualizações intermediárias de icount e entre fatias. A soma recusa
overflow. São unidades do modelo icount, sem exatidão física de ciclos.

Os callbacks de leitura/escrita recebem `LqMmioResult` zerado. Um pedido
`exit` solicita a saída nativa da CPU e fica registrado na fatia. As dicas
`holds_until` e `repeatable` são aceitas sem cache ou saltos: o callback
continua sendo chamado. Acessos fora de uma fatia ativa/contexto de CPU,
sem permissão ou fora do intervalo retornam erro de transação.

O probe `host-io` verifica acessos de 8/16/32 bits, duas bases de região,
saída pedida por leitura e escrita, retomada, fatias de uma unidade e
continuidade após 70.001 unidades em uma fatia com refill do decrementador.
O driver compara os 28 eventos com uma tabela independente de endereços,
tamanhos, timestamps e pedidos de saída. Os controles `--host-io-control
cycle-shift`, `no-exit` e `wrong-base` precisam falhar nos dois relógios.

O contexto e os objetos de região pertencem ao chamador e devem permanecer
vivos durante seu uso. Este componente não cria CPU nem publica/remove
mapeamentos; isso continua sendo responsabilidade da integração pendente.
Os resultados estão em `results/2026-12-19-tcg-host-io-*`. Não instala
`LqCpuEngine`, não substitui os EXE/DLL aceitos e não conclui o aceite das
cinco velocidades, instruções aposentadas, save/load ou ciclo de vida.

## Mapeamento ARMv7-M de buffers e MMIO

`arm_map.c/.h` acrescentam mapas por CPU na thread dona, sob BQL entre
fatias, usando seu espaço nativo. Buffers são emprestados, sem cópia;
MMIO usa a ponte `LqCpuHost`. Recusa tamanho zero, overflow, flags inválidas,
MMIO executável e sobreposição com regiões próprias ou preexistentes.
Os metadados de cada região pertencem a um objeto QOM próprio. Referências
nativas à região mantêm esse proprietário vivo após a remoção do mapa.

As permissões READ/WRITE/EXEC de RAM são aplicadas no preenchimento da
TLB, depois da tradução/MPU nativa. Páginas uniformes mantêm o caminho
direto; páginas com limites internos exigem nova verificação por acesso.
O intervalo inteiro do acesso é conferido. A ponte `arm_map_fault.inc`,
acrescentada ao fonte TLB original em uma cópia composta, entrega a falha
pela implementação ARM nativa. O inicializador exige a ligação desse hook.
O inventário aceito vincula fonte, objeto e comando exatos; a compilação
de componente não altera o checkout QEMU nem os EXE/DLL aceitos.

Remover uma região retira sua política e publicação, solicita flush de TLB/TBs e
libera a referência do mapa ao proprietário. O registro por thread é
removido na destruição, permitindo reinicialização. Os buffers, CPU,
contexto IO e host precisam permanecer vivos, e o chamador deve encerrar
e drenar leitores externos antes da remoção/destruição. Isso não fornece
uma barreira de admissão para DMA ou outros produtores externos.

O probe `mapping` verifica código traduzido antes/depois de trocar o
buffer no mesmo endereço (R0=1, depois 9), RAM direta, callbacks MMIO,
retenção de uma referência à região antiga e quatro MemManage reais:
escrita em RO, leitura em WO, execução em NX e leitura de dois bytes
atravessando duas regiões de um byte com permissões diferentes. O teste
aquece a página com leitura permitida antes da leitura proibida, observa
o handler, preservação de registradores/backing e retorno de exceção.
Os controles `--mapping-control widen-read`, `widen-exec` e `no-detach`
injetam defeitos somente na fixture e devem falhar nos dois relógios.
Evidências em `results/2026-12-19-tcg-mapping-*`.

A integração ao perfil, tabela LqCpuEngine, condução pela thread do Core,
save/load, criação/destruição completa da CPU e aceite das cinco velocidades
continuam pendentes. Este mapa reutiliza QOM, RAMBlock, TLB e entrega de
falhas nativos; não constitui uma reescrita desses mecanismos.

## Contagem de instruções separada do avanço virtual

O resultado preparado agora inclui `instructions`: delta do contador bruto
nativo, com publicação do que foi executado antes de retornar ao chamador.
O `icount_process_data` obrigatório continua funcionando: sua atualização
seguinte não conta as mesmas instruções novamente. Icount preciso serializa
as vCPUs, portanto esse delta corresponde à fatia da CPU dona. `slots`
continua medindo todo o decremento, incluindo avanço intencional de espera.
Não é um modelo de aposentadoria ou ciclos físicos de hardware.

O probe `accounting` executa Thumb real e invoca o caminho nativo de skip
durante um acesso MMIO controlado pela fixture. O primeiro orçamento de
oito consome cinco unidades de espera e conta três instruções; o segundo,
sem skip, conta oito. WFI conta uma, CPU já parada e orçamento zero não
contam instruções. O contador bruto ao sair do loop principal também deve
ser 12, conferindo a soma entre fatias e retornos ao agendador. O ensaio
não testa descoberta automática de esperas.
Os controles `--accounting-control count-skips` e `drop-count` substituem
a contagem somente na fixture e devem falhar. Relatórios e regressões dos
demais probes em `results/2026-12-19-tcg-accounting-*`.

Esta mudança prepara os dois contadores da API, sem registrar ainda a
tabela LqCpuEngine ou instalar o componente nos EXE/DLL aceitos. A composição
de parada está descrita abaixo; condução pelo Core, estado, ciclo de vida e aceite das
cinco velocidades do sistema inteiro continuam pendentes.

## Resultado de execução e motivos de parada ARM

`arm_run.c/.h` compõem `LqRunResult` com contadores separados e PC, sobre
a ponte de MMIO e a primitiva preparada. Inicialização exige CPU/NVIC
ARMv7-M Main não v8 vivos, na dona sob BQL entre fatias. Execução mantém
o pareamento icount externo e retorna fora de BQL. O pedido de saída usa
uma flag atômica própria junto ao `cpu_exit` nativo; é a única operação
deste contexto permitida a outra thread. CPU/IO/contexto e produtores
precisam ter suas vidas coordenadas pelo chamador.

Orçamento completo resulta em BUDGET; saída de MMIO, pedido explícito,
yield ou prazo nativo menor que o pedido resultam em EXIT. WFI/CPU parada
resultam em SLEEP. Lockup que desliga o Cortex-M resulta em FAULT. No debug,
watchpoint atingido tem prioridade; o passo precede breakpoint, conforme
o código nativo que ignora breakpoints quando o passo está habilitado.
Um pedido atômico recebido durante classificação é consumido uma vez e
converte paradas comuns em EXIT, preservando causas de debug/falha.

O resultado também mantém a exceção nativa. Retornos que exigem serviço
interno retornam status separado com `has_stop=false` no método bruto;
não se publicam como falha do firmware. O método resolvido descrito abaixo
trata EXCP_ATOMIC; outros serviços continuam explícitos. Uma recusa de contexto/argumentos
retorna erro sem executar nem alterar o resultado do chamador.

O probe `run` cobre 14 fases com CPU real: orçamento zero/positivo,
breakpoint antes da instrução, passo terminando em endereço com breakpoint,
watchpoint antes da escrita e retomada, saída por MMIO, pedido estrangeiro
durante acesso MMIO, pedido pendente, prazo menor, WFI e zero durante sono,
IRQ real com exception return e lockup real provocado por vetor inválido.
A distinção de serviço usa executor sintético que devolve EXCP_ATOMIC,
não a execução de um fallback atômico de guest. Os 14 resultados são
comparados também por um oráculo Python independente de PC/contadores/
exceção/motivo. Os controles `--run-control step-as-breakpoint`,
`sleep-as-budget`, `lockup-as-sleep` e `ignore-request` precisam falhar.
Evidências em `results/2026-12-19-tcg-run-*`.

Isso ainda é composição de componente na dona nativa; não registra o
engine público, não cria/destrói a CPU nem conduz o TCG na thread do Core.
Estado, serviços nativos restantes, integração no perfil e aceite
das cinco velocidades continuam pendentes. Os EXE/DLL aceitos permanecem
inalterados.

## Reset do núcleo ARMv7-M

`arm_reset.c/.h` aplicam os resets nativos de CPU, NVIC, SysTick e DWT,
na dona sob BQL entre fatias, com contadores icount balanceados e sem replay.
Conferem modelo, container, vínculos e dispositivos realizados antes de
modificar estado. Um reset já em curso é recusado. A concessão preparada
é cancelada junto aos contadores nativos; o chamador termina o pareamento
icount e prepara novamente antes de executar. Cancelar uma concessão não
pode virar execução ou avançar o relógio.

SYSTEM preserva o contador local da API; POWER o zera. Ambos preservam
o relógio compartilhado, frequência, RAM/flash, mapeamentos e periféricos
externos. Os níveis externos ainda altos são guardados e reaplicados pelo
GPIO público do container após reset do NVIC/CPU. Pendências de pulsos e
estado ativo são descartados; fontes ainda assertadas voltam a pendentes,
com IRQs inicialmente desabilitadas conforme o reset nativo.

Pedidos do cliente anteriores à fronteira do reset são descartados; os
publicados depois permanecem. Não se sobrescrevem flags nativas de saída
ou trabalho pendente. Pontos GDB e configuração de passo são preservados;
o ponteiro/flags do watchpoint atingido são limpos. A vida dos objetos e
coordenação dos produtores externos continuam sendo do chamador.

O probe `reset` cobre seis resets: três POWER e três SYSTEM, em execução
normal, handler ativo, WFI, watchpoint e lockup reais. Verifica vetores de
boot, SP/PC/Thumb, máscaras, MPU, D0, SysTick/DWT, NVIC, contador local e
global, pontos de depuração, frequência e preservação de SRAM/flash/GPIO/RCC.
Uma IRQ mantida alta atravessa SYSTEM e entra de fato no handler quando
habilitada. O frame da exceção permanece na SRAM após POWER. Um breakpoint
no boot após reset do watchpoint confirma que a causa antiga foi descartada.
O contador bruto final deve ser dez, excluindo as concessões canceladas.

Os controles `--reset-control erase-system-counter`, `lose-level`,
`stale-hit`, `keep-budget` e `skip-systick` precisam falhar nos dois relógios.
Evidências em `results/2026-12-19-tcg-reset-*`. Este reset pertence à
fronteira da CPU; o Core ainda precisa coordenar o reset da placa e de seus
periféricos. Tabela pública, estado/save-load, serviços nativos restantes,
criação/destruição, execução na thread do Core e aceite das cinco velocidades
continuam pendentes. A implementação reutiliza o reset nativo retido, sem
alterar os EXE/DLL aceitos.

## Invalidação explícita após alteração do backing

`lq_tcg_arm_invalidate`, em `debug_memory.c/.h`, invalida código traduzido
depois que o chamador altera diretamente um buffer de RAM/ROM. Mantém a
mesma política de contexto e de pré-validação integral da memória de
depuração, incluindo alias e backing ROMD ativo. Zero bytes não invalida
nada. Overflow, MMIO, buracos e regiões não elegíveis são recusados antes
de qualquer invalidação ou callback.

Cada trecho é convertido para o offset do RAMBlock, com último byte
inclusivo, antes de chamar a invalidação nativa. Endereços do guest não
podem ser usados nesse namespace. Assim, traduções por aliases do mesmo
backing também são removidas. A função não escreve memória e não assume
a responsabilidade do chamador pela sincronização/dirty tracking de suas
alterações.

O probe `invalidate` aquece código pelos endereços original e alias,
altera o backing sem passar pelo caminho de escrita nativo e confere
R0=7 nas duas entradas após invalidar (antes R0=1). Faz também patch de
ROM de R0=3 para 9. Confere os offsets físicos em trecho entre dois RAMs
e nenhuma invalidação em pedidos que atingem MMIO/buraco/NVIC. Os controles
`--invalidate-control drop` e `guest-address` precisam continuar executando
o código antigo e falhar. As regressões da memória de depuração original
também são repetidas nos dois relógios. Evidências em
`results/2026-12-20-tcg-invalidate-*`.

O componente não foi instalado nos EXE/DLL aceitos. A tabela pública,
save/load, serviços nativos restantes, criação/destruição, execução na
thread do Core e aceite das cinco velocidades continuam pendentes.

## Conclusão do fallback atômico nativo

`lq_tcg_arm_run_resolved` acrescenta ao método bruto um laço de serviço para
EXCP_ATOMIC. O passo exclusivo nativo permanece dentro da mesma concessão,
contexto MMIO e medição de instruções. Pedidos de saída e falta de saldo
interrompem antes do passo; a instrução pendente pode ser retomada depois.
Retornos não reconhecidos continuam com `has_stop=false`. O contador
`atomic_services` mede invocações do serviço, não instruções adicionais.
Um escopo TLS transitório impede execução aninhada na mesma dona.

O perfil atual gera código serial, no qual compare/exchange usa o caminho
serial. O probe `atomic` verifica esse caso e solicita conservadoramente
`CF_PARALLEL` no gerador da única CPU para exercitar a emissão real de
EXCP_ATOMIC sobre uma célula de memória servida via callback. Isso não
habilita nem aceita o agendamento paralelo de múltiplas vCPUs. Os bytes
LDREX/ADD/STREX foram conferidos com o assembler/disassembler Cortex-M4.

O ensaio cobre oito fases: operação serial; fallback real com atualização
única sob exclusão nativa; orçamento terminando antes de STREX e retomada
com saldo de uma instrução; pedido de outra thread entre retorno atômico
e fallback, seguido de retomada; saída de MMIO após conclusão da instrução;
e retorno desconhecido explícito (este último usa executor sintético).
Confere timestamps dos callbacks, estado, status de STREX, PC, contadores
e total nativo de 15 instruções. O driver também compara oito linhas com
um oráculo separado. Recursão no callback é recusada sem alterar o resultado.

Os controles `--atomic-control drop-step`, `ignore-exit`, `drop-accounting`
e `outside-exclusive` precisam falhar. Regressões dos métodos brutos de
parada e reset são repetidas nos dois relógios. Evidências em
`results/2026-12-20-tcg-atomic-*`.

O componente não instala a tabela LqCpuEngine nem altera os EXE/DLL aceitos.
Save/load, criação/destruição completa, execução na thread do Core,
integração no perfil, suporte a agendamento paralelo e aceite das cinco
velocidades do sistema inteiro continuam pendentes.

## Snapshot experimental e relógios

`arm_snapshot.c` produz CPU/common, ARM, NVIC, SysTick e DWT sem incluir
RAM/flash nem periféricos da placa. O envelope e os leitores de CPU e
controladores validam e copiam estado sem chamar o carregador nativo.
Esses componentes ainda não implementam a aplicação pública de um load.

O formato atual é **v2**, com cabeçalho de **288 bytes** e registro dos
relógios em 160..287. `clock_capture.inc` é acrescentado à unidade original
completa de icount, vinculada ao inventário aceito, apenas no executável
de teste. A captura ocorre na dona sob BQL entre slices, preservando o
tempo próprio e global, bias e frações. WFI pode deixar o tempo próprio
à frente do global; a projeção compartilhada em ns não é suficiente para
restaurar a CPU. Mudanças de razão seguem a normalização nativa existente.

`clock_wire.c/.h` serializam um registro big endian de 128 bytes, conservando
os bits binary64 legados ou os campos racionais em ps/fase/razão. O envelope
confere projeção global, campos não usados, reservados e compatibilidade
do modo/razão atual. O leitor recusa v1, que não contém esses metadados.
O deslocamento em ns dos controladores continua sendo um plano diagnóstico,
sem autorização para aplicá-lo e perder diferenças de fase.

A campanha atual é `test_tcg_snapshot_clocks_campaign.py`, em
`engine/integration/qemu-static`, com argumentos `build`, `--acceptance`,
`--inventory` e `--output`. Os drivers anteriores de snapshots também
exigem agora `--inventory`. `snapshot_clock_oracle.py` compara os registros
com as execuções reais, incluindo fração após mudança de frequência,
WFI e lockup. Os detalhes do formato e pendências estão em
`docs/85-lqemu-etapas.md`.

Ainda faltam integração da restauração do relógio ao conjunto, validação agregada
de CPU/NVIC/tempo e serviços pendentes, aplicação atômica do load, lifecycle,
tabela LqCpuEngine e integração no Core. As velocidades de 1,00x a 3,00x
continuam exigindo aceite do sistema inteiro, incluindo áudio/DMA.

## Restauração do relógio próprio

`clock_translate.c` calcula `global_atual + próprio_salvo - global_salvo`,
mantendo global, bias e razão atuais. Exige registros válidos, modo/razão
compatíveis e projeção salva não futura. A fase racional usa empréstimo e
transporte antes de conferir a faixa do tempo inteiro. No legado, uma soma
inteira limitada aos valores binary64 dos relógios evita cancelamento e
arredonda uma única vez para o valor mais próximo, com desempate pela
mantissa par. Não depende da precisão de `long double` do compilador.

`clock_restore.inc`, composto após a captura na unidade original de icount,
oferece validação sem publicação e aplicação apenas ao relógio próprio.
Mantém as mesmas guardas de dona/BQL/contexto e exclusão de escritores dos
relógios. Não altera global, bias, contador bruto, concessão, registradores
nem timers dos dispositivos. O espelho legado do relógio racional acompanha
a publicação própria. O chamador conserva CPU e módulo vivos.

O probe `clock-restore` usa execução real, WFI, mudança de frequência e
lockup. Aplica e desfaz alterações na mesma fronteira, incluindo relógios
capturados antes, e compara o estado completo dos relógios. O oráculo
`clock_restore_oracle.py` usa `Fraction` para os vetores de fronteira,
cancelamento, arredondamento e faixa. A campanha correspondente é
`test_tcg_clock_restore_campaign.py`, com `build`, `--acceptance`,
`--inventory` e `--output`. Essa operação isolada ainda não implementa
o load de CPU/NVIC/SysTick/DWT nem a política de eventos e IRQs da retomada.

## Leitura conjunta e elegibilidade de IRQ

`lq_tcg_arm_snapshot_state`, em `arm_snapshot_state.c/.h`, reúne CPU,
controladores, relógio salvo e destino calculado em dados próprios. Confere
vetores fixos/reservados, limites de prioridades e HARD contra a linha
derivada do NVIC. `arm_snapshot_irq.inc` reutiliza os helpers privados na
unidade original completa, usando apenas armazenamento temporário, sem
realizar QOM, chamar load ou publicar IRQs. A composição é vinculada ao
inventário aceito e restrita ao executável de componente.

Linha de IRQ e possibilidade de atendimento são diferentes: máscaras da
CPU não desligam a linha. IPSR e bits ativos também podem divergir por
escritas do firmware em SHCSR; esse caso é diagnosticado e preservado.
Serviços pendentes e pedidos HALT/DEBUG/RESET são reportados sem executar
ações. Sucesso dessa leitura não autoriza aplicação do arquivo recebido.

A campanha `test_tcg_snapshot_state_campaign.py` cobre preempção nativa,
escritas de bits ativos, PRIGROUP 0..7, serviços e casos que passam nos
leitores isolados mas divergem no conjunto. Recebe `build`, `--acceptance`,
`--inventory` e `--output`. O oráculo independente é
`snapshot_state_oracle.py`. Consistência temporal completa, níveis externos
da placa, política de retomada e aplicação atômica continuam pendentes.

## Planejamento temporal para retomada

`arm_snapshot_temporal.c/.h` valida causalidade de DWT/SysTick usando ambos
os relógios salvos e confere as formas de intervalo de SysTick ativo.
Preserva os casos de RVR alterado durante a contagem e timestamps antigos
de um timer desabilitado. A leitura conjunta inclui esse resultado.

`lq_tcg_clock_deadline` calcula uma borda no domínio bruto de ps do Core,
com translação fracionária antes do teto à resolução de 1 ps. `exact_ns_origin`
indica se a projeção inteira de timestamps em ns conserva a fase; uma origem
fracionária precisa de aplicação apropriada, ainda pendente. Eventos vencidos
são planejados para a borda atual, sem executar callback ou enfileirar evento.
A saída é preservada em recusas, incluindo origem fracionária futura ou
deadline que não caiba no domínio finito de `LqTime`.

A campanha é `test_tcg_snapshot_temporal_campaign.py`, com os mesmos
argumentos de build, aceite, inventário e saída. O oráculo independente é
`snapshot_temporal_oracle.py`; os arquivos `temporal-*.bin` são variantes
sintéticas explicitamente identificadas. Aplicação completa de timers,
contagem/fase, política de serviços e load atômico continuam pendentes.

## Runner experimental na fibra do Core

`module_runner.c` liga o runner ARM, a fila própria e o SysTick real à fibra
proprietária, com `LASECSIMUL_LQEMU_OWNED_RUNNER=1`. O padrão permanece
desligado. A composição isolada é feita por `build_owned_runner.py`; não
registra uma tabela pública parcial nem promove os binários de produção.
Operações de SysTick vindas do I/O são encaminhadas inteiras por `run_on_cpu`,
preservando BQL, proprietário e a transação. Um sentinela integra os prazos
da fila própria aos timers nativos. WFI não conta instruções ao avançar tempo.

`test_owned_runner.py` valida a mesma DLL com a opção desligada/ligada,
recargas, 64 autotestes de firmware por execução e limpeza negociada.
`test_owned_speed.py` mede os cinco fatores na mesma CPU em execução e
compara SysTick/UART/PWM nos pinos, além de ritmo ocioso e IRQ100k.
A primeira campanha de velocidade teve seis casos funcionais aprovados,
mas falhou na igualdade exata do SysTick (diferença de mediana de 1 ns).
Também revelou regressão de desempenho em IRQ100k, sem alcançar 3,00x.
Esses resultados não autorizam promoção ou aceite sistêmico; detalhes e
relatórios estão no documento 85. Criação/destruição completa, save/load,
tabela pública, áudio/DMA e múltiplas placas continuam abertos.

`event_budget.h` evita calcular o horizonte máximo quando a fatia candidata
já cabe no relógio, preservando o caminho completo para overflow e a distinção
entre pedido zero e relógio esgotado. `test_event_budget.py` confere limites
e fases contra inteiros exatos; eventos/idle e recargas têm regressões reais.
O ganho isolado do cálculo ainda não comprova ganho sustentado em IRQ100k.

Os diagnósticos opcionais `LASECSIMUL_LQEMU_OWNED_PROFILE=1` e
`LASECSIMUL_LQEMU_TIMER_TRACE=1` ficam desligados por padrão. O segundo aceita
`LASECSIMUL_LQEMU_TIMER_TRACE_FROM_NS` para observar WFI após o boot.
`analyze_owned_wfi.py --index <observações.json> --output <oráculo.json>`
verifica os prazos e os timestamps de pino com frações exatas. A diferença
de mediana do SysTick foi localizada: o caminho anterior salta bias durante
WFI; o próprio preserva a fase e alcança o prazo no primeiro ciclo permitido.
Isso explica a diferença medida, sem declarar igualdade literal entre traces
ou aceite completo. O documento 85 conserva a campanha anterior reprovada.

## Admissão de pedidos de saída

`exit_gate.c/.h` protege CPU e flag do runner durante pedidos admitidos de
`request_exit`. Fechar impede novas admissões; detach exige que as chamadas
admitidas tenham terminado seus acessos. A dona não bloqueia sob BQL esperando
um produtor: o módulo pode devolver pendente e ceder a fibra ao Core. O runner
fechado continua vivo enquanto produtores puderem referenciá-lo. Essa barreira
não cobre pedidos nativos que a contornem nem libera CPU/DMA/módulo.

O Core negocia protocolo 3 pela entrada estendida da DLL e só inicia I/O após
a quiescência explícita da dona, respeitando timeout/retry. A suposição anterior
de que a primeira devolução já era estacionamento falhou no teste com pedido
retido; o relatório permanece no documento 85. DLLs antigas de protocolo 2
continuam com o caminho anterior do host.

`test_tcg_exit_gate.py` cobre CPU real, produtor estrangeiro mantido admitido,
dez mil rejeições tardias, outro runner e controles negativos em dois relógios.
`build_owned_runner.py --gate-probe` cria uma DLL **somente para teste** que
força a espera pela solicitação na fibra real. A opção é desligada na composição
normal. `test_inproc_quiescence.py` reúne timeout/retry controlado, o Core
anterior como negativo e as duas campanhas de DLL real. O backend público e
a criação/destruição completas continuam pendentes.

O rearme experimental agora limita a permissão restante sem cobrar os ciclos
retirados. Na fila virtual principal, durante MMIO da dona, evita também o
kick redundante do notifier quando o prazo já foi aplicado. As outras rotas
continuam notificando. A campanha `irq-owner-rearm-pinned-index.json` passou
o gate IRQ100k (medianas 1,759x próprio / 1,724x nativo / 1,432x controle).
`analyze_owned_rearm.py --held-producer --output <relatório.json>` também
confere sete ciclos de parada com produtor externo retido. A DLL desse probe
é exclusiva de teste. Esses resultados não promovem os binários de produção.

## Construção do núcleo sem a placa STM32 antiga

`arm_core.c/.h` cria um contêiner ARMv7M e um espaço privado de endereços
durante o bootstrap do runtime TCG. Configura Cortex-M4F, clock e NVIC;
o chamador adiciona memória e MMIO. Não instancia a máquina/SoC STM32 antiga,
mas ainda depende dos dispositivos de núcleo ARMv7M nativos.

`test_tcg_arm_core.py --build <base> --dist <diretório novo> --acceptance
<aceite.json> --inventory <inventário.json> --output <relatório.json>` executa
Thumb real, timestamps MMIO, WFI/IRQ/retorno e reset de energia. Roda relógios
legado/racional; `--control wrong-model` e `--control double-clock` devem
detectar as alterações deliberadas. Inventário/fontes nativas, link map,
objetos e entradas próprias são vinculados ao relatório.

O contrato é interno e de bootstrap: BQL, TCG/icount preciso e nenhuma CPU
prévia. Há uma referência do chamador além da referência do pai QOM.
`discard_unrealized` descarta somente um objeto novo, sem mapeamentos nem
tentativa de realização. Depois de realizar, inclusive falha parcial,
retém o grafo e recusa descarte. Não equivale a `LqCpuEngine.create/destroy`:
rollback, aposentadoria completa, tabela pública e construção do MCU por
descritor continuam necessários.

`lq_tcg_arm_core_quiesce_devices` é a primeira fase da aposentadoria desse
grafo. Na dona, sob BQL e entre fatias, exige o gate de saída fechado/drenado
e a fila de trabalho vazia. Antes de alterar recursos, valida o conjunto de
dispositivos/mapeamentos suportado. Cancela o timer SysTick mesmo armado,
limpa três callbacks de clock, desconecta as saídas de IRQ, remove seis
overlays e quatro registros de VMState, e retira os quatro dispositivos dos
pais QOM/barramento/reset. Retém referências explícitas até a futura
liberação da CPU/AS/RCU. Os commits de mapeamento são atendidos na dona antes
de invalidar a ligação CPU do runner. Repetição com o mesmo runner é segura.

O probe aceita `--retire-devices`. Exercita um SysTick pendente, acessos aos
endereços retirados, mudança de clock e reset nativo depois da remoção,
recusas sem BQL/durante MMIO/por outra thread/com trabalho pendente/gate
aberto e dez mil pedidos tardios. Os controles `keep-timer`, `keep-clock`,
`open-gate` e `keep-bus` devem ser detectados. Essa fase não libera a CPU,
seus espaços de endereço, TCG, backing de memória nem callbacks RCU.

`lq_tcg_arm_core_retire_address_spaces` executa a fase seguinte, ainda na
dona sob BQL. `arm_address_space.inc` é composto na unidade physmem original
vinculada ao inventário; usa a definição nativa de CPUAddressSpace sem
copiar seu layout. Confere um único espaço privado, retira o listener,
atende seu último commit enquanto os slots existem, destrói os slots e
enfileira uma confirmação após os callbacks nativos de aposentadoria e
liberação do espaço. A confirmação é consultada por
`lq_tcg_arm_core_address_spaces_reclaimed` enquanto o contêiner estiver vivo.

O probe aceita `--retire-address-spaces`. Mantém um leitor RCU real aberto e
observa os `g_free` efetivos do array e do espaço: o primeiro é liberado na
dona após o commit; o segundo aguarda o leitor. A confirmação não pode
antecipar essa liberação. Controles: `as-keep-listener`, `as-skip-commit` e
`as-early-completion`. `analyze_arm_core_as.py --prefix <prefixo> --output
<campanha.json>` verifica a campanha, preserva as fontes exatas e compara os
timestamps MMIO com frações.

Essa confirmação cobre os callbacks do espaço e de seu armazenamento; não
equivale a drenar os callbacks aninhados de FlatView ou todo o runtime.
CPU/TCG, backing, referências dos dispositivos e contêiner seguem retidos.
O encerramento completo ainda precisa estacionar e retirar a fibra dona
antes de liberar esses recursos e tratar falhas parciais de construção.

`--owner-fiber` no probe usa uma fibra Windows real e uma thread distinta de
I/O. O host pede parada cooperativa, exige retorno da fibra, observa a
chamada real de saída do leitor RCU, elimina a fibra e junta I/O. O controle
`fiber-skip-stop` precisa falhar na guarda de retorno. É um teste da máquina
mínima sem produtores externos; a CPU e o TCG ainda permanecem retidos,
e o encerramento de I/O não representa aceite completo do protocolo Core.

`lq_tcg_arm_core_retire_cpu` exige o retorno definitivo da dona e a confirmação
dos espaços de endereço. Sob BQL e sem `current_cpu`, chama a composição
`arm_retire_tcg.inc` na unidade tb-maint original para limpar TBs/páginas/regiões
de código sem enfileirar trabalho para a dona encerrada. Retira a CPU da lista
e do VMState, limpa GDB e aposenta TLB/cache. A confirmação
`lq_tcg_arm_core_cpu_reclaimed` fica depois dos callbacks RCU dessa retirada.

`lq_tcg_arm_core_release_cpu` exige essa confirmação e nenhuma referência
externa ao objeto CPU. Libera o MPU privado e o objeto CPU. A quiescência dos
dispositivos agora remove também breakpoints, watchpoints, hit e aliases
de hardware enquanto a dona e o TLB ainda estão disponíveis. As referências
do contêiner/dispositivos e o backing permanecem para a fase seguinte.

O probe aceita `--retire-cpu`, que implica a fibra dona e as fases anteriores.
Observa `g_free`/`qemu_vfree`, segura um leitor RCU da CPU/cache, verifica
recusa por referência externa e testa run/exit depois da liberação efetiva.
`--no-debug-seed` conserva TBs até a retirada: a campanha mediu nove entradas
antes e zero depois em ambos os relógios. Com os pontos de depuração semeados,
a tabela já estava vazia pela limpeza anterior; os dois cenários são distintos.
Os controles são `cpu-skip-flush`, `cpu-keep-registration`,
`cpu-early-completion` e `cpu-skip-mpu`. O agregador é
`analyze_arm_core_cpu.py --prefix <prefixo> --output <campanha.json>`.

O bootstrap só pode usar o runtime uma vez, inclusive após falha de realização
ou liberação da CPU: o RR nativo conserva referências estáticas da thread
antiga. Uma recriação nesse estado é recusada antes de realizar. Reinício do
runtime, demais raízes globais, rollback e backend público continuam abertos.
O descarte de grafo/backing e a fase terminal TCG estão descritos abaixo.

`lq_tcg_arm_core_dispose(&core)` conclui a liberação do contêiner construído
com sucesso, depois das fases anteriores. O chamador destaca seus mapeamentos;
a operação exige BQL, dona encerrada e ausência de referências externas em
dispositivos, regiões, clocks de entrada e IRQs. Uma FlatView antiga mantém
os owners vivos e causa recusa até ser devolvida e seu callback concluir.
O link interno de memória é removido/restaurado na verificação, distinguindo
uma referência própria de um pin externo. Depois da validação, as quatro
referências retidas de dispositivos são liberadas, seguidas das referências
do pai/chamador do contêiner. O ponteiro do chamador fica NULL; repetir com
NULL é seguro. Não se deve usar os ponteiros emprestados após sucesso.

`--dispose-graph` no probe implica as fases anteriores. Observa frees reais
do contêiner, três clocks e uma IRQ, testa uma FlatView real retida e pins
de contêiner/dispositivo/clock/região/IRQ, e recusa run/exit após a liberação.
O fluxo do chamador também retira três wrappers de região, espera a liberação
RCU de dois RAMBlocks e só então libera os dois buffers pré-alocados, que o
backend não possui. A posse dos buffers permanece com a aplicação.

Controles: `graph-ignore-core-pin`, `graph-ignore-clock-pin`,
`graph-keep-devices` e `graph-keep-container`. O agregador é
`analyze_arm_core_graph.py --prefix <prefixo> --output <campanha.json>`.
Essa liberação do grafo realizado não trata falha parcial de realização,
nem libera todo o runtime global ou implementa recriação/backend público.
A fase terminal de contextos/JIT está descrita abaixo. As referências dos consumidores precisam ser encerradas pelo chamador.


`lq_tcg_runtime_shutdown()` em `runtime_shutdown.c/.h` acrescenta a fase
terminal de RCU/código/contextos após retirar grafo e backing do chamador.
Exige BQL, nenhuma CPU, retorno da dona, barreira nativa de I/O/detach e
opt-ins. Recusa leitores RCU externos. Retorna recibo de join e bytes de
código/contextos; sucesso repetido é idempotente. `-EIO` informa progresso
parcial e permite repetir fases restantes; essa recuperação ainda não foi
validada com falha de allocator injetada.

O probe `--release-runtime` negocia protocolo nativo 2 em duas threads físicas,
comprova retorno da dona, retira CPU/grafo/backing e encerra RCU/TCG. Observa
join, 128 callbacks recursivos, `MEM_FREE` no prólogo e frees de contexto,
pool e restrições. Testa leitor externo registrado e quiescente, BQL, flags
e repetição. Controles: `runtime-skip-join`, `runtime-skip-code` e
`runtime-skip-contexts`. Agregador: `analyze_arm_core_runtime.py --prefix
<prefixo> --output <json>`. Outras raízes globais, unload arbitrário, rollback,
reinício, tabela pública e aceite da integração no Core continuam abertos.

O probe `--owned-mappings` instala flash, RAM e MMIO pelo `arm_map.c` no
espaço privado, após realizar a CPU; o reset seguinte lê os vetores dessas
regiões. O TLB helper preserva as permissões do mapa e do MPU nativo. A
composição substitui a unidade TLB por sua fonte aceita mais a ponte de
fault existente, sem substituir o binário de produção.

`lq_tcg_arm_map_bound(io)` consulta o registro da thread dona, incluindo
mapas sem regiões. A quiescência do core recusa esse registro: é necessário
destruí-lo antes de invalidar o vínculo de CPU/IO. Isso evita deixar uma
entrada TLS apontando para um contexto cujo core foi liberado.

`lq_tcg_arm_map_destroy_tracked(map, receipt)` retira os mapeamentos e esse
registro, e permite acompanhar a liberação. O recibo separado começa zerado
e precisa continuar vivo até `lq_tcg_arm_map_reclaimed(receipt)`. Cobre apenas
as regiões presentes na chamada, não regiões removidas anteriormente. Uma
FlatView ou referência QOM externa adia o resultado. Os buffers continuam
emprestados; IO e buffers devem permanecer vivos, com produtores parados.

O hook de armazenamento de cada região preserva o allocator escolhido pelo
QOM. Depois de finalizar seus filhos MR e liberar os metadados, a última
região agenda o recibo, atrás dos callbacks de RAMBlock já enfileirados.
Uma única chamada de `drain_call_rcu` não cobre callbacks recursivos: consulte
o recibo, sem esperar com BQL retido. O teste conserva uma FlatView e um pin
externo de RAM, observa os três frees de metadados e dois de RAMBlock, e só
então libera os buffers do chamador.

Controles: `map-ignore-binding`, `map-early-completion`, `map-no-receipt`.
Agregador: `analyze_arm_core_map.py --prefix <prefixo> --output <json>`.
Esse encadeamento de componentes ainda não publica a tabela `tcg-arm`, nem
resolve rollback/recriação, descritor do MCU, integração completa no Core,
auditoria de licenças ou aceite global das velocidades.

`arm_restore_cpu.c/.h` implementa a parte de CPU de uma futura restauração
agregada. Recebe o arquivo, executa o decoder limitado em armazenamento
próprio e só então escreve CPU/common/ARM. Recusas não alteram a CPU/IO;
trabalho nativo pendente e IPSR reservado também impedem a aplicação. Não
chama `vmstate_load_state`. Registradores, xPSR, FPU/FPSCR, MPU, monitores
exclusivos, estado de falha/exceção/energia e ciclos locais são restaurados
usando campos e setters nativos. Os campos A/R/A64 não usados pelo M4 voltam
à forma canônica do arquivo. Mantém as configurações de pontos de depuração,
limpa hits transitórios, refaz hflags, invalida TLB/TBs e cancela a permissão
preparada sem cobrar ciclos. Process/prepare deve preceder nova execução.

Este componente não aplica NVIC/SysTick/DWT nem restaura relógios. O chamador
exclui produtores e escritores, coordena controladores, níveis externos,
serviços pendentes e relógios antes de retomar. Não é `LqCpuEngine.load()`.
O arquivo precisa permanecer imutável durante a validação; a aplicação usa
apenas a cópia decodificada. A fronteira de escrita não contém novas operações
de parsing ou chamadas que retornem falha após alterar campos.

`--restore-cpu` no probe implica os mapas próprios e testa cinco fronteiras
reais: WFI, handler IRQ ativo, retorno de exceção, continuação e WFI após reset.
Muda deliberadamente CPU/FPU/MPU, aplica o estado e exige o arquivo nativo
inteiro idêntico ao anterior, inclusive relógios e controladores. O firmware
retoma de verdade. São 45 recusas com estado preservado por relógio, incluindo
outra thread, ausência de BQL, trabalho pendente, IPSR reservado e entradas
malformadas. A repetição passa e o observador de load nativo permanece em zero.
Controles: `restore-skip-regs`, `restore-skip-fpscr`, `restore-skip-mpu`,
`restore-early-mutate`. Agregador: `analyze_arm_core_restore.py`.

`arm_restore.c/.h` acrescenta uma transação agregada experimental para CPU,
NVIC, SysTick nativo sem binding e DWT. Faz preflight completo dos decoders,
prioridades, tempos, política de serviços, níveis externos e propriedade do
timer antes de aplicar a CPU. Usa planos próprios e pontes incluídas nas
unidades nativas de NVIC/ptimer, sem chamar loaders VMState. RAM e relógio
global/bias/raw icount são preservados; o relógio próprio é traduzido para
a origem global corrente. O chamador exclui escritores/dispatch, mantém o
arquivo imutável e coordena a placa antes de retomar por process/prepare.

O caminho aceita serviços de retorno nativos sem ação pendente; recusa outras
exceções/serviços e pedidos HALT/DEBUG/RESET. Os níveis GPIO externos precisam
coincidir com o arquivo. SysTick ligado ao Core, inclusive desativado, causa
recusa. Origens deslocadas por fração de ns continuam explicitamente sem
suporte neste caminho nativo; sua aplicação correta na fila Core permanece
pendente. Isto não completa `LqCpuEngine.load()` ou a integração pública.

Notificar/rearmar um timer em WFI pode fazer o QEMU adiantar o relógio de forma
síncrona. `lq_tcg_clock_hold_native_warp()` protege a transação com escopos
aninhados, sem eliminar kicks/notificações. A composição precisa instalar a
consulta do hold na entrada de `icount_start_warp_timer`; o probe faz essa
alteração na cópia ligada à fonte aceita. Fora do hold, o caminho original
permanece ativo. `lq_tcg_clock_publish_completed_single()` publica só tempo já concluído,
nos dois modos e com uma CPU privada, sem avançar own ou cobrar instruções;
eventos vencidos precisam ser servidos antes de continuar guest.

A quiescência agora recusa holds abertos e baixa a antiga saída NVIC antes de
desconectá-la. Uma IRQ SysTick já pendente demonstrou que desconectar sozinho
deixava HARD na CPU e impedia o retorno da fibra. A fila/IRQ nativa é realmente
exercitada pelo teste, seguida de todo o descarte RCU/TCG.

`--restore-state --release-runtime` testa identidade na mesma época, rejeições,
uma restauração +125 ns com repetição real de duas instruções e uma nova
restauração +750 ns após reset. A segunda reage ao cancelamento correto do
timer pelo reset; SysTick dispara em 2.125 ns e DWT chega a 139 (123+16).
Há 17 instruções reais, MMIO em 250/312/937/1.000 ns e zero loads nativos.
O intervalo inicial de 16 ciclos é preparado pela API nativa do ptimer como
setup de componente; não é uma escrita guest em CVR. A campanha inclui nove
controles e as regressões de CPU-only/disabled: `analyze_arm_core_state.py`.

O save distingue agora o formato v2 nativo do v3 com SysTick ligado ao Core.
No v3, a seção própria de SysTick inclui `ptimer_snapshot_wire.c`: registro
numérico big-endian de 112 bytes, sem ponteiros/padding, com reservados zero.
Envelope/CPU/controladores/plano temporal decodificam o arquivo, mantendo os
timestamps históricos no domínio lógico e planejando o prazo Core em ps.
O caminho nativo de restore recusa v3 explicitamente antes de escrever.
A transação agregada v3 está em `arm_restore_core.c`, com as restrições de
fronteira e de propriedade descritas abaixo; não substitui o backend público.

A composição precisa incluir `ptimer_snapshot.inc` após `ptimer_core.inc`,
ligar `ptimer_snapshot_wire.c` e compor a unidade DWT original com chamadas
de relógio redirecionadas para `arm_dwt_clock.c`. Com binding, o DWT usa a
mesma origem lógica do timer; sem binding, usa o caminho nativo. São dona/BQL
e época comum ao fazer bind/unbind. O save exige fila sincronizada à fronteira
global; não é suficiente que seus ns arredondados coincidam.

`--snapshot-bound --release-runtime` prova save/decode v3, plano sintético
fracionário, leituras reais de DWT durante avanço/rebase controlados da fila
e recusa de aplicação pela transação nativa. Depois, executa a restauração
nativa anterior e todo o descarte. Não executa CPU durante aquele avanço
controlado, portanto não prova retomada agregada com binding Core. A campanha
`analyze_bound_archive.py` verifica os dois relógios, quatro controles e a
regressão do builder de snapshot anterior. Nenhum aceite de velocidade ou
redução da auditoria de licenças decorre desses testes.

`lq_tcg_arm_restore_core()` aplica v3 na CPU privada única, em fronteira
own/global coincidente e fila Core sincronizada. Recebe o binding e um novo
host lógico persistente. Valida todo o plano e agenda o timer antes do commit
das demais pernas; `changed` só é chamado depois de CPU/NVIC/SysTick/DWT e
relógio estarem coerentes. As funções privadas de CPU separam check e commit
do plano previamente decodificado, evitando um segundo parsing após a escrita.
O caminho nativo continua recusando v3, e o novo caminho recusa v2.

`--restore-core --release-runtime` executa a IRQ externa e reexecuta uma de
suas instruções depois de restore +62,5 ns, com binding vivo e MMIO corretos.
Uma segunda aplicação após reset, em origem +687,5 ns, dispara SysTick pela
fila Core em 2.062,5 ns e lê DWT=139. São 16 instruções guest, sem cobrar
avanços ociosos como instruções; a pendência SysTick é verificada sem executar
seu handler. O binding é retirado na quiescência, antes do descarte RCU/TCG.
`analyze_arm_core_v3.py` verifica os dois relógios, sete controles e as
regressões nativa/CPU-only, com fontes exatas congeladas. Oito bytes de ticket
diagnóstico são normalizados no oráculo v3 de mesma época; nenhum campo
funcional é ignorado. Fila inteira, demais produtores/serviços, rollback,
tabela pública e integração por descritor continuam fora deste aceite.

`arm_core_chip.c/.h` acrescenta a configuração do bootstrap por imagem de chip
v3: modelo próprio `cortex-m4f`, arquitetura `armv7em`, frequência de reset,
IRQs externas e prioridade explícita. A cópia genérica em `lqemu/chip_cpu.h`
não retém ponteiros do descritor. A ponte só publica um plano aceito; entradas
malformadas, modelo não suportado, topologia ausente ou limites nativos
incompatíveis não alteram o grafo. v1/v2 não carregam prioridade e são recusados
por esta construção, embora o leitor genérico continue aceitando-os.

`--chip-config --restore-core --release-runtime` usa o descritor de referência
na CPU real. `--chip-profile variant --release-runtime` gera uma variante
sintética de 8 MHz/128 IRQs/5 bits e verifica objetos nativos, instruções e
MMIO no período correspondente. Ela não representa um novo MCU de produção.
O builder isola o leitor novo com prefixo de símbolos, pois o TLB retido já
embute o leitor anterior. As fontes dos dois consumidores não são misturadas
nem se modifica a base aceita. `analyze_arm_core_profile.py` confere os dois
perfis, dois relógios, cinco controles e o log standalone C/C++. Ainda não há
registro `tcg-arm` ou criação/destruição pela API pública.

`ptimer_owned.c/.h` fornece uma implementação própria opt-in do contador
periódico usado pelo SysTick, com aritmética de 128 bits, transações e interface
VMState compatível com a ponte privada. `--owned-ptimer` usa um cabeçalho isolado
no diretório do ensaio e substitui o objeto ptimer no link; não altera a base
aceita. A implementação foi desenvolvida e conferida com documentação, testes
e consulta ao comportamento/código de referência; não é uma alegação de clean
room ou de liberação jurídica das dependências.

`analyze_owned_ptimer.py` verifica 576 casos básicos, 144 cenários adicionais
com 4.311 linhas idênticas à referência, três controles negativos e a execução
Core v3 nos dois relógios (10.502/10.496 verificações, 16 instruções guest).
As observações anteriores com divergências são preservadas. O getter durante
uma transação mantém o prazo antigo até o commit, inclusive quando o período
muda; callbacks podem reconfigurar o timer dentro da transação de disparo.

O aceite é restrito ao caminho MCU privado com icount e aos casos observados.
Continuam pendentes o domínio extremo dos contadores/períodos, equivalência
da limitação de frequência sem icount/qtest, migração nativa geral e instalação
na biblioteca completa. A precisão ampla da divisão de 128 bits também não
implica equivalência a todos os arredondamentos da referência. A base de
produção e as 247 pendências de auditoria permanecem iguais.

`analyze_owned_ptimer_ranges.py` amplia a campanha: 144 cenários sem
icount/qtest, 240 cenários com contadores/períodos grandes representáveis e
oito verificações de segurança de overflow. O limitador de frequência ajusta
o período inteiro antes de multiplicar pelo contador; aplicar um mínimo ao
prazo final não conserva a interface. O getter reproduz a precisão conservadora
da divisão de referência, inclusive ao decidir a permanência em zero. Os dois
defeitos são detectados por controles com fontes alteradas somente na cópia
isolada. A regressão de 576 casos e os 144 traces originais passam, assim como
restore v2 e v3 reais nos dois relógios. Essa campanha substitui a limitação
anterior para os casos observados, sem alegar prova de todo o domínio.

Os cenários grandes evitam o overflow assinado da multiplicação fracionária
na referência. A política própria recusa agendamento quando a duração ou a
soma com a origem não cabem em int64, e cancela o incremento de wrap que não
cabe em uint64. Esses oito checks não usam comportamento indefinido nativo
como oráculo. Períodos sub-nanosegundo com intervalo truncado a zero, migração
nativa geral e build/auditoria da biblioteca completa continuam pendentes.

`stage_mcu_ptimer.py` instala o contador e seu cabeçalho em uma cópia do perfil
MCU, validando todos os destinos antes de escrever. Também normaliza caminhos
Windows nos nomes de grupos e nas diretivas `#line` do gerador de trace. Essas
duas adaptações corrigem o build novo; não substituem o gerador nem alteram a
licença dos arquivos retidos. `build_ptimer_candidate.py` recompila o produtor
completo e compõe a DLL com `system/main.c` e a unidade de exports, preservando
os binários aceitos e os logs de tentativas anteriores.

`analyze_ptimer_producer.py` confere 11.236 arquivos congelados, o inventário
de 682 objetos sem origem pendente e o firmware `ptimer-contract`: oito casos
de 32 IRQs SysTick por relógio, com recarga e seleção CPU/ref, pelo Core em
fibra. As linhas DWT são idênticas à referência nos modos legado/racional.
O recurso Windows de versão é associado ao fonte e às dependências observadas
pelo Ninja, serializadas explicitamente para o inventário.

A auditoria de avisos da candidata experimental mede 1.401 entradas: 1.156
sem atenção e 245 pendentes, substituindo as duas entradas do timer. A base
aceita continua com 1.154/247. Isso não é promoção de produção, liberação
jurídica, replay integral dos gates anteriores ou aceite de velocidade. A
integração pública TCG, migração geral e casos sub-nanosegundo continuam abertos.

`test_three_engine_speed.py` exercita esse produtor numa sessão real com
GHDL/FPGA, worker PLC e firmware STM32, ligados em FPGA -> PLC -> MCU -> FPGA.
`analyze_three_engine_speed.py` confere 14 execuções/112 amostras nos dois
relógios, cinco fatores/Livre, troca ao vivo, pausa e encerramento da fibra.
Cada caso usa um processo novo; não prova recriação do runtime. A coleta
ocorre 5 ms após cada scan PLC, sem afirmar a fase de todas as bordas nem
taxa sustentada. Transporte dos gráficos, áudio/DMA e API pública seguem
pendentes. A evidência não promove a candidata a binário de produção.

`arm_slice.c/.h` compõe uma transação completa de preparação, execução e
fechamento do contador nativo para um runner ARM já inicializado. A dona entra
e sai fora da BQL, sem par nativo aberto. Primeiro processa o trabalho admitido
da CPU sob BQL, incluindo commits do espaço de endereços; depois prepara,
executa pelo resolvedor existente e fecha o par mesmo quando retorna um serviço
nativo ainda não resolvido. As recusas de entrada preservam a saída e não abrem
um par. O gate fechado impede execução; a observação não substitui a posse do
tempo de vida dos objetos. O chamador exclui mudanças de lifecycle, inclusive
nos callbacks do trabalho admitido.

`test_tcg_arm_core.py --run-transaction --compare-prepared --chip-config
--owned-mappings --owned-ptimer --release-runtime` compara os dois caminhos no
mesmo executável e nos dois relógios, com processos novos. Verifica as mesmas
15 instruções e quatro timestamps MMIO, sete recusas, orçamento zero acordado
e em WFI, breakpoint sem executar instrução, recusa de reentrada por MMIO,
serviço desconhecido explícito e nove pares completos por caso novo. Os controles
`slice-skip-process` e `slice-skip-work` detectam omissões do fechamento e do
trabalho pendente. `analyze_arm_slice.py` confere as fontes congeladas antes do
build, os quatro casos positivos, quatro negativos e a retirada completa.

Isso ainda não registra `tcg-arm` na tabela pública. A transação não fornece
create/destroy, rollback, recriação do runtime, política completa de serviços,
publicação de relógio/eventos ou avanço ocioso. Não mede velocidade sustentada.

`arm_instance.c/.h` reúne a posse do grafo, configuração copiada do descritor,
callbacks, IO, runner, mapa e recibo de retirada. A construção tem duas etapas:
new valida/copia os dados e possui um core novo; realize tenta a realização
nativa. Uma recusa anterior à realização mantém FRESH e permite descarte.
Uma realização nativa parcialmente falha fica FAILED e continua possuída;
não há rollback desse caso nem registro público `tcg-arm` nesta etapa.

A dona anexa o executor e publica o gate, mapeia os buffers emprestados e
executa fatias completas. close_owner fecha admissão, drena pedidos, retira
mapas, aplica trabalho da CPU, desativa dispositivos e inicia a retirada de AS.
Após a saída permanente da fibra, try_dispose avança recibos, liberação da CPU,
reclamação dos mapas e descarte do grafo/instância. O chamador espera fora da
BQL e mantém buffers e todos os usuários do handle sob seu controle. O retorno
zero limpa o handle; não libera os buffers do chamador nem o runtime global.

`test_tcg_arm_core.py --instance --owned-ptimer` verifica esse caminho nos dois
relógios. O teste destrói o blob do descritor antes de realizar a CPU, confirma
as 15 instruções e quatro acessos MMIO, aceita request_exit de uma thread
externa e recusa chamadas tardias antes/depois da liberação observada da CPU.
Uma FlatView retida impede concluir a reclamação dos mapas; um pin no core
impede descartar o grafo. Os frees de CPU, core, instância e dois buffers são
observados. Os controles instance-skip-map-receipt e instance-early-cpu-release
detectam omissão de espera e indicação prematura de CPU liberada.
`analyze_arm_instance.py` verifica duas execuções reais, quatro controles e
quatro regressões dos caminhos preparado/transacional. A fábrica pública,
rollback parcial, recriação e integração definitiva no Core continuam abertos.

As operações verificadas de `arm_instance` agora encaminham IRQ,
registradores GDB, memória de depuração, pontos de parada/vigia, invalidação
e snapshots nativo/Core às primitivas reais. Exigem READY/proprietária/fora
do BQL e devolvem status explícito. Save com buffer curto informa o tamanho;
as demais recusas de leitura/save preservam as saídas. A restauração mantém
as precondições de fase, origem e exclusão de produtores e não inclui RAM.
O ensaio usa os dispatchers GDB vinculados ao inventário, com o setter
M-system próprio anterior, sem copiar uma tabela privada de registradores.

`test_tcg_arm_core.py --runtime-operations --owned-ptimer` verifica as
operações na ponte de I/O/fibra própria. `analyze_arm_instance_ops.py` confere
quatro positivos, oito controles negativos e 30 regressões com fontes
congeladas. Os controles detectam falta de proteção de thread, ausência de
watchpoint, código antigo após omitir invalidação e load omitido. A fábrica
pública ainda precisa receber configuração de descritor/tempo e representar
os erros que a API v1 não expressa; a tabela v1 continua sem `tcg-arm`.

O provedor experimental `arm_engine.c` agora implementa a tabela pública
adicional v2, `LqCpuEngineChecked`, com lookup próprio e ligação condicional
`LQEMU_WITH_TCG_ARM_CHECKED`. Mantém o layout/lookup v1. Recebe descritor v3,
separa create/start/close, conserva handles em recusas e não transforma um
serviço nativo desconhecido em parada pública. `time_status` preserva a
contabilidade quando a conclusão temporal falha depois da execução.

Seu perfil é um runtime exclusivo com a fila nativa. Mantém hold de warp,
publica fronteiras concluídas e despacha timers. Idle respeita o limite do
chamador/primeiro timer e cobra ciclos ociosos sem instruções. Kick interno
após WFI é diferente de pedido explícito do gate. Uma fronteira fracionária
não usa seu teto como tempo já transcorrido; a fase restante é publicada no
avanço sem evento. O modo legado recusa períodos/instantes não representáveis.

`analyze_arm_public_engine.py` confere 27 positivos, 14 negativos, oito
regressões e um teste portátil v1, incluindo 16 MHz nos dois relógios e
168 MHz racional. Os fontes nativos/de teste e a biblioteca portátil têm
snapshots anteriores à execução. O artefato de biblioteca para o Core,
ligação ao Scheduler/fila própria, múltiplos runtimes/recriação, demais
arquiteturas, licenças e aceite de desempenho permanecem pendentes.

O artefato `lqemu-cpu-arm.dll` agora é ligado por
`build_checked_arm_library.py` a partir de 456 objetos verificados, sem o
ensaio monolítico ou wrapper DLL legado. `arm_library_profile.c` fixa os gates
de ciclo de vida somente nessa biblioteca; outras consultas de ambiente usam
o UCRT original. O host não precisa configurar as flags internas do ensaio.
Os dois lookups públicos e os exports herdados de Pixman/Slirp/inventário são
registrados, e não há export `lqemu_main`.

O cliente MSVC `cpu_checked_dll_client` usa somente Win32/CRT e cabeçalhos
públicos, resolvendo a tabela dinamicamente. Verificou todos os métodos,
firmware/SysTick/idle/snapshots e memória do CRT do host. Nove casos cobrem
16 MHz nos dois relógios, 168 MHz racional, ambiente conflitante e recusas.
`analyze_checked_arm_library.py` confere esse resultado e a composição por
hashes. A DLL fica carregada até terminar o processo; sua integração no Core
e fila própria e a prova de descarregamento global permanecem abertas.

O Core agora possui `CheckedCpuSession`, ligado pelo alvo
`lqemu_checked_host`. Copia metadados na construção e carrega/cria/inicia
somente em `start()` na worker: carregar na thread principal deixava seu
leitor RCU fora do fechamento. Preserva buffers mapeados e captura exceções
dos callbacks. A publicação do handle e exit concorrente são sincronizados.
O teste com o Scheduler real passou 14 casos nos dois relógios, nas taxas
1/1,5/2/2,5/3/Livre e com falha de callback; dados e timestamps permanecem
iguais. Grants são fixados pela fixture, não calculados para circuitos gerais.
A seleção padrão dos MCUs, fila própria e aceite sustentado continuam abertos.

`CheckedCpuScheduler` agora calcula grants a partir do próximo evento não
Quiet e do relógio racional, publica escritas e commits de leitura pela fila
do Core e aguarda entradas no mesmo instante antes de executar. O ensaio
automático passou 28 casos do driver e 14 regressões da sessão, incluindo
168 MHz racional, fronteira de leitura, grants de um ciclo e cancelamento.
Três mutações isoladas confirmam a detecção de antecipação MMIO e de entradas.
O perfil ainda exige produtores discretos serializados na worker; horizonte
contínuo do solver, seleção no McuComponent, RCC, fila nativa e aceite de
vazão sustentada continuam pendentes.

O perfil `Inputs::Continuous` do driver usa timers após aceitação e publicação
do passo do solver. Uma instrução/ciclo por fronteira evita antecipar leituras
de entradas contínuas. A campanha com Capacitor/CircuitGroup reais e rollback
passou 14 casos contínuos, 42 regressões nativas e a suíte do Scheduler. Um
analisador por frações reproduz as amostras RC a 16/168 MHz. A seleção pela
sessão completa e o aceite de desempenho desse perfil continuam abertos.

`SimulationSession::loadCheckedMcuFirmware` agora seleciona o provedor para
uma imagem explícita no McuComponent real. A carga roda pela worker mesmo
pausada, fora do mutex, sem arena/processo; MMIO reutiliza módulos e pinos do
adaptador. IRQ de leitura espera o retorno nativo; parada/retirada usam a
fila de comandos, tokens fracos e buffers retidos. A campanha passou 76 casos,
incluindo 18 na sessão elétrica completa. Frontend/ELF, tradução automática
de IRQ dos adaptadores, placas completas e aceite sustentado seguem abertos.

## Primitiva Xtensa LX6/LX7

`xtensa_run.c` reutiliza prepared_run/host_io/exit_gate e compõe PC e motivos
de parada para esp32/esp32s3. O [ensaio R06](../../../docs/auditoria/XTENSA_EXECUCAO_R06.md)
executa instruções Xtensa reais, orçamentos até 70.001, callbacks MMIO,
saída por outra thread, breakpoint/passo e WAITI. Os dois núcleos de cada
chip foram exercitados em processos separados. Não registra provider checked
Xtensa, não valida boot ESP-IDF ou simultaneidade dos núcleos e não mede
ciclos físicos ou desempenho sustentado.

`xtensa_core.c` acrescenta o [grafo próprio R06](../../../docs/auditoria/GRAFO_XTENSA_R06.md),
com CPU, relógio e raiz de memória por núcleo, estado extra LX7 e IRQ externa
após WAITI. Há dois núcleos residentes, com execução do selecionado em cada
processo, memória privada/compartilhada e três frequências ensaiadas. O grafo
realizado permanece fixado: retirada, runtime checked/Core, boot e execução
simultânea determinística continuam pendentes.

O perfil opt-in `LQEMU_XTENSA_RETIRE_EXPERIMENT` acrescenta
[retirada terminal dos grafos](../../../docs/auditoria/RETIRADA_XTENSA_R06.md),
com fechamento de IRQ/timers, espaços principal/ER, join real da thread RR,
invalidação de TBs e liberação de CPU/grafo após recibos RCU. O runtime global
continua sem restart/unload; provider checked/Core e sessões reutilizáveis
permanecem pendentes. O modo padrão não liga essa composição de retirada.

O [dono direto experimental](../../../docs/auditoria/XTENSA_DONO_DIRETO_R06.md)
substitui os hooks RR por criação e execução na própria thread chamadora,
com prepare/process explícitos e serviço de trabalho nativo entre fatias.
Passaram 24 processos nas threads principal/secundária, incluindo MMIO,
debug/WAITI/IRQ e retirada protegida por RCU. A barreira comum exige join
no RR ou retorno do callback/TLS no modo direto; este não cria thread RR
ou fibra. Não registra tabela checked nem resolve o runtime global.

`xtensa_instance.c` liga o descritor v3 ao dono direto e ao novo `host_map.c`,
com [instâncias e mapas protegidos](../../../docs/auditoria/XTENSA_INSTANCIA_MAPAS_R06.md).
A política R/W/X entra após a tradução nativa Xtensa, incluindo refill em
subpáginas; buffers só saem após recibos de CPU/mapas. Passaram 24 processos,
oito negativos e as regressões anteriores. O mapa ARM anterior permanece
separado. A etapa posterior
[checked/Core Xtensa](../../../docs/auditoria/XTENSA_CHECKED_CORE_R06.md)
acrescenta tabela v2/bootstrap, relógio racional, WAITI/CCOMPARE e circuito
real nos seis fatores. É um perfil de um core 0/boot por processo; mantém
o módulo fixado depois de ativar. Runtime reutilizável, unload, placa
completa e os demais gates continuam abertos.

O [serviço Xtensa retido](../../../docs/auditoria/XTENSA_SERVICO_CORE_R06.md)
acrescenta épocas reutilizáveis de firmware, com mapas/callbacks retirados
por recibos RCU, limpeza de estado arquitetural e relógio nativo monotônico.
A API de serviço e sample/join/begin são as mesmas usadas pelo Core para ARM;
o perfil Xtensa ainda é de um core 0, frequência fixa e boot terminal.
Os ensaios cobrem 2.112 épocas e 72 firmwares no circuito real, sem aceitar
multicore, reinício/unload global, RSS estável ou placa Espressif completa.

O [perfil de dois núcleos](../../../docs/auditoria/XTENSA_DOIS_CORES_R06.md)
estende esse serviço a dois grafos compatíveis. Vistas RAM com proprietários
independentes compartilham um RAMBlock; quatro controles detectam TB obsoleto
quando se usam blocos separados. O Core passou em 24 coortes/três épocas,
conservando fronteiras, fases individuais e leases entre fechamentos. Não
equivale a boot/IPC/IRQ intercore do SoC ou a TCG paralelo em threads host.
