# Relógio fracionário em C no AVR/Core — R07 parcial

O componente AVR executa agora um programa próprio C com inicialização avr-libc, ISR do Timer0, leitura protegida por CLI/SREG e contador de 32 bits. **Não é o core Arduino, nem certifica `millis()`/`micros()`/`delay()` desse framework.** É uma ampliação do corpus compilado sobre a [integração Timer0](AVR_TIMER0_CORE_R07.md), com quatro instruções adicionais da ISA experimental.

## Instruções e contrato

O compilador exigiu MOV e ADIW no ISR fracionário. A implementação acrescenta a família relacionada MOV/MOVW/ADIW/SBIW, confrontada com o [manual de instruções Microchip DS40002198](https://www.microchip.com/content/dam/mchp/documents/MCU08/ProductDocuments/ReferenceManuals/AVR-InstructionSet-Manual-DS40002198.pdf):

- MOV e MOVW custam um ciclo, copiam os operandos originais e preservam SREG, inclusive quando origem/destino coincidem.
- ADIW/SBIW custam dois ciclos, operam nos quatro pares superiores e aceitam constantes de seis bits. Atualizam V/N/Z/C/S e preservam I/T/H. Não usam carry anterior como operando.
- O decodificador puro informa os mesmos custos usados na execução. Orçamento insuficiente recusa a instrução sem consumir ciclos ou alterar estado/saída; begin/finish do provider continua usando esse contrato, sem executar uma metade do par.
- A API checked e suas tabelas não mudam de versão/layout. Para executar o novo corpus é necessário usar o provider compilado com esta ampliação; uma DLL antiga com recibos ainda pode não implementar essas instruções. ISA completa permanece pendente.

`avr_word_move_test.c` passou por compilador em **33.554.432 combinações ADIW/SBIW** e **17.039.360 MOV/MOVW**. O oráculo aritmético usa intervalos matemáticos assinados/não assinados, separado das fórmulas de bits da implementação. São verificados flags, pares/constantes, ciclos, PC, instruções aposentadas, preservação de outros registradores, sobreposição e recusa por orçamento curto.

O teste não depende de configuração de periféricos para aprovar a ISA. A execução compilada no Core é uma evidência adicional, não substitui o oráculo.

## Programa C

`avr_clock_core.c` é código próprio, sem fontes Arduino. Timer0 usa Fast PWM fixo e /64 a 16 MHz: cada overflow representa 1.024 µs. O ISR soma um milissegundo e três unidades fracionárias de oito microssegundos; 125 dessas unidades acrescentam outro milissegundo.

Para exercitar imediatamente a transferência fracionária e o carry entre palavras, o teste inicializa o contador em 65.534 e a fração em 124. Após quatro overflows, espera os pares contador/fração **65536/2, 65537/5, 65538/8, 65539/11**. Essa origem artificial é um estímulo de teste, não tempo transcorrido desde um reset real.

A aplicação chama uma função não inline que salva SREG, desabilita IRQ, lê os quatro bytes e restaura SREG. Quando o contador alcança 65.539, publica um marcador na SRAM e dirige PB5 em alto. A inicialização de `.data`, as chamadas, prólogo/epílogo do ISR e RETI vêm do binário compilado. O corpus usa avr-libc/toolchain instalados e suas identidades registradas; não se distribuem seus binários/fontes ou disassembly do CRT nesta evidência. Os logs de disassembly selecionam somente as três funções próprias.

## Evidência

- [Engine, DLLs e regressões](execucao/r07-avr-relogio-c-engine/manifesto.json): builds novos GCC/MSVC, **65/65 testes por compilador**, 38.912 execuções CRT do corpus anterior, 152 GPIO, 112 casos Scheduler, 42 regressões ARM, compatibilidade/recusa do provider anterior e 20 controles semânticos da API.
- [Controles das instruções](execucao/r07-avr-relogio-c-controles/manifesto.json): oito variantes compiladas/rejeitadas, quatro por compilador. Defeitos: word com um ciclo, carry suprimido, MOV que altera flags e MOVW com byte alto incorreto. As compilações diretas usam `-Werror`/`/WX`.
- [C no Core e regressões](execucao/r07-avr-relogio-c-core/manifesto.json): **60 épocas do programa C**, dois chips × 14 combinações fator/origem mais um provider cruzado por chip, com duas épocas por caso. Os fatores são 1/1,5/2/2,5/3/Livre/troca; origens iniciais 0 e 123.456.789 ns, acrescidas de 12.345 ns na época seguinte. O Core é MSVC; providers são GCC/MSVC.
- Na mesma campanha passaram novamente **264 épocas Timer0** (256 positivas, quatro falhas de recurso ausente, quatro recusas sem recibos), **60 GPIO, 32 IPC e 12 casos F411**. Os 80 objetos comuns do build isolado conservaram o hash.
- [Executável oficial](execucao/r07-avr-relogio-c-produto/manifesto.json): alvo `lasecsimul-core` compilado/religado no build isolado. Instalação e providers históricos protegidos foram preservados.

As observações do programa C ocorrem em janelas de 1,3/2,3/3,3/4,3 ms locais, verificando os quatro pares, ausência/presença do marcador e 4,807692 V no pad carregado após a publicação final. Não são certificação de borda exata do ISR ou ensaio exaustivo de todas as fases de chegada de IRQ durante a leitura protegida. As fronteiras exatas do fixture assembly continuam na regressão Timer0 anterior.

Reprodução: `test_avr_loader.py --output <pasta-nova> --avr-checked --arm-provider <dll-arm-aceita> --legacy-avr-provider <dll-antiga>`; `test_avr_word_move_controls.py --output <outra-pasta>`; `test_avr_gpio_core.py --clock-c --timer0 --ipc --avr-manifest <report-loader> --avr-gcc <dll-nova> --avr-msvc <dll-nova> ...`. Os demais argumentos de dependências/providers e os comandos efetivamente usados constam dos manifests.

## Ganhos e pendências

O avanço é funcional: um programa C de temporização atravessa CRT, CPU, Timer0, IRQ, pilha, SRAM e circuito. O teste de carry evita aprovar apenas incrementos pequenos em um byte. Os custos de execução do corpus e as novas instruções não foram tratados como benchmark de produto; não se anuncia ganho de throughput, 3x sustentado ou resolução de IRQ100k.

Continuam faltando a integração efetiva com core Arduino e corpus amplo, demais instruções, phase-correct/PWM nos pads, fontes externas/PRR/outros periféricos/placas e comparação independente. Permanecem ativos todos os demais gates da auditoria: Xtensa/Due/F411 completos, velocidades e instrumentos globais/FPGA/CLP/áudio, desempenho, soak, precisão/bancada e distribuição/licenças reconstruíveis.
