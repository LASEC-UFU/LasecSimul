# Mapa de dependências e acoplamentos

## Arquitetura observada

```mermaid
flowchart TD
 UI[Extensão e sessão do simulador] --> CS[Core Scheduler / SignalEngine]
 CS --> OLD[Adaptadores e transporte QEMU legado]
 CS --> CH[checked_host C++]
 CH --> ABI[CPU checked v2 / clock capability]
 CH --> IP[IP ST / memória / sinais próprios]
 ABI --> ARM[arm_engine / instance / runtime]
 ARM --> BOOT[qemu_init / Machine / qdev / QOM]
 ARM --> EXEC[prepared_run / icount / tcg_cpu_exec]
 EXEC --> TB[Frontend ARM / TCG / TB / TLB]
 ARM --> NATIVE[Timers nativos / IO / BQL / RCU]
 IP --> EV[LqEvents / tempo racional]
 EV --> CS
 EXEC -. MMIO e IRQ .-> IP
 BOOT --> CLOSE[Fechamento terminal por fases]
 NATIVE --> CLOSE
```

Setas indicam dependência/fluxo observado, não bibliotecas isoladas já disponíveis. A volta eventos→Core→CPU→MMIO→eventos é uma realimentação funcional: o requisito é não reentrar em execução e não avançar além do horizonte causal. Ela não pode ser “resolvida” eliminando callbacks indiscriminadamente.

## Pontos com evidência

| Aresta/acoplamento | Fonte | Por que existe / possível redução |
|---|---|---|
| Core → CPU por DLL | CheckedCpuSession.cpp: lookup, create/start; CheckedCpuScheduler.cpp | evita cabeçalhos QEMU no host; manter fronteira por versão/capacidade |
| runtime → processo global QEMU | arm_runtime.c: runtime_claimed, qemu_init, current_machine | herança de processo único; candidato principal a contexto explícito ou isolamento |
| CPU → MMIO do host | cpu.h LqCpuHost e arm_instance/engine | indispensável para integração; callback só no MMIO, não por instrução |
| IP → eventos/clocks | st_timer, st_dma, st_rcc_clock e adaptadores checked | causalidade; coexistência de relógios exige orçamento, fase e cancelamento comum |
| Memória → RCU/listeners → shutdown | memory-live-views, memory-global-space-retire e runtime_roots | protege referências históricas; retirar RCU exige provar que desapareceram leitores e callbacks |
| QOM → máquina/reset/bus → objetos sem pai | qom-live-instances e qom-root-retire | árvore visível não contém tudo; registro de vida encontrou sentinela physmem fora da árvore |
| Host session → módulo fixado | CheckedCpuSession State.module | protege roots globais ainda vivos; não oferece reset de registry terminal |
| CPU/testes → composição externa | test_tcg_arm_machine.py e inventory | reutiliza objetos aceitos; transfere custo para proveniência/distribuição |

## Grafo mecânico

`evidencias/dependencias-includes.json`: 638 includes resolvidos de forma única no conjunto selecionado; zero componentes fortemente conexos de mais de um arquivo nesse grafo. Includes ambíguos/externos ficam em `unresolved`. Isso não prova inexistência de ciclos de linkagem, inicialização, callbacks ou ownership. Não foram pré-processadas todas as variantes de compilação e arquiteturas.

Dependências de build adicionais aparecem em `engine/CMakeLists.txt`, `core/CMakeLists.txt`, manifests nativos e respostas do linker nas campanhas. Uma biblioteca pode ser dependência de build sem integrar um artefato específico; um cabeçalho não comprova uso em runtime. A segunda auditoria deve produzir o fecho real do linker para cada perfil/ISA.

## Simplificações a investigar, não executar

1. Escolher a unidade de vida: processo, contexto de simulação ou DLL. Só então definir se um registro QOM precisa ser destruído e recriado ou se precisa deixar de existir no perfil.
2. Unificar o contrato de próximo evento e horizonte antes de tentar substituir todas as filas. Adaptar produtores por fronteira; conservar mecanismo nativo até sua equivalência ser provada.
3. Construir mapas Flash/SRAM/MMIO uma vez por chip; manter lookup direto para regiões estáveis e caminho controlado para aliases/bancos/invalidação.
4. Separar biblioteca C de modelos, ponte checked Windows e backend QEMU. O primeiro não deve herdar uma dependência apenas porque o terceiro usa GLib.
5. Consolidar recipes e proveniência dos scripts. Não classificar centenas de wrappers como recursos de produto independentes nem remover seus oráculos antes da migração.

Ver [inventário](INVENTARIO_COMPONENTES.md), [arquitetura-alvo](ARQUITETURA_ALVO.md).
