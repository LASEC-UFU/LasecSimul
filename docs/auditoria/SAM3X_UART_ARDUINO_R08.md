# SAM3X: UART e Serial do Arduino no Core — R08

Esta etapa acrescenta um modelo C próprio da UART dedicada do SAM3X, separado dos USARTs do chip e do modelo STM32. O perfil explícito `sam3x8e-pio-clock-usb-adc-uart` estende o perfil ADC; os descritores anteriores conservam sua fronteira de suporte. A referência funcional é o [manual SAM3X/A, revisão C, capítulo 34](https://ww1.microchip.com/downloads/en/devicedoc/atmel-11057-32-bit-cortex-m3-microcontroller-sam3x-sam3a_datasheet.pdf), com PMC e PIO dos capítulos correspondentes. Não houve cópia de implementação UART do QEMU ou alteração do SDK Arduino.

## Contrato implementado

- UART em `0x400e0800`, gate PMC ID8, IRQ8, URXD em PA8/A e UTXD em PA9/A. O mux B deixa o receptor sem vínculo; retomar GPIO restaura seu latch. Os 103 nomes de pinos continuam sendo nomes lógicos, sem certificar encapsulamento ou placa completa.
- Oito bits, um stop e paridade par, ímpar, espaço, marca ou ausente. Divisor de 16 bits e baud nominal MCK/(16×CD), sem arredondar o relógio para uma frequência inteira de baud. CD zero não inicia transmissão.
- THR e shift separados: TXRDY indica espaço no holding; TXEMPTY só aparece após completar o último stop. RXRDY/RHR, erros sticky OVRE/FRAME/PARE e máscara de interrupção usam as posições próprias do SAM. RHR limpa RXRDY; RSTSTA limpa os erros.
- RXDIS/TXDIS terminam o trabalho corrente; resets abortam. Mudança de formato/divisor durante quadro ativo, escrita de THR durante disable pendente, modos de eco/teste e controles reservados recusam. Reset tem precedência sobre enable simultâneo neste perfil.
- PDC inativo: ponteiros e contadores zero, PTSR zero, comandos de disable e flags correspondentes aos contadores vazios. Habilitar transferência ou escrever descritor não zero recusa; não se anuncia DMA/PDC ativo.
- A fase fracionária de MCK é preservada. Gate pausa os contadores seriais; a fase do oscilador continua. Trocas de MCK mantêm os ciclos restantes. Uma entrada aceita no instante de amostragem é aplicada depois daquela amostra.

O Core agenda os prazos do modelo, resolve o fio e entrega as entradas aceitas antes de publicar a IRQ. Não existe loopback sintético dentro da UART normal. O metadado interno `LSDN_USART_CORE_RX_BUSY`, consultado pelo agendador fora da janela MMIO do guest, expõe somente o estado de recepção; leituras de registradores continuam exigindo timestamp aceito.

## Validação e reprodução

Os vetores C independentes percorrem todos os 256 bytes nos cinco modos de paridade, duas origens e duas frequências de MCK, com verificação de cada bit e prazo TX. RX usa estímulos montados pelo teste, sem reutilizar o encoder do modelo. Também verifica buffer duplo, drain/reset, erros, rejeição de pulsos curtos, gate, troca de MCK com fase fracionária e recusas sem alterar estado/saída. GCC e MSVC compilam com avisos tratados como erro; PMC e USB clock anteriores são executados nos dois compiladores.

O sketch próprio é ligado com 56 unidades originais do SDK Arduino SAM, commit `790ff2c852bf159787a9966bddee4d9f55352d15`, mantendo USB habilitado, construtores, startup, `main`, `UART_Handler`, buffers e `Serial` originais. Ele transmite 16 bytes por modo, usa `flush`, espera a recepção, compara os 80 bytes e chama `end` entre modos. O divisor observado para 115200 solicitado é 45: o baud efetivo nominal é aproximadamente 116666,67, como resulta da operação inteira do SDK a 84 MHz.

O fixture liga PA9 a PA8 no circuito do Core e acrescenta uma carga de 1 MΩ para o terra. Verifica 864 amostras de fio por época. O oráculo elétrico soma o driver nominal de 46 Ω e o pull-up de 100 kΩ do receptor: o nível baixo fica em cerca de 1,52 mV. Esse valor não deve ser confundido com erro digital nem com calibração elétrica do silício. Sem o fio, a transmissão continua, mas o firmware detecta ausência de recepção; o teste exige esse erro e ausência de sucesso.

Os scripts são `test_sam3x_uart_ip.py`, `build_sam3x_arduino.py`, `test_sam3x_uart.py` e `collect_sam3x_uart.py`, em `engine/integration/qemu-static`. Eles recebem caminhos explícitos de SDK, relatórios e saída; nenhuma evidência pressupõe disponibilidade dos caminhos temporários em outro computador. A campanha copia builds anteriores antes de reconfigurar e compilar com no máximo dois jobs. Os processos de teste são sequenciais. A opção `--build-base` confere hashes e registra os fontes anteriores das mudanças permitidas; não modifica o build fornecido. Os pacotes de evidência contêm texto, fontes próprios e hashes, sem SDK, DLL, ELF, objetos ou logs privados do PC. Provisionamento completo em checkout limpo continua sendo um gate de R02.

## Resultado publicado

Passaram seis processos dos vetores C, em GCC e MSVC: por compilador, 5.120 quadros TX, 2.560 RX e 2.597 vetores negativos de acesso, além dos testes PMC e USB clock. O alvo portátil CMake/Ninja também foi construído e seus quatro testes selecionados passaram, sequencialmente.

No Core passaram **100 processos / 196 épocas**:

| Campanha | Processos | Épocas | Critério |
|---|---:|---:|---|
| Perfis UART e ADC | 2 | — | mux A/B, entrada futura, IRQ8, rollback, reset e descritor anterior estrito |
| Arduino UART | 48 | 96 | fatores 1/1,5/2/2,5/3/Livre × duas origens × exclusive/service × idle off/on; 80 bytes e 864 amostras por época |
| Sem fio | 2 | 4 | erro 20 no firmware, nenhum byte recebido e nenhum sucesso; exclusive/service |
| Corpus ADC anterior | 48 | 96 | traces MMIO e estados byte idênticos aos da referência, no host recomposto |

Os traces MMIO datados da primeira época UART foram comparados entre fatores e políticas de idle para cada origem. As épocas seguintes também verificaram bytes, amostras elétricas, estado inicial envenenado, geração crescente e aposentadoria dos mapas. Não se mediu throughput nem cumprimento da taxa solicitada em tempo de parede.

O provedor ARM permanece o `b60dbb5ca5c37beb17d131d1ecf9fb4d6c804d19c93225d96002c7a6040743fe`, da reconstrução anterior de 916 unidades; não houve nova reconstrução nativa nesta campanha. Dos 80 objetos comuns, 79 são byte idênticos; o objeto regenerado `BlockLibrarySpecData.cpp.obj` tem fonte byte idêntico e também coincide após remover, em cópias privadas, somente depuração/checksums não integrantes da imagem e timestamp COFF. Os originais não foram alterados e as cópias normalizadas não foram ligadas. Na ponte, 35 dos 37 objetos anteriores são idênticos; mudaram PMC e adaptador SAM3X, e foi acrescentado o objeto UART.

Foram preservados o primeiro erro GCC por indentação no PMC, o erro de integração por consulta interna RX_BUSY e as duas tentativas do teste elétrico com limite baixo inadequado. A primeira interrompeu sem detalhes suficientes; a segunda registrou o valor de 1,517 mV. O teste foi corrigido com o oráculo resistivo explícito e a campanha completa foi executada depois disso. Nenhuma dessas tentativas é contada como aprovação.

Evidências: [manifesto](execucao/r08-sam-uart/manifesto.json) e [pacote textual](execucao/r08-sam-uart/evidencia-texto.zip), 997 entradas, SHA-256 `d057ea935c71b287785dfc7536512e08edb9c42860d2abca80d0755dad3bdce5`. Não contém binários, corpos do SDK nem logs privados do PC. Os relatórios identificam toolchains, hashes, comandos, versões dos fontes e limites de aceite.

## Limites e decisões pendentes

A UART é nominal: amostras centrais e qualificação de start em oito ciclos de oversampling; não há sincronizador físico, jitter, ruído analógico ou recuperação completa de break. Sob overrun, este modelo retém o último byte; a confirmação física dessa retenção permanece pendente. O estado RHR é retido ao terminar RXDIS e o status RXRDY é ocultado enquanto desabilitado; esse detalhe também exige comparação com silício. UTXD é mark-high quando o mux A está selecionado e a transmissão está inativa; o gate conserva o nível. Não se afirma caracterização de alta impedância/consumo nos estados de baixo consumo.

USARTs, PDC/DMA ativo, eco/teste, outros periféricos, corpus completo de bibliotecas e placa Due completa continuam abertos. O [monitor de leitura pelo editor](SAM3X_UART_MONITOR_EDITOR_R08.md) foi acrescentado posteriormente; envio temporizado e observação sustentada sem perdas permanecem pendentes. A execução do `UART_Handler` original é evidência funcional de IRQ8 e dos buffers do SDK; este sketch não registra um testemunho próprio de IPSR24. Não se transfere para ele o testemunho IPSR53 do corpus ADC anterior.

Esta etapa não mede ganho de desempenho nem corrige a regressão IRQ100k. A validação temporal do caminho UART não encerra velocidade global de FPGA/CLP/áudio/gráficos, lifecycle global/unload, distribuição/licenças, sete plataformas, soak/RSS ou os demais requisitos da auditoria. A meta integral permanece ativa.
