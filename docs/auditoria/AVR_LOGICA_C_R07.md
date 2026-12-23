# Lógica de bytes AVR e programa C — R07 parcial

O interpretador próprio acrescenta **AND, OR, ANDI, ORI, COM e SWAP**.
EOR já existia e passou a compartilhar a seleção das operações lógicas,
com regressão ampliada. O decoder de custo e a execução reconhecem as mesmas
formas de um ciclo. Não houve mudança de layout/versão da API checked.
É necessário um provider novo para executar estas instruções antes ausentes.

AND/OR/ANDI/ORI/EOR atualizam N/Z/S, limpam V e conservam I/T/H/C.
COM também força C; SWAP conserva o SREG inteiro. Operações imediatas
alcançam somente r16..r31; as formas de registrador cobrem r0..r31.
Referências: [AND/SREG](https://onlinedocs.microchip.com/oxy/GUID-0B644D8F-67E7-49E6-82C9-1B2B9ABE6A0D-en-US-23/GUID-FFD08331-9D26-4BBC-B586-BBE5BEEC7F29.html),
[COM no manual](https://ww1.microchip.com/downloads/en/DeviceDoc/AVR-InstructionSet-Manual-DS40002198.pdf#page=64)
e [SWAP/SREG](https://onlinedocs.microchip.com/oxy/GUID-0B644D8F-67E7-49E6-82C9-1B2B9ABE6A0D-en-US-23/GUID-0CB55A2D-6AAB-4C3E-9A8F-3ADD855D4EE1.html).
Isso descreve o custo ISA deste recorte, não precisão física integral do chip.

## Oráculo e corpus

`avr_logic_test.c` calcula a tabela-verdade por extração aritmética de bits,
separada dos operadores de byte da implementação. Por compilador:

| Grupo | Combinações |
|---|---:|
| AND/OR/EOR, todos os bytes e 256 estados iniciais de SREG | 50.331.648 |
| ANDI/ORI, todos os bytes/imediatos e 256 estados de SREG | 33.554.432 |
| COM/SWAP, 32 destinos, todos os bytes e SREG | 4.194.304 |
| Todos os pares de registradores, incluindo aliases | 786.432 |

Há ainda recusa atômica de orçamento curto/overflow, conferência do custo
decodificado, opcode vizinho não implementado e wrap do PC. São verificadas
preservação dos demais registradores, contadores, IRQ delay e ausência de IO.

`test_avr_logic_controls.py` compila versões privadas com seis defeitos:
AND trocado por OR, imediato sem nibble alto, carry lógico perdido, carry de
COM perdido, SWAP alterando flags e custo de dois ciclos. Os controles usam
`-Werror`/`/WX`: precisam compilar e depois ser rejeitados pelo teste semântico.

O programa próprio `avr_logic.c` atravessa CRT, loader ELF do Core e API checked,
nas rotas estática e DLL, para 328P/32U4 e hosts GCC/MSVC. Recebe 256 pares
determinísticos de entrada, publica sete resultados em RAM e dirige GPIO.
Cada entrada é repetida em 19 partições de orçamento: **38.912 execuções**.
Todas preservam resultados, contadores entre partições e fronteiras de IO.
No cliente, `0xffff` é um marcador deliberado de término: a parada precisa
ocorrer nesse PC, com os resultados já prontos, e não em uma instrução lógica
ausente. O firmware de circuito abaixo usa um laço válido e mantém saúde Ok.
O ensaio não enumera todos os pares de bytes compilados; a enumeração completa
dos operandos pertence ao teste ISA acima.

O runner exige símbolos nos endereços previstos e confirma no disassembly
**somente da função própria** que o avr-gcc emitiu os sete mnemônicos,
incluindo EOR. Não foram publicados CRT, binários ou fontes de fornecedores.

## Circuito e evidência aceita

`avr_logic_core.c` executa as mesmas sete operações no `McuComponent` real,
com CRT, memória, Scheduler e adaptador GPIO. Um byte reservado de entrada
distingue as duas épocas. O teste confere sete bytes de resultado e PB5
conectado a um resistor de 1 kΩ: **4,807692 V na primeira época, 0 V na segunda**.
As observações em 20/40 µs exigem MCU em execução/saudável; Stop libera os
buffers e descarrega a DLL. Não certificam o nanossegundo exato da transição.

- [Construção inicial engine/hosts](execucao/r07-avr-logica-engine-built/manifesto.json):
  builds novos GCC/MSVC, 66/66 testes em cada compilador, corpus C acima e
  regressões anteriores. Os snapshots preservam as versões dos runners nesse
  instante; os ajustes posteriores tratam da integração de circuito/metadados.
- [Revalidação final engine/hosts](execucao/r07-avr-logica-engine/manifesto.json):
  mesmos 66/66 e 38.912 casos novos; também 38.912 CRT anteriores, 152 GPIO,
  112 Scheduler, 42 regressões ARM e 20 controles semânticos da API.
  A repetição reutilizou explicitamente os builds, com **97 objetos GCC e
  100 MSVC inalterados** (todos os objetos presentes), Ninja sem trabalho
  e hashes de DLL idênticos. O disassembler também ficou identificado por hash.
- [Controles das instruções](execucao/r07-avr-logica-controls/manifesto.json):
  12 variantes compiladas e rejeitadas, seis por compilador, mais positivos.
- [Core/circuito](execucao/r07-avr-logica-core/manifesto.json):
  build MSVC novo, isolado, sem reutilização dos objetos comuns. **60 épocas
  do programa lógico**, dois chips, fatores 1/1,5/2/2,5/3/Livre/troca, duas
  origens e provider cruzado. No mesmo grafo passaram 264 épocas Timer0,
  60 do relógio C, 60 GPIO, 32 IPC e 12 casos F411. Os providers AVR são os
  compilados nesta etapa; ARM e arquivos de instalação protegidos permaneceram
  inalterados. A otimização experimental ARM foi mantida desligada.

Os logs completos estão em `logs.jsonl`, com nome e hashes por registro,
e os bytes publicados são conferidos por `publication.json`. Só textos/JSON
foram preservados. O pacote não é uma distribuição reconstruível independente
de todos os artefatos externos, gate que permanece em R02.

Reprodução: `test_avr_loader.py --avr-checked --jobs 2 ...`;
`test_avr_logic_controls.py --output <pasta-nova>`;
`test_avr_gpio_core.py --logic-c --clock-c --timer0 --ipc --jobs 2 ...`.
Os argumentos completos, compilers, descritores e dependências estão nos manifests.

## Limites

A ampliação não certifica Uno/Leonardo, ISA completa, Arduino core, periféricos
restantes, ciclos físicos ou backend independente/TCG. Não houve benchmark
novo nem alteração da otimização experimental ARM/IRQ100k. Permanecem abertos
os gates Xtensa/Due/F411, velocidades/instrumentos globais, áudio/FPGA/CLP,
soak, precisão/bancada e distribuição/licenças reconstruíveis.
