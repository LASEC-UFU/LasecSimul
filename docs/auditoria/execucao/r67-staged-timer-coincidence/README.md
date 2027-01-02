# R67 — proximidade entre staged writes e timers

## Pergunta

Verificar se as 50 mil staged writes da campanha IRQ100k são publicadas junto
de timers já presentes na fila. Uma coincidência frequente poderia justificar
investigar uma fusão semântica na fronteira do evento.

## Método

Foi usada a campanha IRQ100k do STM32F411 com profiling habilitado, clock
racional, idle horizon 1, empty pump 1, CPU 4, 100 ms de aquecimento e 500 ms
virtuais medidos. Para cada staged write, o profiling consulta o timestamp do
timer mais próximo atualmente enfileirado e acumula contagens antes/depois e
nas faixas de 100 ns e 1.000 ns. Essas consultas e contadores só rodam com
profiling habilitado; a campanha não mede throughput de produção.

## Resultado

No trecho nativo medido, o Core registrou 50.000 staged writes e:

| Medida | Contagem |
| --- | ---: |
| Timer enfileirado no mesmo timestamp | 0 |
| Timer mais próximo antes da escrita | 0 |
| Timer mais próximo depois da escrita | 0 |
| Timer a até 100 ns | 0 |
| Timer a até 1.000 ns | 0 |

Os contadores de proximidade ficaram zerados porque não havia timer enfileirado
quando cada escrita foi observada. Portanto, essa campanha não sustenta uma
fusão entre staged writes e timers: não há coincidência observada para remover.
Isso não mede proximidade com eventos que não sejam timers, nem elimina a
possibilidade de um timer ser inserido concorrentemente depois da observação.
Uma fusão não deve ser inferida destes dados.

O harness reportou fator 0,432x com profiling ligado. Esse valor não é uma
medida de velocidade de produção e não deve ser comparado com campanhas sem
profiling. A linha completa está em `diagnostic-distance.stdout.log`.

## Reprodução

O teste `scheduler_input_domain` passou em Release. A compilação MSVC dos
alvos `scheduler_input_domain_test` e `lasecsimul_test_common` e do harness foi
concluída com o response file `build-command.rsp`.

Com os fixtures da campanha R59 disponíveis no checkout, execute em PowerShell:

```powershell
$env:LASECSIMUL_LQEMU_CLOCK='rational'
$env:LASECSIMUL_LQEMU_IDLE_HORIZON='1'
$env:LASECSIMUL_LQEMU_SKIP_EMPTY_PUMP='1'
& .\docs\auditoria\execucao\r67-staged-timer-coincidence\benchmark.exe `
  docs\auditoria\execucao\r45-atomic-mmio-run\lqemu-cpu-arm.dll `
  docs\auditoria\execucao\r59-current-core-irq100k\f411.lqchip `
  docs\auditoria\execucao\r59-current-core-irq100k\firmware-100k.elf `
  500 100 100000 0 1 4 exclusive
```

O executável e objetos gerados são artefatos locais e não fazem parte deste
registro versionado. A medição foi feita em Windows/MSVC Release.
