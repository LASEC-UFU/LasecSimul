# R08: Cortex-M3 real e armazenamento SAM3X8E no Core

Continuação aceita: [PMC/PIO e sinais elétricos no circuito](SAM3X_PIO_CLOCK_R08.md).
O restante deste registro conserva o escopo e os resultados da primeira etapa.

O provedor ARM checked passa a selecionar explicitamente Cortex-M3 para
`cortex-m3`/`armv7m`, mantendo Cortex-M4F para `cortex-m4f`/`armv7em`.
O nome de um tipo QOM não pode ser fornecido pelo descritor. A seleção
e os limites de clock, IRQ e prioridade são verificados antes da construção
do grafo. O loader do Core aceita o novo perfil M3 em ELF ARM estático e BIN
com vetores de reset válidos.

É o início de execução do alvo SAM3X8E, com o TCG ARM já existente.
Não é aceite de Arduino Due, boot SAM-BA ou periféricos de um STM32
renomeados. Não foram acrescentadas bibliotecas externas nem retiradas
obrigações de distribuição do provedor nativo.

## Perfil e referências

O [datasheet SAM3X/SAM3A da Microchip](https://ww1.microchip.com/downloads/en/devicedoc/atmel-11057-32-bit-cortex-m3-microcontroller-sam3x-sam3a_datasheet.pdf),
o [header SAM3X8E](https://github.com/arduino/ArduinoCore-sam/blob/master/system/CMSIS/Device/ATMEL/sam3xa/include/sam3x8e.h)
e o [linker Arduino SAM](https://github.com/arduino/ArduinoCore-sam/blob/master/variants/arduino_due_x/linker_scripts/gcc/flash.ld)
fundamentam a topologia e os endereços. Os arquivos de firmware e linker
usados na campanha são próprios. Não se incorporou startup ou ROM do fornecedor.

`engine/chips/sam3x8e-core.xml` é um perfil finito:

| Recurso | Perfil atual |
|---|---|
| CPU | Cortex-M3/ARMv7-M, 45 linhas de IRQ externa, quatro bits de prioridade |
| Flash de leitura/execução | 512 KiB a partir de 0x00080000; programação/controladores EFC pendentes |
| Boot | Alias somente leitura de Flash0 em zero, preselecionado; GPNVM/ROM não executados |
| SRAM0 | Janela contígua de 64 KiB em 0x20070000 |
| SRAM1 | 32 KiB em 0x20080000; topo de pilha 0x20088000 |
| Clock | Nominal fixo de 4 MHz; variantes explícitas de teste em 12 e 84 MHz, sem simular PMC |
| Snapshot | M3 retorna `ENOTSUP`, sem modificar buffers/saídas; a gramática aceita continua específica de M4F |

A janela alternativa de SRAM0 em 0x20000000, os demais espelhos, NFC/USB RAM,
ROM e seleção de boot permanecem pendentes. O loader continua recusando
aliases graváveis até haver aceite nativo de coerência/invalidação; esse
gate não foi contornado. O perfil usa somente a janela contígua que permite
preparar o armazenamento empregado pelo linker Due. Ele não aprova o corpus
Arduino, pois ainda faltam os acessos de inicialização aos controladores SAM.

O valor inicial de clock é nominal. A inicialização real do Arduino configura
oscilador/PLLA/divisores e EFC antes de operar a 84 MHz, conforme o
[SystemInit do SAM](https://github.com/arduino/ArduinoCore-sam/blob/master/system/CMSIS/Device/ATMEL/sam3xa/source/system_sam3xa.c).
Os testes de frequência não substituem esse modelo de PMC nem medem ciclos
microarquiteturais de silício.

## Oráculos de CPU, memória e serviço

O firmware assembly próprio consulta CPUID e exige o part number `0xc23`.
Escreve os bits de FPU em CPACR e exige leitura sem esses bits, impedindo
que um Cortex-M4F seja aceito silenciosamente como M3. A escrita de prioridade
`0xab` na IRQ 44 deve retornar `0xa0`, conferindo os quatro bits implementados.

Depois de WFI, uma IRQ 44 externa executa o vetor 60 e salva IPSR=60 em
SRAM. O host baixa a linha após o marcador da handler. O firmware configura
SysTick, dorme novamente, salva IPSR=15 e termina num breakpoint conhecido.
O marcador em 0x50000000 é uma porta do harness, não um periférico SAM.
SCB/NVIC/SysTick são os dispositivos nativos do núcleo.
Esse teste identifica a família M3; revisão exata do núcleo e CHIPID/CIDR
do SAM não recebem aceite de silício nesta entrega.

ELF e BIN passam pelo loader real. O boot alias compartilha o backing da
Flash; os vetores apontam para código carregado e pilha gravável. Cada
execução verifica ciclos/instruções publicados e a equação racional completa
do relógio, incluindo fase. Pedidos por thread estrangeira são recusados.
Quatro descritores deliberadamente inválidos são recusados antes de um
perfil válido iniciar no mesmo processo.

O serviço conserva o mesmo núcleo por três épocas, com gerações crescentes
e contadores de sessão independentes. `FRONTIER` é um retorno de serviço
sem instruções/ciclos: o cliente cede e volta a chamar com limite de ausência
de progresso, em vez de tratá-lo como erro ou fabricar tempo guest.
Os buffers ficam retidos até o fechamento da CPU, e a retirada terminal
do serviço é verificada separadamente.

## Composição e regressões

A primeira recomposição passou nos clientes M4F, mas o novo descritor foi
recusado pelo provedor. A comparação dos fontes revelou que o leitor nativo
congelado ainda exigia pelo menos um periférico, enquanto o leitor atual do
Core já admitia perfis CPU/memória no formato 3. A receita passa a vincular
também o leitor próprio atual. Nenhum periférico fictício foi acrescentado
ao descritor para mascarar essa diferença.

O runner `test_service_api.py` vincula `arm_core_chip.c/.h` e o leitor
`engine/chips/src/chip.c` aos inputs da receita. A recomposição parcial
recompila nove unidades explicitamente; a reconstrução integral continua
separada. As referências aceitas são somente leitura, as saídas são novas
e o limite operacional é de dois jobs de compilação.

`test_sam3x_session.py` verifica o loader/Session reais em GCC/MSVC, ELF/BIN,
threads principal/secundária, modo exclusivo/serviço e três frequências.
`test_sam3x_scheduler.py` compara IRQ/SysTick no Scheduler real nos seis
fatores, duas origens e idle ligado/desligado. O aceite final usa o provedor
integral verificado; recomposições parciais ficam como diagnóstico.

| Campanha final | Resultado |
|---|---|
| Provedor nativo integral | 916 unidades recompiladas, sem reuso de objetos; 2.462 dependências verificadas |
| Clientes nativos M4F GCC/MSVC | 20 processos, legado/racional, serviço/ABI/idle/erros de callback |
| Loader ARM/AVR/Xtensa GCC/MSVC | 87 casos por compilador; quatro planos Xtensa iguais entre compiladores |
| M3, loader e Session reais | 48 processos / 96 épocas; quatro recusas de perfil por processo, 192 no total |
| M3 no Scheduler real | 288 processos; três clocks, seis fatores, duas origens, ELF/BIN e idle ligado/desligado |
| Serviços M3/M3, M4/M3 e M3/M4 | 18 processos / 1.170 sessões lógicas, com fronteiras, exceção de callback e retirada |
| Core atual ARM/AVR/áudio/IPC e Xtensa | 280 + 168 processos; 79/80 objetos comuns preservados |
| HAL F411/F401 no Core atual e DLL ARM nova | 67 casos com traces iguais à referência |

A regressão ampla do Core reutiliza seus provedores ARM/AVR/Xtensa aceitos.
O replay HAL de 67 casos e as campanhas M3 usam explicitamente a DLL ARM
integral nova. Essa distinção evita atribuir um teste com o provedor anterior
ao artefato recém-reconstruído.

As coortes representam dois MCUs lógicos na thread dona, não um SAM3X
multicore ou TCG paralelo. Usam um clock comum de 4 MHz. O runner
`test_sam3x_cohort.py` gera variantes privadas do oráculo Core de serviço
já existente, alterando somente os perfis dos dois slots. Exige as mesmas
65 sessões por processo, gerações, isolamento de mapas, fronteiras e recusa
de acesso estrangeiro. Clocks independentes não foram aprovados.

Os dois marcadores MMIO do Scheduler, relativos à origem, foram:

| Clock nominal | Marcador IRQ 44 | Marcador SysTick | Breakpoint final |
|---|---:|---:|---:|
| 4 MHz | 101.500 ns | 130.500 ns | 131.000 ns |
| 12 MHz | 100.500 ns | 110.167 ns | 110.334 ns |
| 84 MHz | 100.072 ns | 101.453 ns | 101.477 ns |

A entrada externa é aceita em 100.000 ns. Para cada clock, os traces
completos e os 51 passos de instrução coincidem entre fatores, origens,
formatos e modos de idle, sem ordenar ou arredondar os resultados depois.
São tempos do contrato nominal existente, não latências físicas certificadas.

Evidências: [manifesto](execucao/r08-sam3x-core/manifesto.json) e
[arquivo textual](execucao/r08-sam3x-core/evidencia-texto.zip), com 2.952
entradas. O JSON completo da composição nativa, receita, fontes próprias,
comandos e logs são preservados no arquivo. Binários, ROMs, áudio e logs
privados de diagnóstico do PC ficam fora da publicação.

Reprodução: `test_service_api.py --full --time-matrix --jobs 2` requer a
composição-base e o descritor M4F identificados no manifesto; depois,
`test_sam3x_session.py --provider-manifest <build/report.json> --output <nova>`.
Os runners de Scheduler e coorte recebem `--native` com o mesmo relatório
integral e `--images` com o relatório Session. O Scheduler pode reutilizar
seus clientes congelados por `--reuse-binaries`, verificando todos os hashes
antes de repetir a matriz completa. Diretórios aceitos não são reconfigurados.
Receita relocada não equivale à distribuição completa em checkout limpo;
o gate R02 continua aberto.

## Continuidade

R08 continua aberto para SRAM/boot completos, PMC/EFC/WDT, PIO e sinais
elétricos, timers, UART/USART/SPI/TWI/ADC/DAC e DMA/PDC, placa/UI e corpus
Arduino SAM real. Também permanecem ISA/fidelidade física, debug ampliado,
lifecycle completo, desempenho sustentado/IRQ100k, soak/RSS, distribuição
e os demais alvos/gates da auditoria. A meta integral permanece ativa.
