# 80. Velocidade dos barramentos e de várias placas (2026-12-16)

Pedido: a simulação em tempo real, no mínimo, com as oito estações thin client no mesmo computador. Este documento diz o que
deixava a UART contínua, o I2C de várias placas e as bordas observadas abaixo do tempo real, o que mudou e como medir de novo.

## Resultado

Medido com `scripts/measure-mcu-board.mjs` (STM32F405 a 168 MHz, as cargas de `make bench`, tempo real pedido), neste
computador. "Pior" é o segundo mais lento da medição.

| Carga | v0.0.135 | Agora | Core, QEMU (% de um núcleo) |
|---|---|---|---|
| UART 115200 contínua, ida e volta | 0,26x | 1,000x (pior 0,998x) | 85 %, 86 % |
| GPIO 10 kHz + EXTI | 0,64x | 1,000x | 41 %, 46 % |
| PWM 10 kHz complementar | 0,97x, Core 97 % | 1,000x | 39 %, 41 % |
| I2C 400 kHz contínuo | 0,99x, Core 87 % | 1,000x (pior 0,999x) | 48 %, 52 % |
| SPI 5,25 MHz contínuo, ninguém nas bordas (uma tela) | 0,055x | 0,54x | 94 %, 97 % |
| SPI 5,25 MHz contínuo, borda a borda até outro pino de MCU | 0,005x | 0,014x | 95 %, 5 % |
| 2 placas, I2C contínuo | 0,09x | 1,000x (pior 0,998x) | 48 %, 51 % cada |
| 4 placas, I2C contínuo | — | 1,000x (pior 0,999x) | 65 %, 71 % cada |
| 8 placas na mesma simulação, I2C contínuo | — | 1,02x (pior 0,95x) | 99 %, 99 % cada |
| 2 placas, GPIO / PWM | 0,46x / 0,34x | 1,000x / 1,009x | 72 % / 94 % |
| 2 placas, UART contínua nas duas | — | 0,48x | 96 %, 47 % cada |

Oito sessões ao mesmo tempo, um Core cada, como oito estações: projetos de aula com ESP32 (display, SPI, RMS, aliasing) a 1,000x, pior segundo
0,995x; oito UARTs contínuas a 1,000x, pior 0,995x; oito I2C contínuos a 1,000x, pior 0,980x; oito PWM a 1,000x, pior 0,990x.

Um pouco acima de 1x: a simulação recupera o atraso da partida.

## O que estava errado

### 1. Toda escrita do STM32 parava o chip

O QEMU pergunta ao chip se uma borda pode interromper o programa agora (`VnextChip::irq_armed`). Se pode, cada escrita num
periférico segura o chip até o Core responder, para a interrupção cair no instante certo. O STM32 respondia que sim **sempre**:
as palavras da onda de um timer vão em grupo, e todas menos a última levam a bandeira `STM32_TIMER_MORE`; `timer_wave` comparava
a palavra inteira com zero, e a bandeira passava por "este timer espera bordas". Desde o reset os 14 timers contavam como
vigiando pinos. Cada `GPIO`, cada byte da UART, cada quadro do SPI esperava o Core.

A explicação da seção 6 do documento 79 para a UART ("o laço que lê o SR sincroniza a cada leitura") estava errada: ler o SR não
sincroniza. O que parava era a escrita no DR.

### 2. Esperar girando custava o processador inteiro

`while (!(USART2->SR & USART_SR_TXE));` dá centenas de voltas por byte. No ESP32 o QEMU já pulava as voltas em que nada muda
(documento 72); no ARM o atalho nunca entrava. Agora entra, para as leituras que o modelo garante (SR da USART, do I2C mestre e do
SPI: `memory_region_read_holds_until`), e também quando a espera conta as voltas, `while (!(SR & FLAG) && --n);`:

- uma volta é executada sob observação, e os blocos por onde ela passou ficam anotados;
- as instruções desse caminho são lidas (`target/arm/tcg/poll-count.c`). Se a volta só conta num registrador e o compara com
  constantes ou com registradores que ela não muda, as próximas são iguais até a conta chegar a um desses valores;
- o QEMU soma ao contador e ao tempo as voltas que cabem, e executa as últimas. Qualquer instrução fora da lista curta do arquivo:
  a espera é executada inteira, como antes.

O programa não vê diferença: no ritmo livre, o teste `espera_contada` do autoteste dá os mesmos números, até o último ciclo, com e
sem o atalho (`LASECSIMUL_LOOP_SKIP=0`).

### 3. Várias placas andavam em turnos

O Core tem um relógio só, o da placa mais atrasada. Uma leitura de I2C precisava da resposta no instante dela, e o relógio só
chegava lá quando todas as outras tivessem passado por ele. ABI do transporte 1.5:

- **`core_report_ns`**: o Core diz a uma placa até onde precisa que ela prove ter chegado, porque outra espera. Ela avisa ao
  passar por ali, sem parar. Antes só dizia onde estava nas próprias paradas.
- **`LASEC_AT_I2C_EARLY`**: quando todos os dispositivos do barramento respondem só com o que já receberam (memória, display:
  `i2c_answers_alone`, ABI de dispositivo 4.5) e nenhum instrumento mostra os fios, o Core responde assim que vê o pedido, sem esperar
  o relógio chegar nele. Só com mais de um MCU na simulação: com um só, o relógio é o dele.
- o sono do ritmo de tempo real do Core acorda para responder, e volta a dormir até o mesmo prazo.

### 4. Cada borda custava caro ao Core

- A UART acordava o Core a cada bit que sai e a cada amostra do que chega, umas 20 vezes por byte. Agora, a cada mudança de nível, e uma
  vez no meio do stop (`core/include/lasecsimul/adapter/UartWire.hpp`). Vale também para o ESP32.
- Um grupo de um ou dois nós (um pino ligado a outro, um RC) sai por conta direta, sem montar uma fatoração
  (`CircuitGroup::tryDirect`). É a rede típica de um pino de MCU.
- A mesma pergunta ao adaptador (níveis, entradas, próximos despertares) era feita três ou quatro vezes no mesmo instante. Um contador
  (`IMcuAdapter::stateEpoch`) diz quando nada mudou desde a última.
- O QEMU esperava a resposta acordado por 50 µs e depois dormia; um byte de UART leva pouco mais que isso, e cada um pagava ainda o
  despertar da thread. Agora ele espera até quatro vezes isso enquanto o Core está trabalhando (`coreAwake`), se a placa está sozinha: com
  outras, o Core pode estar trabalhando para elas, e oito placas olhando custavam um sexto da velocidade.

### 5. O SPI parava a cada byte

Com o MISO solto (uma tela), o que o mestre vai ler é sabido de antemão. O Core diz ao adaptador que pinos nada de fora move
(`set_pin_steady`, ABI do adaptador 3.11), e o adaptador ao QEMU (byte 104 do snapshot). Então:

- o chip não para para saber o que leu;
- se ninguém olha as bordas, ou só dispositivos que tomam bytes inteiros (as telas), os quadros vão juntos, até 32 bytes ou 25 µs. Tudo o
  mais que vai ao Core, e toda leitura do circuito, passa na frente só depois deles: o D/C da tela chega com o byte certo.

Com um analisador lógico nos fios os quadros vão um a um, cada um no seu instante.

## Depurar

Três defeitos apareceram com o menu "Depurar com GDB" no STM32:

- a extensão C/C++ toma a primeira parada como a entrada do programa, mas só se ali houver fonte. O ESP32 sai do reset na ROM, sem fonte; o
  STM32, no `Reset_Handler`. O menu pergunta ao GDB se há fonte no ponto de partida e escolhe `stopAtEntry` conforme;
- cada pedido de telemetria levava o quadro que o pedido anterior mandou tirar. Com a simulação pausada não há próximo, e o pino
  ficava como antes da linha executada. Pausada, a resposta é o quadro do próprio instante. Vale para o botão Pausar também;
- ao parar numa linha, as tensões do último passo saem antes de a pausa ser confirmada.

## O que falta

- **SPI entre dois MCUs**, ou entre um MCU e um pino de entrada qualquer: vai borda a borda, ~9 µs por borda no Core (era ~20). Rajadas
  curtas não se notam; um fluxo contínuo a 5 MHz fica em 0,01x. A saída é o escravo do outro MCU receber bytes inteiros, como as
  telas.
- **SPI contínuo a 5 MHz com o programa girando no SR**: ~0,5x, limite do QEMU num núcleo (um byte a cada 1,5 µs). Estudado no documento 81;
  telas por DMA, `writeBytes()` do ESP32 e o acesso a periférico em geral ficaram mais rápidos no documento 82.
- **Duas placas na mesma simulação, as duas com a UART sem parar**: 0,48x. O Core tem um núcleo só para as bordas das duas.

## Medir de novo

```
make -C vnext_prototype/guest_stm32_selftest bench
node scripts/measure-mcu-board.mjs --boards stm32f405 --stm32-image bench-uart.elf
node scripts/measure-mcu-board.mjs --boards stm32f405,stm32f405 --stm32-image bench-i2c.elf
node scripts/measure-mcu-board.mjs --boards stm32f405 --stm32-image bench-spi.elf --cut PA5-PB10,PA7-PB15,PA8-PB10
```

`VERBOSE=1` com `LASECSIMUL_LOCKSTEP_TRACE=1` mostra quantas vezes e por quanto tempo cada lado esperou pelo outro. `--cut` tira fios do
circuito do teste: com todos, o SCK passa por outro pino do mesmo chip e pelo analisador, e o SPI vai borda a borda.

| Variável | Efeito |
|---|---|
| `LASECSIMUL_LOOP_SKIP=0` | executa todas as voltas das esperas |
| `LASECSIMUL_I2C_EARLY=0` / `=1` | nunca / sempre responde o I2C antes do relógio (sem ela: só com mais de um MCU) |
| `LASECSIMUL_LOCKSTEP_SPIN_US` | quanto esperar acordado antes de dormir (50; 0 desliga) |
| `LASECSIMUL_INDEPENDENT_PINS=0`, `LASECSIMUL_GROUND_REFERENCE=0` | a montagem do circuito de antes |
