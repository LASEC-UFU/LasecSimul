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
