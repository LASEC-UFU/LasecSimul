# cpu/

A interface de CPU do LQEMU (`include/lqemu/cpu.h`) e os mecanismos que a implementam. O MCU Engine só fala com a CPU por ela;
trocar o mecanismo de execução não muda periférico nenhum.

| Mecanismo | Arquiteturas | Situação |
|---|---|---|
| `tcg/` | ARM; grafo/primitiva Xtensa LX6/LX7; RISC-V planejado | fábrica/tabela v2 ARM no Core; [grafo Xtensa](../../docs/auditoria/GRAFO_XTENSA_R06.md) e [retirada terminal opt-in](../../docs/auditoria/RETIRADA_XTENSA_R06.md), sem provider checked/restart; aceite completo dos chips e do produto pendente |
| `avr/` | AVR | ISA parcial, Harvard/dados/pilha/IRQ/GPIO e [provider checked opt-in](../../docs/auditoria/AVR_CHECKED_R07.md), com ELF/CRT por link estático/DLL; comparação de backend e aceite de placa pendentes |

O experimento AVR possui formas de CPU finitas `atmega328p` e `atmega32u4` para inicialização, limites de SRAM e vetores. Isso não registra nem certifica Uno/Leonardo ou periféricos.

`avr/gpio.*` acrescenta uma fatia digital isolada de GPIO para esses nomes, ligada a callbacks I/O com ciclo e retorno por acesso. Ainda não é um adaptador de pinos/circuito do Core.

`avr/timer0.*` implementa o [contador interno Timer0](../../docs/auditoria/AVR_TIMER0_CONTADOR_R07.md): Normal/CTC/Fast PWM com OC desconectado, prescaler, flags e deadline, ensaiados isoladamente em GCC/MSVC. A [ligação ao componente do Core](../../docs/auditoria/AVR_TIMER0_CORE_R07.md) acrescenta época local, MMIO, wakeups e reconhecimento de IRQ, com firmware próprio em circuito. Arduino/placas, demais modos/fontes e saídas PWM permanecem pendentes.

O [corpus de relógio fracionário em C](../../docs/auditoria/AVR_RELOGIO_C_R07.md) acrescenta MOV/MOVW/ADIW/SBIW e atravessa CRT/ISR/Timer0/CLI/SREG no Core, com carry e fração verificados. É um programa próprio; não certifica o core Arduino ou uma ISA AVR completa.

O Core possui um [adaptador elétrico GPIO de laboratório](../../docs/auditoria/AVR_GPIO_CORE_R07.md) que reutiliza os latches e publica feedback de pads aceitos pelo solver. Há [inserção visual, persistência e Run](../../docs/auditoria/AVR_INSERCAO_VISUAL_R07.md) no circuito raiz, ensaiados com Core MSVC e providers MSVC/GCC, sem promover os perfis a placas Uno/Leonardo.

`LQEMU_WITH_AVR_CHECKED_EXPERIMENT=ON` constrói a DLL própria `lqemu-cpu-avr` e registra `avr-experimental` somente na API checked v2. O padrão mantém AVR desligado. A [capacidade de planejamento](include/lqemu/cpu_step.h) permite esperar a conclusão de instruções multiciclo no [host/Scheduler do Core](../../docs/auditoria/AVR_SCHEDULER_R07.md), com RC/rollback e IRQ intermediária ensaiados. A capacidade opcional [cpu_step_events.h](include/lqemu/cpu_step_events.h) informa a linha de IRQ efetivamente aceita, pelo token concluído, sem alterar os ABIs anteriores. [Contrato e testes](../../docs/auditoria/AVR_CONFIRMACAO_IRQ_R07.md). O adaptador AVR atual exige essa capacidade para o Timer0; providers anteriores são recusados antes de executar. Demais timers/fontes de IRQ, periféricos e placas continuam pendentes. Snapshot, watchpoint e idle AVR retornam ENOTSUP; não se anuncia uma capacidade de placa completa.

A API geral executa por orçamento de ciclos, sono ou fronteira que o MCU Engine resolve. O experimento AVR usa begin/finish por instrução para conservar conclusão multiciclo e entradas aceitas do solver. Isso tem custo ainda não medido como throughput de produto; execução em blocos observacionalmente equivalentes e comparação de backend continuam abertas.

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

Para LX6/LX7, há também [carregamento ELF direto pelo Core](../../docs/auditoria/XTENSA_ELF_CORE_R06.md),
com metadados CPU v3 e execução dos planos no TCG nativo. O host seleciona
`tcg-xtensa`; uma DLL somente ARM é recusada. O novo
[provedor checked experimental](../../docs/auditoria/XTENSA_CHECKED_CORE_R06.md)
executa esse ELF no circuito real com relógio racional, WAITI/CCOMPARE e
debug. Seu perfil admite um core 0/boot por processo e mantém o módulo
fixado após ativar. O [serviço Xtensa posterior](../../docs/auditoria/XTENSA_SERVICO_CORE_R06.md)
oferece sessões de firmware reutilizáveis no core 0, com sample/join/begin e
circuito real entre épocas. O boot nativo permanece único/terminal.
O [serviço de dois núcleos](../../docs/auditoria/XTENSA_DOIS_CORES_R06.md)
acrescenta RAM coerente, invalidação de TB por escrita guest e épocas de
coorte no circuito real. É execução intercalada na thread dona; IPs/IRQ
intercore do SoC, restart/unload global e boot ROM/Flash/ESP-IDF seguem abertos.
