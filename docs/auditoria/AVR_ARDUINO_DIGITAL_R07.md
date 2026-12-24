# API digital Arduino original no circuito AVR — R07 parcial

O recorte AVR avança de programas próprios para chamadas reais a **pinMode,
digitalRead e digitalWrite** do Arduino AVR. São usados os fontes originais
do [ArduinoCore-avr 1.8.8](https://github.com/arduino/ArduinoCore-avr/tree/1.8.8),
commit `86df345b3cf46754a5db38fb983ec2808ce31303`, para os perfis Uno/ATmega328P
e Leonardo/ATmega32U4. Nenhum arquivo do SDK é corrigido ou substituído.

Essa entrega não aprova o startup completo do framework. O corpus positivo
usa um `main` próprio que chama `setup` e `loop`, preservando o CRT real e
as funções/tabelas Arduino ligadas da biblioteca original. Uma segunda
composição retém o `main`, `init` e os objetos USB do SDK para diagnosticar
os próximos bloqueios, sem tratá-los como suporte já entregue.

## ISA necessária e causalidade

A primeira tentativa com o firmware de biblioteca parou em CPSE, antes de
publicar resultados. O interpretador acrescenta **CPSE, SBRC e SBRS**:

- CPSE compara os bytes dos dois registradores; SBRC/SBRS testam um bit.
- O custo é 1 ciclo quando não pulam, 2 ao pular uma palavra e 3 ao pular
  duas palavras. LDS/STS/JMP/CALL são reconhecidos pela primeira palavra.
- A instrução pulada não é executada nem aposentada. Registradores, SP,
  SRAM, SREG e eventos de I/O são preservados; IRQ delay avança uma vez.
- Consulta de custo não toca callbacks. Orçamento insuficiente e overflow
  recusam a execução antes do commit. O PC mantém o wrap de 14 bits.

SBIC/SBIS continuam explicitamente ausentes: seu custo depende de uma
leitura de I/O e não pode ser antecipado por este decoder puro mediante
uma leitura escondida. Não foi introduzido callback na fase de planejamento.
Não houve mudança de layout ou versão da ABI.

Referência: [Microchip, AVR Instruction Set Manual DS40002198C](https://www.microchip.com/content/dam/mchp/documents/MCU08/ProductDocuments/ReferenceManuals/AVR-InstructionSet-Manual-DS40002198.pdf),
seções CPSE/SBRC/SBRS. Os custos descrevem o recorte AVRe implementado,
sem certificação de temporização física da placa.

`avr_skip_test.c` executa **4.816.896 casos por compilador**: todos os
65.536 pares de bytes CPSE em um par distinto de registradores, os 1.024
pares de registradores com estados iguais/diferentes, todos os bytes/bits
nos 32 operandos SBRC/SBRS, dois modelos e 12 formas da instrução seguinte.
Inclui instruções puladas que seriam inválidas ou teriam efeitos se fossem
executadas, limites do PC e orçamento curto. Seis defeitos privados por
compilador verificam custo, comparação, sentido do bit, tamanho da instrução,
aposentadoria e preservação de flags: **12 controles semânticos**, compilados
com `-Werror`/`/WX` antes de serem rejeitados.

## Construção do corpus

`build_avr_arduino.py` extrai um snapshot Git finito do commit fixado e
compila **25 fontes originais por modelo** em um arquivo de biblioteca,
incluindo C/C++/assembly. Usa avr-gcc 16.1.0, otimização de tamanho, LTO,
seções por função/dado e flags de placa/USB declaradas. Essa toolchain é
identificada por hash; não é apresentada como a distribuição oficial do IDE.
O linker conserva os objetos necessários ao programa de cada composição;
compilar todos os fontes não significa executar todas as capacidades.

São três composições independentes: biblioteca com marcador de término,
biblioteca com laço válido para o circuito e framework com entrada original.
O sketch próprio recebe em `.noinit` os números dos pinos, chama as APIs
originais e publica duas leituras. Os endereços vêm dos símbolos do ELF e
são conferidos contra a SRAM do perfil. O corpus não usa PWM nesses pinos.

O probe diagnóstico liga somente os modelos existentes de GPIO e Timer0.
Na composição de biblioteca, precisa alcançar o marcador próprio 0xffff
após duas escritas e resultados 1,0, mudando a entrada entre as escritas.
Na composição de framework, a parada identifica um bloqueio e não constitui
aceite de startup. O probe não é um simulador completo de IRQ/periféricos.

Os bloqueios encontrados são explícitos: no Uno, STS em **TCCR1B (0x81)**,
com 93 ciclos completados; no Leonardo, **IJMP (0x9409)** na sequência de
construtores, com 1.060 ciclos. Em ambos, os resultados do sketch continuam
em 165,165 e não houve escrita na saída. São os próximos gates desta
composição, não um inventário completo dos recursos ainda ausentes.

## Circuito no Core

O teste atravessa `SimulationSession`, `McuComponent`, loader ELF, provider
checked, Scheduler e o adaptador GPIO reais. Usa entrada de 5 V/0 V,
saída com resistência de 40 ohms do modelo e carga externa de 1 kohm.

| Placa/tabela do SDK | Pino Arduino de entrada | Pino Arduino de saída |
|---|---|---|
| Uno | 7 = PD7 | 8 = PB0 |
| Leonardo | 7 = PE6 | 8 = PB4 |

Na primeira época o firmware deve ler 1,1 e a saída deve medir
**4,807692 V**; na segunda, deve ler 0,0 e a saída deve medir **0 V**.
As observações em 30/50 microssegundos exigem firmware saudável, números
de pinos preservados e resultados já publicados. Não certificam o instante
físico exato da primeira transição. Stop/Start carrega nova imagem, retira
leases e exige ausência da DLL após Stop.

Os casos cobrem hosts GCC/MSVC, os dois providers AVR, os dois modelos,
fatores 1/1,5/2/2,5/3/Livre e troca 1→3→Livre em execução, com origens
0 e 1.000.000.000.003 ns. Testar esses fatores conserva a semântica virtual;
não demonstra capacidade de sustentá-los em qualquer PC.

Os controles de circuito removem a ligação da entrada ou levam a carga a
outro pad. Precisam ser rejeitados pelas mesmas verificações de resultado
e tensão. O relógio C/Timer0 anterior é reconstruído junto do teste novo e
conserva seus oráculos de RAM, IRQ, GPIO e épocas.

## Evidência e pendências

A campanha aceita passou em **76/76 testes Engine por compilador**,
**112 processos novos de circuito/224 épocas** e **60 processos de regressão
do relógio C/120 épocas**. Foram rejeitados os oito controles de ligação
e quatro execuções com os providers anteriores a CPSE. Esses providers
mantêm seus hashes originais e falham na verificação de firmware saudável;
os providers novos executam a mesma imagem de circuito nos dois hosts.
Os quatro probes positivos completaram 391 ciclos; os quatro diagnósticos
de framework coincidiram entre GCC/MSVC nos bloqueios descritos acima.

As cópias de build foram recompiladas conforme as dependências, preservando
os originais. Depois do build, 80/80 objetos comuns GCC e 66/80 MSVC têm os
mesmos hashes anteriores. As 14 diferenças brutas MSVC são registradas,
sem atribuí-las a metadados nem declarar equivalência por normalização.
O teste novo e o relógio C foram ligados aos respectivos hosts reconstruídos;
não houve mistura de objetos entre compiladores. Os oráculos passaram nos
dois resultados. Não foi feita medição de throughput nesta campanha.

[Manifesto e evidência textual](execucao/r07-avr-arduino-digital/manifesto.json)
registram comandos, fontes próprios, logs e hashes dos SDKs, bibliotecas,
ELFs, descritores, providers e executáveis. Os corpos do SDK e os binários
não são incluídos no ZIP. Os builds e os testes são sequenciais entre
compiladores, com até dois jobs por fase; logs privados do PC ficam fora.

As fontes atuais são comparadas ao corpus Windows aceito: a adição do alvo
CMake é delimitada, o header AVR só recebe comentários e mantém os mesmos
tokens de ABI, e as diferenças no interpretador/teste ELF são registradas.
As fontes históricas correspondentes ficam preservadas na evidência.

Ainda faltam startup completo, ISA/corpus diferencial e decisão de backend,
Timer1/2/3/4, ADC/UART/SPI/I2C, EEPROM/Flash programável, PWM nos pads,
USB Leonardo, aliases de placa na UI, fuses/boot e fidelidade física.
Esta etapa não repete as matrizes completas ARM/Xtensa/SAM, não resolve a
regressão IRQ100k e não demonstra ganho de throughput. Lifecycle global,
distribuição/CI/licenças independentes, soak/RSS, sete plataformas completas
e velocidades globais para FPGA/CLP/gráficos/áudio continuam abertos.
A meta integral da auditoria permanece ativa.
