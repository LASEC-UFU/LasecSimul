# Suporte prioritário e lacunas

Atualização R07/R09: [sketch de tempo no editor AVR](AVR_TEMPO_ARDUINO_EDITOR_R07.md)
usa main/init originais e digitalWrite/delay/micros/millis, sem injeção de
RAM, em Uno e Leonardo. Família MUL de seis instruções: 3.538.944 casos
por compilador, dez mutantes e 88 testes Engine por compilador. Passaram
32 épocas no main oficial via extensão, com seis bordas por época,
1.251 linhas por captura digital/analógica nos seis fatores e troca;
históricos e ACK usam classes de produção. Retenção em 20,46 ms e consumo
além do ring de 1.024 preservaram o prefixo. Sem benchmark ou bancada.
Contagens de regiões/IRQs permanecem Uno 14/14 e Leonardo 24/21; corpus,
ISA/placa completos, bootloader/fuses, USB enumerado e demais gates seguem
abertos. A moldura VS Code é simulada; Core/IPC e fluxo de dados são reais.

Atualização R07: [startup Arduino original do Leonardo](AVR_USB_STARTUP_R07.md)
passa no circuito checked com controle USB sem host e PLL nominal de 5 ms.
SBIC/SBIS usam fases negociadas; SBI/CBI ficam restritos a DDR/PORT.
Passaram 87 testes Engine por compilador, 56 circuitos/112 épocas do
framework original, oito contratos USB, 12 regressões selecionadas, quatro
negativos elétricos, seis compatibilidades/GPIO e 12 mutantes USB.
Leonardo passa a **24 regiões/21 IRQs**; Uno conserva **14/14**. SDK sem
patch, sem alegação de bootloader/fuses, enumeração/endpoints/FIFO USB,
fidelidade física, corpus completo ou velocidade sustentada.

Atualização R07: [USART1 assíncrona do Leonardo](AVR_USART1_CORE_R07.md)
liga banco 0xc8–0xce, PD2/PD3, IRQs checked 24/25/26 e monitores uart1.
Passaram 85/85 testes Engine por compilador e 52 controles negativos.
O fechamento Core tem 334 cenários/648 épocas declaradas: 232 seriais
herdados com produto preservado e 102 regressões selecionadas novas;
1.482 combinações históricas não repetidas ficam registradas. Serial1
original usa entrada própria; USB e startup completo permanecem abertos.
Leonardo passa a 20 regiões/21 IRQs; Uno mantém 14/14. Modos avançados,
fidelidade física e demais gates não recebem aceite por esta extensão.

Atualização R03/R09: [HAL F411 no editor e históricos](F411_HAL_EDITOR_R03.md)
valida alternância HAL/GPIO em 28 épocas. As 14 capturas HAL mantiveram
os mesmos prefixos digitais/analógicos de 12 ms, em sete fatores/troca,
com timestamps e níveis conferidos e controle negativo sem pulsos.
Não mede throughput nem lê clock/RAM via IPC ou certifica placa/HAL inteiro.

Atualização R03/R09: [STM32F411CE experimental no editor](F411_EDITOR_R03.md)
acrescenta inserção, projeto portátil, seleção de firmware e 36 GPIOs lógicos
CE/UFQFPN48 no Core principal. Passaram 14 épocas de Stop/Start e 56
transições GPIO, sete opções de fator/troca e o navegador com bundles reais.
Não certifica placa Black Pill, periféricos completos, monitor serial por
bytes, HAL nesta rota do editor ou throughput. Demais lacunas abaixo continuam.

Atualização R07: [ADC nominal do Leonardo](AVR_ADC32U4_CORE_R07.md)
acrescenta os doze canais externos, MUX5, referências AVCC/2,56 V,
DIDR0/2 e linha checked 28 (vetor 29), single/free-running. Passaram
84/84 testes Engine por compilador; a campanha Core aprovou 1.592
cenários e 3.148 épocas declaradas, repetindo a matriz anterior. Leonardo passa a 19 regiões/18 IRQs; Uno mantém 14/14.
A imagem original chega à configuração USB, 0xd7, PC 2096/ciclo 1205.
ADC avançado/fidelidade física, USART1/USB e demais lacunas permanecem abertas.

Atualização R07: [Timer4 síncrono do Leonardo](AVR_TIMER4_CORE_R07.md)
acrescenta contador/compare/buffers de dez bits, TC4H compartilhado,
quinze divisores, PSR4/TLOCK e quatro IRQs. A sincronização nominal usa
meios ciclos; o Engine passou em 83/83 testes por compilador. O perfil
Leonardo passa a 18 regiões/17 IRQs; Uno mantém 14/14. O provider substitui
o limite de 16 janelas por permissões por byte no espaço I/O finito.
A matriz Core final aprovou 822 cenários e 1.608 épocas. O startup original
do Leonardo chega agora ao ADC (0x7a, PC 2044/ciclo 1179); ADC/USART/USB,
PLL, saídas/COM/dead time e demais recursos/fidelidade continuam pendentes.

Atualização R07: [USART0 do Uno e operações unárias](AVR_USART_CORE_R07.md)
acrescenta transmissão/recepção assíncronas em PD1/PD0, buffers, IRQs
RX/UDRE/TX e recuperação RX por três amostras. NEG/INC/DEC/ASR/LSR/ROR
passaram em 12.582.912 casos por compilador; o Engine passou em 82/82.
O Uno passa a 14 regiões/14 fontes de IRQ; Leonardo mantém 14/13 e continua
sem USART própria. A imagem digital preservada do SDK Uno agora atravessa
main/init e chega às duas escritas, ciclo 510; isso não certifica o framework
inteiro. Passaram 596 cenários cruzados Core/HardwareSerial/startup e
regressões ADC, com 1156 épocas; cada matriz nova tem 56 processos/112 épocas.
Timer4/ADC/USART/USB do Leonardo, modos síncronos/MSPI/MPCM e mudanças de
taxa/formato ativas, corpus e comparação física continuam pendentes. As
linhas e atualizações anteriores abaixo conservam o histórico por recurso.

Atualização R07: [ADC nominal do Uno](AVR_ADC_CORE_R07.md) acrescenta
PC0–PC5, AVCC/interna ideais, prescaler, amostra/conclusão distintas,
byte lock e IRQ/free-running. Passaram 424 cenários Core GCC/MSVC, com
384 épocas de circuito ADC, 112 da biblioteca original analogRead(A0–A3)
com entrada própria e 320 de regressões selecionadas. O Uno passa a 13
regiões/11 fontes de IRQ; Leonardo conserva 14/13 e não recebe ADC nesta
entrega. A fase inicial de um período inteiro foi superada e a campanha
completa repetida com primeira subida após meio período. A precisão é
nominal; AREF externo, ADC6/7, temperatura, demais triggers, ADC do 32U4
e comparação física continuam pendentes. O startup original do Uno agora
chega à UART0, UCSR0B (0xc1, ciclo 140); Leonardo continua em Timer4B.
As atualizações abaixo mantêm o histórico das etapas, sem aprovar placas
ou frameworks completos.

Atualização R07: [Timer2 síncrono do Uno](AVR_TIMER2_CORE_R07.md) tem modelo
próprio de 8 bits, modos 0/1/2/3/7, sete divisores e PSRASY separado de
Timer0/1, com 168 processos/336 épocas GCC/MSVC. O perfil Uno passa a 12
regiões/dez fontes de IRQ; Leonardo conserva 14/13. O startup original do
Uno agora é recusado em ADCSRA (0x7a), enquanto Leonardo continua em Timer4B.
Modo 5, clock assíncrono, PWM em pads, ADC e demais recursos/placas/frameworks
completos continuam pendentes. As lacunas históricas das linhas AVR abaixo
devem ser lidas com esta atualização e as evidências por recurso.

Atualização R07: [Timer3 do Leonardo](AVR_TIMER3_CORE_R07.md) possui instância
própria do contador de 16 bits, modos internos 0–7, TEMP e vetores separados,
com 168 processos/336 épocas e contratos Timer0/1/3 GCC/MSVC. O perfil 32U4
passa a 14 regiões/13 fontes de IRQ; o Uno permanece com nove/sete. Os
recursos avançados, PWM físico e captura por pad continuam ausentes. O
startup Arduino original do Leonardo agora é recusado em Timer4B (0xc1),
enquanto Uno continua em Timer2B (0xb1). Isso atualiza as lacunas históricas
das linhas AVR abaixo, sem aprovar placas ou frameworks completos.

Atualização R07: [Timer1 interno no Core](AVR_TIMER1_CORE_R07.md) passou para
ATmega328P/32U4 nos modos 0–7, com TEMP de 16 bits, flags, IRQs e sincronismo
GTCCR com Timer0. São 136 processos/272 épocas Timer1 e 176 épocas de
regressão, com GCC/MSVC. Nas linhas AVR abaixo, a lacuna histórica “Timer1”
fica restrita aos recursos ainda ausentes: modos 8–15, saídas OC/PWM físicas,
clock externo, filtro e captura por pad. O startup original preservado agora
é recusado em Timer2B (Uno) e Timer3B (Leonardo). As placas continuam parciais.

“Referência legada” e “motor Light checked” são colunas separadas. Ausência de evidência abaixo não afirma impossibilidade nem ausência em todos os forks externos; impede certificar suporte no artefato auditado.

Avanço LX6/LX7: o [loader ELF direto do Core](XTENSA_ELF_CORE_R06.md) valida
metadados CPU v3 e preserva PC par/ímpar; seus quatro planos passaram em
oito execuções TCG reais. Essa campanha isolada não certifica uma placa
completa ou boot ESP-IDF. Os gates dessas linhas continuam abertos.

O [dono direto LX6/LX7](XTENSA_DONO_DIRETO_R06.md) também executa o TCG e
MMIO na thread chamadora, com retirada após retorno do callback/TLS. São
pré-requisitos nativos ensaiados; a etapa checked posterior aparece abaixo.

Há também [instâncias e mapas LX6/LX7](XTENSA_INSTANCIA_MAPAS_R06.md), com
R/W/X após tradução nativa, debug de memória e fechamento separado dos dois
núcleos. O ensaio executa ELF direto em sequência, com buffers retidos por
RCU/referências; essa campanha não publica provedor nem certifica a placa completa.

O [provedor checked/Core LX6/LX7](XTENSA_CHECKED_CORE_R06.md) agora liga ELF,
debug, relógio racional e WAITI/CCOMPARE ao circuito real nos seis fatores.
É um perfil de laboratório de um core 0/boot por processo; DLL fixada após
ativação. A etapa posterior de [serviço retido](XTENSA_SERVICO_CORE_R06.md)
passou em 2.112 épocas e 72 firmwares no circuito, com geração/clock contínuos
e buffers retirados. A etapa de [dois núcleos](XTENSA_DOIS_CORES_R06.md)
acrescenta RAM coerente, TB por escrita guest e 72 pares de épocas no
circuito, com fases individuais. Restart/unload nativo, boot/periféricos
completos e fidelidade do SoC multicore continuam abertos.

A [fatia de matriz/IRQ por software](ESP32_IRQ_CORE_R06.md) acrescenta
registradores próprios LX6/LX7 e troca de IRQ nativa nos dois sentidos pelo
Core, com 144 pares de épocas. Os timestamps coincidem nos seis fatores e
com idle ligado/desligado. GPIO da fixture, boot ESP-IDF, demais fontes/IPs
e interrupções aninhadas permanecem fora desse aceite.

A atualização de [GPIO/IOMUX no Core](ESP32_GPIO_CORE_R06.md) oferece
OUT/ENABLE/IN/STATUS nos dois bancos, entradas elétricas aceitas, IRQ de
GPIO e uma única ponte de pads compartilhada entre os núcleos. Há 34 pads
no perfil LX6 sem GPIO20/PICO e 45 no LX7. O domínio pode continuar sendo
escrito pelo segundo firmware após fechar o primeiro. São perfis digitais
parciais; RTC/boot/placa completa e demais recursos continuam abertos.

| Alvo solicitado | Evidência atual | Backend/modelo novo | Lacunas e critério de aceite |
|---|---|---|---|
| Black Pill STM32F411 | [fatia CE](FATIA_F411_R03.md), [HAL/clock](HAL_F411_R03.md), [TIM2/USART2/DMA1](IO_DMA_F411_R03.md) e [serviço de um core](CLOCK_SERVICO_R01.md) com firmware/circuito próprios | parcial: boot/GPIO/EXTI, HAL 100 MHz, FLASH/VOS/SysTick e recorte IO/DMA direto/FIFO; clock variável/Stop-Start no serviço de um core | fixar revisão da placa; HSE físico, demais AF/IPs/modos/canais, programação de Flash, USB, clock multicore e bancada física |
| ESP32 LX6 | referência, grafo/retirada próprios, checked/Core, [dois núcleos](XTENSA_DOIS_CORES_R06.md) e [IRQ por software/matriz](ESP32_IRQ_CORE_R06.md): ELF, debug, WAITI/CCOMPARE, RAM/TB coerentes e circuito real | parcial: um/dois cores compatíveis intercalados, sessões reutilizáveis/boot único, frequência fixa, matriz de 69 fontes e quatro registros software; GPIO de laboratório, sem placa aceita | restart/unload nativo e rollback parcial, boot/ROM, IRAM/DRAM/Flash/cache do SoC, demais IPs/fontes IRQ e aninhamento; cenários ESP-IDF e fallback declarado para recursos ausentes |
| ESP32-S3 LX7 | referência S3, grafo/TIE próprios, checked/Core, [dois núcleos](XTENSA_DOIS_CORES_R06.md) e [IRQ por software/matriz](ESP32_IRQ_CORE_R06.md) ensaiados separadamente do LX6 | parcial: um/dois cores compatíveis intercalados, sessões reutilizáveis/boot único, frequência fixa, matriz de 99 fontes e quatro registros software; GPIO de laboratório, sem herdar aceite LX6/ARM | restart/unload nativo e rollback parcial, diferenças de ISA/SoC/ROM, memória/cache/periféricos, demais fontes IRQ/aninhamento e USB por capacidades; firmware S3 real |
| Uno R3 ATmega328P | [GPIO](AVR_GPIO_CORE_R07.md), [Timer0](AVR_TIMER0_CORE_R07.md), [Timer1](AVR_TIMER1_CORE_R07.md), [Timer2](AVR_TIMER2_CORE_R07.md), [ADC/analogRead](AVR_ADC_CORE_R07.md), [USART0/HardwareSerial e startup digital](AVR_USART_CORE_R07.md), com ISA/CRT/loader/Scheduler e Stop/Start GCC/MSVC | parcial: PBn..PDn, contadores/IRQs internos, ADC nominal PC0–PC5 e USART0 assíncrona; APIs digitais/analógica/serial originais e main/init no fixture digital; sem placa completa | mapa/UI/mux/fuses, ISA/corpus completos, EEPROM/Flash programável, modos avançados/captura por pad do Timer1, Timer2 assíncrono/modo 5, OC/PWM físico, ADC avançado/AREF/fidelidade, USART síncrona/clock ativo, SPI/I2C e corpus/framework completos |
| Leonardo ATmega32U4 | [GPIO](AVR_GPIO_CORE_R07.md), [Timer0](AVR_TIMER0_CORE_R07.md), [Timer1](AVR_TIMER1_CORE_R07.md), [Timer3](AVR_TIMER3_CORE_R07.md), [Timer4 síncrono](AVR_TIMER4_CORE_R07.md), [ADC nominal](AVR_ADC32U4_CORE_R07.md), [USART1 assíncrona](AVR_USART1_CORE_R07.md), [API digital](AVR_ARDUINO_DIGITAL_R07.md), [construtores C++](AVR_CONSTRUTORES_CPP_R07.md) e [startup USB desconectado](AVR_USB_STARTUP_R07.md), com SRAM/vetores próprios e Stop/Start GCC/MSVC | parcial: PBn..PFn, contadores internos e tabelas Arduino; Timer4 de dez bits/TC4H/IRQ nominal; ADC0/1/4..13 com entradas elétricas; Serial1, IRQs e monitores uart1; main/init/USB originais chegam ao cliente digital no circuito, com PLL nominal e sem host USB; 24 regiões/21 IRQs; sem placa completa | mapa/UI/mux/fuses, ISA/corpus completos, timers avançados e saídas físicas, Timer4 PLL/dead time/enhanced/PWM6/fault, ADC diferencial/temperatura/high-speed/AREF/triggers externos, USART1 síncrona/MSPI/MPCM/CTS/RTS e fidelidade física, USB host/enumeração/endpoints/FIFO e tempos físicos, EEPROM/Flash programável, bootloader/fuses/framework/corpus completos e bancada física |
| Due SAM3X8E | [Cortex-M3/armazenamento](SAM3X_CORE_R08.md), [PMC/PIO](SAM3X_PIO_CLOCK_R08.md), [SDK](SAM3X_SDK_STARTUP_R08.md), [editor inicial](SAM3X_EDITOR_R08.md), [USB](SAM3X_USB_CONTROLE_R08.md), [ADC/sketch](SAM3X_ADC_ARDUINO_R08.md), [corpus ADC/IRQ/editor](SAM3X_ADC_CORPUS_EDITOR_R08.md) e [UART/Serial](SAM3X_UART_ARDUINO_R08.md) e [monitor no editor](SAM3X_UART_MONITOR_EDITOR_R08.md), com [fila tempor?ria no Core](SAM3X_MONITOR_ARMAZENAMENTO_R09.md) | parcial: boot Flash preselecionado, SRAM contígua e 103 nomes lógicos; SDK/USB originais, A0–A11 em 10/12 bits, IRQ37/IPSR53 e sequências ADC; UART PA8/PA9/A, IRQ8 pelo handler SDK, 80 bytes/cinco paridades e 864 amostras de fio por época; 48 cenários UART/96 épocas, quatro épocas negativas e 48 regressões ADC/96 épocas; monitor de leitura por instância, 14 cenários/28 épocas no editor e browser; sem placa completa | corpus/bibliotecas Arduino completos, ADC completo e oráculo físico, configuração IRQ PIO, USB host/endpoints/FIFO/DMA/FSM, ROM/GPNVM, espelhos SRAM, PMC completo, EEFC programação, WDT, filtros/sincronizador e demais produtores AF, timers/USART/SPI/TWI/DAC/DMA/PDC, UART eco/teste/break/fidelidade e envio temporizado pelo monitor e observação sustentada sem perdas, mapa/pacote físico/funções de placa, GDB |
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
