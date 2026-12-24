# Firmware e circuitos no Core GCC/MSVC — R02 parcial

Esta campanha continua a [portabilidade Windows](CORE_WINDOWS_PORTABILIDADE_R02.md) executando os providers de CPU e os adaptadores no Core real. A rodada anterior aprovou build, IPC, contenção de falhas, Python e lifecycle sintético. Aqui se reutilizam os firmwares, descritores, providers e oráculos já aceitos para confrontar a compilação do Core nas duas toolchains.

## Matriz e identidade

O runner `test_windows_firmware_corpus.py` copia o build aceito correspondente a GCC ou MSVC, configura um cache novo e compila dez clientes de circuito. Mantém os builds originais intactos e no máximo dois jobs; os testes rodam sequencialmente. A opção `--build-base` copia uma fase concluída, sem recompilar desnecessariamente o grafo comum. Os binários nativos e os SDKs não são reconstruídos nesta campanha.

A alteração de CMake acrescenta `-municode` aos três clientes HAL STM32 genéricos que implementam `wmain`. Os clientes F411 e Xtensa já tinham essa seleção; não se troca o entry point do executável oficial, que implementa `main`.

São **131 processos por compilador**, conservando os argumentos e o relógio de cada referência:

| Família | Processos por Core | O que o firmware e o circuito verificam |
|---|---:|---|
| HAL STM32 F411/F401 | 67 | Cube/HAL, GPIO, SysTick, UART, timers, DMA, relógio, guardas, parada e casos sem suporte conforme o corpus anterior |
| AVR 328P/32U4 | 30 | C próprio com CRT avr-libc, Timer0/ISR, leitura protegida, fração e carry de 32 bits, tensão no pad e duas épocas |
| Arduino SAM3X | 10 | Replays UART/monitor e ADC, modos exclusivo/serviço, duas origens, controles de UART sem ligação e épocas reutilizadas |
| Xtensa LX6/LX7 | 24 | Dois núcleos retidos, RAM compartilhada, WAITI/CCOMPARE, GPIO de laboratório e três pares de épocas por processo |

Os casos AVR principais usam o provider MSVC anterior e os dois casos cruzados usam o provider GCC anterior. Isso conserva a referência e exercita ambas as bibliotecas com cada compilação do Core. O provider ARM tem SHA-256 `b60dbb5ca5c37beb17d131d1ecf9fb4d6c804d19c93225d96002c7a6040743fe`; o Xtensa tem SHA-256 `4404a463412f150168adc9dc31190188dc4ae9361065e804191c1f9e743d22da`. Providers, ELF e descritores precisam corresponder aos hashes das campanhas de origem.

As referências são as campanhas de [comparação de relógios/HAL](COMPARACAO_RELOGIOS_R04.md), [relógio C AVR](AVR_RELOGIO_C_R07.md), [armazenamento do monitor SAM](SAM3X_MONITOR_ARMAZENAMENTO_R09.md) e [dois cores Xtensa](XTENSA_DOIS_CORES_R06.md). O runner resolve aliases Windows 8.3 antes de consultar identidades, conservando a exigência de igualdade do conteúdo.

## Conferência dos resultados

O executável precisa retornar sucesso e não pode registrar um teste pulado. O runner compara os campos de trace selecionados com os logs anteriores. A análise separada `analyze_windows_firmware_corpus.py` amplia a comparação a **todos** os campos HAL/IO presentes: RAM, bordas, escritas, leituras, IRQs, invalidações e clock, além de UART/ADC, monitor, épocas Xtensa e os resultados de conclusão. Ela não reexecuta testes para produzir os resultados.

A análise também exige igualdade dos fontes C++ dos dez oráculos com as versões registradas pelas referências, vincula a referência Xtensa ao hash publicado e compara as matrizes semânticas GCC e MSVC entre si. Casos negativos que terminam sem trace de dados precisam conservar o resultado de conclusão esperado; não são aprovados por duas listas vazias. Logs completos permanecem na evidência, incluindo campos não usados pelo comparador inicial.

Os instantes comparados são os de simulação. Não se usa tempo de parede como oráculo da física e não se altera o firmware para compensar o compilador host. Fatores, origens, serviço/exclusivo e mudanças de taxa são os das campanhas reaproveitadas; a matriz não contém todas as combinações possíveis de cada recurso.

## Limites

Esta é uma validação cruzada do corpus existente, não um novo periférico ou uma certificação de placas completas. O GPIO Xtensa é de laboratório; não há boot ESP-IDF. O C AVR não é o core Arduino Uno/Leonardo. O corpus SAM usa o SDK Arduino original, mas não cobre toda a Due. F401 continua sendo referência legada e não substitui o F411.

Não há medição de throughput, correção de IRQ100k, execução prolongada/RSS, bancada física, prova de todos os cenários de falha parcial, distribuição/licenças/CI em máquina limpa ou aceite global de gráficos/FPGA/CLP/áudio. A meta integral permanece ativa.

## Resultado e reprodução

Passaram **262 processos: 131 GCC e 131 MSVC**. São 134 casos HAL, 60 AVR, 20 SAM e 48 Xtensa no total. A análise ampliada verificou **19.832 linhas semânticas**, igualdade dos dez fontes de oráculo com as referências e igualdade das matrizes GCC/MSVC entre si. Os casos de guarda/parada/sem suporte conservaram suas conclusões esperadas; não são contados como aceite positivo de recursos ausentes.

A rodada curta GCC também passou em sete processos e ficou separada da matriz completa. Antes dela, três preflights do runner foram recusados ao vincular referências: alias Windows 8.3 versus caminho longo, linhas de regressão sem o campo `kind` e hash do provider Xtensa armazenado em campo explícito. Nenhum teste nativo foi executado nessas três fases; fontes anteriores e diagnósticos foram preservados. A correção normaliza a identidade do caminho e lê os campos existentes, mantendo a verificação do conteúdo por hash e a exigência de 131 casos.

Evidências: [manifesto](execucao/r02-windows-firmware-corpus/manifesto.json) e [pacote textual](execucao/r02-windows-firmware-corpus/evidencia-texto.zip), **1.158 entradas**, SHA-256 `0b9511d7a31fb21427a356ff5b67bb4c76920afcfed4f8917e41f285a5ad5444`. Inclui comandos, logs completos, hashes, fontes próprios, referências de trace e fases anteriores; não inclui binários, ELF/descritores binários, corpos dos SDKs ou logs privados do PC. O logger privado permaneceu separado. Nenhuma dessas verificações encerra os limites acima ou a meta integral.

```text
python engine/integration/qemu-static/test_windows_firmware_corpus.py --compiler gcc --output <gcc>
python engine/integration/qemu-static/test_windows_firmware_corpus.py --compiler msvc --output <msvc>
python engine/integration/qemu-static/analyze_windows_firmware_corpus.py --report <gcc>/report.json --report <msvc>/report.json --output <análise>
```

`--smoke` executa sete processos representativos depois da mesma compilação. Os demais casos não são contados como aprovados nessa modalidade. As referências nativas e firmwares locais identificados nos manifests continuam necessários; este runner ainda não é uma recipe autônoma de reconstrução do provider/SDK.
