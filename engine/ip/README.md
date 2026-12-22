# ip/

Adaptadores de registradores por versão de IP (etapas 9 e 10): `st-usart-v1`, `st-spi-v1`, `st-dma-v2`, `esp32-uart`, ...
Cada um traduz os registradores do fabricante (W1C, RC, campos reservados, larguras) para o núcleo funcional de `../periph/`.
O que vale entre chips é a versão da IP, não o fabricante: um chip novo com IPs conhecidas não pede código novo.

Os modelos próprios atuais incluem GPIO, SYSCFG/EXTI, RCC e o subconjunto
contador/compare/PWM/captura dos timers STM32. `st_timer` cobre 16/32 bits, PSC/ARR/CCR,
UG/URS/UDIS/OPM, quatro canais de saída, gates/resets e IRQ por nível. A captura
nominal inclui TI direto/pareado, 16 filtros, CKD, prescalers, polaridades,
CCxOF e CCR com leitura que limpa IF. O centro alinhado implementa CMS1/2/3,
DIR controlado pelo contador e update nas duas extremidades. Entradas TI
alimentam clock externo modo 1, reset/gated/trigger e encoder SMS1/2/3.
ETR inclui polaridade, divisor anterior ao filtro, clock modos 1/2 e limpeza
latched de OCREF. A fase inicial de ETPS é nominal, pendente de validação em
silício. `st_timer_link` coordena até quatro timers com MMS0..7 e rotas ITR
definidas por metadados, avanços cronológicos e transações que preservam o
grupo em caso de erro. TRC permite captura nos quatro canais por ITR selecionado,
sem filtro/polaridade de pad, mantendo ICxPSC, CCxE, overcapture e IRQ.
A ordem simultânea é nominal: captura antes do reset slave e depois do incremento
por clock externo. MSM, DMA e equivalência dessas latências em silício continuam pendentes. Os perfis
experimentais `stm32f405-timers.xml`, `stm32f405-pwm.xml` e
`stm32f405-capture.xml`, `stm32f405-center.xml`, `stm32f405-slave.xml`
`stm32f405-etr.xml` e `stm32f405-linked.xml`
selecionam TIM2/TIM3,
derivam o clock de APB pelo RCC e permitem produtores GPIO pelas rotas AF.
O registro de integração e evidências está em `docs/85-lqemu-etapas.md` na raiz.

`st_usart` implementa o subconjunto assíncrono de USART v1, reutilizando o
codificador próprio de `signal/uart`. Inclui palavras de 8/9 bits, paridade,
OVER8/16, stops de 0,5/1/1,5/2 bits, preâmbulo idle TX, TDR/shift register,
TXE/TC/RXNE, PE/FE/ORE e IRQ. O clock racional de quatro ticks por PCLK
preserva posições de quarto de bit nas mudanças de frequência e nos gates.
RX usa uma amostra central nominal; não reproduz votação, ruído nem CDC
do silício. IDLE, break/LIN, wakeup, modo síncrono, smartcard, IrDA, controle
de fluxo são recusados. DMAR/DMAT publicam requisições independentes, com
acessos DMA a DR. O perfil experimental `stm32f405-usart.xml`
seleciona USART2; o adaptador privado deriva suas rotas AF, IRQ e PCLK dos
metadados e recebe pads somente depois da convergência elétrica aceita.
`stm32f405-usart-pair.xml` seleciona também USART3. A campanha full duplex
liga PA2 a PB11 e PB10 a PA3, com resposta por IRQ e gates/resets separados.
O perfil usa as mesmas implementações C e o mesmo adaptador privado.

`st_dma` implementa o primeiro modo do controlador DMA v2: DMA2 de memória
a memória, com oito streams, FIFO de 16 bytes, quatro limiares, packing
little-endian entre 8/16/32 bits, incrementos e PINCOS. O árbitro usa PL e,
no empate, o menor stream. Cada porta AHB serve um beat por HCLK no modelo
nominal; portas distintas podem servir streams distintos no mesmo instante.
Isso ainda não representa a contenção da CPU, wait states ou latência física.
O Scheduler deve visitar cada deadline antes de permitir novos acessos da CPU.
O perfil `stm32f405-dma.xml` seleciona os gates/resets e as oito IRQs por
metadados. Seu barramento permite SRAM e leitura da flash; CCM e MMIO ficam
fora desta primeira integração. A escrita passa pelo barramento compartilhado,
incluindo invalidação das vistas executáveis antes de retomar a CPU.
DMA1/2 também suportam P2M/M2P com requests por nível, direto/FIFO, circular
e double buffer. O perfil `stm32f405-dma-usart.xml` liga DMA1 a USART2/3
por metadados e a fios elétricos do Core, com gate/reset e IRQs próprios.
A porta de memória usa SRAM/flash; a de periférico admite apenas DR da
USART da rota selecionada. Novos requests são servidos em HCLK futuro,
sem polling quando o stream está aguardando. Bursts, flow controller
periférico e outras IPs continuam pendentes. Configurações ainda não
suportadas são recusadas.
M2M força DMDIS para usar FIFO e PFCTRL para usar o próprio DMA como
controlador de fluxo. A campanha inclui mudança de HCLK durante transferência,
além dos seis fatores de ritmo do Scheduler e da execução de código alterado
nas vistas primária e alias da RAM.
