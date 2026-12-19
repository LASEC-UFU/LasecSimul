# Benchmarks do LQEMU

A suíte que mede cada etapa do LQEMU contra a referência (o QEMU promovido em `devices/qemu-esp32/bin`). A referência congelada da
etapa 0 é a v0.0.136: [`reference/v0.0.136.json`](reference/v0.0.136.json).

## Rodar

```sh
# a referência sozinha
node engine/benchmarks/run.mjs --suite all --rounds 5

# referência (a) contra uma candidata (b), em rodadas intercaladas
node engine/benchmarks/run.mjs --suite stm32 --rounds 7 --b build/qemu/windows/dist

# o mesmo executável, com e sem uma chave
node engine/benchmarks/run.mjs --only esp-byte-40m --rounds 7 --b devices/qemu-esp32/bin --env-b LASECSIMUL_READ_AGAIN=0
```

`--suite` escolhe `stm32`, `esp32`, `idle` ou `all`; `--only` lista casos. O resultado vai para `results/` (fora do git), com o commit,
os hashes dos executáveis, a máquina e cada rodada.

## Os casos

| Caso | Mede | Unidade |
|---|---|---|
| `spi-m2-b0-t1`, `spi-m3-b0-t1`, `spi-m4-b0-t1`, `spi-m2-b3-t1`, `hal-spi-b0` | SPI do STM32 com uma ILI9341: laço só de envio, `transfer()`, DMA, 5,25 MHz, HAL | ns de computador por byte |
| `acesso-a1` | uma leitura de periférico (o contador do TIM2) | ns por leitura |
| `fp` | ponto flutuante na FPU do Cortex-M4F | x |
| `irq-10k`, `irq-50k`, `irq-100k` | interrupção periódica do TIM2, CPU em WFI no resto | x |
| `bench-uart`, `bench-i2c`, `bench-gpio`, `bench-pwm`, `bench-adc` | os periféricos do STM32 sem parar (autoteste) | x |
| `ocioso-stm32` | STM32 em WFI com o SysTick a 1 kHz, em tempo real | % de um núcleo (QEMU + Core) |
| `esp-byte-40m`, `esp-bloco-40m`, `esp-bloco-5m` | SPI do ESP32 com uma ILI9341: `transfer()`, `writeBytes()` | ns por byte |
| `esp-lasecplot_burst`, `esp-i2c_workload`, `esp-adc`, `esp-ledc_fade`, `esp-i2s`, `esp-dual_core` | ESP32: cálculo e `printf`, I2C, ADC, PWM, I2S, dois núcleos | x |
| `ocioso-esp32` | ESP32 piscando um LED, em tempo real | % de um núcleo (QEMU + Core) |

"x" é o tempo do chip que passa por segundo de relógio, no ritmo livre (`--rate 0`): 1,00x é tempo real; acima disso, folga.

## Compilar os firmwares

```sh
export PATH="/c/SourceCode/tools/msys64/ucrt64/bin:/c/SourceCode/tools/msys64/usr/bin:$PATH"
make -C engine/benchmarks/firmware/stm32            # 25 cargas do STM32 (usa o autoteste e o STM32Cube do guest_stm32_hal)
make -C vnext_prototype/guest_stm32_selftest bench  # as bench-*.elf do autoteste
```

O ESP32 usa o PlatformIO num `PLATFORMIO_CORE_DIR` próprio, nunca o `~/.platformio`. No Windows o caminho do repositório é longo demais
para o compilador da Espressif: mapeie uma letra com `subst` e tire depois (`MSYS_NO_PATHCONV=1 subst P: /D` no Git Bash):

```sh
subst P: <pasta com pio-core e pio-venv>
PLATFORMIO_CORE_DIR='P:\pio-core' /p/pio-venv/Scripts/pio.exe run -j 4 -d engine/benchmarks/firmware/esp32-spi
```

Os firmwares `vnext_prototype/guest_*` do ESP32 se compilam do mesmo jeito, cada um na sua pasta.

## Velocidade solicitada e medida no Core

`lib/stm32-system-speed.mjs` mede separadamente o avanço dos relógios do
circuito e do primeiro MCU nos fatores 1, 1.5, 2, 2.5 e 3. Troca os fatores
na mesma sessão, aquece por um segundo, coleta três segundos por fator e
verifica pausa/retomada entre eles. Requer o LQEMU experimental em fiber e
tempo de instrução `exact` (ainda um ciclo por instrução, não precisão de ciclos
do hardware). No PowerShell:

```powershell
$env:LASECSIMUL_QEMU_INPROC='fiber'
$env:LASECSIMUL_ESP32_TIMING='exact'
$env:LASECSIMUL_LQEMU_TRACE='1'
node engine/benchmarks/lib/stm32-system-speed.mjs --qemu-arm <qemu-system-arm.exe> --stm32-image engine/benchmarks/firmware/stm32/build/ocioso.elf --saida <resultado.json>
```

O JSON preserva amostras, latência dos pedidos IPC, hashes de Core/QEMU/DLL,
adaptador e firmware, ambiente experimental e log do Core. `passed` indica que
a coleta e os invariantes de pausa/monotonicidade passaram;
`measuredFiveFactorsWithinTolerance` indica separadamente se ambos os relógios
atingiram cada solicitação com tolerância de 5%. Uma taxa insuficiente fica
registrada e não autoriza dilatar instruções. Para reproduzir um resultado,
aplique também as variáveis do campo `environment` daquele JSON.

Para conferir o padrão do Core, remova `LASECSIMUL_ESP32_TIMING` e acrescente
`--timing default`. Esse caminho exige também o diagnóstico do Core confirmando
`timing=exact no-instruction-dilation`. O relatório guarda o hash do coletor e
a data da coleta; o teste `mcu_controller_real_qemu` confere o bit de dilatação
na página compartilhada real, além do diagnóstico.

```powershell
cmake --build core/build --config Release --target mcu_controller_real_qemu_test
python engine/integration/qemu-static/test_timing_policy.py --test-exe core/build/Release/mcu_controller_real_qemu_test.exe --output <politica.json>
```

Esse coletor executa ausência/`exact`/valor inválido/`realtime`, rejeita skips e
preserva o resultado e o log de cada caso. O teste usa o QEMU ESP32 real do
repositório; não testa precisão de firmware nem a DLL STM32 experimental.

Esta coleta isolada é um diagnóstico integrado. Não substitui as rodadas de
comparação abaixo nem o aceite de timestamps/ordem dos eventos, múltiplas placas,
áudio e DMA. Resultados iniciais estão em `results/2026-12-19-system-speed-*.json`.

## Regras para comparar

- Mediana de pelo menos 5 rodadas intercaladas (7 para diferenças menores que 10 %). Uma rodada só varia até 30 % nesta máquina.
- Máquina sem outras cargas: o JSON guarda quantas sessões estavam ativas.
- Fixar processos em núcleos muda os números (fixar só o QEMU: +25 % em E/S do STM32); quando usar, dizer.
- Não comparar números de dias diferentes sem medir de novo a referência no mesmo dia.
