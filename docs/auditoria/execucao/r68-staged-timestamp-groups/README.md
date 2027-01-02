# R68 — staged writes no mesmo timestamp

## Pergunta

Avaliar se várias staged writes podem compartilhar um único callback do
Scheduler sem alterar a ordem FIFO. A fusão só reduziria eventos se houvesse
mais de uma escrita no mesmo instante virtual.

## Método e resultado

Foi repetida a carga IRQ100k F411 da R59: clock racional, idle horizon 1,
empty pump 1, CPU 4, 100 ms de aquecimento e 500 ms virtuais medidos. O
profiling foi habilitado e a execução é diagnóstica, sem valor de throughput.

O trecho medido registrou 50.000 staged writes. Cada uma teve timestamp
distinto: `stagedWritesSharingTimestamp=0`. O log acumulado desde o aquecimento
mostra 60.006 grupos de timestamp para 60.006 commits e zero compartilhamentos.
Logo, agrupar callbacks por timestamp não reduz o número de callbacks nesta
carga. A hipótese não justifica uma implementação de coalescência.

R67 também encontrou zero timers enfileirados até 1.000 ns das staged writes.
Em conjunto, as medições mostram dois fluxos de eventos separados e sem
coincidência observada na fixture: timers de IRQ e commits staged individuais.
Isso não descarta ganhos em outras cargas, nem mede eventos não temporizados.

O fator observado nesta execução foi 0,472x com profiling ligado. Não é uma
medida de produção e não deve ser comparado com campanhas sem profiling. A
saída bruta está em `diagnostic.stdout.log`.

## Reprodução

Reutilizar o harness IRQ100k construído com o response file de R67, o DLL/firmware
e o descritor preservados nas pastas de evidência R45/R59. Executar em
PowerShell:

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

O CTest `scheduler_input_domain` passou após recompilar o Core e o harness.
Executáveis e objetos continuam sendo artefatos locais, fora do registro.
