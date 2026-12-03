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
