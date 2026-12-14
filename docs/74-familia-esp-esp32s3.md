# Família ESP: o que é comum, o ESP32-S3 e como acrescentar outro chip

Data: 13/12/2026. Escrito para quem vai manter o LasecSimul ou acrescentar um ESP32-C3, C6, S2...

O ESP32 clássico e o ESP32-S3 usam o mesmo código. Um chip novo entra por **tabelas**: endereços, sinais da matriz de
pinos, bits de reset. Só vira código o registrador que tem outro desenho.

## Onde fica cada coisa

| Parte | Comum à família | Só do chip |
| --- | --- | --- |
| Adaptador do Core (pinos, seriais, barramentos no circuito) | `mcu-adapters/espressif-common/src/EspAdapter.cpp` | `mcu-adapters/espressif-<chip>/chip.hpp` |
| Verificação do firmware (chip errado, sem bootloader, tamanho) | `mcu-adapters/espressif-common/src/EspFirmware.hpp` | `kImageChipId` em `chip.hpp` |
| Manifesto, encapsulamento e placa | `scripts/generate-esp-board.mjs` | `mcu-adapters/espressif-<chip>/board.json` |
| QEMU: os periféricos ligados aos pinos, com clocks e resets | `hw/misc/esp_pads.c`, `esp_vnext.c` | `hw/xtensa/<chip>_pads.c` (tabelas) |
| QEMU: GPIO e matriz de pinos (mux) | `hw/gpio/esp32_gpio_matrix.c` | um `Esp32GpioLayout` |
| QEMU: IO_MUX | `hw/misc/esp32_iomux.c` | a função que acha o GPIO de um registrador |
| QEMU: UART, I2C, SPI, LEDC, RMT, PCNT, MCPWM, TWAI | os motores (`esp32_*.c`) | os chips depois do ESP32 usam os tradutores `esp_i2c_v2`, `esp_gpspi`, `esp_ledc_v2`, `esp_rmt_v2`, `TYPE_ESP_PCNT_V2`, `TYPE_ESP_TWAI_V2` |
| QEMU: curva do ADC | `hw/misc/esp_adc.c` | a tabela de coeficientes do ESP-IDF |
| QEMU: sono leve e profundo | `hw/misc/esp_rtc_sleep.c` | um `EspRtcSleepLayout` (S3, S2 e C3; o C6 usa outro controlador) |
| QEMU: Wi-Fi | `hw/misc/esp32_wifi.c` (MAC), `esp_radio.c` (blocos de RF), `hw/xtensa/esp_wifi_hook.c` (senha) | um `EspWifiMac` (registradores), um `EspRadio` e os perfis do driver em `esp32_wifi_link.c` |
| QEMU: toque | `hw/misc/esp_touch_v2.c` (S3 e S2) | as pastilhas em `chip.hpp`; o ESP32 tem o seu desenho |
| QEMU: I2S e ADC contínuo | `esp_i2s_v2.c`, `esp_saradc_dig.c`, sobre o fluxo do `hw/dma/esp_gdma.c` | endereços e sinais da matriz |
| QEMU: USB Serial/JTAG | `hw/char/esp_usb_serial_jtag.c` (S3, C3, C6) | endereço e interrupção |
| QEMU: USB OTG | `hw/usb/dwc2-device.c`, que serve a qualquer fabricante | um `Dwc2DeviceChip` |
| Teste da placa | `scripts/test-esp-board.mjs` e `vnext_prototype/guest_board_selftest` | a linha de pinos do chip, nos dois |
| Teste do adaptador sem QEMU | `core/test/core/mcu/EspFamilyAdapterTest.cpp` | uma linha em `kChips` |

Os arquivos do QEMU estão nos patches `06` e `08` de `devices/qemu-esp32/patches/9.2.2`.

### Como o mux de pinos funciona

1. O firmware escreve no IO_MUX e na matriz (`GPIO_FUNCn_OUT_SEL`, `GPIO_FUNCy_IN_SEL`). O QEMU guarda e avisa o Core.
2. O adaptador resolve, para cada pino, quem o dirige: a função direta do IO_MUX, um sinal da matriz ou o domínio do RTC.
   A conta é feita uma vez, quando o registrador muda (`padRouteRefresh`).
3. O sinal é um par (tipo, índice), como `UartTx 1` ou `Ledc 3`. A tabela `kMatrixOut` do chip diz que o número 15 da matriz do
   S3 é `UartTx 1`; no ESP32 esse número é 17. Daí para a frente o código é o mesmo.

## ESP32-S3: o que está suportado

Máquina do QEMU `esp32s3-simul`, placa **ESP32-S3-DevKitC-1**, duas CPUs LX7, firmware Arduino 2, Arduino 3 e ESP-IDF.

| Recurso | Situação | Verificado por |
| --- | --- | --- |
| Boot (ROM, bootloader, aplicação), flash de 2 a 16 MB, `esp_restart` | suportado | autoteste: `reinicio` |
| Clock de 80, 160 e 240 MHz, `micros()`, `esp_timer`, `CCOUNT` | suportado | `clock`, `troca_de_clock` |
| Duas CPUs, timers com interrupção | suportado | `dois_nucleos`, `timer` |
| GPIO, pull-up, pull-down, dreno aberto, interrupção | suportado, 45 pinos | `pulls`, `botao`, `led no circuito` |
| UART0, UART1 e UART2, em qualquer pino | suportado | `uart1_*`, `uart2` |
| PWM (LEDC) | suportado | `pwm_1kHz_25`, `pwm_vira_gpio` |
| ADC1 e ADC2, leitura única, em milivolts | suportado, com a curva e a calibração do chip | `adc` |
| SPI2 e SPI3, com GDMA e vários CS | suportado em 1 linha de dados (sem quad) | `spi_*` |
| I2C0 e I2C1, mestre e escravo | suportado; o escravo segura o SCL enquanto o `onRequest()` roda, como o chip | `i2c_*`; bateria: `mcu_i2c_slave esp32s3` |
| RMT (WS2812, infravermelho) | suportado, sem DMA | `rmt`, `rmt_longo` |
| PCNT, MCPWM, TWAI (CAN) | suportado | `pcnt`, `mcpwm`, `twai` |
| Sono leve e profundo: timer, ext0, ext1, GPIO e toque | suportado | `sono_leve`, `sono_profundo`, `acorda_toque` |
| Retenção de pino (`gpio_hold_en`, `rtc_gpio_hold_en`) | suportado nos dois chips; no sono profundo o pino digital só fica retido com `gpio_deep_sleep_hold_en()`, como no chip | `retencao`, `retencao_sono` |
| Wi-Fi estação, nas mesmas redes do ESP32 (docs/17): `WiFi.begin()`, `scanNetworks()`, `WiFiMulti`, HTTP, `.local` | suportado, com Arduino 2.0, 3.1 e 3.3 | bateria: `mcu_firmware_openeth_network esp32s3` |
| USB, modo "Hardware CDC and JTAG" | suportado: porta "USB (CDC)" do monitor serial | `usb_cdc` |
| USB, modo "USB-OTG (TinyUSB)": CDC, teclado e mouse | suportado; ver abaixo | `usb_cdc` da placa `esp32s3_otg` |
| PSRAM | 8 MB octal (a placa é a N8R8) | `psram` |
| Toque, 14 pastilhas, com interrupção | suportado: capacitor ou botão para o GND no pino | `toque` |
| I2S0 e I2S1 | suportado: o dado e o ritmo do DMA; ver abaixo | `i2s` |
| ADC contínuo (DMA), no ritmo pedido | suportado | `adc_continuo` |
| Sensor de temperatura | sempre 40 °C | — |
| Depurador (GDB) pelo menu do esquemático | suportado, com o `xtensa-esp32s3-elf-gdb` | ver docs/27 |

### O que o S3 ainda não tem

| Recurso | O que acontece |
| --- | --- |
| Bluetooth | não há rádio Bluetooth em nenhum ESP simulado |
| Wi-Fi como ponto de acesso (`softAP`) | não implementado. A busca passiva (`scanNetworks(..., passive=true)`) não acha redes; a ativa, padrão do Arduino, acha |
| USB como hospedeiro (pendrive ou teclado ligado à placa), pendrive e MIDI feitos com a placa | o computador simulado reconhece o dispositivo, mas não usa as interfaces que não são serial nem HID |
| I2S: BCLK e WS no pino | o dado chega ao pino uma vez por amostra, sem os clocks: um decodificador no circuito não o lê |
| Câmera e LCD paralelo | os registradores são ignorados, sem sinal nos pinos |
| Coprocessador ULP | não implementado |

### USB do S3

O chip tem dois controladores no mesmo conector, e o programa escolhe um (na Arduino IDE, "USB Mode"). Nos dois casos a
porta serial que o computador veria é a **USB (CDC)** do monitor serial do LasecSimul, que também envia. Com "USB CDC On Boot"
ligado, é nela que sai o `Serial`; desligado, o `Serial` sai pela UART0.

No modo OTG o computador simulado enumera o dispositivo como o Windows faz. Se ele não tiver porta serial (um teclado ou um
mouse), cada relatório HID aparece na mesma porta em hexadecimal:

```text
[USB HID] 01 02 00 05 00 00 00 00 00      <- Shift + "b"
[USB HID] 02 00 05 fd 00 00               <- mouse: 5 para a direita, 3 para cima
```

## Como acrescentar um chip da família

O exemplo é o ESP32-C3. Ele é RISC-V: falta também compilar o alvo `riscv32-softmmu`. Um Xtensa como o S2 dispensa isso.

1. **QEMU, tabelas.** Crie `hw/<arquitetura>/esp32c3_pads.c` a partir de `esp32s3_pads.c`: o mapa de endereços (`EspVnextMap`), a lista
   de periféricos (`EspPadsDevice`: modelo, endereço, interrupção, bit de reset) e o layout do GPIO.
2. **QEMU, registradores.** Confira cada periférico em `soc/<chip>/register` do ESP-IDF. Se for igual ao do S3, use o mesmo modelo. Se só
   mudar a quantidade de canais, é um número no layout. Se for outro desenho, escreva um tradutor sobre o motor, como `esp_rmt_v2.c`.
3. **Adaptador.** Copie `mcu-adapters/espressif-esp32s3` e troque `chip.hpp` (sinais da matriz, pinos do IO_MUX, RTC e ADC) e `board.json`.
   Depois: `node scripts/generate-esp-board.mjs espressif-esp32c3`.
4. **Registro.** Acrescente o chip em `mcu-adapters/library.json`, `subcircuits/library.json` e em `chips` de
   `devices/qemu-esp32/qemu.json`, com a ROM dele.
5. **Testes.** Uma linha em `kChips` de `EspFamilyAdapterTest.cpp`; os pinos no firmware do autoteste e em `scripts/test-esp-board.mjs`; um
   ambiente no `platformio.ini` dele. Comece por `gpio`, `uart` e `timer`, e siga pela lista até tudo passar.
6. **Patches.** `python scripts/qemu.py export <pasta do fonte>` (docs/73).

## Testar

```powershell
# o firmware do autoteste, nos dois chips e nos dois modos do USB do S3
pio run -d vnext_prototype/guest_board_selftest

# cada placa, duas iguais e as duas juntas na mesma sessão
node scripts/test-esp-board.mjs --boards esp32
node scripts/test-esp-board.mjs --boards esp32s3 --verbose
node scripts/test-esp-board.mjs --boards esp32s3_otg      # o S3 com o USB no modo TinyUSB
node scripts/test-esp-board.mjs --boards esp32s3,esp32s3
node scripts/test-esp-board.mjs --boards esp32,esp32s3
```

Duas placas na mesma sessão andam mais devagar que uma: cada uma espera a outra a cada 10 µs, para um sinal entre elas
chegar na hora. Isso vale para qualquer par e já era assim com dois ESP32.

### As duas CPUs de um chip

Cada CPU anda no seu relógio, com no máximo 10 µs entre elas. Quando uma acorda a outra, as duas andam a passos de 1 µs
durante 10 µs: na placa, a interrupção que acordou a outra CPU termina antes de a tarefa dela começar. Com um passo inteiro,
a tarefa passava à frente e as duas escreviam o mesmo registrador fora de ordem (o TinyUSB travava assim).
