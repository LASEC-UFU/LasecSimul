# core/

O MCU Engine: o que existe em qualquer microcontrolador, independente da CPU e do fabricante.

- `time`: tempo virtual inteiro em picossegundos, domínios de clock, conversões sem deriva (etapa 6);
- `events`: a fila de eventos de cada MCU, sem alocação e sem trava no caminho quente (etapa 6);
- `memory`: o mapa do chip pré-calculado, RAM e flash diretas, a tabela de MMIO por página (etapa 8);
- `scheduler`: os núcleos de um chip e os MCUs de uma sessão (etapas 6 e 11).

Implementações próprias já disponíveis, sem fontes ou cabeçalhos do QEMU:

- `include/lqemu/memory.h`: mapa esparso, acesso direto, aliases, MMIO, registradores
  com máscaras/W1C/W1S/RC e bit-band por escrita mascarada;
- `include/lqemu/time.h`: clocks racionais em ps, conversão sem deriva e orçamento
  limitado pelo próximo evento;
- `include/lqemu/events.h`: heap 4-ário indexado, eventos do chamador, ordenação
  por tempo/prioridade/sequência e reagendamento sem alocação.
- `include/lqemu/bitmap.h`: bitsets por palavra, operações lógicas, intervalos,
  busca alinhada, cópia com deslocamentos e operações atômicas. A camada em
  `integration/qemu-static/bitmap.c` já substitui o fonte GPL-2.0-only na DLL
  experimental; o cabeçalho original de bitmap, LGPL compatível, permanece.
- `include/lqemu/field.h`: máscaras, extração com/sem sinal e escrita de campos,
  inclusive de 64 bits, sem deslocamentos de inteiros negativos. A fachada GNU
  `integration/qemu-static/include/hw/registerfields.h` já substitui o cabeçalho
  incompatível nos modelos da DLL de desenvolvimento.

Os testes incluem a fronteira com a CPU de teste, um modelo linear independente
para a fila e clocks até 100 dias de tempo virtual. O relógio racional tem uma
ponte experimental no TCG em `integration/qemu-static/stage_clock.py`, ainda
sem aceite diferencial completo. **A memória e a fila de eventos próprias
ainda não substituíram as do QEMU.** O trabalho atende ao caminho para a biblioteca dentro do Core
descrito em [REPLACEMENTS.md](../integration/inproc/REPLACEMENTS.md).

`chip_memory.c` monta as regiões diretas de um descritor compilado e possui seu
armazenamento: RAM zerada, ROM/flash apagadas e aliases com backing compartilhado.
O provisionamento de firmware é uma operação explícita que não altera permissões
de escrita do guest. A imagem do descritor pode ser liberada após a criação.
Regiões devem ter alinhamento de 4 KiB; falhas descartam o mapa parcial inteiro.
Essa montagem pode fornecer o backing ao TCG pela opção experimental
`LASECSIMUL_LQEMU_STORAGE=owned`. A ponte ainda usa RAMBlocks/mapa físico QEMU
e retém os buffers enquanto os dispositivos antigos mantiverem referências.

`lq_register_bank_attach` instala um banco genérico num `LqMemory` existente.
Esse barramento deve sobreviver ao banco. A destruição desmapeia o dispositivo
e seus vínculos antes de liberar registradores; outros dispositivos e RAM ficam
preservados. A ponte experimental usa esse caminho para compartilhar o barramento
de armazenamento com DBGMCU. `lq_memory_unmap_device` só remove a instância exata
do dispositivo, após validar que todo o intervalo ainda pertence a ela.

`lq_memory_translate` consulta mapeamento e permissões sem executar callbacks ou
read-clear. Retorna ponteiro direto para memória comum e `NULL` para acesso MMIO
ou bit-band permitido. A CPU continua responsável por MPU/privilégio. A consulta
tem uma ponte experimental no preenchimento da TLB (`LASECSIMUL_LQEMU_TLB=owned`),
que resolve o backing pelo barramento próprio e o cruza com os RAMBlocks. A
tradução antiga de seções e seus metadados ainda permanecem.

O banco de registradores lê imagens v1 e v2. A v2 acrescenta máscaras W1C, W1S
e read-clear; o compilador XML e o leitor binário validam limites, acesso e
conflitos. O carregador aplica essas máscaras ao motor existente, inclusive para
acessos parciais. A geração v1 continua disponível para descritores sem esses
efeitos; a imagem padrão embutida na DLL experimental é v2.
