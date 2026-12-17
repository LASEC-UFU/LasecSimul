# chips/

Os descritores XML dos microcontroladores (etapa 5) e o esquema que os valida (`schema/`). O XML liga comportamentos que existem
em código: CPU, memória, versões de IP, endereços, IRQs, DMA, pinos e clocks. Herança e composição: `stm32f405.xml` herda de
`stm32f4.xml`, que herda de `stm32.xml` e `cortex-m4f.xml`.

O XML é convertido antes da execução numa estrutura binária; nada lê XML enquanto o firmware roda.
Primeiro o STM32F405 (o mesmo chip do QEMU de referência), depois o STM32F401 sem código novo (etapa 11).
