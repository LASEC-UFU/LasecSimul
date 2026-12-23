# LasecQEMU (LQEMU)

Direção vigente: [auditoria arquitetural](../docs/auditoria/AUDITORIA_ARQUITETURAL_LQEMU.md) e [execução do roteiro](../docs/auditoria/EXECUCAO_ROADMAP.md). Os documentos 84/85 abaixo preservam o histórico. A [API checked AVR opt-in](../docs/auditoria/AVR_CHECKED_R07.md) é experimental; não promove Uno/Leonardo ao produto.

O motor de emulação de microcontroladores do LasecSimul, em construção na ramificação `lqemu`. A auditoria que define a direção está
no [documento 84](../docs/84-auditoria-lqemu.md); o andamento de cada etapa, com o que foi medido, no [documento 85](../docs/85-lqemu-etapas.md).

## A regra

O QEMU de hoje (`devices/qemu-esp32`, máquinas `esp32-simul`, `esp32s3-simul`, `stm32f405-simul`) continua inteiro e é a
**referência**: cada parte nova do LQEMU é comparada com ele (testes diferenciais e benchmarks) antes de substituir qualquer coisa. A
versão estável sai do `main`; nada do LQEMU chega lá sem passar nos critérios da etapa.

O LQEMU reaproveita do QEMU o que é eficiente e maduro: o TCG, os frontends das arquiteturas, o cache e o encadeamento de blocos e o
caminho rápido de memória. O resto (tempo, eventos, sinais, memória de periférico, periféricos, descrição dos chips, integração com o
Core) é nosso e nasce aqui.

## As partes

| Pasta | O que é | Etapa |
|---|---|---|
| [`benchmarks/`](benchmarks/README.md) | a suíte que mede cada etapa contra a referência; firmwares de medição | 0 |
| [`cpu/`](cpu/README.md) | a interface de CPU (`lqemu/cpu.h`) e os mecanismos de execução: TCG para ARM, Xtensa e RISC-V; AVR a decidir | 2 |
| [`core/`](core/README.md) | tempo virtual, eventos, memória e MMIO, escalonador de núcleos | 6, 8 |
| [`signal/`](signal/README.md) | o motor de sinais: estados, transições, bytes, quadros, transações, blocos, formas de onda, planos | 7 |
| [`periph/`](periph/README.md) | núcleos funcionais dos periféricos (UART, SPI, I2C, I2S, DMA, ADC, DAC, timers, GPIO) | 9–10 |
| [`ip/`](ip/README.md) | adaptadores de registradores por versão de IP de cada fabricante | 9–10 |
| [`chips/`](chips/README.md) | os descritores XML dos chips e o esquema | 5, 11 |
| [`integration/`](integration/README.md) | a ponte com o Core do LasecSimul (processo separado ou biblioteca) | 4 |
| [`third_party/`](third_party/README.md) | código de terceiros copiado, com origem e licença de cada arquivo | quando for preciso |
| [`tests/`](tests/README.md) | testes unitários e diferenciais | todas |

## Compilar e testar

```sh
cmake -S engine -B engine/build
cmake --build engine/build --config Release
ctest --test-dir engine/build -C Release
```

O código do motor é C11, sem dependências, para compilar igual no MSVC (o Core) e no GCC do MSYS2 (o QEMU).
