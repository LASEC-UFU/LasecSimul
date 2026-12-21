# ip/

Adaptadores de registradores por versão de IP (etapas 9 e 10): `st-usart-v1`, `st-spi-v1`, `st-dma-v2`, `esp32-uart`, ...
Cada um traduz os registradores do fabricante (W1C, RC, campos reservados, larguras) para o núcleo funcional de `../periph/`.
O que vale entre chips é a versão da IP, não o fabricante: um chip novo com IPs conhecidas não pede código novo.

Os modelos próprios atuais incluem GPIO, SYSCFG/EXTI, RCC e o subconjunto
contador/update dos timers STM32. `st_timer` cobre 16/32 bits, PSC/ARR,
UG/URS/UDIS/OPM, gates/resets e IRQ por nível; captura/comparação/PWM, clocks
externos, TRGO e DMA continuam pendentes. O perfil experimental
`stm32f405-timers.xml` seleciona TIM2/TIM3 e deriva o clock de APB pelo RCC.
O registro de integração e evidências está em `docs/85-lqemu-etapas.md` na raiz.
