# O que já está pronto para o STM32

Data: 13/12/2026. Continuação prática do estudo de integração do STM32. Nada de STM32 roda ainda: este texto diz que parte da
infraestrutura deixou de ser do ESP32 e o que falta escrever.

## Pontos que eram do ESP32 e agora são de quem declarar

| Antes | Agora | Onde |
| --- | --- | --- |
| Endereços do ESP32 dentro do `McuComponent` (GPIO_IN, resets, filas de eventos) | o adaptador diz quais palavras o QEMU recebe e onde avisa o reset | `get_guest_interface`, `drain_guest_events` (ABI 3.8) |
| Registradores do I2C do ESP32 usados pelo Core para executar transferências | um protocolo do Core com o módulo, por deslocamentos próprios | `LSDN_*_CORE_*` em `mcu_abi.h` |
| `vnext_b.c` com endereços do ESP32 | tabela `VnextChip`, que o SoC registra | `include/lasecsimul/vnext_b_chip.h` |
| Rede criada para qualquer MCU quando ligada | só para chips que dizem ter a placa de rede | `nic_models` |
| Firmware aceito sem olhar | o adaptador explica por que um arquivo não serve | `check_firmware` |
| QEMU procurado por um nome fixo | `runtimeDirectory` + `qemuBinary` do manifesto, com troca por instância | `mcuRuntime` no catálogo |
| GDB fixo do ESP32 | o GDB do chip do firmware | `extension/src/mcu/gdbTools.ts` |
| Receita do QEMU em variáveis de shell | definição central com base, patches, ROMs, opções e chips | `devices/qemu-esp32/qemu.json`, `scripts/qemu.py` |

Um adaptador de ABI mais antiga continua carregando: cada função nova é opcional.

## O que um adaptador STM32 precisa trazer

1. `mcu-adapters/stm32f405/` com `mcu.lsdevice`: `qemuBinary: "qemu-system-arm"`, `runtimeDirectory: "devices/qemu-arm/bin"`, `machine`, portas seriais,
   pinos e encapsulamento.
2. Um fonte próprio. O `EspAdapter.cpp` não serve: GPIO por porta, função alternativa, EXTI e RCC são outro desenho. Servem de modelo a
   divisão em módulos, o cálculo de rota por pino e os despertares.
3. `build_launch_args` com `-kernel` ou a flash em `-drive`, sempre com `-icount` e uma thread de TCG: o lockstep depende disso.
4. `check_firmware` olhando a tabela de vetores: SP na RAM e `Reset_Handler` na flash.
5. `get_wakeups` com o prazo rígido de tudo o que o programa percebe (fim de byte na UART, borda com EXTI armado). O que só muda pino é
   prazo suave. Sem essa separação a simulação fica lenta ou o dado chega atrasado.

## O que o QEMU ARM precisa trazer

1. `arm-softmmu` na base do LasecSimul. Os patches `01`, `02` e `03` (transporte, tempo e velocidade) não são do Xtensa; o `04`, sim: o relógio da
   CPU, o estado parado e os laços de espera têm de ser revistos para o Cortex-M (WFI, SysTick, NVIC).
2. Uma tabela `VnextChip` do SoC e os modelos de GPIO, EXTI, RCC e USART ligados aos pinos, na mesma regra: **primeiro avisa o Core, depois
   muda o estado**, porque a escrita do programa pode ser repetida quando a fila está cheia.
3. Uma entrada em `chips` e em `runtime` de uma definição como a de `devices/qemu-esp32/qemu.json`. `scripts/qemu.py` lê a pasta fixa do ESP32;
   para dois emuladores, ele precisa receber a pasta como opção.

## Ordem sugerida

1. `qemu-system-arm` da mesma base iniciando um firmware mínimo, sem circuito.
2. Handshake do vNext-B com o `vnext_b_attachment_test` apontado para ele.
3. GPIO, botão com EXTI e USART pelos fios, com um autoteste no formato de `scripts/test-esp-board.mjs`.
4. Timers e ADC; depois SPI, I2C e DMA.
