# cpu/

A interface de CPU do LQEMU (`include/lqemu/cpu.h`) e os mecanismos que a implementam. O MCU Engine só fala com a CPU por ela;
trocar o mecanismo de execução não muda periférico nenhum.

| Mecanismo | Arquiteturas | Situação |
|---|---|---|
| `tcg/` | ARM primeiro; Xtensa e RISC-V planejados | fábrica e tabela v2 ARM experimentais, com execução/depuração/snapshots/tempo ocioso reais; integração e aceite no Core pendentes |
| `avr/` | AVR | experimento isolado de 31 mnemônicos base/aliases, blocos, Harvard/dados, pilha, IRQ e smoke C com CRT, sem registro de backend/chip; escolha interpretador/TCG ainda pendente ([R07](../../docs/auditoria/EXPERIMENTO_AVR_R07.md)) |

O experimento AVR possui formas de CPU finitas `atmega328p` e `atmega32u4` para inicialização, limites de SRAM e vetores. Isso não registra nem certifica Uno/Leonardo ou periféricos.

`avr/gpio.*` acrescenta uma fatia digital isolada de GPIO para esses nomes, ligada a callbacks I/O com ciclo e retorno por acesso. Ainda não é um adaptador de pinos/circuito do Core.

Regra da interface: nenhuma chamada por instrução. A CPU executa até gastar um orçamento de ciclos, dormir, ou encontrar algo que
só o MCU Engine resolve (um acesso de MMIO que precisa de evento, uma interrupção nova).

A primitiva e seus pré-requisitos estão em [tcg/README.md](tcg/README.md).
Ela ainda não registra um mecanismo `tcg-arm` na tabela v1. Os testes
de conformidade da API v1 continuam usando a CPU sintética.

Essa observação refere-se à tabela v1. A API adicional
[`cpu_checked.h`](include/lqemu/cpu_checked.h) usa lookup/versionamento próprio
e status explícitos para todas as operações. O provedor experimental
`tcg-arm` v2 recebe descritor v3, separa create/start/close e conserva o handle
em falhas ou pedidos de repetição. Seu perfil usa um runtime nativo exclusivo
e a fila de timers nativa, com SysTick/WFI e avanço ocioso sem instruções.
O registro só existe quando `LQEMU_WITH_TCG_ARM_CHECKED` é ligado ao provedor;
o build portátil padrão mantém apenas a CPU sintética v1. A ligação real no
Core e sua fila própria, demais arquiteturas e aceite de desempenho seguem
pendentes; a v2 experimental não promove os binários de produção.
