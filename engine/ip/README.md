# ip/

Adaptadores de registradores por versão de IP (etapas 9 e 10): `st-usart-v1`, `st-spi-v1`, `st-dma-v2`, `esp32-uart`, ...
Cada um traduz os registradores do fabricante (W1C, RC, campos reservados, larguras) para o núcleo funcional de `../periph/`.
O que vale entre chips é a versão da IP, não o fabricante: um chip novo com IPs conhecidas não pede código novo.
