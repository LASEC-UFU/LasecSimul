# Estado atual e referência congelada

Base: `65b04f42df89b7951be18130343d487ce2004690`, branch `lqemu`. Antes da auditoria havia dois documentos não rastreados: `docs/estudo-stm32-qemu.md` e `docs/estudo-stm32f411-blackpill.md`. Foram lidos e preservados; hashes no snapshot. A pasta desta auditoria aparece como nova no status capturado pelo coletor, pois ele já havia sido criado. Não confundir isso com alteração anterior do produto.

## Três camadas diferentes

1. **Referência existente:** `devices/qemu-esp32/qemu.json`, adaptadores `mcu-adapters/espressif-*` e `st-*`. Evidência de integração legada, não de backend Light equivalente.
2. **Motor próprio portátil:** `engine/CMakeLists.txt`, `engine/core`, `engine/ip`, `engine/signal`, descritores e CPU sintética. Pode testar algoritmos/modelos sem QEMU.
3. **Composição nativa experimental:** `engine/cpu/tcg`, scripts/overlays em `engine/integration/qemu-static`, DLL ARM checked e `core/src/mcu/lqemu`. Usa infraestrutura nativa que continua parcialmente global. O build CMake padrão não constrói sozinho essa DLL.

O registro antigo dá etapas 0/1/3 como feitas e 2/4–11 como parciais. Isso descreve a sequência antiga; não é percentual de conclusão do novo escopo. F405/F401 passam a ser veículos de validação reutilizáveis, não justificativa para adiar indefinidamente o F411.

## Linha do tempo verificável

| Commit/período | Resultado | Limite |
|---|---|---|
| documentos 84/85, 17–20/12 | referência, diagnóstico, pacing/idle e investigação IRQ | conclusões de desempenho dependem de carga/host |
| `28c2fc4dc`, `193ca42c1`, `628f6cb81` | F401 por descritor, RCC, HAL/FLASH/PWR | não aprova F411 |
| `97a069fd5`, `b5670c7b7` | HAL UART/timer e DMA F401 | subconjuntos de IPs, não chip inteiro |
| `1b25b0ec7` a `92c68b061` | espaços/vistas, regiões, máquina/bus e reset | não libera todo framework global |
| `5c868d9e8`, `e08c24a1c` | close integrado retomável, 11 falhas de realização | não cobre toda falha possível de inicialização |
| `09ef9deb7`, `2ebe8e3aa` | raízes QOM e domínio de instâncias | tipos/classes ainda vivos |
| `dc581b6af`, `65b04f42d` | inventário e retirada das propriedades de classe | não certifica restart/unload |

Histórico completo dos caminhos engine/checked no arquivo `evidencias/historico-engine.tsv`. Mensagem de commit indica intenção; fonte e teste determinam comportamento. Não há justificativa recuperável para toda microdecisão. Tratar alternativas sem registro como desconhecidas, não “abandonadas por desempenho”.

## O que foi verificado agora

- Build isolado Release GCC/MinGW: configure passou; alvo agregado falhou no cliente `wmain`/`WinMain`.
- Compilação com `-k 0` construiu os demais alvos; **46/46 testes CTest passaram**. O cliente DLL não é coberto como execução nativa nesse conjunto.
- 139 relatórios de campanha indexados, com hash do ZIP conferido quando o relatório oferece hash e o ZIP está no repositório. Ausência desse campo fica nula, não aprovada.
- Provedor local ARM: SHA verificado e comparação dos bindings arquivada em `evidencias/provedor-local.json`. Isso comprova identidade do artefato local, não reconstrução em outra máquina.

O resultado histórico mais recente de teardown é 114 casos, incluindo negativos esperados; o pacote não significa 114 comportamentos normais nem foi reexecutado como firmware nesta auditoria. Não somar casos de campanhas cumulativas como cobertura independente.

## Em desenvolvimento e estado fora do Git

Não havia código de produto modificado no início desta auditoria. Os dois rascunhos de MachineClass começados após a pausa foram retirados do workspace anteriormente e preservados no scratchpad `q9/paused-machine-class-draft`; não fazem parte do commit nem de qualquer aceite. O diretório temporário não é fonte de distribuição. A avaliação arquitetural pode torná-los desnecessários.

Classes, TypeImpl, interfaces, caches, alocações de classe e demais globais permanecem pendentes. `CheckedCpuSession.cpp` mantém o módulo carregado; `arm_runtime.c` impõe claim global. Uma DLL carregada permanentemente não resolve, sozinha, registries já selados numa sessão anterior.

Ver [auditoria principal](AUDITORIA_ARQUITETURAL_LQEMU.md), [hardware](MATRIZ_SUPORTE_HARDWARE.md) e [testes](PLANO_TESTES_REGRESSAO.md).
