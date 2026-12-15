# ESP32 / ESP32-S3: fixes for 21 open issues, with tests

> Rascunho para o espressif/qemu. Nada foi enviado. Os commits estão em `espressif-2026-12-15.mbox`.

We use this QEMU as the MCU model of a circuit simulator for teaching, and went through the open issues that affect the ESP32 and the ESP32-S3. This is the result: 41 commits on top of `esp-develop` (`093b0c343e`), one per problem, with tests in `tests/qtest/esp`.

How would you like to receive them? I can open one pull request per group below, or split them further.

## What is in it

| Group | Issues | Also fixed |
| --- | --- | --- |
| Guest can crash QEMU | #203, #166, PR #217 | S3 flash page beyond the end of the flash, SPI transfer longer than its buffer, RTC slow clock selector 3 on the ESP32 |
| ESP32-S3 vector instructions | #161, #162, #163, #164, #165 | Sign of ACCX after a save and restore, saturation of `EE.SRS.ACCX`, shift amount after `SSL`, unmasked shift registers |
| S3 cache and SPI flash | #153, #170, #188, #213 | Cache invalidation did not reload mapped pages; translated code survived a change of the flash, so a second OTA update to one partition ran old code |
| Timers | #69 | Alarms above 2^32 on the ESP32, periodic alarms drifting, counters jumping on an APB change, FRC prescaler and second FRC timer, SYSTIMER losing part of a tick per read |
| UART, I2C, SPI, DMA, clocks, core | #105, #110, #174, #200, #201, #202, #204, #209, #221 | GDMA channel given to the wrong peripheral, masked DBREAK livelock, eFuse read taking 100 ms |

Two commits keep their authors: PR #217 (Adam Matthews) and the index fix of the closed PR #144 (Ahmad Alhmmori). The fix for #201 is the one its reporter describes in the issue; if they prefer to send it themselves, please drop ours.

## How it was checked

- Each fix has a test that fails on `093b0c343e` and passes with it, except four: #174 is a race, #201 only shows with two busy cores under icount, and the two one-line limits on clock selectors of the ESP32 were checked by reading.
- Each commit was built alone with `-Werror` and the suite run on it: the number of passing cases only grows. In a build without slirp two of your current cases fail on `093b0c343e` (`machine/esp32s3/qtest-init` and `timg/esp32s3`: `qtest_clock_step()` stops when no timer is armed); the commits "keep the virtual clock running" and "do not require an armed timer" fix them, before anything depends on it.
- The whole `esp-qtest` suite passes for xtensa and riscv32, built with `-Werror` and the options of your win64 job. Run on Windows only.
- Expected values of the vector instructions come from the silicon measurements attached to the issues, or from the TRM. Shifts by SAR above 32, and `EE.VMUL.S16/U8/U16` and `EE.CMUL.S16` with SAR = 32, were not measured: they follow the measured cases, and the commit says so.

## Please look twice at

- **#188:** the flash model now writes its backing file before the command ends. It costs about 13 µs more per page here. Reading the working copy of the flash from the caches would avoid that, with a change in each chip.
- **#213:** you may prefer to wait for the discussion upstream.
- **#153:** CTRL1 of the S3 caches now resets to 3 (buses shut), as `extmem_reg.h` gives it.

## Disclosure

The analysis, the code and the tests were written with the help of an AI assistant (Claude).
