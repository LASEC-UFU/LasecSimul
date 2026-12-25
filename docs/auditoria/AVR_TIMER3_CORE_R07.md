# Timer3 e builds novos dos clientes AVR do Core — R07 parcial

O Timer3 do ATmega32U4 passa a usar uma instância separada do mecanismo
próprio de contagem de 16 bits. Reutilizar a matemática evita duas cópias
do mesmo contador; endereços, vetores, TEMP, flags, máscaras, prescaler e
estado de execução pertencem a cada instância. Não é criado Timer3 no 328P.

O mecanismo comum cobre modos internos 0–7 e /1,/8,/64,/256,/1024, com os
limites registrados em [Timer1](AVR_TIMER1_CORE_R07.md). COM/PWM físico,
modos 8–15, power reduction e captura por pad continuam ausentes. A API de
captura explícita continua sendo um ensaio de evento, sem conexão ao pad.
As convenções digitais de fase não certificam os tempos do barramento real.

Referência de arquitetura: [datasheet ATmega16U4/32U4, capítulos 12 e 14](https://ww1.microchip.com/downloads/en/devicedoc/atmel-7766-8-bit-avr-atmega16u4-32u4_datasheet.pdf).
Os headers da toolchain original são identificados por hash na campanha;
seus corpos não são publicados no pacote textual.

## Mapa e integração

| Recurso Timer3 | Endereço no espaço de dados AVR |
|---|---|
| TCCR3A/B/C | 0x90/0x91/0x92 |
| byte reservado | 0x93, recusado |
| TCNT3/ICR3/OCR3A/B/C | palavras em 0x94/0x96/0x98/0x9a/0x9c |
| TIFR3/TIMSK3 | 0x38/0x71 |
| GTCCR | 0x43, integração transacional com Timer0/1 |

Os endereços Timer1 não são aliases no modelo Timer3. Os vetores aceitos
são 35/32/33/34/31 para overflow/compare A/B/C/captura, correspondentes às
linhas 34/31/32/33/30 da API que exclui o reset. A consulta e o aceite usam
esses vetores; o aceite de Timer3 não limpa Timer0 ou Timer1.

No Core, os blocos existentes mantêm seus índices. Leonardo recebe três
novos blocos (6/7/8) e passa a 14 regiões/13 fontes de IRQ. Uno conserva
nove regiões/sete fontes. Pads e roteamento de placa não foram ampliados.
GTCCR prepara cópias dos três timers antes do commit; falhas de tempo ou
modo preservam as três instâncias. Wakeups e amostragem de IRQ avançam os
três no mesmo domínio de ciclos locais. Stop/Start estabelece nova época.

## Oráculos e controles

O oráculo fechado anterior executa agora três perfis: Timer1 no 328P,
Timer1 no 32U4 e Timer3 no 32U4. A tradução dos endereços simbólicos do
oráculo existe somente no teste; um contrato adicional chama a API nativa
diretamente e exige recusa dos aliases, do byte reservado e de Timer3 no
328P, além de TEMP independente e cada um dos cinco vetores reais.

Por compilador, passaram 5.760 combinações de waveform, 196.608 palavras/
latches, 210 deadlines e 120 partições até UINT64_MAX. Os oito defeitos
anteriores de contagem/TEMP/prescaler/deadline continuam rejeitados; três
novos controles corrompem vetores, mapa de máscara e recusa de aliases
Timer3. Todos precisam compilar com `-Werror` ou `/WX` antes de serem
rejeitados, totalizando 22 controles. Engine: 78/78 testes por compilador.

O contrato novo no Core verifica TEMP separado, recusas sem avanço de tempo,
GTCCR com os três contadores, deadlines diferentes (2336/2344 ciclos), IRQs
de Timer0/1/3 simultâneas e aceites independentes, além de uma nova origem
de época em 1.000.000.000.003 ns.

## Construção e campanha

Os clientes AVR são construídos pelo CMake oficial do Core a partir de
grafos inicialmente vazios, um compilador por vez, com até dois jobs. O
primeiro build GCC parou no teste novo por falta do namespace `lasecsimul`
em `QemuModule`. O grafo parcial foi copiado para outro diretório, com cache
reconfigurado e hashes dos objetos conservados, para completar a campanha.
Os 124 objetos copiados permaneceram idênticos; o grafo GCC final contém
127 objetos e a retomada completou somente 11 etapas de compilação/ligação.
A primeira correção C++ é restrita ao namespace no teste; o runner confere
os demais fontes com o snapshot anterior. O grafo MSVC foi construído em
diretório vazio. A segunda retomada copia ambos os grafos após corrigir a
inicialização do contador no contrato, descrita abaixo. Assim,
objetos da fase GCC desta própria campanha são reutilizados, mas nenhum
overlay ou objeto dos builds de referência anteriores é inserido. Fontes,
comandos de compilação,
artefatos e resultados são identificados por hash. Eigen/JSON e toolchains
continuam sendo dependências locais: isso não encerra o gate de produto
reconstruível/distribuível, nem equivale a construir todos os executáveis.
Nos relatórios, `sameCampaignObjectsBefore` e `sameCampaignObjectsUnchanged`
identificam a reutilização da fase parcial GCC; `commonObjectsReused=0`
refere-se aos objetos dos builds aceitos anteriores, não aos dessa fase.

O Engine usa cópias isoladas dos builds anteriores, com caches reconfigurados
e identidades de objetos registradas. Os testes nativos são sequenciais.
O modelo/perfil de CPU continua parcial e o descritor permanece de laboratório.

O assembly próprio Timer3 usa o mapa e os vetores originais do 32U4, sem
CRT, alternando PB5 em um circuito com resistor de 1 kohm. A matriz inclui
três modos (normal, phase-correct de 8 bits e CTC), dois compiladores host,
dois providers, sete configurações de taxa e duas origens: 168 processos/
336 épocas. As primeiras flags previstas são 152/4104/2360 ciclos. Normal
observa uma IRQ por época; phase-correct e CTC observam cinco. Não se alega
observação de um período normal completo a partir desse único evento.

A campanha repete 136 processos Timer1, quatro contratos Timer1, oito de
construtores, 60 de relógio C, quatro de GPIO e 16 de Timer0, além de dois
contratos Timer3 e quatro probes do framework preservado. Os circuitos
anteriores somam 448 épocas. Os ensaios confirmam os instantes virtuais nos
fatores 1/1,5/2/2,5/3/Livre e troca 1→3→Livre; não medem ganho de throughput.

O preflight inicial consultou `passed` em um relatório SDK que usa
`compiled`. O vínculo foi corrigido para exigir compilação, SDK sem patches,
startup original e não aceito. A tentativa e seu fonte ficam preservados.
O relatório Engine não publica o hash de saída do descritor; o runner exige
igualdade com o hash do descritor 32U4 já publicado na campanha Timer1,
em vez de aceitar um arquivo novo somente por seu nome. A retomada conserva
também o runner anterior e o erro de compilação do contrato.

O contrato novo esperava inicialmente compare A como primeiro deadline sem
ter escrito TCNT. Os comparadores B/C em zero produziam corretamente um
evento anterior. O teste passou a escrever TCNT low explicitamente, como
no contrato Timer1, suprimindo aquele primeiro compare e isolando os
deadlines 2336/2344. O modelo não foi alterado. A falha e o fonte anterior
ficam preservados. A retomada pode reutilizar execuções já aprovadas somente
com igualdade de hash do executável e de cada argumento de arquivo, demais
argumentos iguais e log/resultado anterior verificados; o coletor repete
essa conferência. Uma execução cujo binário ou entrada mudou é repetida.

Passaram os 402 cenários da rodada final, sem reaproveitar execuções nativas:
os hashes dos executáveis religados eram diferentes. São 168 processos
Timer3/336 épocas, dois contratos Timer3, 228 regressões anteriores/448
épocas e quatro probes diagnósticos. Os grafos finais têm 127 objetos GCC
e 130 MSVC; na segunda retomada, 126/125 objetos respectivamente conservaram
os bytes da fase anterior. A contagem inclui objetos auxiliares do grafo,
não é uma medida de completude do produto.

Os dois probes concordaram, mantendo as imagens originais: Uno continua
em PC 554, ciclo 110, Timer2B (0xb1). Leonardo passou de PC 1954/ciclo 1134,
Timer3B (0x91), para PC 1984/ciclo 1149, Timer4B (0xc1). Os resultados do
sketch ainda não foram escritos. O avanço identifica o próximo recurso
ausente e não aprova o startup Arduino completo.

[Manifesto e evidência textual](execucao/r07-avr-timer3-core/manifesto.json)
conservam a campanha sem binários, SDK ou logs privados do PC.

Timer2 do Uno, Timer4/periféricos restantes do Leonardo, startup Arduino
completo, ISA/corpus/placas, fidelidade física, distribuição/CI/licenças,
lifecycle global, soak/RSS, IRQ100k e velocidades globais FPGA/CLP/gráficos/
áudio permanecem abertos. A auditoria integral continua ativa.
