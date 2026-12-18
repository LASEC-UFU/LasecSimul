# chips/

Os descritores XML dos microcontroladores (etapa 5) e o esquema que os valida (`schema/`). O XML liga comportamentos que existem
em código: CPU, memória, versões de IP, endereços, IRQs, DMA, pinos e clocks. Herança e composição: `stm32f405.xml` herda de
`stm32f4.xml`, que herda de `stm32.xml` e `cortex-m4f.xml`.

O XML é convertido antes da execução numa estrutura binária; nada lê XML enquanto o firmware roda.
Primeiro o STM32F405 (o mesmo chip do QEMU de referência), depois o STM32F401 sem código novo (etapa 11).

Já existem os quatro XMLs dessa hierarquia, o esquema `schema/chip.xsd`, o
compilador `../tools/compile_chip.py` e o leitor C em `include/lqemu/chip.h`.
A imagem usa o [formato binário 1](FORMAT.md). `snapshot_stm32f405.py` recupera
as ligações da máquina de referência e do adaptador, com teste de reprodução.
O inventário de registradores e a importação de SVD ainda faltam; a geração
de metadados não instancia o chip nem substitui a infraestrutura do QEMU.
