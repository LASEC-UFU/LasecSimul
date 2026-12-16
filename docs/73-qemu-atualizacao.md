# A base do QEMU: 9.2.2, como foi escolhida e como trocar

Data: 13/12/2026. Escrito para quem vai compilar, atualizar ou voltar atrás o QEMU do LasecSimul.

**Base atual:** Espressif `esp-develop-9.2.2-20261109`, commit `7411393a2f61e6f0b05af00276d30780769e0839`, mais 13 conjuntos de patches.
Do mesmo fonte saem dois executáveis: `qemu-system-xtensa` (ESP32 e ESP32-S3) e `qemu-system-arm` (STM32F405, desde 15/12/2026, docs/79).
**Base anterior:** Espressif 8.1.3 (`esp-develop-8.1.3-20231206`), pelo fork `josuemoraisgh/qemu_lasecSimul` no commit `7f92a55` e os patches 0031 a 0039.

Tudo o que define a base está em [`devices/qemu-esp32/qemu.json`](../devices/qemu-esp32/qemu.json). Nada depende de pasta particular nem de mudança fora do
repositório: o fonte vem do repositório oficial da Espressif e os patches, daqui.

## Comandos

```powershell
python scripts/qemu.py status                 # confere patches, ROMs e o executável com os hashes registrados
npm run build:qemu:windows                    # baixa, aplica os patches e compila em build/qemu/windows/dist
bash scripts/build-qemu-linux.sh <pasta>      # o mesmo no Linux
python scripts/qemu.py test build/qemu/windows/dist/qemu-system-xtensa.exe      # os testes de aceite
python scripts/qemu.py models build/qemu/windows/dist/qemu-system-xtensa.exe    # só os testes dos modelos, em 5 s (docs/76)
python scripts/qemu.py compare build/qemu/windows/dist/qemu-system-xtensa.exe -- <projeto.lsproj>=<merged.bin>
python scripts/qemu.py promote build/qemu/windows/dist    # troca o executável versionado, se os testes passaram
python scripts/qemu.py rollback               # volta ao conjunto anterior inteiro
```

`promote` recusa um executável sem o `ACCEPTANCE.json` dos testes, ou com um que seja de outro executável ou de outro fonte. `rollback` devolve
executável, definição, patches, ROMs e hashes de certificação juntos, do commit registrado em `previous`.

A base 8.1.3 não tem o ESP32-S3. Depois de um `rollback`, o empacotamento recusa o adaptador do S3 até que ele saia de
`mcu-adapters/library.json`; o resto (o clássico) volta como era. Os dois passos foram provados num clone descartável: `promote` trocou
`6f3a4c92…` por `0313ffa2…` e registrou o commit anterior; `rollback` devolveu `6f3a4c92…` e tirou o conjunto 9.2.2.

## Passar para outra versão da Espressif

1. `python scripts/qemu.py try esp-develop-<versão> build/qemu/candidato`. Ele aplica os conjuntos em três vias sobre a versão nova e diz, por
   conjunto, o que entrou, o que tem conflito e quais testes protegem aquele trecho. A definição não muda.
2. Resolva os conflitos na pasta. Para cada trecho, veja no cabeçalho do patch o problema que ele resolve e quando ele deve sair.
   Se o upstream já resolve, fique com o upstream e rode o teste que protege.
3. `python scripts/qemu.py export build/qemu/candidato --tag esp-develop-<versão>`. Refaz os patches, os hashes e a árvore final.
4. Compile, `test`, `compare` e, só então, `promote` e o commit.

O executável antigo continua valendo até o `promote`.

### Compilação

- **Dois alvos, duas pastas.** O `qemu-system-xtensa` compila em `out/` com as opções de `build`; o `qemu-system-arm` em `out-arm/`, com as de
  `build.extra` (`--without-default-devices --with-devices-arm=lasecsimul`: só entra o que `configs/devices/arm-softmmu/lasecsimul.mak` pede).
  Numa pasta só, sem os dispositivos padrão, o ESP perderia o que vem por eles. `qemu.py configure-args <plataforma> --build arm` dá as opções
  do segundo; `models`, `test`, `promote` e `rollback` tratam os dois executáveis juntos, e o `QEMU_RUNTIME.json` certifica o segundo em
  `extra_executables_sha256`. Um chip diz qual executável usa em `chips[].executable` (sem ele, o do xtensa).

- **Opções de segurança do 9.2.** Ele liga `-fzero-call-used-regs` e `-ftrivial-auto-var-init=zero`, que custam de 3 a 5 % da velocidade. Aqui ficam
  desligadas: o emulador só roda o firmware do próprio usuário. O `qemu.py` só passa as opções que o compilador conhece: o gcc 11 do
  Ubuntu 22.04 não tem `-ftrivial-auto-var-init`, e o QEMU nem a liga.
- **`--prefix=C:/qemu` no Windows.** O configure do 9.2 recusa o padrão `/qemu` com Python 3.13 ou mais novo.
- **libslirp dinâmica.** O `meson.build` do 9.2 pede a estática, que o MSYS2 não liga neste caso.
- Use no máximo 6 processos (`-j 6`): sem limite, a compilação trava máquinas com muitos núcleos.
- Fonte diferente recompila do zero. O meson do MSYS2 não consegue se configurar de novo sozinho.

### Mudanças internas do QEMU que os patches precisam acompanhar

Entre o 8.1 e o 9.2, estas não davam erro de compilação:

- **`tlb_flush()` de outra CPU.** Antes ia sozinho para a thread dela; agora apaga a tabela na hora, na thread de quem chamou. Com uma thread por
  CPU o QEMU caía às vezes. Quem chama usa `async_run_on_cpu()`. Pego pelo `vnext_b_attachment`, uma vez a cada duas ou três rodadas: por isso o
  aceite roda esse teste cinco vezes.
- **Interrupção entre CPUs com `-icount`.** A CPU em execução não cede a vez à que ela acordou (o mesmo no 8.1). Ver `acorda_nucleo`.

## Por que migrar

Havia três caminhos: ficar no 8.1.3 e trazer só o S3 do upstream, migrar para o 9.2.2 cru, ou migrar levando as nossas melhorias. O terceiro foi o
escolhido, por medida:

| | 8.1.3 com as nossas melhorias | 9.2.2 com as nossas melhorias |
| --- | --- | --- |
| ESP32 clássico, bateria de 28 firmwares | 28/28 | 28/28 |
| Sequência de escritas nos pinos, 4 aulas comparadas evento a evento | referência | a mesma, diferença de até 22 µs |
| Velocidade em 12 aulas | 1,00 | 1,56 (ver Velocidade) |
| ESP32-S3 | máquina só de boot, com duas CPUs incompletas | CPU, cache, GDMA, SYSTIMER e flash do S3 prontos |
| Próximos chips (C3, C6, H2, P4) | C3 parcial | modelos prontos no upstream |
| Correções da Espressif | paradas em 12/2023 | até 11/2026 |

O 9.2.2 cru não serve: não tem ligação com o circuito, nem sono, Wi-Fi ou depurador em passo com ele.

## Velocidade

Velocidade máxima (`--rate=0`) de 12 projetos de aula no servidor (Ryzen 9 5950X), com os dois conjuntos completos alternados (QEMU, Core e
adaptador de cada versão), mediana de 3 rodadas, com o executável da receita oficial (`0313ffa2…`). 1,00 é o tempo real. Entre parênteses, o segundo mais lento.

| Projeto | v0.0.127 | Agora | Ganho |
| --- | --- | --- | --- |
| II1P04 display OLED (I2C) | 4,30 (4,32) | 9,69 (9,70) | 2,25× |
| II1P06 displays, SPI por hardware | 1,89 (1,36) | 1,95 (1,40) | 1,03× |
| II1P06 displays, SPI por software | 1,41 (1,07) | 6,25 (6,45) | 4,43× |
| II1P07 RMS | 1,08 (1,07) | 2,17 (2,03) | 2,01× |
| II1P08 DSP, filtro anti-aliasing | 2,25 (2,08) | 2,71 (2,59) | 1,20× |
| II1P08 DSP, main1 | 4,01 (3,86) | 5,96 (5,52) | 1,49× |
| II1P12 calibração, pisca-LED | 5,47 (5,28) | 6,71 (6,79) | 1,23× |
| II1P12 calibração | 5,49 (5,33) | 6,83 (6,87) | 1,24× |
| II1P14 prova 2 | 10,6 (10,5) | 11,1 (11,3) | 1,05× |
| II1T14 FreeRTOS | 25,8 (25,9) | 28,2 (27,1) | 1,09× |
| primeiro projeto | 4,39 (3,98) | 9,67 (9,84) | 2,20× |
| II1P01 pisca-LED | 16,5 (15,9) | 23,5 (23,3) | 1,43× |
| **Média geométrica** | | | **1,56×** |

Onde o ganho foi pequeno (SPI por hardware, prova 2, anti-aliasing), quem limita agora é a solução do circuito, não o QEMU: o Core usa de 70 a 95 % de um
processador.

De onde veio o ganho, todo no QEMU (conjuntos 02, 03 e 06):

- **O detector de laços volta a trabalhar na hora certa.** Antes ele procurava o laço no começo de cada fatia de 0,5 ms e, quando outra coisa rodava
  ali, desistia por várias fatias. Agora o bloco que é a cabeça de um laço conhecido chama o detector quando o programa passa por ele, e uma
  espera é saltada logo depois de qualquer interrupção.
- **Cabeça boa, uma por laço.** No mesmo laço há lugares em que a hora está em uso e o salto falha. A cabeça recusada várias vezes é trocada.
- **Evento periódico esperado.** Se o programa age a cada 1 ms, o detector vai direto ao instante previsto, no lugar de procurar por bisseção.
- **UART sob demanda.** O transmissor só acorda a CPU quando uma interrupção pode mudar. A 921600 baud eram 80 mil paradas a cada 5 s.
- **O Core é avisado quando o relógio salta**, e trabalha enquanto o programa ainda chega à leitura do ADC ou à escrita no pino.
- **No Windows, o socket da rede não é consultado a cada volta do laço principal** (`util/aio-win32.c`, conjunto 03). O QEMU
  perguntava ao `select()` pelos sockets do contexto de E/S em toda volta, segurando o BQL. Com a rede do LasecSimul (o netdev
  liga ao gateway) isso custava 7 a 14 % numa aula com Wi-Fi (II1P07, 2,08× contra 2,23× na rede interna do QEMU). Os sockets
  avisam pelo evento do próprio contexto, então o `select()` agora só roda depois desse evento, de um socket novo, ou enquanto
  o anterior achou um pronto: a II1P07 vai a 2,30× pelo gateway.

O que o detector salta não pode mudar o que o programa faz. `node scripts/test-loop-skip.mjs <projeto>=<merged.bin>` roda o projeto com e sem os
atalhos e compara cada escrita de registrador, com o instante (`LASECSIMUL_EVENT_LOG` no QEMU). O boot sai idêntico ao nanossegundo, e um projeto
FreeRTOS inteiro também. Num laço que lê a hora as voltas não têm todas o mesmo tamanho, e depois de um salto o programa pode sair da espera até uma
volta antes ou depois: alguns microssegundos, que não se acumulam. A exceção é um laço que mede cada intervalo a partir do anterior (SPI por
software a 50 µs): desvia cerca de 0,01 %. Esperas de menos de 30 µs nesses laços são executadas.

## O que precisava ser preservado

| Função | Onde está agora | Teste que prova | No upstream 9.2.2 | Decisão |
| --- | --- | --- | --- | --- |
| Handshake, filas, contrapressão, pausa e fim | patch 01 | `vnext_b_attachment`, `mcu_controller_real_qemu`, `mcu_restart_stress` | não existe | portado |
| Passo travado com o Core | 01 e 02 | bateria inteira | não existe | portado |
| Um relógio por CPU | 02 | `mcu_dual_core_timing` | um só para todas | portado |
| `CCOUNT` na troca de clock | 04 | `mcu_cpu_freq`, `troca_de_clock` | resolvido | do upstream |
| Laços de espera saltados | 03 | `pwm_1kHz_25`, `scripts/test-loop-skip.mjs` | não existe | refeito (ver Velocidade) |
| Interrupções, reset, RUNSTALL, watchdogs | 04 e 05 | `mcu_soc_reset`, `tests/unit/test-esp32-*` | parcial | portado |
| Cache e flash com as duas CPUs | 05 | `tests/unit/test-esp32-dport-cache-race-stall`, bateria | parcial; o comando da flash foi refeito | portado; a flash do upstream |
| PSRAM vista pelas duas CPUs | — | — | corrigido | do upstream |
| GPIO, IO_MUX e matriz | 06 | `test-mcu-board` | tem o dele, sem circuito | o nosso, com outro nome; o dele fica intacto |
| UART, SPI, I2C (mestre e escravo) | 06 | `mcu_uart_*`, `mcu_spi_*`, `mcu_i2c_slave` | só o lado do firmware | portado |
| PWM, RMT, PCNT, MCPWM, TWAI | 06 | `mcu_ledc_fade`, `mcu_rmt*`, `mcu_pcnt`, `mcu_mcpwm`, `mcu_twai*` | LEDC, RMT e TWAI sem pinos | portado |
| ADC, DAC, toque, I2S | 06 (ESP32) e 08 (S3) | `mcu_adc`, `mcu_dac*`, `mcu_touch`, `mcu_i2s*`; `toque`, `i2s`, `adc_continuo` | parcial | portado |
| USB Serial/JTAG e USB OTG do S3 | 06 e 08 | `usb_cdc` das placas `esp32s3` e `esp32s3_otg` | só um modelo vazio do JTAG | novo |
| PSRAM do S3 | 08 | `psram` | só quando pedida na linha de comando | a placa tem 8 MB octal |
| Sono leve e profundo | 05 | `mcu_deep_sleep`, `mcu_light_sleep*` | não existe | portado |
| Wi-Fi (ESP32 e S3), rede do LasecSimul e mDNS | 07 | `mcu_firmware_openeth_network`, nos dois chips; downloads grandes pelo gateway (a recepção retoma quando a lista de descritores acaba, nos dois chips: ver [17](17-modos-de-rede-esp32.md)) | não existe | portado |
| Depurador | 01 e 04 | `mcu_debugger`, `run-gdb-debug-e2e.cjs` | só o GDB comum | portado |
| Várias placas, sem sobras de processo | 01 | `mcu_multiple_controllers`, duas placas no autoteste | não existe | portado |
| Pacotes Windows e Linux | `qemu.json` | `test-bundled-qemu-vnext.js` | não se aplica | refeito |

## Destino de cada mudança local

Os patches 0001 a 0039 da base 8.1.3 ficam em `devices/qemu-esp32/patches/` como histórico. O conteúdo deles está nos conjuntos de
`patches/9.2.2`, cada um com problema, motivo, dependências, teste e quando deve sair:

| Classificação | O quê |
| --- | --- |
| Portado | transporte, tempo, velocidade, SoC do ESP32, periféricos nos pinos, Wi-Fi |
| Complementa o upstream | `CCOUNT`/RUNSTALL do Xtensa, flash, eFuse de fábrica |
| Trocado pelo upstream, com teste | acerto do `CCOUNT` na troca de clock, comando USR da flash, PSRAM das duas CPUs |
| Só do LasecSimul | tudo o que liga pino ao circuito |
| Diagnóstico | variáveis `LASECSIMUL_*_TRACE`, desligadas por padrão |
| Descartado | a pasta de compilação do Windows que o fork versionava |
| Candidato ao upstream | o GDMA podia entregar a um periférico o canal de outro; a interrupção do RTC_CNTL do S3 não estava ligada; o SYSTIMER perde parte de um tick a cada leitura (o tempo atrasa até 10 % num laço com `micros()`); `PLL_FREQ_SEL` do S3 com os valores trocados |

## Defeitos do ESP32 clássico corrigidos nesta migração

Cada um foi reproduzido na v0.0.127 ou na base anterior antes da correção.

| Sintoma | Causa | Onde | Verificação |
| --- | --- | --- | --- |
| `INPUT_PULLUP` sem efeito nos GPIOs que também são de RTC (2, 4, 12 a 15, 25 a 27, 32, 33) | nesses pinos o chip só obedece ao pull do RTC_IO, e o adaptador lia o do IO_MUX | adaptador | `pulls`, `botao` |
| `pulseIn()` com até 25 % de erro nos primeiros pulsos | a espera por um pino era saltada em passos de um quarto do tempo já esperado; agora vai exatamente até a próxima borda possível | QEMU | `pwm_1kHz_25` |
| SPI com DMA terminava antes de chegarem os últimos bytes do MISO | a espera do QEMU desistia durante a própria espera; o Core confirmava um pedido com a entrega de antes dele; o fio escorregava a cada pedaço | QEMU e Core | `spi_dma_*` |
| Resposta da UART até 5 ms depois | entre dois bytes o programa corria livre até o próximo encontro com o Core | adaptador | `uart1_*` |
| Último evento preso com a fila cheia | corrida entre "a fila encheu" e "o QEMU esvaziou" | Core | `spi_dma_*`, `mcu_i2s*` |
| SCK e MOSI soltos até a primeira transação | o adaptador só os ligava no primeiro byte | adaptador | `mcu_spi_modes` |
| CS1 e CS2 do SPI não saíam no pino; polaridade do CS lida do bit errado | tabela e bit trocados | adaptador | `esp32_adapter` |
| HSPI pelos pinos diretos não funcionava | função 0 do IO_MUX no lugar da 1 | adaptador | `esp32_adapter` |
| `analogReadMilliVolts()` sempre 0 no Arduino 3 | eFuse sem a tensão de referência | QEMU | `adc` com Arduino 3 |
| UART sem receber até 5 ms depois do último byte, no Arduino 3 a 115200 | o tempo de espera da FIFO tem outra unidade com REF_TICK | QEMU | `uart1_115200` com Arduino 3 |
| Nível constante trocado na entrada do I2S | códigos 0x30 e 0x38 da matriz invertidos | QEMU | `mcu_i2s` |
| Tarefa chamada pelo outro núcleo rodava até 0,65 ms depois, se quem chamou continuava ocupado | o núcleo em execução só cedia a vez no fim da fatia dele | QEMU | `acorda_nucleo` |
| Duas CPUs escreviam o mesmo registrador fora de ordem depois de uma acordar a outra | a que acordou parava no meio da interrupção e a outra andava 10 µs sozinha; agora andam a passos de 1 µs logo depois | QEMU | `usb_cdc` com `esp32s3_otg`, 24 rodadas |
| O botão (ou a serial) parava de responder até o programa reiniciar, depois de alguns milhares de eventos | o atalho dos laços guarda e repõe os registradores da CPU; uma interrupção marcada nesse meio-tempo pela thread que fala com o Core era apagada, com a fonte ainda pedindo. Agora ela nunca é reposta, e é reavaliada. Vinha da v0.0.127 | QEMU | `botao depois de 300 cliques`; 2500 cliques: travava em 5 de 10 rodadas, agora em 0 de 22 |
| Timer de hardware periódico atrasava de 0,6 a 0,8 µs por período: 1,6 % a 20 kHz | a recarga contava do instante em que o retorno rodava, e cada escrita na configuração (uma por interrupção) descartava a fração do tick | QEMU, nos dois chips | `timer`: da primeira à última interrupção, sem desvio |
| `scanNetworks()` vinha vazio, e o `WiFiMulti` nunca conectava | o enlace só respondia à busca dirigida do `WiFi.begin()`. Agora a busca geral lista a rede do simulador (ou as de `lasecsimul.network.wifiNetworks`) e as que o firmware pediu, cada uma com o seu BSSID, no seu canal | QEMU, nos dois chips | `tests/unit/test-esp32-wifi-link`, `mcu_firmware_openeth_network` (`SCAN`) |
| `gpio_hold_en()` não segurava o pino, acordado nem no sono profundo | os registradores de retenção não chegavam ao Core, e o Core repassava o reset do digital sem dizer se era a entrada num sono profundo | QEMU, Core e adaptador, nos dois chips | `retencao`, `retencao_sono`, com as provas negativas (sem o repasse; sem `gpio_deep_sleep_hold_en`) |
| O mestre I2C não esperava um escravo que segura o SCL (clock stretching) e lia o bit no instante em que soltava o SCL | o bit é lido com o SCL alto de fato, e um SCL seguro é esperado, sem evento a mais | adaptador | `mcu_i2c_slave esp32s3` (o escravo do S3 segura o SCL) |
| Pino de toque solto media uma capacitância enorme | a sonda lia a tensão antes de o circuito responder | adaptador | `toque`, `mcu_adapter_components` |
| Um laço que lê um registrador e conta as voltas na memória, ou compara a hora, podia ser encurtado | o atalho de espera só comparava os registradores da CPU; agora observa uma volta inteira antes de saltar | QEMU | `test-loop-skip.mjs` |
