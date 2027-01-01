# R12 - fonte compartilhada de posicao e comparacao IRQ

## Mudanca no caminho MCU

O `CheckedCpuScheduler` publica a posicao exata em um `atomic<uint64_t>`. O
`McuComponent` mantem uma referencia compartilhada para esse mesmo contador e
le a posicao diretamente em `latestVirtualTimeNs()`. Isso remove a invocacao de
`std::function` e uma escrita atomica duplicada do caminho de cada avanco.
Ao parar, o runtime copia a posicao final para o cache e solta a referencia.

O alcance da mudanca inclui os backends checked de MCU que usam
`CheckedCpuScheduler` (driver exclusivo e caminho de servico/coorte). O
contrato de tempo, MMIO, IRQ e memoria nao foi relaxado. Xtensa service e dual
core foram compilados, mas nao executados aqui. FPGA, PLC/CLP, audio e graficos
nao usam esta fonte de posicao: qualquer reutilizacao do mecanismo precisa ser
feita no Core e cada adaptador precisa provar equivalencia propria. Isto e uma
contribuicao localizada para a meta global, nao aceite global.

## Comparacao de IRQ

Foram executados sete rounds por build, 300 ms por amostra, mesma DLL ARM,
descritor F405, firmware, configuracao racional de clock, afinidade e host. O
baseline foi compilado do commit `b01835c3b`, antes da remocao do callback; o
candidato corresponde ao estado atual. Primeiro rodou o candidato e depois o
baseline, portanto as campanhas sao sequenciais, nao alternadas. O resultado e
indicativo; temperatura, frequencia dinamica e variacao temporal do host podem
influenciar o delta.

| IRQ configurada | Baseline mediano | Candidato mediano | Variacao | Faixa candidato |
|---:|---:|---:|---:|---:|
| 1 kHz | 21,508x | 22,939x | +6,66% | 21,361x a 23,576x |
| 10 kHz | 2,585x | 2,707x | +4,74% | 2,682x a 2,722x |
| 100 kHz | 0,2565x | 0,2698x | +5,21% | 0,2456x a 0,2732x |

Na IRQ100k, a mudanca reduziu o deficit relativo ao tempo real, mas o sistema
segue em aproximadamente 0,27x, longe do requisito de 3,00x. Nenhum numero
pode ser extrapolado para Xtensa, AVR/SAM3X, FPGA, PLC/CLP, audio, graficos ou
composicoes mistas. A proxima decisao exige ensaio alternado e perfil de
hotspots, seguido pela arquitetura Core de reserva de entradas, fronteira de
eventos e commit/cancelamento. A taxa solicitada, a taxa atingida e a
preservacao dos mesmos timestamps/ordem continuam gates separados.

## Evidencia funcional

Build MSVC Release dos alvos MCU. Os casos ARM rodaram a 1,00x, 3,00x e Livre,
com origens 0 e 123456789 ns onde aplicavel; instante de escrita, leitura,
eco e `clockNs()` ficaram iguais para fatores comparados. Xtensa service e
dual-core foram compilados, mas nao executados. Logs e relatorios completos da
comparacao IRQ estao em `irq-candidate-full/` e `irq-baseline-full/`; smokes
anteriores foram preservados tambem.

## Limites

Isto nao implementa execucao continua global sem checkpoint, nao aposenta as
APIs experimentais de checkpoint e nao habilita lote seguro do MCU. O contrato
global exige a mesma linha de tempo virtual em cada plataforma, em fatores
fixos e Livre, incluindo mudanca de velocidade durante execucao, pausa,
retomada, reset, IRQ, DMA, MMIO, cancelamento e falha. A auditoria arquitetural
e `EXCLUSAO_CONTINUA_GLOBAL.md` continuam como gates obrigatorios.
