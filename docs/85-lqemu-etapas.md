# 85. LQEMU: registro das etapas (desde 2026-12-17)

O desenvolvimento do LasecQEMU aprovado sobre a auditoria do [documento 84](84-auditoria-lqemu.md), na ramificação `lqemu`. Cada
etapa registra a linha de base, o que mudou, os testes, os benchmarks, as divergências, as decisões e as limitações. A versão estável
continua saindo do `main`; o QEMU de referência (`devices/qemu-esp32`) continua inteiro.

Marcas, como no documento 84: **[M]** medido, **[C]** do código, **[H]** hipótese.

## Ordem aprovada

| Etapa | Conteúdo | Situação |
|---|---|---|
| 0 | completar os benchmarks e congelar a referência | feita |
| 1 | criar a estrutura do LQEMU | feita |
| 2 | interface de CPU | API e conformidade feitas; o adaptador do TCG vem com a etapa 4 |
| 3 | eliminar processamento ocioso (P1, P2, P3) e o custo de sincronizar o tempo | feita: aceite completo passou, QEMU promovido no ramo |
| 4 | integração como biblioteca (P5, quatro modelos de execução) | em andamento: o modelo da thread de simulação medido |
| 5 | descritores XML (STM32F405, depois F401) | a fazer |
| 6 | motor de tempo e eventos | a fazer |
| 7 | motor de sinais | a fazer |
| 8 | memória e MMIO | a fazer |
| 9 | primeiro STM32 no motor novo | a fazer |
| 10 | DMA e periféricos de alto desempenho | a fazer |
| 11 | segundo STM32 só por descritor | a fazer |

Depois: ESP32, ESP32-S3, AVR e RISC-V.

## Etapa 0: benchmarks e referência congelada

**A referência**: a versão v0.0.136 (tag `v0.0.136`, commit `3b78a10f0`), QEMU xtensa `7a8ab2f7…`, arm `2fc5b208…`. Os
executáveis estão no git com a tag; `scripts/qemu.py rollback` e o próprio git os recuperam.

**O que entrou**: a suíte `engine/benchmarks` ([README](../engine/benchmarks/README.md)):

- `run.mjs`: roda casos contra a referência e uma candidata em rodadas intercaladas, guarda cada rodada, a máquina e os hashes num
  JSON;
- os firmwares de medição que estavam só na pasta de rascunho das sessões anteriores, agora no repositório: as cargas de SPI do estudo
  dos documentos 81–83, o custo de um acesso, o HAL, o ocioso, e o SPI do ESP32 (projeto PlatformIO com uma variante por ambiente);
- três benchmarks que faltavam (documento 84, seção 24.2): ponto flutuante (`fp`) e interrupções periódicas a 10, 50 e 100 kHz
  (`irq-*`).

Ainda faltam (seção 24.2 do documento 84): FreeRTOS com várias tarefas, timers simultâneos, I2S com áudio por DMA, ADC com DMA, dois MCUs
conversando, e o cenário de servidor com oito sessões. Entram nas etapas em que forem o critério.

**A linha de base** [M] (`engine/benchmarks/reference/v0.0.136.json`, 5 rodadas, mediana; máquina sem sessões ativas):

| Caso | Referência | Caso | Referência |
|---|---|---|---|
| STM32 SPI 42 MHz, só envio | 606 ns/byte | ESP32 SPI 40 MHz, `transfer()` | 1.291 ns/byte |
| STM32 SPI 42 MHz, `transfer()` | 969 ns/byte | ESP32 SPI 40 MHz, `writeBytes()` | 135 ns/byte |
| STM32 SPI 42 MHz, DMA | 222 ns/byte | ESP32 SPI 5 MHz, `writeBytes()` | 194 ns/byte |
| STM32 SPI 5,25 MHz, só envio | 972 ns/byte | ESP32 cálculo e `printf` | 9,50x |
| STM32 `HAL_SPI_Transmit()` | 555 ns/byte | ESP32 I2C | 4,96x |
| STM32 leitura de periférico | 92 ns | ESP32 ADC | 11,5x |
| STM32 ponto flutuante | 3,43x | ESP32 LEDC | 24,4x |
| STM32 interrupção 10/50/100 kHz | 16,3x / 4,26x / 2,14x | ESP32 I2S | 27,4x |
| STM32 UART / I2C / GPIO / PWM / ADC | 1,36x / 2,74x / 2,47x / 3,01x / 14,7x | ESP32 dois núcleos | **0,66x** |
| STM32 ocioso, tempo real | 10 % de um núcleo | ESP32 piscando LED, tempo real | 7 % |

O mais fraco: **o ESP32 com os dois núcleos ocupados não chega ao tempo real** (0,66x). Os tempos por byte do SPI dão o tempo real a
40/42 MHz quando ficam abaixo de 190–214 ns.

## Etapa 1: a estrutura

`engine/` ([README](../engine/README.md)), com as pastas da arquitetura definitiva: `cpu/`, `core/`, `signal/`, `periph/`, `ip/`,
`chips/`, `integration/`, `third_party/`, `tests/`, `benchmarks/`. Cada pasta diz o que vai abrigar e em que etapa. O código é C11 sem
dependências (compila no MSVC do Core e no GCC do QEMU); `engine/CMakeLists.txt` compila e testa com CTest.

Diferenças em relação à hipótese da seção 30 do documento 84: `ip/` e `chips/` no lugar de `vendors/` e `devices/` (o que se
reaproveita entre chips é a versão da IP); o TCG não ganha cópia em `third_party/` enquanto for usado de dentro do QEMU de
referência.

## Etapa 2: a interface de CPU

`engine/cpu/include/lqemu/cpu.h`, versão 1: uma tabela de funções (`LqCpuEngine`) que cada mecanismo de execução implementa.

- `run(cpu, orçamento)` executa até gastar o orçamento **em ciclos** (não em instruções), dormir, ou ter de voltar; nenhuma chamada por
  instrução;
- regiões de memória comum (acesso direto pelo código gerado) e de MMIO (chamam o MCU Engine);
- cada acesso de MMIO leva o ciclo exato em que acontece, e devolve até quando o valor vale, se pode ser repetido e se a CPU deve voltar;
- linhas de interrupção, contador de ciclos, registradores e memória para o GDB, breakpoints, watchpoints, invalidação de código e
  salvar/restaurar o estado.

`cycles_per_instruction_exact` diz se o mecanismo já soma o custo real de cada instrução ou ainda conta um ciclo por instrução, como o
icount do QEMU de referência: o tempo por ciclo é da etapa 6, e não se confunde com o tempo por instrução.

Para a interface ser testada antes do TCG, uma CPU de teste (`cpu/test/lqemu_test_cpu.c`) executa listas de operações com custo em
ciclos. O teste de conformidade (`tests/cpu_api_test.c`) vale para qualquer mecanismo: orçamento nunca ultrapassado, instrução inteira
ou nada, ciclo exato do MMIO, sono e despertar por nível de linha, pedidos de saída. Passa (MSVC, `/W4` sem avisos).

**O adaptador do TCG** (`cpu/tcg/`) precisa do QEMU compilado como biblioteca, que é o protótipo P5 da etapa 4: só ali o MCU Engine
passa a conduzir a CPU. Por isso a etapa 2 entrega a interface e a conformidade, e o primeiro mecanismo real chega com a etapa 4.

## Etapa 3: o processamento ocioso e o custo de sincronizar o tempo

### O diagnóstico [M]

Um STM32 dormindo em `WFI`, acordado só pelo SysTick a 1 kHz, gastava 10 % de um núcleo no QEMU e 3 % no Core, em tempo real. O
rastreio do passo travado (`LASECSIMUL_LOCKSTEP_TRACE=1`) mostrou a causa, que não é o SysTick:

- o Core publica o horizonte (até onde o QEMU pode ir) ~10 mil vezes por segundo, sempre 5 ms à frente do próprio relógio;
- em tempo real, o relógio do Core anda em passos de ~0,4 ms (o ritmo em que ele dorme e acorda), e cada passo tocava a campainha do
  QEMU;
- o QEMU, parado no horizonte, acordava, andava 0,4 ms de tempo do chip (13 µs de computador) e parava de novo: **2.600 sincronizações
  por segundo** para um chip sem nada a fazer.

No ESP32 piscando um LED o quadro é outro: ~300–400 sincronizações por segundo, mas cada uma executa ~0,3 ms de computador. O FreeRTOS dos
dois núcleos acorda a 1 kHz e o tratador roda de verdade; ali o custo é o de executar e de entrar e sair do código traduzido a cada
interrupção, não o de sincronizar.

### P2: o QEMU só segue quando o horizonte anda uma passada

`LASECSIMUL_LOCKSTEP_STRIDE_US` (2.000 por padrão; 0 desliga; o Core e o QEMU leem a mesma):

- **QEMU** (`system/vnext_b.c`): parado no horizonte, com os núcleos dormindo ou com o Core no ritmo do tempo real, só volta a andar
  quando o horizonte do Core passou 2 ms do ponto em que parou. No ritmo livre, um chip ocupado segue cada passo, como antes.
- **Core** (`McuComponent::publishLockstepTime`): no tempo real, toca a campainha só quando o pedido do QEMU foi atendido ou quando o
  horizonte andou uma passada desde o último toque.

O horizonte é só a permissão de andar: o firmware vê o mesmo, nos mesmos instantes; o horizonte de entrada (quando uma leitura de
GPIO precisa do Core) não muda.

Resultado no STM32 ocioso [M] (5 rodadas, mesmo executável, passada ligada contra desligada): sincronizações 2.600 → 350 por segundo;
**QEMU 9–14 % → 1–3 % de um núcleo**; total com o Core 14 % → 4 %; ritmo 1,000x em todas as rodadas (sem deriva). No ESP32 ocioso
não muda (5 % contra 5 %), pelo motivo acima.

### P1: girar só com núcleos sobrando

`vnext_spin_until` (QEMU) e `Scheduler::artifactAnsweredSoon` (Core) já giravam até 50 µs com uma "confiança" que cai quando o giro
falha. Agora olham também a máquina: girar pede dois núcleos ociosos, medidos a cada 100 ms (`GetSystemTimes`; `/proc/stat` no Linux).
`LASECSIMUL_SPIN_SPARE=0` volta ao de antes. Numa máquina ociosa não muda nada, por construção; o efeito só aparece num computador cheio
(o cenário de servidor, ainda a medir).

### P3: onde a thread da CPU roda

`LASECSIMUL_PLACE=ideal` (dica ao Windows) ou `affinity` (presa a um núcleo físico), escolhendo a cada 2 s o núcleo físico mais
ocioso, com preferência por um sem o par de hyper-threading ocupado. Com a máquina ociosa [M]: `ideal` não muda nada; `affinity` dá
+14 % no GPIO e +4 % no I2C do STM32, mas −10 % no I2C do ESP32 (dois núcleos numa thread). Fica desligado por padrão até o cenário de
servidor, com a máquina cheia, decidir.

### P5a: quanto custa trocar a vez [M]

`engine/integration/bench/sync_bench.c`, uma ida e volta entre dois lados, mediana de 5 lotes de 20 mil:

| Forma | µs por troca |
|---|---|
| chamada direta (a thread de simulação executa o MCU) | 0,002–0,003 |
| duas threads girando | 0,065 |
| duas threads, gira 50 µs e dorme (`WaitOnAddress`) | 0,08–0,09 |
| duas threads, Events | 8,1–8,6 |
| dois processos, Events com nome (o vNext-B de hoje) | 7,9–8,2 |

**A fronteira entre processos não custa nada a mais**: o que custa é uma thread dormir e outra acordá-la, no mesmo processo ou não.
Levar o QEMU para dentro do Core com threads separadas não cumpre a meta de ≤ 2 µs sem girar; a thread de simulação executando o MCU
ela mesma cumpre com folga. É a evidência para a etapa 4.

### O custo de sincronizar em tempo real [M]

Suíte `realtime` (`run.mjs`): cada carga a 1,00x, processador do QEMU + do Core, 5 rodadas; passada ligada contra desligada:

| Carga | Com a passada | Sem | | Carga | Com a passada | Sem |
|---|---|---|---|---|---|---|
| STM32 UART contínua | 143 % | 142 % | | ESP32 cálculo e `printf` | 13 % | 16 % |
| STM32 GPIO contínuo | 87 % | 92 % | | ESP32 I2C | 25 % | 26 % |
| STM32 I2C contínuo | 77 % | 80 % | | ESP32 ADC | 17 % | 17 % |
| STM32 PWM | 41 % | 67 % | | ESP32 LEDC | 11 % | 13 % |
| STM32 ADC | 30 % | 27 % | | ESP32 I2S | 7 % | 7 % |

Nas cargas em que o sinal volta pelo circuito ao próprio MCU (o TX ligado ao RX, uma saída a uma entrada com interrupção), o
rastreio mostra a causa: **20 a 41 mil sincronizações por segundo**, cada uma com trabalho real (2,6 a 29 µs no Core, 4 a 9 µs no
QEMU). Somadas, sincronizações × trabalho dão 31 a 76 % de um núcleo; o medido é 90 a 153 %. **A diferença, de metade a dois terços
do gasto, é um lado girando ou acordando enquanto espera o outro.** Girar menos não resolve: dormir e acordar custa ~8 µs cada vez.

## Etapa 4: o QEMU executado pela thread de simulação (P5), antecipada

O modelo que elimina a espera é o que o P5a mediu como 3.000 vezes mais barato: a thread de simulação do Core executa o MCU ela mesma.
Para isso sem reescrever o QEMU, **fibras do Windows**:

- o QEMU vira uma DLL (`lqemu-<arq>.dll`, os mesmos objetos do executável mais `system/lqemu-dll.c`); o laço principal dele roda numa
  thread do processo do Core, como antes rodava no processo dele;
- `LASECSIMUL_INPROC_FIBER=1`: o laço da vCPU não ganha thread (`tcg-accel-ops-rr.c`); vira a função de uma fibra que o Core cria na
  worker do Scheduler. Onde a vCPU dormiria (esperando a partida, todos os núcleos ociosos, parada no horizonte), ela solta a BQL e
  devolve a vez à fibra do Core. Um chute de outra thread (`qemu_cpu_kick`) toca a campainha de sempre, que acorda a worker;
- no Core (`LASECSIMUL_QEMU_INPROC=fiber`): `QemuProcessManager` carrega a DLL em vez de abrir um processo, e
  `Scheduler::artifactAnsweredSoon`, onde a worker giraria ou dormiria esperando o QEMU, executa a fibra (`ArtifactPort::drive`) até
  ela devolver a vez;
- o protocolo vNext-B não muda (a mesma memória compartilhada, os mesmos anéis); muda quem executa a vCPU e quando.

Os quatro modelos pedidos saem da mesma base: processo separado (como hoje, sem a variável), biblioteca com thread própria (a DLL sem
`LASECSIMUL_INPROC_FIBER`), biblioteca na thread de simulação (as duas variáveis), e um conjunto de threads (cada thread do conjunto
hospeda as fibras de alguns MCUs; a fazer depois de medir o terceiro).

Limitações do protótipo: um MCU por processo do Core (o QEMU tem estado global; vários pedem cópias da DLL), e o QEMU só termina
com o processo. O processo separado continua o padrão.

### O aceite da etapa 3 e a promoção

`qemu.py test` sobre a compilação oficial com P1, P2 e P3 (QEMU) e o Core com P1 e P2: **tudo passou**, partida e reinício 0 de 25
falhas. Promovido no ramo `lqemu` (xtensa `b7a9b725…`; o anterior, `7a8ab2f7…`, volta com `qemu.py rollback`).

### Primeira medição na thread de simulação [M]

STM32, UART contínua a 1,00x: processo separado 175 %; dentro do Core **0,85x** com 132 %. A worker do Scheduler ficava em 99 % e o
laço principal do QEMU em 25 %: a vCPU, antes de devolver a vez, se marcava dormindo (`artifactAwake` par), e cada publicação do Core
tocava a campainha do QEMU; o laço principal acordava, tomava a BQL (disputando com a fibra), liberava a vCPU e chamava o Core de
volta por outro Event. Duas threads acordadas a cada sincronização, as mesmas ~19 µs de antes (`avg_wake_to_observe_ns`).

Duas correções no QEMU, só no modo fibra:

- `vnext_b_lockstep_sleep`: a fibra nunca se marca dormindo. Quem a executa é o Core, quando espera por ela, e ela olha o lado do Core
  nessa hora. O Core deixa de tocar a campainha do QEMU por sincronização;
- `lqemu_inproc_kicked`: um chute dado na própria thread do Core (uma liberação feita pela fibra) não chama o Core de volta: ele olha
  quando a vez voltar.

Com elas: **1,00x, 75 %, e `avg_wake_to_observe_ns` de 19 µs para 0,03–0,07 µs**.

### Processo separado contra thread de simulação [M]

`run.mjs --suite realtime,idle`, as cargas do STM32, 5 rodadas intercaladas, o mesmo executável (`--env-b
LASECSIMUL_QEMU_INPROC=fiber`); processador do QEMU + do Core; **1,00x em todas as rodadas das duas**
(`results/2026-12-17-13-21-p5-fibra.json`):

| Carga (STM32, tempo real) | Processo separado | Thread de simulação | Redução |
|---|---|---|---|
| UART contínua | 147 % | **66 %** | −55 % |
| I2C contínuo | 78 % | **37 %** | −53 % |
| GPIO contínuo | 84 % | **33 %** | −61 % |
| PWM | 43 % | **31 %** | −28 % |
| ADC | 28 % | **8 %** | −71 % |
| ocioso (WFI, SysTick 1 kHz) | 4 % | **2 %** | −50 % |

O QEMU separado gastava 7 a 76 % de um núcleo; dentro do Core, o total fica perto do que o Core sozinho gastava antes. O que sumiu é
a espera: girar, dormir e acordar. Nesta máquina (32 núcleos sobrando) o processo separado ainda girava; num computador cheio, sem
giro, cada sincronização pagaria o despertar inteiro, e a diferença tende a ser maior [H].

Regra do Core (`QemuProcessManager::Inproc::claim`): só roda dentro do Core o MCU cuja arquitetura tem a biblioteca (hoje só
`lqemu-arm.dll`) e um por processo; os outros, e um segundo MCU, continuam em processo separado.

Falta para este modelo virar padrão:

1. o aceite completo nesse modo (em andamento);
2. parar e rodar de novo no mesmo processo do Core: hoje o QEMU de dentro não termina, e a segunda partida cai para o processo
   separado;
3. os logs do QEMU (`[LasecSimul]`, falhas) no painel do MCU: hoje vão para o stderr do Core;
4. vários MCUs no mesmo Core (cada um com o seu estado global): exige uma biblioteca sem dependências compartilhadas com estado
   (glib estática) carregada sob nomes distintos, ou o estado do QEMU por instância;
5. a biblioteca do ESP32 (`lqemu-xtensa.dll`) e a medição nele;
6. a biblioteca autocontida: a compilação oficial já é enxuta (glib, gcrypt, slirp, winpthread e zlib), mas a glib de uma DLL é a do
   processo, e com ela o contexto principal da glib, onde o QEMU pendura o laço principal dele: duas cópias carregadas a dividiriam;
7. a validação das licenças antes de distribuir a biblioteca ligada ao Core: feita abaixo, e ela **impede** distribuir este modelo
   como está.

### O primeiro aceite nesse modo [M]

`qemu.py test` com `LASECSIMUL_QEMU_INPROC=fiber`: 12 passos falharam, nenhum por diferença no que o firmware vê.

- **O ambiente vazava.** O Core punha `LASECSIMUL_INPROC_FIBER=1` no próprio ambiente (o `getenv` do QEMU lê o do processo), e todo QEMU
  aberto depois em processo separado o herdava: sem thread de vCPU, ele nunca andava. Daí a recarga (que caía para o processo separado),
  as duas placas STM32 na mesma sessão (0,00 s simulados em 127 s) e o ESP32 na sessão com todos os chips. Corrigido: o modo fibra é uma
  função da biblioteca (`lqemu_set_fiber`), e as variáveis que o Core põe para o QEMU de dentro não passam aos processos que abre
  depois (`buildLaunchEnvironment`).
- **Parar não parava.** O QEMU de dentro continuava vivo, preso aos mesmos objetos, depois de a placa parar. Corrigido:
  `lqemu_shutdown` marca a vCPU (uma fibra parada num ponto de devolução, sem a BQL) como parada e pede o desligamento; o laço
  principal termina e `lqemu_main` volta. `QemuProcessManager::Inproc::stop` espera a fibra devolver a vez antes.
- **O log não chegava ao painel.** O teste de lockup procura o aviso do QEMU no log do MCU. Corrigido: na biblioteca
  (`LQEMU_LIBRARY`), o `stderr` do QEMU é um pipe só dele (`lqemu_log_pipe`), que o Core lê.
- **Ruído do próprio aceite.** Os testes em C++ não tinham sido recompilados (tentaram a biblioteca do ESP32, que não existe), e a
  pasta de rascunho não tinha os testes de modelos. A próxima rodada usa o Core inteiro recompilado e uma cópia da compilação oficial
  (`build/qemu/windows/dist-fibra`) com a biblioteca ao lado.

Cada partida dentro do Core carrega um módulo novo: a primeira, o arquivo; as seguintes, uma cópia dele com outro nome. O estado
global do QEMU é do módulo, e a biblioteca autocontida (`lqemu_abi() & 1`, compilada com `--static` e `LQEMU_LIBRARY`) leva a sua
glib. Sem ela, só uma partida por processo fica dentro do Core. O módulo de uma partida que terminou fica carregado, porque o QEMU deixa
a thread do RCU viva. Isso é um vazamento por recarga, ainda a medir.

### Validação das licenças da biblioteca [M]

Pedida antes de ligar o QEMU ao Core. Método: a biblioteca autocontida religada com `-Wl,-Map`; do mapa saem os objetos que de
fato entraram (os passados diretamente e os membros puxados dos arquivos `.a`); de cada objeto, o fonte; de cada fonte, a frase de
licença do cabeçalho (o SPDX quando há). Scripts no rascunho (`p5/licencas2.py`).

| Licença efetiva | Fontes do QEMU ligados |
|---|---|
| GPL-2.0-or-later (cabeçalho ou SPDX) | 210 |
| MIT / BSD (o TCG quase todo) | 139 |
| LGPL (2.0/2.1, "or later" ou não) | 135 |
| sem licença no arquivo (pelo `LICENSE` do QEMU: GPL-2.0-or-later) | 28 |
| "versão 2 ou 3" (`block/throttle*.c`, `ui/util.c`...) | 6 |
| **GPL-2.0-only** | **36** |

Os GPL-2.0-only: 9 dizem só "versão 2" (`util/bitmap.c`, `system/runstate-action.c`, `target/arm/tcg/neon_helper.c`,
`hw/nvram/eeprom_at24c.c`, `nbd/{client,common,server}.c`, `ebpf/ebpf_rss-stub.c`, `hw/mem/cxl_type3_stubs.c`); 27 trazem a
cláusula "Contributions after 2012-01-13 ... version 2 or later", o que deixa o que veio antes só na versão 2 — entre eles
`system/memory.c` (a API de memória), `hw/ssi/ssi.c` (o barramento SPI), `util/aio-win32.c` (o laço de eventos), `util/iov.c`,
`util/notify.c`, `util/module.c`, `util/thread-pool.c`, `util/qemu-sockets.c`, e a migração, o monitor e os comandos HMP/QMP. O
próprio `LICENSE` do QEMU: "The QEMU emulator as a whole is released under the GNU General Public License, version 2". As
bibliotecas de terceiros ligadas (glib, pcre2, libintl, libiconv, libffi, pixman, zlib, libslirp, libfdt, winpthread) são
LGPL/MIT/BSD/zlib, compatíveis.

**Conclusão (registro de engenharia, não parecer jurídico):** o Core é GPL-3.0-or-later e já incorpora código GPL-3.0-or-later de
terceiros (`LICENSE-POLICY.md`: os ports do OpenPLC e do STruCpp), então não pode ser GPL-2.0-only. Uma biblioteca carregada no
processo dele forma um só programa com ele, e GPL-2.0-only com GPL-3.0 não se combinam. **O modelo P5, como está, serve para
desenvolvimento e medição, não para distribuição.** O processo separado (dois programas que conversam por memória compartilhada) é o
arranjo de hoje e não muda.

Caminhos para distribuir o ganho medido:

1. **menos sincronizações, no processo separado**: o custo vem de 20 a 41 mil sincronizações por segundo; o motor de sinais (a UART
   em bytes, o I2C em transações, as bordas de GPIO em lotes) as corta sem tocar na licença;
2. **a biblioteca sem nenhum fonte GPL-2.0-only**: sair da migração, do monitor, do NBD e dos comandos HMP/QMP numa compilação própria,
   e substituir os centrais (`memory.c`, `ssi.c`, o laço de eventos, `iov.c`, `bitmap.c`, `neon_helper.c` — o Cortex-M não tem NEON).
   É a alternativa B do documento 84 (trocar a infraestrutura dentro do fork) e coincide com as etapas 8 e 9;
3. permissão dos detentores dos direitos: fora de alcance prático.

### O segundo aceite e a recarga [M]

`qemu.py test` com o modo fibra, o Core inteiro recompilado e a biblioteca autocontida ao lado da compilação oficial
(`build/qemu/windows/dist-fibra`): modelos, transporte 5/5, partida, reinício (0 de 25 falhas), bateria do ESP32, atalhos, placas
ESP32, depurador do STM32 e todos os chips na mesma sessão passaram. Falharam os três passos que recarregam uma placa STM32 dentro do
Core: o Core caía na recarga. `LASECSIMUL_LQEMU_TRACE=1` mostrou a causa: **a segunda partida recebeu o mesmo módulo da primeira**.
O carregador do Windows reconhece um vínculo (`CreateHardLink`) como o arquivo já carregado e devolve o módulo antigo, e o segundo
`lqemu_main` rodava sobre o estado global da primeira partida. Com uma cópia de verdade, os três passos passam (placa STM32, firmware
HAL e duas placas STM32 na mesma sessão: "tudo certo"). Falta repetir o aceite inteiro.

A recarga dentro do Core tem um custo de memória (`p5/reload-leak.mjs`: 10 recargas do mesmo firmware no mesmo Core):

| Recarga | Dentro do Core: privada do Core | Processo separado: Core + QEMU |
|---|---|---|
| 0 | 158 MB (26 MB residentes) | 11 + 150 MB |
| 5 | 875 MB (77 MB residentes) | 11 + 150 MB |
| 10 | 1.593 MB (127 MB residentes) | 11 + 149 MB |

Cada partida deixa o módulo anterior carregado, com ~143 MB reservados (~10 MB residentes): o QEMU não se descarrega (a thread do
RCU fica viva, e o QEMU não devolve a memória do chip nem o buffer do TCG). Para o modelo ir além de ferramenta de medição, além da
licença, ele precisaria de um desligamento completo (encerrar as threads do QEMU e `FreeLibrary`).

### Os cabeçalhos também contam [M]

Os cabeçalhos entram na biblioteca (estruturas, macros, funções `inline`). `ninja -t deps` dá os 671 cabeçalhos do QEMU que os objetos
ligados incluem (`p5/cabecalhos.py`): **53 efetivamente GPL-2.0-only**, entre eles `include/exec/memory.h` (143 objetos),
`include/qemu/module.h` (500 objetos), `include/qemu/notify.h`, `include/qemu/processor.h`, `include/block/aio.h`,
`include/qemu/iov.h`, `include/hw/registerfields.h` (as macros de registradores dos modelos de periféricos) e
`include/exec/address-spaces.h`; o resto é da migração, do monitor, de bloco/NBD, virtio, CXL, PCI, spice e afins.

Refazer como GPL-3.0-or-later e integrar é possível: o resto do que entra é "or later", LGPL, MIT ou BSD, e pode seguir sob a GPL-3.0.
O tamanho real: uma compilação só para MCU (sem migração, monitor, bloco, PCI, virtio...) tira a maior parte; sobram para reescrever o
subsistema de memória (`memory.c`, `memory.h`, `address-spaces.h`), o laço de eventos (`aio-win32.c`, `aio.h`, `thread-pool`),
`module`, `notify`, `iov`, `bitmap`, os campos de registradores, o SSI, os sockets do GDB e `runstate-action` (o `neon_helper.c` sai,
pois o Cortex-M não tem NEON). A reescrita precisa ser independente do texto antigo (a mesma interface, outra expressão); revisar com
alguém qualificado antes de distribuir. Coincide com as etapas 8 e 9.

### O piso da troca entre processos [M]

`sync_bench` com memória compartilhada entre dois processos (mediana de 5 lotes de 20 mil idas e voltas):

| Forma | µs |
|---|---|
| girando na memória compartilhada | 0,059 (igual a duas threads: a fronteira não custa) |
| Events, os dois lados presos ao mesmo núcleo lógico | **3,27** |
| Events, sem fixar (o vNext-B de hoje) | 7,35 |
| Events, núcleos físicos diferentes | 7,88 |

O alerta por ID de thread (`NtAlertThreadByThreadId`, o que o `WaitOnAddress` usa) não atravessa processos: o lado que esperava nunca
acordou. Sem girar, o piso entre processos é ~3,3 µs (os dois no mesmo núcleo, onde acordar o outro vira uma troca de contexto local),
metade do de hoje e 30 vezes o da fibra.

## Sincronizar menos: o mapa de ligações (a partir de 2026-12-17)

A decisão: o ganho do QEMU dentro do Core não pode ser distribuído (licenças), então ele vem de sincronizar menos, com o QEMU em
processo separado. O QEMU para e pede confirmação ao Core em cada escrita porque não sabe se aquilo pode voltar ao firmware. Com um
**mapa de ligações** de cada saída, calculado pelo Core a partir do circuito, a confirmação deixa de ser necessária. Três casos:

- **A. não volta** (solto, LED, analisador, display, terminal): a escrita não espera nada;
- **B. volta direto a outra entrada do mesmo MCU por fio ideal** (TX→RX, pino→pino com EXTI): o QEMU resolve sozinho, no instante
  exato, e o Core recebe as bordas e os bytes depois, só para desenhar e medir;
- **C. passa pelo circuito**: espera limitada ao atraso real do caminho.

### O diagnóstico [M]

Rastreio novo no Core (`[LOCKSTEP_CORE] horizonte por:`, com `LASECSIMUL_LOCKSTEP_TRACE=1`) e no QEMU (`[HOLD]`,
`LASECSIMUL_HOLD_LOG=N`). No laço TX→RX do `bench-uart`, todos os horizontes vêm do despertar rígido da USART, duas paradas por byte:
a primeira 26–83 ns antes do fim do quadro, porque o QEMU limita o próprio avanço a cada escrita publicada a `agora + reaction_ns()`
(`vnext_lockstep_wrote`): um valor só para o chip, o quadro mais curto entre as USARTs com recepção ligada, ou 1 ms. A regra vale para
**toda** escrita (GPIO, SPI, timers, UART), e só imprimir já custava uma parada por byte:

| UART só transmitindo, tempo real (`uart-exato-m4`) | Paradas/s | Core + QEMU |
|---|---|---|
| nada ligado no TX | 12.603 | 38 % |
| analisador no TX | 12.226 | 150 % |
| TX ligado ao RX | 23.628 | 163 % |

### O teste diferencial [M]

`engine/benchmarks/firmware/stm32/uart_exato.c` carimba com o DWT->CYCCNT o instante em que o firmware vê cada byte, e a cada 1.000
bytes imprime soma, mínimo, máximo e um hash dos intervalos (`engine/benchmarks/lib/stm32-exato.mjs` coleta as linhas, a `rate 0`).
Duas versões que entregam os bytes nos mesmos instantes do chip dão as mesmas linhas. Modos: 1 fluxo contínuo, 2 um byte por vez com
pausas, 3 recepção por interrupção, 4 só transmite.

Dois achados dele:

- **o prazo por escrita da USART sozinho muda o tempo**: com o limite de uma escrita no DR levado ao fim do quadro dela, bytes do laço
  chegaram até 1 bit atrasados (13.134–16.067 ciclos entre chegadas contra 14.593–14.606). Rejeitado. A explicação que dei [H]: o Core
  publica entre quadros o limite "fim do último + 11 bits" (`usartGuestDueNs`, `rxRecent`), e o próximo quadro pode terminar antes; a
  parada antecipada do QEMU esconderia isso no laço. Entre duas placas (abaixo) a entrega é exata, então a hipótese não está provada;
- **não determinação da própria referência**: no modo 2, 1 de 3 rodadas do QEMU de hoje deu outro resultado (`a9b96c08…` contra
  `b8f6611f…` das outras). A investigar: determinismo é meta.

### Fase A: as saídas quietas [M]

- Core (`SimulationSession::mcuPinFeedsBackUnlocked`): percorre o circuito a partir do nó do pino, atravessando qualquer componente,
  parando no terra, nos trilhos e nos instrumentos que só olham o pino (`samplesWires`); volta se chegar a um pino de MCU. Na dúvida,
  volta.
- ABI de adaptador 3.12, `set_pin_feeds_back`. O adaptador do STM32 põe no retrato (`get_guest_inputs`) a palavra 14 (as linhas das
  portas A–D que não voltam e sem EXTI no número do pino) e a 15 (as USARTs e os timers com todas as saídas assim, e a máscara de EXTI
  usada), calculadas só quando o roteamento, as EXTI ou o circuito mudam. Recalcular a cada pedido do retrato derrubava o laço para
  0,6x: o retrato é pedido a cada evento.
- QEMU (`quiet_write` da máquina STM32): uma escrita no ODR que só move linhas quietas (o modelo do GPIO chama o vNext-B antes de
  atualizar o ODR, então `velho ^ novo` dá os bits), no DR de uma USART quieta, ou num timer quieto, não limita o QEMU nem o para. O
  retrato continua deixando de ser exato (uma leitura do pino sincroniza). Só vale com o retrato feito depois da última escrita que
  mudou o roteamento dos pinos, e com a mesma máscara de EXTI que o QEMU tem agora.

| | Referência | Fase A |
|---|---|---|
| exatidão nos laços (modos 1, 2 e 3, 15 blocos) | — | hashes idênticos |
| só transmitindo, nada ligado | 12.603 paradas/s, 38 % | **398 paradas/s, 19 %** |
| só transmitindo, analisador no TX | 12.226 paradas/s, 150 % | **404 paradas/s, 81 %** |
| laço TX→RX | 23.628 paradas/s | igual (fase B) |
| ciclos medidos pelo firmware no modo 4 | — | idênticos nas três montagens |

Teste da placa STM32 com o QEMU candidato (autoteste, HAL, duas placas): tudo certo. O Core novo contra a cópia de referência dele, na
mesma hora e na mesma montagem: 78–80 % cada, sem regressão.

O lado do QEMU está no rascunho (ramo `lqemu-etapa4`); vai aos patches oficiais com a fase A do ESP32, para uma compilação e um aceite
só.

### Fase A, segunda parte: eventos quietos [M]

Com uma interrupção de pino armada (um botão com `attachInterrupt`) o QEMU parava a cada escrita (`irq_armed`), e o Core punha o
horizonte no próximo evento de qualquer tipo, inclusive o fim de cada quadro de uma USART cujo TX não volta a lugar nenhum. A escrita
quieta já dispensava a parada; faltava o horizonte. Agora:

- a fila de eventos tem a classe `LockstepSync::Quiet` (suave, sem caminho a entrada de MCU nenhuma), com um heap dos eventos
  "audíveis" (`EventQueue::nextLoudTimeNs`, `Scheduler::nextLoudEventSnapshotNs`);
- ABI 3.12 `get_quiet_modules`: de cada módulo, se o despertar dele só move saídas que não voltam; o `McuComponent` arma o despertar
  suave de um módulo quieto como `Quiet`;
- com interrupção armada, o horizonte é o próximo evento audível; o horizonte de leitura continua sendo o próximo evento de qualquer
  tipo (ler o próprio pino continua exato).

| `uart-exato-m5`: só transmitindo, EXTI0 armada num pino solto | Paradas/s | Core + QEMU |
|---|---|---|
| referência | 12.900 (por escrita) | 33 % |
| fase A | **421** | **12 %** |

Ciclos medidos pelo firmware idênticos; exatidão nos laços (modos 1–3) idêntica com o Core novo. O teste da placa achou um erro meu que
o teste diferencial da UART não acharia: nas rotas dos timers, o índice é `timer × 4 + canal` (`timChannel`), e eu o usava como o
número do timer; um timer com um canal num fio de volta podia passar por quieto, e três verificações de timer falharam (PWM medido,
pulso único, WFE), com os dois QEMUs. Corrigido; autoteste, HAL e duas placas: tudo certo. A placa ESP32 com o Core novo: tudo certo.

### Fase A no ESP32 [M]

O retrato do ESP32 já usava as 16 palavras (o toque capacitivo ocupa as três últimas): o vNext-B foi a 1.6, com o retrato de 256
bytes. Os primeiros 128 ficam onde estavam; o QEMU lê o resto só de um Core 1.6 (`LSDN_GUEST_SNAPSHOT_WORDS` = 32; o limite das
palavras empurradas, `LSDN_GUEST_WORDS`, segue 16, pois muda o tamanho de `LsdnGuestInterface`). O adaptador do ESP32 põe nas
palavras 16 (os pads que não voltam e sem interrupção de GPIO armada), 17 (as UARTs com o TX todo quieto, e LEDC, RMT e MCPWM) e 18 (a
máscara de pads armados usada). O QEMU (`esp_quiet_write`) trata como quieta a escrita no GPIO_OUT/OUT1 que só move pads quietos (o
modelo publica W1TS e W1TC como o GPIO_OUT completo, antes de atualizar o registrador: `velho ^ novo`). A UART do ESP32 já sai em
escritas adiadas, que não param o QEMU. O despertar quieto vale só para as UARTs: o LEDC, o RMT e a MCPWM têm interrupções que o Core
modela, e um despertar deles pode chegar ao firmware sem passar por pino nenhum.

Firmwares novos em `engine/benchmarks/firmware/esp32-uart` (PlatformIO): `imprime`, `imprime-botao`, `pisca-botao` (LED a 10 kHz com
um `attachInterrupt` num pino solto) e `pisca`; `engine/benchmarks/lib/esp32-exato.mjs` coleta as linhas `[V]` (voltas do laço por
segundo de tempo do chip).

| ESP32, tempo real | Referência (Core antigo) | Referência (Core novo) | Fase A |
|---|---|---|---|
| imprimindo com o botão armado | 12.947 paradas/s, 36 % | 301 paradas/s, 8 % | 309 paradas/s, 10 % |
| LED a 10 kHz com o botão armado | 20.614 paradas/s, 115 % | 20.432, 113 % | **365 paradas/s, 58 %** |

O primeiro caso já cai com o Core novo (o horizonte sem os despertares quietos das UARTs); o segundo pede a escrita quieta no QEMU.

Exatidão a `rate 0`: no `pisca` (sem o botão, o mesmo padrão de paradas nas duas versões) as linhas são idênticas e repetem. No
`pisca-botao`, a referência repete três vezes e o candidato troca um 19.599 por um 19.600 entre dois segundos (o total igual). O
motivo é do ESP32 de dois núcleos: o QEMU os intercala em fatias, e cada parada corta a fatia; mudar onde se para desloca o
intercalamento em uma volta do laço. Isso já acontece hoje sempre que o circuito muda as paradas (ligar um analisador, armar uma
interrupção). **Fica para a etapa 6 (sincronização de vários núcleos): o intercalamento precisa ser fixo no tempo virtual, não
depender de onde o Core para o QEMU.** No STM32 (um núcleo) tudo saiu idêntico. No `imprime` a própria referência não repete de
uma rodada para outra (173 a 176 linhas por segundo): outra não determinação do ESP32 a investigar.

Funcionais com o Core novo e os dois QEMUs candidatos: placas ESP32, ESP32-S3, S3 OTG, duas S3, os três chips juntos (tudo certo),
bateria de firmwares do ESP32 30/30; STM32 autoteste, HAL e duas placas (tudo certo), exatidão da UART do STM32 idêntica.

### A fase A dentro do Core (modo fibra) [M]

A lógica de parar é a mesma nos dois arranjos (o vNext-B do QEMU e o horizonte do Core): dentro do Core as paradas continuam. A
biblioteca religada com a fase A (`build/qemu/windows/dist-fibra2`) contra a de antes (`dist-fibra`), `uart-exato`, tempo real:

| Só imprimindo | Fibra sem a fase A | Fibra com a fase A |
|---|---|---|
| nada no TX (`m4`) | 12.658 paradas/s, 19 % | 397 paradas/s, 13 % |
| EXTI armada (`m5`) | 13.638 paradas/s, 11 % | 399 paradas/s, 13 % |

Ciclos idênticos. Na fibra cada parada custa pouco, e só imprimindo ela sozinha já leva quase todo o ganho; a fase A soma pouco
(19 → 13 % num caso, dentro do ruído no outro). O que a fibra não tira é o trabalho do Core em cada parada (resolver o circuito, as
bordas de um instrumento, o laço TX→RX): no laço da UART ela ainda gastava 66 %. É onde as fases B e C cortam, nos dois arranjos.

### A fase A no QEMU oficial

Os patches exportados de uma árvore limpa (o fonte da etapa 3 com só as mudanças da fase A, num `git worktree` do rascunho; nada do
QEMU dentro do Core): `01-vnext-b-transport`, `06-esp-peripherals` e `12-stm32f405`; fonte final `430f97cd…`. Compilação oficial
(`npm run build:qemu:windows`, 11 min) e `qemu.py test`: **tudo passou** (reinício 0 de 25, bateria do ESP32 30/30, placas e
depurador). Promovido no ramo `lqemu` (xtensa `97abf872…`; o anterior, `b7a9b725…`, volta com `qemu.py rollback`).

### Duas placas: a UART entre MCUs é exata [M]

`stm32-exato2.mjs`: a placa A só transmite (`uart-exato-m4`, PA2) e a B só recebe e carimba (`uart-exato-m6`, PA3), a `rate 0`.
Primeiro achado foi do firmware: B imprimia a linha `[V]` (~7 ms pela USART1) enquanto A seguia transmitindo, e o primeiro byte lido
depois era velho (um intervalo "fora do lugar" por bloco, `min` 11.888–12.231 ciclos, igual na v0.0.136 com o Core e o QEMU dela).
Com B guardando os blocos e imprimindo no fim:

| | Hashes dos 5 blocos | min / max (ciclos) | fora do lugar |
|---|---|---|---|
| normal | `255d97ae fc71b8df c87e11a0 0f630e6c ba4dc4f7` | 14.596 / 14.602 | 0 |
| normal, de novo | idênticos | idênticos | 0 |
| todo evento rígido (`LASECSIMUL_LOCKSTEP_SOFT=0`) | idênticos | idênticos | 0 |

A entrega entre placas é exata e repete. Fica um ponto que já existia na v0.0.136: com o firmware antigo (B perdendo bytes por estouro
enquanto imprime), duas rodadas iguais deram hashes diferentes. A investigar com o determinismo (etapa 6), junto do `imprime` do ESP32
e do intercalamento dos dois núcleos.

## Fase C: o adiantamento entre placas pelo atraso real do caminho [M]

Duas placas STM32 conversando por UART a 115200 não chegavam ao tempo real (0,73–0,79x, ~335 %, 42 mil paradas por segundo na placa
que recebe). A causa: cada MCU de um grupo ligado só anda `kLockstepPeerLookaheadNs` = 10 µs à frente do mais lento dos outros, "o
maior atraso com que um sinal entre dois MCUs pode chegar". Mas um byte de UART leva um quadro para chegar ao firmware da outra placa.

- Core (`SimulationSession::mcuPinReachesUnlocked`, a mesma busca da fase A com `otherMcuOnly`): para cada pino, se um pino de **outro**
  MCU chega a ele pelo circuito. A busca agora segue também os fios de sinal entre blocos, e um túnel de sinal conta como caminho (a da
  fase A não os via: um pino → bloco que lê a tensão → fio de sinal → fonte controlada → entrada de outro MCU passava por quieto).
- ABI 3.12 `set_pin_peer_reachable` e `get_peer_lookahead_ns`: o adaptador devolve o menor tempo entre outro MCU mudar um desses pinos e
  o firmware ver sem pedir (sem ler um registrador, que sincroniza): o RX de uma USART (ou o TX em meio duplex), o fim do primeiro
  quadro; uma EXTI armada, captura de timer, ETR/BKIN, SPI escravo, MISO, I2C, e no ESP32 qualquer sinal de entrada da matriz que não
  seja RX de UART: 0; nada disso: sem limite.
- `McuComponent::publishLockstepTime`: sem limite, sem teto pelos outros; com o tempo de um quadro, o teto é **o instante do Core** mais
  esse tempo; com 0, a folga de sempre (10 µs sobre os outros).

A âncora no instante do Core foi achada pelo teste diferencial: ancorado no que os outros provaram, 999 de cada 1.000 bytes chegavam
±1 bit fora do lugar. A placa que transmite anda muito à frente (nada a limita), e o início do próximo quadro dela, já no passado
dela, ainda não foi processado pelo Core; o quadro que a outra ainda não viu começa, no mais cedo, onde o Core está.

| Duas placas, UART A→B a 115200, tempo real, mesma hora | Core de referência | Fase C |
|---|---|---|
| ritmo | 0,734x, 0,744x | **1,021x, 1,027x, 1,057x** (uma rodada: 0,769x) |
| Core + QEMUs | ~335 % | **~206–253 %** |
| paradas/s da placa B | ~42.500 | **~22.000** |
| exatidão a `rate 0` | hashes `255d97ae…` | idênticos, 0 fora do lugar |

Laços de uma placa (modos 1 e 3) idênticos; placas STM32, duas STM32, HAL, ESP32, duas S3 e os três chips juntos: tudo certo; ctest
163/163. As ~22 mil paradas restantes são duas por byte, como no laço; tirá-las pede entregar o byte com o instante marcado.

### A interrupção entre placas: não determinística, já antes [M]

Modos 7 e 8 do `uart_exato` (A vira o PA2 como GPIO a intervalos pseudoaleatórios; B carimba cada borda numa EXTI no PA3). Nenhuma
configuração repete de uma rodada para outra: o Core de referência, o atual, e até `LASECSIMUL_LOCKSTEP_SOFT=0`. Duas tentativas que
não resolveram e foram desfeitas: folga zero quando só um lado vê na hora (dois dos cinco blocos passaram a repetir); e limitar os
outros ao que este já drenou dos anéis para o Scheduler (nada repetiu, e ficou mais lento). A causa ainda não está achada: fica para a
etapa 6, com a não determinação do ESP32 (dois núcleos, `imprime`) e a do estouro de UART.

## A entrega do byte, parte 1: o transmissor deixa de esperar [M]

Nas duas placas, depois da fase C, o transmissor A parava 11.351 vezes por segundo (uma por byte) e o receptor B 22.743 (duas). As de
A vinham do limite por escrita da fase A: o TX de A chega a um pino de outro MCU, e a escrita não contava como quieta. Mas a escrita
só precisa limitar o próprio MCU se o pino chegar de volta a uma entrada **dele**: a resposta de outro MCU (B recebe, reage, manda de
volta) já passa pelo teto da fase C, que segura A no instante do Core mais o atraso do caminho. O despertar quieto do Core continua
pedindo que o pino não chegue a MCU nenhum (é o horizonte de quem tem interrupção armada).

`set_pin_feeds_back` passa dois bits: 0, chega a outro pino deste MCU; 1, a um pino de outro. A busca do Core
(`mcuPinReachesUnlocked`, `McuReach::Any/Other/Self`) não atravessa MCU nenhum. Os adaptadores calculam as palavras do retrato (as
escritas quietas, no QEMU) só com o bit 0, e os módulos quietos com os dois.

| Duas placas, UART a 115200, tempo real | Fase C | Parte 1 |
|---|---|---|
| paradas/s de A (transmite) | 11.351 | **~420** |
| paradas/s de B (recebe) | 22.743 | ~24.500 |
| Core + QEMUs | ~207 % | **182–210 %** |

Exatidão entre placas e nos laços de uma placa idêntica; placas STM32, duas STM32, ESP32, duas S3 e os três chips: tudo certo.
