# Startup original do Leonardo e USB desconectado — R07 parcial

Esta fatia busca executar o `main`, `init` e os objetos USB originais do
ArduinoCore-avr 1.8.8 no circuito checked do Core. Conserva o SDK no commit
`86df345b3cf46754a5db38fb983ec2808ce31303`, sem patches ou entrada de biblioteca.
O corpus é o cliente próprio de `pinMode`, `digitalRead` e `digitalWrite`
já compilado contra o framework original. Não inclui bootloader/fuses.

## Recursos e instruções

O primeiro bloqueio era UHWCON, endereço de dados `0xd7`. O modelo próprio
acrescenta PLLCSR, PLLFRQ, UHWCON, USBCON, USBSTA, USBINT, UDCON, UDINT,
UDIEN e UDADDR. O perfil fixa cristal externo de 16 MHz, PINDIV=1 e duas
configurações que fornecem 48 MHz ao USB. Recusa retuning durante operação,
Timer4 derivado do PLL, modos não implementados e acessos a endpoints/FIFO.

O lock ocorre nominalmente após 80.000 ciclos, equivalentes a 5 ms na
frequência selecionada. É um parâmetro do laboratório: o datasheet descreve
uma demora de vários milissegundos, sem certificar esse valor exato.
PLOCK é somente leitura. O deadline é agendado no Scheduler e convertido
pelo relógio racional, inclusive em épocas com origem diferente de zero.
Reset de época limpa os registradores e o lock anterior.

Não há host USB conectado: VBUS=0 e ID=1. Não são fabricados SOF, reset,
enumeração, tráfego ou IRQ de endpoint. Zeros nos flags implementados
representam ausência desses eventos; registradores ausentes são recusados.
O Leonardo passa de 20 para **24 regiões**, mantendo **21 fontes de IRQ**.
O Uno conserva **14 regiões e 14 fontes de IRQ**, sem receber este USB.

Referência dos registradores: [datasheet ATmega16U4/32U4, 7766J,
seções 6.11, 21.13 e 22.18](https://www.microchip.com/content/dam/mchp/documents/OTH/ProductDocuments/DataSheets/Atmel-7766-8-bit-AVR-ATmega16U4-32U4_Datasheet.pdf).

Depois do PLL, o diagnóstico identificou PC de byte 930, opcode `0x9ba8`,
SBIS, no ciclo 81.249. Essa instrução consulta um bit do Timer0 no caminho
`micros`/`delay` do framework. SBIC/SBIS agora têm uma fase de leitura de
um ciclo; se houver salto, uma segunda fase drena uma ou duas palavras.
O custo total é 1/2/3 ciclos. A leitura acontece uma vez; PC e contador de
instruções só avançam no término. IRQ e atraso pós-SEI aguardam a conclusão.
Cancelamento/EXIT de um plano futuro conserva a fase já comprometida.

A capacidade opcional de planejamento **v2** negocia essas fases com o
Core usando o mesmo layout de tabela. A v1 continua disponível e recusa
essas instruções antes de seus efeitos, preservando o contrato anterior.
O loader prefere v2 e faz fallback para v1 em provedores antigos. Recibos
de fases usam NO_IRQ. Não há mudança de layout da ABI checked v2.

O próximo bloqueio foi PC 2172, opcode `0x9a55`, SBI, no ciclo 83.050.
SBI/CBI passam a operar exclusivamente nos latches DDR/PORT do perfil,
em dois ciclos. PIN com toggle e os demais SFRs continuam recusados;
não se aplica RMW genérico a flags W1C ou leituras que consomem dados.
A referência de instruções é o [manual AVR da Microchip,
SBIC/SBIS e SBI/CBI](https://www.microchip.com/content/dam/mchp/documents/MCU08/ProductDocuments/ReferenceManuals/AVR-InstructionSet-Manual-DS40002198.pdf).

## Validação

O teste C independente cobre 49.152 combinações SBIC/SBIS e 65.536
combinações válidas SBI/CBI em DDR/PORT, além das recusas fora do recorte.
Verifica leitura única, custos, wrap de PC, orçamento insuficiente,
preservação em erro, SREG e admissão de IRQ após aposentadoria.
O cliente checked testa as duas versões da capacidade, planos cancelados,
EXIT entre fases, recibos e bloqueio de edição durante instrução parcial.

O modelo USB possui controles mutantes para lock antecipado, PLOCK
gravável, endpoints inventados, ID incorreto, máscara retida e repetição
indevida do lock. Os positivos e negativos são compilados em GCC e MSVC.

Passaram **87/87 testes Engine em GCC e 87/87 em MSVC**, com provedores
nativos reconstruídos. No Core, passaram **56 execuções do framework
original / 112 épocas**, cruzando hosts e provedores GCC/MSVC, fatores
1,00×, 1,50×, 2,00×, 2,50×, 3,00×, Livre e troca, nas origens zero e
1.000.000.000.003 ns. Cada época observa os dois resultados digitais e
a tensão da saída em dois instantes, depois verifica leases retirados
e DLL descarregada. Não é comparação de um trace completo ou benchmark.

Passaram ainda oito contratos USB, 12 regressões selecionadas de timers,
ADC e USART1 e quatro controles de circuito desconectado/saída incorreta.
O suplemento passou quatro contratos GPIO em Uno/Leonardo e dois clientes
com DLL histórica de planejamento v1, usando os novos executáveis Core.
Os 12 mutantes USB foram detectados e os dois controles positivos passaram.
Uma unidade de compilação por vez; não houve medição de throughput.

As tentativas v1–v3 não contam como aceite. A v2 expôs SBIS no caminho
original. A v3 detectou que a recusa v1 de opcode estava antecipando uma
IRQ já admissível; o gate foi corrigido para conservar a prioridade da
entrada de interrupção. A v4 passou a campanha completa desta fatia.
Os caches de desenvolvimento foram copiados para saídas novas e
reconfigurados pelo CMake/Ninja; fontes, SDK, imagens, objetos e referências
protegidas foram conferidos por hash. Nenhum fonte do SDK foi alterado.

O [manifesto](execucao/r07-avr-usb-startup/manifesto.json) identifica
**159 entradas textuais**, incluindo fontes próprios, comandos, logs
funcionais e falhas de desenvolvimento selecionadas. SHA-256 do ZIP:
`b1355e8fed78da62bd64c71c14826a7b77562a0e99c4163f2d7df08a5306a8e8`.
O pacote exclui binários, corpos de fontes do SDK, stdout de compiladores
e telemetria do PC. Os scripts `test_avr_usb_startup.py`,
`test_avr_usb_controls.py`, `test_avr_usb_compatibility.py` e
`publish_avr_usb_startup.py`, em `engine/integration/qemu-static`, registram
os parâmetros de reprodução; a campanha completa usa `--reference`,
`--framework` e `--output`, sem `--smoke`.

## Limites e próximos gates

Esse recorte não certifica USB enumerado, transferência, CDC, endpoints,
FIFO/DMA, flags/IRQ de host, precisão física do PLL, bootloader, fuses ou
placa completa. Regressões selecionadas não substituem toda a matriz
histórica, nem o soak integrado. As fases são um modelo de execução
declarado, sem alegação de arbitragem física de barramento.

Fatores 1,00× a 3,00× e Livre alteram o pacing mantendo os instantes
virtuais observados no circuito. Testes funcionais nesses fatores não
demonstram capacidade sustentada de tempo real. IRQ100k, vazão, gráficos,
áudio e velocidades globais CPU/FPGA/CLP seguem com gates próprios.
Também permanecem abertos fidelidade e corpus das sete plataformas,
lifecycle global, reserva/aceitação de lotes, SDK/fontes/notices/CI e
distribuição. A meta integral da auditoria continua ativa.
