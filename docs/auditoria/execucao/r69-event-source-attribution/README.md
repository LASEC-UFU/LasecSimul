# R69 — origem das fronteiras callback

## Mudança

Callbacks agendados pelo MCU passam a carregar o índice de origem no campo de
componente do evento. Um bit separado controla se o evento também marca esse
componente como dirty. Assim, registrar a origem para profiling não ativa um
settle extra. Eventos antigos de componente continuam marcando dirty.

## Verificação

O teste `scheduler_input_domain` agenda um callback com origem 42, reserva a
janela e verifica o índice sem alterar o prazo da fila nem tratar o callback
como Timer. CTest passou em MSVC Release após recompilar Scheduler e o Core.

Na IRQ100k F411, o perfil acumulado desde o aquecimento contou:

| Medida | Valor |
| --- | ---: |
| Callbacks usados como fronteira | 60.008 |
| Callbacks de fronteira com origem atribuída | 0 |
| Staged writes comprometidas | 60.006 |
| Origem registrada pelos staged writes do MCU | componente 0 |

No trecho medido, foram 50.001 callbacks de fronteira e 50.000 staged writes.
A origem dos commits do MCU foi registrada como componente 0, mas nenhum dos
callbacks observados como fronteira carregou essa origem. Portanto, a
proximidade numérica em R60/R68 não prova que os staged writes causam os cortes.
Os callbacks de fronteira continuam sem origem identificada; eles podem ser
outros eventos ou preceder staged writes na fila. É necessário rastrear a
origem e a ordem antes de remover qualquer corte.

O fator observado foi 0,471x com profiling ligado e não representa throughput
de produção. A saída integral está em `diagnostic.stdout.log`.

## Reprodução

Use o harness IRQ100k e os inputs registrados em R45/R59:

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

Executáveis e objetos são artefatos locais, fora do registro versionado.
