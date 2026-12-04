# Microbenchmark de trace causal — 2026-12-03

## Escopo

Runner ESP32 real com seis janelas em ordem alternada `OFF, COUNTERS, DETAILED, DETAILED, COUNTERS, OFF`. Cada janela usou warmup de 5 s virtuais, alvo de 30 s virtuais, polling a cada 10 ms e leitura independente do estado visual do LED. O fixture `blinkLed.lsproj` contém ESP32, LED, resistor e ground.

## Resultados observados

| Modo | Repetições | Taxa MCU média (s virtuais/s host) | Host médio | Transições de LED |
|---|---:|---:|---:|---:|
| OFF | 2 | 7,503 | 4.012,9 ms | 59,5 |
| COUNTERS | 2 | 7,489 | 4.015,0 ms | 60 |
| DETAILED | 2 | 7,375 | 4.073,9 ms | 60,5 |

O trabalho virtual por execução ficou entre 30,024 e 30,116 s, spread de 0,307% em torno do alvo. Foram observadas 251–263 amostras de taxa após o warmup em cada execução, seis `sessionExecutionId` únicos e sequências de LED alternadas em todas as janelas.

O resultado sugere uma redução de 1,7% na taxa do modo DETAILED frente a OFF neste fixture, mas duas execuções por modo não sustentam uma conclusão estatística. A coleta de estado do LED foi habilitada em todos os modos.

## Limitações e gates abertos

Esse fixture não executa I2C e não inclui LasecPlot nem UART de aplicação. Um smoke adicional de 10 s, usando o novo snapshot `causalTrace` de `getPerformanceMetrics`, confirmou em OFF, COUNTERS e DETAILED: `i2cEnter=0`, `i2cHandled=0` e zero drops. DETAILED reservou capacidade de 1.000.000 records (120 MB) e escreveu zero records. Portanto, o ensaio não mede custo por evento I2C e não fecha BENCH-005.

Ainda falta executar pelo menos dez rodadas independentes por modo com um fixture que gere eventos I2C reais, confirmar saída funcional byte-exata e medir CPU, memória e processos. A evidência completa das seis execuções fica em `core/build/Release/causal-matrix-10ms/` e o smoke de contadores em `core/build/Release/causal-snapshot/`; esses artefatos locais são ignorados pelo Git.

## Tentativa de fixture I2C — inconclusiva

Em 2026-12-03, compilei em diretorio temporario um firmware Arduino ESP32 com `Wire` e tambem o fixture existente `vnext_prototype/guest_i2c_slave`. A imagem flash foi empacotada com `create_merged_bin.py`. O ensaio do display nao passou do bootloader: o runner registrou `i2cEnter=0`, `i2cHandled=0`, display desabilitado e nenhuma linha `I2CBENCH` da aplicacao.

A execucao `ctest -C Release -R '^(mcu_i2c_slave|i2c_fast_path_dispatch)$'` passou no despacho local (0,05 s), mas o teste real com dois ESP32 falhou apos 152,70 s. Ambos os MCUs emitiram o log de boot e depois reiniciaram com `rst:0x8 (TG1WDT_SYS_RESET)`; nao houve as linhas UART esperadas do firmware. A execucao usou PlatformIO 6.4.0, firmware Arduino 2.0.11 e o QEMU bundled da extensao 0.0.116.

Este resultado **nao mede overhead do trace e nao reprova o caminho I2C**: o firmware nao alcancou o codigo da aplicacao no ambiente ensaiado. A causa do reset ainda nao foi isolada; primeiro precisamos reproduzir o ambiente exato de build do firmware I2C que ja tenha inicializado e escrito UART no QEMU usado pelo teste. Ate la, BENCH-005 segue aberto e o benchmark nao deve ser usado para aprovar uma alteracao de footprint.

### A/B de boot do firmware

Para separar o QEMU do firmware, executei por 5 s virtuais o mesmo projeto e o mesmo runner com duas imagens: a imagem recem-compilada pelo PlatformIO e a `merged.bin` ja usada no projeto externo do usuario. O executavel QEMU local e o bundled da extensao tem o mesmo SHA-256 (`8C8502DBB27E13664CCD127DE9DBAD2F59313DE7EA312999656811EE760ECFD3`). A imagem PIO produziu 1 transicao de LED; a imagem existente produziu 10. Ambas entregaram 304 bytes de log de boot pelo monitor UART e zero eventos I2C. Portanto, o QEMU e o runner executaram a mesma carga corretamente com a imagem conhecida; o defeito esta restrito a inicializacao/empacotamento da imagem PIO ensaiada, mas a diferenca exata ainda nao foi identificada.

A tentativa anterior de iniciar o QEMU do repositorio falhou com `0xc0000135` quando a pasta de DLLs local era usada sozinha. Com a pasta bundled da extensao no `PATH`, o executavel local imprimiu a versao 8.1.3; a igualdade de SHA-256 confirma que os dois arquivos executaveis sao identicos. Posteriormente, a imagem PIO executou a aplicacao com o transporte `VNEXT_B`; o bloqueio observado era o uso de `LEGACY` nessa imagem. O fixture versionado e a matriz abaixo substituem a condicao antiga de boot para este ensaio. O teste CTest de dois ESP32 (`mcu_i2c_slave`) continua sendo uma falha independente e nao foi corrigido por esta matriz.

## Matriz I2C versionada apos a correcao COUNTERS

Foi criado o fixture reproduzivel [`guest_causal_i2c`](../vnext_prototype/guest_causal_i2c/README.md), com ESP32 Arduino, transacoes para SSD1306 e verificacao de ACK por UART. A imagem PlatformIO executou corretamente sob `VNEXT_B`, rede isolada e `realTimeRate=0`. Cada uma das 30 execucoes (10 por modo) confirmou ACK sem erros, display habilitado. Nas janelas COUNTERS e DETAILED, os snapshots registraram 128 I2cEnter e 128 I2cHandled; OFF manteve contadores zero por definicao. DETAILED gravou 256 records, sem drops e high-watermark 256. COUNTERS reportou zero records e zero drops, conforme o contrato corrigido.

| Modo | n | Taxa MCU média (s virtuais/s host) | DP | CV | Host médio (ms) | CPU Core+QEMU média (s) | Pico WS somado médio (MB) | Pico private bytes somado médio (MB) |
|---|---:|---:|---:|---:|---:|---:|---:|---:|
| OFF | 10 | 5,17855 | 0,06795 | 1,312% | 1931,3 | 4,792 | 91,9 | 1049,5 |
| COUNTERS | 10 | 5,20191 | 0,05358 | 1,030% | 1922,6 | 4,691 | 96,2 | 1060,3 |
| DETAILED | 10 | 5,19115 | 0,06032 | 1,162% | 1926,6 | 4,828 | 99,2 | 1183,9 |

No smoke isolado posterior, com Core `DETAILED` e arquivos de saida dedicados, o Core gerou 384 records para 128 transacoes: cada transacao tem `CoreI2cEnter`, `CoreI2cHandled` e `CoreI2cCompletionPublished`, sem IDs duplicados nem drops. O validador ainda retornou `causalValid=false` (128 transacoes incompletas), pois o arquivo QEMU solicitado nao foi criado: nao houve records QEMU.

A causa no contrato atual e especifica ao transporte. O executavel instalado de SHA-256 `8C8502DB...` tem como base de fonte documentada o commit `7ead728b3d6393c63ec414915a1962aa173232ee`, seguido dos patches locais 0011–0029 (`devices/qemu-esp32/bin/BUILD-PROVENANCE-1H.txt`). Nessa base, os pontos `qemuTraceRecord(T0/T1/T5)` estao no `i2cBurstTransfer` legado ([fonte QEMU](https://github.com/josuemoraisgh/qemu_lasecSimul/blob/7ead728b3d6393c63ec414915a1962aa173232ee/softmmu/simuliface.c#L591-L633)); o transporte VNEXT_B publica I2C em `vnext_b_i2c_submit` e consome respostas em `vnext_check_i2c_responses` sem chamar esse recorder ([publicacao](https://github.com/josuemoraisgh/qemu_lasecSimul/blob/7ead728b3d6393c63ec414915a1962aa173232ee/softmmu/vnext_b.c#L189-L264), [resposta](https://github.com/josuemoraisgh/qemu_lasecSimul/blob/7ead728b3d6393c63ec414915a1962aa173232ee/softmmu/vnext_b.c#L494-L520)). O Core agora codifica lane + sequencia no ID causal e grava a publicacao da resposta. A pendencia seguinte e portar T0/T1/T5 ao caminho VNEXT_B do fork, preservar a mesma chave `{runtime identity, lane, sequence}` e validar com um QEMU recompilado e instalado; o caminho nao foi compilado nem testado no fork externo porque ele nao existe no workspace. O aggregate dos arquivos locais da execucao anterior (256 records, 103 IDs, 25 duplicatas) permanece apenas como diagnostico historico sem associacao comprovada a uma rodada. O commit mais recente do fork nao e usado como evidencia do binario instalado.

As execucoes foram alternadas em cinco blocos de seis (`OFF, COUNTERS, DETAILED, DETAILED, COUNTERS, OFF`), com alvo de 10 s virtuais, warmup de 2 s e amostragem de 10 ms. Nas diferenças pareadas por bloco, COUNTERS−OFF foi +0,451% (IC 95%: −0,03562 a +0,08233 s virtuais/s); DETAILED−OFF foi +0,243% (IC 95%: −0,08017 a +0,10536). Ambos os intervalos incluem zero: este ensaio não demonstra penalidade nem ganho de throughput. CPU e memória são médias amostradas por polling PowerShell a cada 250 ms, não medições de precisão de profiler. Aumento de private bytes em DETAILED (~123,6 MB sobre COUNTERS) é consistente com reserva do buffer de 120 MB mais overhead do allocator; o working set não captura páginas reservadas mas não residentes.

Os dados brutos, hashes, condições e métricas de todas as execuções estão em [`causal-trace-i2c-matrix-2026-12-03.json`](experiments/causal-trace-i2c-matrix-2026-12-03.json). O resultado sustenta apenas que a instrumentação não mostrou efeito detectável de throughput neste fixture e workload. BENCH-005 permanece aberto: não foi feita comparação byte-exata com saída UART do LasecPlot nem validação em hardware físico, densidade SharedHost 1/4/8/20 ou trace causal ponta a ponta sem drops. O teste dual-ESP32 `mcu_i2c_slave` também segue falhando com watchdog e deve ser investigado separadamente.

Patch `devices/qemu-esp32/patches/0030-vnext-b-i2c-causal-trace.patch` now adds T0/T1/T5 to VNEXT_B, encodes the same lane+sequence key as the Core, and guards shared recorder writes across concurrent lanes. I applied the entire 0011–0029 chain followed by 0030 to a clean worktree at the documented 7ead728 base; 0030 passed `git apply --check` and the resulting source passed `git diff --check` with CRLF-tolerant application. This does not prove compilation or runtime behavior. The installed QEMU hash remains the pre-0030 build, so BENCH-005 is still open.
## Reteste do dual-ESP32 I2C (2026-12-03)

O CTest `mcu_i2c_slave` estava sendo reportado como `Skipped` quando `LASECSIMUL_TEST_I2C_SLAVE_FIRMWARE` não era definido. Compilei o fixture com PlatformIO 6.4.0 / Arduino ESP32 2.0.11 e habilitei a execução apontando para seu `merged.bin`, com o diretório `bundled/devices/qemu-esp32/bin` da extensão no `PATH` para resolver as DLLs do QEMU. O ensaio normal de 150 s reproduziu a falha: ambos os guests só emitiram o boot ROM e reiniciaram por `TG1WDT_SYS_RESET`, sem qualquer linha da aplicação.

Aumentar temporariamente `LASECSIMUL_ESP32_WDT_SCALE` para 100 removeu os resets, mas não produziu as mensagens do firmware em 150 s. Repetir em `LEGACY` com limite diagnóstico de 30 s também não produziu os marcadores de `setup()` inseridos no fixture. Isso mostra que o watchdog é consequência, e não a causa primária observada; a origem ainda pode ser inicialização do guest ou entrega UART pós-boot, e permanece sem isolamento. O fixture/teste agora aceitam `LASECSIMUL_TEST_I2C_SLAVE_TIMEOUT_SECONDS` (1–600; padrão 150) e `LASECSIMUL_TEST_MCU_TRANSPORT` (padrão `VNEXT_B`) para diagnóstico controlado. Nenhum resultado com WDT ampliado é critério de aprovação.