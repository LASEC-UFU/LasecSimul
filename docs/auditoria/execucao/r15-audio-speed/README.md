# R15 - pacing global e captura de áudio

Data: 2027-01-01  
Escopo: Core `SimulationSession`, `Scheduler` e `AudioOut`; Windows/MSVC
Release em `build/global-position`.

## Alteração

O CTest agora executa `audio_capture_test` para 1,00x, 1,50x, 2,00x, 2,50x,
3,00x e Livre. Cada teste usa a mesma captura de 250 ms virtuais a 44,1 kHz e
valida timestamps e valores esperados, retenção, pausa, retomada e dois
assinantes independentes. Os seis casos foram classificados como herméticos no
catálogo canônico do CTest.

## Resultado

```text
ctest --test-dir build/global-position -C Release -R '^audio_capture_speed_' --output-on-failure
100% tests passed, 0 tests failed out of 6
```

Execução direta de todos os fatores, em duas épocas cada:

| Fator | Amostras por época | SHA-256 do traço |
| --- | ---: | --- |
| 1,00x | 11.026 | `f0a9b87136d79daaa41ad39a1a2521aae8cd5095d84dc837315bc720e025b476` |
| 1,50x | 11.026 | `f0a9b87136d79daaa41ad39a1a2521aae8cd5095d84dc837315bc720e025b476` |
| 2,00x | 11.026 | `f0a9b87136d79daaa41ad39a1a2521aae8cd5095d84dc837315bc720e025b476` |
| 2,50x | 11.026 | `f0a9b87136d79daaa41ad39a1a2521aae8cd5095d84dc837315bc720e025b476` |
| 3,00x | 11.026 | `f0a9b87136d79daaa41ad39a1a2521aae8cd5095d84dc837315bc720e025b476` |
| Livre | 11.026 | `f0a9b87136d79daaa41ad39a1a2521aae8cd5095d84dc837315bc720e025b476` |

## Interpretação e limites

O resultado demonstra que alterar o pacing de parede do Scheduler não pula nem
retima amostras de áudio em tempo virtual: cada fator mantém o traço esperado.
Não é medição de throughput de áudio nem prova de execução 3x para a simulação
completa. O teste cobre AudioOut e o relógio compartilhado do Core, não DMA,
gráficos, cada modelo FPGA/PLC ou MCU checked. Os gates globais dessas linhas
continuam abertos conforme a auditoria arquitetural.
