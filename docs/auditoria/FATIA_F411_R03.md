# F411CE: primeira fatia de circuito — R03 parcial

O perfil `engine/chips/stm32f411ce.xml` descreve uma fatia do STM32F411CE em UFQFPN48. Usa HSI de reset a 16 MHz, flash de 512 KiB com alias de boot, SRAM de 128 KiB, 86 posições externas de IRQ e quatro bits de prioridade. Expõe 36 pads GPIO do encapsulamento; PB11 e os pinos extras de encapsulamentos maiores não são expostos. `NRST` está declarado como metadado, sem implementação do reset pelo pino.

As referências são [DS10314 Rev 8, memória e pinout UFQFPN48](https://www.st.com/resource/en/datasheet/stm32f411ce.pdf) e o [header CMSIS oficial, incluindo SPI5 na posição 85 e quatro bits de prioridade](https://raw.githubusercontent.com/STMicroelectronics/cmsis-device-f4/master/Include/stm32f411xe.h), consultados em 22/12/2026. O perfil não herda F405/F401: reutiliza apenas a descrição comum ST/M4 e fornece seus próprios recursos. O documento de viabilidade local do usuário não foi alterado.

## Diferença encontrada e corrigida

O primeiro firmware foi recusado pelo RCC fixo: o modelo antigo obrigava manter o bit de CCM em `AHB1ENR`, específico do perfil F405 anterior. O F411 não tem essa memória. Não se alterou o firmware para habilitar um recurso inexistente.

Foram acrescentadas entradas parametrizadas de inicialização/escrita ao IP RCC, preservando o layout do estado e os entry points antigos. O perfil fixo agora pode fornecer `gpio-mask` e `ahb1-fixed-bits`. No F411 finito, os valores são `0x87` e zero. Os bits de portas fora dessa fatia e de CCM são recusados, preservando estado/efeitos. O perfil cobre A/B/C/H; registradores de outras portas não são aprovados por esse teste. Os defaults F405 continuam exigindo CCM, como antes.

A primeira tentativa e os diagnósticos GDB ficam na evidência. A exceção inicial identifica `unsupported checked RCC clock/peripheral change`; uma asserção posterior do teste terminava o worker sem tratamento. O harness passou a capturar falhas dos seus checkpoints, pausar, encerrar no owner e reportar o erro. Essa falha não foi convertida em aceite de hardware.

## Firmware e verificação

`st_f411_core.S` é firmware próprio: usa o topo da SRAM, configura gates RCC, PA0/EXTI0/NVIC, espera em WFI e atende duas bordas externas. O handler registra IPSR/entrada na SRAM e conduz PC13 para alto/baixo. A Session real contém fonte, resistor, terra e os pinos elétricos da MCU. Uma variação de entrada desfeita no mesmo instante aceito não pode gerar IRQ.

A campanha passou 24 casos com assinatura de boot, dois atendimentos com IPSR 22, níveis de PC13 acima de 3 V/depois abaixo de 0,1 V e liberação da memória no encerramento. O mesmo firmware roda pelo caminho exclusivo e por um grupo de um core no serviço. Os fixtures GPIO/EXTI existentes também são recompilados com stack no topo da SRAM F411 e exercitam o descritor novo. Todos usam fatores `1`, `1.5`, `2`, `2.5`, `3` e Livre (`0`), exigindo os mesmos valores e checkpoints virtuais.

[Manifesto](execucao/r03-f411-slice/manifesto.json) e [evidência textual](execucao/r03-f411-slice/evidence.zip) registram a matriz, fontes congeladas, comandos e hashes. O Core foi compilado em diretório novo, com 120 tarefas e MSVC. O provedor ARM é o mesmo artefato verificado no marco de idle; a mudança desta fatia está no descritor, IP RCC e composição do Core, sem reconstrução nativa. A regressão passou firmware RCC F405 real e os testes C de RCC fixo/clock/limites, respectivamente com 261, 4.195 e 667.491 verificações. O executável instalado e os demais artefatos protegidos permanecem intactos.

Reprodução: `test_f411_slice.py --help`, usando saída nova, provedor aceito, descritor F405 de referência, dependências locais e toolchain ARM. `collect_f411_slice.py` confere fontes, inputs e a regeneração do descritor antes de publicar. Fontes de terceiros e binários não entram no ZIP público.

## Limites e sequência

Isso inicia R03; não certifica uma Black Pill completa ou uma revisão WeAct. A fatia não fornece boot ROM/option bytes de fábrica, programação de flash, bit-band, PLL/HSE, HAL/Arduino F411, AF/timers/UART/DMA/USB nem todos os registradores do chip. O perfil do serviço continua em clock fixo; a aceleração de parede não altera a frequência simulada de reset.

O ganho é executar firmware F411 próprio com mapa, pacote e ausência de CCM explícitos, usando o circuito real. O custo é manter capacidades finitas e rejeitar acessos fora delas. Não há medição nova de throughput, IRQ a 100 kHz, fidelidade física ou vazão sustentada de fatores. Permanecem os gates R01/R02/R04–R10, incluindo Xtensa, AVR, SAM3X, gráficos/FPGA/CLP/áudio, lifecycle, distribuição e soak do objetivo integral.
