# 82. SPI contínuo, DMA em bloco e acesso a periférico mais barato (2026-12-16)

Implementação das fases 1, 2 e 3 do estudo do documento 81, com um pedido a mais: que a fase 3 servisse a todos os periféricos (UART,
I2C, ADC, GPIO, PWM, USB, I2S, DMA), não só ao SPI.

## Resultado

Medido neste computador, no ritmo livre (`--rate 0`), com uma ILI9341 ligada; mediana de três rodadas alternadas. "ns por byte" é o tempo
do computador por byte que sai no SPI. Para o tempo real a 40 ou 42 MHz são precisos 190 a 214 ns por byte.

| Programa | Antes | Agora |
|---|---|---|
| ESP32, `SPI.writeBytes()` a 40 MHz | 2.108 ns (0,10x) | **124 ns (1,72x)** |
| ESP32, `SPI.writeBytes()` a 5 MHz | 2.213 ns (0,73x) | **183 ns (8,8x)** |
| ESP32, `SPI.transfer()` byte a byte a 40 MHz | 16.833 ns (0,025x) | **1.374 ns (0,30x)** |
| STM32, DMA a 42 MHz | 900 ns (0,21x) | **208 ns (0,92x)** |
| STM32, DMA a 21 MHz | 1.050 ns (0,36x) | **252 ns (1,5x)** |
| STM32, laço só de envio a 42 MHz | 979 ns | **696 ns** |
| STM32, `transfer()` a 42 MHz | 1.553 ns | **899 ns** |
| STM32, `HAL_SPI_Transmit()` a 42 MHz | 723 ns | **520 ns** |

Os outros periféricos, na velocidade máxima (quanto acima do tempo real cabe; é a folga para as oito estações):

| Carga | Antes | Agora |
|---|---|---|
| STM32, UART contínua | 1,02x | 1,15x |
| STM32, I2C contínuo | 1,83x | 2,33x |
| STM32, GPIO 10 kHz | 2,01x | 2,14x |
| STM32, PWM | 2,20x | 2,40x |
| STM32, ADC | 11,3x | 12,1x |
| ESP32, I2C com `Serial.printf()` mais rápido que a UART | 0,24x | **2,6x** |
| ESP32, UART, ADC, PWM, GPIO (já 10x a 30x) | — | iguais, dentro do ruído |

Os ciclos por byte de cada programa são os mesmos de antes: o tempo que o programa vê não mudou.

## O que mudou

### Telas (fase 1b)

`spi_clock_byte` (`devices/simulide-complex/src/lib.c`) refazia 24 mudanças de pino por byte. Agora entrega o byte ao controlador da tela,
com o mesmo efeito, inclusive um byte que chegou pela metade pelo fio. A ABI de dispositivo 4.6 ganhou `spi_write_block`: o Core junta os
bytes seguidos de um par de pinos e os entrega de uma vez, quando nenhum escravo responde no MISO. `spi_byte_equivalence_test` compara os
três caminhos (bordas, byte a byte, blocos) na ST7735, na PCD8544 e na MAX7219.

### ESP32 (fases 1a, 1c e 2c, `hw/ssi/esp32_spi.c`)

- **Corte pelos bytes do MOSI.** O Arduino envia com `MISO_DLEN` 0 (um bit). O modelo cortava a transação ali, e dois pedaços de cada
  transação iam borda a borda. Agora os pedaços são os bytes do MOSI; do recebido fica só o que o chip recebe.
- **MISO parado.** O adaptador diz ao QEMU, nos bytes 102 e 103 do snapshot, quando nada de fora move o MISO de um SPI
  (`set_pin_steady`). A transação então preenche ela mesma o que recebe, e não espera o Core a cada byte.
- **Transações que ninguém olha.** Com o MISO parado, sem ninguém nas bordas de SCK e MOSI (ou só telas) e sem CS de hardware num pino, os
  pedaços de várias transações vão ao Core juntos, como no STM32. A transação termina no instante dela, sem temporizador: o próximo
  acesso a um registrador a vê terminada. Tudo o mais que vai ao Core passa antes (`vnext_b_before_publish`), então o D/C escrito depois de
  uma transação chega depois dos bytes dela.

### STM32: DMA em bloco (fase 2a, `hw/dma/stm32f4_dma.c`)

Um periférico cujos pedidos de DMA vêm só do próprio relógio diz ao DMA, de uma vez, os instantes dos próximos (`Stm32f4DmaPacer`). O DMA
entrega cada dado no instante do seu pedido, mas em lotes, sem um evento por byte. O SPI de transmissão é o primeiro; a interface serve
igual à USART ou ao I2S. Qualquer outra coisa que chegue ao SPI ou ao DMA (um acesso do programa, um evento do Core, uma publicação)
entrega antes o que já passou da hora e, se mudar algo, encerra o lote. As interrupções de meia transferência e de fim caem no instante
delas.

### Acesso a periférico (fase 3, `accel/tcg/cputlb.c`, `system/cpus.c`, `accel/tcg/loop-trace.c`)

Vale para todo periférico dos dois chips:

- acessos de 8 e 16 bits pelo atalho que só os de 32 tinham (o HAL escreve o DR do SPI byte a byte);
- da TLB direto ao periférico, sem a busca genérica, e a parte de uma página dividida entre periféricos lembrada no próprio item da TLB;
- o relógio virtual lido uma vez por acesso (nenhuma instrução roda durante ele);
- a thread da CPU mantém a trava global do QEMU entre acessos, até o fim da fatia ou até outra thread pedir;
- os modelos do SPI, da USART e do I2C do STM32 e o SPI do ESP32 só avisam o controlador de interrupções e o DMA quando a linha muda
  (`qemu_set_irq_changed`);
- **uma espera que escreve na memória e devolve o mesmo valor** (uma trava, um quadro de pilha) passa a ser pulada como as outras. Era o
  caso de um `Serial.printf()` mais rápido que a UART no ESP32: a espera pelo FIFO lia o estado da UART 6,8 milhões de vezes por segundo.

## Como garantir que não quebrou

O aceite inteiro (`scripts/qemu.py test`) passou com os executáveis compilados dos patches, e eles foram promovidos: xtensa
`e6e8021b…`, arm `fdd11e67…` (`qemu.py rollback` volta ao conjunto anterior). Nele: os modelos do QEMU (82 de 82 no STM32, 74 de 74 no
ESP32), o transporte cinco vezes, a partida e o reinício pelo Core, a bateria de firmwares do ESP32 (30 de 30), os atalhos dos laços no
ESP32 e no S3, as placas de cada chip, o STM32 pelo HAL, o depurador do STM32 e as sessões com várias placas.

O reinício pegou um defeito da trava mantida: um periférico que solta e retoma a trava durante um acesso deixava a CPU com ela do jeito
comum no fim da fatia, e uma verificação derrubava o QEMU. Corrigido antes da promoção (`system/cpus.c`).

Além do aceite:

- `test-loop-skip.mjs`, com e sem os atalhos, em onze firmwares: mesmas escritas, na mesma ordem, desvio 0 ppm;
- `spi_byte_equivalence_test` e o teste de imagem da PCD8544 (`mcu_spi_byte`): mesmo quadro borda a borda e por bytes.

`test-loop-skip.mjs` passou a ver cada pedaço de um lote como uma escrita (`LASECSIMUL_EVENT_LOG`). Nos lotes do SPI compara os bytes, na
ordem; o cabeçalho de cada um (quantos vêm e quando o último acaba) é tempo, e o tempo de cada escrita já é comparado à parte.

## Desligar para comparar

| Variável | Efeito |
|---|---|
| `LASECSIMUL_BQL_KEEP=0` | a CPU toma e solta a trava a cada acesso, como antes |
| `LASECSIMUL_IO_FAST=0` | o acesso passa pela busca genérica da TLB |
| `LASECSIMUL_SPI_BYTE_MODE=bit` | todo SPI borda a borda |
| `LASECSIMUL_LOOP_SKIP=0` | executa todas as voltas das esperas |

Uma rodada só varia até 20 %: compare com várias, alternadas.

## O que ficou

- **SPI byte a byte esperando a resposta** (`SPI.transfer()` no ESP32, laços de flag no STM32): 0,2x a 0,3x a 40 MHz. O limite é o QEMU
  executando o laço do programa; é o caso da fase 4 do estudo (um interpretador para esses laços). A fase 4 mediu antes e baixou o custo
  de cada acesso em vez disso: documento 83.
- **DMA do STM32 a 42 MHz**: 0,92x. O limite passou a ser o Core, que ainda trata cada byte como um registro (a fase 2b do estudo).
- **SPI até o pino de outro MCU**: borda a borda, 0,014x (documento 80).
- Não tentado: o DMA do ESP32, a USART e o I2S do STM32 pelo mesmo `Stm32f4DmaPacer`.
