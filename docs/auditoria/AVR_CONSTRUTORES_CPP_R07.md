# Construtores C++ e chamadas indiretas AVR — R07 parcial

O interpretador acrescenta **IJMP e ICALL**, permitindo atravessar a sequência
de construtores C++ e executar funções por ponteiro. O corpus usa o Arduino
AVR 1.8.8 original, sem patches, com um sketch próprio que observa os efeitos
do construtor e de duas chamadas indiretas no circuito do Core.

## Contrato de execução e oráculo

IJMP usa dois ciclos e ICALL três. Z contém endereço de **palavra**, como
os ponteiros de função AVR, e não endereço de byte. ICALL empilha PC+1 em
dois bytes, baixo primeiro, usando o pós-decremento da pilha; RET recupera
o retorno e o SP. A instrução tem uma palavra e pode estar no último PC
do perfil, com retorno para zero. Os dois opcodes preservam os registradores
de propósito geral e o SREG; PC e, em ICALL, SP seguem as operações descritas.

O recorte checked conserva a política existente dos saltos/chamadas longos:
endereços fora das 16.384 palavras de Flash são recusados antes de qualquer
efeito na CPU/SRAM. Isso é uma restrição do perfil experimental, **não uma
afirmação de exceção do silício**. EIJMP/EICALL e EIND não são implementados
nestes perfis. Falhas de backing, SP, contadores ou orçamento preservam o
estado e o parâmetro de ciclos consumidos. A ABI mantém os mesmos tokens;
o header só recebeu documentação.

Referência: [Microchip, AVR Instruction Set Manual DS40002198C](https://www.microchip.com/content/dam/mchp/documents/MCU08/ProductDocuments/ReferenceManuals/AVR-InstructionSet-Manual-DS40002198.pdf),
seções ICALL/IJMP. Os custos são do recorte AVRe, sem certificação física.

`avr_indirect_flow_test.c` executa **524.288 casos por compilador**:
todos os 65.536 valores de Z, os 65.536 valores de SP, as duas instruções
e os dois tamanhos de SRAM. Confere consulta pura de custo, orçamento curto,
CPU e SRAM completas, alvos válidos/recusados e wrap do retorno. Há
**37.374 retornos verificados por compilador**, limites de backing/overflow
e um programa aninhado com nove instruções e 19 ciclos contados manualmente.

Seis variantes privadas por compilador precisam compilar com `-Werror`/`/WX`
e ser rejeitadas: IJMP de um ciclo, ICALL de quatro ciclos, Z dividido como
endereço de byte, retorno PC+2, byte alto de retorno incorreto e troca da
política checked por wrap de alvo fora do perfil. O último controle testa
essa política finita; não classifica o comportamento físico de outro AVR.

## C++ original no caminho real

`avr_arduino_ctor.cpp` possui um objeto global com construtor observável.
O construtor escreve **109 (0x6d)** no cookie e zera o contador. Um ponteiro
de função volatile, inicializado na `.data`, chama uma função própria que
incrementa o contador e usa o `digitalRead` original. O `loop` contém duas
instruções ICALL, conferidas no disassembly somente dessa função própria.
`pinMode` e `digitalWrite` também pertencem ao SDK original.

Os três símbolos digitais e os dois de testemunho são obtidos pelo ELF.
Antes de iniciar, o teste põe cookie/contador em 165 na `.noinit`; essa área
não é zerada pelo CRT. As observações precisam encontrar cookie=109 e
contador=2, além dos resultados e da tensão corretos. Assim, o oráculo
verifica efeitos do construtor/indireção, sem o host escrevê-los como resultado.

São mantidas as composições de biblioteca com marcador, de circuito com
laço válido e de framework com main/init/USB originais. A entrada própria
dos positivos ainda não aprova o startup completo do framework. Os 25 fontes
originais por modelo são recompilados nas composições; não há stub de SDK.

O primeiro lookup de disassembly usou `_Z4loopv`, mas Arduino.h declara
`loop` com ligação C. A ausência do corpo acionou a verificação, antes de
qualquer aceite. O lookup foi corrigido para `loop`, que contém os dois
ICALL. Runner, comandos e saída da tentativa anterior ficam no histórico;
o diagnóstico da falha foi registrado após a investigação.

## Core e reutilização verificável

Os positivos percorrem SimulationSession, McuComponent, loader, provider
checked, Scheduler e GPIO reais, com fonte de 5 V/0 V e carga de 1 kohm.
Usam pino Arduino 7 como entrada e 8 como saída, pelas tabelas originais de
Uno/Leonardo. Além dos testemunhos C++, as épocas exigem leituras 1,1/0,0,
saída de 4,807692 V/0 V, firmware saudável, leases retirados e DLL ausente
após Stop. Observações em 30/50 microssegundos não certificam o instante
físico exato da transição.

Para evitar repetir a compilação do Core sem mudança de produção,
`--reuse-reviewed-core` compila o cliente novo e o liga aos 80 objetos comuns
e ao arquivo host existentes do build aceito. Os 80 hashes publicados são
conferidos por compilador; a lista/ordem de objetos vem do Ninja desse build.
Os fontes do Core são conferidos, as diferenças permitidas são delimitadas
e a identidade de tokens do header AVR é verificada. Nenhum objeto é movido,
alterado ou misturado entre toolchains.

O arquivo host existente é registrado por hash nesta campanha; não é
reconstruído nem apresentado como uma nova atestação independente de sua
origem. O cliente anterior de relógio é copiado sem mudança, conferido por
hash e executado com os providers novos. O relatório distingue cliente
compilado, Core reutilizado e cliente de regressão copiado. Esse caminho
acelera a validação deste delta; não encerra o gate de rebuild independente.

## Limites e próximo gate

A campanha passou em **77/77 testes Engine por compilador**, com os
524.288 casos e 12 controles semânticos descritos acima. Passaram também
**112 processos novos de circuito/224 épocas** e **60 regressões do relógio
C/120 épocas**, nos dois hosts/providers e nos fatores/origens da etapa
anterior, incluindo troca 1→3→Livre em execução. Oito controles de ligação
incorreta e quatro providers anteriores a IJMP/ICALL foram rejeitados.
Os probes de biblioteca completaram 479 ciclos nos dois modelos/compiladores.
Os 80 objetos comuns por compilador permaneceram idênticos aos publicados;
Core e cliente anterior de relógio não foram recompilados nesta campanha.

A mesma imagem original do framework usada na etapa anterior é conservada
por hash para comparar os bloqueios. O Uno já chegava a TCCR1B; o Leonardo
agora passa pelo IJMP dos construtores e alcança esse registrador de Timer1.
Os ciclos adicionais representam mais firmware executado, não ganho ou
regressão de throughput. O acesso ainda é recusado: Timer1 não foi substituído
por armazenamento sem comportamento para aparentar compatibilidade.

Na imagem original conservada, o Uno continua parando em 93 ciclos no
acesso a 0x81. O Leonardo sai da parada anterior em IJMP aos 1.060 ciclos
e chega ao acesso a 0x81 aos **1.117 ciclos**. As quatro novas execuções
comparativas usam os mesmos binários anteriores por hash, sem recompilá-los.

[Manifesto e evidência textual](execucao/r07-avr-construtores-cpp/manifesto.json)
registram os testes, fontes próprios e identidades dos artefatos, sem corpos
do SDK, binários ou logs privados do PC. As fases usam no máximo dois jobs,
com testes sequenciais. Não há rebuild ARM ou medição de desempenho.

Continuam abertos Timer1 e demais periféricos/startup Arduino, USB Leonardo,
ISA/corpus diferencial e decisão de backend, hardware/fidelidade, aliases de
placa, distribuição/CI/licenças independentes, lifecycle global, soak/RSS,
IRQ100k, sete plataformas completas e fatores globais FPGA/CLP/gráficos/áudio.
A meta integral da auditoria permanece ativa.
