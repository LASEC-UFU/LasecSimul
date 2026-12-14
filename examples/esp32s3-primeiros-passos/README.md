# ESP32-S3: primeiros passos

Uma placa ESP32-S3-DevKitC-1 com um botão, um potenciômetro e dois LEDs. Serve para conferir, em um minuto, que o
ESP32-S3 funciona na sua instalação do LasecSimul, e de ponto de partida para os seus projetos.

## Rodar

1. No LasecSimul, abra `primeiros-passos.lsproj`. O firmware pronto (`primeiros-passos.bin`) já vem ligado à placa.
2. Inicie a simulação.
3. Aperte o botão: o LED verde acende e o amarelo passa a brilhar conforme o potenciômetro. Aperte de novo para desligar.
4. Para ver as mensagens, clique com o botão direito na placa e abra o monitor serial da **UART0**. A cada meio segundo aparece a
   tensão do potenciômetro.

O que esperar na serial:

```text
ESP32-S3 com 2 nucleos a 240 MHz
Aperte o botao e gire o potenciometro.
Potenciometro: 1649 mV
Ligado
```

## Ligações

| Pino da placa | Vai a |
| --- | --- |
| GPIO4 | resistor de 330 Ω e LED verde, ao GND |
| GPIO5 | resistor de 330 Ω e LED amarelo (PWM), ao GND |
| GPIO6 | botão, ao GND (o pull-up é o do próprio chip) |
| GPIO1 | cursor do potenciômetro, entre 3V3 e GND |

## Compilar o firmware

O fonte está em `firmware/`, com as versões fixas em `platformio.ini`: plataforma `espressif32` 6.9.0, Arduino 2.0.17.

```powershell
pio run -d firmware
```

A compilação termina gravando `primeiros-passos.bin` por cima do que veio no exemplo. Esse arquivo é a flash inteira, com 4 MB: bootloader,
partições e programa. É o que o simulador usa. O `firmware.bin` que o PlatformIO deixa em `.pio` é só o programa e não
inicia sozinho; o LasecSimul avisa quando você escolhe o arquivo errado.

## Cuidados com o ESP32-S3 no simulador

- Com "USB CDC On Boot" desligado na Arduino IDE, o `Serial` sai pela **UART0**; ligado, pela porta **USB (CDC)** do monitor serial.
- A placa é a N8R8: 8 MB de flash e 8 MB de PSRAM ("OPI PSRAM" na Arduino IDE).
- Bluetooth e câmera não são simulados.
- A lista completa está em [`docs/74-familia-esp-esp32s3.md`](../../docs/74-familia-esp-esp32s3.md).
