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
`fpga-plc-mcu-dynamic*.log` files and are not accepted evidence. Follow-up
work below now uses the exact archived QEMU runtime hashes and still finds an
MCU echo mismatch. No three-family speed acceptance is claimed.

## Follow-up diagnosis (2027-01-01)

The archived historical QEMU, adapter, firmware, GHDL and VPI binaries were
located by the hashes in the previous mixed-run report. Replaying the archived
test executable fails first at `plcAcknowledged == plcOutput` (archived source
line 402). Inspection showed the fixture wires `ack_echo` to the MCU output
in the mixed case, so comparing it to PLC output was an invalid oracle. The
test now compares the ACK to the actual source pin (PLC, MCU or peer MCU).
The ordinary FPGA+PLC matrix passes again after this correction.

With the exact archived runtime dependencies and current Core test executable,
the corrected oracle now reaches `mcuOutput == plcOutput` and fails there in
both rational and legacy QEMU clock modes.
The diagnostic logs record MCU input at 5.0 V, a running firmware and advancing
guest time, while the sampled MCU output stays low. A second firmware build
replacing WFI with NOP shows the same symptom. The archived R09 report records
the same firmware and setup passing with MCU output high at 605 ms, so this is
a credible current-state regression candidate. It is not isolated yet among
pin mapping, guest GPIO state, wire propagation, Scheduler changes and sample
ordering. All runs and the spin firmware are retained for reproduction.

Next gate: add direct guest-side GPIO input/output evidence to the MCU echo
case, then compare scheduler/MCU changes against the R09 baseline using the
same dependencies. The established global timing contract remains
unchanged: one shared virtual timeline, configured frequencies preserved,
fixed factors and Livre measured separately, and equivalent event traces
across MCU, FPGA, PLC, audio, graphics and other scheduled outputs.
