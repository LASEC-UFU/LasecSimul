# Suporte prioritário e lacunas

“Referência legada” e “motor Light checked” são colunas separadas. Ausência de evidência abaixo não afirma impossibilidade nem ausência em todos os forks externos; impede certificar suporte no artefato auditado.

| Alvo solicitado | Evidência atual | Backend/modelo novo | Lacunas e critério de aceite |
|---|---|---|---|
| Black Pill STM32F411 | [fatia CE/UFQFPN48](FATIA_F411_R03.md) e [HAL/clock 100 MHz](HAL_F411_R03.md): descritores, firmware e circuito próprios | parcial: 24 casos de boot/GPIO/EXTI; HAL, PLL nominal, FLASH/VOS e SysTick no exclusivo; clock variável no serviço recusado | fixar revisão da placa; HSE físico, AF, programação de Flash, demais IRQs/IPs, timer/UART/DMA/USB, lifecycle e bancada física |
| ESP32 LX6 | adaptador espressif-esp32 e QEMU de referência | F: sem aceite checked Xtensa equivalente ao ARM | boot/ROM, dois núcleos, IRAM/DRAM/Flash/aliases/cache, timers/IRQ/intercore; cenários ESP-IDF e fallback declarado para recursos ausentes |
| ESP32-S3 LX7 | adaptador específico S3 e referência | F: não herda aceite LX6/ARM | diferenças de ISA/SoC/ROM, multicore, memória/periféricos e USB por capacidades; firmware S3 real |
| Uno R3 ATmega328P | direção AVR em cpu/README; não há execução AVR comprovada pelos testes novos | F/G: mecanismo a escolher | ISA/flags, Harvard, EEPROM/Flash, IRQ, timers/PWM/ADC/UART/SPI/I2C, Arduino core e avrdude/loader conforme formato acordado |
| Leonardo ATmega32U4 | sem campanha específica localizada | F | reutilizar AVR sem supor equivalência de mapa/timers; USB exigido pelo firmware deve ser suportado ou recusado explicitamente |
| Due SAM3X8E | ISA Cortex-M3 como requisito do usuário | F/G: backend M4F atual não certifica M3/SAM | perfil CPU, controladores de IRQ/clock, memória, PIO, timers, UART/USART/SPI/TWI/ADC/DAC e DMA/PDC específicos; Arduino SAM real |
| outros ATmega | alvo genérico sem variantes fixadas | G/F | escolher lista finita de part numbers/memórias/fuses/boot; não prometer “todos os AVR” |

O F411CE oficial é M4 com FPU, até 100 MHz, até 512 KiB Flash e 128 KiB SRAM; isso não fixa sozinho oscilador, encapsulamento ou revisão de uma Black Pill. [ST](https://www.st.com/en/microcontrollers-microprocessors/stm32f411ce.html). O S3 tem dois núcleos LX7; sua validação precisa ser própria. [Espressif](https://docs.espressif.com/projects/esp-hardware-design-guidelines/en/latest/esp32s3/product-overview.html).

## Veículos de validação existentes

F405 e F401RE possuem descritores XML, IP ST e campanhas Core/HAL. Conservar como oráculos e regressão, mas não acrescentá-los como novos pré-requisitos ilimitados de conclusão do F411. F401 não é Black Pill F411 e compartilha apenas parte das características. As demais placas não devem depender de completar todos os modos avançados STM32.

## Pendências por recurso

| Recurso | Compartilhável | Específico e ainda necessário |
|---|---|---|
| Flash/SRAM/ROM/EEPROM | armazenamento, permissões, limites e invalidação | bancos/aliases, latências declaradas, programação e proteção por chip; ROMs/licenças/distribuição |
| MMIO/registradores | dispatch, máscaras, subword e rastreamento | read-clear/write-one-clear, reset, sincronização e efeitos por IP |
| IRQ/exceções | interface para linhas e estado de execução | NVIC/SysTick ARM, níveis/roteamento Xtensa, flags/prioridades AVR |
| GPIO/PWM/timers | sinais e agenda racional | AF, pull/open-drain, alinhamentos, captura e ligações internas por chip |
| UART/SPI/I2C | fio/eventos, frames quando observacionalmente equivalentes | registradores/FIFO/IRQ e protocolos de cada IP; I2C stretching/arbitragem não se deduzem de SPI |
| DMA | transferências, requests e scheduler por demanda | canais, bursts, arbitragem, FIFO, PDC SAM e regras da família |
| ADC/DAC/watchdog/baixo consumo | fronteiras amostra/tempo/reset | conversão, gating, wake sources, retenção e reset cause; cobertura checked completa não demonstrada |
| multicore e firmware/debug | ABI de run/exit, loader e ferramentas | memória compartilhada/barreiras Xtensa, ELF/BIN/HEX por arquitetura, stepping, break/watch e reset |

Para v1, propor um perfil finito por placa, aprovado pelo usuário/revisor. “Executa firmware real” deve listar corpus e capacidades. Firmware que acessa recurso obrigatório ausente deve falhar com diagnóstico; não retornar zero silenciosamente para simular compatibilidade.

Matriz de aceite: cada célula funcional/temporal tem estado F/G até fonte + teste + resultado por chip, incluindo endereços proibidos, IRQ e reset. Comparação com hardware físico continua pendente; não há bancada física registrada nesta auditoria.
