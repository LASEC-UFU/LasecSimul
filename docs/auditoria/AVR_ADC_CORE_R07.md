# ADC nominal do Uno e analogRead original no Core — R07 parcial

O perfil ATmega328P recebe conversão ADC com relógio, amostragem, publicação
do resultado, bloqueio de bytes e IRQ próprios. PC0–PC5 fornecem a tensão
do último solve elétrico aceito. A entrega continua parcial: ADC do 32U4,
AREF externo, ADC6/7, temperatura, demais triggers e fidelidade analógica
não estão certificados. A auditoria integral permanece ativa.

## Modelo e mapa

O modelo usa códigos nominais de dez bits: `floor(Vin * 1024 / Vref)`, com
saturação em 0–1023. AVCC é fixado em 5 V no perfil; a referência interna
ideal é 1,1 V. Há seleção PC0–PC5, bandgap nominal e GND. A entrada elétrica
é limitada a 0–5 V e arredondada ao microvolt antes da conversão. Offset,
ruído, impedância/capacitor de amostragem, settling de referência e resolução
física em clocks altos continuam fora da certificação. Aceitar os seletores
/2…/128 não garante dez bits de precisão física em todas essas frequências.
O circuito principal usa /128, ou 125 kHz de clock ADC.

| Recurso | Endereço no espaço de dados AVR |
|---|---|
| ADCL / ADCH | 0x78 / 0x79 |
| ADCSRA / ADCSRB | 0x7a / 0x7b |
| ADMUX | 0x7c |
| reservado | 0x7d, recusado |
| DIDR0 | 0x7e |

O prescaler começa em ADEN e continua enquanto o ADC estiver habilitado.
ADPS=0/1 selecionam /2; os demais seletores chegam a /128. ADSC agenda o
início na próxima borda ADC. Na primeira conversão, amostragem e conclusão
ocorrem 13,5 e 25 clocks depois dessa borda; nas seguintes, 1,5 e 13.
Desabilitar ADEN cancela o trabalho, zera a fase e restaura a condição fria.
Uma mudança efetiva de divisor durante conversão é recusada pelo perfil.
O divisor começa baixo: sua primeira subida ocorre após meio período desde
ADEN, e as demais subidas repetem-se a cada período completo. A equação do
oráculo enumera essas bordas separadamente do cálculo de fase do modelo.

MUX/referência são capturados na borda de início. ADLAR altera imediatamente
o formato das leituras. Ler ADCL bloqueia a atualização dos dois bytes;
conversões que terminam nesse intervalo perdem o dado novo, mas publicam
ADIF. Ler ADCH desbloqueia, sem publicar um resultado adiado. ADIF é W1C;
ADIE controla a linha 20, vetor ADC 21 com reset excluído na API. O aceite
da CPU limpa somente ADIF. DIDR0 zera o readback digital de PC0–PC5 e
preserva a medição analógica.

ADATE com ADTS=0 permite free-running: a conversão seguinte começa na
conclusão da anterior, independentemente de ADIF. Com entradas e configuração
constantes, o avanço pula períodos completos sem iterar por toda a duração.
Start/sample/finish têm deadlines distintos. AREF pode permanecer no estado
de configuração reset, mas iniciar uma conversão com referência externa
ausente é recusado. Auto triggers externos, ACME e power reduction continuam
ausentes. Recusas do perfil não são apresentadas como exceções do silício.

Referência de registradores e tempos: [datasheet ATmega328P, capítulo 23](https://ww1.microchip.com/downloads/en/DeviceDoc/Atmel-7810-Automotive-Microcontrollers-ATmega328P_Datasheet.pdf).
O modelo novo é próprio, com SPDX GPL-3.0-or-later. O timing digital segue
o perfil ensaiado; falta comparação de fase física em bancada.

## Integração elétrica e épocas

Uno passa a 13 regiões/11 fontes de IRQ; Leonardo conserva 14/13. A região
ADC é `ModuleKind::Adc`, índice zero; os índices dos timers anteriores são
conservados. O adaptador armazena tensões aceitas separadas dos níveis
digitais. Uma entrada aceita precede a amostragem ainda não processada no
mesmo instante. O batch GPIO conserva sua política anterior de descartar
valores com stamp futuro; mudanças programadas usam eventos do Scheduler.

ADC e timers usam ciclos locais de 16 MHz, com nova origem em cada época.
A amostragem de IRQ prepara o ADC antes de efetivar os avanços dos timers,
evitando commit parcial diante de um tempo ADC inválido. Stop retira leases
e callbacks de CPU; os ensaios exigem unload da DLL e novo estado em Start.
Isso não encerra os gates globais de lifecycle das outras arquiteturas.

## Oráculos e controles

Por compilador, o teste C executa 98.304 casos de código (seis canais,
duas referências, oito seletores e 1.024 bins), 864 tempos de conversões
normais, 4.096 lados de limiar em microvolts e 16 partições de free-running
até UINT64_MAX–1. A tensão muda na amostragem e logo depois dela, para
exigir retenção do valor correto. Há testes de byte lock com descarte,
alinhamento, latch de MUX na borda, W1C/máscara independentes, cancelamento,
endereços/recursos ausentes e falhas atômicas de tempo.

Dez defeitos por compilador precisam compilar com `-Werror`/`/WX` e ser
rejeitados: amostra zero, duração inicial curta, duração normal longa,
sobrescrita de dado bloqueado, publicação adiada indevida, máscara IRQ
ignorada, W1C ignorado, início sem fase, primeira subida atrasada por um
período inteiro e free-running dependente de ADIF. Passaram 20 controles
e 80/80 testes Engine por compilador. Também são ensaiadas as quatro
combinações bandgap/GND e referência, e a troca ADPS=0→1 sem mudar /2.

O MSVC inicialmente recusou casts de constantes complementadas para byte
sob `/WX`. Foram substituídos por máscaras explícitas 0xbf/0xef, e a rodada
completa foi repetida. Os fontes e logs da tentativa anterior são preservados.

Uma primeira campanha Core de 424 cenários passou com a convenção inicial
de primeira borda após um período inteiro. A revisão do divisor baixo e da
figura 23-4 identificou o desalinhamento: a primeira subida pertence a meio
período. Modelo, oráculos e tempos Core foram corrigidos, e a campanha
inteira foi repetida, com 424 cenários aprovados. A rodada anterior é preservada como superada, sem
receber aceite para os tempos corrigidos. A verificação física permanece
aberta, inclusive quanto à fase de barramento das escritas da CPU.

O contrato Core verifica início em 71, amostragem em 1799 e conclusão em
3271 ciclos, entrada aceita exatamente na amostragem, DIDR0, byte lock com
perda real do novo dado, IRQ ADC e Timer0 simultâneas, aceite independente,
largura de byte, recursos ausentes e reset por época.

## Firmware, circuito e biblioteca original

O assembly próprio usa PC0 por um divisor de 100 ohms/1 kohm, fonte de
5 V e PB5 com carga de 1 kohm. ADEN/ADSC são escritos no ciclo 16; a
primeira borda ADC é 80, a amostragem 1808 e a conclusão/IRQ 3280. Em
free-running, o período seguinte é 1664 ciclos. O firmware lê ADCL/ADCH,
guarda cada resultado em RAM, lê PINC com DIDR0 e alterna PB5 na ISR.

Três cenários mantêm a fonte ou a mudam para 2 V um ciclo antes/depois da
primeira amostragem. O código inicial precisa ser 372/930 conforme o lado
da borda; depois da mudança, os próximos códigos são 372. Sem mudança,
todos são 930. São cinco IRQs por época free-running, uma no single.

O primeiro oráculo elétrico omitiu a carga de entrada de 10 Mohms que
`McuComponent::stamp()` já aplica aos GPIOs sem pull. O diagnóstico mediu
1,818165 V em vez de 1,818182 V. O valor esperado passou a usar
`Vfonte / (1 + 100 * (1/1000 + 1/1e7))`, conservando a tolerância de
10 microvolts e os códigos ADC esperados. O modelo e o circuito não foram
alterados para contornar o teste. As duas tentativas anteriores e seus
fontes são preservadas.

O SDK Arduino AVR 1.8.8, commit `86df345b3cf46754a5db38fb983ec2808ce31303`,
é compilado sem patches, 25 fontes por modelo. O cliente próprio usa CRT
e entrada próprios, com `analogReference(DEFAULT)` e `analogRead(A0…A3)`;
quatro fontes elétricas de 0,5/1,25/2,5/4 V precisam produzir 102/256/512/819.
O Leonardo é compilado pelo mesmo builder, mas esse cliente ADC só é
executado no perfil Uno. Essa composição não usa o main/init/USB do framework
completo e não recebe aceite de startup Arduino.

A matriz livre ADC cruza dois hosts, dois providers, sete taxas, duas
origens e três cenários de tensão: 168 processos. Single cobre o subconjunto
declarado de 24 processos; analogRead, 56. Cada processo tem duas épocas:
384 épocas de circuito ADC e 112 de biblioteca original. Taxas são
1/1,5/2/2,5/3/Livre e troca 1→3→Livre. Conferem-se RAM, instantes da ISR,
retenção da amostra, tensão sob carga, leases e unload.

As regressões selecionadas somam 320 épocas: 24 processos de cada Timer1/2/3
em Livre, 16 Timer0, quatro GPIO, 60 de relógio C e oito de construtores.
Há oito contratos anteriores, dois contratos ADC, dois probes da biblioteca
e quatro probes do startup preservado. Não é repetição das matrizes antigas
inteiras. A campanha final passou nos 424 cenários declarados.

Os clientes são construídos pelo CMake em cópias dos builds aceitos; fases
de diagnóstico posteriores copiam os builds desta campanha após conferir
os deltas permitidos: testes, runner e, na correção de fase, modelo ADC.
Os objetos e deltas ficam identificados por hash. Na repetição final foram
preservados 130 de 133 objetos GCC e 128 de 136 MSVC. A lista de objetos
alterados fica no manifesto; ambos recompilaram o modelo ADC e os dois
clientes cujos tempos foram corrigidos. Isso não implica recompilar todos
os clientes ou o adaptador em cada fase; os executáveis finais foram
executados novamente, sem importar resultados de outra campanha.
Não é rebuild independente do produto. Compilações usam até dois jobs,
uma fase por vez; testes nativos são sequenciais.
Os comandos Core registram início UTC e duração para permitir correlação
com a monitoração local do PC, cujos logs privados não entram na evidência.

GCC e MSVC concordam nos próximos gates do startup original preservado:
Uno em UCSR0B, endereço 0xc1, PC 614, ciclo 140; Leonardo em TCCR4B,
endereço 0xc1, PC 1984, ciclo 1149. O Uno atravessou a configuração ADCSRA
antes recusada no ciclo 120. A imagem original não foi alterada e nenhum
dos dois startups completos recebe aceite.

[Manifesto e evidência textual](execucao/r07-avr-adc-core/manifesto.json)
conservam fontes próprios e logs, sem cópia do SDK, binários ou logs privados
do PC. Não foi demonstrado ganho de throughput; o estado e a agenda ADC
acrescentam custo ainda não quantificado.

UART/startup completo do Uno, Timer4 do Leonardo, demais recursos ADC e
periféricos/ISA/corpus, placas e fidelidade física, distribuição/CI/licenças,
lifecycle global, soak/RSS, IRQ100k e velocidades globais FPGA/CLP/gráficos/
áudio permanecem abertos.
