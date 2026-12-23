# AVR pela API checked — experimento R07

Atualização posterior: [Session/Scheduler multiciclo](AVR_SCHEDULER_R07.md) já exercita o host do Core e o solver RC. As fronteiras abaixo descrevem a entrega CPU/API anterior; o aceite de componentes/placas continua aberto.

O intérprete AVR parcial já pode ser chamado pela API CPU checked v2, com registro **opt-in** chamado `avr-experimental`. O build padrão continua sem registrar AVR. Isso implementa a ponte de baixo nível CPU/API; não encerra a escolha de backend, a integração com o Scheduler elétrico nem o aceite Uno/Leonardo.

## Construção e reprodução

```powershell
python engine/integration/qemu-static/test_avr_loader.py --output <diretorio-novo> --avr-checked
```

O runner usa diretórios isolados e os toolchains GCC/MSVC/avr-gcc instalados, além do header nlohmann/json no cache de build do Core. Compila o Engine com `-DLQEMU_WITH_AVR_CHECKED_EXPERIMENT=ON`, a DLL `lqemu-cpu-avr.dll`, clientes estáticos/dinâmicos e o carregador real do Core. O provider C novo é compilado com warnings como erros. Sem a opção, o alvo/DLL e o registro AVR não são construídos.

A DLL exporta a consulta `lq_cpu_engine_checked`; não carrega QEMU/TCG neste alvo. Isso não elimina as dependências ou obrigações dos backends ARM/Xtensa nem fecha a distribuição reconstruível de R02. Os artefatos públicos abaixo contêm logs, comandos e hashes, sem executáveis, ELFs ou cópias do CRT de terceiros.

## Contrato implementado

- Perfis finitos ATmega328P/ATmega32U4: descritor formato 3, AVR clássico, 16 MHz explicitamente selecionados, Flash 32 KiB e SRAM/vetores específicos. Metadados validados do descritor e a tabela do host são copiados na criação; os buffers de Flash/SRAM e o opaque do host são emprestados até `close` bem-sucedido.
- `start` vincula a thread proprietária. Operações em outra thread retornam EPERM; reentrada em callbacks retorna EBUSY, inclusive por outro handle do mesmo provider. `request_exit` usa acesso atômico e é permitido de outra thread. O chamador exclui todos os usuários antes de fechar o handle. Handles sem start também são fecháveis; não há claim global de sessão única.
- Memória direta aceita apenas Flash byte-addressed em zero e SRAM em `0x800100`, com tamanhos/permissões exatos e backings distintos. Até dezesseis intervalos de I/O explícitos cabem na janela `0x800020..0x8000ff`. O mapa fica congelado após o reset inicial. O host recebe esses endereços etiquetados e acessos de um byte.
- IN/OUT e demais acessos externos retornam imediatamente ao host com `LQ_STOP_EXIT`, mesmo sem pedido `exit` do callback. O ciclo informado é o último ciclo da instrução, começando em zero. Hints de repetição não eliminam leituras/escritas nem bordas. O chamador deve assentar as consequências antes de continuar.
- Orçamento nunca é ultrapassado. Uma cauda insuficiente para a próxima instrução retorna sem executá-la; o cliente do experimento acumula o orçamento não consumido. Isso **não demonstra** ainda como atravessar deadlines elétricos no Scheduler de produto com instruções multiciclo. Ciclos/instruções são contados separadamente, inclusive a entrada de IRQ sem instrução aposentada.
- `set_irq` mantém níveis externos por índice de vetor: um nível alto é reapresentado após RETI e seu atraso de uma instrução. Slots reservados são recusados. O host ainda precisa implementar as fontes/controladores de interrupção de cada periférico; isso não constitui o controlador completo de um chip.
- Reset de CPU reinicia registradores/contadores e níveis pendentes; preserva backing Flash/SRAM e requer que o chamador restaure placa/periféricos e reapresente entradas. Os registradores GP começam em zero por política determinística, não por garantia de silício. Reset de GPIO é separado. Sem fuses/BOOTRST/IVSEL.
- Debug expõe r0..r31, SREG, SP e PC nos índices 0..34; PC é publicado em bytes, enquanto o intérprete o mantém em palavras. A convenção foi conferida no [fonte GDB AVR versionado](https://gnu.googlesource.com/binutils-gdb/+/1d506c26d9772bcd84e1a7b3a8c8c5bc602dbf61/gdb/avr-tdep.c). Há até oito breakpoints de endereço par; debug de memória direta não dispara MMIO e pode provisionar bytes de Flash sem alegar programação pelo firmware. Não há cache de tradução a invalidar. Escrita de SREG por debug remove a latência de IRQ anterior; não equivale a executar SEI.
- Opcode/modo ausente retorna `LQ_CPU_RUN_SERVICE`, sem stop público, com diagnóstico errno e todos os ciclos/instruções já concluídos. O handle exige reset antes de continuar. Não se inventa uma exceção de silício para instrução ainda não implementada. Refusas anteriores à execução preservam os outputs. Snapshot/load, watchpoint e idle são ENOTSUP explícitos, com outputs preservados.

`cycles_per_instruction_exact=false`: os custos do subconjunto são testados, mas não há promessa de precisão física completa do chip. A DLL não implementa capacidade de serviço compartilhado, clock dinâmico ou sono. O pacing 1x..3x/Livre continua responsabilidade do Core, não desta API de execução.

Não foi medido throughput nesta campanha. O ganho demonstrado é funcional: a mesma interface pode executar os fixtures AVR e encerrar sessões/DLLs sem o runtime QEMU deste alvo. O custo adicional de guardas/atomics e do retorno por acesso I/O precisa entrar nos benchmarks futuros; não se presume aceleração por haver menos código.

## Evidência da campanha

GCC e MSVC passaram em **59/59 testes** com a opção ligada. Os quatro testes adicionais exercitam os dois modelos, por link estático e DLL; a rota DLL repete três vezes LoadLibrary/create/start/map/reset/run/close/FreeLibrary no mesmo processo e verifica que o módulo não permanece carregado. Cada invocação também verifica dois handles vivos, 32 handles sem start, mais 32 sessões completas distribuídas em duas threads proprietárias, além de saída concorrente durante laço longo, recusa de thread errada e reentrada local/cruzada.

O cliente `CheckedAvrExecutionTest.cpp` encadeia **carregador real do Core → API checked → intérprete**, usando ELF ligado ao CRT real para os dois chips. Passaram **38.912 execuções CRT** (256 entradas, dezenove partições, dois modelos, dois compiladores host e duas rotas) e **152 execuções GPIO**. Os testes verificam `.data`, limpeza de `.bss`, r1, SP, bytes SRAM preservados, saída e contadores independentes. No GPIO, os três writes precisam ocorrer nos ciclos 14/15/16, com retorno ao host após cada um, totalizando 17 ciclos/12 instruções. O sentinela 0xffff deve produzir o diagnóstico ENOTSUP; ele é critério do fixture, não sucesso de firmware Arduino.

Passaram também, por compilador, os 42 casos do loader AVR (4 válidos/38 recusas) e 41 ARM (8 válidos/33 recusas). Dez controles negativos foram compilados e executados: por compilador, PC em palavras, ausência de yield I/O, ausência de reapresentação de IRQ em nível, pedido de saída ignorado e getter de ciclos sem proteção de owner. O cliente inalterado deve rejeitar cada defeito por comportamento, com código de saída 1.

[Manifesto checked](execucao/r07-avr-checked/manifesto.json) e logs registram essa rodada. Uma campanha independente com o experimento desligado passou em **55/55** testes GCC/MSVC e no corpus de loader; [manifesto padrão](execucao/r07-avr-checked-default-off/manifesto.json). Hashes de fontes, ferramentas selecionadas e artefatos foram conferidos após cada campanha; os fontes novos preparados para commit foram comparados aos bytes compilados.

## O que permanece aberto

O teste usa o carregador do Core em um cliente dedicado. **Não passa por `CheckedCpuSession`, `McuComponent`, solver elétrico, UI ou Scheduler de produto**: o seletor de runtime desses caminhos continua ARM. A adaptação AVR precisa resolver a causalidade com instruções multiciclo e os limites de consumidores antes de anunciar execução na interface do LasecSimul.

Permanecem comparação independente/TCG e decisão do backend AVR, ISA/corpus ampliados, fontes/controlador IRQ, timers/PWM/ADC/UART/SPI/I2C, EEPROM/Flash programável, fuses/boot, firmware Arduino Uno/Leonardo, variantes finitas, USB conforme o corpus, observação gráfica e velocidades globais. Esta entrega não substitui os gates LX6/LX7, Due/F411, desempenho IRQ100k, áudio, soak ou distribuição da auditoria inteira.
