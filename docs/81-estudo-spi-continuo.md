# 81. Estudo: SPI contínuo e telas (2026-12-16)

Estudo, sem mudança no simulador. A pergunta: o que seria preciso, inclusive mudanças drásticas, para o SPI contínuo rodar em tempo real
quando ninguém olha as bordas (o caso de uma tela). O documento 80 deixou a linha em 0,54x a 5 MHz.

Os ganhos marcados **medido** vêm de protótipos descartáveis, numa cópia do QEMU e do plugin das telas. Os marcados *estimado* são contas
em cima dos perfis.

## Conclusão

1. **O limite não é de 5 MHz.** O STM32 simulado entrega cerca de 1 milhão de bytes por segundo, seja qual for o relógio do SPI. A
   5 MHz a maioria dos jeitos de alimentar uma tela já cabe nisso, ou quase. A 21 e 42 MHz, que é onde as telas trabalham, ele fica em
   0,13x a 0,4x. Os 0,54x são do jeito mais caro de escrever o laço.
2. **O ESP32 está pior que o STM32, e é o que as turmas usam.** A mesma tela a 40 MHz fica em **0,10x** com `SPI.writeBytes()` e em
   **0,025x** com `SPI.transfer()`. Boa parte vem de um corte errado no nosso modelo, barato de corrigir.
3. **Não há um gargalo só.** São três paredes, uma atrás da outra: o QEMU atendendo cada acesso, o Core tratando cada byte como um
   objeto, e a própria tela, que refaz 24 mudanças de pino por byte. Derrubar uma mostra a seguinte.
4. **O caminho é tratar bloco como bloco, do QEMU até a tela.** Com DMA o protótipo foi de 777 para **134 ns por byte**: tela a 42 MHz acima
   do tempo real (1,35x, medido).

Recomendo as fases 1 e 2 abaixo. A 3 rende para todos os periféricos. A 4, a mais drástica, só se aparecer um programa real que
precise dela.

## A conta que importa: nanossegundos por byte

A velocidade em "x" engana: um mesmo custo dá 1,0x a 5 MHz e 0,2x a 42 MHz. O que se compara é o tempo do computador por byte.

| Relógio do SPI | Tempo disponível por byte | Quadro cheio de 240 x 320 em 16 bits, no chip |
|---|---|---|
| 5,25 MHz | 1.524 ns | 234 ms |
| 21 MHz | 381 ns | 59 ms |
| 42 MHz | 190 ns | 29 ms |

### STM32F405 com uma ILI9341, hoje

| Como o programa alimenta o SPI | a 5,25 MHz | a 42 MHz |
|---|---|---|
| DMA, processador dormindo (WFI) | 1.177 ns, 1,30x | 924 ns, 0,21x |
| Laço só de envio (`while (!TXE); DR = *p++`) | 1.336 ns, 1,14x | 1.015 ns, 0,19x |
| `HAL_SPI_Transmit()` | 1.504 ns, 1,01x | 782 ns, 0,24x |
| Byte a byte, esperando a resposta (`transfer()`) | 1.744 ns, 0,93x | 1.423 ns, 0,20x |
| DMA, com o programa esperando numa variável (`while (!pronto);`) | **2.335 ns, 0,65x** | 1.397 ns, 0,14x |
| Laço que testa TXE e RXNE na mesma volta | **3.020 ns, 0,51x** | 1.518 ns, 0,13x |

A última linha é a carga `bench-spi`, a dos 0,54x.

### ESP32 com a mesma tela, hoje

| Função do Arduino, a 40 MHz | No chip | Simulado | Um quadro cheio |
|---|---|---|---|
| `SPI.writeBytes()`, blocos de 64 | 214 ns | **2.108 ns, 0,10x** | 0,32 s em vez de 0,03 s |
| `SPI.transfer()` por byte | 418 ns | **16.833 ns, 0,025x** | 2,6 s em vez de 0,06 s |
| `SPI.writeBytes()` a 5 MHz | 1.614 ns | 2.213 ns, 0,73x | 0,34 s |

## Para onde vai o tempo

### Parede 1: o QEMU atende um acesso por vez

Contado com contadores no QEMU, por byte:

| Laço | Leituras de registrador | Escritas | Saltos de espera |
|---|---|---|---|
| TXE e RXNE na mesma volta, 5 MHz | 18,9 | 1 | 1,1 |
| Só envio, 42 MHz | 4,0 | 1 | 1,0 |
| `transfer()`, 42 MHz | 6,0 | 1 | 1,0 |

Cada leitura custa ~120 ns, cada escrita ~350 ns e cada salto ~100 ns. Nenhuma função domina: é o caminho inteiro, com a tabela de endereços,
a trava global do QEMU, a conta do tempo, o modelo do SPI, os avisos de interrupção e de DMA (mesmo desligados) e o detector de laços. A escrita custa mais
porque o registrador é escrito com 8 bits numa região menor que uma página, e cai no caminho genérico.

No laço pior, o detector reaprende o laço a cada byte: quatro voltas inteiras antes de saltar.

No DMA a CPU não acessa nada, mas cada byte ainda é um evento de temporizador no SPI e outro no DMA.

### Parede 2: o Core trata cada byte como um objeto

O adaptador transforma cada byte num registro de 40 bytes (instante, período, pinos, sequência). Ele atravessa a interface do adaptador, o Core
e a do plugin com duas travas e uma proteção contra falha **por byte**. Com o QEMU mandando em bloco, isso vira o limite: ~130 ns por byte.

No ESP32 há mais: cada transação de 64 bytes vira vários eventos do circuito. Metade do tempo do Core vai em resolver o circuito porque o
MOSI parado muda de nível no fim de cada uma, sem ninguém olhando.

### Parede 3: a tela refaz as bordas

`spi_clock_byte` (`devices/simulide-complex/src/lib.c`) recebe o byte pronto e repete dentro dela 24 mudanças de pino, para reaproveitar o
caminho elétrico: ~200 ns por byte. Entregar o byte direto ao controlador da tela custa ~3 ns.

### O defeito do ESP32

As funções de envio do Arduino gravam `miso_dlen = 0`, que é **1 bit** a receber, com 512 a enviar. `esp32_spi_next_chunk`
(`hw/ssi/esp32_spi.c`) corta a transação onde a recepção acaba: um pedaço de 1 bit, 63 de 8 bits fora de fase e um de 7 bits. O primeiro e o
último não são bytes inteiros e vão **borda a borda**. O resultado na tela está certo; o custo é ~16 bordas por transação.

O `SPI.transfer()` tem outro problema: o programa lê o byte recebido, e o QEMU para a cada transação para perguntar ao Core. Com o MISO
solto a resposta é sabida de antemão. O STM32 já aproveita isso (documento 80); o ESP32 ainda não.

## As propostas

### Fase 1: correções pequenas, risco baixo

| Mudança | Efeito (ns por byte) | |
|---|---|---|
| 1a. ESP32: cortar a transação nos bytes do MOSI, com uma máscara do que foi recebido | `writeBytes` 2.108 → **664** | medido, com um firmware que desliga a recepção |
| 1b. Telas: o byte direto ao controlador, quando não há bit pendente | 664 → **393** no ESP32 | medido |
| 1c. ESP32: com o MISO solto, não parar para ler | `transfer()` 16.833 → **8.241** | medido, do mesmo modo |

Ficam o ESP32 em 0,54x a 40 MHz com `writeBytes` (era 0,10x) e em tempo real até ~20 MHz.

### Fase 2: o bloco inteiro de ponta a ponta

| Mudança | Efeito (ns por byte) | |
|---|---|---|
| 2a. DMA do STM32 em bloco: o SPI recebe o trecho da RAM de uma vez, e só o fim (e a metade, se pedida) vira evento | 777 → **134** com 1b | medido; a parte do QEMU é ~31 |
| 2b. Interface de bloco: um registro por bloco (instante, período, pinos, ponteiro, tamanho), do adaptador à tela | 134 → *30 a 40* | estimado |
| 2c. ESP32: juntar transações que ninguém olha, como o STM32 já faz, e não mexer no nível do MOSI parado | `transfer()` 8.241 → *150 a 300*; `writeBytes` 393 → *~100* | estimado |

2b pede uma função nova e opcional na ABI de dispositivo e na do adaptador; quem não a tem continua no caminho de hoje. Com as três, telas a
40 MHz ficam em tempo real nos dois chips, com DMA no STM32 e com as funções do Arduino no ESP32.

### Fase 3: acesso a registrador barato, para qualquer periférico

Hoje cada leitura de flag paga a tabela de endereços e a trava global. Duas mudanças no motor do QEMU:

- **A instrução que sempre acessa o mesmo registrador chama o modelo direto**, sem repetir a busca do endereço.
- **A thread da CPU fica com a trava global** e só a solta quando o laço principal a pede, em vez de pegar e soltar a cada acesso.

Medido no SPI, as duas juntas: o laço de envio foi de 908 para **580 ns**, o `transfer()` de 1.427 para **843** e o HAL de 789 para **489**. Com o
detector lembrando dos laços já conhecidos, o laço dos 0,54x chega a **1,02x** (1.489 ns).

Vale por servir a UART, I2C, ADC, timers e GPIO, nos dois chips. Sozinha não leva uma tela a 42 MHz. O risco está na troca da regra da trava: é
o tipo de mudança que cria travamento raro.

### Fase 4: um interpretador para laços de periférico (a mais drástica)

Quem consulta a flag byte a byte, sem DMA, não tem bloco a entregar. A saída é executar o laço inteiro fora do tradutor: um interpretador
pequeno lê as instruções do próprio programa e fala direto com o modelo do SPI, até o laço acabar ou aparecer algo que ele não conhece.

O protótipo (~200 linhas, só Cortex-M e SPI1) manteve o tempo exato, com os mesmos 32,0, 48,0, 256,1 e 273,1 ciclos por byte:

| Laço, a 42 MHz | Hoje | Interpretador, medido | Com os avisos e o modelo enxugados, *estimado* |
|---|---|---|---|
| Só envio | 908 ns | 341 ns | *150 a 200* |
| `transfer()` | 1.427 ns | 508 ns | *200 a 300* |
| TXE e RXNE na mesma volta | 1.347 ns | 537 ns | *200 a 300* |

O que pesa contra:

- **é um segundo executor de instruções**, que precisa dar o mesmo resultado do primeiro em todos os casos, inclusive interrupção no meio,
  bloco IT e acesso que precisa esperar o Core. O protótipo **não rodou** o `HAL_SPI_Transmit()`: o programa deixou de avançar, e não
  procurei a causa;
- o ESP32 precisaria de outro, para Xtensa;
- a 42 MHz ainda fica no limite.

## O que não recomendo

- **Fazer o SPI andar sem gastar tempo simulado.** Seria o mais rápido, mas o programa veria a tela pronta antes da hora: animação, medidas com
  `micros()` e disputa com outras tarefas sairiam diferentes da placa.
- **Largar a contagem de instruções.** Não ataca a causa, que é o acesso ao periférico, e acaba com a sincronia exata com o circuito.
- **Pôr a tela dentro do QEMU.** Evita o transporte, mas duplica cada tela e tira do circuito os pinos D/C e CS. Com 2b o transporte já custa
  pouco.
- **Outro emulador no lugar do QEMU.** Recomeçaria os periféricos, a sincronia e os testes, e continuaria com um acesso por vez.

## Como garantir que não quebra

- Os ciclos por byte do programa iguais aos de hoje em cada laço da primeira tabela.
- A imagem final igual à do modo borda a borda (`LASECSIMUL_SPI_BYTE_MODE=bit`), nas telas que têm SPI.
- D/C e CS trocados no meio de uma rajada chegam com o byte certo: tudo o mais que vai ao Core sai depois do bloco.
- DMA: ler o contador no meio, cancelar, modo circular, interrupção de metade, e outro canal em paralelo.
- Com um analisador ou osciloscópio no fio, tudo volta a ir byte a byte no seu instante, como hoje.
- O aceite inteiro (`scripts/qemu.py test`) e as oito sessões simultâneas.

## Ressalvas

- As medidas variam até 15 % de uma rodada para outra. Cada protótipo é comparado com o "hoje" da mesma rodada; por isso o laço de envio a
  42 MHz aparece com 1.015 ns na primeira tabela e 908 ns nas fases 3 e 4. "Simulado" é o ritmo livre, sem o controle de tempo real, que de outro modo estica o
  processador e esconde o custo.
- Medi só a ILI9341, e só o ESP32 clássico. O ESP32-S3 tem outro SPI e um só campo de tamanho, então é provável que não sofra do corte errado.
- Não medi bibliotecas prontas (TFT_eSPI, Adafruit), nem o DMA do ESP32.
- Não entra aqui o desenho da tela no editor, que tem o seu próprio ritmo.
- O SPI entre dois MCUs é outro problema (documento 80).

## Onde estão os protótipos

Ramo `estudo-spi` do fonte de rascunho do QEMU (não exportado, não usar), ligados por `EST_BULK`, `EST_FAST` e `EST_AGAIN`; firmwares e scripts de
medição na pasta de rascunho `spi-estudo`. Nada disso está no projeto.
