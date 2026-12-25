# Timer2 síncrono do Uno no Core — R07 parcial

O ATmega328P recebe um modelo próprio de Timer2 com contador, comparadores,
flags e IRQs. Seu prescaler é separado do domínio Timer0/1: os divisores
incluem /32 e /128, além de /1,/8,/64,/256,/1024. O perfil permite executar
a configuração Timer2 feita pelo startup Arduino original e programas
próprios com ISR no circuito. A auditoria integral permanece aberta.

## Capacidades e fronteiras

| Recurso | Perfil implementado |
|---|---|
| modo 0 | normal, contador de 8 bits |
| modo 1 | phase-correct interno, TOP=255 |
| modo 2 | CTC por OCR2A |
| modo 3 | fast PWM interno, TOP=255 |
| modo 7 | fast PWM interno, TOP=OCR2A |
| clock | síncrono interno, sete divisores; prescaler livre com CS=0 |
| controle | OCR com buffer, TCNT suprime compare seguinte, flags W1C |
| IRQ | overflow/compare A/B, vetores 9/7/8, linhas 8/6/7 sem reset |
| GTCCR | PSRASY/TSM; integração transacional com PSRSYNC de Timer0/1 |

O mapa nativo usa TCCR2A/B, TCNT2 e OCR2A/B em 0xb0–0xb4, ASSR em 0xb6,
TIFR2 em 0x37 e TIMSK2 em 0x70. O byte reservado 0xb5 é recusado. ASSR
no clock síncrono lê zero, incluindo os bits busy; AS2/EXCLK são recusados
antes de efetivar tempo ou estado. Não há oscilador assíncrono simulado.
COM/saídas OC nos pads, modo 5 de phase-correct com TOP variável e power
reduction permanecem pendentes. A recusa é política explícita do perfil,
não apresentada como uma exceção do silício.

Em phase-correct, o OCR pendente passa a ativo ao atingir TOP; o comparador
anterior é conservado por uma borda e TOV surge ao atingir BOTTOM. Fast
PWM transfere OCR e publica TOV em TOP→BOTTOM. A supressão do compare
após escrever TCNT não suprime a borda TOP do fast PWM. Esses instantes
definem o modelo digital ensaiado; comparação física do barramento e PWM
elétrico continuam abertos.

Referência: [datasheet ATmega328P, capítulos 16 e 17](https://www.microchip.com/content/dam/mchp/documents/MCU08/ProductDocuments/DataSheets/Atmel-7810-Automotive-Microcontrollers-ATmega328P_Datasheet.pdf).
Headers originais da toolchain ficam identificados por hash, sem publicar
seus corpos. Os fontes novos são próprios, com SPDX GPL-3.0-or-later.

## Core e tempo virtual

Uno passa a 12 regiões/dez fontes de IRQ. Leonardo conserva 14/13, com
Timer3 em seu perfil específico. As regiões Timer2 têm índices 6/7/8,
e o mapa lógico dos pads mantém seus nomes existentes.

A escrita de GTCCR prepara cópias dos três timers e só efetiva o conjunto
após validar todos. No Uno, PSRSYNC atua em Timer0/1, enquanto PSRASY atua
somente em Timer2; TSM permite manter os resets solicitados. A leitura
reúne os bits dos dois domínios. Deadline, wakeup e amostragem avançam os
modelos no mesmo relógio local de 16 MHz, com origem por época. Aceitar uma
IRQ limpa somente a fonte correspondente. O perfil Leonardo continua
recusando PSRASY, pois seu Timer4 ainda está ausente.

O avanço de Timer2 percorre somente um número limitado de órbitas de até
510 clocks, pulando repetições estáveis. O deadline é puro e usa no máximo
1.533 passos do modelo para cobrir transientes/buffer e órbita estável.
Assim, o custo não cresce com toda a duração virtual de uma janela longa.
O estado e o agendamento adicionais têm custo ainda não medido em throughput.

## Oráculos e falhas conservadas

O oráculo usa fórmulas fechadas para o contador e acumula as flags numa
linha de tempo separada do algoritmo de salto por órbitas. Cada compilador
passou por 62.720 combinações de modo/divisor/início/duração, 8.960 deadlines
e 8.960 partições de avanço até UINT64_MAX. Também verifica buffer em TOP,
TOP zero/um no fast PWM, W1C, máscara, cada vetor, PSRASY/TSM, limites de
tempo e falhas atômicas de recurso/endereçamento.

O primeiro smoke não tinha o prefixo de runtime GCC no PATH. A compilação
seguinte com `-Werror` detectou indentação ambígua antes de `break`; foi
corrigida antes da campanha. Um controle com IRQ A/B trocadas sobreviveu
ao oráculo inicial: usar o mesmo byte para W1C e máscara não deixava flags
ativas. O teste passou a restaurar flags antes da verificação independente
de máscara/vetores. O modelo não foi alterado para contornar esse controle.
Os fontes e resultados dessas tentativas ficam preservados.

Os oito defeitos por compilador precisam compilar com `-Werror` ou `/WX`
e ser rejeitados: divisor /32, divisor /128, reset PSRASY, TOP de phase-correct,
TOP fast PWM indevidamente bloqueado, vetores trocados, clock assíncrono
silenciosamente aceito e deadline sem fase. Passaram 16 controles e 79/79
testes Engine por compilador.

## Campanha de circuito

Os clientes são construídos pelo CMake do Core em cópias dos builds aceitos
na campanha Timer3. Objetos, fontes alterados e comandos são identificados
por hash; adaptador, Timer2 e clientes modificados são compilados pelo
grafo normal. Não é rebuild independente do produto. Compilações têm até
dois jobs, uma fase por vez; testes nativos são sequenciais.

O contrato Timer2 e três células curtas da matriz precedem as regressões.
O assembly próprio usa /32, ISR real, RAM, leitura de TCNT e PB5 num circuito
com resistor de 1 kohm. A matriz nova cruza dois hosts, dois providers,
sete configurações de taxa e duas origens nos três modos abaixo:

| Cenário | Primeira flag, ciclos | Período, ciclos | IRQs/época |
|---|---:|---:|---:|
| normal, TCNT=0xf0 | 512 | 8192 | 5 |
| phase-correct, TOP=255 | 16320 | 16320 | 5 |
| CTC, OCR2A=0x23 | 1152 | 1152 | 5 |

São 168 processos/336 épocas Timer2, com 1/1,5/2/2,5/3/Livre e troca
1→3→Livre. As observações exigem o instante de incremento da ISR, tensão
sob carga, retirada dos leases e unload da DLL após Stop. As origens são
zero e 1.000.000.000.003 ns; cada processo usa duas épocas.

As regressões selecionadas incluem 24 processos Timer1 (Livre, provider
correspondente ao host, três modos, dois modelos e duas origens), 24 Timer3
(Livre, ambos os providers, três modos e duas origens), 60 de relógio C,
oito de construtores, quatro GPIO, 16 Timer0 e seis contratos anteriores.
Isso soma 272 épocas de circuito anterior. As matrizes anteriores completas
Timer1/Timer3 não são repetidas nesta campanha. Com dois contratos Timer2
e quatro probes diagnósticos, passaram os 316 cenários, sem alegar aceite
do framework completo ou de todos os modos/recursos do chip.

Os dois builds concluíram em 17 etapas cada. Dos objetos dos builds de
referência, 122/127 GCC e 121/130 MSVC conservaram os bytes. Os grafos finais
têm 129/132 objetos, incluindo auxiliares de configuração; esses números
não medem completude do produto. Não foram reutilizadas execuções de uma
campanha anterior. As três células curtas iniciais são as próprias células
correspondentes da matriz desta mesma rodada, com comando e log conferidos.

Os dois probes do SDK preservado concordaram: Uno avançou de PC 554,
ciclo 110, Timer2B (0xb1), para PC 574, ciclo 120, ADCSRA (0x7a). Leonardo
continua em PC 1984, ciclo 1149, Timer4B (0xc1). Os resultados do sketch
ainda não foram escritos. O ADC passa a ser o próximo gate observado no
Uno; o startup completo continua não aceito.

[Manifesto e evidência textual](execucao/r07-avr-timer2-core/manifesto.json)
conservam fontes próprios, comandos e resultados sem binários, corpos do
SDK ou logs privados do PC. Não há ganho de throughput demonstrado.

Timer4 do Leonardo, modo 5/clock assíncrono/OC físico do Timer2, demais
periféricos/ISA/startup/corpus Arduino, placas e fidelidade física,
distribuição/CI/licenças, lifecycle global, soak/RSS, IRQ100k e velocidades
globais FPGA/CLP/gráficos/áudio permanecem abertos.
