# core/

O MCU Engine: o que existe em qualquer microcontrolador, independente da CPU e do fabricante.

- `time`: tempo virtual inteiro em picossegundos, domínios de clock, conversões sem deriva (etapa 6);
- `events`: a fila de eventos de cada MCU, sem alocação e sem trava no caminho quente (etapa 6);
- `memory`: o mapa do chip pré-calculado, RAM e flash diretas, a tabela de MMIO por página (etapa 8);
- `scheduler`: os núcleos de um chip e os MCUs de uma sessão (etapas 6 e 11).
