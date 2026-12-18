# signal/

O LQEMU Signal Engine (etapa 7): como o que um periférico faz chega ao circuito e aos instrumentos.

Um sinal é publicado na forma mais compacta que satisfaz quem o observa: estado, transição, byte, quadro, transação, buffer, bloco,
forma de onda, função do tempo ou plano de transferência. Ligar um osciloscópio ou um analisador lógico muda só a forma de entregar,
nunca o que o firmware vê nem quando. Generaliza o que o LasecSimul já faz: SPI em bytes quando ninguém olha as bordas
(documentos 81–83), lotes de UART e I2C, a descrição da onda do PWM (documento 79), o DMA planejado (documento 82).

Primeiro componente próprio integrado: `include/lqemu/spi.h` e `src/spi.c`
resolvem quadros síncronos de 32 bits, polaridade de CS, mudanças de seleção e
respostas combinadas, sem alocação, trava ou alteração de tempo. A ordem dos
alvos pertence ao chamador. A combinação OR preserva o contrato do barramento
SSI anterior; não é uma modelagem elétrica de contenção.

`../integration/qemu-static/ssi.c` liga essas regras aos dispositivos existentes
e substitui o fonte incompatível do SSI na DLL de desenvolvimento. O teste
independente cobre polaridades/raw, 256 combinações de seleção e mudanças de CS.
Contratos reais QOM foram conferidos com o SSI anterior e o próprio, além de
firmwares SPI e diferenciais de duas placas. Isso não conclui a etapa 7:
faltam representações de sinais, temporização, observadores e os demais protocolos.

## Quadros UART com tempo virtual racional

`include/lqemu/uart.h` e `src/uart.c` representam uma transmissão UART como
dados, formato e origem racional do relógio. Suportam 5–9 bits LSB-first,
paridade nenhuma/par/ímpar, linha invertida e 0,5/1/1,5/2 bits de parada. O cursor
avança em meios bits e conserva a fase entre quadros; os instantes públicos
são arredondados para o primeiro ps que não antecede a borda exata.

Sem instrumento, o consumidor utiliza o quadro e seu instante de conclusão.
Um instrumento pode consultar o nível ou materializar somente as transições,
sem mudar o quadro, o relógio ou o instante de conclusão. O motor não aloca,
não cria eventos por bit e não consulta o relógio do hospedeiro. A velocidade
de 1,00×–3,00× pertence ao ritmo externo; não altera os timestamps UART.

`uart_signal_test` cobre 23.808 quadros de todas as combinações de formato e
dados suportadas, equivalência entre nível e bordas, observação com eventos
na fila própria, 100 mil quadros consecutivos a 115.200 baud e falhas atômicas.
Também confere um período racional derivado de divisor e origem não zero.

`../integration/qemu-static/stage_uart.py` liga experimentalmente o motor ao
início de transmissão da USART STM32. `LASECSIMUL_LQEMU_UART=rational` usa o
divisor/clock exatos para calcular o prazo do timer TX e conserva a fase dos
quadros consecutivos. `LASECSIMUL_LQEMU_UART_TRACE=<arquivo>` materializa
quadros e transições em JSONL para conferência; sem a variável não há I/O de
instrumentação. O padrão continua com a temporização anterior.

O adaptador STM32 também seleciona esse modo: o fio compartilha o motor C11
para gerar quadros e calcular prazos, e usa o relógio racional nas amostras RX.
O analisador lógico recebe as transições pelos pads existentes do Core.
`mcu_adapter_components` confere 27.648 pares observado/silencioso e RX,
fase entre quadros, mudança de formato/divisor e despacho tardio.

A campanha real `2026-12-18-uart-wire-observer.json` passou 56 comparações,
com/sem analisador, nos três casos de uma placa e no caso de duas placas.
O modo padrão passou em 56 comparações separadas contra a DLL anterior.
`verify_uart.py --adapter ... --observer ...` confere artefatos e cobertura.

O transporte compacto ABI 3.13 só representa períodos inteiros em ns; no modo
racional, TX/RX recusam essa previsão e continuam pelas bordas do circuito.
O fio também usa o cursor racional na duração do break e na cadência de bytes
injetados pelo monitor. Break conserva inversão/fase e não publica byte TX;
o RX o identifica com os erros existentes. Isso ainda não implementa o comando
SBK do STM32. O monitor preserva bytes com FIFO cheio/RX ocupado e reancora
depois de um atraso longo, sem produzir rajada de bytes no mesmo instante.

O firmware `benchmarks/firmware/stm32/uart_paced.c` recebeu seis rajadas de
1.024 bytes por fator solicitado 1/1,5/2/2,5/3, além do modo sem limite. Dados
e flags passaram; a soma de ciclos ficou de -1 a +4 ciclos do oráculo BRR,
contra -980 ciclos repetíveis no modo anterior. Esses resultados verificam
esta recepção UART, sem medir a velocidade efetiva do sistema inteiro.
Evidência em `integration/qemu-static/results/2026-12-18-uart-paced.json`
(caminhos relativos à raiz `engine/`).

Ainda faltam transporte com fase, SBK do STM32, RX com 0,5 stop bit,
mudanças de roteamento/formato durante recepção e contenção.
O modo racional continua experimental: o aceite completo e o benchmark de
1,00×–3,00× permanecem pendentes.
