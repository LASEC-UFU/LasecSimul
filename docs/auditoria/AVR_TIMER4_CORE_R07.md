# Timer4 síncrono do Leonardo e espaço I/O AVR — R07 parcial

O Leonardo recebe contador Timer4 de dez bits, TC4H compartilhado, buffers,
prescaler e quatro IRQs próprios. O perfil usa clock síncrono de 16 MHz e
uma agenda de meios ciclos para a sincronização dos registradores. Não é
aceite do Timer4 completo, PLL, saídas complementares, dead time ou placa.
A auditoria integral permanece ativa.

## Contrato digital do Timer4

O modelo próprio `engine/cpu/avr/timer4.c/.h`, GPL-3.0-or-later, oferece
contador normal, fast PWM e phase/frequency-correct no domínio de contador,
comparadores e buffers. COM/pads continuam recusados. TOP vem de OCR4C,
inicia em 255 e aceita 3–1023; escritas menores que três são limitadas a três.
Os quinze seletores de clock cobrem /1, /2, /4, …, /16384. O prescaler é
independente dos timers 0/1/3, mantém fase quando parado e tem reset PSR4
sem zerar o contador. O bit PSR4 lê zero.

| Recurso | Endereço de dados AVR |
|---|---|
| TIFR4 | 0x39 |
| TIMSK4 | 0x72 |
| TCNT4 / TC4H | 0xbe / 0xbf |
| TCCR4A/B/C/D/E | 0xc0–0xc4 |
| OCR4A/B/C/D | 0xcf–0xd2 |
| DT4 | 0xd4, apenas valor inativo zero |

TC4H serve aos cinco registradores de dez bits. O acesso ao low captura
ou efetiva a palavra inteira; o high persiste e pode ser reutilizado.
Leituras de OCR capturam seu high, também alterando o TEMP usado pelo
acesso seguinte. TCNT escrito força direção crescente e suprime o próximo
compare. Um valor acima de TOP passa pela volta de dez bits antes de
reencontrar a faixa periódica; não é limitado artificialmente a TOP.

O perfil seleciona contagem/buffering PWM quando qualquer PWM4x está
habilitado. Em fast, a troca dos buffers ocorre na passagem TOP→BOTTOM;
em phase/frequency-correct, em BOTTOM. TLOCK conserva um conjunto antigo
até a liberação e a próxima fronteira. O readback CPU dos controles e
OCR mostra o valor escrito antes de ele afetar o contador. Em normal, os
valores são imediatos no domínio já sincronizado.

O compare usa a igualdade anterior ao tick e sinaliza a flag no tick
seguinte. Overflow ocorre quando o contador passa a zero. Os bits são
OCF4A=0x40, OCF4B=0x20, OCF4D=0x80 e TOV4=0x04; máscara não altera flag.
W1C e aceite de IRQ limpam somente as fontes correspondentes. As linhas
checked 37/38/39/40 são os vetores nativos 38/39/40/41, sem reset.
Fault protection e seu vetor não são emitidos por esse perfil.

O contrato foi derivado da [documentação ATmega16U4/32U4, capítulo 15](https://ww1.microchip.com/downloads/en/DeviceDoc/Atmel-7766-8-bit-AVR-ATmega16U4-32U4_Datasheet.pdf).
A figura 15-2 distingue os domínios CPU, entrada, contador e saída. O
modelo conserva estados interno e observado, com três meios ciclos de
entrada e três de saída no modo síncrono nominal. Escritas são preservadas
até os dois estados consumi-las. A fila fixa de 16 escritas excede o que
o barramento CPU pode manter nesses três ciclos; tráfego sintético que a
excede é recusado atomicamente. Não há alocação ou tempo de parede no modelo.

A fase nominal assume bordas internas na metade descendente de CK a
partir da época. Prioridade de coincidências, fases isoladas de TC4H,
sincronizador e latências físicas ainda exigem oráculo de bancada. Os
ensaios de TC4H certificam a coerência das palavras nos acessos low/high
declarados; não certificam toda intercalação física possível. PLL/PCK,
mudança de clock, COM/OC físico, PWM6, enhanced de 11 bits, dead time,
inversão, fault protection e power reduction permanecem ausentes/recusados.

## Mapper do provider

A primeira execução nativa parou antes do firmware: `checked MCU startup
failed: -28`. O contrato direto já havia passado em duas épocas. A causa
foi o limite de 16 janelas MMIO no provider anterior; o Leonardo passou a
declarar 18 regiões. Essa falha e os fontes são preservados.

O provider agora representa o espaço I/O AVRe de 0x20 a 0xff por 224 bytes
de permissões. Isso remove o limite por número de janelas e a busca linear
por intervalo, sem liberar acessos ausentes, sobrepostos ou executáveis.
Uma solicitação com sobreposição é verificada inteira antes de escrever
permissões. Flash/SRAM, aliases internos, reset, ownership, reentrada e
callbacks conservam seus contratos; a ABI permanece v2/step v1.

O teste cria 224 janelas separadas, alternando permissões somente leitura,
somente escrita e ambas. Confere 442 tentativas de acesso por suíte, com
callback somente quando autorizado, falha sem instrução/ciclo retirado e
reset para recuperação. SP/SREG, que precedem MMIO na CPU, são excluídos
dessas tentativas. Uma sobreposição começa em um byte ainda livre e precisa
deixá-lo livre após a recusa. São oito suítes por compilador: dois modelos,
rotas estáticas e três loads/closes/unloads por rota DLL.

Dois defeitos novos precisam compilar e falhar: ignorar a máscara R/W e
reservar parcialmente um prefixo antes de detectar uma sobreposição.
Somados aos anteriores, passaram 24 controles checked por GCC/MSVC. Os
83/83 testes Engine por compilador passaram. Os logs internos do CTest,
com as oito mensagens de cobertura, integram a evidência. Não foi medido
ganho de throughput com o mapper; rapidez do lookup não prova ganho global.

## Oráculos e firmware

O teste C do Timer4 executa 324.000 verificações de timeline e 1.024 casos
de TEMP por compilador. A referência enumera bordas como `2*div*k–1` em
meios ciclos, usa resto inteiro e reflexão triangular para os contadores
e calcula o atraso de observação separadamente do modelo. Cruza três
modos, quinze divisores e TOP 3/255/511/1023. Inclui máscaras, ACK/W1C,
clamp, supressão de compare, PSR sem zerar contador, parada/reinício,
forçar subida após escrita enquanto desce, buffering/TLOCK, valores acima
de TOP, overflow/recusas atômicas e nove partições até UINT64_MAX–1.

O primeiro oráculo escolhia a borda coincidente com a entrada do controle
no divisor /2. O diagnóstico mostrou normal, TOP 3, primeira amostra:
esperado 1 e observado 0. A enumeração passou a escolher a primeira borda
estritamente posterior ao latch do controle. O modelo não foi alterado
para aceitar essa expectativa; tentativa e diagnóstico são preservados.

Dez defeitos por compilador foram compilados com Werror/WX e rejeitados:
atrasos de entrada/saída perdidos, high perdido, contador de oito bits,
máscara ignorada, ACK da primeira fonte em vez da escolhida, PSR zerando
contador, lock ignorado, direção não restaurada e compare não suprimido.
Passaram os 20 controles Timer4.

No Core, o Leonardo tem 18 regiões/17 IRQs; Uno mantém 14/14. T4 usa índices
Timer 9–12, sem mudar os anteriores. A conversão racional de meios ciclos
preserva quartos de ns na fase antes de aplicar ceil ao timestamp do Core.
O avanço dos timers é preparado antes de commit, e a nova época reinicia
contador/pipeline/fase. O contrato verifica atraso, TC4H, quatro fontes,
ACK, largura e recusas sem consumir o futuro, além de T4 avançando com o
prescaler Timer0/1/3 em TSM. Não acrescenta rota PSRASY/GTCCR para o Timer4.

O firmware próprio usa TOP 511, /64, TC4H real e uma das quatro ISRs por
perfil. Armazena as leituras TCNT4 low/high, verifica a flag após ACK e
alterna PB5 com carga de 1 kohm. Há cinco IRQs por época e duas épocas.
Os tempos abaixo foram calculados da sequência de instruções e do contrato
de entrada/clock/saída, e conferidos na execução nativa.

| Perfil | Primeira flag, ciclos CPU | Período, ciclos | Palavra lida |
|---|---:|---:|---:|
| normal, overflow | 32813 | 32768 | 0 |
| fast, compare A | 16557 | 32768 | 258 |
| phase/frequency, compare D no TOP | 32813 | 65408 | 510 |
| normal, compare B | 19309 | 32768 | 301 |

## Campanha e fronteira Arduino

A campanha final aprovou 822 cenários e 1.608 épocas: 224 processos Timer4/448 épocas nos
dois hosts, dois providers, quatro perfis, sete taxas e duas origens; dois
contratos novos/quatro épocas; e a matriz imediata USART anterior inteira,
com 596 cenários e 1156 épocas. Taxas: 1/1,5/2/2,5/3/Livre e troca
1→3→Livre. As matrizes históricas completas de timers/ARM/Xtensa não são
repetidas por essa composição. Campanha final Core aprovada.

A imagem Arduino original do Leonardo é conservada por hash, sem patches
no SDK. O probe passa da recusa TCCR4B no PC 1984/ciclo 1149 para ADCSRA,
0x7a, PC 2044/ciclo 1179. ADC do 32U4 ainda está ausente; os resultados
do sketch continuam 165/165 e setup não recebe aceite. Uno conserva o
ensaio digital de main/init originais, duas escritas, 1/0, ciclo 510.
Isso não certifica framework, USB, placas ou corpus Arduino completos.

Os builds são cópias privadas dos aceitos, conferidas por hash. A fase
nativa inicial compilou modelo/adaptador/clientes; a mudança seguinte
recompilou o provider com o mapper novo e repetiu os testes. Os objetos
Core preservados/alterados ficam no manifesto. Não é reconstrução
independente do produto. Máximo de dois jobs, compilações e testes nativos
sequenciais. UTC/duração dos comandos permitem correlação local com os
registros privados do PC, que não são publicados.

Na composição final, o GCC preservou os 140 objetos da fase inicial; o
MSVC preservou 139 de 143. Cada grafo fez 17 passos de build. O modelo,
adaptador e clientes já haviam sido compilados na fase inicial; esses
números não significam que todos foram recompilados após corrigir o mapper.

O primeiro fechamento da matriz encontrou 820 cenários aprovados e
1.608 épocas, mas recusou o relatório porque dois probes de biblioteca
herdados tinham prefixo `regression-` e foram pulados pela seleção do host.
A correção é no runner, sem mudar modelo, provider ou clientes. A retomada
confere fontes, objetos, comandos e hashes dos logs, conserva a versão
anterior do runner e executa os dois probes ausentes. Os 820 resultados
anteriores são reutilizados dentro da campanha e identificados como tal;
não são apresentados como novas execuções após a correção.

[Manifesto e evidência textual](execucao/r07-avr-timer4-core/manifesto.json)
preservam fontes próprios, logs, deltas e tentativas, sem SDK,
binários, PDFs/imagens do datasheet ou logs privados do PC. Não houve
medição de ganho de throughput; contador, sincronização e nova agenda
acrescentam custos ainda não quantificados.

Os entry points para repetir a composição são os seguintes. Cada output
precisa ser novo; os reports pinados e seus hashes identificam os inputs.
Engine deve terminar antes do Core, para respeitar os dois jobs totais.

```text
python engine/integration/qemu-static/test_avr_timer4_controls.py --output <controles>
python engine/integration/qemu-static/test_avr_loader.py --avr-checked --jobs 2 --output <engine>
python engine/integration/qemu-static/test_avr_timer4_core.py --engine <engine>/report.json --output <core>
python engine/integration/qemu-static/collect_avr_timer4.py --engine <engine>/report.json --controls <controles>/report.json --core <core>/report.json --output <evidencia>
```

Esta execução copiou grafos aceitos com `--reuse-builds` no Engine e
`--build-base` no Core; `--history` conserva as tentativas recusadas. O
runner Core ainda depende dos reports/artefatos da campanha USART anterior.
Esses comandos não substituem o gate de build independente sem scratchpad.

ADC/USART/USB do Leonardo, recursos avançados/saídas do Timer4 e dos
demais IPs, ISA/corpus/placas e fidelidade física, fonte/build/CI/notices/
licenças independentes, lifecycle global, soak/RSS, IRQ100k/causalidade
de 1,71x e velocidades globais FPGA/CLP/gráficos/áudio continuam abertos.
A meta integral continua ativa.
