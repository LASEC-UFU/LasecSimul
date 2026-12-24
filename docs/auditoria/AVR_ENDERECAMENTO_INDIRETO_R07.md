# Endereçamento indireto AVR e programa C com pilha — R07 parcial

O interpretador próprio completa as formas **LD/ST X/Y/Z**, com ponteiro
preservado, pós-incremento e pré-decremento, e **LDD/STD Y/Z+q**, com q de
0 a 63, nos perfis finitos ATmega328P e ATmega32U4. Antes, somente X+ estava
implementado, restrito à SRAM. A ampliação permite executar mais código C
compilado que usa arrays, estruturas e variáveis locais na pilha.

Os acessos compartilham o caminho existente de LDS/STS e IN/OUT: registradores
0..31, SP em 0x5d/0x5e, SREG em 0x5f, callbacks no restante de I/O e SRAM
validada pelo tamanho do perfil. São dois ciclos AVRe, endereçamento de
16 bits e uma palavra de instrução. O PC pode passar da última palavra
para zero. Incrementos e deslocamentos são calculados no domínio de 16 bits;
endereços sem backing são recusados. Não há suporte implícito a RAMPX/Y/Z,
memória externa ou outras variantes de núcleo AVR.

As combinações com atualização automática e operando no mesmo par do
ponteiro têm resultado arquitetural indefinido e continuam sendo recusadas
com ENOTSUP. Nas formas sem atualização, o operando pode pertencer ao par.
O pré-decremento é aplicado à cópia candidata antes de acessar aliases do
arquivo de registradores; o pós-incremento ocorre depois do acesso.
Falha de callback, endereço inválido, overflow e orçamento curto preservam
CPU, SRAM e parâmetro de ciclos consumidos. Os callbacks continuam sujeitos
ao contrato anterior: não podem reentrar nem produzir efeitos quando falham.

Referência: [Microchip, AVR Instruction Set Manual DS40002198C](https://www.microchip.com/content/dam/mchp/documents/MCU08/ProductDocuments/ReferenceManuals/AVR-InstructionSet-Manual-DS40002198.pdf),
seções 6.66–6.68 e 6.114–6.116. Os custos e regras correspondem ao recorte
AVRe; o teste de software não certifica a temporização física de uma placa.

## Verificação

`avr_indirect_test.c` descreve os modos e calcula o resultado esperado
separadamente do decoder. Por compilador, executa **3.551.616 casos**:

- Todos os 65.536 valores de ponteiro, nove modos, leitura/escrita e os dois
  tamanhos de SRAM, com q=0 e operando r17.
- Todos os 64 deslocamentos e 32 operandos nas formas Y/Z+q, e todos os
  operandos nos demais modos, em 23 bases que incluem aliases, limites de
  SRAM e wrap. Cada combinação verifica I/O ausente, sucesso e falha.
- Custo decodificado, orçamento de um ciclo, estado completo da CPU e SRAM,
  última borda de I/O no ciclo 18 para início em 17, wrap do PC e IRQ delay.
- Recusa de overflow de ciclos/instruções/eventos, backing sobreposto e
  callback de escrita ausente, antes de qualquer efeito externo.

**2.908.524 execuções por compilador terminam em recusa esperada**, sobretudo
por endereços fora da SRAM finita. Isso não representa falha da campanha.

`test_avr_indirect_controls.py` introduz sete defeitos privados: custo de um
ciclo, perda do bit alto de q, endereço anterior ao pré-decremento, ausência
do pós-incremento, aceitação de combinação indefinida, ausência do recibo de
I/O e acesso ao estado antigo nos aliases. Cada variante deve compilar com
`-Werror` ou `/WX` e então ser rejeitada semanticamente: **14 controles**,
além dos dois positivos. Nenhuma variante é ligada ao produto.

## Corpus C pelo Core

`avr_indirect.c` é um programa próprio ligado ao CRT real do avr-gcc. Ele
transforma oito bytes por ponteiros, usa uma área volatile de 64 bytes na
pilha e retorna um resultado adicional. O disassembly somente de `transform`
confirma LD/ST X e LDD/STD Y+63 emitidos pelo compilador; o runner confere
também os endereços dos símbolos do ELF. Não há patch no CRT ou biblioteca.

O carregador ELF real do Core e a API checked executam os dois modelos,
hosts GCC/MSVC e rotas estática/DLL. São 256 entradas e 19 partições de
orçamento por combinação: **38.912 execuções novas**. Verificam oito bytes
transformados, soma retornada, entradas preservadas, SP restaurado, região
de guarda na SRAM, r1 zerado e contadores iguais entre partições. A execução
precisa alcançar o marcador próprio 0xffff depois dos resultados; parar em
outra instrução não implementada reprova o teste.

Os builds isolados novos passaram em **75/75 testes por compilador** e
repetiram o corpus CRT/lógica/GPIO, os 112 casos Scheduler e os 20 controles
negativos da API. Foram reconstruídos os providers AVR sem alterar layout
ou versão da ABI. O provider ARM não foi recompilado nesta etapa.

## Evidência e limites

[Manifesto e evidência textual](execucao/r07-avr-indirect/manifesto.json)
preservam fontes, comandos, logs, hashes de ferramentas, ELF, descritores e
DLLs. O ZIP contém texto; não contém binários, SDK ou logs privados do PC.
Os builds usaram no máximo dois jobs, em fases sequenciais entre compiladores.

A primeira passagem completa passou nos dois compiladores. O controle com
`/WX` revelou depois uma comparação signed/unsigned no próprio teste; foi
corrigido somente o tipo da constante. A campanha completa foi repetida em
cópias dos builds, preservando os originais, e os controles foram retomados
em pasta nova. Comandos, logs e o teste anterior à correção ficam no histórico
da evidência. A repetição recompila o teste alterado e registra quais objetos
permanecem idênticos; não representa uma segunda reconstrução integral.
No GCC, 112/113 objetos copiados permaneceram idênticos, mudando somente o
teste corrigido. No MSVC, foram 112/116: além do teste, mudaram três objetos
de identificação/probe do CMake. Os providers mantiveram os mesmos hashes.

Esta entrega amplia a ISA e o corpus C no carregador do Core. Não repete a
matriz completa de circuitos elétricos, não aprova o framework Arduino,
Uno/Leonardo completos, nem demonstra ganho de desempenho. A regressão
IRQ100k, sete plataformas completas, periféricos/fidelidade, lifecycle global,
fonte/build/CI/licenças independentes, soak/RSS e fatores globais de velocidade
continuam abertos. A meta integral da auditoria permanece ativa.
