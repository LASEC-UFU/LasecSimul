# 83. Fase 4: o acesso a periférico mais barato, nos dois chips (2026-12-17)

Continuação dos documentos 81 e 82. A fase 4 do estudo era um interpretador para os laços que falam com um periférico byte a byte
(`SPI.transfer()`, laços de flag). Antes de escrevê-lo medi para onde vai o tempo nesses laços. A conclusão mudou o plano: o
interpretador não compensa. No lugar dele, quatro mudanças baratas no caminho de cada acesso, que valem para qualquer periférico.

## Por que não o interpretador

No ESP32, cada byte de `SPI.transfer()` faz uns dez acessos a registrador do SPI. O código do programa entre eles é só 17 % do tempo do
QEMU; o resto é o caminho de cada acesso:

| Onde vai o tempo, ESP32 `SPI.transfer()` a 40 MHz | Parte |
|---|---|
| O modelo do SPI (início da transação, leituras, fim dos lotes) | 35 % |
| O detector de laços | 17 % |
| O relógio virtual | 14 % |
| O caminho do acesso (fim de bloco, tabela, trava) | 15 % |
| O código do programa | 17 % |

Um interpretador troca o código traduzido, que é rápido, por um mais lento, e não toca nos outros 80 %. No STM32 a conta é parecida.
Medido com um firmware que só lê o contador de um timer: uma leitura custa 135 ns, dos quais uns 45 ns são o caminho comum e 90 ns o
modelo do timer.

## O que mudou (QEMU, patches 01, 02, 03, 05, 06, 08 e 12)

### A trava global continua com a CPU depois de uma exceção (`accel/tcg/cpu-exec.c`, `system/cpus.c`)

A fase 3 deixou a thread da CPU com a trava global entre um acesso e outro. Mas toda saída por `longjmp` (é assim que o QEMU trata uma
exceção) e todo tratamento de interrupção a soltavam. O Xtensa gera exceção de janela de registradores a quase toda chamada funda, então
no ESP32 a trava voltava a ser pega a cada acesso. Agora o tratamento de exceção e de interrupção usa as mesmas regras do acesso: a trava
mantida continua mantida (`bql_longjmp_cleanup`).

### A thread principal não acorda mais a cada milissegundo (`system/runstate.c`)

No Windows, com o transporte vNext-B, a thread principal do QEMU girava num laço de 1 µs, que o Windows arredonda para 1 ms. Em cada
volta ela pegava a trava global e tirava a CPU do meio do bloco: no ESP32, 11 a 16 % do tempo da CPU ia em entregar a trava. Com o tempo
contado por instrução, os timers dos periféricos são disparados pela própria thread da CPU; a principal só tem os outros relógios, o
toque do Core e os eventos do Windows. Agora ela espera por eles como no Linux.

Isso também deixou o resultado mais determinístico. Os lotes de SPI que ninguém observa iam para o Core em instantes que dependiam
desses chutes. No teste com e sem os atalhos dos laços, as escritas de `SPI.transfer()` no mesmo nanossegundo foram de 360 em 723 mil
para 770 mil em 799 mil.

### Uma leitura repetida não chama o periférico de novo (`accel/tcg/cputlb.c`)

Vários periféricos já diziam até quando o valor lido vale (`memory_region_read_holds_until`); o detector de laços usava isso para pular
voltas. Agora o periférico também pode dizer que a mesma leitura, refeita antes desse instante, devolve o mesmo e não muda nada
(`memory_region_read_repeats`). A CPU então devolve o valor guardado, sem chamar o modelo, enquanto nada mudou: nenhum outro acesso a
periférico, nenhum timer, nenhuma troca da trava global, nenhuma mensagem do Core (`memory_region_device_epoch`). Só com o tempo contado
por instrução.

Marcam a leitura como repetível o estado do SPI do STM32, o comando do SPI do ESP32 e do S3, o estado e as interrupções da UART do
ESP32 e do S3, o estado do timer do STM32 e o eFuse. Ficaram de fora a USART e o I2C do STM32, cuja leitura pode puxar um byte recebido
ou faz parte de uma sequência, e a entrada de GPIO do ESP32, que sincroniza com o Core.

Numa espera por uma flag, metade das leituras passa a vir do cache:

| Laço | Leituras ao modelo, por byte | Do cache, por byte |
|---|---|---|
| STM32, só envio | 2 | 2 |
| STM32, `transfer()` | 4 | 2 |
| ESP32, `SPI.transfer()` | 6 | 2 |

### Menos conta no relógio virtual (`accel/tcg/icount-common.c`)

A cada acesso, o relógio global recalculava se cada vCPU estava na linha do tempo, chamando duas funções por vCPU. Uma vCPU que não
está parada nem dormindo está sempre nela: a resposta sai sem as chamadas.

## Resultado

Medido no mesmo dia, as duas versões do QEMU intercaladas, cinco a nove rodadas, mediana; no ritmo livre (`--rate 0`). "x" é quanto
tempo do chip passa por segundo de relógio: 1,00x é tempo real, acima disso sobra folga. Neste dia a máquina estava mais lenta e
ruidosa que no documento 82 (o mesmo QEMU da fase 3 deu 243 ns por byte no `writeBytes()`, contra 124 naquele dia): compare só dentro
desta tabela.

| Programa, com uma ILI9341 | Fase 3 | Fase 4 |
|---|---|---|
| ESP32, `SPI.writeBytes()` a 40 MHz | 243 ns (0,88x) | **190 ns (1,13x)** |
| ESP32, `SPI.transfer()` a 40 MHz | 1.708 ns (0,24x) | **1.486 ns (0,28x)** |
| STM32, `transfer()` a 42 MHz | 990 ns | 965 ns |
| STM32, `HAL_SPI_Transmit()` a 42 MHz | 544 ns | 546 ns |
| STM32, laço só de envio a 42 MHz | 729 ns | 754 ns |
| STM32, DMA a 42 MHz | 339 ns | 328 ns |

| Carga | Fase 3 | Fase 4 |
|---|---|---|
| ESP32, I2C contínuo | 3,95x | **4,56x** |
| ESP32, `Serial.printf()` em rajada | 9,28x | 9,35x |
| ESP32, ADC / LEDC / GPIO | 10,9x / 25,1x / 32,3x | 10,9x / 25,0x / 31,2x |
| STM32, UART contínua | 1,08x | 1,09x |
| STM32, I2C contínuo (QEMU fixo em núcleos) | 2,72x | **2,83x** |
| STM32, GPIO 10 kHz (QEMU fixo em núcleos) | 2,77x | **2,85x** |
| STM32, PWM / ADC | 2,28x / 11,5x | 2,24x / 11,2x |

O I2C e o GPIO do STM32 saíram 3 a 4 % abaixo na primeira comparação, com os processos soltos; com o QEMU fixo em dois núcleos físicos e
nove rodadas, ficaram 3 a 4 % acima. As diferenças menores que 5 % nas outras linhas estão dentro do ruído. Os executáveis promovidos:
xtensa `7a8ab2f7…`, arm `2fc5b208…` (`qemu.py rollback` volta aos da fase 3).

## Como garantir que não quebrou

O aceite inteiro (`scripts/qemu.py test`) passou com os executáveis compilados dos patches. Nele: os modelos do QEMU, o transporte
cinco vezes, a partida e o reinício pelo Core (0 falhas em 25), a bateria do ESP32, os atalhos dos laços no ESP32 e no S3, as placas de
cada chip, o STM32 pelo HAL, o depurador do STM32 e as sessões com várias placas.

A primeira rodada do aceite pegou um defeito antigo que o cache tornou visível. A leitura de qualquer registrador da UART do S3 lia
antes o estado da UART do ESP32 para montar os campos próprios do S3, e o prazo dessa leitura interna ia junto para o registrador lido.
Uma leitura da fila de recepção, que tira um byte, parecia repetível, e o cache devolvia o mesmo byte. Antes do cache, o mesmo prazo
errado chegava ao detector de laços. Corrigido em `hw/char/esp32s3_uart.c`. A mesma rodada pegou mensagens do Core consumidas no meio da
fatia sem invalidar o cache (`vnext_consume_c2a`); corrigido também.

Além do aceite:

- os ciclos por byte que os firmwares do STM32 medem não mudaram (32,0; 48,0; 256,1);
- `test-loop-skip.mjs` em seis firmwares do ESP32, com os de SPI do estudo: mesmas escritas, na mesma ordem, desvio 0 ppm.

## Desligar para comparar

| Variável | Efeito |
|---|---|
| `LASECSIMUL_READ_AGAIN=0` | toda leitura chama o periférico |
| `LASECSIMUL_MAIN_LOOP_SPIN=1` | a thread principal volta ao giro de 1 µs (no Windows) |
| `LASECSIMUL_BQL_KEEP=0` | a CPU toma e solta a trava a cada acesso |

## O que tentei e desfiz

- **Pular a espera já na segunda leitura.** Na primeira leitura de uma espera, o registrador que recebe o valor lido e as flags ainda
  guardam o que o código anterior deixou; o estado só se repete da segunda leitura em diante, e por isso o detector precisa da
  terceira. Pular antes exige saber quais registradores o laço lê antes de escrever, isto é, decodificar as instruções do laço em cada
  arquitetura.

## O que ficou

- **O lugar onde o Windows põe a thread da CPU pesa mais que a fase 4.** Fixar só o QEMU em dois núcleos físicos levou o I2C e o GPIO
  do STM32 de ~2,1x para ~2,8x (uns 25 %). A mesma rodada, solta, varia até 30 %: ganhos pequenos só aparecem com muitas rodadas.
  Fixar o Core em dois núcleos fez linhas da serial faltarem na janela de medida.
- **Escrever num registrador de timer do STM32** custa 1 a 1,7 µs: o modelo manda a forma de onda ao Core a cada escrita, mesmo com o
  canal sem saída, e a CPU espera o Core. Só pesa para quem reescreve o timer dezenas de milhares de vezes por segundo.
- **Ler o contador de um timer do STM32** custa uns 90 ns só no modelo.
- **O Core gira esperando o QEMU** (`artifactAnsweredSoon`) e, nos laços byte a byte do STM32, já passa de 70 % de uso: é o próximo
  limite (a fase 2b do estudo).
- **Laços byte a byte a 40 MHz** seguem abaixo do tempo real; o que sobra é o custo fixo de cada acesso no QEMU.
