# Inventário e classificação

Classes: A essencial; B essencial simplificável; C substituível; D opcional; E desnecessário no perfil; F incompleto necessário; G indeterminado. Uma classificação funcional não declara pronta sua implementação. A origem abaixo é arquitetural; identidade de licença exige o aviso de cada fonte. Inventário individual e SHA: `evidencias/inventario-fontes.json`. Arquivos não revisados individualmente permanecem G; atribuir a classe do diretório a cada linha seria falsa evidência.

Nas referências abreviadas abaixo, `cpu/`, `chips/`, `ip/`, `periph/` e `signal/` são relativos a `engine/`. Caminhos `core/src/mcu/` referem-se ao host C++ do repositório.

## Componentes próprios e fronteiras

| ID / classe | Finalidade, arquivos e símbolos | Uso demonstrado / teste | Complexidade, custo, simplificação e risco de remoção |
|---|---|---|---|
| I01 A/F CPU ABI | `cpu/include/lqemu/cpu.h`, `cpu_checked.h`, `cpu_clock.h`; LqCpuHost, LqRunResult; `cpu/src/engines.c` | CPU sintética; ARM checked em campanhas | pequena fronteira, chamada por fatia; consolidar capacidades sem quebrar versões; remover acopla periféricos ao tradutor |
| I02 B TCG ARM | `cpu/tcg/prepared_run.c`, `arm_engine.c`, `arm_instance.c`, `arm_runtime.c`; engine_run, lq_tcg_arm_instance_run | ARM F405/F401 experimental; scripts test_tcg_* | alto acoplamento QEMU, Windows fibers/BQL/icount; preservar tradutor e medir bootstrap; remover exige outra ISA completa |
| I03 F AVR | `cpu/avr/`, direção em cpu/README | nenhum backend AVR operacional comprovado aqui | comparar interpretador e TCG; ausência impede Uno/Leonardo; não imputar ao CPU sintético suporte AVR |
| I04 A/B tempo | `engine/core/src/time.c`, `periph/src/tick_clock.c`; APIs time/tick | CTest clock/time; clock racional ARM | aritmética/fase no caminho de bordas; compartilhar representação, preservar overflow/épocas; remover causa drift |
| I05 B eventos | `engine/core/src/events.c`, LqEvents; `cpu/tcg/arm_events.c` | heap indexado e integração experimental | agendar O(log n), ordem por tempo/prioridade/sequência; resolver coexistência com timers nativos; remover sem mapear cancelamento perde wakeups |
| I06 A/B memória | `engine/core/src/memory.c`, chip_memory.c, register_bank.c; `cpu/tcg/arm_map.c` e arm_address_space | memory/tail e campanhas bit-band/MMIO | RAM direta, callbacks MMIO; duplicação com FlatViews nativas; especializar mapa estático, preservando aliases, subword, invalidação e leases |
| I07 A descritores | `chips/src/chip*.c`, chip.h; `tools/compile_chip.py`, XML/XSD | formatos 1/2/3, F405/F401 | compilar XML antes do runtime; validar limites e capacidades; remover força tabelas divergentes por chip |
| I08 A/F GPIO/EXTI | `ip/src/st_gpio.c`, st_exti.c; adaptadores CheckedStm32Gpio | CTest e campanhas GPIO/EXTI | registradores, AF, fronteiras elétricas; núcleo/IP separáveis; F411 requer pinagem/AF próprios |
| I09 A/F RCC/reset | `ip/src/st_rcc*.c`, st_clock_control.c; CheckedStm32Rcc/Clock | F401 nominal/HAL | mudanças de frequência precisam fase racional; reduzir tabelas específicas por metadados, não limites do silício |
| I10 A/F timers | st_timer.c, st_timer_link.c; CheckedStm32Timer/Pwm/Capture | PWM, centro, slave, ETR, ITR/TRC arquivados | custo por borda e captura; agenda analítica; preservar cadeia causal, limites e flags |
| I11 A/F USART/sinais | `signal/src/uart.c`, spi.c, `ip/src/st_usart.c` | UART/SPI e USART par/paridade/DMA em subconjuntos | fio e registrador são contratos distintos; blocos opcionais com observação equivalente; remover bordas necessárias invalida analisador |
| I12 B/F DMA | `ip/src/st_dma.c`, CheckedStm32Dma | M2M, USART, FIFO/bursts e modos em campanhas | agenda por demanda, arbitragem e empacotamento; matriz de barramento física ainda limitada; remover quebra firmware DMA |
| I13 F demais IPs | metas em periph/README e IPs ausentes na matriz | sem aceite completo ADC/DAC/I2C/I2S/watchdog/USB/EEPROM neste novo motor | não confundir adaptadores legados com modelo checked completo; implementar por família/necessidade demonstrada |
| I14 A/F integração | `core/src/mcu/lqemu/CheckedCpuSession.cpp`, Scheduler, SessionChecked, McuComponentChecked | Core checked, traces/campanhas | Windows LoadLibrary + owner task + memória compartilhada; APIs de criação/close e UI ainda convergem; tirar IPC só após equivalência |
| I15 B/F lifecycle | `runtime_roots.c`, runtime_shutdown.c; qom-*retire.inc, memory-live-views.inc | 114 casos históricos recentes | complexo, custo concentrado no close; decidir se processo/VM/módulo é unidade de vida antes de expandir destrutores; remover agora pode reintroduzir UAF |
| I16 D depuração | `cpu/tcg/debug_points.c`, debug_memory.c, registers.inc, arm_run.c, arm_snapshot.c e API checked; lq_tcg_breakpoint, lq_tcg_arm_debug_memory, lq_tcg_arm_invalidate | break/watch/step/snapshot em componentes históricos | opcional por capacidade, preservando semântica de pausa/flush; retirar de produto sem alternativa reduz utilidade para firmware |
| I17 A testes | `engine/tests`, benchmarks, test_tcg_*, analyze_* e results | 46 CTest novos + campanhas indexadas | custo de build/evidência; consolidar runners/proveniência, não apagar negativos; histórico protege contra otimização incorreta |
| I18 B/F build | engine/CMakeLists, integration/qemu-static e manifests audit | portátil parcialmente construído; nativo por sobreposição | scripts e scratchpad elevam reconstrução/custo; pacote de fontes e recipe fechado é gate de distribuição |
| I19 A/D integração legada | devices/qemu-esp32, mcu-adapters, Core QemuModule/arenas | referência ESP32/S3/F405 existente | A como oráculo/fallback, D no produto final selecionável; remover perde referência e cobertura antes da migração |
| I20 A/F pacing/ecossistema | Core Scheduler/EventQueue/SignalEngine e extension | fatores fixos/Livre e cenários mistos arquivados | pressão de transporte/repintura; manter amostras e fase; velocidade solicitada diferente da obtida |

## Infraestrutura herdada e dependências

| Componente | Classe | Evidência e decisão provisória | Consequência / preservação |
|---|---|---|---|
| TCG/frontends ARM/Xtensa, TB/cache/chaining | A/B | importados do QEMU; arm_engine chama executor nativo; não há comparador novo que justifique reescrita | manter backend e referência Git; revisão de ISA própria exigiria novos oráculos |
| SoftMMU/TLB, invalidação, barreiras | B/G | caminho RAM/MMIO e código traduzido; dirty tracking não serve apenas migração | remover seletivamente só com provas SMC/DMA/aliases; recuperar via perfil original |
| QOM/Machine/qdev/bus/reset | C/F | bootstrap e lifecycle atuais dependem deles; qom-live-instances acompanha domínio real | candidato a contexto MCU explícito, não remoção direta; referenciais e overlays permanecem versionados |
| GLib, RCU, atomics, AIO/IO thread | B/G | presentes na composição nativa, drenagem/joins nos testes | não remover RCU antes de remover seus produtores/leitores; GLib portátil não é requisito de todo modelo C |
| Migração de VM, COLO, multifd, snapshots genéricos | E/D | várias exclusões declaradas no perfil aceito; sem uso MCU prioritário demonstrado | excluir do link, não recriar APIs fictícias; snapshots de firmware/depuração são decisão separada; Git recupera |
| PCI/PCIe, CXL, ACPI, BIOS/UEFI, NUMA, hot-plug PC | E/G | fora do produto MCU; verificar cada unidade ainda ligada no inventory nativo | cabeçalhos/transitivos podem sustentar símbolos comuns; nenhum delete autorizado; preservar referência |
| KVM e frontends não prioritários | E | provedor ARM usa TCG `thread=single`/icount | opções de build fora do perfil; RISC-V pode voltar como módulo, não custo antecipado |
| Gráficos/armazenamento/rede genéricos de VM | E/D/G | host-audio-full registra exclusões, não prova ausência total de todos os backends | displays externos SPI/I2C, flash e rede ESP32 podem ser necessários; separar caso concreto |
| Monitores HMP/QMP/config genérica | C/D | bootstrap usa argumentos QEMU; perfil contém fronteiras/exclusões administrativas | API especializada para firmware, inspeção e execução; não perder GDB sem substituto |
| Winsock/Windows fibers/carregador | B/F | fontes arm_runtime/CheckedCpuSession, ramificação não Windows lança erro | declarar plataforma suportada; portabilidade não está provada |
| Eigen/nlohmann_json, adaptadores/protocolos Core | A/D no host | core/CMakeLists liga checked_host; não são automaticamente dependências do modelo C | isolar fronteira CPU; manter no simulador quando usados |
| Bibliotecas criptográficas/secure boot/ROMs de terceiros | G | não foram auditadas semanticamente nem aprovadas por exclusão nesta análise | preservar implementação estabelecida se funcionalidade exigir; rastrear distribuição/licença e suporte, sem presumir necessidade de reescrita |

Para cada candidato E, a recuperação recomendada é commit da referência + recipe/pin da origem, ou módulo de build separado quando houver consumidor concreto. Não deixar grandes blocos comentados. Remoção futura exige revisão do [grafo](MAPA_DEPENDENCIAS.md), teste que exerce a recusa do recurso e prova de que o dispositivo prioritário continua correto.

O inventário nativo aceito `engine/build/audit/p5-host-audio-inventory.json` relaciona 681 fontes e 720 inclusões. Não somar esse escopo aos 879 arquivos próprios selecionados como se fossem conjuntos disjuntos. Revisão de dependências/licenças por componente ligado continua necessária; metadados SPDX extraídos são triagem, não aprovação.

## Origem e licenciamento: resultado efetivamente disponível

Atualização posterior: a [triagem vinculada ao artefato](NOTICES_ARTEFATO_R02.md)
mede o perfil ARM de 722 unidades e 2.161 dependências, incluindo SDK, e
identifica nove pacotes com membros/startup no link. São 641 entradas para
revisão mecânica em escopo diferente do histórico abaixo. O recurso próprio
está rastreado nesse perfil; a evidência não aprova distribuição/licenças.

`engine/integration/qemu-static/results/2026-12-19-host-audio-full-notice-audit.json` tem escopo explícito de classificação de avisos, não aprovação completa de distribuição. Registra 1.154 entradas sem atenção adicional, 46 em revisão, 139 dependentes de herança, 56 geradas e seis expressões a revisar: total de 247 pendências. O relatório mantém `version.rc_version.o` sem resolução. Um perfil experimental posterior registra `version.rc` como origem e suas dependências observadas em `2026-12-21-arm-core-ptimer-producer-resource.json`; esse arquivo não fecha o aviso histórico nem o pacote distribuível, pois a dependência `config-host.h` veio de scratchpad externo e o depfile serializado não é prova de dependências emitidas pelo compilador.

Os rótulos encontrados incluem GPL-2.0-or-later, GPL-3.0-or-later, LGPL em várias versões, MIT/BSD e expressões alternativas/mistas. Não reduzir todos a “GPL2 incompatível”. Para cada objeto que será distribuído, obter caminho/commit de origem, concessão completa, notices, modificações e gerador, dependências linkadas e obrigação aplicável. O provedor ARM de frequência e os overlays de teardown são composições posteriores ao notice-audit; requerem delta de proveniência antes de promoção.

GLib e runtime/toolchain Windows precisam de inventário binário e de distribuição, além do scanner de fontes QEMU. ROM/bootloader/firmware de terceiros, SDKs usados no corpus e ícones/dados de placas precisam de autorização própria para redistribuição. Manter biblioteca como DLL ou extrair funções não constitui, por si só, parecer de compatibilidade. A arquitetura pode isolar uma dependência por engenharia; a conclusão de licenciamento depende da concessão e da forma de combinação/distribuição efetiva.
