# cpu/

A interface de CPU do LQEMU (`include/lqemu/cpu.h`) e os mecanismos que a implementam. O MCU Engine só fala com a CPU por ela;
trocar o mecanismo de execução não muda periférico nenhum.

| Mecanismo | Arquiteturas | Situação |
|---|---|---|
| `tcg/` | ARM primeiro; Xtensa e RISC-V planejados | fábrica/tabela v2 ARM e ensaios reais no Core, com execução/depuração/snapshots/tempo ocioso; aceite completo dos chips e do produto pendente |
| `avr/` | AVR | ISA parcial, Harvard/dados/pilha/IRQ/GPIO e [provider checked opt-in](../../docs/auditoria/AVR_CHECKED_R07.md), com ELF/CRT por link estático/DLL; comparação de backend e aceite de placa pendentes |

O experimento AVR possui formas de CPU finitas `atmega328p` e `atmega32u4` para inicialização, limites de SRAM e vetores. Isso não registra nem certifica Uno/Leonardo ou periféricos.

`avr/gpio.*` acrescenta uma fatia digital isolada de GPIO para esses nomes, ligada a callbacks I/O com ciclo e retorno por acesso. Ainda não é um adaptador de pinos/circuito do Core.

O Core possui agora um [adaptador elétrico GPIO de laboratório](../../docs/auditoria/AVR_GPIO_CORE_R07.md) que reutiliza os latches e publica feedback de pads aceitos pelo solver. Foi ensaiado em McuComponent/Session no MSVC, sem promover os perfis a placas Uno/Leonardo ou ao fluxo de projeto/UI.

`LQEMU_WITH_AVR_CHECKED_EXPERIMENT=ON` constrói a DLL própria `lqemu-cpu-avr` e registra `avr-experimental` somente na API checked v2. O padrão mantém AVR desligado. A [capacidade de planejamento](include/lqemu/cpu_step.h) permite esperar a conclusão de instruções multiciclo no [host/Scheduler do Core](../../docs/auditoria/AVR_SCHEDULER_R07.md), com RC/rollback e IRQ intermediária ensaiados. McuComponent, pinos e placa permanecem pendentes. Snapshot, watchpoint e idle AVR retornam ENOTSUP; não se anuncia uma capacidade de placa completa.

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
o build portátil padrão mantém apenas a CPU sintética v1. Há ensaios reais de
integração no Core, incluindo o [serviço/clock F411](../../docs/auditoria/CLOCK_SERVICO_R01.md).
Cobertura de produtores, demais arquiteturas e aceite de desempenho seguem
pendentes; a v2 experimental não promove os binários de produção.
