# periph/

Núcleos funcionais dos periféricos (etapas 9 e 10): o comportamento comum a vários fabricantes (o quadro de uma UART, os bits de
um SPI, o plano de um DMA, a conversão de um ADC), sem registradores. Os registradores ficam em `../ip/`.

Não forçar o compartilhamento: quando duas IPs diferem no comportamento, cada uma tem o seu núcleo.
