# Primeiro experimento AVR

O recorte inicial abaixo é histórico. A ampliação por blocos e branches está registrada ao final; não representa aceite Uno/Leonardo.

R07 começa com um interpretador próprio isolado de sete instruções AVRe: NOP, LDI, ADD, ADC, SUB, SBC e RJMP. Ele não está registrado na API de CPU nem selecionável como backend do produto. A primitiva de uma instrução existe para o ensaio de conformidade; a futura API de execução precisa trabalhar por orçamento, conforme o contrato existente.

A forma experimental tem 32 registradores de oito bits, SREG, PC em palavras com 14 bits, contador de ciclos e Flash somente leitura de 32 KiB. Não representa ainda um descritor ATmega328P/32U4. Não possui SRAM/I/O/EEPROM, IRQ, pilha, reset, timers, USB, fuses ou firmware Arduino. Formas de Flash diferentes são recusadas; opcode ausente não vira NOP. Orçamento insuficiente, entrada inválida e overflow do contador recusam a instrução sem modificar estado nem saída.

A implementação foi escrita a partir da semântica do [manual oficial Microchip DS40002198B](https://ww1.microchip.com/downloads/en/DeviceDoc/AVR-InstructionSet-Manual-DS40002198.pdf), nas entradas das sete instruções. Não foi copiado um interpretador externo. Aritmética usa operações de byte e expressões de sinais; o oráculo usa inteiros ampliados, intervalos assinados e empréstimo/carry de nibble. SBC conserva o Z anterior quando o resultado é zero; ADC calcula Z pelo próprio resultado.

Passaram 2.097.152 combinações aritméticas por compilador: quatro operações, todos os pares de bytes, carry/Z anteriores e preservação dos bits I/T na seleção ensaiada. Também passaram LDI, salto relativo negativo, wrap do PC, opcode ausente, budget e overflow. A campanha verifica o caminho de decodificação com registradores distintos nos dois fragmentos de codificação; não cobre ainda todos os pares/aliases de registradores nem todos os opcodes possíveis. Não se alega conformidade completa AVRe.

GCC e MSVC compilaram o ensaio com warnings como erros. Builds portáteis novos do Engine passaram em 47/47 testes por compilador. Um variante privado que sobrescreve incorretamente o Z de SBC foi rejeitado pelo teste. [Manifesto, comandos, logs e hashes](execucao/r07-avr-first/manifesto.json) preservam a evidência, sem binários.

Próximos gates: ampliar decodificação/aliases e corpus diferencial; implementar espaços Harvard e acesso de dados; IRQ/pilha/reset; comparar custo e manutenção com alternativa TCG antes de escolher o backend; descritores finitos Uno/Leonardo e demais variantes; firmware real e integração temporal/Core. Não há benchmark nem decisão definitiva a favor do interpretador nesta etapa. R07 e a auditoria completa permanecem abertos.

## Ampliação: branches e orçamento por bloco

O protótipo agora executa nove famílias, acrescentando BRBS/BRBC. A função experimental `lq_avr_prototype_run` recebe orçamento de ciclos e informa instruções/ciclos concluídos e status. Uma instrução cujo custo ultrapassa a sobra não começa; o consumidor conserva o saldo. Falhas tardias informam o progresso já concluído, inclusive overflow do contador. A função de passo permanece como primitiva interna de conformidade, sem impor chamada externa por instrução na futura integração.

A rodada GCC/MSVC verificou 1.572.864 combinações de branches por compilador: dois sentidos de condição, oito bits SREG, todos os valores SREG, offsets de -64 a +63 e três origens do PC, incluindo wrap. O teste confere custo, destino, flags preservadas e recusa atômica de orçamento curto. Outros 4.096 casos verificam os 32x32 pares de registradores das quatro operações aritméticas, incluindo aliases, contra o caminho fixo anteriormente validado pelo oráculo independente. Isso amplia a cobertura de decodificação, não cria um segundo oráculo independente de ALU.

Um programa próprio LDI/ADD/BRBC termina após 513 instruções e 768 ciclos. As 19 divisões de orçamento, de um a 19 ciclos por chamada, mantêm o saldo insuficiente e chegam ao mesmo estado, contadores e opcode ausente. O teste também verifica falha de contador depois de uma instrução concluída. A campanha anterior de 2.097.152 combinações aritméticas passou novamente por compilador.

Os builds portáteis novos passaram em 48/48 testes GCC e MSVC. As compilações diretas usaram warnings como erros. Variantes privadas cobrando um ciclo para todo branch foram rejeitadas nos dois compiladores. [Evidências e runner](execucao/r07-avr-blocks/manifesto.json); comandos reproduzíveis em `test_avr_experiment.py`. Dois avisos de compilação do teste foram corrigidos antes da rodada final, sem relaxar os controles.

Continuam ausentes dados/Harvard completos, stack/IRQ/periféricos, cancelamento concorrente, perfil de chip, corpus Arduino e comparação TCG. Não há alegação de throughput, ciclos físicos de placa ou backend AVR selecionável no produto.

## Memória: primeira fatia Harvard e dados

A ampliação seguinte acrescenta LDS/STS de duas palavras e LPM nas formas implícita, Rd,Z e Rd,Z+. São 12 mnemônicos no experimento. PC continua em palavras; LPM usa Z em bytes e lê backing de Flash separado da SRAM. O estado pode tomar emprestada uma janela SRAM em 0x100, com tamanho explícito; os testes usam janelas sintéticas de 2.048/2.560 bytes, sem promover um perfil de chip.

O espaço de dados 0..31 compartilha os registradores e 0x5f compartilha SREG. Outros endereços de I/O são recusados; além da SRAM é erro de faixa. Não há banco genérico de zeros para disfarçar periféricos ausentes. Acesso de memória recusa sobreposição entre Flash, SRAM e estado da CPU. A configuração e os buffers pertencem ao chamador e precisam permanecer válidos durante a chamada. Não há programação de Flash ou EEPROM.

LDS/STS consomem duas palavras e dois ciclos neste recorte AVRe; LPM consome três ciclos. A última palavra da Flash não pode iniciar LDS/STS: o experimento recusa a instrução truncada, sem supor semântica de wrap não demonstrada. Z fora da Flash e combinações indefinidas LPM r30/r31,Z+ são recusadas; o teste atual exerce explicitamente r30. Isso delimita o experimento, não certifica todas as regras de silício. Orçamento insuficiente não modifica registradores, PC, contador ou SRAM.

Por compilador, passaram 262.144 combinações de acesso de dados (todos os endereços de 16 bits, leitura/escrita, duas janelas SRAM), com oráculo de faixa/alias/valor; e 98.304 leituras de Flash (todos os 32.768 endereços nas três formas LPM), incluindo paridade byte alto/baixo, incremento de Z e orçamento curto. Os testes de ALU, branches e blocos anteriores passaram novamente. As formas LDS/STS ainda não têm todos os aliases de registrador exercitados; endereçamento indireto de dados, stack e IRQ continuam ausentes.

Builds novos: 49/49 testes portáteis GCC e MSVC; compilações diretas com warnings como erros. Quatro controles foram rejeitados: custo errado de branch e endereço LPM dividido por dois, em cada compilador. [Manifesto de memória](execucao/r07-avr-memory/manifesto.json), logs e comandos preservam a rodada final. O runner `test_avr_experiment.py` reproduz a campanha. Ainda faltam comparação TCG, chip/periféricos, firmware real e integração Core.

## Pilha, chamadas e registradores internos

PUSH/POP, RCALL/RET e IN/OUT ampliam o experimento para 18 mnemônicos. SP de 16 bits é inicializado explicitamente pelo chamador; não se simula um reset de placa. SPL/SPH em 0x5d/0x5e compartilham o SP usado pela pilha, inclusive via LDS/STS. IN/OUT usam endereços de I/O, convertidos ao espaço de dados; apenas SP/SREG estão disponíveis nessa janela. Outros I/O continuam recusados.

Pilha usa SRAM interna do recorte: PUSH grava antes de decrementar; POP incrementa antes de ler. RCALL guarda o endereço em palavras de duas bytes, com byte baixo no endereço inicial do SP e alto no seguinte endereço descendente; RET recompõe e verifica a faixa do PC experimental antes de alterar estado. Pré-validação cobre todos os bytes necessários, evitando uma escrita parcial em chamada sem espaço. Retornos fora dos 14 bits e pilha fora da SRAM são recusados, sem alegar reprodução de comportamento indefinido de um chip físico. Custos AVRe deste recorte: PUSH/POP dois, RCALL três e RET quatro ciclos.

A semântica de chamada e pós-decremento/pré-incremento foi conferida no manual Microchip citado acima. A ordem dos bytes foi também inspecionada na [referência QEMU AVR](https://github.com/qemu/qemu/blob/master/target/avr/helper.c); isso é consulta funcional, não execução diferencial nem comparação de desempenho com TCG. O código próprio mantém as pré-validações e o contrato experimental de recusas.

O teste varre todos os SP de 16 bits, quatro operações e duas janelas SRAM: 524.288 casos por compilador, com oráculo independente de endereços, valores, PC e custo, incluindo orçamento curto. As 2.048 combinações de registrador/endereço IN/OUT verificam aliases e recusas. Um programa aninhado RCALL/PUSH/RCALL/LDI/RET/POP/RET termina com PC/SP/restauração esperados, sete instruções e 19 ciclos. A nova matriz de dados também cobre SPL/SPH.

A campanha final passou em 50/50 testes portáteis por compilador, GCC e MSVC. Compilações diretas mantiveram warnings como erros. Além dos controles anteriores, duas variantes privadas gravando o byte baixo duas vezes no retorno foram rejeitadas. [Manifesto de pilha](execucao/r07-avr-stack/manifesto.json), comandos e logs preservam a evidência. IRQ/RETI, latências de habilitação, reset, periféricos e firmware Arduino permanecem pendentes; escrever o bit I de SREG ainda não admite interrupções. Não há alegação de backend de placa ou de v1 concluída.

## Admissão experimental de interrupções

A etapa posterior acrescenta BSET/BCLR (incluindo aliases SEI/CLI) e RETI. O chamador fornece uma tabela estável de até 64 endereços em palavras e publica pendências por uma API **serializada**. Menor índice tem prioridade; não há controlador de chip, máscaras periféricas, linha de nível, reassert automático ou request concorrente. A tabela é emprestada, precisa permanecer válida e não pode compartilhar armazenamento com SRAM/estado da CPU.

Com I habilitado e sem atraso pendente, a entrada custa quatro ciclos, salva o PC atual na pilha, limpa I e a pendência selecionada e desvia ao endereço fornecido. Não conta como instrução aposentada. O orçamento precisa admitir a entrada inteira. RETI recompõe PC/SP, habilita I e preserva as outras flags atuais, sem restaurar SREG automaticamente. SEI e RETI deixam executar uma instrução completa antes da próxima admissão. O atraso é medido em instruções, inclusive quando a próxima custa dois ciclos; orçamento curto não consome esse atraso. Referência: [Microchip, Reset and Interrupt Handling](https://onlinedocs.microchip.com/oxy/GUID-0EC909F9-8FB7-46B2-BF4B-05290662B5C3-en-US-12.1.1/GUID-D7FDA569-DE8E-4844-93E5-3A7FD0B9DA02.html).

O run informa ciclos e instruções separadamente também durante IRQ. Falta de pilha, overflow do contador, tabela/índice inválido e sobreposição de armazenamento são recusados antes da mutação correspondente. Não se implementam sleep/wake, vetores de reset/boot/fuses ou latências de escrita de SP de um chip; a regra para habilitar IRQ por escrita genérica em SREG ainda não tem aceite específico. Tabela apontando direto para RETI é um fixture: não inclui o custo de um JMP de uma tabela vetorial real.

Passaram por compilador os 4.096 pares de prioridade entre 64 entradas, preservação de PC em palavras e das flags fora de I, custo de entrada separado, orçamento curto e RETI. Outros 2.048 pares de bit/valor exercitam BSET/BCLR. O programa de latência testa SEI, LDS de dois ciclos, duas admissões, instrução após RETI, CLI bloqueando a pendência seguinte e retirada da pendência. Um handler altera uma flag antes de RETI e confirma que ela não é restaurada automaticamente.

Builds novos: 51/51 testes portáteis GCC e MSVC. O corpus anterior passou novamente. O runner passou oito controles negativos, incluindo variantes sem atraso de SEI/RETI, uma por compilador. [Manifesto IRQ](execucao/r07-avr-irq/manifesto.json), fontes das variantes, comandos e logs preservam a rodada final. Ainda faltam controlador/periféricos de chip, reset, instruções adicionais e corpus diferencial/Arduino, comparação TCG e integração Core.

## Formas finitas e inicialização de CPU

O protótipo aceita agora nomes exatos `atmega328p` e `atmega32u4` por uma fábrica de metadados própria. Ambos têm Flash de 32 KiB; SRAM em 0x100 é de 2.048 ou 2.560 bytes, com topo em 0x8ff/0xaff. A tabela do 328P contém 25 IRQs; a do 32U4 tem 42 posições, com números vetoriais 5/6/8/13/14/15 reservados. A API usa índice zero para o primeiro IRQ, excluindo reset, e endereços em palavras; slots reservados retornam erro.

Memórias/vetores foram conferidos nos headers avr-libc fixados em [86f504ec](https://github.com/avrdudes/avr-libc/tree/86f504ec286fd70ff219760f42e612fe8e52a40e), sem copiar sua implementação para o motor. `references.json` registra URLs, hashes e números de vetor extraídos e comparados à especificação finita. As fontes de hardware são o [datasheet 328/P](https://ww1.microchip.com/downloads/en/DeviceDoc/ATmega48A-PA-88A-PA-168A-PA-328-P-DS-DS40002061B.pdf) e o [datasheet 16U4/32U4 disponibilizado pela Arduino](https://content.arduino.cc/assets/Atmel-7766-8-bit-AVR-ATmega16U4-32U4_Datasheet.pdf). Não se herda aceite de 328PB, 328 sem P ou outros ATmega.

`init` exige SRAM do tamanho exato e armazenamento separado. `reset_cpu` preserva SRAM e perfil e reinicia PC, SP, SREG, pendências, atraso e contadores para uma nova época de CPU. PC inicial é parâmetro explícito e pode apontar para a área de boot; não se interpretam BOOTRST, BOOTSZ, IVSEL ou reset cause. O teste varre todos os 16.384 PCs por alvo. Zerar registradores gerais é política determinística do emulador, não promessa sobre seu valor no silício. Não há reset de periféricos nem do relógio virtual do Core; usar esta função como reset quente integrado exigirá o contrato temporal correspondente.

Passaram 32.768 origens de inicialização/reset e 67 pedidos de vetor por compilador, incluindo as recusas reservadas, tamanhos incorretos, nomes desconhecidos, sobreposição de memória e origem fora da Flash. Também se exerceu o último IRQ de cada perfil e reset posterior preservando SRAM alterada. Builds portáteis novos: 52/52 GCC e MSVC; oito controles negativos anteriores foram repetidos. [Manifesto dos perfis](execucao/r07-avr-profiles/manifesto.json) preserva a evidência. Houve correção de indentação no teste antes da rodada final, sem relaxar warnings como erros.

Essas são formas parciais de CPU, não descritores `.lqchip`, placas registradas ou promessa de periféricos implementados. EEPROM, USB, timers/GPIO, clock/fuses, bootloader, firmware real e integração continuam pendentes. Outros ATmega ainda exigem lista finita e gates próprios; não se promete suporte genérico à família.

## Primeiro smoke C compilado

Foram instalados somente os três pacotes AVR resolvidos pelo MSYS2, sem atualizar o GCC host: avr-gcc 16.1.0, binutils 2.47 e avr-libc 2.3.1. O runner registra hashes dos executáveis selecionados, cc1/as/ld e specs dos dois alvos e verifica sua identidade ao final. Isso não constitui a distribuição reconstruível completa de R02. Os artefatos anteriormente protegidos permaneceram inalterados.

`fixtures/avr_sum.c` é fonte própria que lê um byte volátil em SRAM, soma a sequência descendente até zero e grava o resultado. Foi compilado para os dois MCUs com `-Os -nostdlib`, entry em zero, sem CRT, Arduino core ou periféricos. A sequência emitida usa LDS/LDI/ADD/SUBI/BRNE/STS. SUBI era ausente e foi acrescentada; imediato, destino e flags foram testados com oráculo inteiro independente em 8.388.608 casos por compilador, cobrindo 16 registradores, todos os valores/imediatos e estados de flags selecionados.

O final do programa contém um sentinela explícito 0xffff: o harness exige a recusa ENOTSUP nesse ponto, sem transformar opcodes ausentes em sucesso. O laço tem n iterações (256 quando a entrada é zero), 3n+3 instruções e 4n+4 ciclos no código emitido; o valor de saída é comparado à soma calculada independentemente. Não se mede velocidade host neste ensaio.

Passaram 256 entradas e 19 partições de orçamento em cada combinação de perfil e compilador host: 4.864 execuções por combinação, 19.456 no total. Contadores, SRAM não usada, entrada e SP também foram verificados. GCC e MSVC compilaram os clientes com warnings como erros. Os builds portáteis novos passaram em 53/53 testes por compilador. Dez controles negativos foram rejeitados, incluindo duas variantes SUBI que descartam o nibble alto do imediato.

[Manifesto do C compilado](execucao/r07-avr-compiled-c/manifesto.json), disassembly, comandos e logs preservam a rodada. Nenhum binário/toolchain ou código vendor foi incluído no pacote público; o fonte do fixture está no repositório. O Engine portátil continua sem exigir o cross-compiler; o runner ampliado o exige explicitamente. Isso é um primeiro programa compilado, não boot de firmware Arduino, loader ELF geral, aceite ISA completo ou comparação com TCG/simulador externo. Esses gates, periféricos e integração Core continuam abertos.

## Startup CRT, dados inicializados e BSS

O fixture próprio `avr_crt.c` foi ligado normalmente ao startup avr-libc dos dois alvos, sem `-nostdlib`. Ele contém um byte inicializado em três, um byte BSS, entrada volátil e laço de soma. O runner coloca SRAM em 0xa5 e r1 em 0xa5 antes do boot, para verificar os efeitos reais do startup em vez de depender da inicialização determinística do protótipo.

O caminho emitido exigiu EOR, CP/CPC, CPI/SBCI, JMP/CALL e LD/ST X+, acrescentados nesta etapa. JMP/CALL decodificam as duas palavras e recusam destinos fora da Flash experimental de 32 KiB ou instrução truncada. CALL empilha, em dois bytes, o endereço da instrução após suas duas palavras. X+ é limitado a SRAM nesta fatia e recusa operandos r26/r27 e acesso a espaços ausentes; não se alega implementação geral do endereçamento indireto. EOR preserva C/H/I/T; comparações atualizam flags sem escrever o operando, e CPC/SBCI conservam o Z acumulado.

Passaram por compilador 2.097.152 combinações de comparação/subtração imediata com carry, 65.536 pares EOR, todos os 16.384 destinos internos de JMP e CALL e 2.048 posições SRAM de LD/ST X+. O oráculo aritmético usa inteiros ampliados. As comparações ainda não cobrem todos os aliases de registrador nessa matriz; demais modos de memória e ISA continuam pendentes.

O programa ligado passou em 19.456 execuções: dois perfis, dois clientes host, 256 entradas e 19 partições de orçamento. Confirmou cópia Flash→`.data`, limpeza de `.bss`, r1, SP, entrada em `main`, soma e memória não usada. Para o código do toolchain fixado, o caminho até `main` custa 38 instruções/55 ciclos; o total é 3n+43 instruções e 4n+63 ciclos. Isso é uma verificação independente do caminho emitido, sem alegação de ciclos físicos completos ou throughput. A regressão sem CRT passou novamente em outras 19.456 execuções.

Builds portáteis novos: 54/54 GCC e MSVC; compilações diretas com warnings como erros. Foram rejeitados doze controles negativos, incluindo duas variantes que escrevem o resultado da comparação no operando. [Manifesto CRT](execucao/r07-avr-crt/manifesto.json) preserva comandos, hashes dos objetos/libraries de runtime consultados e logs. Disassemblies completos do runtime de terceiros e binários ficaram privados; seus hashes são registrados, sem incluí-los no pacote público.

O harness carrega uma imagem BIN extraída do ELF pelo objcopy; não implementa loader ELF/HEX de produto. Arduino core, interrupções/periféricos reais do chip, EEPROM/programação de Flash, comparação com TCG/simulador independente e integração Core continuam pendentes. A escolha do backend AVR ainda não foi concluída pelo sucesso deste smoke.

## Primeiro GPIO digital e fronteira I/O

A CPU experimental agora aceita callbacks de leitura/escrita para o I/O não implementado internamente. IN/OUT e LDS/STS usam o mesmo endereço de dados; SP/SREG permanecem internos. O callback recebe o índice zero-based do último ciclo da instrução. Depois de um acesso externo bem-sucedido, o run informa `io=true` e devolve o controle imediatamente, conservando o saldo não consumido para o chamador assentar as consequências antes de continuar. Falhas preservam CPU/counters; o contrato exige que callbacks não tenham efeitos ao falhar nem reentrem ou alterem a CPU.

`gpio.c` é um modelo próprio digital finito de PIN/DDR/PORT: B/C/D no 328P e B/C/D/E/F no 32U4, com máscaras dos bits presentes. DDR escolhe direção; PORT define latch/pull-up local; escrever um em PIN alterna o latch. A semântica foi conferida na [documentação Microchip de I/O](https://developerhelp.microchip.com/xwiki/bin/view/products/mcu-mpu/8-bit-avr/structure/ioports/) e nos mapas dos dois alvos citados acima. Isso modela registradores, não o mux físico: fuses, cristal/reset/JTAG, USB e demais funções alternativas não estão implementados.

Entradas externas são snapshots digitais serializados; entrada flutuante sem pull-up lê zero por política determinística. Drive externo em saída e mudança de direção para um pino externamente dirigido são recusados, em vez de inventar resultado de contenção. Não há solver analógico, sincronizador de entrada ou MCUCR/PUD. Outros registradores continuam ENOTSUP. O modelo verifica tempo I/O não retroativo e preserva estado/saída em recusas. Reset de CPU preserva callbacks, mas a época/reset do periférico é explícita e separada.

Passaram 392 casos válidos de direção/latch/drive em bits presentes, além dos controles de bits ausentes, toggle, endereços não implementados, timestamp antigo, configuração inválida e overflow do contador I/O. O teste CPU confirma acesso de dois ciclos com callback no índice um e acessos seguintes nos índices dois/três, sempre retornando ao host antes da próxima instrução. Também confere orçamento insuficiente e preservação da ligação no reset.

O C próprio `avr_gpio.c`, ligado ao CRT real dos dois alvos, configura DDRB e alterna PORTB. Passaram 76 execuções (19 partições, dois perfis e dois clientes host), com writes nos índices de ciclo 14/15/16, 17 ciclos e 12 instruções ao todo. Não há observação gráfica ou elétrica nesse ensaio. Os programas C/CRT anteriores foram repetidos.

Builds portáteis finais: 55/55 GCC e MSVC, compilações diretas com warnings como erros. Dezesseis controles negativos passaram, incluindo variantes que substituem toggle por atribuição e que deixam executar instruções após I/O sem retornar ao host. [Manifesto GPIO](execucao/r07-avr-gpio/manifesto.json), comandos, hashes e logs preservam a evidência; binários e disassembly de runtime de terceiros ficaram privados. Permanecem pendentes adaptação ao Core, propagação elétrica/IRQ, demais IPs, Arduino e comparação de backend.
