# 84. Auditoria: LasecQEMU (LQEMU), uma arquitetura híbrida para emular microcontroladores (2026-12-17)

Auditoria e planejamento, sem implementação. Nada no código foi mudado por ela; as medições usaram a versão v0.0.136 (QEMU
xtensa `7a8ab2f7…`, arm `2fc5b208…`) e firmwares de medição feitos na pasta de rascunho.

Cada conclusão leva uma marca:

| Marca | Significa |
|---|---|
| **[M]** | medido nesta máquina (Windows Server 2025, 16 núcleos físicos, 32 lógicos), com o método dito ao lado |
| **[C]** | tirado da leitura do código (QEMU 9.2.2 com os nossos patches, Core, adaptadores) |
| **[E]** | fonte externa (documentação, artigos); verificar antes de decidir |
| **[H]** | hipótese ou estimativa: precisa de protótipo ou de medida |

Cuidado com as medidas desta máquina: a mesma rodada varia até 30 % entre execuções, porque o Windows troca as threads de núcleo
(seção 4.7). Todo número abaixo é a mediana de várias rodadas intercaladas, salvo quando dito.

## 1. Resumo e recomendação

**O TCG não é o gargalo.** Nas cargas medidas, o código traduzido do programa, com os helpers que ele chama, fica entre 17 % e 56 %
do tempo do QEMU, e a tradução de código (gerar blocos) fica abaixo de 0,5 % [M]. O que pesa é o que está em volta:

1. **O caminho de cada acesso a periférico.** 30 a 45 ns de caminho comum mais o modelo do periférico: ler o contador de um timer
   do STM32 custa ~90 ns, dois terços no modelo [M]. Um laço que espera uma flag faz milhões desses acessos por segundo.
2. **A conversa com o Core, que é outro processo.** Cada sincronização é uma troca entre processos com campainhas do Windows. O Core
   e o QEMU **giram** esperando um pelo outro (`artifactAnsweredSoon` no Core; `vnext_spin_until`, 50 µs, no QEMU) [M][C].
3. **O Core de uma thread só, com custo por borda.** ~9 µs por borda elétrica observada [M, documento 80]; num laço byte a byte do
   STM32 o Core já trabalha uns 480 ns por byte [M].
4. **A ociosidade não é barata.** Um STM32 dormindo em `WFI`, acordado só pelo SysTick a 1 kHz, gasta 9 a 11 % de um núcleo; um
   ESP32 piscando um LED, 5 a 7 % [M]. Num servidor com 8 sessões, isso é processador gasto sem nada acontecer.
5. **O lugar onde o Windows põe as threads.** Só fixar o QEMU em dois núcleos físicos levou I2C e GPIO do STM32 de ~2,1x para ~2,8x
   (uns 25 %) [M].

**Reescrever o QEMU do zero não ataca nenhum desses cinco pontos melhor do que mudanças dirigidas.** Por isso recomendo:

- **Alternativa B, evoluindo para C** (seção 9): manter o TCG e os frontends do QEMU como estão, e substituir por código nosso, em
  etapas medidas, tudo o que fica no caminho quente: o acesso a periférico, o tempo virtual, os eventos, a sincronização e a
  integração. O "LQEMU" nasce como uma reorganização do fork atual por dentro, com uma interface de CPU (seção 11) que permita,
  mais tarde, trocar o TCG sem reescrever os periféricos.
- **A mudança de maior ganho esperado é estrutural: tirar o emulador do processo separado** e carregá-lo como biblioteca dentro do
  Core, com uma thread por MCU [H]. Isso elimina as campainhas, a espera ativa entre processos e as cópias. A licença permite: o TCG
  e os frontends de ARM, Xtensa, RISC-V e AVR são GPL-2.0-or-later, LGPL ou MIT, compatíveis com a GPL-3.0 do LasecSimul (seção 25)
  [C].
- **AVR com interpretador próprio**, não com TCG (seção 6.2) [H].
- **Não usar o Unicorn** (seção 5.4): não tem Xtensa nem AVR, e não tem o tempo determinístico de que dependemos [E][C].

**Para thin clients e PCs antigos**, a ordem que eu seguiria, do maior ganho por esforço (seção 21):

1. esperar sem girar quando o computador está cheio;
2. ociosidade orientada a eventos, para um MCU parado custar perto de zero;
3. distribuir as threads pelos núcleos físicos;
4. limitar a memória de código traduzido;
5. emulador dentro do processo do Core.

Os quatro primeiros cabem no fork atual e se medem em dias; o quinto é o salto grande.

## 2. A arquitetura atual

### 2.1. Os processos

```text
 VS Code (extensão, TypeScript)              uma janela por sessão de thin client
   │  RPC (pipe nomeado)
 Core (C++, um processo por sessão)          circuito, agendador, adaptadores de MCU (DLL), dispositivos (DLL)
   │  vNext-B: memória compartilhada (anéis de eventos por "lane", página de controle, foto das entradas)
   │           + duas campainhas (Events do Windows) por QEMU
 QEMU (um processo por MCU)                  TCG + máquina esp32-simul / esp32s3-simul / stm32f405-simul
```

[C] O Core é dono do tempo do circuito. O QEMU roda à frente até um **horizonte** que o Core libera (passo travado, "lockstep"); cada
escrita que o circuito precisa ver vira um evento no anel; o que vem do circuito (pinos, bytes da UART, respostas de I2C) volta pelo
anel C2A ou pela foto das entradas. Ver documentos 11, 72, 78 e 80.

### 2.2. Dentro do QEMU

[C] Uma thread de vCPU executa todos os núcleos do chip em turnos (round robin). Com o tempo contado por instrução (icount), cada núcleo
tem seu relógio e um quantum de 10 µs. Os timers dos periféricos são `QEMUTimer` no relógio virtual, disparados pela própria thread da
vCPU no fim de cada fatia. A thread principal só cuida do resto (Core, sockets, rede). A trava global (BQL) fica com a vCPU entre acessos.
Os periféricos são objetos QOM ligados ao barramento por `MemoryRegion`.

### 2.3. O tamanho de cada parte

| Parte | Linhas | De quem |
|---|---|---|
| `tcg/` (IR, otimizador, backends) | 60.050 | QEMU [C] |
| `accel/tcg/` (blocos, cache, TLB, `cpu-exec`, icount) | 17.761 | QEMU + nossos patches [C] |
| `target/arm/` | 124.915 | QEMU [C] |
| `target/xtensa/` (inclui as tabelas geradas dos núcleos) | 442.728 | QEMU + Espressif [C] |
| `target/riscv/` | 47.605 | QEMU [C] |
| `target/avr/` | 4.534 | QEMU [C] |
| Nossos patches sobre o QEMU 9.2.2 | +41.343 (13 conjuntos) | LasecSimul [C] |
| Deles: periféricos do STM32 / do ESP32 / do S3 / Wi-Fi | +9.381 / +11.931 / +3.993 / +4.340 | LasecSimul [C] |
| Deles: transporte vNext-B | +4.021 | LasecSimul [C] |
| Core: `core/src/mcu`, `session`, `simulation`, `plugins` | 8.949 / 6.608 / 13.130 / 2.421 | LasecSimul [C] |
| Adaptadores (Espressif, ST) | 11.938 | LasecSimul [C] |

[C] Já existe uma "camada MCU" nossa de ~41 mil linhas dentro do QEMU e ~12 mil nos adaptadores. A pergunta não é "reescrever o
QEMU", é **para onde mover e como enxugar essa camada**.

[M] Executáveis: `qemu-system-arm.exe` 6,9 MB, `qemu-system-xtensa.exe` 12,6 MB. No VSIX, a pasta do QEMU leva 87 arquivos (DLLs do
MSYS2, ROMs e os dois executáveis); o pacote inteiro tem 304 MB.

## 3. O TCG por dentro

### 3.1. As peças

| Peça | Onde | O que faz | Linhas |
|---|---|---|---|
| Frontend da arquitetura | `target/<arq>/translate*.c`, `*.decode` | lê as instruções do convidado e emite a IR do TCG | ARM 8.180 + decodificadores; Xtensa 7.810 |
| Helpers | `target/<arq>/*helper*.c`, `m_helper.c` | o que a IR não faz em linha: exceções, divisão, ponto flutuante, registradores de sistema | ARM M: 2.935 |
| IR e geração | `tcg/tcg-op*.c`, `tcg/tcg.c` | a representação intermediária, o alocador de registradores | 6.576 + 3.362 |
| Otimizador | `tcg/optimize.c` | propagação de constantes, cópias, código morto, por bloco | 3.048 |
| Backend do hospedeiro | `tcg/i386/tcg-target.c.inc` | gera x86-64 | 4.543 |
| Blocos e cache | `accel/tcg/translate-all.c`, `tb-maint.c`, `translator.c` | o bloco traduzido (TB), o hash, a invalidação, o encadeamento | 739 + 1.230 + 524 |
| Laço de execução | `accel/tcg/cpu-exec.c` | escolhe o próximo bloco, entra no código, trata saídas, exceções e interrupções | 1.176 |
| Memória do convidado | `accel/tcg/cputlb.c` | a TLB do softmmu: RAM em linha no código gerado, o resto por helper; os nossos atalhos de MMIO | 3.683 |
| Tempo | `accel/tcg/icount-common.c` | contagem de instruções, relógio de cada núcleo, saltos de tempo | 885 |
| Turnos | `accel/tcg/tcg-accel-ops-rr.c` | uma thread para todos os núcleos | 365 |
| Atalhos de laço (nossos) | `accel/tcg/loop-trace.c`, partes de `cputlb.c` | observam e pulam voltas de espera | 1.410 + |

[C] **Encadeamento direto.** Um salto para endereço conhecido liga um bloco ao seguinte por um salto nativo, sem voltar ao laço. Saltos
indiretos (retorno de função, `BX LR`, `RETW` no Xtensa) passam por `helper_lookup_tb_ptr`, que procura no cache do núcleo.

[C] **Contagem de instruções (icount).** Na entrada de cada bloco o código gerado subtrai o número de instruções do bloco de um contador
e sai se ele ficar negativo. É uma subtração e um desvio por bloco, não por instrução. Quando o orçamento acaba no meio de um bloco,
o QEMU gera um bloco do tamanho exato que falta. Com icount, **uma instrução que acessa periférico termina o bloco**, para o instante
do acesso ser exato: cada acesso custa uma saída e uma reentrada de bloco.

[C] **Interrupções.** Um dispositivo que levanta uma linha marca `icount_decr.high`; o próximo bloco a começar sai para
`cpu_handle_interrupt`. Com icount, os timers só vencem no fim do orçamento, que é calculado até o próximo prazo: a interrupção do timer
entra na instrução exata.

### 3.2. Mapa das dependências

Contagem dos `#include` de cada parte que apontam para o resto do QEMU [C]:

| Depende de | `tcg/` | `accel/tcg/` | `target/arm/` | `target/xtensa/` |
|---|---|---|---|---|
| Utilitários (bitops, host-utils, int128, osdep) | 26 | 34 | 76 | 54 |
| TLB, bloco, `exec-all` | 9 | 56 | 52 | 36 |
| Threads, BQL, RCU, qht | 2 | 32 | 13 | 8 |
| Tempo, icount, replay | 2 | 20 | 4 | 4 |
| Depuração (gdbstub, disas, log, trace, plugins) | 0 | 18 | 30 | 27 |
| Erros, QAPI, monitor | 3 | 16 | 15 | 6 |
| `CPUState` / `CPUClass` (QOM) | 0 | 11 | 7 + 10 de QOM | 3 + 1 |
| `MemoryRegion` / `AddressSpace` | 0 | 8 | 4 | 2 |
| Interrupções (`hw/irq`, `hw/intc`) | 0 | 0 | 7 | 0 |
| Migração (vmstate) | 0 | 1 | 5 | 1 |

O que isso diz:

- **`tcg/` quase não depende do QEMU** [C]: utilitários, o tamanho da página e a TLB. É o pedaço mais fácil de levar.
- **`accel/tcg/` é o QEMU no meio da execução** [C]: `CPUState` (um objeto QOM), a TLB que traduz para `MemoryRegion`, o icount, a
  BQL, o RCU e o hash de blocos (`qht`). É onde estão os acoplamentos difíceis.
- **O frontend do ARM M está colado ao NVIC** [C]: `target/arm/tcg/m_helper.c` (entrada e saída de exceção, empilhamento, prioridades)
  chama `hw/intc/armv7m_nvic.c` diretamente. O NVIC faz parte da arquitetura Cortex-M, não do chip: tem de ir junto com a CPU.
- **O Xtensa depende das tabelas do núcleo** [C]: `core-esp32/xtensa-modules.inc.c` (19 mil linhas geradas pela Tensilica) descreve o
  conjunto de instruções do ESP32. Vai junto com o frontend.

Classificação de cada dependência:

| Dependência | Decisão | Por quê |
|---|---|---|
| Utilitários (`qemu/bitops`, `host-utils`, `int128`, `bswap`, `osdep`) | **Fica no núcleo reutilizado** | pequenos, estáveis, sem estado |
| glib (`GHashTable`, `g_malloc`, `GArray`) | **Simplificável** | o TCG usa pouco; o resto do QEMU usa muito. Fica enquanto o QEMU estiver junto |
| `CPUState`, `CPUArchState` | **Indispensável** | é o estado da CPU que o código gerado lê e escreve por deslocamento fixo |
| QOM para criar e configurar a CPU | **Substituível por interface própria** | só na criação (modelo, propriedades); nada no caminho quente |
| TLB do softmmu | **Indispensável, com adaptação** | é o caminho rápido para RAM e flash; o lado lento (`MemoryRegion`) pode virar uma tabela nossa |
| `MemoryRegion` / `AddressSpace` / `FlatView` | **Substituível** | no caminho quente só serve para achar o dono de um endereço de MMIO; já contornamos em parte (`io_plain`) |
| icount e `QEMUTimer` | **Substituível** | o decremento por bloco fica; o resto (relógios, prazos, fila de timers) vira o motor de tempo nosso |
| BQL | **Removível no motor próprio** | com uma thread por MCU e periféricos só tocados por ela, não há o que travar |
| RCU, `qht`, `tb-maint` (invalidação) | **Fica no núcleo reutilizado** | caros de refazer; em MCU o código raramente muda (flash) |
| gdbstub | **Fica, com adaptação** | o depurador já é usado (menus de GDB do ESP32 e do STM32) |
| disas, log, trace, plugins | **Removível do caminho quente** | só para depuração |
| QAPI, monitor, migração | **Removível** | não usados pelo LasecSimul |
| Replay (record/replay do QEMU) | **Removível** | o determinismo vem do icount e do passo travado com o Core |

### 3.3. É viável separar o TCG?

[C][E] Sim, e já foi feito por terceiros, o que reduz o risco:

- **libtcg (rev.ng)**: transforma os frontends em bibliotecas, uma por arquitetura, a partir do QEMU de modo usuário. Serve para
  **traduzir**, não para executar com periféricos [E].
- **tlib (Renode)**: biblioteca de tradução derivada do QEMU, em C, usada pelo Renode para emular MCUs, com os periféricos em C# do
  lado de fora [E]. É a prova mais próxima da "Alternativa C". Licença e arquiteturas suportadas: **a confirmar** antes de qualquer
  decisão.
- **Unicorn**: seção 5.4.

[H] Esforço estimado para uma biblioteca nossa só com ARM-M sobre o TCG do 9.2.2 (`tcg/`, a parte de `accel/tcg` sem
QOM/QAPI/migração, `target/arm` reduzido a M, NVIC, uma TLB com tabela de MMIO própria, gdbstub), com os testes de hoje passando:
**3 a 5 pessoa-mês**. Para Xtensa: mais 2 a 3, por causa das janelas de registradores e das tabelas da Espressif. O custo contínuo é
maior que o inicial: cada atualização do QEMU vira um trabalho de reaplicar a separação (seção 25).

## 4. Medidas da implementação atual (linha de base)

### 4.1. Para onde vai o tempo do QEMU

Perfil por amostragem da thread da vCPU (4 s, 1.000 amostras por segundo, símbolos do executável de rascunho), no ritmo livre [M]:

| Carga | Código traduzido (próprio) | Busca de bloco em saltos indiretos | Acesso a periférico (caminho + modelo) | Detector de laços | Relógio virtual | Trava global | Esperando o Core |
|---|---|---|---|---|---|---|---|
| ESP32, `Serial.printf()` em rajada | 56 % com os helpers | 11 % | 6 % | <1 % | <1 % | <1 % | 2 % |
| ESP32, I2C contínuo | 29 % | 4 % | 39 % | 16 % (exclusivo) | 7 % | <1 % | 1 % |
| ESP32, `SPI.transfer()` a 40 MHz | 17 % | 2 % | ~45 % | 12 % | 14 % | 11 % (antes da fase 4) | 3 % |
| STM32, `transfer()` a 42 MHz | 7 % | 1 % | ~50 % | 18 % | 13 % | 6 % | 17 % |

- [M] **A tradução de código não aparece** em nenhum perfil de regime: abaixo de 0,5 %. Os blocos são reaproveitados quase sempre.
- [M] **No código de cálculo do ESP32**, 11 % vai em achar o próximo bloco depois de um salto indireto, e mais 7 % nas chamadas com
  janela de registradores (`helper_entry`, `helper_retw_lookup`). É o único lugar onde o próprio TCG pesa.
- [M] **Nas cargas de periférico**, o código do programa é minoria; o caminho do acesso domina.

### 4.2. O custo de um acesso

Firmware que só lê o contador do TIM2 (o valor muda a cada leitura, nada se pula), 65.536 leituras por medida [M]:

| Acesso | Custo |
|---|---|
| Leitura do contador do TIM2 | 89–97 ns: uns dois terços no modelo do timer, um terço no caminho comum (TLB, saída de bloco, despacho, relógio, detector) |
| Escrita num registrador do TIM2 | 1.050–1.740 ns: o modelo manda a forma de onda ao Core, e a CPU espera a resposta |

[M] O detalhe da leitura (perfil da carga `a1`): modelo do timer 68 % (`count_events`, `compare_until`, divisão de 128 bits),
caminho de leitura 8 %, detector de laços 7 %, relógio virtual 11 %, código traduzido 7 %.

### 4.3. Ociosidade

Em tempo real (`--rate 1`), uso de processador de cada processo, medido pelo tempo de cada thread em 4 s [M]:

| Firmware | QEMU | Core | Memória do QEMU (em uso / reservada) |
|---|---|---|---|
| STM32 em `WFI`, SysTick a 1 kHz | 8–11 % (uma thread: 94 ms/s) | 3–4 % | 22 MB / 149 MB |
| ESP32 piscando LED (`delay()`, FreeRTOS a 1 kHz) | 5–7 % (55 + 20 ms/s) | 1 % | 66 MB / 197 MB |
| ESP32 lendo o ADC | 10 % | 5 % | — |

[M] No STM32 ocioso, 97 % das amostras da thread da vCPU estão dormindo; o tempo de processador vem dos despertares (mil por
segundo) e da espera ativa curta antes de cada sono (`vnext_spin_until`, até 50 µs) [C].
[H] Cada tique do SysTick acorda a vCPU, avança o relógio, sincroniza com o Core e volta a dormir: uns 100 µs de computador por tique.
Um MCU parado deveria custar perto de zero (seção 18).

### 4.4. Partida, memória e várias placas

| Medida | Valor | Fonte |
|---|---|---|
| Partida do QEMU até o READY | mediana 136 ms, p95 253 ms, máx. 568 ms em 671 partidas | [M] documento 78 |
| Fim da simulação até fechar os QEMUs | 1,4–1,5 s | [M] |
| Memória privada reservada por QEMU | 149 MB (STM32), 197 MB (ESP32) | [M] |
| 8 placas STM32 na mesma simulação, I2C contínuo | 1,02x, Core e QEMUs a 99 % | [M] documento 80 |
| 2 placas, UART contínua nas duas | 0,48x (o Core de uma thread só) | [M] documento 80 |
| Borda elétrica observada | ~9 µs de Core por borda | [M] documento 80 |

### 4.5. Velocidade por carga (v0.0.136)

| Carga | Velocidade máxima | Fonte |
|---|---|---|
| ESP32, `SPI.writeBytes()` a 40 MHz | 1,13x | [M] documento 83 |
| ESP32, `SPI.transfer()` a 40 MHz | 0,28x | [M] documento 83 |
| ESP32, I2C / ADC / PWM / GPIO | 4,6x / 10,9x / 25x / 31x | [M] documento 83 |
| STM32, DMA de SPI a 42 MHz | 0,58x hoje, 0,92x no dia do doc. 82 | [M] |
| STM32, laço de flag de SPI a 42 MHz | 0,25–0,30x | [M] |
| STM32, UART / I2C / GPIO / PWM / ADC | 1,09x / 2,1–2,8x / 1,9–2,9x / 2,2x / 11,2x | [M] |

### 4.6. Eventos e sincronizações

[M] Num `transfer()` do STM32 a 42 MHz, o passo travado sincroniza uma vez a cada ~3 ms de tempo do chip, com espera média de 19 µs
(`LASECSIMUL_LOCKSTEP_TRACE=1`). Os bytes vão ao Core em lotes de até 48 por evento. No ESP32, com o SPI que ninguém observa, as
transações vão em lotes de até 96 bytes.

### 4.7. O escalonador do Windows

[M] Com o QEMU fixo em dois núcleos físicos (lógicos 4 e 6), I2C e GPIO do STM32 rodam a ~2,8x; soltos, a ~2,1x, com rodadas de 1,5x a
2,4x. Fixar também o Core em dois núcleos fez linhas da serial faltarem na janela de medida (o Core tem várias threads). [H] Num
servidor de thin clients, onde todos os núcleos estão ocupados, o efeito de duas threads quentes dividindo um núcleo físico deve ser
maior.

### 4.8. O que ficou sem medir

- Histograma de latência e jitter do modo tempo real (pede marcas temporárias no QEMU e no Core).
- Taxa de invalidação de blocos e tamanho do cache de código em regime (pede o monitor do QEMU ou contadores).
- Memória do Core por placa.
- Ponto flutuante e cálculo puro comparados ao chip real (ver os benchmarks propostos na seção 24).

## 5. O que reutilizar, adaptar, refazer, eliminar ou só consultar

### 5.1. A matriz

Categorias: **A** reutilização direta · **B** reutilização com adaptação · **C** reimplementação funcional · **D** eliminação ·
**E** referência técnica. Esforço em pessoa-mês (pm) para quem já conhece o código, sempre **[H]**.

| Componente | Onde | Função | Categoria | Impacto no desempenho | Estratégia | Esforço | Risco | Licença |
|---|---|---|---|---|---|---|---|---|
| IR, otimizador, backend x86-64 | `tcg/` | gerar código nativo | **A** | alto (é o JIT) | levar como está; atualizar com o upstream | 0,5 | baixo | MIT, LGPL-2.1+ [C] |
| Frontend ARM (Thumb, Thumb-2, FP, DSP) | `target/arm/tcg/translate*.c`, `*.decode` | decodificar e traduzir | **A** | alto | só o perfil M; o resto fica no fonte, sem compilar | 0,5 | baixo | LGPL-2.1+, GPL-2.0+ [C] |
| Exceções do Cortex-M + NVIC | `target/arm/tcg/m_helper.c`, `hw/intc/armv7m_nvic.c` | entrada/saída de exceção, prioridades | **B** | médio | juntar numa unidade "CPU Cortex-M" com interface própria para as linhas de IRQ | 1 | médio | GPL-2.0+ [C] |
| Frontend Xtensa + tabelas do ESP32/S3 | `target/xtensa/`, `core-esp32*` | traduzir LX6/LX7 | **A** | alto | levar como está | 0,5 | médio (Espressif muda) | MIT, GPL-2.0+ [C] |
| Frontend RISC-V | `target/riscv/` | ESP32-C3/C6, outros RISC-V | **A** | alto | quando houver C3/C6 | 0,5 | baixo | GPL-2.0+ [C] |
| Frontend AVR | `target/avr/` | ATmega | **E** | — | referência; usar interpretador (6.2) | — | — | LGPL-2.1+ [C] |
| Blocos, cache, encadeamento, invalidação | `accel/tcg/translate-all.c`, `tb-maint.c`, `translator.c` | gerenciar o código traduzido | **A** | alto | levar como está | 0,5 | baixo | LGPL-2.1+, MIT [C] |
| Laço de execução | `accel/tcg/cpu-exec.c` | entrar e sair dos blocos, interrupções | **B** | alto | trocar as saídas por chamadas ao motor de eventos; tirar replay, plugins, singlestep do caminho | 1 | médio | LGPL-2.1+ [C] |
| TLB do softmmu, lado rápido | `accel/tcg/cputlb.c` (parte em linha) | RAM e flash direto do código gerado | **A** | muito alto | manter | 0 | baixo | LGPL-2.1+ [C] |
| TLB, lado lento (MMIO) | `accel/tcg/cputlb.c` (`io_*`) | chegar ao periférico | **C** | muito alto | tabela de despacho por página → registrador, sem `MemoryRegion` (seção 15) | 1 | médio | nosso |
| icount (decremento por bloco) | código gerado + `cpu-exec.c` | orçamento de execução | **A** | alto | manter o mecanismo | 0 | baixo | LGPL [C] |
| icount (relógios, prazos) | `icount-common.c`, `util/qemu-timer.c` | tempo virtual | **C** | alto | motor de tempo nosso (seção 12) | 1 | alto (determinismo) | nosso |
| Turnos entre núcleos | `tcg-accel-ops-rr.c` | multinúcleo | **C** | médio | escalonador do MCU (seção 17) | 0,5 | médio | nosso |
| BQL, `main-loop`, `aio`, BH | `system/cpus.c`, `util/main-loop.c`, `util/async.c` | travas e laço principal | **D** no motor próprio | médio (seções 4.1, doc. 83) | uma thread por MCU, sem trava global | — | médio | — |
| QOM, qdev, Machine | `qom/`, `hw/core/qdev*.c`, `hw/boards` | criar e ligar objetos | **D** (manter só para criar a CPU no início) | baixo em execução | composição estática do chip a partir do descritor (seção 19) | 1 | médio | — |
| `MemoryRegion`, `FlatView`, `AddressSpace` | `system/memory.c`, `physmem.c` | mapa de memória | **C** | alto no MMIO | mapa pré-calculado (seção 15) | 1 | médio | — |
| gdbstub | `gdbstub/` | depurar | **B** | nenhum | manter, ligado à interface de CPU | 0,5 | baixo | GPL-2.0+ [C] |
| QAPI, monitor, migração, replay, trace, plugins, block, ui, audio, net genérico | vários | VMs de propósito geral | **D** | nenhum em execução | não compilar | — | baixo | — |
| Periféricos do STM32 (nossos) | patch 12 | USART, SPI, I2C, TIM, DMA, ADC, GPIO, EXTI, RCC | **B** | alto | levar para a biblioteca de periféricos (seção 16), tirando QOM e `QEMUTimer` | 2 | médio | nosso |
| Periféricos do ESP32/S3 (nossos + Espressif) | patches 05–08 | GPIO matrix, UART, SPI, I2C, I2S, RMT, LEDC, timers, eFuse, flash, Wi-Fi | **B** | alto | idem; Wi-Fi por último | 4 | alto (volume) | GPL-2.0+ [C] |
| Transporte vNext-B | patch 01, `VnextBAttachment` | conversa com o Core | **C** | muito alto | trocar por chamadas diretas em processo (seção 20) | 2 | alto | nosso |
| Atalhos de laço | `loop-trace.c`, `cputlb.c`, `poll-count.c` | pular esperas | **B** | alto | manter; ligar ao motor de eventos | 0,5 | médio | nosso |
| Modelos QEMU de outros chips | `hw/arm/*`, `hw/*` fora do nosso uso | outras placas | **E** | — | referência de comportamento | — | — | vários |

### 5.2. Componentes a reimplementar (categoria C), resumidos

O motor de tempo, a fila de eventos, o despacho de MMIO, a composição do chip, o escalonador de núcleos e a integração com o Core.
São justamente as partes em que as medidas mostram custo (seção 4).

### 5.3. Componentes a eliminar (categoria D)

QOM/qdev/Machine no caminho quente, BQL, `main-loop`/`aio`/BH, QAPI, monitor, migração, replay, trace, plugins, block, UI, áudio,
rede genérica do QEMU. Antes de tirar cada um: listar quem o usa hoje (o Wi-Fi usa a rede do QEMU e um TAP; o GDB usa sockets
do `main-loop`) e dar a essa função um caminho novo.

### 5.4. Unicorn

[E] Biblioteca derivada do QEMU (o FAQ do projeto diz que herda a maior parte dos mecanismos internos), com ARM, AArch64, M68K,
MIPS, SPARC, PowerPC, RISC-V, S390x, TriCore e x86. Suporta Cortex-M com limitações (o retorno de exceção é tratado por uma exceção de
software "mágica").
[C] Para nós:

| A favor | Contra |
|---|---|
| prova que dá para expor a CPU do QEMU por uma API C (mapear memória, ganchos de MMIO, executar até um endereço ou N instruções) | **sem Xtensa e sem AVR** |
| | ganchos por instrução e por acesso são chamadas de função: caros justamente onde as nossas cargas são caras |
| | não acompanha o QEMU atual; os nossos 41 mil linhas de patches são sobre o 9.2.2 |
| | sem o icount por núcleo, os saltos de laço e o passo travado que garantem o tempo exato |
| | GPL-2.0 (confirmar se "or later") |

Conclusão: **referência (E)**, não base.

## 6. As três famílias

### 6.1. LQEMU-ARM

[C] Um só frontend cobre M0, M0+, M3, M4, M7, M23, M33 e M55 (o QEMU já tem os modelos; o perfil M é escolhido por propriedades da
CPU). O que muda entre famílias STM32 está fora da CPU: mapa de memória, RCC (árvore de clock), versões dos periféricos (o SPI do F4 é
diferente do SPI do H7 e do G0, que tem FIFO), DMA (DMA do F4 com streams; DMAMUX no G4/H7; GPDMA no U5/H5), e o FPU (M4F: precisão
simples; M7: dupla).
[H] A divisão que evita "um emulador por família": núcleo funcional + adaptador de registradores por versão de IP + descritor por chip
(seções 16 e 19). A ST usa poucas versões de cada IP ao longo das famílias; o trabalho escala com o número de versões de IP, não de
chips.

### 6.2. LQEMU-AVR

[C] O AVR roda a 8–20 MHz, com instruções de 1 a 4 ciclos e temporização exata por ciclo (bit-bang de WS2812, `_delay_us`, laços de
software medidos). O QEMU tem `target/avr` (4.534 linhas), mas cada acesso a I/O (que no AVR é frequente: `PORTB`, `TIFR`, `UDR`)
encerraria o bloco com icount.
[H] Um interpretador com despacho por tabela, decodificação pré-calculada por palavra da flash (64 K entradas para 32 KB de flash),
ciclo exato por instrução e periféricos avaliados no ponto de acesso deve passar de 100 milhões de instruções por segundo do convidado
num PC comum, ou seja, mais de 5x um ATmega a 20 MHz, com código muito menor que o TCG e determinismo por ciclo. Simuladores conhecidos
de AVR são interpretadores [E]. **Precisa de protótipo** antes de decidir (P4, seção 26).

### 6.3. LQEMU-ESP

[C] O ESP32 (LX6) e o S3 (LX7) usam o frontend Xtensa; C2, C3, C6, H2 usam RISC-V; o P4 também é RISC-V. O fork da Espressif
modela ESP32, S3, C3 e (no ramo de desenvolvimento) C6 [E].
[C] O que o ESP-IDF e o Arduino exigem e que só existe na derivação da Espressif (ou nos nossos patches): ROM do chip (o boot e as
funções da ROM que o IDF chama), cache de flash e PSRAM, eFuse, RTC e watchdogs, matriz de GPIO e IO_MUX, interrupt matrix,
temporizadores (TIMG, SYSTIMER), UART, SPI (flash e de uso geral), I2C, I2S, RMT, LEDC, ADC, criptografia (SHA/AES/RSA que o IDF usa no
boot e no Wi-Fi), e o Wi-Fi. Os nossos patches 05–08 e 10 somam ~23 mil linhas sobre isso.
[H] O RISC-V reaproveita o mesmo motor de tempo, eventos, memória e periféricos; o que muda é o frontend e o controlador de interrupção
(CLIC/PLIC/INTMTX da Espressif). Um backend RISC-V serviria também a outros fabricantes (GD32V, CH32V, RP2350 no modo RISC-V).

### 6.4. Uma biblioteca, três perfis

```text
liblqemu (C)
 ├─ cpu/      interface de CPU + adaptadores: tcg-arm-m, tcg-xtensa, tcg-riscv, interp-avr
 ├─ core/     tempo, eventos, memória/MMIO, clocks, interrupções externas, escalonador de núcleos
 ├─ periph/   núcleos funcionais (uart, spi, i2c, i2s, timer/pwm, dma, adc, dac, gpio, ...)
 ├─ ip/       adaptadores de registradores por versão de IP (st-usart-v1, st-spi-v2, esp32-uart, ...)
 └─ chips/    descritores compilados + o pouco de código próprio de cada chip
perfis de compilação: lqemu-arm, lqemu-esp, lqemu-avr = a mesma biblioteca com um conjunto de cpu/ e ip/
```

Uma DLL por perfil, porque o TCG é compilado por arquitetura de convidado (os `TARGET_*` do QEMU) [C]; os periféricos e o core são os
mesmos objetos.

## 7. A arquitetura recomendada

### 7.1. Visão geral (destino, depois das etapas)

```text
 Extensão (TypeScript)  ──RPC──►  Core (C++, um processo por sessão)
                                   │
                                   ├─ Circuito e agendador (como hoje)
                                   ├─ Ponte de MCU (substitui adaptador + vNext-B)
                                   │     │  chamadas diretas, sem campainha e sem cópia
                                   │     ▼
                                   └─ liblqemu (C, carregada como DLL)        uma thread por MCU
                                         ├─ CPU Engine (interface única)
                                         │     ├─ TCG + frontend ARM-M / Xtensa / RISC-V
                                         │     └─ interpretador AVR
                                         └─ MCU Engine
                                               ├─ Tempo virtual (relógio por domínio, conversão inteira)
                                               ├─ Eventos (fila por MCU, prazo seguinte em cache)
                                               ├─ Memória (RAM/flash diretas, tabela de MMIO por página)
                                               ├─ Periféricos (núcleo funcional + registradores da versão de IP)
                                               └─ Fronteira de sinais (ondas, lotes, materialização sob demanda)
```

### 7.2. Os três limites que importam

1. **CPU ↔ MCU Engine**: a CPU executa até um orçamento de ciclos e só volta quando ele acaba, quando um acesso a MMIO não pode ser
   respondido de dentro ou quando uma interrupção muda. Nenhuma chamada por instrução.
2. **Periférico ↔ fronteira de sinais**: o periférico publica o que fez como valores no tempo ("onda": nível + instantes, um byte com
   o instante do último bit, um PWM como período, ciclo e fase), e só vira bordas se alguém observa (seção 16.4).
3. **MCU Engine ↔ Core**: uma interface de chamadas diretas dentro do mesmo processo: o Core diz até onde o MCU pode ir (horizonte), o
   MCU devolve as ondas produzidas até ali e pede entradas quando precisa.

### 7.3. Por que dentro do processo do Core

[M] Hoje cada sincronização é uma troca entre processos: escrever no anel, tocar a campainha, a outra thread acordar (dezenas de µs no
Windows), e os dois lados giram até 50 µs esperando (seção 4.3). [H] Dentro do processo, uma sincronização vira uma chamada de função
e uma troca de variável atômica entre duas threads do mesmo processo, ou nenhuma, se o MCU e o circuito rodarem na mesma thread
quando o acoplamento é forte. O preço: uma falha do emulador derruba o Core. Mitigação: o Core já isola os dispositivos com
`CrashGuard`; o mesmo tratamento, mais um modo "processo separado" mantido para depuração.

## 8. Sequências de execução

### 8.1. Uma fatia de execução

```text
Core                      MCU Engine                     CPU Engine (TCG)
 │ horizonte H ─────────►  │
 │                         │ prazo = min(H, próximo evento)
 │                         │ orçamento = ciclos até o prazo
 │                         │ executar(orçamento) ────────►│ blocos encadeados, decremento por bloco
 │                         │                              │ ...orçamento acaba (ou MMIO, ou IRQ)
 │                         │ ◄──────── volta: ciclos usados, motivo
 │                         │ avança o relógio; dispara os eventos vencidos
 │                         │ (timer → linha de IRQ → CPU Engine marca a interrupção)
 │ ◄── ondas até agora ─── │ se há algo observável
 │                         │ repete até H
```

### 8.2. Um acesso a periférico

```text
código gerado: endereço em página de MMIO → helper de MMIO (o bloco termina na instrução, como hoje)
   helper → tabela da página → registrador → leitura/escrita do adaptador da IP (efeitos W1C, RC, ...)
          → o adaptador chama o núcleo funcional, que agenda eventos (fim de quadro, DMA) e publica ondas
          → valor de volta ao código gerado
   se o valor vale até T e nada muda antes: o próximo acesso igual sai do cache (já feito no documento 83)
```

### 8.3. A CPU dorme (WFI, waiti)

```text
CPU Engine: WFI → volta com motivo "dormindo"
MCU Engine: próximo evento em T (timer, DMA, entrada prevista)
   ├─ nada observável até T: o relógio salta para T sem executar nada; uma conta, nenhum despertar do sistema
   └─ o Core pode mandar uma entrada antes de T: dormir até min(T, horizonte); o Core acorda o MCU só se a entrada chegar
```

### 8.4. A CPU lê o contador de um DMA no meio da transferência

```text
DMA planejado: 4.096 itens a partir de t0, um a cada p ns (nenhuma operação feita ainda)
CPU lê NDTR em t: o DMA materializa os itens até t (copia os bytes que já teriam ido), responde N - itens(t)
CPU lê a memória de destino: se a página está "sob DMA", o acesso passa pelo mesmo ponto de materialização antes de ler
fim: um evento em t0 + N p (e um na metade, se HTIE)
```

## 9. As cinco alternativas

| | A. QEMU reduzido | B. QEMU com infraestrutura trocada aos poucos | C. TCG desacoplado + infraestrutura nossa | D. Motor de execução próprio | E. Híbrida por arquitetura |
|---|---|---|---|---|---|
| O que é | desligar o que não usamos no `configure` e otimizar pontos | começar por dentro do fork: tempo, eventos, MMIO, periféricos e integração, um de cada vez | extrair o mínimo do TCG para uma biblioteca e construir em volta | interpretador ou JIT nosso para cada arquitetura | escolher por arquitetura: TCG para ARM/Xtensa/RISC-V, interpretador para AVR |
| Ataca os gargalos medidos? | pouco: o desligado já não roda (seção 4) | **sim, todos os cinco** | sim, mas só depois de recriar o que B já teria | sim no AVR; no resto perde para o TCG | combina com B ou C |
| Ganho esperado | <5 % [H] | 2–5x na ociosidade e em E/S; 1,3–2x nas cargas de periférico [H] | o mesmo de B, mais tarde | perda de 3–10x em ARM/Xtensa no cálculo [H] | AVR exato por ciclo e barato [H] |
| Risco | baixo | médio, sempre com versão funcionando | alto (meses sem versão) | muito alto | baixo (o AVR é novo) |
| Esforço até o 1º ganho | dias | semanas | 4–6 meses | anos | 1–2 meses para o AVR |
| Manutenção | igual à de hoje | cai à medida que trocamos | separação a refazer a cada versão do QEMU | tudo nosso | — |
| Evidência | [M] tradução < 0,5 %, partes desligadas não aparecem no perfil | [M] seções 4.1–4.7; [M] documento 83 mostra ganhos dessa natureza | [E] tlib, libtcg | [E] Unicorn/tlib mostram que todos reusam o TCG | [C] seção 6.2 |

**Recomendação: B agora, com E para o AVR; C como destino, só se B chegar ao ponto em que o restante do QEMU for o limite medido.**
O critério para passar de B a C é objetivo: quando, depois das etapas de B, o perfil mostrar mais de 15 % do tempo em código do QEMU
fora de `tcg/`, frontend e blocos (BQL, `main-loop`, QOM, `MemoryRegion`), a extração passa a valer.

## 10. O TCG e os eventos: como não passar do instante de um evento

[C] O problema já tem solução no QEMU e funciona com exatidão por instrução hoje: o **orçamento por bloco** do icount. As
alternativas comparadas:

| Mecanismo | Custo por instrução | Precisão | Observação |
|---|---|---|---|
| Orçamento decrementado na entrada do bloco (icount atual) | zero; um decremento por bloco | exata: o bloco que passaria do prazo é refeito com o tamanho que falta | **manter** [C] |
| Checar o relógio a cada instrução | uma comparação e um desvio por instrução | exata | 20–40 % mais lento [H] |
| Instrumentação seletiva (só blocos com MMIO) | zero nos outros | exata | é o que a regra "MMIO termina o bloco" já faz [C] |
| Blocos adaptativos (encurtar perto do prazo) | zero | exata | o QEMU já gera o bloco do tamanho que falta [C] |
| Saída só em "pontos seguros" (fim de laço) | zero | atrasa interrupções até o ponto seguro | quebra a fidelidade de temporização; **não** |

[H] O que falta é custo por ciclo, não por instrução (seção 12.3): o orçamento passa a ser em ciclos, e cada bloco subtrai o seu custo
em ciclos, somado na tradução a partir de uma tabela por classe de instrução e por região de memória (estados de espera da flash). O
custo em execução não muda: continua um decremento por bloco.
[H] O que pode ganhar desempenho de verdade aqui é **não terminar o bloco em todo acesso a MMIO**: um acesso cujo valor o periférico
garante sem depender do instante exato (registrador de configuração, o cache de leitura do documento 83) não precisa do instante
exato. Exige o frontend saber, na tradução, que o endereço é "de configuração" — o descritor (seção 19) pode marcar isso.

## 11. A interface de CPU (LQEMU CPU Engine API), preliminar

Em C, sem chamada por instrução. Os nomes são provisórios.

```c
typedef struct LqCpu LqCpu;            /* opaca: um núcleo */
typedef struct LqCpuHost {              /* o que o MCU Engine oferece à CPU */
    void *opaque;
    /* MMIO: chamado só para páginas marcadas como dispositivo */
    uint32_t (*mmio_read)(void *opaque, uint32_t addr, unsigned size, LqMmioHint *hint);
    void     (*mmio_write)(void *opaque, uint32_t addr, uint32_t value, unsigned size);
    /* a CPU parou por conta própria (WFI, waiti, breakpoint, falha) */
    void     (*stopped)(void *opaque, LqStopReason why);
} LqCpuHost;

LqCpu   *lq_cpu_create(const LqCpuModel *model, const LqCpuHost *host);   /* "cortex-m4f", "esp32-lx6", ... */
void     lq_cpu_reset(LqCpu *cpu, LqResetKind kind);
void     lq_cpu_map_ram(LqCpu *cpu, uint32_t base, void *host, uint32_t size, LqAccess access);
void     lq_cpu_map_mmio(LqCpu *cpu, uint32_t base, uint32_t size, uint32_t page_tag);
/* executa até gastar `budget` ciclos, parar, ou o host pedir; devolve ciclos gastos */
uint64_t lq_cpu_run(LqCpu *cpu, uint64_t budget, LqRunResult *result);
void     lq_cpu_request_exit(LqCpu *cpu);                  /* de outra thread: sair no próximo bloco */
void     lq_cpu_set_irq(LqCpu *cpu, unsigned line, int level);
uint32_t lq_cpu_get_reg(LqCpu *cpu, unsigned reg);          /* GDB, testes */
void     lq_cpu_set_reg(LqCpu *cpu, unsigned reg, uint32_t value);
int      lq_cpu_read_mem(LqCpu *cpu, uint32_t addr, void *buf, size_t n, bool debug);
void     lq_cpu_invalidate(LqCpu *cpu, uint32_t addr, uint32_t size);   /* flash reprogramada */
int      lq_cpu_breakpoint(LqCpu *cpu, uint32_t addr, bool on);
int      lq_cpu_watchpoint(LqCpu *cpu, uint32_t addr, uint32_t size, LqAccess kind, bool on);
size_t   lq_cpu_save(LqCpu *cpu, void *buf, size_t n);      /* estado da CPU, sem a memória */
int      lq_cpu_load(LqCpu *cpu, const void *buf, size_t n);
```

- "Executar até um instante virtual", "até N ciclos" e "até um evento" são o mesmo `lq_cpu_run` com o orçamento calculado pelo MCU
  Engine a partir do prazo.
- `LqMmioHint` deixa o periférico dizer "vale até T, pode repetir" (o cache de leitura) e "esta leitura é de configuração".
- [H] A implementação sobre o TCG é uma camada fina sobre `cpu_exec`, `tlb_set_page` e `cpu_interrupt`; sobre o interpretador AVR é o
  laço dele.

## 12. O motor de tempo virtual

### 12.1. Representação

[H] Tempo em **picossegundos, inteiro de 64 bits** (com sinal, cabe mais de 100 dias de simulação). Hoje o relógio de cada núcleo é um `double` em nanossegundos
(`icount_cpu_ns`) [C]: o arredondamento depende da ordem das somas, o que já obrigou a cuidados nos testes de exatidão.

### 12.2. Domínios de clock

Cada domínio (CPU, AHB, APB1, APB2, o clock de um timer, o de um ADC) tem frequência e fase. Conversão ciclo → tempo por `ps =
ciclos * periodo_ps` com o período em picossegundos inteiros, recalculado quando o RCC muda a frequência. Um periférico guarda o
instante de referência e o número de ciclos desde então; nunca soma períodos um a um.

### 12.3. Ciclos, não instruções

[C] Hoje uma instrução vale um ciclo do processador. [H] Para o tempo de um laço de software bater com o chip (delays por laço,
bit-bang), o custo de cada bloco passa a ser a soma do custo das suas instruções: tabela por classe (ARM: carga 2, desvio tomado 2–4,
divisão 2–12, multiplicação longa 1–3; AVR: tabela exata do manual), mais os estados de espera da região de onde o código vem (flash
do STM32F4 com 5 estados a 168 MHz, mitigados pelo acelerador ART). O ART e as caches não precisam ser simulados linha a linha: uma
taxa de acerto por região dá o tempo médio; onde a exatidão importar (laços curtos que cabem na cache), um custo de "laço quente".
Isto é **fidelidade nova**, não desempenho; validar com placa real (seção 23).

### 12.4. Sincronização

- **CPU e periféricos**: o periférico não tem relógio próprio rodando; calcula o estado no instante do acesso a partir da referência,
  e agenda um evento só quando algo precisa acontecer sozinho (interrupção, DMA, saída observada).
- **Núcleos do mesmo chip**: seção 17.
- **Vários MCUs e o circuito**: o horizonte do Core, com grupos de acoplamento (já existe: MCUs só esperam pelos que estão ligados a
  eles no circuito) [C].
- **Hospedeiro**: no modo tempo real, o MCU roda à frente até o horizonte e dorme até o instante de parede correspondente; a deriva
  é corrigida a cada sincronização, não por evento. Jitter visível ao usuário é o do Core, não o do MCU.

## 13. O motor de eventos

[C] Hoje: `QEMUTimer` numa lista ordenada por relógio, inserção O(n), e o laço principal do QEMU para os outros relógios.
[H] Volume esperado por MCU: dezenas de eventos pendentes (timers, fim de quadro de cada periférico, DMA, horizonte), não milhares.
Comparação:

| Estrutura | Inserir | Próximo | Cancelar | Bom para |
|---|---|---|---|---|
| Lista ordenada (hoje) | O(n) | O(1) | O(1) com ponteiro | até ~16 eventos |
| Heap binário / 4-ário com índice no evento | O(log n) | O(1) | O(log n) | **dezenas a milhares; recomendado** |
| Timing wheel | O(1) | O(1) amortizado | O(1) | muitos eventos com prazos próximos e resolução fixa |
| Calendar queue | O(1) amortizado | O(1) amortizado | O(1) | distribuições estáveis; ajuste delicado |

Recomendação [H]: **heap 4-ário com o índice guardado no próprio evento** (cancelar e reagendar sem busca), eventos pré-alocados
dentro do periférico (sem `malloc`), uma fila por MCU, só a thread dele mexe nela (sem trava), e o prazo do topo copiado numa
variável que a CPU lê para calcular o orçamento.
**Ordem de eventos simultâneos**: (instante, prioridade de domínio, número de sequência de agendamento). Determinística e reproduzível.
**Agrupamento**: um periférico com muitos acontecimentos previsíveis (um SPI mandando 4 KB, um PWM) agenda um evento só, no fim ou no
próximo ponto em que alguém olha; o estado intermediário é calculado sob demanda.

## 14. Modos de execução

| Modo | Como, na mesma infraestrutura | Hoje |
|---|---|---|
| 1. Tempo real | o orçamento é o tempo virtual até o horizonte; depois, dormir até o instante de parede | `--rate 1`, controlado pelo Core [C] |
| 2. Máximo desempenho | o mesmo sem dormir | `--rate 0` [C] |
| 3. Determinístico | tempo só do icount, entradas externas com instante, nenhuma decisão por relógio do computador | já é o padrão (`execution=deterministic-icount`) [C] |
| 4. Tempo controlado | orçamento de 1 instrução, N ciclos, até o próximo evento, ou até um instante; câmera lenta = taxa < 1 | passo a passo via GDB [C] |

[H] Tolerância razoável para o modo 1 no Windows: média de 1,000x em janelas de 1 s, pior segundo ≥ 0,95x, atraso de uma entrada do
circuito até o programa ≤ 1 ms de tempo de parede. Windows e Linux comuns não garantem menos que isso.

## 15. O motor de memória

[C] O caminho rápido para RAM e flash já é ótimo: a TLB do TCG, em linha no código gerado. O caminho lento é que tem gordura:
`MemoryRegion` → `FlatView` → subpágina → `ops->read` com trava e relógio congelado.

Proposta [H]:

- **Mapa pré-calculado** do chip, montado do descritor: para cada página de 4 KB, ou RAM/flash (ponteiro direto, na TLB) ou MMIO (um
  índice numa tabela de páginas de dispositivo).
- **Página de dispositivo**: vetor de 1.024 entradas (uma por palavra), cada uma com o registrador, a largura permitida, a máscara de
  bits graváveis, os bits W1C/W1S/RC e a função do adaptador. Registradores simples (só armazenam) são lidos e escritos pela tabela, sem
  chamar código do periférico.
- **Alias e bit-banding**: entradas da tabela de páginas apontando para a mesma memória, com transformação de endereço (bit-band
  do Cortex-M3/M4).
- **MPU e TrustZone-M**: ficam com o mecanismo do QEMU (`get_phys_addr`), que já trata a MPU do M3/M4/M7 e o SAU do M23/M33.
- **DMA e CPU na mesma RAM**: a página sob DMA em andamento tem uma marca; a CPU que a acessa passa primeiro pela materialização do
  DMA (seção 16.2).
- **Coerência com o código traduzido**: escrita na flash (gravação pelo próprio firmware) invalida os blocos daquela faixa, como hoje.

## 16. Periféricos

### 16.1. Biblioteca de periféricos

[C] Os nossos periféricos de hoje já separam, sem dizer, as três camadas pedidas: o SPI do STM32 tem a lógica de quadros (núcleo), os
registradores do STM32 (adaptador) e a ponte para o Core (`Stm32SpiLink`). A proposta [H] é tornar isso a regra:

| Camada | Exemplo (UART) | Compartilhado entre |
|---|---|---|
| Núcleo funcional | quadro (dados, paridade, stop), baud em ps, FIFOs, instante de cada byte, erros | STM32, ESP32, AVR, RP2040 |
| Adaptador da IP | `USART_SR/DR/BRR/CR1..3` do STM32F4; `UART_FIFO/STATUS/CONF0` do ESP32; `UCSR0A/UDR0` do AVR | cada versão de IP |
| Configuração | profundidade das FIFOs, clocks, IRQ, canais de DMA, pinos | do descritor |
| Eventos | fim de quadro, timeout de recepção | motor de eventos |
| Fronteira | bytes com instante; bordas só se observadas | Core |

Não forçar o compartilhamento quando a IP difere no comportamento (o SPI do ESP32, que é um sequenciador de fases, não tem quase nada
em comum com o SPI do STM32).

### 16.2. DMA

[M][C] O documento 82 já fez a primeira versão da ideia pedida: o DMA do STM32 planeja a transferência inteira e só a executa quando
alguém olha (leitura do contador, do periférico ou fim), com os mesmos ciclos do programa. Ganho medido: 900 → 208 ns por byte de SPI.
[H] O desenho geral, para todo DMA:

- **Plano**: (origem, destino, passo, N itens, instante do primeiro, período, prioridade, modo circular, metade/fim).
- **Materialização sob demanda**: `materializar(t)` copia os itens devidos até `t` de uma vez (`memcpy` quando origem e destino são
  memória contígua; laço curto quando é periférico). Chamada por: leitura de registradores do DMA, acesso da CPU a uma página marcada
  "sob DMA", acesso ao periférico do outro lado, eventos de metade e de fim.
- **Interrupções**: eventos agendados em `t(N/2)` e `t(N)`; o circular reagenda.
- **Arbitragem entre canais**: planos de canais que disputam o mesmo barramento têm o período combinado; quando a prioridade importa
  (um canal de alta prioridade atrasando outro), o plano do mais baixo é recalculado no instante em que o outro começa.
- **Periférico → memória** (ADC, UART RX, SPI RX, I2S RX): o valor de cada item vem do núcleo do periférico (amostra do sinal no instante
  do item) e é escrito ao materializar.
- **Zero cópia**: buffers de memória → periférico que vão ao Core (tela por SPI, áudio por I2S) são entregues como referência à RAM do
  MCU com o intervalo de instantes; o Core lê antes de a CPU poder mudar aquela página (a página fica marcada até a entrega).

### 16.3. I2S, ADC, DAC, PWM

- **I2S** [H]: processar por bloco de DMA; cada bloco é uma amostra vetor com instante inicial e taxa. Bordas de BCLK/WS só para um
  instrumento que as peça.
- **ADC** [C][H]: calcular a conversão a partir da tensão do nó no instante de amostragem (o Core já tem a tensão); tempo de aquisição e
  conversão pelo relógio do ADC; sequência e modo contínuo como plano, igual ao DMA.
- **DAC** [H]: eventos de mudança de valor; nada entre eles.
- **PWM e timers** [C]: o documento 79 já manda ao Core a descrição da onda (período, comparação, fase, saídas complementares, tempo
  morto) em vez das bordas. Falta: não mandar quando o canal está sem saída (o custo de 1–1,7 µs por escrita da seção 4.2).

### 16.4. Detalhe conforme quem observa

[C] Já existe para SPI (quiet), UART (bytes), I2C (transações) e PWM (ondas): quando nenhum instrumento observa as bordas, o periférico
entrega a unidade maior. [H] Generalização: cada sinal tem uma **demanda de observação** mantida pelo Core (nenhuma, byte, quadro,
borda), e o periférico escolhe a representação mais compacta que a satisfaz. Ligar um analisador lógico muda a demanda daquele fio; o
periférico passa a materializar bordas **a partir do instante atual**, sem mudar o que o programa vê.

## 17. Vários núcleos e vários MCUs

[C] Hoje: uma thread executa os dois núcleos do ESP32 em turnos de 10 µs de tempo do chip, com relógio próprio por núcleo; a
interrupção entre núcleos é exata (a vCPU que a levanta sai, a outra entra naquele instante).

| Opção | Prós | Contras |
|---|---|---|
| Turnos numa thread (hoje) | determinístico; sem trava | um núcleo do PC por chip |
| Thread por núcleo (MTTCG) | usa mais núcleos do PC | memória compartilhada sem ordem de tempo; o LasecSimul usou MTTCG no ESP32 e passou ao tempo determinístico (documentos 32, 36, 39, 43) [C] |
| Janelas de tempo com threads | paralelo e reproduzível se a janela é menor que a latência de comunicação | trava a cada janela; ganho só se os dois núcleos estão ocupados |

Recomendação [H]: **manter os turnos** para os núcleos do mesmo chip, e **uma thread por MCU** para vários MCUs, cada uma rodando até o
horizonte do seu grupo de acoplamento. MCUs sem ligação no circuito não sincronizam entre si. Num thin client, isso é o paralelismo
que importa: várias placas e várias sessões, não os dois núcleos de um ESP32.

## 18. Ociosidade

[M] Medido: 9–11 % de um núcleo para um STM32 dormindo com o SysTick a 1 kHz; 5–7 % para um ESP32 piscando um LED (seção 4.3).
[C] Causas: cada tique acorda a thread da vCPU (o Windows leva dezenas de µs para acordar uma thread), há uma sincronização com o Core
por janela de tempo, e uma espera ativa de até 50 µs (`LASECSIMUL_LOCKSTEP_SPIN_US`) antes de dormir.

Estratégias [H], da mais barata à mais estrutural:

1. **Espera ativa só quando compensa**: girar só se há núcleo livre no PC (número de threads prontas < núcleos) e a resposta costuma
   vir dentro do giro; senão, dormir direto. Num thin client cheio, nunca girar.
2. **Tique sem acordar**: uma interrupção de timer cujo tratador não produz nada observável (só incrementa um contador em RAM e volta a
   dormir) não precisa custar uma ida ao Core. O MCU executa os tiques em sequência até o próximo instante em que algo observável
   possa acontecer (horizonte do Core ou saída de pino), e só então sincroniza.
3. **Salto até o próximo evento** quando a CPU dorme e nada no circuito pode acordá-la antes: o relógio pula, sem executar e sem
   despertar.
4. **Laços de espera** (já feito, documentos 72, 80, 82, 83): pular voltas que não mudam nada, com o teste de exatidão.
5. **Tarefa ociosa do RTOS**: o FreeRTOS já chama `waiti`/`WFI`; com 2 e 3, isso fica quase de graça.

Meta [H]: menos de 1 % de um núcleo por MCU ocioso em tempo real.

## 19. Descritores dos microcontroladores (LQEMU MCU Device Descriptor)

[C] Hoje cada chip é uma máquina em C (`esp32-simul`, `stm32f405-simul`) e um adaptador no Core com o mapa de pinos; o Core já lê
`mcu.lsdevice` e `subcircuits/*.lssubcircuit` (JSON). [H] Proposta:

- **XML com herança**: `cortex-m4f.xml` ← `stm32.xml` ← `stm32f4.xml` ← `stm32f407.xml` (só as diferenças: memória, pinos, quais
  instâncias de IP).
- **O XML liga comportamentos que existem em código**; não descreve lógica. Um periférico entra assim:

```xml
<peripheral name="USART2" ip="st-usart" version="v1" base="0x40004400" clock="APB1" irq="38">
  <dma request="tx" controller="DMA1" stream="6" channel="4"/>
  <dma request="rx" controller="DMA1" stream="5" channel="4"/>
  <pins tx="PA2:AF7,PD5:AF7" rx="PA3:AF7,PD6:AF7"/>
</peripheral>
```

- **Registradores vêm do CMSIS-SVD** do fabricante (endereço, largura, campos, valor de reset, acesso): o importador gera a tabela de
  página de dispositivo (seção 15); o adaptador da IP implementa só o comportamento. O SVD não diz W1C/RC de forma confiável; isso vai
  no adaptador [E].
- **Compilado antes**: o XML vira uma imagem binária (tabelas de páginas, lista de periféricos, árvore de clock) no build ou na
  primeira abertura; em execução não há XML.
- **Validação automática**: esquema XSD, mais um teste que monta o chip e confere que todo endereço do SVD tem dono e todo IRQ tem
  vetor.
- **Um chip novo sem IP nova não exige recompilar** o emulador; uma IP nova exige o adaptador dela e mais nada.

Fontes para importar: CMSIS-SVD (registradores), CMSIS-Pack (memória, variantes), os dados de pinos da ST (os XML do STM32CubeMX
descrevem as funções alternativas) e os `soc/*.h` do ESP-IDF [E]. A licença desses arquivos precisa ser verificada antes de
redistribuí-los (seção 25).

## 20. Integração com o LasecSimul

[C] Hoje: processo separado, memória compartilhada com anéis de eventos de 64 bytes, foto das entradas, duas campainhas por QEMU,
passo travado. Bem feito para isolar falhas, caro em cada sincronização (seções 4.3 e 7.3).

| Opção | Custo por sincronização | Isolamento de falhas | Observação |
|---|---|---|---|
| Processo + memória compartilhada (hoje) | dezenas de µs com despertar de thread | total | o que existe |
| Biblioteca no processo do Core | uma chamada ou uma variável atômica | uma falha derruba a sessão | **recomendado** [H] |
| Processo por sessão com todos os MCUs dentro | intermediário | por sessão | se o Core continuar fora |
| WebAssembly | alto (sem JIT nativo do TCG) | total | não serve ao TCG [C] |

Princípios que valem em qualquer opção (vários já valem hoje [C]):

- nada de JSON no caminho quente; estruturas binárias fixas;
- o sinal sai como onda (nível + instantes, ou período/ciclo/fase), não borda a borda;
- a interface gráfica lê o estado em ritmo próprio (dezenas de quadros por segundo), nunca puxa o ritmo da simulação. Um PWM de
  100 kHz é uma descrição, não 200 mil atualizações;
- instrumentos (osciloscópio, analisador lógico) são observadores que mudam a demanda de detalhe (seção 16.4).

## 21. Sugestões para thin clients e PCs antigos

O alvo: um servidor com várias sessões ao mesmo tempo, e PCs de 2 a 4 núcleos com 4 a 8 GB de memória. Em ordem de ganho por esforço:

| # | Sugestão | Por quê (evidência) | Esforço | Onde |
|---|---|---|---|---|
| 1 | **Não girar esperando** quando não há núcleo livre: espera ativa adaptativa no QEMU (`vnext_spin_until`) e no Core (`artifactAnsweredSoon`) | [M] os dois giram; num servidor cheio, o giro de uma sessão rouba o núcleo de outra; num PC de 2 núcleos, o giro do Core rouba o do QEMU | dias | fork atual |
| 2 | **Tique sem ida ao Core** e salto até o próximo evento observável (seção 18) | [M] 9–11 % de um núcleo por STM32 ocioso, 5–7 % por ESP32 | 1–2 semanas | fork atual |
| 3 | **Distribuir as threads quentes por núcleos físicos**: a extensão ou o Core reserva um núcleo físico para cada vCPU ativa e evita dois quentes no mesmo par de HT | [M] +25 % fixando o QEMU; [H] maior num servidor cheio | dias; precisa coordenar entre sessões (um serviço da máquina) | Core + instalador |
| 4 | **Limitar o cache de código traduzido** (`-accel tcg,tb-size=32` ou 64 MB) e não reservar 150–200 MB por placa | [M] 149–197 MB reservados por QEMU, 22–66 MB usados | horas + teste | linha de comando do QEMU |
| 5 | **Descanso real em tempo real**: quando a simulação está à frente do relógio de parede, dormir com timer de alta resolução, sem giro | [C] já é assim no Core; conferir os laços de espera restantes | dias | Core |
| 6 | **Biblioteca no processo do Core** (seção 20) | [H] tira a troca entre processos de toda sincronização | meses | LQEMU |
| 7 | **Interface gráfica com ritmo fixo e barato**: atualizar só o que mudou, no máximo a 30 quadros por segundo, e nada com a janela minimizada | [C] documento 70 (zoom e desenho) | semanas | extensão |
| 8 | **Perfil "leve"** escolhido pelo instalador em PC fraco: tempo real com tolerância maior, instrumentos com taxa menor | [H] | dias | extensão |

Para medir o efeito de cada uma, usar o cenário de referência da seção 24.3 (8 sessões, cada uma com um ESP32 piscando e um STM32 com
I2C), olhando o uso total de processador e o pior segundo de cada sessão.

## 22. Firmware, ROMs e partida

[C] O LasecSimul já separa: descritor (máquina no QEMU), firmware do usuário (`merged.bin` do ESP32, ELF do STM32), ROM do fabricante
(`devices/qemu-esp32/bin/esp32/rom`), eFuse e flash. Formatos lidos hoje: ELF e BIN (ESP32 por `merged.bin` com bootloader e tabela de
partições) [C]. A acrescentar [H]: Intel HEX (Arduino AVR e muitas IDEs), UF2 (RP2040, placas com bootloader UF2).

[C] A ROM do ESP32 é executada como está, porque o ESP-IDF chama funções dela (boot, `ets_printf`, `memcpy` da ROM, partes do Wi-Fi).
[H] Substituir rotinas da ROM por código nativo (por exemplo `memcpy`, `crc32`, o `ets_delay_us` da ROM) dá ganho só onde elas pesam no
perfil, e precisa manter registradores, janela, memória e o tempo gasto. No perfil de hoje não aparecem; não recomendo agora.

## 23. Validação diferencial

[C] O que já existe e funciona como base:

- `scripts/test-loop-skip.mjs`: o mesmo firmware com e sem os atalhos de laço; compara cada escrita ao Core, na ordem e no
  nanossegundo (documentos 72 e 83);
- firmwares que medem o próprio tempo em ciclos (`[V]`, autoteste do STM32, `espera_contada`): o número tem de ser o mesmo até o
  último ciclo;
- `qemu.py test`: modelos (qtest por registrador), bateria do ESP32, placas, HAL, depurador, várias placas;
- `spi_byte_equivalence_test`: o mesmo quadro borda a borda e por bytes.

Proposta [H]:

1. **Diferencial de execução**: rodar o mesmo firmware no motor antigo e no novo e comparar o registro de eventos para o Core
   (instante, endereço, valor), os ciclos que o firmware mede e a memória no fim. Uma divergência aponta a primeira escrita diferente.
2. **Diferencial por instrução** para a CPU: executar blocos aleatórios de instruções nos dois motores e comparar registradores e
   flags (fuzzing de instruções); útil no interpretador AVR e em qualquer mudança de custo por ciclo.
3. **Placa real como referência**: um conjunto de firmwares que imprimem tempos e valores (os mesmos benchmarks) rodados em placas
   ESP32, ESP32-S3, STM32F405 (e ATmega328P) do laboratório, com o resultado guardado como referência; o QEMU não é a verdade quando
   difere da placa ou do manual.
4. **Periférico isolado**: o núcleo funcional e o adaptador de IP testados sem CPU (como os qtest), com sequências de registradores
   tiradas do HAL do fabricante.

## 24. Benchmarks (para usar durante todo o desenvolvimento)

### 24.1. Os que já existem

| Cenário | Firmware / script |
|---|---|
| Cálculo e `printf` | `guest_lasecplot_burst` (ESP32) |
| Polling intenso de periférico | `guest_i2c_workload`, `bench-spi`, cargas `m1`–`m5`, `byteA` |
| Ociosidade | `guest_blink_gpio13` (ESP32), `ocioso.elf` (STM32, rascunho desta auditoria) |
| GPIO, UART, I2C, PWM, ADC | `bench-*.elf` (STM32), `guest_*` (ESP32) |
| SPI rápido e DMA | `m4`/`m5` (DMA), `blocoA` (`writeBytes`) |
| Custo por acesso | `acesso.c` (`a1`–`a3`, rascunho desta auditoria) |
| Várias placas | `measure-mcu-board.mjs --boards stm32f405,stm32f405,...` |
| Partida | `scripts/measure-qemu-start.mjs` |

### 24.2. Os que faltam

Ponto flutuante (FFT e filtro em `float`), FreeRTOS com várias tarefas, interrupções periódicas a 10/50/100 kHz, timers simultâneos,
I2S com áudio por DMA, ADC com DMA, comunicação entre núcleos do ESP32 (fila do FreeRTOS), comunicação entre dois MCUs (UART e SPI),
e o cenário de servidor (24.3).

### 24.3. Métricas e condições

- Instruções e ciclos do convidado por segundo, velocidade em "x" (tempo do chip por segundo de parede), processador do QEMU e do Core
  (por thread), memória privada e em uso, partida, eventos por segundo para o Core, pior segundo em tempo real.
- Sempre: mediana de pelo menos 7 rodadas intercaladas entre as versões comparadas; com e sem processos fixos em núcleos; máquina sem
  outras cargas, ou cenário de servidor declarado.
- **Cenário de servidor**: 8 sessões, cada uma com um ESP32 piscando e um STM32 com I2C contínuo, em tempo real. Mede: uso total de
  processador, pior segundo de cada sessão, memória total.

## 25. Licenciamento

[C] O LasecSimul é **GPL-3.0-or-later** (`LICENSE`, `LICENSE-POLICY.md`). O QEMU "como um todo" é GPL-2.0; os arquivos têm licenças
próprias, e os sem cabeçalho são GPL-2.0-or-later (está no `LICENSE` do QEMU). Contagem por cabeçalho no fonte que usamos:

| Parte | Licenças | Compatível com GPL-3.0 se incorporada? |
|---|---|---|
| `tcg/` | MIT, LGPL-2.1+, GPL-2.0+ | **sim** |
| `accel/tcg/` | LGPL-2.1+, GPL-2.0+, MIT | **sim** |
| `target/arm`, `target/xtensa`, `target/riscv`, `target/avr` | LGPL-2.1+, GPL-2.0+, MIT (núcleos de exemplo `dc232b`, `fsf` sem "or later": não usados) | **sim** |
| `hw/` dos nossos chips, `system/`, `qom/`, `util/` | GPL-2.0+, LGPL, MIT | **sim**, exceto `util/bitmap.c`, `util/crc-ccitt.c`, `util/chardev_open.c` (GPL-2.0-only): trocar se forem para dentro |
| `hw/arm/smmu*`, Aspeed, MIPS, Xen e outros | alguns GPL-2.0-only | não usados |

Consequências:

- **Hoje** o QEMU é um programa separado, distribuído junto (agregação): a GPL-2.0 dele e a GPL-3.0 do LasecSimul convivem, com o fonte
  dos patches publicado (`devices/qemu-esp32/patches`) [C].
- **Como biblioteca no Core**, a obra combinada é GPL-3.0 e só pode incluir código com "or later", LGPL ou permissivo. Pela contagem
  acima, o necessário cumpre isso, trocando três utilitários [C]. Separar em DLL ou processo **não** muda as obrigações de fonte e de
  avisos [C].
- **Os patches da Espressif**: GPL-2.0-or-later nos arquivos que usamos [C]; conferir cada arquivo novo que entrar.
- **ROMs da Espressif**: binários distribuídos pela Espressif para uso com o QEMU; manter a origem e o aviso em
  `THIRD-PARTY-LICENSES.md`, como hoje [C]. Não redistribuir ROM de outro fabricante sem permissão explícita.
- **SVD, Pack e dados de pinos dos fabricantes**: licenças próprias (Apache-2.0 nos CMSIS-Pack da ST e da Arm, em geral; outras
  variam) [E]. Converter para o nosso formato não apaga a origem: guardar o arquivo de origem e o aviso.
- **Manter o código reutilizado atualizado**: o fluxo atual (`qemu.py export/prepare`, patches por assunto, fonte de base fixo e
  verificado) já é a resposta. Ao extrair (Alternativa C), manter um diretório `third_party/qemu` com o caminho de origem e o commit de
  cada arquivo, e um script que compara com o upstream e lista as correções de segurança a trazer.

Esta seção é uma análise de engenharia, não um parecer jurídico.

## 26. Protótipos que pedem autorização

| # | Protótipo | Pergunta que responde | Escopo | Critério de sucesso |
|---|---|---|---|---|
| P1 | Espera adaptativa (sugestão 1) | quanto do processador de um servidor cheio é giro | QEMU e Core, uma variável de ambiente para comparar | cenário de servidor: −20 % de processador total sem piorar o pior segundo |
| P2 | Tique sem ida ao Core (sugestão 2) | um MCU ocioso pode custar < 1 %? | máquinas STM32 e ESP32, com o teste de exatidão | ocioso ≤ 1 % de um núcleo; `test-loop-skip` e aceite iguais |
| P3 | Distribuição das threads (sugestão 3) | o ganho de 25 % se mantém com 8 sessões? | um serviço que dá um núcleo físico por vCPU ativa | cenário de servidor: +15 % na velocidade máxima média |
| P4 | Interpretador AVR | interpretador bate o TCG no AVR? | ATmega328P: CPU, GPIO, timer0/1/2, USART, ADC; uma semana de trabalho | ≥ 100 MIPS do convidado, ciclos exatos contra a placa |
| P5 | QEMU como biblioteca no Core | quanto se ganha tirando a troca entre processos | ESP32 só com GPIO e UART, carregado por `LoadLibrary`, mesma máquina | sincronização ≤ 2 µs; `transfer()` do SPI e I2C ≥ 1,5x o atual |
| P6 | Descritor de um segundo STM32 | o descritor cobre uma variante sem código novo? | STM32F401 (mesmas IPs do F405) a partir de SVD + XML | autoteste e HAL passam sem mudar código C |

Nenhum foi iniciado.

## 27. Matriz de riscos

| Risco | Probabilidade | Impacto | Mitigação |
|---|---|---|---|
| Perder a exatidão de tempo ao trocar o motor de tempo | média | alto | teste diferencial (seção 23) obrigatório em cada etapa; tempo inteiro em ps |
| Emulador no processo do Core derrubar a sessão | média | médio | `CrashGuard` + modo processo separado mantido |
| Divergir do upstream do QEMU e da Espressif | alta | médio | patches por assunto, `qemu.py`, comparação automática |
| Volume de periféricos do ESP32 (Wi-Fi, cripto) | alta | alto | levar por último; manter o QEMU atual como plano B do ESP32 |
| Esforço maior que o estimado | alta | médio | etapas que entregam ganho sozinhas (B), critério para seguir |
| Medidas instáveis nesta máquina | alta | médio | 7+ rodadas, núcleos fixos, cenário declarado |
| Licença de dados de fabricantes | baixa | médio | guardar origem e aviso; não redistribuir sem verificar |
| Regressão de funções existentes (GDB, Wi-Fi, várias placas) | média | alto | o aceite completo a cada promoção, como hoje |

## 28. Roteiro

Cada etapa entrega algo medido e pode parar sem deixar o projeto quebrado. Esforço em pessoa-mês **[H]**.

| Etapa | Conteúdo | Depende de | Esforço | Aceite |
|---|---|---|---|---|
| 0. Linha de base | esta auditoria + os benchmarks que faltam (24.2) + o cenário de servidor | — | 0,5 | números publicados com o método |
| 1. Ociosidade e espera (P1, P2, P3) | sugestões 1–4 da seção 21, no fork atual | 0 | 1 | ocioso ≤ 1 %; servidor −20 % de processador |
| 2. Interface de CPU | `LqCpu` sobre o TCG atual, dentro do fork | 0 | 1 | as máquinas atuais usam só a interface; aceite igual |
| 3. Memória e MMIO | tabela de páginas de dispositivo; periféricos registrados por tabela | 2 | 1,5 | custo por acesso −30 %; aceite igual |
| 4. Tempo e eventos | tempo inteiro em ps; fila de eventos própria; ciclos por bloco | 2 | 2 | teste diferencial: mesmas escritas, mesmos ciclos (exceto o modelo de ciclos novo, validado com placa) |
| 5. Primeiro MCU no motor novo | STM32F405 (o mais novo e menor) | 3, 4 | 2 | autoteste, HAL, placas e GDB passam |
| 6. Periféricos fundamentais | GPIO, EXTI, NVIC, timers, UART, RCC na biblioteca de periféricos | 5 | 2 | idem, mais benchmarks iguais ou melhores |
| 7. Periféricos de alto desempenho | DMA (plano geral), SPI, I2C, ADC, I2S, PWM | 6 | 3 | DMA de SPI a 42 MHz ≥ 1,0x; I2S estéreo 48 kHz ≥ 2x |
| 8. Descritores | XML + importador de SVD; P6 | 6 | 1,5 | STM32F401 sem código novo |
| 9. Arquiteturas | AVR (P4), ESP32/S3 no motor novo, RISC-V (C3) | 5–8 | 6–9 | bateria do ESP32, exemplos, Wi-Fi |
| 10. Integração em processo | P5 → biblioteca no Core | 2, 5 | 3 | sincronização ≤ 2 µs; aceite completo |
| 11. Várias placas e sessões | thread por MCU, grupos de acoplamento | 10 | 1,5 | cenário de servidor em tempo real com folga ≥ 30 % |
| 12. Otimização dirigida | o que o perfil apontar | todas | contínuo | — |

Total até a etapa 11: **25 a 30 pessoa-mês** [H]. As etapas 0, 1 e 2 (2,5 pm) já trazem o ganho mais visível para thin clients.

## 29. Critérios objetivos de aceitação (para cada etapa)

- O aceite completo (`scripts/qemu.py test` ou o seu sucessor) passa.
- O teste diferencial não acusa divergência de escrita, ordem ou ciclo, exceto as mudanças de fidelidade declaradas e validadas com placa.
- Os benchmarks da seção 24 não pioram mais que o ruído medido (mediana de 7 rodadas) em nenhuma carga, e melhoram na carga-alvo.
- Ocioso: ≤ 1 % de um núcleo por MCU em tempo real (a partir da etapa 1).
- Memória: ≤ 64 MB reservados por MCU (a partir da etapa 1).
- Cenário de servidor (8 sessões): pior segundo ≥ 0,95x em todas.

## 30. Estrutura de diretórios

A hipótese da tarefa é boa como destino. Ajustes [H]:

- **`cpu/tcg` não é uma pasta nossa**: o TCG fica em `third_party/qemu/` (cópia rastreada, com origem por arquivo); `cpu/` guarda só a
  interface e os adaptadores (`cpu/tcg-arm-m`, `cpu/tcg-xtensa`, `cpu/tcg-riscv`, `cpu/interp-avr`).
- **`vendors/` e `devices/` viram `ip/` e `chips/`**: o que se reaproveita entre chips é a versão da IP, não o fabricante.
- **`core/clocks` e `core/interrupts`** ficam dentro do motor de tempo e de eventos, que são uma coisa só no caminho quente.
- **`integration/lasecsimul`** é o lugar da ponte com o Core e da fronteira de sinais.
- **Dentro do repositório do LasecSimul** (por exemplo `engine/`), não um repositório à parte, enquanto o Core for o único usuário: os
  testes de hoje (`qemu.py test`, placas, exemplos) continuam valendo.

```text
engine/
├── third_party/qemu/        tcg/, accel/tcg (parte), target/{arm,xtensa,riscv}, utilitários; origem por arquivo
├── cpu/                     api.h + tcg-arm-m/, tcg-xtensa/, tcg-riscv/, interp-avr/
├── core/                    time/, events/, memory/ (mapa + MMIO), scheduler/
├── periph/                  núcleos funcionais
├── ip/                      st-usart-v1/, st-spi-v1/, esp32-uart/, avr-usart/ ...
├── chips/                   descritores XML + o código próprio de cada chip
├── tools/                   importador de SVD, compilador de descritores
├── integration/lasecsimul/  ponte com o Core, ondas
└── tests/  benchmarks/
```

## 31. Recomendação final

1. **Não começar por um emulador novo.** As medidas mostram que o tempo não está na execução de instruções (tradução < 0,5 %, código
   traduzido de 7 % a 56 %), e sim na ociosidade, na espera entre processos, no caminho de acesso a periférico e na colocação das
   threads [M].
2. **Etapas 0 a 2 primeiro** (2,5 pessoa-mês): espera adaptativa, tique sem ida ao Core, distribuição de threads, menos memória de
   código e a interface de CPU dentro do fork. É o maior ganho para thin clients e PCs antigos, com o menor risco [H, com base em M].
3. **Depois, o MCU Engine nosso dentro do fork** (etapas 3 a 8), começando pelo STM32F405.
4. **O processo único** (etapa 10) quando a interface de CPU e o motor de tempo estiverem prontos: é o maior ganho estrutural [H] e a
   licença permite [C].
5. **AVR com interpretador** (P4), avaliado por protótipo.
6. **Extrair o TCG (Alternativa C)** só se, depois disso, o perfil mostrar mais de 15 % em código do QEMU fora do TCG e dos frontends.

### O que está provado e o que não está

| Conclusão | Base |
|---|---|
| A tradução de código não pesa; o TCG em si não é o gargalo | [M] |
| O acesso a periférico, a ociosidade, a espera entre processos e a colocação das threads pesam | [M] |
| TCG e frontends podem ser incorporados num programa GPL-3.0 | [C] |
| O TCG pode ser separado do QEMU | [E] libtcg, tlib; esforço [H] |
| Biblioteca no processo dá 1,5x ou mais nas cargas de periférico | [H] → P5 |
| Ociosidade < 1 % é alcançável | [H] → P2 |
| Interpretador AVR bate o TCG | [H] → P4 |
| Descritores evitam código por chip quando as IPs já existem | [H] → P6 |
| Estimativas de esforço | [H] |

## 32. Onde está cada entregável pedido

| Entregável | Seção | Entregável | Seção |
|---|---|---|---|
| 1. Arquitetura atual do QEMU | 2 | 16. Motor de eventos | 13 |
| 2. Relatório do TCG | 3.1 | 17. Motor de memória | 15 |
| 3. Mapa de dependências do TCG | 3.2 | 18. Periféricos | 16 |
| 4. Viabilidade de desacoplamento | 3.3 | 19. DMA | 16.2 |
| 5–7. Reutilizar / reimplementar / eliminar | 5 | 20. I2S e sinais rápidos | 16.3, 16.4 |
| 8. Profiling | 4.1–4.3 | 21. Ociosidade | 18 |
| 9. Benchmarks atuais | 4.4–4.6, 24 | 22. Descritores | 19 |
| 10. Alternativas | 9 | 23. Integração | 20 |
| 11. Arquitetura recomendada | 7 | 24. Validação diferencial | 23 |
| 12. Diagramas estruturais | 2.1, 6.4, 7.1 | 25. Licenciamento | 25 |
| 13. Sequências | 8 | 26. Riscos | 27 |
| 14. Interfaces | 11 | 27. Esforço | 5.1, 28 |
| 15. Tempo virtual | 12 | 28–30. Roteiro, aceite, recomendação | 28, 29, 31 |

## Fontes externas

- [FAQ do Unicorn](https://raw.githubusercontent.com/unicorn-engine/unicorn/master/docs/FAQ.md)
- [libtcg: lifting de código com o QEMU (rev.ng, DVCon)](https://dvcon-proceedings.org/wp-content/uploads/147-libtcg-Accurate-lifting-of-executable-code-using-QEMU.pdf)
- [Proposta original da libtcg na lista do QEMU (2016)](https://lists.nongnu.org/archive/html/qemu-devel/2016-11/msg04847.html)
- [Simulação de CPU no Renode e a tlib (RISC-V International)](https://riscv.org/blog/cpu-rtl-co-simulation-in-renode/)
- [Renode no GitHub](https://github.com/renode/renode)
- [QEMU da Espressif: chips suportados (blog da Espressif)](https://developer.espressif.com/blog/2026/09/zephyr-espressif-qemu-hello-world/)
- [QEMU no ESP-IDF (ESP32-S3)](https://docs.espressif.com/projects/esp-idf/en/latest/esp32s3/api-guides/tools/qemu.html)
- [Licença do QEMU](https://wiki.qemu-project.org/License)
