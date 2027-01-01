# Global speed evidence: PLC and real FPGA

Result: passed on 2027-01-01 using the current Core Release test binaries, the repository VPI module, and the installed MSYS2 GHDL executable.

Command:

```powershell
$env:PATH='C:\SourceCode\tools\msys64\ucrt64\bin;'+$env:PATH
ctest --test-dir core/build -C Release -V -R "^(plc_session_integration|fpga_component_real_ghdl)$"
```

`plc_session_integration` checks PLC scan/timer outputs at 1.00x, 1.50x, 2.00x, 2.50x, 3.00x and Livre, including a live rate change, pause/resume, and exact virtual scan timestamps.

`fpga_component_real_ghdl` runs an actual GHDL VPI process and checks a combinational output and a clocked counter. Its speed matrix checks the same six fixed settings plus live changes, both with FPGA alone and with FPGA connected bidirectionally to a PLC under one Scheduler. It compares all sampled timestamps and values to the 1.00x reference.

The full verbose output is `global-plc-fpga-ctest.log`; hashes and test scope are in `manifest.json`.

A separate attempt to add the STM32 MCU to this fixture is retained in the `fpga-plc-mcu-dynamic*.log` files but is not accepted evidence. The available QEMU binary did not match the archived mixed-run binary/clock diagnostics and the MCU echo assertions failed. No three-family speed acceptance is claimed from that attempt.
