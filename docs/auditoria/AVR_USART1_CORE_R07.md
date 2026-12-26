# USART1 assíncrona do Leonardo no Engine e Core

Continuação da [auditoria](AUDITORIA_ARQUITETURAL_LQEMU.md), após o
[ADC do Leonardo](AVR_ADC32U4_CORE_R07.md). Esta fatia estende o modelo
serial próprio do Uno ao ATmega32U4. A meta integral permanece ativa.

## Contrato

Referência primária: [Microchip ATmega16U4/32U4, revisão 7766J,
abril de 2016, capítulo 18 e tabelas de registradores/vetores](https://www.microchip.com/content/dam/mchp/documents/OTH/ProductDocuments/DataSheets/Atmel-7766-8-bit-AVR-ATmega16U4-32U4_Datasheet.pdf).
O banco USART1 ocupa 0xc8–0xce, com UCSR1D em 0xcb. RXD1 usa PD2 e
TXD1 usa PD3. Os vetores AVR 25/26/27 tornam-se linhas checked
24/25/26, pois a API exclui reset. O banco 0xc0–0xc6 do Uno não pode
ser tratado como alias no Leonardo: ali ficam Timer4 e seleção de clock.

O modelo compartilha a máquina assíncrona normal/U2X: palavras de
5–9 bits, paridade ausente/par/ímpar, um/dois stops TX, voto RX em três
amostras, buffers, erros e IRQs RX/UDRE/TX. UCSR1D lê zero e aceita
somente zero; CTS/RTS, operação síncrona/MSPI, MPCM e mudanças ativas
de formato/taxa continuam sem suporte. Recusas preservam estado e saída.
Fase física de lançamento TX, sincronizador RX, recuperação de break,
ruído e exatidão do clock real continuam sem certificação de bancada.

O Core seleciona banco, instância do monitor e mux dos pads por chip.
O Leonardo passa a 20 regiões e 21 fontes de IRQ; o Uno conserva 14/14.
Epochs reiniciam o estado serial e os monitores, usando os níveis
elétricos aceitos. O transporte continua pelo circuito, sem injeção
de bytes pelo host. O monitor Leonardo é `uart1_*`, e o Uno conserva
`uart0_*`.

## Evidência

Passaram 85/85 testes do Engine em cada compilador. Cada chip/compilador
confere 23.808 transmissões e 23.808 recepções nos formatos previstos.
Os controles compilaram com Werror/WX: quatro positivos aprovados e 52
controles negativos rejeitados (dez defeitos comuns e seis específicos do 32U4,
em GCC/MSVC). Incluem alias de banco, erro de um vetor, ACK incorreto e
UCSR1D aceitando controle de fluxo ou alterando o buffer de transmissão.

O fechamento totaliza 334 cenários e 648 épocas declaradas: 232 cenários
seriais herdados da composição com produto inalterado e 102 regressões
selecionadas executadas após a correção do teste Timer1. Das 1.584
execuções históricas de circuito, 1.482 combinações não foram repetidas.
Não se contam como novas as execuções herdadas. O pacote contém 477
entradas textuais; SHA-256 do ZIP:
`096e086ff94b8f3199add7187429b2e1edc9f3599b6667759e63af0f685c7b78`.

O firmware de IRQs é próprio, compilado com os nomes de registradores e
vetores do header de cada chip. Cada circuito verifica duas execuções,
RAM, bordas e tensão sob carga, RX/TX e monitores, retirada dos leases
e unload da DLL AVR. O teste de contrato verifica mux, três IRQs
independentes, TX disable drenando, FIFO, monitor com rollback e recusas.

As bibliotecas Arduino AVR 1.8.8 preservadas são executadas sem patches:
`Serial` no Uno e `Serial1` no Leonardo, oito bytes em 8E2. A entrada
é um `main` próprio com CRT e chamada à biblioteca. Isso não aprova o
`main/init` Arduino completo do Leonardo nem sua USB. O startup original
permanece bloqueado na configuração USB 0xd7 já registrada na etapa ADC.

As campanhas cruzam executáveis Core GCC/MSVC com os dois providers,
ambos os chips, origens zero/distante, fatores 1/1,5/2/2,5/3/Livre e troca
durante a execução. Os fatores controlam o ritmo de parede e preservam
as expectativas no tempo virtual; não constituem medição de throughput.

O coletor preserva os objetos anteriores por hash e recompila os caminhos
afetados em cópias separadas. São no máximo dois jobs de compilação,
com compiladores e circuitos sequenciais. A primeira composição de
desenvolvimento é intermediária; o aceite exige fontes congelados e
execuções da composição identificada. As primeiras tentativas não contam
como aceite. Depois dos 232 casos seriais aprovados, a regressão encontrou
uma contagem antiga no teste do Timer1. A correção posterior muda somente
esse teste, de 19 para 20 regiões do Leonardo, e recompila seu executável
em GCC/MSVC. As duas bibliotecas host são conferidas idênticas por hash;
os demais executáveis/providers ficam preservados e verificados. Assim,
os 232 casos seriais e 52 controles são herdados, com seus logs, e as
102 regressões selecionadas são executadas novamente. O relatório distingue
herança de execução nova e conserva o snapshot anterior do teste.

A regressão selecionada cobre cada tipo de periférico/modelo em GCC/MSVC
e os doze canais ADC do Leonardo em single/free-running. Não repete todas
as combinações históricas de fator/origem/provider dos periféricos sem
mudança no modelo. O relatório lista as execuções omitidas e marca
`fullRegressionMatrix=false`; `--full-regression` habilita o replay amplo.
Essa repetição completa e o soak integrado continuam pendentes.

O teste de biblioteca observa em 1 ms virtual, após os oito bytes,
reduzindo o trecho ocioso anterior de 6,25 ms. A referência diagnóstica
do Uno completava o payload no ciclo 8104; a nova observação no ciclo
16000 conserva margem e todos os checks de dados, monitores e tensão.
Isso reduz o custo do teste, sem alegar aceleração do simulador.

Fontes próprios, metadados e logs funcionais selecionados estão em
[manifesto](execucao/r07-avr-usart1-core/manifesto.json). O pacote exclui
binários, corpos de fontes/headers do SDK e telemetria privada do PC.

## Pendências

USB/boot completo do Leonardo, periféricos e modos restantes, corpus e
comparação física continuam abertos. Esta entrega não mede ganho em IRQ
100 kHz nem resolve tempo real nessa carga. Também permanecem os gates
das sete plataformas, lifecycle terminal, soak/RSS integrado, distribuição
com SDK/fontes/notices/CI e velocidades globais CPU/FPGA/CLP/áudio/gráficos.
