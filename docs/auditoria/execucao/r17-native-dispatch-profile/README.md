# R17 - profile de despachos nativos checked

Data: 2027-01-01. Backend: F405 checked exclusivo, IRQ de 100 kHz, clock
racional, afinidade do owner na CPU 4. A janela medida foi de 500 ms virtuais
(50.000 IRQs), precedida por 100 ms de aquecimento. A DLL e os mesmos arquivos
de chip/firmware da campanha R12 foram reutilizados.

## Resultado

| Execucao | Profiling | Fator atingido | CPU do processo | Chamadas nativas | Tempo acumulado em `run()` |
|---|---:|---:|---:|---:|---:|
| Diagnostica | ligado | 0,202819x | 2,359375 s | 600.000 | 778,430 ms |
| Vazao | desligado | 0,251873x | 1,96875 s | nao coletado | nao coletado |

No perfil diagnostico, foram **12 chamadas nativas por IRQ**, 8.000.000 ciclos
e 600.000 instrucoes. Nenhuma chamada retornou sem trabalho e nao houve retry
nativo: esta carga executou exatamente uma instrucao guest por chamada nativa.
O tempo acumulado dentro de run representa cerca de 33,0% do CPU total observado;
o restante inclui Scheduler, contabilizacao, callbacks e instrumentacao.
settleNs foi 95,465 ms no perfil. Esses tempos sao inclusivos e a
instrumentacao altera o custo; a comparacao entre as duas execucoes e uma
unica repeticao, nao alternada, e nao mede causalmente o custo da instrumentacao
nem autoriza atribuir um ganho/regressao.

A execucao sem profiling passou o oraculo dos 50.000 IRQs, restaurou afinidade
e concluiu o encerramento. Seu 0,251873x e uma amostra, nao substitui a
campanha pareada de vazao anterior. O resultado confirma que a limitacao atual
de uma instrucao por chamada e mensuravel. Ainda nao prova que um grant maior
seja seguro: MMIO, IRQ, DMA, eventos e saidas precisam continuar presos ao
mesmo horizonte aceito.

## Reproducao

```powershell
$env:PATH = 'C:\SourceCode\tools\msys64\ucrt64\bin;' + $env:PATH
$env:LASECSIMUL_LQEMU_CLOCK = 'rational'
$env:LASECSIMUL_LQEMU_IDLE_HORIZON = '1'
$env:LASECSIMUL_LQEMU_SKIP_EMPTY_PUMP = '0'
& build/r17-profile-probe/benchmark.exe `
  build/lqemu-dev/f411-main-v9-1bfd9b845683-3170c07b/lqemu-cpu-arm.dll `
  docs/auditoria/execucao/r10-global-speed-measurement/stm32f405-timers-clockprofile.lqchip `
  docs/auditoria/execucao/r12-mcu-position-source/irq-candidate-smoke4/firmware-100000.elf `
  500 100 100000 0 1 4
```

Para a amostra sem profiling, o penultimo argumento muda para `0`. Os logs
completos estao em [`profiled.log`](profiled.log) e
[`unprofiled.log`](unprofiled.log). Hashes dos binarios e entradas ficam em
[`manifest.json`](manifest.json).

## Alcance

O contador esta no `CheckedCpuScheduler`; pode medir CPU checked ARM, Xtensa,
AVR e SAM3X que usem esse executor. Nao cobre FPGA/PLC, solver, audio ou
graficos. Nao introduz execucao futura e nao remove checkpoints experimentais.
Seu uso e diagnostico para orientar a implementacao da fronteira temporal
global, que ainda requer reserva real de participantes e publicacao/cancelamento
de efeitos.
