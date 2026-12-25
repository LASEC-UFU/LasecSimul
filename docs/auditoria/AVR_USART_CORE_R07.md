# USART0 do Uno, HardwareSerial e operações unárias — R07 parcial

A entrega acrescenta transmissão e recepção assíncronas pelo circuito do
ATmega328P. `HardwareSerial` original usa oito bytes em loopback elétrico;
a imagem anterior do SDK com main/init originais também é ensaiada com a
API digital. O Leonardo continua sem USART própria e bloqueado em Timer4.
A auditoria integral permanece ativa.

## Modelo de registradores e fio

O modelo próprio `engine/cpu/avr/usart.c/.h`, GPL-3.0-or-later, trabalha em
ciclos locais de CPU. Mapeia UCSR0A/B/C em 0xc0/0xc1/0xc2, UBRR0L/H em
0xc4/0xc5 e UDR0 em 0xc6; 0xc3 é recusado. Só aceita acessos de byte.
O perfil Uno passa a 14 regiões e 14 fontes de IRQ. O Leonardo mantém
14 regiões e 13 IRQs; os índices dos timers anteriores são preservados.

São aceitos modos assíncronos normal/U2X, 5/6/7/8/9 bits de dados,
paridade ausente/par/ímpar e um/dois stops na transmissão. O divisor é
16 ou 8 vezes UBRR+1, sem arredondar para um baud inteiro. UBRR0L recarrega
o contador; UBRR0H preserva a contagem em andamento até o próximo reload.
Mudanças de taxa/formato com trabalho ou dados pendentes são recusadas.
Essa recusa é política do perfil, e não uma exceção atribuída ao silício.

TX usa holding e shift separados. UDR escrito com UDRE=0 é ignorado;
o nono bit vem de TXB8. Desabilitar TX drena o que já estava pendente
antes de devolver o pad ao GPIO. RX desabilitado aborta e esvazia imediatamente.
RXC e UDRE são níveis: o aceite da IRQ não os limpa. TXC é W1C e é limpo
no aceite de sua IRQ. As linhas checked, sem reset, são 17/18/19.

RX detecta o primeiro nível baixo no próximo tick do gerador e vota em
três amostras centrais de cada bit, inclusive start e primeiro stop. O
segundo stop de TX não é exigido por RX. Dados e erros FE/UPE/DOR ficam
associados às palavras recebidas. Há dois lugares na FIFO e uma palavra
completa esperando no shift: uma leitura pode liberá-la; um novo start
válido com os dois lugares ocupados perde essa palavra e sinaliza o gap.
Novo binding prima o nível sem inventar uma borda. Amostras já devidas em
um timestamp precedem a entrada de uma nova borda nesse timestamp.

PD1 é dirigido pela USART enquanto TX está efetivamente habilitado, mesmo
com DDRD1=0. RX habilitado força PD0 a entrada, mesmo com DDRD0=1. O
readback PIN continua vindo do solve aceito. A saída usa o perfil elétrico
AVR existente de 5 V/40 ohms. Os deadlines de bits e amostras alimentam o
Scheduler; não há relógio de parede ou transporte serial do host no modelo.

O monitor usa a fila temporária já existente no Core, com reserva antes
do commit e rollback de drenagem. Observa bytes, portanto não representa
o nono bit. A injeção RX pelo monitor é recusada; usa-se uma fonte elétrica.
Entradas GPIO/ADC/USART são preparadas antes de efetivar o lote quando uma
reserva de monitor pode falhar. Reset de época também limpa as filas.

Referência do contrato: [ATmega328P, capítulo 19](https://ww1.microchip.com/downloads/en/DeviceDoc/Atmel-7810-Automotive-Microcontrollers-ATmega328P_Datasheet.pdf).
TX começa nominalmente quando o holding pode entrar no shift. A fase
exata de lançamento no silício, sincronizador físico de RX, break recovery,
ruído/clock físicos, modos síncronos/MSPI, MPCM, power reduction e USART do
32U4 continuam fora do aceite. A aprovação dos vetores não certifica bancada.

## ISA necessária ao cliente original

O primeiro cliente HardwareSerial no Core parou porque DEC r24 ainda não
estava disponível: PC 816, opcode 0x958a, ciclo 1385 no probe. A família
NEG/INC/DEC/ASR/LSR/ROR passou a ser decodificada/executada em um ciclo,
com flags e preservações próprias de cada operação. LSL/ROL continuam
pelos aliases ADD/ADC já existentes, sem novo caminho paralelo.

O oráculo usa aritmética, divisão e limites assinados, separadamente dos
operadores de bits do intérprete. Cruza seis operações, 32 registradores,
256 operandos e 256 SREGs: 12.582.912 casos por compilador. Confere também
os outros registradores, custo, PC, contador, orçamento insuficiente,
overflow atômico e wrap de PC. O negativo antigo 0x9401 passou a ser NEG
suportado e foi substituído por 0x940b, que continua ausente neste perfil.

Dez mutações por compilador precisam compilar com Werror/WX e falhar no
oráculo: resultado/half-carry de NEG, overflow de INC, resultado de DEC,
carry preservado de INC/DEC, ASR sem sinal, carry das shifts, carry de entrada
de ROR, zero cumulativo indevido e custo de dois ciclos. Passaram os 20.
Referência: [manual de instruções AVR](https://ww1.microchip.com/downloads/en/DeviceDoc/AVR-InstructionSet-Manual-DS40002198.pdf).

## Validação do periférico e integração

Por compilador, são 23.808 vetores TX e 23.808 RX, cobrindo todos os valores
de cada largura, três paridades, dois stops, duas velocidades e dois
divisores/origens. Outros casos conferem todas as combinações de três
amostras de start e de um bit de dados, erros por palavra, terceira palavra
pendente, DOR, flush, holding cheio, desabilitação, W1C, máscaras/aceites,
fase do gerador, binding e configuração recusada sem consumir o futuro.
Partições até UINT64_MAX–1 conferem o avanço constante quando o gerador
fica ocioso e as duas transmissões pendentes já terminaram.

Dez defeitos UART por compilador foram compilados e recusados: start TX
invertido, paridade invertida, voto de uma amostra, sobrescrita do holding,
TXDIS imediato, W1C ignorado, máscara UDRE ignorada, aceite RX que limpa
dados, erros da FIFO perdidos e DOR perdido. Passaram 20 controles UART.
Engine passou em 82/82 testes por compilador, além dos 20 controles checked
anteriores. Não foi repetida a interoperabilidade ARM opcional nessa rodada.

O contrato direto cruza duas épocas, período de 64 ciclos, duas palavras
e término em 1285 ciclos, três IRQs independentes, mux, largura e recusas
atômicas, monitor e rollback. A primeira versão deixava PORTD1 baixo ao
desabilitar TX: ao devolver o pad, criava um terceiro start, ultrapassando
o limite de wakes do teste. O contrato passou a conservar mark por pull-up
GPIO. O limite não foi aumentado e o modelo não foi alterado para omitir
esse quadro. Logs e fontes da tentativa são preservados.

O firmware assembly próprio usa IRQ de UDRE para alimentar 0x55/0xa6,
RX para guardar os dois bytes e TX para registrar a conclusão. PD1 está
ligado fisicamente a PD0 e a uma carga de 1 kohm. O primeiro TX ocorre no
ciclo 31, cada bit dura 64 e as duas transmissões terminam em 1311. São
conferidas 21 observações de tensão por época, três ISRs, RAM e monitor
55a6. A tensão esperada inclui a entrada de 10 Mohms, sem relaxar 10 uV.

O SDK Arduino AVR 1.8.8, commit
`86df345b3cf46754a5db38fb983ec2808ce31303`, é compilado sem patches, 25
fontes por modelo. O cliente próprio tem CRT/main próprios e chama
begin(250000, SERIAL_8E2), write, flush, available e read, com IRQs ligadas.
Os oito bytes são 00ff55a60a0d7f80. O probe confere U2X, UBRR=7, formato
8E2, oito transmissões/recepções e os resultados, completando no ciclo
8104. A composição Leonardo usa Serial1 para compilar, mas não é executada.

A imagem digital anterior com main/init originais foi conservada por hash.
No probe Uno, agora chega às duas escritas, resultados 1/0, no ciclo 510.
No Core, o cliente existente identifica explicitamente entry=sdkMain e
confere a entrada alta/baixa em duas épocas e o circuito carregado. Isso
aceita esse startup/fixture; não é certificação do framework inteiro nem
substitui o corpus Arduino/periféricos restante. Leonardo continua em
TCCR4B, endereço 0xc1, PC 1984, ciclo 1149.

## Campanha e limites de evidência

A matriz cruza dois hosts, dois providers, sete taxas e duas origens:
56 processos/112 épocas de UART nativa, 56/112 de HardwareSerial e 56/112
de main/init originais no Uno. As taxas são 1/1,5/2/2,5/3/Livre e a troca
1→3→Livre. Há dois contratos UART/quatro épocas e dois probes Serial.
A matriz imediata anterior ADC é repetida nos seus 424 cenários, com 816
épocas de circuitos/bibliotecas e contratos/probes no escopo declarado.
Isso não repete todas as matrizes históricas de timers, ARM ou Xtensa.
Passaram os 596 cenários declarados, com 1156 épocas verificadas. GCC e
MSVC concordaram nos resultados; os quatro probes de startup conservaram
os desfechos declarados para Uno e Leonardo.

Os clientes são construídos pelo CMake em cópias privadas dos builds
aceitos. A repetição final copia a fase diagnóstica, verifica fontes e
objetos e recompila os deltas registrados. O provider é recompilado com
a ISA nova. Não é build independente de produto; o manifesto identifica
os objetos alterados e preservados. Nenhum resultado de execução de outra
campanha substitui uma célula final. Até dois jobs, fases de compilação
sequenciais e testes nativos sequenciais. Os comandos registram UTC e
duração para correlação com os registros privados do PC.
Na repetição final, 135 de 137 objetos GCC e 132 de 140 MSVC conservaram
os hashes da fase copiada. O histórico guarda os builds iniciais que
acrescentaram modelo/adaptador/clientes; não se afirma recompilação de cada
unidade em toda repetição.

[Manifesto e evidência textual](execucao/r07-avr-usart-core/manifesto.json)
conservam fontes próprios, deltas, logs e tentativas recusadas. Não
incluem SDK, binários ou logs privados do PC. Não houve medição de ganho
de throughput. O novo estado, as amostras, filas e decode acrescentam
custos ainda não quantificados.

Os entry points reproduzíveis da campanha são os scripts abaixo. Cada
`--output` precisa ser novo; os reports e hashes do manifesto identificam
os diretórios de entrada usados nesta execução. O checkout do SDK deve
estar no commit fixado acima. A compilação do Engine termina antes da do
Core; não se executam essas fases em paralelo.

```text
python engine/integration/qemu-static/test_avr_usart_controls.py --output <controles-uart>
python engine/integration/qemu-static/test_avr_unary_controls.py --output <controles-isa>
python engine/integration/qemu-static/build_avr_arduino.py --sdk <sdk> --sketch engine/tests/fixtures/avr_arduino_uart.cpp --symbol-prefix uart --library-entry --circuit --output <biblioteca>
python engine/integration/qemu-static/test_avr_loader.py --avr-checked --jobs 2 --output <engine>
python engine/integration/qemu-static/test_avr_usart_core.py --engine <engine>/report.json --library <biblioteca>/report.json --output <core>
python engine/integration/qemu-static/collect_avr_usart.py --engine <engine>/report.json --controls <controles-uart>/report.json --unary <controles-isa>/report.json --library <biblioteca>/report.json --core <core>/report.json --output <evidencia>
```

Esta execução usou cópias verificadas com `--reuse-builds` no Engine e
`--build-base` no Core, além de `--history` no coletor para conservar as
tentativas. O runner Core ainda depende dos reports/artefatos anteriores
pinados pela campanha ADC. Os comandos não substituem o gate pendente de
reconstrução em checkout limpo sem scratchpad.

Timer4/USART/ADC/USB do Leonardo, demais ISA/IPs/corpus e recursos AVR,
placas e fidelidade física, fontes/build/CI/notices/licenças independentes,
lifecycle global, soak/RSS, IRQ100k e causalidade de 1,71x, velocidades
globais FPGA/CLP/gráficos/áudio e os demais gates da auditoria permanecem
abertos. A meta integral continua ativa.
