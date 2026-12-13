# 72 — ESP32 e circuito: simulação lenta, medição e correção (2026-12-12)

**Classificação:** diagnóstico medido + correção implementada.

Os números são da v0.0.127. A base QEMU 9.2.2 refez o detector de laços e ficou mais rápida: ver a seção Velocidade de
[73-qemu-atualizacao.md](73-qemu-atualizacao.md).

**Pedido:** projetos com ESP32 rodavam abaixo do tempo real, e o problema voltava a cada display ou periférico
novo. O objetivo foi atacar a causa geral: o trabalho repetido dentro do QEMU e a espera de um lado pelo outro.

## 1. Resultado

Velocidade máxima (`--rate=0`, sem limitar ao tempo real) de 12 projetos de aula no servidor (Ryzen 9 5950X). 1,00 é
o tempo real; abaixo disso a simulação atrasa. "Pior" é o segundo mais lento da medição.

| Projeto | v0.0.126 (pior) | Agora (pior) |
|---|---|---|
| II1P04 display OLED (I2C) | 0,63 (0,56) | 4,35 (3,99) |
| II1P06 displays, SPI por hardware | 0,38 (0,01) | 1,82 (1,39) |
| II1P06 displays, SPI por software | 0,51 (0,16) | 1,48 (1,20) |
| II1P07 RMS | 0,28 (0,25) | 1,48 (1,24) |
| II1P08 DSP, filtro anti-aliasing | 0,40 (0,28) | 2,25 (2,13) |
| II1P08 DSP, main1 | 0,48 (0,34) | 4,11 (3,46) |
| II1P12 calibração, pisca-LED | 1,30 (1,26) | 5,51 (5,13) |
| II1P12 calibração | 1,31 (1,22) | 5,58 (4,87) |
| II1P14 prova 2 | parava (*) | 11,1 (11,3) |
| II1T14 FreeRTOS | 0,29 (0,30) | 26,0 (24,2) |
| primeiro projeto | 0,69 (0,64) | 4,50 (3,82) |
| II1P01 pisca-LED | 0,36 (0,00) | 16,7 (15,5) |

(*) Em velocidade máxima a simulação deste projeto travava no começo em 3 de 4 medições; na outra fez 0,30.

O computador de um aluno é 2 a 3 vezes mais lento que este: a folga acima de 1,00 é o que faz o projeto rodar em
tempo real nele.

Para repetir: `node scripts/benchmark-esp32-projects.mjs --rate=0 <projeto.lsproj>=<merged.bin>`. Com `COUNTS=1` ele
também conta o trabalho do Core por segundo simulado.

## 2. Onde o tempo ia

1. **Laços vazios do firmware.** O `loop()` típico dá milhões de voltas testando `millis()` até a hora de agir. Em
   vários projetos isso era mais de 90 % das instruções executadas pelo QEMU.
2. **Passos do Core sem motivo.** Cada despertar de um periférico fechava um passo de tempo e resolvia o circuito,
   mesmo quando nenhum pino ligado ao circuito tinha mudado.
3. **Espera cruzada.** Core e QEMU se acordavam mutuamente a cada evento, e cada despertar custa dezenas de
   microssegundos no Windows.
4. **Conta refeita à toa.** Estado dos 40 pinos, rota dos sinais e tensões eram recalculados a cada chamada.

## 3. O que mudou

**QEMU** (patches 0036, 0037 e 0039, descritos em `devices/qemu-esp32/SOURCE.md`):

- Um detector acha a volta do laço que termina com os mesmos registradores e a mesma memória do começo. As voltas
  seguintes seriam iguais, então o relógio avança por elas sem executá-las. Quando só a hora lida difere, ele acha a
  volta em que o programa faz algo diferente e a executa normalmente.
- Chamadas de destino conhecido viram saltos diretos, e os acessos a registradores ficaram mais curtos.

**Core:**

- `EventQueue`: cada despertar é um temporizador que se rearma. Antes, um prazo substituído ficava na fila e custava
  um passo quando vencia.
- Um despertar que não mexe em nenhum pino ligado ao circuito não fecha o passo nem resolve nada.
- O Core acompanha o ESP32 em blocos de até 10 µs, e cada lado só toca a campainha do outro quando ele está dormindo.
- O adaptador recalcula a rota dos pinos só quando o firmware muda a configuração. As tensões vão ao chip só
  quando mudam.
- Bytes de SPI e I2C que nenhum componente precisa ver borda a borda vão inteiros.

## 4. Como a exatidão foi conferida

O detector não pode mudar o que o programa faz nem quando. `LASECSIMUL_LOOP_SKIP=0` manda o QEMU executar todas as
voltas, e os dois modos foram comparados escrita a escrita, com o instante de cada uma. As escritas são as mesmas,
na mesma ordem; o instante difere assim, depois do boot:

| Projeto | Diferença entre os dois modos |
|---|---|
| FreeRTOS (7,7 s simulados) | 1 µs, não cresce |
| DSP | cerca de 1 µs, não cresce |
| Pisca-LED | até 0,5 µs, não cresce |
| SPI por software | até 95 µs ao longo de milhares de trocas de pino; acerta no próximo `delay` |

Além disso: a bateria de 28 firmwares de teste (`scripts/test-esp32-firmware.mjs`) e os testes do Core.

## 5. Defeitos achados no caminho

- **Travamento num reset:** a vCPU soltava a trava enquanto esperava o Core. Um pedido de parada ou reset nesse
  intervalo se perdia e o ESP32 congelava (visto ao acordar do sono profundo).
- **Entradas atrasadas em computador sem folga:** o ESP32 deveria andar no máximo 1 ms além de uma escrita que o Core
  ainda não tratou, mas esse prazo recomeçava a cada conferência. Com o processador disputado, bytes da UART chegavam
  juntos ao firmware, até 4 ms depois. Agora o prazo conta a partir da escrita.
- **`UART0_RX` e GPIO3 são o mesmo pino físico**, mas eram tratados como dois. O GPIO3 solto podia derrubar a linha, e a
  UART perdia o primeiro caractere recebido.
- **Byte falso na UART:** a entrada escolhida pela matriz de GPIO e a do pino padrão valiam ao mesmo tempo.

## 6. Para investigar uma diferença

| Variável de ambiente do Core | Efeito |
|---|---|
| `LASECSIMUL_LOOP_SKIP=0` | executa todas as voltas dos laços |
| `LASECSIMUL_LOCKSTEP_BATCH_NS=0` | o Core volta a acompanhar o ESP32 evento a evento |
| `LASECSIMUL_LOCKSTEP_TRACE=1` | conta no log as sincronizações e o tempo de espera de cada lado |
| `LASECSIMUL_SPI_BYTE_MODE=bit` | SPI borda a borda |
