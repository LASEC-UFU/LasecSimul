# STM32F405: primeiros passos

Um STM32F405 com um botão, um potenciômetro e dois LEDs. Serve para conferir, em um minuto, que o STM32 funciona na sua
instalação do LasecSimul, e de ponto de partida para os seus projetos. O firmware usa o STM32Cube/HAL, como um projeto gerado
pelo CubeMX.

## Rodar

1. No LasecSimul, abra `primeiros-passos.lsproj`. O firmware pronto (`primeiros-passos.elf`) já vem ligado ao chip.
2. Inicie a simulação.
3. Aperte o botão: o LED verde acende e o amarelo passa a brilhar conforme o potenciômetro. Aperte de novo para desligar.
4. Para ver as mensagens, clique com o botão direito no chip e abra o monitor serial da **USART1**. Ligado, a cada meio
   segundo aparece a tensão do potenciômetro.

O que esperar na serial:

```text
STM32F405 a 168 MHz
Aperte o botao e gire o potenciometro.
Ligado
Potenciometro: 1650 mV
```

## Ligações

| Pino do chip | Vai a |
| --- | --- |
| PB0 | resistor de 330 Ω e LED verde, ao GND |
| PA8 | resistor de 330 Ω e LED amarelo (PWM do TIM1, canal 1, a 1 kHz), ao GND |
| PC13 | botão, ao GND (o pull-up é o do próprio chip; a interrupção é a da borda de descida, pelo EXTI) |
| PC3 | cursor do potenciômetro, entre 3,3 V e GND (ADC1, canal 13) |
| PA9 / PA10 | USART1 a 115200, no monitor serial |

O chip roda a 168 MHz pelo PLL do cristal de 8 MHz (o `SystemClock_Config` do CubeMX).

## Compilar o firmware

O fonte está em `firmware/`. O compilador é o `arm-none-eabi-gcc` (no Windows, o do MSYS2: pacote
`mingw-w64-ucrt-x86_64-arm-none-eabi-gcc`) e o `make`. Na primeira vez o `make` baixa, em `firmware/vendor/`, o STM32Cube nas
versões do STM32CubeF4 v1.29.0 (HAL v1.8.6, CMSIS v2.6.12) e confere cada uma pelo commit ou pelo hash
(`scripts/fetch-stm32cube.mjs` do LasecSimul; precisa do Node.js).

```bash
make -C firmware
```

A compilação termina gravando `primeiros-passos.elf` por cima do que veio no exemplo. O LasecSimul também aceita o `.bin` e o
`.hex` do programa.

## Conferir sem abrir o editor

```bash
node scripts/test-example-project.mjs examples/stm32f405-primeiros-passos/primeiros-passos.lsproj \
  --expect "STM32F405 a 168 MHz" --press botao --then "Ligado" --then "Potenciometro:" --led led1
```

Abre o projeto num Core, roda o firmware, aperta o botão e confere a serial e o LED verde.
