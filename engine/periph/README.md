# periph/

Núcleos funcionais dos periféricos (etapas 9 e 10): o comportamento comum a vários fabricantes (o quadro de uma UART, os bits de
um SPI, o plano de um DMA, a conversão de um ADC), sem registradores. Os registradores ficam em `../ip/`.

Não forçar o compartilhamento: quando duas IPs diferem no comportamento, cada uma tem o seu núcleo.

`tick_clock` acumula ciclos de entrada de um periférico em fronteiras de ns,
com taxa racional e fase em frações de ciclo preservada nas trocas de clock.
Calcula deadlines sem evento por pulso, ponto flutuante ou tipos de 128 bits.
É usado pelo contador/update STM32 em `../ip/`; gate, PSC e registradores
continuam no modelo da IP. Os limites numéricos são conferidos antes de publicar.
