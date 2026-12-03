# Causal trace I2C fixture

ESP32 Arduino real-wire/fast-path fixture for `outputs.ssd1306` at address `0x3C`. The ESP32 sends an OLED enable command, then 33-byte data writes at 400 kHz every 500 ms of guest time. `I2CBENCH` UART lines expose the returned ACK code; the OLED runtime state provides an independent health check.

Circuit: the `i2c-bench.lsproj` connects ESP32 DevKitC V4 `G21` to SSD1306 `SDA` and `G22` to `SCL`. The project also retains the LED/resistor blink branch used by the original benchmark fixture.

Build on Windows from the repository root:

```powershell
$env:PLATFORMIO_CORE_DIR = (Join-Path (Get-Location) '.piohome')
pio run -d vnext_prototype/guest_causal_i2c
```

The flash image is `.pio/build/esp32dev/merged.bin`. PlatformIO 6.4.0 is pinned in `platformio.ini`; its Arduino framework resolves to 2.0.11. The merged-image helper is shared with `guest_i2c_slave`.

For a benchmark, set `LASECSIMUL_MCU_TRANSPORT=VNEXT_B`, enable the requested `LASECSIMUL_CAUSAL_TRACE` mode, and run `scripts/benchmark-real-esp32.mjs` with this project and the merged image. Do not use LEGACY for this fixture: the PlatformIO image did not execute its application under LEGACY in the observed environment.