# chips/

Os descritores XML dos microcontroladores (etapa 5) e o esquema que os valida (`schema/`). O XML liga comportamentos que existem
em código: CPU, memória, versões de IP, endereços, IRQs, DMA, pinos e clocks. Herança e composição: `stm32f405.xml` herda de
`stm32f4.xml`, que herda de `stm32.xml` e `cortex-m4f.xml`.

O XML é convertido antes da execução numa estrutura binária; nada lê XML enquanto o firmware roda.
Primeiro o STM32F405 (o mesmo chip do QEMU de referência), depois o STM32F401 sem código novo (etapa 11).

Já existem os quatro XMLs dessa hierarquia, o esquema `schema/chip.xsd`, o
compilador `../tools/compile_chip.py` e o leitor C em `include/lqemu/chip.h`.
A imagem usa os [formatos binários 1/2/3](FORMAT.md), com v2 ainda padrão para
integrações existentes e v3 explícito para topologia de prioridade da CPU.
`lqemu/chip_cpu.h` copia metadados de construção para armazenamento próprio;
não retém XML nem ponteiros da imagem. `snapshot_stm32f405.py` recupera
as ligações da máquina de referência e do adaptador, com teste de reprodução.
O inventário de registradores e a importação de SVD ainda faltam; a geração
de metadados não instancia o chip nem substitui a infraestrutura do QEMU.

O perfil [sam3x8e-core.xml](sam3x8e-core.xml) acrescenta CPU Cortex-M3 e
armazenamento para o início de R08. Ele não herda os periféricos STM32:
usa Flash em 0x00080000, boot Flash preselecionado e a janela SRAM
contígua do SAM3X8E, com clock nominal fixo de 4 MHz. PMC/PIO/PDC, ROM,
espelhos SRAM, placa e corpus Arduino Due continuam separados desse perfil.
