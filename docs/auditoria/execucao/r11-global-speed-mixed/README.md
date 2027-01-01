# Global speed evidence: PLC and real FPGA

Result: passed on 2027-01-01 using the current Core Release test binaries, the repository VPI module, and the installed MSYS2 GHDL executable.

Command:

```powershell
$env:PATH='C:\SourceCode\tools\msys64\ucrt64\bin;'+$env:PATH
ctest --test-dir core/build -C Release -V -R "^(plc_session_integration|fpga_component_real_ghdl)$"
```

`plc_session_integration` checks PLC scan/timer outputs at 1.00x, 1.50x, 2.00x, 2.50x, 3.00x and Livre, including a live rate change, pause/resume, and exact virtual scan timestamps.

`fpga_component_real_ghdl` runs an actual GHDL VPI process and checks a combinational output and a clocked counter. Its speed matrix checks the same six fixed settings plus live changes, both with FPGA alone and with FPGA connected bidirectionally to a PLC under one Scheduler. It compares all sampled timestamps and values to the 1.00x reference.

The full verbose output after the ACK-oracle correction is
`global-plc-fpga-ctest-corrected-ack.log`; hashes and test scope are in
`manifest.json`.

Earlier attempts to add the STM32 MCU are retained in the
`fpga-plc-mcu-dynamic*.log` files. They omitted the required `VNEXT_B`
transport and are not regression evidence. Follow-up work below has a
functional three-family matrix; no three-family speedup has been accepted.

## Follow-up diagnosis (2027-01-01)

The archived historical QEMU, adapter, firmware, GHDL and VPI binaries were
located by the hashes in the previous mixed-run report. The R09 accepted run
used `LASECSIMUL_MCU_TRANSPORT=VNEXT_B` and `LASECSIMUL_TEST_CONSUMER_FENCE=1`.
Earlier R11 reproductions omitted the transport setting, so they exercised the
legacy transport. Their MCU echo failure is not evidence of a Core regression.

With the exact archived dependencies, the current Core and `VNEXT_B`, the
corrected mixed MCU→PLC→FPGA fixture passes eight exact samples at each fixed
factor (1.00x through 3.00x), Livre and a live rate change. Logs are
`vnextb-*.log`; hashes and achieved factors are in `manifest.json`. Throughput
stayed between 0.257x and 0.274x for every requested setting. This confirms
functional timestamp and output equivalence, while showing that the current
system is far below real time and does not yet accelerate this combined load.
The C++ test checks `ack_echo` against the wire actually connected to it, then
separately checks MCU output against PLC output.

## Throughput profile and batching experiment

`lockstep-source-profile-vnextb-1x.log` records 512 lockstep syncs through
510 ms virtual time. Every one was attributed to the periodic horizon cap
(`teto=512`), not a GPIO, timer, or circuit event. Average Core time from
observing a release to publishing the next horizon was about 2.0 ms per sync;
wake-to-observe fell to about 28 µs by sync 512. The profile run achieved
0.321x with tracing enabled, so its throughput is diagnostic only.

Two temporary batching experiments were reverted after measurement. Raising
the old-ABI lockstep quantum from 1 ms to 5 ms kept 512 syncs and achieved
0.340x with tracing enabled. Raising the mixed fixture Scheduler step to 5 ms
with that quantum preserved all eight outputs/timestamps but measured 0.265x
without tracing. These runs show no reliable gain from changing either cap in
isolation. The repeated per-sync Core publication path remains the stronger
profiling target; this experiment did not change production settings.

The official 14-case legacy/rational matrix was then repeated with
`LASECSIMUL_LOCKSTEP_BATCH_NS=20000000` and compared against the default 10000
ns using identical source and binary hashes. Both matrices passed all samples,
but the mean throughput was effectively unchanged (0.500642x vs 0.500541x),
with mixed per-case gains and losses. Full outputs and hashes are in
[`batching-ab.json`](batching-ab.json); 20 ms was not promoted as a product
setting.

With the consumer fence enabled over `VNEXT_B`, the current run reaches
Core=50 ms and guest grant=50 ms, then observes guest position 50,000,001 ns
after pause while Core remains at 50 ms. The isolated `a2e4260` build also
failed the same post-pause boundary assertion, though that run did not print
the exact guest value. The archived R09 report recorded an exact 50 ms result.
This remains an unresolved repeatability or test-harness discrepancy, not an
isolated Scheduler regression. The strict fence gate needs a reproduction from
the archived runner command before it is closed.

The next global performance gate is to reproduce the complete R09 `VNEXT_B`
matrix with its consumer fence, then measure fixed factors and Livre across the
combined MCU/PLC/FPGA circuit. The one shared virtual timeline, configured
frequencies, event order and timestamps remain the acceptance contract for
MCU, FPGA, PLC, audio, graphics and other scheduled outputs. This R11 evidence
does not grant coverage to untested integrations: each platform and each
scheduled output path in LasecSimul must pass the shared contract before the
continuous no-checkpoint path can be called global. The audit's global
acceptance requirements now spell out the per-platform gates.
